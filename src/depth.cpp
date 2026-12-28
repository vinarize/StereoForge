#include "depth.h"
#include "config.h"

#include <windows.h>
// ONNX Runtime is loaded from the program's folder at run time (not linked), so
// StereoForge builds without it and never picks up the older copy in System32.
#define ORT_API_MANUAL_INIT
#if defined(__MINGW32__) && !defined(_stdcall)
#define _stdcall __stdcall   // ONNX Runtime's header spells it the MSVC way
#endif
#include <onnxruntime_cxx_api.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>
#include <stdexcept>

namespace
{
    uint16_t FloatToHalf(float f)
    {
        uint32_t x;
        memcpy(&x, &f, 4);
        const uint32_t sign = (x >> 16) & 0x8000u;
        const int32_t  exp  = (int32_t)((x >> 23) & 0xff) - 127 + 15;
        uint32_t mant = x & 0x7fffffu;
        if (exp <= 0)
        {
            if (exp < -10) return (uint16_t)sign;
            mant |= 0x800000u;
            const uint32_t shift = (uint32_t)(14 - exp);
            uint32_t h = mant >> shift;
            if ((mant >> (shift - 1)) & 1u) ++h;
            return (uint16_t)(sign | h);
        }
        if (exp >= 31) return (uint16_t)(sign | 0x7c00u);
        uint32_t h = sign | ((uint32_t)exp << 10) | (mant >> 13);
        if (mant & 0x1000u) ++h;   // round (carries into the exponent correctly)
        return (uint16_t)h;
    }

    float HalfToFloat(uint16_t h)
    {
        const uint32_t sign = (uint32_t)(h & 0x8000u) << 16;
        uint32_t exp = (h >> 10) & 0x1fu;
        uint32_t mant = h & 0x3ffu;
        uint32_t x;
        if (exp == 0)
        {
            if (mant == 0) x = sign;
            else
            {
                exp = 127 - 15 + 1;
                while (!(mant & 0x400u)) { mant <<= 1; --exp; }
                mant &= 0x3ffu;
                x = sign | (exp << 23) | (mant << 13);
            }
        }
        else if (exp == 31) x = sign | 0x7f800000u | (mant << 13);
        else x = sign | ((exp + 127 - 15) << 23) | (mant << 13);
        float f;
        memcpy(&f, &x, 4);
        return f;
    }
}

bool DepthEngine::Start(const std::wstring& modelPath, int dmlDeviceIndex, DepthNorm norm, DepthOutput output, bool rawOut)
{
    Stop();
    if (GetFileAttributesW(modelPath.c_str()) == INVALID_FILE_ATTRIBUTES)
    {
        Log("Depth: model not found: %s", Narrow(modelPath).c_str());
        m_failed = true;
        return false;
    }
    m_model = modelPath;
    m_device = dmlDeviceIndex;
    m_norm = norm;
    m_rawOut = rawOut;
    m_output = output;
    m_fixedW = 0;
    m_fixedH = 0;
    m_quit = false;
    m_failed = false;
    m_ready = false;
    m_busy = false;
    m_thread = std::thread(&DepthEngine::Run, this);
    return true;
}

void DepthEngine::Stop()
{
    if (m_thread.joinable())
    {
        {
            std::lock_guard<std::mutex> lk(m_mu);
            m_quit = true;
        }
        m_cv.notify_all();
        m_thread.join();
    }
    m_ready = false;
    m_busy = false;
    m_hasJob = false;
    m_hasResult = false;
}

bool DepthEngine::Submit(const uint8_t* rgba, size_t pitch, int w, int h, int64_t tag, bool keepRaw)
{
    if (!m_ready || w <= 0 || h <= 0) return false;
    {
        std::lock_guard<std::mutex> lk(m_mu);
        m_job.resize((size_t)w * h * 4);
        for (int y = 0; y < h; ++y)
            memcpy(&m_job[(size_t)y * w * 4], rgba + (size_t)y * pitch, (size_t)w * 4);
        m_jw = w;
        m_jh = h;
        m_jtag = tag;
        m_jkeep = keepRaw;
        m_hasJob = true;   // replaces a queued job that hasn't started yet
        m_jobWarm = false;
        m_busy = true;
    }
    m_cv.notify_one();
    return true;
}

