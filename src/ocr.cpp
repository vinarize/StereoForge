#include "ocr.h"
#include <atomic>
#include <filesystem>
#include <fstream>

#ifdef SF_OCR_TEST
// A native build for testing on the development machine (links ONNX Runtime directly).
#include <dlfcn.h>
#define ORT_API_MANUAL_INIT
#include <onnxruntime_cxx_api.h>
#else
#include "depth.h"
#include <windows.h>
#define ORT_API_MANUAL_INIT
#if defined(__MINGW32__) && !defined(_stdcall)
#define _stdcall __stdcall
#endif
#include <onnxruntime_cxx_api.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <thread>
#include <iterator>
#include <utility>
#include <cstdint>

const wchar_t* const OfflineOcr::kFiles[5] = { L"ocr_det.onnx", L"ocr_rec_ja.onnx", L"ocr_rec_v5.onnx", L"ocr_dict_ja.txt", L"ocr_dict_v5.txt" };
const wchar_t* const OfflineOcr::kKoreanFiles[2] = { L"ocr_rec_ko.onnx", L"ocr_dict_ko.txt" };
const wchar_t* const OfflineOcr::kV6Files[2] = { L"ocr_rec_v6.onnx", L"ocr_dict_v6.yml" };

namespace
{
    std::wstring Utf8ToWide(const std::string& s)
    {
        std::wstring o;
        for (size_t i = 0; i < s.size();)
        {
            const unsigned char c = (unsigned char)s[i];
            uint32_t cp = 0;
            int n = 0;
            if (c < 0x80) { cp = c; n = 1; }
            else if ((c >> 5) == 6) { cp = c & 0x1F; n = 2; }
            else if ((c >> 4) == 14) { cp = c & 0x0F; n = 3; }
            else if ((c >> 3) == 30) { cp = c & 0x07; n = 4; }
            else { ++i; continue; }
            if (i + n > s.size()) break;
            for (int k = 1; k < n; ++k) cp = (cp << 6) | ((unsigned char)s[i + k] & 0x3F);
            i += n;
            if (sizeof(wchar_t) == 2 && cp >= 0x10000) { cp -= 0x10000; o += (wchar_t)(0xD800 + (cp >> 10)); o += (wchar_t)(0xDC00 + (cp & 0x3FF)); }
            else o += (wchar_t)cp;
        }
        return o;
    }

