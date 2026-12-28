#include "mt.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <thread>

#ifdef SF_MT_TEST
#include <dlfcn.h>
#define ORT_API_MANUAL_INIT
#include <onnxruntime_cxx_api.h>
#include <codecvt>
#include <locale>
#else
#include "depth.h"
#include <windows.h>
#define ORT_API_MANUAL_INIT
#if defined(__MINGW32__) && !defined(_stdcall)
#define _stdcall __stdcall
#endif
#include <onnxruntime_cxx_api.h>
#endif

namespace
{
    std::string ReadFile(const std::wstring& path)
    {
#ifdef SF_MT_TEST
        std::wstring_convert<std::codecvt_utf8<wchar_t>> cv;
        std::ifstream f(cv.to_bytes(path), std::ios::binary);
#else
        std::ifstream f(path.c_str(), std::ios::binary);
#endif
        return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    }

    // Protocol buffers, the little that's needed: varints and length-delimited fields.
    bool Varint(const std::string& b, size_t& p, uint64_t& v)
    {
        v = 0;
        for (int shift = 0; p < b.size() && shift < 64; shift += 7)
        {
            const uint8_t c = (uint8_t)b[p++];
            v |= (uint64_t)(c & 0x7f) << shift;
            if (!(c & 0x80)) return true;
        }
        return false;
    }

    std::string Utf8(const std::wstring& w)
    {
        std::string o;
        for (size_t i = 0; i < w.size(); ++i)
        {
            uint32_t cp = (uint16_t)w[i];
            if (cp >= 0xD800 && cp < 0xDC00 && i + 1 < w.size()) cp = 0x10000 + ((cp - 0xD800) << 10) + ((uint16_t)w[++i] - 0xDC00);
            if (cp < 0x80) o += (char)cp;
            else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 63)); }
            else if (cp < 0x10000) { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 63)); o += (char)(0x80 | (cp & 63)); }
            else { o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 63)); o += (char)(0x80 | ((cp >> 6) & 63)); o += (char)(0x80 | (cp & 63)); }
        }
        return o;
    }

    std::wstring Wide(const std::string& s)
    {
        std::wstring o;
        for (size_t i = 0; i < s.size();)
        {
            const unsigned char c = (unsigned char)s[i];
            uint32_t cp = c; int n = 0;
            if (c >= 0xF0) { cp = c & 7; n = 3; } else if (c >= 0xE0) { cp = c & 15; n = 2; } else if (c >= 0xC0) { cp = c & 31; n = 1; }
            ++i;
            for (int k = 0; k < n && i < s.size(); ++k, ++i) cp = (cp << 6) | ((unsigned char)s[i] & 63);
            if (cp >= 0x10000) { cp -= 0x10000; o += (wchar_t)(0xD800 + (cp >> 10)); o += (wchar_t)(0xDC00 + (cp & 0x3FF)); }
            else o += (wchar_t)cp;
        }
        return o;
    }

    size_t Utf8Len(unsigned char c) { return c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1; }
}