void DepthEngine::Prewarm(int w, int h)
{
    if (w <= 0 || h <= 0) return;
    {
        std::lock_guard<std::mutex> lk(m_mu);
        if (m_hasJob) return;                      // a real picture is already waiting: that warms it up
        m_job.assign((size_t)w * h * 4, 128);      // plain grey
        m_jw = w;
        m_jh = h;
        m_jtag = -1;
        m_jkeep = false;
        m_hasJob = true;
        m_jobWarm = true;
        m_busy = true;
    }
    m_cv.notify_one();
}

void DepthEngine::ResetHistory()
{
    m_reset = true;
    std::lock_guard<std::mutex> lk(m_mu);
    m_hasResult = false;              // made before the reset: from the old game, model or settings
    m_result = DepthResult{};
}

bool DepthEngine::Take(DepthResult& out)
{
    std::lock_guard<std::mutex> lk(m_mu);
    if (!m_hasResult) return false;
    out = std::move(m_result);
    m_result = DepthResult{};
    m_hasResult = false;
    return true;
}

namespace
{
    typedef const OrtApiBase*(ORT_API_CALL* GetApiBaseFn)();
    typedef OrtStatus*(ORT_API_CALL* AppendDmlFn)(OrtSessionOptions*, int);

    HMODULE g_ort = nullptr;
    AppendDmlFn g_appendDml = nullptr;
    bool g_cpuOnly = false;   // bench: the CPU instead of DirectML

    std::mutex g_ortMu;