    // PP-OCRv5 reads Chinese too, so it sometimes gives a simplified Chinese form; Japanese
    // games use the Japanese form (决 -> 決, 动 -> 動, 难 -> 難 ...).
    const std::pair<uint16_t, uint16_t> kToJapanese[] = { { 0x4E1A, 0x696D }, { 0x4E1C, 0x6771 }, { 0x4E50, 0x697D }, { 0x4E60, 0x7FD2 }, { 0x4E66, 0x66F8 }, { 0x4E70, 0x8CB7 }, { 0x4E9A, 0x4E9C }, { 0x4EEC, 0x5011 }, { 0x4EF7, 0x4FA1 }, { 0x4F20, 0x4F1D }, { 0x4FA7, 0x5074 }, { 0x5173, 0x95A2 }, { 0x519B, 0x8ECD }, { 0x519C, 0x8FB2 }, { 0x51B3, 0x6C7A }, { 0x51C6, 0x6E96 }, { 0x51FB, 0x6483 }, { 0x521A, 0x525B }, { 0x5251, 0x5263 }, { 0x5267, 0x5287 }, { 0x52A8, 0x52D5 }, { 0x52B3, 0x52B4 }, { 0x52BF, 0x52E2 }, { 0x534E, 0x83EF }, { 0x5355, 0x5358 }, { 0x5356, 0x58F2 }, { 0x536B, 0x885B }, { 0x5386, 0x6B74 }, { 0x538B, 0x5727 }, { 0x53BF, 0x770C }, { 0x53D1, 0x767A }, { 0x53D8, 0x5909 }, { 0x5417, 0x55CE }, { 0x5458, 0x54E1 }, { 0x54CD, 0x97FF }, { 0x56E2, 0x56E3 }, { 0x56FE, 0x56F3 }, { 0x573A, 0x5834 }, { 0x574F, 0x58CA }, { 0x5904, 0x51E6 }, { 0x5907, 0x5099 }, { 0x591F, 0x5920 }, { 0x5934, 0x982D }, { 0x593A, 0x596A }, { 0x5B9E, 0x5B9F }, { 0x5BAB, 0x5BAE }, { 0x5BF9, 0x5BFE }, { 0x5C14, 0x723E }, { 0x5C42, 0x5C64 }, { 0x5C81, 0x6B73 }, { 0x5C9B, 0x5CF6 }, { 0x5E01, 0x5E63 }, { 0x5E08, 0x5E2B }, { 0x5E10, 0x5E33 }, { 0x5E26, 0x5E2F }, { 0x5E2E, 0x5E47 }, { 0x5E7F, 0x5E83 }, { 0x5E86, 0x6176 }, { 0x5E93, 0x5EAB }, { 0x5E94, 0x5FDC }, { 0x5E9F, 0x5EC3 }, { 0x5F00, 0x958B }, { 0x5F20, 0x5F35 }, { 0x5F39, 0x5F3E }, { 0x5F52, 0x5E30 }, { 0x5F55, 0x9332 }, { 0x5F7B, 0x5FB9 }, { 0x5FC6, 0x61B6 }, { 0x5FE7, 0x6182 }, { 0x6000, 0x61D0 }, { 0x6001, 0x614B }, { 0x603B, 0x7DCF }, { 0x6076, 0x60AA }, { 0x60CA, 0x9A5A }, { 0x620F, 0x622F }, { 0x6218, 0x6226 }, { 0x6237, 0x6238 }, { 0x6251, 0x64B2 }, { 0x62A4, 0x8B77 }, { 0x62A5, 0x5831 }, { 0x62E5, 0x64C1 }, { 0x62E9, 0x629E }, { 0x6325, 0x63EE }, { 0x635F, 0x640D }, { 0x6362, 0x63DB }, { 0x6444, 0x64AE }, { 0x654C, 0x6575 }, { 0x65E0, 0x7121 }, { 0x65F6, 0x6642 }, { 0x663E, 0x9855 }, { 0x6653, 0x6681 }, { 0x673A, 0x6A5F }, { 0x6740, 0x6BBA }, { 0x6743, 0x6A29 }, { 0x6781, 0x6975 }, { 0x6784, 0x69CB }, { 0x67AA, 0x69CD }, { 0x6837, 0x69D8 }, { 0x6865, 0x6A4B }, { 0x68C0, 0x691C }, { 0x6B22, 0x6B53 }, { 0x6BC1, 0x6BC0 }, { 0x6C14, 0x6C17 }, { 0x6D4E, 0x6E08 }, { 0x6E10, 0x6F38 }, { 0x6EE1, 0x6E80 }, { 0x706D, 0x6EC5 }, { 0x7075, 0x970A }, { 0x70BC, 0x932C }, { 0x70ED, 0x71B1 }, { 0x7231, 0x611B }, { 0x730E, 0x731F }, { 0x73AF, 0x74B0 }, { 0x73B0, 0x73FE }, { 0x7545, 0x66A2 }, { 0x7597, 0x7642 }, { 0x76D1, 0x76E3 }, { 0x76D6, 0x84CB }, { 0x76D8, 0x76E4 }, { 0x7801, 0x78BC }, { 0x7816, 0x78DA }, { 0x786E, 0x78BA }, { 0x79CD, 0x7A2E }, { 0x79EF, 0x7A4D }, { 0x7A33, 0x7A4F }, { 0x7A77, 0x7AAE }, { 0x7ADE, 0x7AF6 }, { 0x7B14, 0x7B46 }, { 0x7B7E, 0x7C3D }, { 0x7B80, 0x7C21 }, { 0x7C7B, 0x985E }, { 0x7CAE, 0x7CE7 }, { 0x7D27, 0x7DCA }, { 0x7EA2, 0x7D05 }, { 0x7EA6, 0x7D04 }, { 0x7EA7, 0x7D1A }, { 0x7EAA, 0x7D00 }, { 0x7EAF, 0x7D14 }, { 0x7EB3, 0x7D0D }, { 0x7EB8, 0x7D19 }, { 0x7EBF, 0x7DDA }, { 0x7EC3, 0x7DF4 }, { 0x7EC4, 0x7D44 }, { 0x7EC6, 0x7D30 }, { 0x7EC8, 0x7D42 }, { 0x7ECD, 0x7D39 }, { 0x7ECF, 0x7D4C }, { 0x7ED1, 0x7E1B }, { 0x7ED3, 0x7D50 }, { 0x7EDD, 0x7D76 }, { 0x7EDF, 0x7D71 }, { 0x7EE7, 0x7D99 }, { 0x7EE9, 0x7E3E }, { 0x7EED, 0x7D9A }, { 0x7EF4, 0x7DAD }, { 0x7F51, 0x7DB2 }, { 0x7F57, 0x7F85 }, { 0x804C, 0x8077 }, { 0x8054, 0x806F }, { 0x8083, 0x7C9B }, { 0x80DC, 0x52DD }, { 0x8111, 0x8133 }, { 0x8138, 0x9854 }, { 0x8230, 0x8266 }, { 0x827A, 0x82B8 }, { 0x8282, 0x7BC0 }, { 0x8350, 0x85A6 }, { 0x836F, 0x85AC }, { 0x83B7, 0x7372 }, { 0x8425, 0x55B6 }, { 0x867D, 0x96D6 }, { 0x8865, 0x88DC }, { 0x89C1, 0x898B }, { 0x89C2, 0x89B3 }, { 0x89C4, 0x898F }, { 0x89C6, 0x8996 }, { 0x89C8, 0x89A7 }, { 0x89C9, 0x899A }, { 0x8BA4, 0x8A8D }, { 0x8BAD, 0x8A13 }, { 0x8BAF, 0x8A0A }, { 0x8BB0, 0x8A18 }, { 0x8BB2, 0x8B1B }, { 0x8BB8, 0x8A31 }, { 0x8BBA, 0x8AD6 }, { 0x8BBE, 0x8A2D }, { 0x8BC1, 0x8A3C }, { 0x8BC6, 0x8B58 }, { 0x8BC9, 0x8A34 }, { 0x8BCD, 0x8A5E }, { 0x8BD1, 0x8A33 }, { 0x8BD5, 0x8A66 }, { 0x8BDD, 0x8A71 }, { 0x8BE2, 0x8A62 }, { 0x8BE5, 0x8A72 }, { 0x8BEF, 0x8AA4 }, { 0x8BF4, 0x8AAC }, { 0x8BF7, 0x8ACB }, { 0x8BFB, 0x8AAD }, { 0x8BFE, 0x8AB2 }, { 0x8C01, 0x8AB0 }, { 0x8C03, 0x8ABF }, { 0x8C08, 0x8AC7 }, { 0x8C22, 0x8B1D }, { 0x8D1F, 0x8CA0 }, { 0x8D25, 0x6557 }, { 0x8D27, 0x8CA8 }, { 0x8D28, 0x8CEA }, { 0x8D2D, 0x8CFC }, { 0x8D39, 0x8CBB }, { 0x8D44, 0x8CC7 }, { 0x8D5B, 0x8CFD }, { 0x8D5E, 0x8CDB }, { 0x8F66, 0x8ECA }, { 0x8F6C, 0x8EE2 }, { 0x8F6E, 0x8F2A }, { 0x8F6F, 0x8EDF }, { 0x8F7B, 0x8EFD }, { 0x8F86, 0x8F0C }, { 0x8F93, 0x8F38 }, { 0x8FB9, 0x8FBA }, { 0x8FBE, 0x9054 }, { 0x8FC7, 0x904E }, { 0x8FD0, 0x904B }, { 0x8FD8, 0x9084 }, { 0x8FD9, 0x9019 }, { 0x8FDB, 0x9032 }, { 0x8FDC, 0x9060 }, { 0x8FDE, 0x9023 }, { 0x8FDF, 0x9045 }, { 0x9002, 0x9069 }, { 0x9009, 0x9078 }, { 0x9012, 0x9013 }, { 0x903B, 0x908F }, { 0x9057, 0x907A }, { 0x91CA, 0x91C8 }, { 0x949F, 0x9418 }, { 0x94A2, 0x92FC }, { 0x94A5, 0x9375 }, { 0x94C1, 0x9244 }, { 0x94F6, 0x9280 }, { 0x9519, 0x932F }, { 0x952E, 0x9375 }, { 0x955C, 0x93E1 }, { 0x957F, 0x9577 }, { 0x95E8, 0x9580 }, { 0x95EA, 0x9583 }, { 0x95ED, 0x9589 }, { 0x95EE, 0x554F }, { 0x95F2, 0x9591 }, { 0x95F4, 0x9593 }, { 0x961F, 0x968A }, { 0x9636, 0x968E }, { 0x9645, 0x969B }, { 0x9646, 0x9678 }, { 0x9669, 0x967A }, { 0x9690, 0x96A0 }, { 0x96BE, 0x96E3 }, { 0x9875, 0x9801 }, { 0x9876, 0x9802 }, { 0x9879, 0x9805 }, { 0x987A, 0x9806 }, { 0x987B, 0x9808 }, { 0x9884, 0x9810 }, { 0x9886, 0x9818 }, { 0x9891, 0x983B }, { 0x9898, 0x984C }, { 0x989C, 0x9854 }, { 0x98CE, 0x98A8 }, { 0x98DE, 0x98DB }, { 0x996D, 0x98EF }, { 0x9A6C, 0x99AC }, { 0x9A71, 0x99C6 }, { 0x9A8C, 0x9A13 }, { 0x9A91, 0x9A0E }, { 0x9C7C, 0x9B5A }, { 0x9E1F, 0x9CE5 }, { 0x9F99, 0x7ADC } };
    void JapaneseForms(std::wstring& t)
    {
        for (wchar_t& c : t)
        {
            const auto it = std::lower_bound(std::begin(kToJapanese), std::end(kToJapanese), std::make_pair((uint16_t)c, (uint16_t)0));
            if (it != std::end(kToJapanese) && it->first == (uint16_t)c) c = (wchar_t)it->second;
        }
    }

#ifdef SF_OCR_TEST
    std::string NarrowPath(const std::wstring& w)
    {
        std::string o;
        for (wchar_t c : w) o += (char)(c < 128 ? c : '?');
        return o;
    }
#endif