bool SpmUnigram::Load(const std::wstring& path)
{
    const std::string b = ReadFile(path);
    m_score.clear();
    m_maxLen = 1;
    float minScore = 0;
    size_t p = 0;
    // ModelProto: field 1 (repeated SentencePiece { 1: piece, 2: score, 3: type }); the rest skipped.
    while (p < b.size())
    {
        uint64_t key;
        if (!Varint(b, p, key)) return false;
        const int field = (int)(key >> 3), wt = (int)(key & 7);
        if (wt == 2)
        {
            uint64_t len;
            if (!Varint(b, p, len) || p + len > b.size()) return false;
            if (field == 1)
            {
                const std::string sub = b.substr(p, (size_t)len);
                std::string piece;
                float score = 0;
                int type = 1;
                size_t q = 0;
                while (q < sub.size())
                {
                    uint64_t k2;
                    if (!Varint(sub, q, k2)) break;
                    const int f2 = (int)(k2 >> 3), w2 = (int)(k2 & 7);
                    if (w2 == 2) { uint64_t l2; if (!Varint(sub, q, l2) || q + l2 > sub.size()) break; if (f2 == 1) piece = sub.substr(q, (size_t)l2); q += (size_t)l2; }
                    else if (w2 == 5) { if (q + 4 > sub.size()) break; if (f2 == 2) memcpy(&score, &sub[q], 4); q += 4; }
                    else if (w2 == 0) { uint64_t v; if (!Varint(sub, q, v)) break; if (f2 == 3) type = (int)v; }
                    else if (w2 == 1) q += 8;
                    else break;
                }
                // Normal (1) and user-defined (4) pieces take part in the split; unknown, control and unused don't.
                if ((type == 1 || type == 4) && !piece.empty())
                {
                    m_score[piece] = score;
                    m_maxLen = std::max(m_maxLen, piece.size());
                    minScore = std::min(minScore, score);
                }
            }
            p += (size_t)len;
        }
        else if (wt == 0) { uint64_t v; if (!Varint(b, p, v)) return false; }
        else if (wt == 5) p += 4;
        else if (wt == 1) p += 8;
        else return false;
    }
    m_unkScore = minScore - 10.0f;   // (as SentencePiece does)
    return !m_score.empty();
}

std::vector<std::string> SpmUnigram::Encode(const std::string& text) const
{
    // Spaces become "▁", runs of them one, none at the ends, and one in front (as the model was trained).
    std::string s = "\xE2\x96\x81";
    bool space = false;
    for (char c : text)
    {
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') { space = true; continue; }
        if (space && s.size() > 3) s += "\xE2\x96\x81";
        space = false;
        s += c;
    }
    // The best split (Viterbi): the highest total score; a character no piece covers is "unknown".
    const size_t n = s.size();
    std::vector<float> best(n + 1, -1e30f);
    std::vector<size_t> from(n + 1, 0);
    std::vector<bool> unk(n + 1, false);
    best[0] = 0;
    for (size_t i = 0; i < n; ++i)
    {
        if (best[i] <= -1e29f) continue;
        if (i > 0 && ((unsigned char)s[i] & 0xC0) == 0x80) continue;   // (only at character starts)
        bool any = false;
        for (size_t len = 1; len <= m_maxLen && i + len <= n; ++len)
        {
            if (i + len < n && ((unsigned char)s[i + len] & 0xC0) == 0x80) continue;
            const auto it = m_score.find(s.substr(i, len));
            if (it == m_score.end()) continue;
            any = true;
            const float v = best[i] + it->second;
            if (v > best[i + len]) { best[i + len] = v; from[i + len] = i; unk[i + len] = false; }
        }
        if (!any)
        {
            const size_t len = std::min(n - i, Utf8Len((unsigned char)s[i]));
            const float v = best[i] + m_unkScore;
            if (v > best[i + len]) { best[i + len] = v; from[i + len] = i; unk[i + len] = true; }
        }
    }
    std::vector<std::string> out;
    for (size_t e = n; e > 0; e = from[e]) out.push_back(unk[e] ? std::string("<unk>") : s.substr(from[e], e - from[e]));
    std::reverse(out.begin(), out.end());
    // (Unknown characters next to each other are one unknown.)
    std::vector<std::string> merged;
    for (auto& t : out) if (!(t == "<unk>" && !merged.empty() && merged.back() == "<unk>")) merged.push_back(t);
    return merged;
}

const wchar_t* const OfflineTranslator::kFiles[5] = { L"encoder.onnx", L"decoder.onnx", L"decoder_past.onnx", L"source.spm", L"vocab.json" };

struct OfflineTranslator::Impl
{
    std::unique_ptr<Ort::Env> env;
    std::unique_ptr<Ort::Session> enc, dec, decPast;
    SpmUnigram spm;
    std::unordered_map<std::string, int64_t> vocab;
    std::vector<std::string> pieces;   // id: piece
    int64_t unkId = 1, eosId = 0, padId = 0;
    std::vector<std::string> decIn, decOut, pastIn, pastOut, encIn;