    void LoadRuntime()
    {
        std::lock_guard<std::mutex> lk(g_ortMu);
        if (g_ort) return;
        const std::wstring dir = ExeDir();
        // DirectML first, so onnxruntime.dll binds to this copy rather than Windows' older one.
        if (!LoadLibraryExW((dir + L"\\DirectML.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH) && !g_cpuOnly)
            throw std::runtime_error("DirectML.dll is missing beside StereoForge.exe (unzip the StereoForge release zip again)");
        HMODULE ort = LoadLibraryExW((dir + L"\\onnxruntime.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (!ort)
        {
            const DWORD e = GetLastError();
            if (GetFileAttributesW((dir + L"\\onnxruntime.dll").c_str()) == INVALID_FILE_ATTRIBUTES)
                throw std::runtime_error("onnxruntime.dll is missing beside StereoForge.exe (unzip the StereoForge release zip again)");
            throw std::runtime_error("onnxruntime.dll is there but Windows wouldn't load it (error " + std::to_string(e) + ")");
        }

        auto getBase = reinterpret_cast<GetApiBaseFn>(reinterpret_cast<void*>(GetProcAddress(ort, "OrtGetApiBase")));
        auto appendDml = reinterpret_cast<AppendDmlFn>(
            reinterpret_cast<void*>(GetProcAddress(ort, "OrtSessionOptionsAppendExecutionProvider_DML")));
        if (!getBase || (!appendDml && !g_cpuOnly))
            throw std::runtime_error("this onnxruntime.dll has no DirectML support (unzip the StereoForge release zip again)");

        const OrtApi* api = nullptr;
        for (int v = ORT_API_VERSION; v >= 16 && !api; --v) api = getBase()->GetApi(v);
        if (!api) throw std::runtime_error("onnxruntime.dll is too old (unzip the StereoForge release zip again)");
        Ort::InitApi(api);
        Log("Depth: ONNX Runtime %s loaded", getBase()->GetVersionString());
        g_ort = ort;
        g_appendDml = appendDml;
    }
}

void DepthEngine::SetCpuOnly(bool on) { g_cpuOnly = on; }

bool DepthEngine::LoadOrt(std::string& error)
{
    try { LoadRuntime(); return true; }
    catch (const std::exception& e) { error = e.what(); return false; }
}

void DepthEngine::Run()
{
    try
    {
        LoadRuntime();
        Log("Depth: creating environment (thread %lu)", GetCurrentThreadId());
        Ort::Env env(ORT_LOGGING_LEVEL_WARNING, "StereoForge");
        // The session is made for the exact picture size the first time a
        // picture arrives (and again if the size changes). With every size
        // fixed, ONNX Runtime folds away the model's shape bookkeeping and
        // DirectML compiles the whole network as one optimised graph, which
        // is many times faster than running it piece by piece.
        //
        // Models differ: Depth Anything V2 exports name their free sizes
        // "batch_size", "height" and "width"; others use other names (read
        // from the model and the session made again once if so), some have
        // a fixed size (the renderer is told: FixedSize), and some take and
        // give 16-bit floats.
        std::unique_ptr<Ort::Session> session;
        int sessionW = 0, sessionH = 0;
        std::string inName, outName;
        bool inHalf = false;
        bool inBytes = false;   // takes the picture as plain 0..255 bytes (the model normalises it itself)
        bool nhwc = false;      // pixels interleaved (1 x H x W x 3) instead of planes (1 x 3 x H x W)
        auto makeSession = [&](int w, int h) {
            std::vector<std::pair<std::string, int64_t>> overrides = {
                { "batch_size", 1 }, { "height", h }, { "width", w } };
            for (int attempt = 0; attempt < 2; ++attempt)
            {
                session.reset();
                Ort::SessionOptions so;
                so.DisableMemPattern();                                  // required by DirectML
                so.SetExecutionMode(ExecutionMode::ORT_SEQUENTIAL);      // required by DirectML
                so.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
                for (const auto& o : overrides)
                    Ort::ThrowOnError(Ort::GetApi().AddFreeDimensionOverrideByName(so, o.first.c_str(), o.second));
                if (!g_cpuOnly) Ort::ThrowOnError(g_appendDml(so, m_device));
                Log("Depth: preparing %s for %d x %d on %s %d", Narrow(m_model).c_str(), w, h, g_cpuOnly ? "the CPU, not GPU" : "GPU", m_device);
                const auto t0 = std::chrono::steady_clock::now();
                session = std::make_unique<Ort::Session>(env, m_model.c_str(), so);

                Ort::AllocatorWithDefaultOptions alloc;
                inName  = session->GetInputNameAllocated(0, alloc).get();
                outName = session->GetOutputNameAllocated(0, alloc).get();
                const auto tinfo = session->GetInputTypeInfo(0);
                const auto ts = tinfo.GetTensorTypeAndShapeInfo();
                inHalf = ts.GetElementType() == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16;
                inBytes = ts.GetElementType() == ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8;
                const std::vector<int64_t> shp = ts.GetShape();
                nhwc = shp.size() == 4 && shp[3] == 3 && shp[1] != 3;
                const std::vector<const char*> sym = ts.GetSymbolicDimensions();
                Log("Depth: model ready in %.1f s (input '%s' %s, output '%s')",
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(),
                    inName.c_str(), inBytes ? "8-bit" : inHalf ? "16-bit" : "32-bit", outName.c_str());
                if (nhwc) Log("Depth: this model takes its pixels interleaved (height x width x 3)");

                const int64_t fh = nhwc ? shp[1] : (shp.size() == 4 ? shp[2] : 0);
                const int64_t fw = nhwc ? shp[2] : (shp.size() == 4 ? shp[3] : 0);
                if (shp.size() == 4 && fh > 0 && fw > 0)
                {
                    m_fixedW = (int)fw;
                    m_fixedH = (int)fh;
                    if (m_fixedW != w || m_fixedH != h)
                        Log("Depth: this model only takes %d x %d; switching to that", m_fixedW.load(), m_fixedH.load());
                }

                // Free sizes under other names: make the session again with them fixed.
                bool added = false;
                const int64_t want[4] = { 1, nhwc ? h : 3, nhwc ? w : h, nhwc ? 3 : w };
                for (size_t i = 0; i < shp.size() && i < 4 && i < sym.size(); ++i)
                {
                    if (shp[i] > 0 || !sym[i] || !*sym[i]) continue;
                    const std::string n = sym[i];
                    bool known = false;
                    for (const auto& o : overrides) known |= o.first == n;
                    if (!known) { overrides.push_back({ n, want[i] }); added = true; }
                }
                if (!added) break;
                Log("Depth: fixing the model's sizes by its own names and preparing it again");
            }
            sessionW = m_fixedW > 0 ? m_fixedW.load() : w;
            sessionH = m_fixedH > 0 ? m_fixedH.load() : h;
        };
        bool firstRun = true;

        const Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);

        // Input normalisation, as each model was trained.
        float mean[3] = { 0.485f, 0.456f, 0.406f };   // ImageNet (Depth Anything)
        float sdev[3] = { 0.229f, 0.224f, 0.225f };
        if (m_norm == DepthNorm::Half) { for (int c = 0; c < 3; ++c) { mean[c] = 0.5f; sdev[c] = 0.5f; } }   // (models trained with 0.5 / 0.5)
        if (m_norm == DepthNorm::Unit) { for (int c = 0; c < 3; ++c) { mean[c] = 0.0f; sdev[c] = 1.0f; } }   // YOLO
        float lut[3][256];
        for (int c = 0; c < 3; ++c)
            for (int v = 0; v < 256; ++v)
                lut[c][v] = (v / 255.0f - mean[c]) / sdev[c];

        uint16_t lutHalf[3][256];
        for (int c = 0; c < 3; ++c)
            for (int v = 0; v < 256; ++v)
                lutHalf[c][v] = FloatToHalf(lut[c][v]);

        std::vector<float> input, output;
        std::vector<uint16_t> inputHalf;
        std::vector<uint8_t> bytes;
        std::vector<uint8_t> job;
        m_ready = true;

        for (;;)
        {
            int w = 0, h = 0;
            int64_t tag = -1;
            bool warm = false, keep = false;
            {
                std::unique_lock<std::mutex> lk(m_mu);
                m_cv.wait(lk, [&] { return m_quit.load() || m_hasJob; });
                if (m_quit) break;
                job.swap(m_job);
                w = m_jw;
                h = m_jh;
                tag = m_jtag;
                keep = m_jkeep;
                warm = m_jobWarm;
                m_jobWarm = false;
                m_hasJob = false;
            }

            if (m_fixedW > 0 && (w != m_fixedW || h != m_fixedH))
            {
                // A picture of the wrong size for a fixed-size model: skip it,
                // the renderer sends the right size from now on.
                std::lock_guard<std::mutex> lk(m_mu);
                m_busy = m_hasJob;
                continue;
            }
            if (!session || w != sessionW || h != sessionH) { makeSession(w, h); firstRun = true; }
            if (m_fixedW > 0 && (w != m_fixedW || h != m_fixedH))
            {
                std::lock_guard<std::mutex> lk(m_mu);
                m_busy = m_hasJob;
                continue;
            }
            const char* inNames[]  = { inName.c_str() };
            const char* outNames[] = { outName.c_str() };

            const size_t plane = (size_t)w * h;
            const int64_t shape[4] = { 1, nhwc ? h : 3, nhwc ? w : h, nhwc ? 3 : w };
            Ort::Value in{ nullptr };
            if (inBytes)
            {
                bytes.resize(plane * 3);
                for (size_t i = 0; i < plane; ++i)
                    for (int c = 0; c < 3; ++c)
                        bytes[nhwc ? i * 3 + c : c * plane + i] = job[i * 4 + c];
                in = Ort::Value::CreateTensor(mem, bytes.data(), bytes.size(), shape, 4, ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8);
            }
            else if (nhwc)
            {
                // Interleaved floats (16- or 32-bit), normalised as the model was trained.
                if (inHalf) inputHalf.resize(plane * 3); else input.resize(plane * 3);
                for (size_t i = 0; i < plane; ++i)
                    for (int c = 0; c < 3; ++c)
                    {
                        const uint8_t v = job[i * 4 + c];
                        if (inHalf) inputHalf[i * 3 + c] = lutHalf[c][v]; else input[i * 3 + c] = lut[c][v];
                    }
                if (inHalf)
                    in = Ort::Value::CreateTensor(mem, inputHalf.data(), inputHalf.size() * sizeof(uint16_t), shape, 4,
                                                  ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16);
                else
                    in = Ort::Value::CreateTensor<float>(mem, input.data(), input.size(), shape, 4);
            }
            else if (inHalf)
            {
                inputHalf.resize(plane * 3);
                uint16_t* R = inputHalf.data();
                uint16_t* G = R + plane;
                uint16_t* B = G + plane;
                for (size_t i = 0; i < plane; ++i)
                {
                    const uint8_t* p = &job[i * 4];
                    R[i] = lutHalf[0][p[0]];
                    G[i] = lutHalf[1][p[1]];
                    B[i] = lutHalf[2][p[2]];
                }
                in = Ort::Value::CreateTensor(mem, inputHalf.data(), inputHalf.size() * sizeof(uint16_t), shape, 4,
                                              ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16);
            }
            else
            {
                input.resize(plane * 3);
                float* R = input.data();
                float* G = R + plane;
                float* B = G + plane;
                for (size_t i = 0; i < plane; ++i)
                {
                    const uint8_t* p = &job[i * 4];
                    R[i] = lut[0][p[0]];
                    G[i] = lut[1][p[1]];
                    B[i] = lut[2][p[2]];
                }
                in = Ort::Value::CreateTensor<float>(mem, input.data(), input.size(), shape, 4);
            }

            const auto t0 = std::chrono::steady_clock::now();
            auto outs = session->Run(Ort::RunOptions{ nullptr }, inNames, &in, 1, outNames, 1);
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (warm)
            {
                Log("Depth: warmed up for %d x %d in %.0f ms, ready for the game", w, h, ms);
                firstRun = false;
                std::lock_guard<std::mutex> lk(m_mu);
                m_busy = m_hasJob;
                continue;
            }

            const auto info = outs[0].GetTensorTypeAndShapeInfo();
            const auto oshape = info.GetShape();
            if (oshape.size() < 2) throw std::runtime_error("unexpected depth output shape");
            const int oh = (int)oshape[oshape.size() - 2];
            const int ow = (int)oshape[oshape.size() - 1];
            const float* raw = nullptr;
            if (info.GetElementType() == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16)
            {
                const uint16_t* hp = static_cast<const uint16_t*>(outs[0].GetTensorRawData());
                output.resize((size_t)ow * oh);
                for (size_t i = 0; i < output.size(); ++i)
                {
                    const float v = HalfToFloat(hp[i]);
                    output[i] = std::isfinite(v) ? v : 0.0f;
                }
                raw = output.data();
            }
            else
            {
                // 32-bit output: a bad pixel (NaN or infinity) would upset the
                // depth range for the whole picture, so it's zeroed like the 16-bit ones.
                const float* fp = outs[0].GetTensorData<float>();
                output.resize((size_t)ow * oh);
                for (size_t i = 0; i < output.size(); ++i) output[i] = std::isfinite(fp[i]) ? fp[i] : 0.0f;
                raw = output.data();
            }

            if (m_output == DepthOutput::Depth)
            {
                // Distance (bigger = farther): turn it into disparity (bigger = nearer),
                // which is what the eyes' shift is proportional to.
                for (float& v : output) v = (std::isfinite(v) && v > 1e-4f) ? 1.0f / v : 0.0f;
                raw = output.data();
            }

            DepthResult r;
            r.w = ow;
            r.h = oh;
            if (m_rawOut)
                r.depth.assign(raw, raw + (size_t)ow * oh);
            else
            {
                r.depth.resize((size_t)ow * oh);
                PostProcess(raw, ow, oh, job.data(), w, h, r.depth);
                if (keep) r.raw.assign(raw, raw + (size_t)ow * oh);
                r.lo = m_lo;
                r.hi = m_hi;
                r.cut = m_lastCut;
            }
            r.gw = w;
            r.gh = h;
            r.guide = std::move(job);   // not needed again: saves copying the picture
            r.ms = ms;
            r.tag = tag;

            if (firstRun)
            {
                Log("Depth: first run %.0f ms (includes DirectML warm-up)", ms);
                firstRun = false;
            }
            else
            {
                const double prev = m_avgMs.load();
                m_avgMs = prev <= 0.0 ? ms : prev * 0.9 + ms * 0.1;
            }

            {
                std::lock_guard<std::mutex> lk(m_mu);
                m_result = std::move(r);
                m_hasResult = true;
                ++m_results;
                m_busy = m_hasJob;   // still busy if the next picture is already waiting
            }
        }
    }
    catch (const Ort::Exception& e)
    {
        Log("Depth: ONNX Runtime error: %s", e.what());
        m_failed = true;
    }
    catch (const std::exception& e)
    {
        Log("Depth: error: %s", e.what());
        m_failed = true;
    }
    m_ready = false;
    m_busy = false;
}

// Depth Anything gives relative inverse depth (bigger = nearer) with no fixed
// scale, and its range wanders from frame to frame. Map it to 0..1 using a
// robust range that moves slowly, then blend with the previous map, unless the
// scene has cut, so the 3D does not pump or flicker.
void DepthEngine::PostProcess(const float* raw, int w, int h, const uint8_t* guide, int gw, int gh, std::vector<float>& out)
{
    const size_t n = (size_t)w * h;

    // The picture's colour at each depth pixel (nearest sample), so smoothing
    // can tell where the picture itself changed.
    m_col.resize(n * 3);
    const bool haveCol = guide && gw > 0 && gh > 0;
    if (haveCol)
        for (int y = 0; y < h; ++y)
        {
            const int gy = std::min(gh - 1, (int)(((y + 0.5f) * gh) / h));
            for (int x = 0; x < w; ++x)
            {
                const int gx = std::min(gw - 1, (int)(((x + 0.5f) * gw) / w));
                const uint8_t* p = guide + ((size_t)gy * gw + gx) * 4;
                uint8_t* c = &m_col[((size_t)y * w + x) * 3];
                c[0] = p[0]; c[1] = p[1]; c[2] = p[2];
            }
        }
    const size_t stride = 7;

    m_sample.clear();
    for (size_t i = 0; i < n; i += stride) m_sample.push_back(raw[i]);
    auto pct = [&](float q) {
        const size_t k = (size_t)(q * (float)(m_sample.size() - 1));
        std::nth_element(m_sample.begin(), m_sample.begin() + (ptrdiff_t)k, m_sample.end());
        return m_sample[k];
    };
    const float p02 = pct(0.02f);
    const float p98 = pct(0.98f);

    const bool fresh = m_reset.exchange(false) || !m_haveRange || m_prev.size() != n;
    m_lastCut = fresh;
    if (fresh) { m_lo = p02; m_hi = p98; m_haveRange = true; }
    else
    {
        // Range lock against "breathing": small wobbles of the model's range
        // (within 6% of it) are ignored; when the scene really reaches further
        // the range widens quickly, so nothing gets clipped flat; it narrows
        // again only slowly (about two seconds), so depth doesn't pulse.
        const float range = std::max(m_hi - m_lo, 1e-6f);
        const float dead = 0.06f * range;
        auto follow = [&](float& edge, float target, bool widening) {
            const float d = target - edge;
            if (std::fabs(d) <= dead) return;
            const float beyond = d > 0 ? d - dead : d + dead;
            edge += beyond * (widening ? 0.3f : 0.01f);
        };
        follow(m_lo, p02, p02 < m_lo);
        follow(m_hi, p98, p98 > m_hi);
    }

    const float curve = m_curve.load();
    auto normalise = [&]() {
        const float range = std::max(m_hi - m_lo, 1e-6f);
        for (size_t i = 0; i < n; ++i)
        {
            float v = std::clamp((raw[i] - m_lo) / range, 0.0f, 1.0f);
            if (curve != 1.0f) v = std::pow(v, curve);
            out[i] = v;
        }
    };
    normalise();

    const float t = m_temporal.load();
    if (!fresh && t > 0.0f)
    {
        double diff = 0.0;
        size_t count = 0;
        for (size_t i = 0; i < n; i += stride) { diff += std::fabs(out[i] - m_prev[i]); ++count; }
        diff /= (double)std::max<size_t>(count, 1);
        if (diff < 0.15)
        {
            const bool useCol = haveCol && m_prevCol.size() == m_col.size();
            // Edge-aware: where a pixel's depth really changed (the edge of
            // something moving) the new depth goes straight through, so
            // edges don't trail behind motion; small wobbles are smoothed.
            for (size_t i = 0; i < n; ++i)
            {
                float keep = t * std::clamp(1.0f - std::fabs(out[i] - m_prev[i]) * 4.0f, 0.0f, 1.0f);
                if (useCol)
                {
                    // Colour-aware: where the picture changed here (something
                    // moved) the old depth is dropped even if the model was
                    // slow to follow, so depth doesn't trail behind motion.
                    const uint8_t* c = &m_col[i * 3];
                    const uint8_t* q = &m_prevCol[i * 3];
                    const int dc = std::max({ std::abs(c[0] - q[0]), std::abs(c[1] - q[1]), std::abs(c[2] - q[2]) });
                    keep *= std::clamp(1.0f - (float)dc * (5.0f / 255.0f), 0.0f, 1.0f);
                }
                out[i] = m_prev[i] * keep + out[i] * (1.0f - keep);
            }
        }
        else
        {
            m_lo = p02;   // scene cut: start afresh
            m_hi = p98;
            m_lastCut = true;
            normalise();
        }
    }
    m_prev = out;
    if (haveCol) m_prevCol = m_col; else m_prevCol.clear();
}