    // The characters a recogniser can output: index 0 is "nothing here" (CTC blank), then
    // the dictionary's lines, then a space.
    bool LoadDict(const std::wstring& path, std::vector<std::wstring>& chars)
    {
#ifdef SF_OCR_TEST
        std::ifstream f(NarrowPath(path), std::ios::binary);
#else
        std::ifstream f(path.c_str(), std::ios::binary);
#endif
        if (!f) return false;
        chars.clear();
        chars.push_back(L"");
        std::string line;
        // A .yml (PaddleOCR's inference.yml): the list under character_dict:, one "  - x" a line
        // ('x' when quoted, '' for a quote). Otherwise one character a line.
        const bool yml = path.size() > 4 && path.compare(path.size() - 4, 4, L".yml") == 0;
        bool inDict = !yml;
        while (std::getline(f, line))
        {
            while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
            if (yml)
            {
                if (!inDict) { if (line.find("character_dict:") != std::string::npos) inDict = true; continue; }
                if (line.compare(0, 4, "  - ") != 0) break;
                std::string v = line.substr(4);
                if (v.size() >= 2 && v.front() == '\'' && v.back() == '\'')
                {
                    v = v.substr(1, v.size() - 2);
                    for (size_t p = 0; (p = v.find("''", p)) != std::string::npos; ++p) v.erase(p, 1);
                }
                chars.push_back(Utf8ToWide(v));
                continue;
            }
            chars.push_back(Utf8ToWide(line));
        }
        chars.push_back(L" ");
        return chars.size() > 10;
    }