    std::unique_ptr<Ort::Session> Open(const std::wstring& path)
    {
        Ort::SessionOptions so;
        so.SetIntraOpNumThreads((int)std::clamp(std::thread::hardware_concurrency() / 2u, 1u, 4u));
        so.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
#ifdef SF_MT_TEST
        std::wstring_convert<std::codecvt_utf8<wchar_t>> cv;
        return std::make_unique<Ort::Session>(*env, cv.to_bytes(path).c_str(), so);
#else
        return std::make_unique<Ort::Session>(*env, path.c_str(), so);
#endif
    }

    static std::vector<std::string> Names(Ort::Session& s, bool inputs)
    {
        Ort::AllocatorWithDefaultOptions a;
        std::vector<std::string> v;
        const size_t n = inputs ? s.GetInputCount() : s.GetOutputCount();
        for (size_t i = 0; i < n; ++i) v.push_back(inputs ? s.GetInputNameAllocated(i, a).get() : s.GetOutputNameAllocated(i, a).get());
        return v;
    }

    // vocab.json: {"piece": id, ...}
    bool LoadVocab(const std::string& j)
    {
        vocab.clear();
        size_t i = 0;
        while ((i = j.find('"', i)) != std::string::npos)
        {
            std::string key;
            ++i;
            while (i < j.size() && j[i] != '"')
            {
                if (j[i] == '\\' && i + 1 < j.size())
                {
                    const char e = j[++i];
                    if (e == 'u' && i + 4 < j.size())
                    {
                        uint32_t cp = (uint32_t)strtoul(j.substr(i + 1, 4).c_str(), nullptr, 16);
                        i += 4;
                        if (cp >= 0xD800 && cp < 0xDC00 && i + 6 < j.size() && j[i + 1] == '\\' && j[i + 2] == 'u')
                        {
                            const uint32_t lo = (uint32_t)strtoul(j.substr(i + 3, 4).c_str(), nullptr, 16);
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                            i += 6;
                        }
                        std::wstring w;
                        if (cp >= 0x10000) { cp -= 0x10000; w += (wchar_t)(0xD800 + (cp >> 10)); w += (wchar_t)(0xDC00 + (cp & 0x3FF)); }
                        else w += (wchar_t)cp;
                        key += Utf8(w);
                    }
                    else key += e == 'n' ? '\n' : e == 't' ? '\t' : e;
                    ++i;
                    continue;
                }
                key += j[i++];
            }
            ++i;
            const size_t colon = j.find(':', i);
            if (colon == std::string::npos) break;
            const int64_t id = strtoll(j.c_str() + colon + 1, nullptr, 10);
            vocab[key] = id;
            i = colon + 1;
        }
        int64_t most = 0;
        for (auto& kv : vocab) most = std::max(most, kv.second);
        pieces.assign((size_t)most + 1, std::string());
        for (auto& kv : vocab) pieces[(size_t)kv.second] = kv.first;
        auto id = [&](const char* k, int64_t d) { auto it = vocab.find(k); return it == vocab.end() ? d : it->second; };
        unkId = id("<unk>", 1); eosId = id("</s>", 0); padId = id("<pad>", (int64_t)pieces.size() - 1);
        return vocab.size() > 1000;
    }
};

OfflineTranslator::OfflineTranslator() : m(new Impl) {}
OfflineTranslator::~OfflineTranslator() = default;
bool OfflineTranslator::Loaded() const { return m->enc && m->dec && m->decPast && !m->vocab.empty(); }

