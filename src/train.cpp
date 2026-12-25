#include "train.h"
#include "config.h"   // Log

#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <thread>

using Microsoft::WRL::ComPtr;

namespace
{
    std::atomic<int> g_saved{ 0 }, g_withDepth{ 0 }, g_skipped{ 0 }, g_busy{ 0 };
    std::mutex g_thumbLock;
    std::vector<float> g_lastThumb;   // the last saved frame, tiny and grey, to spot near-duplicates

    const UINT kMaxW = 1920;          // big enough for labelling, small enough to keep thousands
    const int kThumbW = 64, kThumbH = 36;

    float Half(uint16_t h)
    {
        const uint32_t sign = (h & 0x8000u) << 16, exp = (h >> 10) & 0x1F, man = h & 0x3FF;
        uint32_t f;
        if (exp == 0) { if (!man) f = sign; else { float v = std::ldexp((float)man, -24); return (h & 0x8000) ? -v : v; } }
        else if (exp == 31) f = sign | 0x7F800000u | (man << 13);
        else f = sign | ((exp + 112) << 23) | (man << 13);
        float out;
        memcpy(&out, &f, 4);
        return out;
    }

    // Box-filter shrink of BGRA to BGR (w2 x h2).
    std::vector<BYTE> Shrink(const std::vector<BYTE>& src, UINT w, UINT h, UINT w2, UINT h2)
    {
        std::vector<BYTE> out((size_t)w2 * h2 * 3);
        for (UINT y = 0; y < h2; ++y)
        {
            const UINT y0 = (UINT)((uint64_t)y * h / h2), y1 = std::max(y0 + 1, (UINT)((uint64_t)(y + 1) * h / h2));
            for (UINT x = 0; x < w2; ++x)
            {
                const UINT x0 = (UINT)((uint64_t)x * w / w2), x1 = std::max(x0 + 1, (UINT)((uint64_t)(x + 1) * w / w2));
                uint32_t b = 0, g = 0, r = 0, n = 0;
                for (UINT yy = y0; yy < y1; ++yy)
                {
                    const BYTE* p = &src[((size_t)yy * w + x0) * 4];
                    for (UINT xx = x0; xx < x1; ++xx, p += 4) { b += p[0]; g += p[1]; r += p[2]; ++n; }
                }
                BYTE* o = &out[((size_t)y * w2 + x) * 3];
                o[0] = (BYTE)(b / n); o[1] = (BYTE)(g / n); o[2] = (BYTE)(r / n);
            }
        }
        return out;
    }

    std::vector<float> Thumb(const std::vector<BYTE>& bgr, UINT w, UINT h)
    {
        std::vector<float> t((size_t)kThumbW * kThumbH, 0.0f);
        for (int y = 0; y < kThumbH; ++y)
            for (int x = 0; x < kThumbW; ++x)
            {
                const UINT sx = (UINT)((x + 0.5f) * w / kThumbW), sy = (UINT)((y + 0.5f) * h / kThumbH);
                const BYTE* p = &bgr[((size_t)sy * w + sx) * 3];
                t[(size_t)y * kThumbW + x] = 0.114f * p[0] + 0.587f * p[1] + 0.299f * p[2];
            }
        return t;
    }