    // Bilinear sample of a BGRA picture's channel at (x, y), 0..255.
    inline float Sample(const unsigned char* px, int w, int h, float x, float y, int ch)
    {
        x = std::clamp(x, 0.0f, (float)(w - 1));
        y = std::clamp(y, 0.0f, (float)(h - 1));
        const int x0 = (int)x, y0 = (int)y;
        const int x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
        const float fx = x - x0, fy = y - y0;
        const float a = px[((size_t)y0 * w + x0) * 4 + ch], b = px[((size_t)y0 * w + x1) * 4 + ch];
        const float c = px[((size_t)y1 * w + x0) * 4 + ch], d = px[((size_t)y1 * w + x1) * 4 + ch];
        return (a + (b - a) * fx) * (1 - fy) + (c + (d - c) * fx) * fy;
    }

    // A region of the picture resized to dw x dh as three planes (blue, green, red), each
    // value v/255 then (v - mean[c]) / std[c]. (Pixel centres line up, as in OpenCV's resize.)
    void ToPlanes(const unsigned char* px, int w, int h, float rx0, float ry0, float rw, float rh, int dw, int dh,
                  const float mean[3], const float stdv[3], std::vector<float>& out)
    {
        out.resize((size_t)3 * dw * dh);
        const float sx = rw / dw, sy = rh / dh;
        for (int y = 0; y < dh; ++y)
        {
            const float fy = ry0 + (y + 0.5f) * sy - 0.5f;
            for (int x = 0; x < dw; ++x)
            {
                const float fx = rx0 + (x + 0.5f) * sx - 0.5f;
                for (int c = 0; c < 3; ++c)
                    out[(size_t)c * dw * dh + (size_t)y * dw + x] = (Sample(px, w, h, fx, fy, c) / 255.0f - mean[c]) / stdv[c];
            }
        }
    }
}