bool OfflineTranslator::Load(const std::wstring& dir, std::string& error)
{
    std::lock_guard<std::mutex> l(m_mx);
    try
    {
#ifdef SF_MT_TEST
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
        if (!m->env) m->env = std::make_unique<Ort::Env>(ORT_LOGGING_LEVEL_WARNING, "StereoForgeMT");
        if (!m->spm.Load(dir + L"/source.spm")) { error = "the translator's word list (source.spm) didn't load"; return false; }
        if (!m->LoadVocab(ReadFile(dir + L"/vocab.json"))) { error = "the translator's vocabulary (vocab.json) didn't load"; return false; }
        m->enc = m->Open(dir + L"/encoder.onnx");
        m->dec = m->Open(dir + L"/decoder.onnx");
        m->decPast = m->Open(dir + L"/decoder_past.onnx");
        m->encIn = Impl::Names(*m->enc, true);
        m->decIn = Impl::Names(*m->dec, true);
        m->decOut = Impl::Names(*m->dec, false);
        m->pastIn = Impl::Names(*m->decPast, true);
        m->pastOut = Impl::Names(*m->decPast, false);
        return true;
    }
    catch (const std::exception& e)
    {
        error = e.what();
        m->enc.reset(); m->dec.reset(); m->decPast.reset();
        return false;
    }
}