    bool Write(const std::wstring& path, const GUID& container, const GUID& format, UINT w, UINT h, UINT stride,
               const BYTE* data, float jpegQuality)
    {
        ComPtr<IWICImagingFactory> factory;
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapEncoder> enc;
        ComPtr<IWICBitmapFrameEncode> frame;
        ComPtr<IPropertyBag2> props;
        HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.GetAddressOf()));
        if (SUCCEEDED(hr)) hr = factory->CreateStream(stream.GetAddressOf());
        if (SUCCEEDED(hr)) hr = stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE);
        if (SUCCEEDED(hr)) hr = factory->CreateEncoder(container, nullptr, enc.GetAddressOf());
        if (SUCCEEDED(hr)) hr = enc->Initialize(stream.Get(), WICBitmapEncoderNoCache);
        if (SUCCEEDED(hr)) hr = enc->CreateNewFrame(frame.GetAddressOf(), props.GetAddressOf());
        if (SUCCEEDED(hr) && jpegQuality > 0.0f && props)
        {
            PROPBAG2 opt{};
            opt.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
            VARIANT v;
            VariantInit(&v);
            v.vt = VT_R4;
            v.fltVal = jpegQuality;
            props->Write(1, &opt, &v);
        }
        if (SUCCEEDED(hr)) hr = frame->Initialize(props.Get());
        if (SUCCEEDED(hr)) hr = frame->SetSize(w, h);
        WICPixelFormatGUID pf = format;
        if (SUCCEEDED(hr)) hr = frame->SetPixelFormat(&pf);
        if (SUCCEEDED(hr) && pf != format) hr = E_FAIL;
        if (SUCCEEDED(hr)) hr = frame->WritePixels(h, stride, stride * h, const_cast<BYTE*>(data));
        if (SUCCEEDED(hr)) hr = frame->Commit();
        if (SUCCEEDED(hr)) hr = enc->Commit();
        return SUCCEEDED(hr);
    }

    void Work(std::wstring folder, std::vector<BYTE> bgra, UINT w, UINT h, std::vector<uint16_t> depth, UINT dw, UINT dh, bool gameDepth)
    {
        const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const UINT w2 = std::min(w, kMaxW);
        const UINT h2 = std::max(1u, (UINT)std::lround((double)h * w2 / w));
        const std::vector<BYTE> bgr = Shrink(bgra, w, h, w2, h2);
        bgra.clear();
        bgra.shrink_to_fit();

        // Near-duplicates (a menu, standing still, a paused video) teach the
        // model nothing new: left out.
        bool dup = false;
        {
            const std::vector<float> t = Thumb(bgr, w2, h2);
            std::lock_guard<std::mutex> lock(g_thumbLock);
            if (g_lastThumb.size() == t.size())
            {
                double d = 0.0;
                for (size_t i = 0; i < t.size(); ++i) d += std::fabs(t[i] - g_lastThumb[i]);
                dup = d / t.size() < 3.0;   // mean difference under 3 of 255
            }
            if (!dup) g_lastThumb = t;
        }
        if (dup) ++g_skipped;
        else
        {
            CreateDirectoryW(folder.c_str(), nullptr);
            SYSTEMTIME st;
            GetLocalTime(&st);
            wchar_t name[64];
            swprintf_s(name, L"\\%04d%02d%02d_%02d%02d%02d_%03d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
                       st.wMilliseconds);
            const std::wstring base = folder + name;
            bool ok = Write(base + L".jpg", GUID_ContainerFormatJpeg, GUID_WICPixelFormat24bppBGR, w2, h2, w2 * 3, bgr.data(), 0.95f);
            if (ok && gameDepth && !depth.empty() && dw && dh)
            {
                // The game's own depth, 16-bit, at the picture's size (nearest
                // sample: no blending across edges). Brighter = nearer.
                std::vector<uint16_t> d16((size_t)w2 * h2);
                for (UINT y = 0; y < h2; ++y)
                {
                    const UINT sy = std::min(dh - 1, (UINT)((y + 0.5) * dh / h2));
                    for (UINT x = 0; x < w2; ++x)
                    {
                        const UINT sx = std::min(dw - 1, (UINT)((x + 0.5) * dw / w2));
                        d16[(size_t)y * w2 + x] = (uint16_t)std::lround(std::clamp(Half(depth[(size_t)sy * dw + sx]), 0.0f, 1.0f) * 65535.0f);
                    }
                }
                if (Write(base + L"_gamedepth.png", GUID_ContainerFormatPng, GUID_WICPixelFormat16bppGray, w2, h2, w2 * 2,
                          reinterpret_cast<const BYTE*>(d16.data()), 0.0f))
                    ++g_withDepth;
            }
            if (ok)
            {
                const int n = ++g_saved;
                if (n == 1 || n % 50 == 0)
                    Log("Training frames: %d saved this session (%d with the game's own depth, %d near-duplicates left out)", n,
                        g_withDepth.load(), g_skipped.load());
            }
            else Log("Training frames: couldn't write %ls.jpg", base.c_str());
        }
        if (SUCCEEDED(co)) CoUninitialize();
        --g_busy;
    }
}

namespace Training
{
    bool Submit(const std::wstring& folder, std::vector<BYTE> bgra, UINT w, UINT h,
                std::vector<uint16_t> depthHalf, UINT dw, UINT dh, bool gameDepth)
    {
        if (!w || !h || bgra.size() < (size_t)w * h * 4) return false;
        if (g_busy.load() >= 2) return false;
        ++g_busy;
        try
        {
            std::thread(Work, folder, std::move(bgra), w, h, std::move(depthHalf), dw, dh, gameDepth).detach();
        }
        catch (...)
        {
            --g_busy;
            return false;
        }
        return true;
    }

    int Saved() { return g_saved.load(); }
    int WithDepth() { return g_withDepth.load(); }
    int Skipped() { return g_skipped.load(); }
}