struct OfflineOcr::Impl
{
    std::unique_ptr<Ort::Env> env;
    std::unique_ptr<Ort::Session> det, recJa, recV5, recKo;
    std::vector<std::wstring> dictJa, dictV5, dictKo;
    std::atomic<bool> korean{ false };

    std::unique_ptr<Ort::Session> Open(const std::wstring& path)
    {
        Ort::SessionOptions so;
        so.SetIntraOpNumThreads((int)std::clamp(std::thread::hardware_concurrency() / 2u, 1u, 6u));
        so.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
#ifdef SF_OCR_TEST
        return std::make_unique<Ort::Session>(*env, NarrowPath(path).c_str(), so);
#else
        return std::make_unique<Ort::Session>(*env, path.c_str(), so);
#endif
    }

    // Runs a recogniser on one line (planes 3 x 48 x w); its text and confidence.
    void Recognise(Ort::Session& s, const std::vector<std::wstring>& dict, std::vector<float>& planes, int w, std::wstring& text, float& conf)
    {
        text.clear();
        conf = 0;
        const int64_t shape[4] = { 1, 3, 48, w };
        Ort::MemoryInfo mi = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        Ort::Value in = Ort::Value::CreateTensor<float>(mi, planes.data(), planes.size(), shape, 4);
        Ort::AllocatorWithDefaultOptions alloc;
        const std::string inNameS = s.GetInputNameAllocated(0, alloc).get();   // ("x" in PaddleOCR's own exports)
        const char* inName = inNameS.c_str();
        const std::string outName = s.GetOutputNameAllocated(0, alloc).get();
        const char* outNames[1] = { outName.c_str() };
        auto out = s.Run(Ort::RunOptions{ nullptr }, &inName, &in, 1, outNames, 1);
        const auto info = out[0].GetTensorTypeAndShapeInfo();
        const std::vector<int64_t> os = info.GetShape();
        if (os.size() != 3) return;
        const int T = (int)os[1], C = (int)os[2];
        const float* p = out[0].GetTensorData<float>();
        int prev = 0;
        double sum = 0;
        int n = 0;
        for (int t = 0; t < T; ++t)
        {
            const float* row = p + (size_t)t * C;
            int best = 0;
            for (int c = 1; c < C; ++c) if (row[c] > row[best]) best = c;
            if (best != 0 && best != prev && best < (int)dict.size()) { text += dict[best]; sum += row[best]; ++n; }
            prev = best;
        }
        conf = n ? (float)(sum / n) : 0.0f;
    }
};