std::wstring OfflineTranslator::Translate(const std::wstring& text, std::string& error)
{
    std::lock_guard<std::mutex> l(m_mx);
    error.clear();
    if (!Loaded()) { error = "not loaded"; return {}; }
    try
    {
        // NFKC first (full-width letters and numbers to plain ones, as the model was trained on).
        std::wstring norm = text;
#ifndef SF_MT_TEST
        {
            const int n = NormalizeString(NormalizationKC, text.c_str(), (int)text.size(), nullptr, 0);
            if (n > 0)
            {
                std::wstring o((size_t)n, L'\0');
                const int got = NormalizeString(NormalizationKC, text.c_str(), (int)text.size(), &o[0], n);
                if (got > 0) { o.resize((size_t)got); norm = o; }
            }
        }
#endif
        std::vector<int64_t> ids;
        for (const std::string& p : m->spm.Encode(Utf8(norm)))
        {
            const auto it = m->vocab.find(p);
            ids.push_back(it == m->vocab.end() ? m->unkId : it->second);
        }
        if (ids.size() > 200) ids.resize(200);
        ids.push_back(m->eosId);
        const int64_t L = (int64_t)ids.size();
        std::vector<int64_t> mask((size_t)L, 1);
        Ort::MemoryInfo mi = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        const int64_t s2[2] = { 1, L };

        // Encoder: the input's meaning, once.
        std::vector<Ort::Value> encInputs;
        std::vector<const char*> encNames;
        for (const std::string& n : m->encIn)
        {
            encNames.push_back(n.c_str());
            encInputs.push_back(Ort::Value::CreateTensor<int64_t>(mi, n == "input_ids" ? ids.data() : mask.data(), (size_t)L, s2, 2));
        }
        const char* encOutName = "last_hidden_state";
        auto encOut = m->enc->Run(Ort::RunOptions{ nullptr }, encNames.data(), encInputs.data(), encInputs.size(), &encOutName, 1);
        const auto hs = encOut[0].GetTensorTypeAndShapeInfo().GetShape();

        // Decoder: one word at a time (the most likely next each time), its earlier work kept (past).
        std::vector<int64_t> outIds;
        const int maxLen = (int)std::min<int64_t>(256, L * 3 + 10);
        // The cache between steps: the decoder's own (replaced each step) and the encoder's part (made
        // at the first step and the same after that), by their present.* names.
        std::unordered_map<std::string, Ort::Value> decCache, encCache;
        int64_t token = m->padId;              // (Marian starts from <pad>)
        for (int step = 0; step < maxLen; ++step)
        {
            const int64_t s1[2] = { 1, 1 };
            std::vector<Ort::Value> inputs;
            std::vector<const char*> names;
            Ort::Session& s = step == 0 ? *m->dec : *m->decPast;
            const std::vector<std::string>& inNames = step == 0 ? m->decIn : m->pastIn;
            const std::vector<std::string>& outNames = step == 0 ? m->decOut : m->pastOut;
            for (const std::string& n : inNames)
            {
                names.push_back(n.c_str());
                if (n == "input_ids") inputs.push_back(Ort::Value::CreateTensor<int64_t>(mi, &token, 1, s1, 2));
                else if (n == "encoder_attention_mask") inputs.push_back(Ort::Value::CreateTensor<int64_t>(mi, mask.data(), (size_t)L, s2, 2));
                else if (n == "encoder_hidden_states")
                {
                    float* d = encOut[0].GetTensorMutableData<float>();
                    inputs.push_back(Ort::Value::CreateTensor<float>(mi, d, (size_t)(hs[0] * hs[1] * hs[2]), hs.data(), hs.size()));
                }
                else if (n.rfind("past_key_values.", 0) == 0)
                {
                    // past_key_values.N.(decoder|encoder).(key|value): the matching present.N.(...)
                    const std::string want = "present." + n.substr(16);
                    if (want.find(".encoder.") != std::string::npos)
                    {
                        auto it = encCache.find(want);
                        if (it == encCache.end()) { error = "translator: missing " + want; return {}; }
                        const auto sh = it->second.GetTensorTypeAndShapeInfo().GetShape();
                        size_t cnt = 1;
                        for (int64_t d : sh) cnt *= (size_t)d;
                        inputs.push_back(Ort::Value::CreateTensor<float>(mi, it->second.GetTensorMutableData<float>(), cnt, sh.data(), sh.size()));
                    }
                    else
                    {
                        auto it = decCache.find(want);
                        if (it == decCache.end()) { error = "translator: missing " + want; return {}; }
                        inputs.push_back(std::move(it->second));
                    }
                }
                else { error = "translator: unexpected input " + n; return {}; }
            }
            std::vector<const char*> on;
            for (const std::string& n : outNames) on.push_back(n.c_str());
            auto outs = s.Run(Ort::RunOptions{ nullptr }, names.data(), inputs.data(), inputs.size(), on.data(), on.size());
            // The next word: the most likely, never <pad>.
            size_t li = 0;
            while (li < outNames.size() && outNames[li] != "logits") ++li;
            if (li == outNames.size()) { error = "translator: no logits"; return {}; }
            const auto ls = outs[li].GetTensorTypeAndShapeInfo().GetShape();
            const float* logits = outs[li].GetTensorData<float>();
            const int64_t V = ls.back();
            const float* row = logits + (size_t)(ls.size() == 3 ? (ls[1] - 1) * V : 0);
            int64_t best = 0;
            float bv = -1e30f;
            for (int64_t v = 0; v < V; ++v) if (v != m->padId && row[v] > bv) { bv = row[v]; best = v; }
            if (best == m->eosId) break;
            outIds.push_back(best);
            // (No word over and over: four the same in a row ends it.)
            const size_t n = outIds.size();
            if (n >= 4 && outIds[n - 1] == outIds[n - 2] && outIds[n - 2] == outIds[n - 3] && outIds[n - 3] == outIds[n - 4]) break;
            token = best;
            decCache.clear();
            for (size_t k = 0; k < outs.size(); ++k)
            {
                if (k == li || outNames[k].rfind("present.", 0) != 0) continue;
                if (outNames[k].find(".encoder.") != std::string::npos) { if (step == 0) encCache.emplace(outNames[k], std::move(outs[k])); }
                else decCache.emplace(outNames[k], std::move(outs[k]));
            }
        }
        // The words back into text: "▁" is a space.
        std::string o;
        for (int64_t id : outIds)
        {
            if (id < 0 || (size_t)id >= m->pieces.size() || id == m->padId || id == m->eosId || id == m->unkId) continue;
            o += m->pieces[(size_t)id];
        }
        std::string sp;
        for (size_t i = 0; i < o.size();)
        {
            if (o.compare(i, 3, "\xE2\x96\x81") == 0) { if (!sp.empty() && sp.back() != ' ') sp += ' '; i += 3; }
            else sp += o[i++];
        }
        while (!sp.empty() && sp.back() == ' ') sp.pop_back();
        return Wide(sp);
    }
    catch (const std::exception& e)
    {
        error = e.what();
        return {};
    }
}