OfflineOcr::OfflineOcr() : m(new Impl) {}
OfflineOcr::~OfflineOcr() = default;
bool OfflineOcr::Loaded() const { return m->det && m->recJa && m->recV5; }
bool OfflineOcr::HasKorean() const { return m->recKo != nullptr; }
bool OfflineOcr::Korean() const { return m->korean; }

bool OfflineOcr::Load(const std::wstring& dir, std::string& error)
{
    try
    {
#ifdef SF_OCR_TEST
        static bool inited = false;
        if (!inited)
        {
            void* h = dlopen(getenv("ORT_LIB"), RTLD_NOW);
            if (!h) { error = "no onnxruntime"; return false; }
            auto base = reinterpret_cast<const OrtApiBase* (*)()>(dlsym(h, "OrtGetApiBase"));
            Ort::InitApi(base()->GetApi(ORT_API_VERSION));
            inited = true;
        }
#else
        if (!DepthEngine::LoadOrt(error)) return false;
#endif
        if (!m->env) m->env = std::make_unique<Ort::Env>(ORT_LOGGING_LEVEL_WARNING, "StereoForgeOCR");
        if (!LoadDict(dir + L"/ocr_dict_ja.txt", m->dictJa) || !LoadDict(dir + L"/ocr_dict_v5.txt", m->dictV5))
        {
            error = "the reader's character lists are missing";
            return false;
        }
        m->det = m->Open(dir + L"/ocr_det.onnx");
        m->recJa = m->Open(dir + L"/ocr_rec_ja.onnx");
        // PP-OCRv6's recogniser instead of v5's when it's downloaded (reads game menus better).
        bool v6 = false;
        {
            std::vector<std::wstring> d6;
            std::ifstream probe(std::filesystem::path(dir + L"/ocr_rec_v6.onnx"), std::ios::binary);
            if (probe.good() && LoadDict(dir + L"/ocr_dict_v6.yml", d6) && d6.size() > 10000)
            {
                m->dictV5 = std::move(d6);
                m->recV5 = m->Open(dir + L"/ocr_rec_v6.onnx");
                v6 = true;
            }
        }
        if (!v6) m->recV5 = m->Open(dir + L"/ocr_rec_v5.onnx");
        // Korean, if downloaded (it's optional).
        try
        {
            std::ifstream probe(std::filesystem::path(dir + L"/ocr_rec_ko.onnx"), std::ios::binary);
            if (probe.good() && LoadDict(dir + L"/ocr_dict_ko.txt", m->dictKo)) m->recKo = m->Open(dir + L"/ocr_rec_ko.onnx");
        }
        catch (const std::exception&) { m->recKo.reset(); }
        return true;
    }
    catch (const std::exception& e)
    {
        error = e.what();
        m->det.reset(); m->recJa.reset(); m->recV5.reset(); m->recKo.reset();
        return false;
    }
}

bool OfflineOcr::Read(const std::vector<unsigned char>& bgra, int W, int H, std::vector<OcrLine>& lines, std::string& error)
{
    lines.clear();
    if (!Loaded() || W < 16 || H < 16 || bgra.size() < (size_t)W * H * 4) { error = "not ready"; return false; }
    try
    {
        // 1. Where the text is: the detector on the picture made at most 1280 wide or high (in steps of 32).
        const float s = std::min(1.0f, 1280.0f / std::max(W, H));
        const int dw = std::max(32, (int)std::lround(W * s / 32.0f) * 32), dh = std::max(32, (int)std::lround(H * s / 32.0f) * 32);
        static const float detMean[3] = { 0.485f, 0.456f, 0.406f }, detStd[3] = { 0.229f, 0.224f, 0.225f };
        std::vector<float> planes;
        ToPlanes(bgra.data(), W, H, 0, 0, (float)W, (float)H, dw, dh, detMean, detStd, planes);
        const int64_t shape[4] = { 1, 3, dh, dw };
        Ort::MemoryInfo mi = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        Ort::Value in = Ort::Value::CreateTensor<float>(mi, planes.data(), planes.size(), shape, 4);
        Ort::AllocatorWithDefaultOptions alloc;
        const std::string inNameS = m->det->GetInputNameAllocated(0, alloc).get();
        const char* inName = inNameS.c_str();
        const std::string outName = m->det->GetOutputNameAllocated(0, alloc).get();
        const char* outNames[1] = { outName.c_str() };
        auto out = m->det->Run(Ort::RunOptions{ nullptr }, &inName, &in, 1, outNames, 1);
        const std::vector<int64_t> os = out[0].GetTensorTypeAndShapeInfo().GetShape();
        if (os.size() != 4 || os[2] != dh || os[3] != dw) { error = "unexpected detector output"; return false; }
        const float* prob = out[0].GetTensorData<float>();

        // Text regions: connected areas over 0.3, kept if they're confident (average over 0.6) and
        // not tiny, then grown a little (the detector marks a shrunken core of each line).
        std::vector<int> label((size_t)dw * dh, 0);
        std::vector<int> stack;
        struct Region { int x0, y0, x1, y1; };
        std::vector<Region> regions;
        int next = 0;
        for (int y = 0; y < dh; ++y)
            for (int x = 0; x < dw; ++x)
            {
                const size_t i0 = (size_t)y * dw + x;
                if (label[i0] || prob[i0] <= 0.3f) continue;
                ++next;
                Region r{ x, y, x, y };
                double sum = 0;
                long cnt = 0;
                stack.assign(1, (int)i0);
                label[i0] = next;
                while (!stack.empty())
                {
                    const int i = stack.back();
                    stack.pop_back();
                    const int px = i % dw, py = i / dw;
                    sum += prob[i]; ++cnt;
                    r.x0 = std::min(r.x0, px); r.x1 = std::max(r.x1, px); r.y0 = std::min(r.y0, py); r.y1 = std::max(r.y1, py);
                    const int nb[4] = { px > 0 ? i - 1 : -1, px < dw - 1 ? i + 1 : -1, py > 0 ? i - dw : -1, py < dh - 1 ? i + dw : -1 };
                    for (int j : nb)
                        if (j >= 0 && !label[j] && prob[j] > 0.3f) { label[j] = next; stack.push_back(j); }
                }
                const int rw = r.x1 - r.x0 + 1, rh = r.y1 - r.y0 + 1;
                if (std::min(rw, rh) < 3 || sum / cnt < 0.6) continue;
                regions.push_back(r);
            }

        // 2. What it says. Each region cut out at 48 high, then read as Japanese (both recognisers,
        // the more confident kept) or as Korean.
        static const float recMean[3] = { 0.5f, 0.5f, 0.5f }, recStd[3] = { 0.5f, 0.5f, 0.5f };
        struct Crop { OcrLine box; std::vector<float> planes; int ow; };
        std::vector<Crop> crops;
        for (const Region& r : regions)
        {
            const float rw = (float)(r.x1 - r.x0 + 1), rh = (float)(r.y1 - r.y0 + 1);
            const float d = rw * rh * 1.5f / (2.0f * (rw + rh));
            OcrLine L;
            L.x0 = std::max(0.0f, (r.x0 - d) / dw * W);
            L.y0 = std::max(0.0f, (r.y0 - d) / dh * H);
            L.x1 = std::min((float)W, (r.x0 + rw + d) / dw * W);
            L.y1 = std::min((float)H, (r.y0 + rh + d) / dh * H);
            // A little extra round the edges (the first or last character can sit right on them).
            const float pad = (L.y1 - L.y0) * 0.12f;
            L.x0 = std::max(0.0f, L.x0 - pad); L.x1 = std::min((float)W, L.x1 + pad);
            const float cw = std::floor(L.x1) - std::floor(L.x0), ch = std::floor(L.y1) - std::floor(L.y0);
            if (cw < 4 || ch < 4) continue;
            Crop c;
            c.box = L;
            c.ow = std::clamp((int)std::lround(cw * 48.0f / ch), 8, 2400);
            ToPlanes(bgra.data(), W, H, std::floor(L.x0), std::floor(L.y0), cw, ch, c.ow, 48, recMean, recStd, c.planes);
            crops.push_back(std::move(c));
        }
        auto isJa = [](wchar_t c) { return (c >= 0x3040 && c <= 0x30FF) || (c >= 0x4E00 && c <= 0x9FFF); };
        auto isKo = [](wchar_t c) { return c >= 0xAC00 && c <= 0xD7A3; };
        auto has = [](const std::wstring& t, auto pred) { for (wchar_t c : t) if (pred(c)) return true; return false; };
        auto readJa = [&](Crop& c, std::wstring& text, float& conf) {
            std::vector<float> p1 = c.planes, p2 = c.planes;
            std::wstring tJa, tV5;
            float cJa = 0, cV5 = 0;
            m->Recognise(*m->recJa, m->dictJa, p1, c.ow, tJa, cJa);
            m->Recognise(*m->recV5, m->dictV5, p2, c.ow, tV5, cV5);
            // PP-OCRv5 unless the Japanese recogniser is clearly surer (it is on kana-heavy
            // lines that PP-OCRv5 drops characters from; PP-OCRv5 is better on kanji).
            const bool ja = !tJa.empty() && (tV5.empty() || cJa > cV5 + 0.08f);
            if (!ja) JapaneseForms(tV5);
            text = ja ? tJa : tV5;
            conf = ja ? cJa : cV5;
        };
        auto readKo = [&](Crop& c, std::wstring& text, float& conf) {
            std::vector<float> p = c.planes;
            m->Recognise(*m->recKo, m->dictKo, p, c.ow, text, conf);
        };
        bool ko = m->korean && m->recKo;
        std::vector<std::pair<std::wstring, float>> texts(crops.size());
        for (size_t i = 0; i < crops.size(); ++i)
            ko ? readKo(crops[i], texts[i].first, texts[i].second) : readJa(crops[i], texts[i].first, texts[i].second);
        // Is the screen in the other language? Up to three of the longest lines that aren't plain
        // Latin, read the other way too: switch when most come out clearly surer in the other
        // language's own script. (The Japanese reader reads Hangul as odd kanji, quite sure of
        // itself, so it's the comparison that tells, not its confidence alone.)
        if (m->recKo && !crops.empty())
        {
            std::vector<size_t> idx;
            for (size_t i = 0; i < crops.size(); ++i)
            {
                // (Clear Latin text, like an emulator's menu bar, says nothing either way; a line read
                // as unsure Latin is often the other language misread, so it's tried.)
                bool latinOnly = true;
                for (wchar_t c : texts[i].first) if (c >= 0x2000) { latinOnly = false; break; }
                if (!(latinOnly && texts[i].second >= 0.9f)) idx.push_back(i);
            }
            std::sort(idx.begin(), idx.end(), [&](size_t a, size_t b) { return crops[a].ow > crops[b].ow; });
            if (idx.size() > 4) idx.resize(4);
            int wins = 0;
            for (size_t i : idx)
            {
                std::wstring other;
                float oc = 0;
                ko ? readJa(crops[i], other, oc) : readKo(crops[i], other, oc);
                const bool otherScript = ko ? has(other, isJa) : has(other, isKo);
                if (otherScript && oc >= 0.8f && oc > texts[i].second + 0.05f) ++wins;
            }
            if (!idx.empty() && wins * 2 > (int)idx.size())
            {
                ko = !ko;
                m->korean = ko;
                for (size_t i = 0; i < crops.size(); ++i)
                    ko ? readKo(crops[i], texts[i].first, texts[i].second) : readJa(crops[i], texts[i].first, texts[i].second);
            }
        }
        for (size_t i = 0; i < crops.size(); ++i)
        {
            OcrLine L = crops[i].box;
            L.text = texts[i].first;
            L.confidence = texts[i].second;
            if (L.text.empty() || L.confidence < 0.6f) continue;   // (stray marks, icons)
            lines.push_back(L);
        }
        std::sort(lines.begin(), lines.end(), [](const OcrLine& a, const OcrLine& b) {
            return std::fabs(a.y0 - b.y0) > 0.5f * std::min(a.y1 - a.y0, b.y1 - b.y0) ? a.y0 < b.y0 : a.x0 < b.x0; });
        return true;
    }
    catch (const std::exception& e)
    {
        error = e.what();
        return false;
    }
}
