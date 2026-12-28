#include "translate.h"
#include "mt.h"
#include <cwctype>
#include <cwchar>
#include "lyrics_text.h"
#include "config.h"
#include "renderer.h"
#include "tvmenu.h"
#include "ocr.h"
#include "study.h"

#include <inspectable.h>
#include <roapi.h>
#include <winstring.h>
#include <winhttp.h>
#include <wincrypt.h>
#include <dpapi.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwctype>
#include <shellapi.h>
#include <wincodec.h>
#include <cctype>
#include <cstdlib>

// ---------------------------------------------------------------------------
// Windows.Media.Ocr through its plain (ABI) interfaces. The interface IDs and
// method order are Windows' own (from its metadata); only what's used is named.
// These are declared in a named namespace on purpose: in an unnamed one GCC can
// see that nothing in this file implements them, decides the calls can't happen
// and replaces them with a jump to nowhere (it crashed v58e).
namespace sfwinrt
{
    struct IOcrEngineStatics : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE MaxImageDimension(UINT32*) = 0;
        virtual HRESULT STDMETHODCALLTYPE AvailableRecognizerLanguages(void**) = 0;
        virtual HRESULT STDMETHODCALLTYPE IsLanguageSupported(void*, boolean*) = 0;
        virtual HRESULT STDMETHODCALLTYPE TryCreateFromLanguage(void* language, void** engine) = 0;
        virtual HRESULT STDMETHODCALLTYPE TryCreateFromUserProfileLanguages(void** engine) = 0;
    };
    struct IOcrEngine : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE RecognizeAsync(void* bitmap, void** operation) = 0;
        virtual HRESULT STDMETHODCALLTYPE RecognizerLanguage(void**) = 0;
    };
    struct IOcrResult : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE get_Lines(void** lines) = 0;
        virtual HRESULT STDMETHODCALLTYPE get_TextAngle(void**) = 0;
        virtual HRESULT STDMETHODCALLTYPE get_Text(HSTRING* text) = 0;
    };
    struct IOcrLine : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE get_Words(void** words) = 0;
        virtual HRESULT STDMETHODCALLTYPE get_Text(HSTRING* text) = 0;
    };
    struct RectF { float x, y, w, h; };
    struct IOcrWord : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE get_BoundingRect(RectF* rect) = 0;
        virtual HRESULT STDMETHODCALLTYPE get_Text(HSTRING* text) = 0;
    };
    struct IVectorViewRaw : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE GetAt(UINT32 index, void** item) = 0;
        virtual HRESULT STDMETHODCALLTYPE get_Size(UINT32* size) = 0;
    };
    struct IAsyncOperationRaw : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE put_Completed(void*) = 0;
        virtual HRESULT STDMETHODCALLTYPE get_Completed(void**) = 0;
        virtual HRESULT STDMETHODCALLTYPE GetResults(void** result) = 0;
    };
    struct IAsyncInfoRaw : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE get_Id(UINT32*) = 0;
        virtual HRESULT STDMETHODCALLTYPE get_Status(int* status) = 0;   // 0 started, 1 completed, 2 canceled, 3 error
        virtual HRESULT STDMETHODCALLTYPE get_ErrorCode(HRESULT*) = 0;
        virtual HRESULT STDMETHODCALLTYPE Cancel() = 0;
        virtual HRESULT STDMETHODCALLTYPE Close() = 0;
    };
    struct ISoftwareBitmapFactory : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE Create(int format, int width, int height, void** bitmap) = 0;
    };
    struct ISoftwareBitmap : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE get_BitmapPixelFormat(int*) = 0;
        virtual HRESULT STDMETHODCALLTYPE get_BitmapAlphaMode(int*) = 0;
        virtual HRESULT STDMETHODCALLTYPE get_PixelWidth(int*) = 0;
        virtual HRESULT STDMETHODCALLTYPE get_PixelHeight(int*) = 0;
        virtual HRESULT STDMETHODCALLTYPE get_IsReadOnly(boolean*) = 0;
        virtual HRESULT STDMETHODCALLTYPE put_DpiX(double) = 0;
        virtual HRESULT STDMETHODCALLTYPE get_DpiX(double*) = 0;
        virtual HRESULT STDMETHODCALLTYPE put_DpiY(double) = 0;
        virtual HRESULT STDMETHODCALLTYPE get_DpiY(double*) = 0;
        virtual HRESULT STDMETHODCALLTYPE LockBuffer(int mode, void** buffer) = 0;   // mode 2: write
    };
    struct PlaneDesc { INT32 start, width, height, stride; };
    struct IBitmapBuffer : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE GetPlaneCount(INT32*) = 0;
        virtual HRESULT STDMETHODCALLTYPE GetPlaneDescription(INT32 index, PlaneDesc* desc) = 0;
    };
    struct IMemoryBufferRaw : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE CreateReference(void** reference) = 0;
    };
    struct IMemoryBufferByteAccess : IUnknown
    {
        virtual HRESULT STDMETHODCALLTYPE GetBuffer(BYTE** value, UINT32* capacity) = 0;
    };
    struct IClosableRaw : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE Close() = 0;
    };
    struct ILanguageFactory : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE CreateLanguage(HSTRING tag, void** language) = 0;
    };
}
using namespace sfwinrt;

namespace
{
    GUID G(unsigned long a, unsigned short b, unsigned short c, unsigned long long d)
    {
        GUID g{ a, b, c, {} };
        for (int i = 0; i < 8; ++i) g.Data4[i] = (unsigned char)(d >> (56 - 8 * i));
        return g;
    }
    const GUID IID_OcrEngineStatics = G(0x5bffa85a, 0x3384, 0x3540, 0x9940699120d428a8ull);
    const GUID IID_SoftwareBitmapFactory = G(0xc99feb69, 0x2d62, 0x4d47, 0xa6b34fdb6a07fdf8ull);
    const GUID IID_MemoryBuffer = G(0xfbc4dd2a, 0x245b, 0x11e4, 0xaf98689423260cf8ull);
    const GUID IID_MemoryBufferByteAccess = G(0x5b0d3235, 0x4dba, 0x4d44, 0x865e8f1d0e4fd04dull);
    const GUID IID_Closable = G(0x30d5a829, 0x7fa4, 0x4026, 0x83bbd75bae4ea99eull);
    const GUID IID_AsyncInfo = G(0x00000036, 0x0000, 0x0000, 0xc000000000000046ull);
    const GUID IID_LanguageFactory = G(0x9b0252ac, 0x0c27, 0x44f8, 0xb7929793fb66c63eull);


    template <class T> void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }
    HSTRING H(const wchar_t* s) { HSTRING h = nullptr; WindowsCreateString(s, (UINT32)wcslen(s), &h); return h; }
    std::wstring FromH(HSTRING h)
    {
        UINT32 n = 0;
        const wchar_t* p = WindowsGetStringRawBuffer(h, &n);
        std::wstring s(p ? p : L"", n);
        WindowsDeleteString(h);
        return s;
    }
    template <class T> bool Factory(const wchar_t* cls, const GUID& iid, T** out)
    {
        HSTRING h = H(cls);
        const HRESULT hr = RoGetActivationFactory(h, iid, reinterpret_cast<void**>(out));
        WindowsDeleteString(h);
        return SUCCEEDED(hr) && *out;
    }

    // The languages it translates into: name, short tag, DeepL code, Google code. (Index = the
    // caption's font language for TvTranslate: 0 English, 1 Japanese ... 9 Korean.)
    struct Target { const wchar_t* name; const wchar_t* tag; const char* deepl; const char* google; };
    const Target kTargets[] = {
        { L"ENGLISH", L"EN", "EN-GB", "en" },
        { L"\u65e5\u672c\u8a9e", L"JA", "JA", "ja" }, { L"ESPA\u00d1OL", L"ES", "ES", "es" }, { L"FRAN\u00c7AIS", L"FR", "FR", "fr" },
        { L"DEUTSCH", L"DE", "DE", "de" }, { L"ITALIANO", L"IT", "IT", "it" }, { L"PORTUGU\u00caS", L"PT", "PT-PT", "pt" },
        { L"\u7b80\u4f53\u4e2d\u6587", L"ZH", "ZH-HANS", "zh-CN" }, { L"\u7e41\u9ad4\u4e2d\u6587", L"ZH", "ZH-HANT", "zh-TW" },
        { L"\ud55c\uad6d\uc5b4", L"KO", "KO", "ko" },
    };
    constexpr int kTargetCount = (int)(sizeof(kTargets) / sizeof(kTargets[0]));

    // The languages it reads: name, short tag, the Windows reader's language, DeepL and Google codes,
    // the Windows add-on that holds the reader, and the script its text is in (for skipping HUD numbers).
    enum Script { kLatin, kJapanese, kHan, kHangul };
    struct Source { const wchar_t* name; const wchar_t* tag; const wchar_t* ocr; const char* deepl; const char* google; const wchar_t* addon; Script script; };
    const Source kSources[] = {
        { L"\u65e5\u672c\u8a9e", L"JA", L"ja", "JA", "ja", L"Language.OCR~~~ja-JP~0.0.1.0", kJapanese },
        { L"ENGLISH", L"EN", L"en-US", "EN", "en", L"Language.OCR~~~en-US~0.0.1.0", kLatin },
        { L"\u4e2d\u6587", L"ZH", L"zh-Hans", "ZH", "zh-CN", L"Language.OCR~~~zh-CN~0.0.1.0", kHan },
        { L"\ud55c\uad6d\uc5b4", L"KO", L"ko", "KO", "ko", L"Language.OCR~~~ko-KR~0.0.1.0", kHangul },
    };
    constexpr int kSourceCount = (int)(sizeof(kSources) / sizeof(kSources[0]));
    const wchar_t* kReaderMissing[] = { L"NO JAPANESE READER", L"NO ENGLISH READER", L"NO CHINESE READER", L"NO KOREAN READER" };

    bool IsKana(wchar_t c) { return (c >= 0x3040 && c <= 0x30FF) || (c >= 0x31F0 && c <= 0x31FF) || (c >= 0xFF66 && c <= 0xFF9D); }
    bool IsHan(wchar_t c) { return (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0x3400 && c <= 0x4DBF) || c == 0x3005; }
    bool IsHangul(wchar_t c) { return (c >= 0xAC00 && c <= 0xD7AF) || (c >= 0x1100 && c <= 0x11FF) || (c >= 0x3130 && c <= 0x318F); }
    bool IsCjkPunct(wchar_t c) { return (c >= 0x3000 && c <= 0x303F) || (c >= 0xFF00 && c <= 0xFF65) || c == 0x30FC; }
    bool IsCjk(wchar_t c) { return IsKana(c) || IsHan(c) || IsHangul(c) || IsCjkPunct(c); }
    // Characters of the source's own script (a box needs at least two to count as text to translate).
    int ScriptChars(const std::wstring& t, Script sc)
    {
        int n = 0;
        for (wchar_t c : t)
            n += sc == kJapanese ? (IsKana(c) || IsHan(c)) : sc == kHan ? IsHan(c) : sc == kHangul ? IsHangul(c) : (std::iswalpha(c) && c < 0x2000);
        return n;
    }
    // Windows' reader puts spaces between Japanese (and Chinese) characters; translators read
    // them better without. Spaces between two Latin words stay.
    std::wstring JoinCjk(const std::wstring& t)
    {
        std::wstring o;
        for (size_t i = 0; i < t.size(); ++i)
        {
            if (t[i] == L' ' && !o.empty() && i + 1 < t.size() && (IsCjk(o.back()) || IsCjk(t[i + 1])) && !IsHangul(o.back())) continue;
            o += t[i];
        }
        return o;
    }

    std::wstring FromUtf8(const std::string& s)
    {
        if (s.empty()) return {};
        const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
        std::wstring w(n, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
        return w;
    }
    // Tidies OCR text: one line, single spaces, trimmed.
    std::wstring Tidy(const std::wstring& t)
    {
        std::wstring o;
        bool sp = false;
        for (wchar_t c : t)
        {
            if (std::iswspace(c)) { sp = !o.empty(); continue; }
            if (sp) { o += L' '; sp = false; }
            o += c;
        }
        return o;
    }

    // ---- Shared by both readers: words -> lines -> pieces of text ----
    struct OWord { std::wstring text; float x, y, w, h; };
    struct OLine { std::wstring text; float x0, y0, x1, y1; };

    // One reader's "line" of words into real lines: rows first (a column of menu items can come
    // back as one line), then each row split at wide gaps (a row of choices: EASY  NORMAL  HARD).
    void WordsToLines(std::vector<OWord> words, std::vector<OLine>& lines)
    {
        float lh = 0;
        for (const OWord& wd : words) lh = std::max(lh, wd.h);
        if (lh <= 0) return;
        std::sort(words.begin(), words.end(), [](const OWord& a, const OWord& b) { return a.y + a.h * 0.5f < b.y + b.h * 0.5f; });
        std::vector<std::vector<OWord>> rows;
        float rowCy = -1e9f;
        for (const OWord& wd : words)
        {
            const float cy = wd.y + wd.h * 0.5f;
            if (rows.empty() || cy - rowCy > 0.5f * lh) { rows.emplace_back(); rowCy = cy; }
            rows.back().push_back(wd);
        }
        for (auto& row : rows)
        {
            std::sort(row.begin(), row.end(), [](const OWord& a, const OWord& b) { return a.x < b.x; });
            OLine L{ {}, 1e9f, 1e9f, -1e9f, -1e9f };
            auto flush = [&] { if (L.x1 > L.x0 && !L.text.empty()) lines.push_back(L); L = OLine{ {}, 1e9f, 1e9f, -1e9f, -1e9f }; };
            for (const OWord& wd : row)
            {
                if (!L.text.empty() && wd.x - L.x1 > 2.5f * lh) flush();
                if (!L.text.empty()) L.text += L' ';
                L.text += wd.text;
                L.x0 = std::min(L.x0, wd.x); L.y0 = std::min(L.y0, wd.y);
                L.x1 = std::max(L.x1, wd.x + wd.w); L.y1 = std::max(L.y1, wd.y + wd.h);
            }
            flush();
        }
    }

    // Lines into pieces of text: a sentence wrapping onto the next line stays one piece; a dialogue
    // box, each menu item and a sign come out separate. iw, ih: the picture read; top: the part of
    // the game it is (it starts that far down). Boxes come out as fractions of the game's picture.
    // How many single-character changes turn a into b (stops counting past cap).
    int EditDistance(const std::wstring& a, const std::wstring& b, int cap)
    {
        if ((int)a.size() - (int)b.size() > cap || (int)b.size() - (int)a.size() > cap) return cap + 1;
        std::vector<int> prev(b.size() + 1), cur(b.size() + 1);
        for (size_t j = 0; j <= b.size(); ++j) prev[j] = (int)j;
        for (size_t i = 1; i <= a.size(); ++i)
        {
            cur[0] = (int)i;
            int best = cur[0];
            for (size_t j = 1; j <= b.size(); ++j)
            {
                cur[j] = std::min({ prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1) });
                best = std::min(best, cur[j]);
            }
            if (best > cap) return cap + 1;
            std::swap(prev, cur);
        }
        return prev[b.size()];
    }
    // The same text read slightly differently (a character or so misread: イオンプリット / イオンブリット).
    // One character's difference allowed per eight, at least three characters long.
    bool SimilarText(const std::wstring& a, const std::wstring& b)
    {
        const int n = (int)std::max(a.size(), b.size());
        if (n < 3) return a == b;
        const int allow = std::max(1, n / 8);
        return EditDistance(a, b, allow) <= allow;
    }
    // Tidied for the translator: full-width letters, digits and punctuation as plain ones (：→: １→1 ！→!),
    // dot leaders as "...".
    std::wstring ForTranslator(std::wstring t)
    {
        std::wstring o;
        for (size_t i = 0; i < t.size(); ++i)
        {
            wchar_t c = t[i];
            if (c >= 0xFF01 && c <= 0xFF5E) c = (wchar_t)(c - 0xFEE0);
            else if (c == 0x3000) c = L' ';
            if (c == 0x2026) { o += L"..."; continue; }   // …
            if (c == 0x2025) { o += L".."; continue; }    // ‥
            if (c == 0x30FB && i + 2 < t.size() && t[i + 1] == 0x30FB && t[i + 2] == 0x30FB) { o += L"..."; i += 2; continue; }   // ・・・
            o += c;
        }
        return o;
    }

    // Google's free web translator (the address Google's own translate widgets use; unofficial: no
    // key, no account, but it may be limited or change). Japanese to English. StereoForge says who it is.
    // sl, tl: Google's language codes ("ja", "en").
    // When Google says "too many requests" (HTTP 429), StereoForge waits before asking again: half a
    // minute, then longer each time it happens again (up to ten minutes), so the limit can lift.
    std::atomic<unsigned long long> g_googleWaitUntil{ 0 };
    std::atomic<int> g_googleStrikes{ 0 };

    std::wstring GoogleFree(const std::wstring& ja, const std::wstring& sl, const std::wstring& tl, std::wstring& error)
    {
        error.clear();
        {
            const unsigned long long now = GetTickCount64(), until = g_googleWaitUntil;
            if (now < until)
            {
                error = L"GOOGLE LIMIT: WAIT " + std::to_wstring((until - now + 999) / 1000) + L" S";
                return {};
            }
        }
        std::string u8;
        {
            const int n = WideCharToMultiByte(CP_UTF8, 0, ja.c_str(), (int)ja.size(), nullptr, 0, nullptr, nullptr);
            u8.resize(n);
            WideCharToMultiByte(CP_UTF8, 0, ja.c_str(), (int)ja.size(), &u8[0], n, nullptr, nullptr);
        }
        std::wstring q;
        static const char* hex = "0123456789ABCDEF";
        for (unsigned char c : u8)
        {
            if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') q += (wchar_t)c;
            else { q += L'%'; q += (wchar_t)hex[c >> 4]; q += (wchar_t)hex[c & 15]; }
        }
        const std::wstring path = L"/translate_a/single?client=gtx&dt=t&ie=UTF-8&oe=UTF-8&sl=" + sl + L"&tl=" + tl + L"&q=" + q;
        std::string resp;
        int status = 0;
        HINTERNET s = WinHttpOpen(L"StereoForge", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        HINTERNET c = s ? WinHttpConnect(s, L"translate.googleapis.com", INTERNET_DEFAULT_HTTPS_PORT, 0) : nullptr;
        HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
        if (r)
        {
            WinHttpSetTimeouts(r, 5000, 5000, 8000, 8000);
            if (WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(r, nullptr))
            {
                DWORD code = 0, len = sizeof(code);
                WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &len, WINHTTP_NO_HEADER_INDEX);
                status = (int)code;
                DWORD avail = 0;
                while (WinHttpQueryDataAvailable(r, &avail) && avail)
                {
                    std::string buf(avail, '\0');
                    DWORD got = 0;
                    if (!WinHttpReadData(r, &buf[0], avail, &got) || !got) break;
                    resp.append(buf.data(), got);
                }
            }
        }
        if (r) WinHttpCloseHandle(r);
        if (c) WinHttpCloseHandle(c);
        if (s) WinHttpCloseHandle(s);
        if (status != 200)
        {
            error = status == 0 ? L"NO INTERNET" : status == 429 ? L"GOOGLE LIMIT: WAITING" : L"GOOGLE ERROR " + std::to_wstring(status);
            if (status == 429)
            {
                const int strikes = std::min(5, ++g_googleStrikes);
                const unsigned long long wait = std::min(600000ull, 30000ull << (strikes - 1));
                const unsigned long long until = GetTickCount64() + wait;
                if (until > g_googleWaitUntil) { g_googleWaitUntil = until; Log("Google (free): too many requests (HTTP 429); waiting %llu s before asking again", wait / 1000); }
            }
            else Log("Google (free): HTTP %d", status);
            return {};
        }
        g_googleStrikes = 0;
        // The answer: [[["translation","original",...],["more","...",...],...],...]: the first string of each.
        std::string out;
        size_t p = resp.find("[[[");
        if (p == std::string::npos) { error = L"GOOGLE ERROR"; return {}; }
        p += 2;   // (the first segment's own '[')
        while (p < resp.size() && resp[p] == '[')
        {
            size_t q2 = p + 1;
            if (q2 < resp.size() && resp[q2] == '"')
            {
                for (++q2; q2 < resp.size() && resp[q2] != '"'; ++q2)
                {
                    if (resp[q2] == '\\' && q2 + 1 < resp.size())
                    {
                        const char e = resp[++q2];
                        if (e == 'n') out += ' ';
                        else if (e == 'u' && q2 + 4 < resp.size())
                        {
                            const unsigned v = (unsigned)strtoul(resp.substr(q2 + 1, 4).c_str(), nullptr, 16);
                            q2 += 4;
                            if (v < 0x80) out += (char)v;
                            else if (v < 0x800) { out += (char)(0xC0 | (v >> 6)); out += (char)(0x80 | (v & 0x3F)); }
                            else { out += (char)(0xE0 | (v >> 12)); out += (char)(0x80 | ((v >> 6) & 0x3F)); out += (char)(0x80 | (v & 0x3F)); }
                        }
                        else out += e;
                    }
                    else out += resp[q2];
                }
                ++q2;   // (past its closing quote)
            }
            // To the end of this inner array (skipping strings and nested arrays).
            int depth = 0;
            bool inStr = false;
            for (; q2 < resp.size(); ++q2)
            {
                const char ch = resp[q2];
                if (inStr) { if (ch == '\\') ++q2; else if (ch == '"') inStr = false; continue; }
                if (ch == '"') inStr = true;
                else if (ch == '[') ++depth;
                else if (ch == ']') { if (depth == 0) break; --depth; }
            }
            p = q2 + 1;
            if (p < resp.size() && resp[p] == ',') ++p;
            else break;
        }
        std::wstring t = FromUtf8(out);
        while (!t.empty() && iswspace(t.back())) t.pop_back();
        return t;
    }

    // left, top: where the picture read starts in the game's picture; wfrac, hfrac: how much of it it covers.
    void LinesToPieces(std::vector<OLine> lines, int source, float iw, float ih, float top,
                       std::vector<std::wstring>& blocks, std::vector<TrBox>& outBoxes,
                       float left = 0.0f, float wfrac = 1.0f, float hfrac = -1.0f)
    {
        std::sort(lines.begin(), lines.end(), [](const OLine& a, const OLine& b) { return a.y0 < b.y0; });
        struct Box { std::vector<std::wstring> text; float x0, y0, x1, y1, lineH, lastW; };
        std::vector<Box> boxes;
        for (const OLine& l : lines)
        {
            const float h = l.y1 - l.y0;
            Box* into = nullptr;
            for (Box& b : boxes)
            {
                const float gap = l.y0 - b.y1, lh = std::max(b.lineH, h);
                // A paragraph's next line: close below (menu rows sit further apart), starting about
                // where the box starts or centred under it, and only after a long line (a sentence
                // wrapping); short ones stacked up are a menu.
                const bool below = gap > -0.5f * lh && gap < 0.6f * lh;
                const bool lined = std::fabs(l.x0 - b.x0) < 2.0f * lh || std::fabs((l.x0 + l.x1) - (b.x0 + b.x1)) < 2.0f * lh;
                const bool sideways = l.x0 < b.x1 && l.x1 > b.x0 && lined;
                const bool runsOn = b.lastW >= 6.0f * lh;
                if (below && sideways && runsOn) { into = &b; break; }
            }
            if (!into) { boxes.push_back(Box{ {}, l.x0, l.y0, l.x1, l.y1, h, 0 }); into = &boxes.back(); }
            into->lastW = l.x1 - l.x0;
            into->text.push_back(l.text);
            into->x0 = std::min(into->x0, l.x0); into->x1 = std::max(into->x1, l.x1);
            into->y1 = std::max(into->y1, l.y1); into->lineH = std::max(into->lineH, h);
        }
        const Script sc = kSources[std::clamp(source, 0, kSourceCount - 1)].script;
        blocks.clear();
        outBoxes.clear();
        iw = std::max(1.0f, iw); ih = std::max(1.0f, ih);
        const float part = hfrac > 0 ? hfrac : 1.0f - top;
        for (const Box& b : boxes)
        {
            // Lines of one piece run on: no space between them in Japanese and Chinese.
            std::wstring t;
            for (const std::wstring& l : b.text)
            {
                if (!t.empty() && (sc == kLatin || sc == kHangul)) t += L' ';
                t += l;
            }
            t = Tidy(t);
            if (sc != kLatin) t = JoinCjk(t);
            // (A list's sub-items start with a wave dash: 〜レーザーエッジ. It isn't part of the name.)
            while (!t.empty() && (t[0] == L'\x301C' || t[0] == L'\xFF5E' || t[0] == L'~')) t.erase(0, 1);
            if (ScriptChars(t, sc) < 2) continue;   // HUD numbers, stray marks and (for Japanese) English labels are left out
            blocks.push_back(t);
            outBoxes.push_back(TrBox{ left + b.x0 / iw * wfrac, top + b.y0 / ih * part, left + b.x1 / iw * wfrac, top + b.y1 / ih * part, b.lineH / ih * part });
            if (blocks.size() >= 30) break;
        }
    }

}

int TrSourceCount() { return kSourceCount; }
const wchar_t* TrSourceName(int i) { return kSources[std::clamp(i, 0, kSourceCount - 1)].name; }
const wchar_t* TrSourceShort(int i) { return kSources[std::clamp(i, 0, kSourceCount - 1)].tag; }
int TrTargetCount() { return kTargetCount; }
// For the karaoke lyrics: one piece of text through Google Translate's free web translator.
namespace
{
    // The translator in use: Google Translate's free web translator (2), or Microsoft Translator (3)
    // with the person's own key (Azure's free tier: 2 million characters a month), Google if it fails.
    std::mutex g_trMx;
    int g_trEngine = 2;
    std::wstring g_msKey, g_msRegion;

    std::wstring MsCode(const std::wstring& g)
    {
        if (g == L"zh-CN") return L"zh-Hans";
        if (g == L"zh-TW") return L"zh-Hant";
        return g;
    }

    // Microsoft Translator (v3): https://api.cognitive.microsofttranslator.com/translate, the key in
    // a header (and the resource's region, unless it's a global one).
    std::wstring MicrosoftTranslate(const std::wstring& text, const std::wstring& sl, const std::wstring& tl,
                                    const std::wstring& key, const std::wstring& region, std::wstring& error, int& status)
    {
        error.clear();
        status = 0;
        // The body: [{"Text":"..."}], the text escaped for JSON.
        std::string body = "[{\"Text\":\"";
        for (unsigned char c : LyricsText::ToUtf8(text))
        {
            if (c == '"' || c == '\\') { body += '\\'; body += (char)c; }
            else if (c < 0x20) { char b[8]; snprintf(b, sizeof(b), "\\u%04x", c); body += b; }
            else body += (char)c;
        }
        body += "\"}]";
        const std::wstring path = L"/translate?api-version=3.0&from=" + MsCode(sl) + L"&to=" + MsCode(tl);
        std::wstring headers = L"Content-Type: application/json; charset=UTF-8\r\nOcp-Apim-Subscription-Key: " + key + L"\r\n";
        if (!region.empty()) headers += L"Ocp-Apim-Subscription-Region: " + region + L"\r\n";
        std::string resp;
        HINTERNET s = WinHttpOpen(L"StereoForge", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        HINTERNET c = s ? WinHttpConnect(s, L"api.cognitive.microsofttranslator.com", INTERNET_DEFAULT_HTTPS_PORT, 0) : nullptr;
        HINTERNET r = c ? WinHttpOpenRequest(c, L"POST", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
        if (r)
        {
            WinHttpSetTimeouts(r, 5000, 5000, 8000, 10000);
            if (WinHttpSendRequest(r, headers.c_str(), (DWORD)-1L, body.data(), (DWORD)body.size(), (DWORD)body.size(), 0) && WinHttpReceiveResponse(r, nullptr))
            {
                DWORD code = 0, len = sizeof(code);
                WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &len, WINHTTP_NO_HEADER_INDEX);
                status = (int)code;
                for (;;)
                {
                    DWORD avail = 0;
                    if (!WinHttpQueryDataAvailable(r, &avail) || !avail) break;
                    std::string chunk(avail, '\0');
                    DWORD got = 0;
                    if (!WinHttpReadData(r, &chunk[0], avail, &got) || !got) break;
                    resp.append(chunk.data(), got);
                    if (resp.size() > 1024 * 1024) break;
                }
            }
        }
        if (r) WinHttpCloseHandle(r);
        if (c) WinHttpCloseHandle(c);
        if (s) WinHttpCloseHandle(s);
        if (status != 200)
        {
            error = status == 0 ? L"NO INTERNET" : status == 401 ? L"MICROSOFT KEY OR REGION WRONG"
                  : status == 403 ? L"MICROSOFT: MONTH'S FREE LIMIT USED" : status == 429 ? L"MICROSOFT BUSY" : L"MICROSOFT ERROR " + std::to_wstring(status);
            Log("Microsoft Translator: HTTP %d %s", status, resp.substr(0, 200).c_str());
            return {};
        }
        // The answer: [{"translations":[{"text":"...","to":"en"}]}]
        const size_t p = resp.find("\"text\"");
        if (p == std::string::npos) { error = L"MICROSOFT ERROR"; return {}; }
        size_t q = resp.find('"', resp.find(':', p + 6));
        if (q == std::string::npos) { error = L"MICROSOFT ERROR"; return {}; }
        return LyricsText::JsonString(resp, q);
    }
}

void SetOnlineTranslator(int engine, const std::wstring& key, const std::wstring& region)
{
    std::lock_guard<std::mutex> l(g_trMx);
    g_trEngine = engine;
    g_msKey = key;
    g_msRegion = region;
}

namespace
{
    // The offline translators (Japanese and Korean into English), loaded the first time they're needed.
    std::mutex g_mtMx;
    std::unique_ptr<OfflineTranslator> g_mt[2];
    bool g_mtTried[2] = { false, false };

    std::wstring MtDir(int which) { return LiveTranslate::ModelsDir() + (which == 0 ? L"\\mt_ja" : L"\\mt_ko"); }

    bool MtInstalled(int which)
    {
        for (const wchar_t* f : OfflineTranslator::kFiles)
            if (GetFileAttributesW((MtDir(which) + L"\\" + f).c_str()) == INVALID_FILE_ATTRIBUTES) return false;
        return true;
    }

    // Offline: Japanese or Korean into English only. Empty with no error: it can't do this pair.
    std::wstring OfflineTranslate(const std::wstring& text, const std::wstring& sl, const std::wstring& tl, std::wstring& error)
    {
        error.clear();
        const int which = sl == L"ja" ? 0 : sl == L"ko" ? 1 : -1;
        if (which < 0 || tl != L"en") { error = L"OFFLINE: ONLY JAPANESE OR KOREAN TO ENGLISH"; return {}; }
        OfflineTranslator* t = nullptr;
        {
            std::lock_guard<std::mutex> l(g_mtMx);
            if (!g_mt[which] && !g_mtTried[which])
            {
                g_mtTried[which] = true;
                if (!MtInstalled(which)) { g_mtTried[which] = false; error = L"OFFLINE TRANSLATOR NOT DOWNLOADED"; return {}; }
                auto mt = std::make_unique<OfflineTranslator>();
                std::string e;
                const unsigned long long t0 = GetTickCount64();
                if (mt->Load(MtDir(which), e)) { g_mt[which] = std::move(mt); Log("Offline translator (%s to English): loaded in %llu ms", which ? "Korean" : "Japanese", GetTickCount64() - t0); }
                else Log("Offline translator: couldn't load (%s)", e.c_str());
            }
            t = g_mt[which].get();
        }
        if (!t) { error = L"OFFLINE TRANSLATOR ERROR"; return {}; }
        std::string e;
        std::wstring r = t->Translate(text, e);
        if (!e.empty()) { error = L"OFFLINE TRANSLATOR ERROR"; Log("Offline translator: %s", e.c_str()); return {}; }
        return r;
    }
}

bool OfflineTranslatorInstalled() { return MtInstalled(0) && MtInstalled(1); }

// One piece of text, through the translator in use: offline (1), Google (2), or Microsoft (3,
// falling back to Google if Microsoft can't: a wrong key, the month's limit used, or busy). While
// Google is limiting requests, the offline translator steps in if it's downloaded.
std::wstring TranslateAny(const std::wstring& text, const std::wstring& sl, const std::wstring& tl, std::wstring& error)
{
    int engine;
    std::wstring key, region;
    {
        std::lock_guard<std::mutex> l(g_trMx);
        engine = g_trEngine; key = g_msKey; region = g_msRegion;
    }
    const std::wstring t = ForTranslator(text);
    if (engine == 1) return OfflineTranslate(t, sl, tl, error);
    std::wstring r;
    int status = -1;
    if (engine == 3 && !key.empty())
    {
        r = MicrosoftTranslate(t, sl, tl, key, region, error, status);
        if (error.empty() || status == 0) return r;
    }
    std::wstring gerr;
    r = GoogleFree(t, sl, tl, gerr);
    if (gerr.empty()) { error.clear(); return r; }
    if (gerr.rfind(L"GOOGLE LIMIT", 0) == 0)
    {
        std::wstring oerr;
        r = OfflineTranslate(t, sl, tl, oerr);
        if (oerr.empty()) { error.clear(); return r; }
    }
    if (status < 0 || error.empty()) error = gerr;   // (else Microsoft's error is the one shown)
    return {};
}

std::wstring TranslateOnline(const std::wstring& text, const std::wstring& sl, const std::wstring& tl, std::wstring& error)
{
    return TranslateAny(text, sl, tl, error);
}

const wchar_t* TrTargetName(int i) { return kTargets[std::clamp(i, 0, kTargetCount - 1)].name; }
const wchar_t* TrTargetShort(int i) { return kTargets[std::clamp(i, 0, kTargetCount - 1)].tag; }

LiveTranslate::~LiveTranslate()
{
    {
        std::lock_guard<std::mutex> l(m_mx);
        m_quit = true;
    }
    m_cv.notify_all();
    m_vcv.notify_all();
    if (m_thread.joinable()) m_thread.join();
    if (m_visThread.joinable()) m_visThread.join();
    if (m_op) { reinterpret_cast<IUnknown*>(m_op)->Release(); m_op = nullptr; }
    if (m_engine) { reinterpret_cast<IUnknown*>(m_engine)->Release(); m_engine = nullptr; }
}

bool LiveTranslate::InitOcr(int source)
{
    source = std::clamp(source, 0, kSourceCount - 1);
    const ULONGLONG now = GetTickCount64();
    if (source != m_ocrSource)
    {
        if (m_engine) { reinterpret_cast<IUnknown*>(m_engine)->Release(); m_engine = nullptr; }
        if (m_op) { reinterpret_cast<IUnknown*>(m_op)->Release(); m_op = nullptr; }
        m_ocrSource = source;
        m_ocrTried = false;
    }
    if (m_ocrTried && (m_ocrOk || now - m_ocrTriedAt < 10000)) return m_ocrOk;   // (tried again every 10 s: it may have been installed)
    m_ocrTried = true;
    m_ocrTriedAt = now;
    RoInitialize(RO_INIT_SINGLETHREADED);   // (already done on this thread: harmless)
    IOcrEngineStatics* st = nullptr;
    if (!Factory(L"Windows.Media.Ocr.OcrEngine", IID_OcrEngineStatics, &st)) { Log("Translate: Windows text recognition isn't available"); return m_ocrOk = false; }
    ILanguageFactory* lf = nullptr;
    void* lang = nullptr;
    if (Factory(L"Windows.Globalization.Language", IID_LanguageFactory, &lf))
    {
        HSTRING tag = H(kSources[source].ocr);
        lf->CreateLanguage(tag, &lang);
        WindowsDeleteString(tag);
        lf->Release();
    }
    void* eng = nullptr;
    if (lang) { st->TryCreateFromLanguage(lang, &eng); reinterpret_cast<IUnknown*>(lang)->Release(); }
    if (!eng && kSources[source].script == kLatin) st->TryCreateFromUserProfileLanguages(&eng);   // English: any Latin reader will do
    st->Release();
    m_engine = eng;
    m_ocrOk = eng != nullptr;
    Log(m_ocrOk ? "Translate: Windows text recognition ready (%s)" : "Translate: Windows has no text reader for %s yet (TV menu, TRANSLATE: Status to install it)",
        Narrow(kSources[source].tag).c_str());
    if (m_ocrOk) EnsureThreads();
    return m_ocrOk;
}

bool LiveTranslate::InstallReader(const Config& cfg)
{
    // Windows' own add-on for that language's text reader (Settings would install the same).
    const std::wstring cmd = L"-NoProfile -Command \"Write-Host 'Installing Windows text recognition for StereoForge...'; Add-WindowsCapability -Online -Name '" +
                             std::wstring(kSources[std::clamp(cfg.trSource, 0, kSourceCount - 1)].addon) +
                             L"'; Write-Host 'Done. You can close this window.'; Start-Sleep -Seconds 4\"";
    const HINSTANCE r = ShellExecuteW(nullptr, L"runas", L"powershell.exe", cmd.c_str(), nullptr, SW_SHOWNORMAL);
    m_ocrTried = false;   // look again soon
    return (INT_PTR)r > 32;
}

bool LiveTranslate::StartOcr(const std::vector<uint8_t>& gray, UINT w, UINT h)
{
    ISoftwareBitmapFactory* f = nullptr;
    if (!Factory(L"Windows.Graphics.Imaging.SoftwareBitmap", IID_SoftwareBitmapFactory, &f)) return false;
    ISoftwareBitmap* bmp = nullptr;
    f->Create(62 /* Gray8 */, (int)w, (int)h, reinterpret_cast<void**>(&bmp));
    f->Release();
    if (!bmp) return false;
    bool filled = false;
    IBitmapBuffer* buf = nullptr;
    if (SUCCEEDED(bmp->LockBuffer(2 /* write */, reinterpret_cast<void**>(&buf))) && buf)
    {
        PlaneDesc pd{};
        buf->GetPlaneDescription(0, &pd);
        IMemoryBufferRaw* mb = nullptr;
        IInspectable* ref = nullptr;
        IMemoryBufferByteAccess* ba = nullptr;
        BYTE* p = nullptr;
        UINT32 cap = 0;
        if (SUCCEEDED(buf->QueryInterface(IID_MemoryBuffer, reinterpret_cast<void**>(&mb))) && mb &&
            SUCCEEDED(mb->CreateReference(reinterpret_cast<void**>(&ref))) && ref &&
            SUCCEEDED(ref->QueryInterface(IID_MemoryBufferByteAccess, reinterpret_cast<void**>(&ba))) && ba &&
            SUCCEEDED(ba->GetBuffer(&p, &cap)) && p)
        {
            for (UINT y = 0; y < h; ++y)
                if ((size_t)pd.start + (size_t)y * pd.stride + w <= cap) memcpy(p + pd.start + (size_t)y * pd.stride, &gray[(size_t)y * w], w);
            filled = true;
        }
        Rel(ba);
        if (ref) { IClosableRaw* cl = nullptr; if (SUCCEEDED(ref->QueryInterface(IID_Closable, reinterpret_cast<void**>(&cl))) && cl) { cl->Close(); cl->Release(); } }
        Rel(ref);
        Rel(mb);
        IClosableRaw* cl = nullptr;
        if (SUCCEEDED(buf->QueryInterface(IID_Closable, reinterpret_cast<void**>(&cl))) && cl) { cl->Close(); cl->Release(); }
        Rel(buf);
    }
    void* op = nullptr;
    if (filled) reinterpret_cast<IOcrEngine*>(m_engine)->RecognizeAsync(bmp, &op);
    bmp->Release();   // the operation keeps what it needs
    m_op = op;
    return op != nullptr;
}

int LiveTranslate::PollOcr(std::vector<std::wstring>& blocks, std::vector<TrBox>& outBoxes, int source)
{
    IAsyncInfoRaw* info = nullptr;
    if (FAILED(reinterpret_cast<IUnknown*>(m_op)->QueryInterface(IID_AsyncInfo, reinterpret_cast<void**>(&info))) || !info) return -1;
    int status = 0;
    info->get_Status(&status);
    info->Release();
    if (status == 0) return 0;
    if (status != 1) return -1;
    IOcrResult* res = nullptr;
    reinterpret_cast<IAsyncOperationRaw*>(m_op)->GetResults(reinterpret_cast<void**>(&res));
    if (!res) return -1;

    // Each line's words with where they are.
    std::vector<OLine> lines;
    IVectorViewRaw* lv = nullptr;
    res->get_Lines(reinterpret_cast<void**>(&lv));
    if (lv)
    {
        UINT32 n = 0;
        lv->get_Size(&n);
        for (UINT32 i = 0; i < n && i < 200; ++i)
        {
            IOcrLine* line = nullptr;
            if (FAILED(lv->GetAt(i, reinterpret_cast<void**>(&line))) || !line) continue;
            std::vector<OWord> words;
            IVectorViewRaw* wv = nullptr;
            if (SUCCEEDED(line->get_Words(reinterpret_cast<void**>(&wv))) && wv)
            {
                UINT32 nw = 0;
                wv->get_Size(&nw);
                for (UINT32 k = 0; k < nw && k < 400; ++k)
                {
                    IOcrWord* w = nullptr;
                    RectF r{};
                    if (SUCCEEDED(wv->GetAt(k, reinterpret_cast<void**>(&w))) && w && SUCCEEDED(w->get_BoundingRect(&r)))
                    {
                        HSTRING hs = nullptr;
                        OWord wd{};
                        if (SUCCEEDED(w->get_Text(&hs))) wd.text = FromH(hs);
                        wd.x = r.x; wd.y = r.y; wd.w = r.w; wd.h = r.h;
                        if (!wd.text.empty() && wd.w > 0) words.push_back(wd);
                    }
                    Rel(w);
                }
                wv->Release();
            }
            line->Release();
            WordsToLines(words, lines);
        }
        lv->Release();
    }
    res->Release();
    LinesToPieces(lines, source, (float)m_ocrW, (float)m_ocrH, m_ocrTop, blocks, outBoxes);
    return 1;
}

void LiveTranslate::Tick(Renderer& r, const Config& cfg, HWND nearWnd, TvCaption& caption)
{
    if (!cfg.trEnabled)
    {
        Stop(caption, false);
        return;
    }
    if (!m_diskLoaded) LoadDiskCache();
    const bool offline = UseOffline(cfg);
    const ULONGLONG now = GetTickCount64();
    m_wantStudy = cfg.trLearn;
    const bool learnNow = cfg.trLearn && m_study->Loaded();
    const bool learnChanged = learnNow != m_learnShown;
    m_learnShown = learnNow;
    // Nothing to do until the offline files are downloaded (checked every couple of seconds).
    if (now - m_installCheck > 2000) { m_installCheck = now; m_installed = ReaderInstalled(cfg) && TranslatorInstalled(cfg); }
    if (!m_installed) return;
    if (offline) EnsureThreads();
    else if (!InitOcr(cfg.trSource)) return;
    else EnsureThreads();
    // The game's language: Japanese, or Korean when the offline reader has found the screen is Korean.
    const int src = offline && cfg.trSource == 0 && m_ocrKorean ? 3 : cfg.trSource;
    const std::wstring tag = std::wstring(TrSourceShort(src)) + L" \u2192 " + TrTargetShort(cfg.trTarget);
    // (The cache key's start: Google's codes for the two languages, "ja-en|" for Japanese to English.)
    const std::wstring prefix = FromUtf8(kSources[std::clamp(src, 0, kSourceCount - 1)].google) + L"-" +
                                FromUtf8(kTargets[std::clamp(cfg.trTarget, 0, kTargetCount - 1)].google) + L"|";
    bool changed = learnChanged;   // (learning mode switched on or off, or its dictionary just loaded: redraw)

    // A controller button pressed (A to move the dialogue on, a d-pad press in a menu): the screen is
    // read half a second later, without waiting for the picture to settle. (XInput, any controller.)
    if (offline && now - m_padPolled >= 30)
    {
        m_padPolled = now;
        using GetStateFn = DWORD(WINAPI*)(DWORD, void*);
        static GetStateFn getState = [] {
            HMODULE x = LoadLibraryW(L"xinput1_4.dll");
            if (!x) x = LoadLibraryW(L"xinput9_1_0.dll");
            return x ? reinterpret_cast<GetStateFn>(GetProcAddress(x, "XInputGetState")) : nullptr;
        }();
        if (getState)
        {
            struct { DWORD packet; WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; } st{};
            WORD all = 0;
            for (DWORD i = 0; i < 4; ++i)
                if (getState(i, &st) == ERROR_SUCCESS) all |= st.buttons;
            const WORD pressed = all & ~m_padButtons;
            m_padButtons = all;
            // A B X Y, the d-pad and the shoulders (not Start or the sticks).
            if (pressed & 0xF30F) m_padReadAt = now + 500;
        }
    }

    // 1. Reading. The offline reader (PaddleOCR): the game's picture, read again only when it has
    // changed (and has stopped changing, or every few seconds while it keeps moving); what it
    // reads replaces what's shown. Or Windows' reader, about twice a second (below).
    if (offline)
    {
        {
            std::lock_guard<std::mutex> l(m_mx);
            if (m_visHasDone)
            {
                m_visHasDone = false;
                std::vector<Tracked> next;
                for (size_t i = 0; i < m_visBlocks.size() && i < m_visBoxes.size(); ++i)
                {
                    const std::wstring& text = m_visBlocks[i];
                    const TrBox& b = m_visBoxes[i];
                    // What was read in the same place last time (its top-left corner close by).
                    const Tracked* here = nullptr;
                    for (const Tracked& t : m_tracked)
                        if (std::fabs(t.box.x0 - b.x0) < 0.03f && std::fabs(t.box.y0 - b.y0) < 0.025f) { here = &t; break; }
                    const auto same = std::find_if(m_tracked.begin(), m_tracked.end(), [&](const Tracked& t) { return t.text == text; });
                    Tracked n{ text, b, now };
                    if (here && here->text == text) { n = *here; n.lastSeen = now; n.growing = false; ++n.seen; }
                    else if (here && SimilarText(here->text, text))
                    {
                        // The same text, a character misread this time: keep the earlier reading (and its translation).
                        n = *here; n.lastSeen = now; n.growing = false; ++n.seen;
                    }
                    else if (here && text.size() > here->text.size() && text.compare(0, here->text.size(), here->text) == 0)
                    {
                        // Dialogue still printing letter by letter: not translated until it stops growing.
                        n.growing = true;
                    }
                    else if (same != m_tracked.end() && std::fabs((same->box.y0 + same->box.y1) - (b.y0 + b.y1)) < 0.03f)
                    {
                        n = *same; n.lastSeen = now; n.growing = false; ++n.seen;
                    }
                    next.push_back(n);
                }
                m_tracked.swap(next);
                changed = true;
            }
        }
        if (now - m_lastGrab >= 400)
        {
            m_lastGrab = now;
            std::vector<uint8_t> px;
            UINT w = 0, h = 0;
            const bool region = m_region.on;
            const float top = region ? 0.0f : cfg.trArea == 1 ? 0.55f : 0.0f;
            if (r.ReadSourceGray(top, px, w, h, 3) && w >= 64 && h >= 16)
            {
                // An area picked to translate (Ctrl+Alt+R): only that part of the picture is read.
                float left = 0.0f, ptop = top, wfrac = 1.0f, hfrac = 1.0f - top;
                if (region)
                {
                    const UINT x0 = (UINT)std::clamp(m_region.x0 * w, 0.0f, (float)w - 16), x1 = (UINT)std::clamp(m_region.x1 * w, (float)x0 + 16, (float)w);
                    const UINT y0 = (UINT)std::clamp(m_region.y0 * h, 0.0f, (float)h - 16), y1 = (UINT)std::clamp(m_region.y1 * h, (float)y0 + 16, (float)h);
                    std::vector<uint8_t> crop((size_t)(x1 - x0) * (y1 - y0) * 4);
                    for (UINT y = y0; y < y1; ++y) memcpy(&crop[(size_t)(y - y0) * (x1 - x0) * 4], &px[((size_t)y * w + x0) * 4], (size_t)(x1 - x0) * 4);
                    left = (float)x0 / w; ptop = (float)y0 / h; wfrac = (float)(x1 - x0) / w; hfrac = (float)(y1 - y0) / h;
                    px.swap(crop);
                    w = x1 - x0; h = y1 - y0;
                }
                // A 192 x 108 thumbnail (each cell the average of its pixels), to see whether the
                // picture has changed. Text changes are small (a list scrolling one row, the cursor
                // moving), so it counts the cells that changed rather than the average change.
                constexpr int TW = 192, TH = 108;
                std::vector<uint8_t> th(TW * TH);
                for (int ty = 0; ty < TH; ++ty)
                {
                    const UINT ya = ty * h / TH, yb = std::max(ya + 1, (UINT)((ty + 1) * h / TH));
                    for (int tx = 0; tx < TW; ++tx)
                    {
                        const UINT xa = tx * w / TW, xb = std::max(xa + 1, (UINT)((tx + 1) * w / TW));
                        unsigned sum = 0, n = 0;
                        for (UINT y = ya; y < yb; y += 2)
                            for (UINT x = xa; x < xb; x += 2)
                            {
                                const uint8_t* q = &px[((size_t)y * w + x) * 4];
                                sum += (q[0] * 29 + q[1] * 150 + q[2] * 77) >> 8;
                                ++n;
                            }
                        th[ty * TW + tx] = (uint8_t)(n ? sum / n : 0);
                    }
                }
                auto cellsChanged = [&](const std::vector<uint8_t>& o) {
                    if (o.size() != th.size()) return (int)th.size();
                    int c = 0;
                    for (size_t i = 0; i < th.size(); ++i) if (std::abs((int)th[i] - (int)o[i]) > 12) ++c;
                    return c;
                };
                bool settled = cellsChanged(m_prevThumb) <= 2;
                // Changed since the last reading; or, as a safety net, a few seconds since it.
                bool changedPic = cellsChanged(m_sentThumb) >= 4 || now - m_visLastCall > 4000;
                if (cellsChanged(m_sentThumb) >= 4) m_confirmReads = 0;
                m_prevThumb = th;
                // A controller button just pressed (the game's text moving on): read a moment after it.
                if (m_padReadAt && now >= m_padReadAt) { m_padReadAt = 0; changedPic = true; settled = true; }
                // New text read only once: read again soon to confirm it (twice at most per change).
                bool unconfirmed = false;
                for (const Tracked& t : m_tracked)
                    if (!t.growing && t.seen == 0 && !FindTranslation(prefix, t.text)) { unconfirmed = true; break; }
                unconfirmed = unconfirmed && m_confirmReads < 2;
                std::lock_guard<std::mutex> l(m_mx);
                const bool free = !m_visBusy && !m_visHasReq && (!m_visFailAt || now - m_visFailAt > 8000);
                bool typing = false;
                for (const Tracked& t : m_tracked) typing = typing || t.growing;
                // (Text still printing: read again soon, so it's translated as soon as it's complete.)
                const bool soon = typing || unconfirmed;
                if (free && (changedPic || soon) && (settled || soon || now - m_visLastCall > 3000) && now - m_visLastCall > (soon ? 400u : 700u))
                {
                    m_visPx.swap(px);
                    m_visSource = cfg.trSource;
                    m_visW = w; m_visH = h; m_visTop = ptop; m_visLeft = left; m_visWFrac = wfrac; m_visHFrac = hfrac;
                    m_visHasReq = true;
                    if (unconfirmed && !changedPic) ++m_confirmReads;
                    m_sentThumb = th;
                    m_visLastCall = now;
                    m_vcv.notify_all();
                }
            }
        }
    }
    else if (m_op)
    {
        std::vector<std::wstring> blocks;
        std::vector<TrBox> boxes;
        const int st = PollOcr(blocks, boxes, cfg.trSource);
        if (st != 0) { reinterpret_cast<IUnknown*>(m_op)->Release(); m_op = nullptr; }
        if (st == 1)
        {
            // Windows reads the same screen a little differently each time (a piece missed, a
            // paragraph read as one piece or two), so what's shown is held steady:
            //  - a piece is taken once it reads the same twice in a row (text printed letter by
            //    letter, fading or scrolling waits until it has settled);
            //  - once shown it stays, in the same place, until it hasn't been read for a while;
            //  - a different reading of the same spot only takes over if what was there has gone
            //    from the screen, or the new reading has held for several reads.
            // (Counted per kind of read: the three kinds take turns.)
            std::map<std::wstring, int>& prevStreak = m_streak[m_readPass];
            std::map<std::wstring, int> streak;
            for (const auto& t : blocks) { const auto it = prevStreak.find(t); streak[t] = it == prevStreak.end() ? 1 : it->second + 1; }
            prevStreak.swap(streak);
            const std::map<std::wstring, int>& cur = prevStreak;
            auto overlap = [](const TrBox& a, const TrBox& b) {
                const float ix = std::min(a.x1, b.x1) - std::max(a.x0, b.x0), iy = std::min(a.y1, b.y1) - std::max(a.y0, b.y0);
                if (ix <= 0 || iy <= 0) return false;
                const float sa = (a.x1 - a.x0) * (a.y1 - a.y0), sb = (b.x1 - b.x0) * (b.y1 - b.y0);
                return ix * iy >= 0.4f * std::min(sa, sb);
            };
            for (size_t i = 0; i < blocks.size() && i < boxes.size(); ++i)
            {
                const int n = cur.at(blocks[i]);
                auto same = std::find_if(m_tracked.begin(), m_tracked.end(), [&](const Tracked& t) { return t.text == blocks[i]; });
                if (same != m_tracked.end())
                {
                    same->lastSeen = now;
                    const TrBox& o = same->box;
                    const TrBox& b = boxes[i];
                    if (std::fabs((o.x0 + o.x1) - (b.x0 + b.x1)) > 0.08f || std::fabs((o.y0 + o.y1) - (b.y0 + b.y1)) > 0.08f) same->box = b;   // it really moved
                    continue;
                }
                if (n < 2) continue;   // (a piece already shown is kept up by any read of it)
                bool allowed = true;
                for (const Tracked& t : m_tracked)
                    if (overlap(t.box, boxes[i]) && now - t.lastSeen < 1800 && n < 3) { allowed = false; break; }   // (still being read by some kind of read)
                if (!allowed) continue;
                m_tracked.erase(std::remove_if(m_tracked.begin(), m_tracked.end(), [&](const Tracked& t) { return overlap(t.box, boxes[i]); }), m_tracked.end());
                m_tracked.push_back(Tracked{ blocks[i], boxes[i], now });
            }
            // Gone from the screen: after a couple of seconds unread (at once if nothing at all is read for a while).
            if (!blocks.empty()) m_lastAnyText = now;
            const ULONGLONG keep = (now - m_lastAnyText > 2500) ? 0 : 5000;   // (each kind of read comes round about every 1.5 to 2 seconds)
            m_tracked.erase(std::remove_if(m_tracked.begin(), m_tracked.end(), [&](const Tracked& t) { return now - t.lastSeen > keep; }), m_tracked.end());
            changed = true;
        }
    }
    else if (now - m_lastGrab >= 450)
    {
        std::vector<uint8_t> gray;
        UINT w = 0, h = 0;
        const float top = cfg.trArea == 1 ? 0.55f : 0.0f;
        const int pass = (m_pass + 1) % 3;
        if (r.ReadSourceGray(top, gray, w, h, pass) && w >= 64 && h >= 16)   // (Windows' reader)
        {
            m_ocrW = w; m_ocrH = h; m_ocrTop = top;
            m_pass = pass;
            // Pixel fonts: a light 3 x 3 blur rounds off the staircase edges that trip the reader up.
            if (cfg.trPixel)
            {
                std::vector<uint8_t> b(gray.size());
                for (UINT y = 0; y < h; ++y)
                    for (UINT x = 0; x < w; ++x)
                    {
                        int sum = 0, cnt = 0;
                        for (int dy = -1; dy <= 1; ++dy)
                            for (int dx = -1; dx <= 1; ++dx)
                            {
                                const int yy = (int)y + dy, xx = (int)x + dx;
                                if (yy >= 0 && xx >= 0 && yy < (int)h && xx < (int)w) { sum += gray[(size_t)yy * w + xx]; ++cnt; }
                            }
                        b[(size_t)y * w + x] = (uint8_t)(sum / cnt);
                    }
                gray.swap(b);
            }
            // Three kinds of read in turn: plain brightness; the lowest colour channel (white text
            // on a coloured box, e.g. a highlighted menu item); the highest (yellow or coloured
            // text). The last two with local contrast boosted.
            if (m_pass != 0)
            {
                std::vector<uint32_t> integ((size_t)(w + 1) * (h + 1), 0);
                for (UINT y = 0; y < h; ++y)
                {
                    uint32_t row = 0;
                    for (UINT x = 0; x < w; ++x)
                    {
                        row += gray[(size_t)y * w + x];
                        integ[(size_t)(y + 1) * (w + 1) + x + 1] = integ[(size_t)y * (w + 1) + x + 1] + row;
                    }
                }
                const int rad = std::max(8, (int)h / 60);
                std::vector<uint8_t> e(gray.size());
                for (UINT y = 0; y < h; ++y)
                {
                    const int ya = std::max(0, (int)y - rad), yb = std::min((int)h, (int)y + rad + 1);
                    for (UINT x = 0; x < w; ++x)
                    {
                        const int xa = std::max(0, (int)x - rad), xb = std::min((int)w, (int)x + rad + 1);
                        const uint32_t sum = integ[(size_t)yb * (w + 1) + xb] - integ[(size_t)ya * (w + 1) + xb] - integ[(size_t)yb * (w + 1) + xa] + integ[(size_t)ya * (w + 1) + xa];
                        const float mean = (float)sum / ((yb - ya) * (xb - xa));
                        const float v = 128.0f + (gray[(size_t)y * w + x] - mean) * 2.0f;
                        e[(size_t)y * w + x] = (uint8_t)std::clamp((int)v, 0, 255);
                    }
                }
                gray.swap(e);
            }
            m_readPass = m_pass;
            StartOcr(gray, w, h);
        }
        m_lastGrab = now;
    }

    // 2. Translations that came back: into the cache, one box at a time.
    {
        std::lock_guard<std::mutex> l(m_mx);
        if (m_hasDone)
        {
            if (m_cache.size() > 50000) m_cache.clear();
            m_fuzzy.clear();   // (new translations: near-matches looked for again)
            for (size_t i = 0; i < m_doneBlocks.size() && i < m_doneOut.size(); ++i)
                if (!m_doneOut[i].empty())
                {
                    m_cache[m_donePrefix + m_doneBlocks[i]] = m_doneOut[i];
                    if (m_doneOut[i][0] != L'\x01' && m_donePrefix == L"ja-en|") SaveToDiskCache(m_doneBlocks[i], m_doneOut[i]);   // (the file is Japanese to English)
                }
            m_doneBlocks.clear();
            m_doneOut.clear();
            m_hasDone = false;
            changed = true;
        }
    }

    // 3. Settled boxes not translated yet: one request for all of them.
    if (changed)
    {
        std::vector<std::wstring> need;
        for (const Tracked& t : m_tracked)
            // (New text is translated once it has been read the same twice: one-off misreads, a
            // blinking prompt or a flicker of an animated background aren't sent to the translator.)
            if (!t.growing && (!offline || t.seen >= 1) && !FindTranslation(prefix, t.text) && std::find(need.begin(), need.end(), t.text) == need.end())
                need.push_back(t.text);
        if (!need.empty())
        {
            std::lock_guard<std::mutex> l(m_mx);
            if (m_failAt && now - m_failAt < 5000) need.clear();
            if (!need.empty() && !(m_busy && m_reqBlocks == need && m_reqPrefix == prefix) && !(m_hasReq && m_reqBlocks == need && m_reqPrefix == prefix))
            {
                m_reqBlocks = need;
                m_reqPrefix = prefix;
                m_reqEngine = cfg.trEngine;
                m_reqContext.clear();
                for (const Tracked& t : m_tracked) { if (m_reqContext.size() > 1500) break; m_reqContext += t.text + L"\n"; }
                m_hasReq = true;
                m_cv.notify_all();
            }
        }
        UpdateCaption(cfg, nearWnd, caption, prefix, tag);
    }
}

// Shows what's translated of what's on screen now: each just below its own text, or
// all in one bar. What has gone from the screen goes from the caption too.
void LiveTranslate::UpdateCaption(const Config& cfg, HWND nearWnd, TvCaption& caption, const std::wstring& prefix, const std::wstring& tag)
{
    std::vector<TvLabel> labels, textBoxes;
    std::wstring bar, key = std::to_wstring(cfg.trCaption) + (cfg.trLearn && m_study->Loaded() ? L"L|" : L"|");
    for (const Tracked& t : m_tracked)
    {
        TvLabel tb;
        tb.x0 = t.box.x0; tb.y0 = t.box.y0; tb.x1 = t.box.x1; tb.y1 = t.box.y1; tb.lineH = t.box.lineH;
        textBoxes.push_back(tb);
    }
    // The game's HUD boxes (flat_rects) and tr_avoid's boxes: captions keep off them too.
    for (const std::wstring* list : { &cfg.flatRects, &cfg.trAvoid })
        for (const Config::Rect& r : Config::ParseRects(*list))
        {
            TvLabel tb;
            tb.x0 = r.x; tb.y0 = r.y; tb.x1 = r.x + r.w; tb.y1 = r.y + r.h; tb.lineH = 0.0f;
            textBoxes.push_back(tb);
        }
    // In reading order (top to bottom, then left to right), for the one-bar caption.
    std::vector<const Tracked*> order;
    for (const Tracked& t : m_tracked) order.push_back(&t);
    std::sort(order.begin(), order.end(), [](const Tracked* a, const Tracked* b) {
        return std::fabs(a->box.y0 - b->box.y0) > 0.02f ? a->box.y0 < b->box.y0 : a->box.x0 < b->box.x0; });
    for (const Tracked* t : order)
    {
        const std::wstring* found = t->growing ? nullptr : FindTranslation(prefix, t->text);
        if (!found || found->empty() || (*found)[0] == L'\x01') continue;
        const std::pair<const std::wstring, std::wstring> entry{ t->text, *found };
        const auto it = &entry;
        const TrBox& b = t->box;
        TvLabel lb;
        lb.text = it->second; lb.x0 = b.x0; lb.y0 = b.y0; lb.x1 = b.x1; lb.y1 = b.y1; lb.lineH = b.lineH;
        if (cfg.trLearn && LyricsText::HasHangul(t->text))
            lb.romaji = LyricsText::Romaja(t->text);   // Korean: romaja (no furigana)
        else if (cfg.trLearn && m_study->Loaded())
        {
            // Learning mode: the Japanese with furigana, and romaji (worked out once per piece).
            auto rc = m_rubyCache.find(t->text);
            if (rc == m_rubyCache.end())
            {
                if (m_rubyCache.size() > 2000) m_rubyCache.clear();
                const std::vector<StudyWord> words = m_study->Words(t->text);
                rc = m_rubyCache.emplace(t->text, std::make_pair(m_study->Furigana(words), m_study->Romaji(words))).first;
            }
            lb.ruby = rc->second.first;
            lb.romaji = rc->second.second;
            if (cfg.trTarget == 1)
            {
                // Into Japanese (English song lyrics): the readings go on the translation instead, as
                // 漢字(かんじ), with its romaji; the source isn't Japanese, so nothing goes over it.
                const std::wstring k = L"\x02" + it->second;
                auto tc = m_rubyCache.find(k);
                if (tc == m_rubyCache.end())
                {
                    const std::vector<StudyWord> words = m_study->Words(it->second);
                    tc = m_rubyCache.emplace(k, std::make_pair(m_study->Furigana(words), m_study->Romaji(words))).first;
                }
                std::wstring annotated;
                for (const auto& pc : tc->second.first)
                    annotated += pc.second.empty() ? pc.first : pc.first + L"(" + pc.second + L")";
                lb.text = annotated.empty() ? it->second : annotated;
                lb.ruby.clear();
                lb.romaji = tc->second.second;
            }
        }
        labels.push_back(lb);
        if (!bar.empty()) bar += L'\n';
        if (!lb.romaji.empty()) bar += lb.romaji + L"  \u2014  ";
        bar += it->second;
        // (positions rounded, so a pixel's wobble in the reading doesn't redraw it)
        wchar_t pos[64];
        swprintf_s(pos, L"@%d,%d,%d;", (int)(b.x0 * 100), (int)(b.y1 * 100), (int)(b.x1 * 100));
        key += it->second + pos;
    }
    const ULONGLONG now = GetTickCount64();
    if (labels.empty())
    {
        // Nothing to show: off after a moment (not on every flicker of the reading).
        if (!m_shownKey.empty())
        {
            if (!m_emptySince) m_emptySince = now;
            if (now - m_emptySince > 700) { caption.Hide(); m_shownKey.clear(); m_emptySince = 0; }
        }
        return;
    }
    m_emptySince = 0;
    if (key == m_shownKey) return;
    m_shownKey = key;
    if (cfg.trCaption == 0) caption.ShowLabels(labels, textBoxes, cfg.trTarget, nearWnd);
    else caption.Show(bar, tag, cfg.tvSkin, cfg.trTarget, nearWnd, cfg.trCaption == 2);
}

// The translation of a piece: exactly this text, or else the same text read a character or so
// differently before (an OCR slip shouldn't cost a new translation, or give a different one).
const std::wstring* LiveTranslate::FindTranslation(const std::wstring& prefix, const std::wstring& text)
{
    const auto it = m_cache.find(prefix + text);
    if (it != m_cache.end()) return &it->second;
    if (text.size() < 4) return nullptr;
    const auto fz = m_fuzzy.find(text);
    if (fz != m_fuzzy.end())
    {
        if (fz->second.empty()) return nullptr;
        const auto it2 = m_cache.find(fz->second);
        if (it2 != m_cache.end()) return &it2->second;
    }
    const std::wstring key = prefix + text;
    const std::wstring* best = nullptr;
    std::wstring bestKey;
    for (const auto& kv : m_cache)
    {
        if (kv.first.size() + 3 < key.size() || kv.first.size() > key.size() + 3) continue;
        if (kv.first.compare(0, prefix.size(), prefix) != 0 || kv.second.empty() || kv.second[0] == L'\x01') continue;
        if (SimilarText(kv.first.substr(prefix.size()), text)) { best = &kv.second; bestKey = kv.first; break; }
    }
    if (m_fuzzy.size() > 5000) m_fuzzy.clear();
    m_fuzzy[text] = bestKey;   // (remembered, so the search runs once per new text; "" for none)
    return best;
}

// Translations are kept in models\translate\translations.txt (one per line: Japanese, a tab,
// English), so a screen seen before comes up at once, in this session or a later one.
void LiveTranslate::LoadDiskCache()
{
    m_diskLoaded = true;
    FILE* f = _wfopen((ModelsDir() + L"\\translations.txt").c_str(), L"rb");
    if (!f) return;
    std::string all;
    char buf[65536];
    size_t got;
    while ((got = fread(buf, 1, sizeof(buf), f)) > 0) all.append(buf, got);
    fclose(f);
    size_t p = 0, n = 0;
    while (p < all.size())
    {
        size_t e = all.find('\n', p);
        if (e == std::string::npos) e = all.size();
        const size_t t = all.find('\t', p);
        if (t != std::string::npos && t < e)
        {
            std::string en = all.substr(t + 1, e - t - 1);
            while (!en.empty() && (en.back() == '\r')) en.pop_back();
            if (!en.empty()) { m_cache[L"ja-en|" + FromUtf8(all.substr(p, t - p))] = FromUtf8(en); ++n; }
        }
        p = e + 1;
    }
    Log("Translations from earlier sessions: %zu", n);
}

void LiveTranslate::SaveToDiskCache(const std::wstring& ja, const std::wstring& en)
{
    FILE* f = _wfopen((ModelsDir() + L"\\translations.txt").c_str(), L"ab");
    if (!f) return;
    auto u8 = [](const std::wstring& w) {
        if (w.empty()) return std::string();
        const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
        std::string s(n, '\0');
        WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
        for (char& c : s) if (c == '\t' || c == '\n' || c == '\r') c = ' ';
        return s;
    };
    const std::string line = u8(ja) + "\t" + u8(en) + "\n";
    fwrite(line.data(), 1, line.size(), f);
    fclose(f);
}

// models\translate\glossary.txt, yours to edit: one name or term per line, the game's own text, a tab,
// then the English to use ("ジーク<TAB>Siegfried"). Lines after a [program.exe] line are for that game
// only; lines before any are for every game. # starts a comment. A piece of text that is exactly a term
// is translated as it, without asking a translator; terms inside longer text are put in in English
// before it's translated, so names come out the same every time.
void LiveTranslate::LoadGlossary(const std::wstring& game)
{
    const std::wstring path = ModelsDir() + L"\\glossary.txt";
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    const bool there = GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa) != 0;
    if (there && CompareFileTime(&fa.ftLastWriteTime, &m_glossaryTime) == 0 && game == m_glossaryGame) return;
    m_glossaryTime = there ? fa.ftLastWriteTime : FILETIME{};
    m_glossaryGame = game;
    m_glossary.clear();
    if (!there) return;
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return;
    std::string all;
    char buf[16384];
    size_t got;
    while ((got = fread(buf, 1, sizeof(buf), f)) > 0) all.append(buf, got);
    fclose(f);
    if (all.size() >= 3 && (unsigned char)all[0] == 0xEF && (unsigned char)all[1] == 0xBB && (unsigned char)all[2] == 0xBF) all.erase(0, 3);
    std::wstring lgame = game;
    for (wchar_t& c : lgame) c = (wchar_t)towlower(c);
    bool forThis = true;   // (before any [program.exe] line: every game)
    size_t p = 0;
    while (p < all.size())
    {
        size_t e = all.find('\n', p);
        if (e == std::string::npos) e = all.size();
        std::wstring line = FromUtf8(all.substr(p, e - p));
        p = e + 1;
        while (!line.empty() && (line.back() == L'\r' || line.back() == L' ')) line.pop_back();
        if (line.empty() || line[0] == L'#') continue;
        if (line[0] == L'[' && line.back() == L']')
        {
            std::wstring g = line.substr(1, line.size() - 2);
            for (wchar_t& c : g) c = (wchar_t)towlower(c);
            forThis = g == L"*" || g == lgame;
            continue;
        }
        const size_t t = line.find(L'\t');
        if (!forThis || t == std::wstring::npos || t == 0 || t + 1 >= line.size()) continue;
        m_glossary.push_back({ line.substr(0, t), line.substr(t + 1) });
    }
    // Longest first, so a full name wins over a part of it.
    std::stable_sort(m_glossary.begin(), m_glossary.end(), [](const GlossaryTerm& a, const GlossaryTerm& b) { return a.from.size() > b.from.size(); });
    Log("Translation glossary: %zu terms for %s", m_glossary.size(), game.empty() ? "every game" : Narrow(game).c_str());
}

void LiveTranslate::SetRegion(bool on, float x0, float y0, float x1, float y1)
{
    m_region = Region{ on, std::clamp(std::min(x0, x1), 0.0f, 1.0f), std::clamp(std::min(y0, y1), 0.0f, 1.0f),
                       std::clamp(std::max(x0, x1), 0.0f, 1.0f), std::clamp(std::max(y0, y1), 0.0f, 1.0f) };
    m_tracked.clear();
    m_prevThumb.clear(); m_sentThumb.clear(); m_visLastCall = 0;   // (read again straight away)
    m_shownKey.clear();
}

std::vector<std::pair<std::wstring, std::wstring>> LiveTranslate::OnScreen() const
{
    std::vector<std::pair<std::wstring, std::wstring>> out;
    std::vector<const Tracked*> order;
    for (const Tracked& t : m_tracked) order.push_back(&t);
    std::sort(order.begin(), order.end(), [](const Tracked* a, const Tracked* b) {
        return std::fabs(a->box.y0 - b->box.y0) > 0.02f ? a->box.y0 < b->box.y0 : a->box.x0 < b->box.x0; });
    for (const Tracked* t : order)
    {
        std::wstring en;
        for (const auto& kv : m_cache)   // (any translator setting: the newest one wins)
            if (kv.first.size() > t->text.size() && kv.first.compare(kv.first.size() - t->text.size(), t->text.size(), t->text) == 0 &&
                kv.first[kv.first.size() - t->text.size() - 1] == L'|' && !kv.second.empty() && kv.second[0] != L'\x01')
                en = kv.second;
        out.emplace_back(t->text, en);
    }
    return out;
}

void LiveTranslate::Stop(TvCaption& caption, bool freeNow)
{
    caption.Hide();
    (void)freeNow;
    m_tracked.clear(); for (auto& s : m_streak) s.clear();
    // Forget what was last read too, so the screen is read again straight away when translation
    // comes back on (even if the picture hasn't changed, e.g. a menu you're sitting on).
    m_prevThumb.clear(); m_sentThumb.clear(); m_visLastCall = 0;
    m_shownKey.clear(); m_emptySince = 0;
}

bool LiveTranslate::KoreanInstalled()
{
    const std::wstring dir = ModelsDir();
    for (const wchar_t* f : OfflineOcr::kKoreanFiles)
        if (GetFileAttributesW((dir + L"\\" + f).c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    for (const wchar_t* f : OfflineOcr::kV6Files)
        if (GetFileAttributesW((dir + L"\\" + f).c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    return true;
}

bool LiveTranslate::ReaderInstalled(const Config& cfg)
{
    if (!UseOffline(cfg)) return true;   // (Windows' reader: checked when it starts)
    const std::wstring dir = ModelsDir();
    for (const wchar_t* f : OfflineOcr::kFiles)
        if (GetFileAttributesW((dir + L"\\" + f).c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    return true;
}

bool LiveTranslate::TranslatorInstalled(const Config&) { return true; }   // (Google: nothing to install)

std::wstring LiveTranslate::Status(const Config& cfg)
{
    if (!ReaderInstalled(cfg) || !TranslatorInstalled(cfg)) return L"NOT INSTALLED";
    if (!UseOffline(cfg) && !InitOcr(cfg.trSource)) return kReaderMissing[std::clamp(cfg.trSource, 0, kSourceCount - 1)];
    std::lock_guard<std::mutex> l(m_mx);
    if (!m_visError.empty()) return m_visError;
    if (!m_lastError.empty()) return m_lastError;
    return L"READY";
}

std::wstring LiveTranslate::ModelsDir() { return ExeDir() + L"\\models\\translate"; }

bool LiveTranslate::OfflineInstalled()
{
    const std::wstring dir = ModelsDir();
    for (const wchar_t* f : OfflineOcr::kFiles)
        if (GetFileAttributesW((dir + L"\\" + f).c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    return true;
}

bool LiveTranslate::UseOffline(const Config& cfg) { return cfg.trReader != 1; }

LiveTranslate::LiveTranslate() : m_ocr(new OfflineOcr), m_study(new JapaneseStudy) {}

void LiveTranslate::EnsureThreads()
{
    if (!m_thread.joinable()) m_thread = std::thread(&LiveTranslate::Worker, this);
    if (!m_visThread.joinable()) m_visThread = std::thread(&LiveTranslate::VisionWorker, this);
}

// The translator thread: each new piece of text through the offline translator, one at a time,
// each handed back as soon as it's done (a menu fills in item by item).
void LiveTranslate::Worker()
{
    for (;;)
    {
        std::vector<std::wstring> blocks;
        std::wstring prefix, game;
        {
            std::unique_lock<std::mutex> l(m_mx);
            m_cv.wait(l, [this] { return m_quit || m_hasReq; });
            if (m_quit) return;
            blocks = m_reqBlocks; prefix = m_reqPrefix;
            game = m_game;
            m_hasReq = false;
            m_busy = true;
        }
        const size_t dash = prefix.find(L'-'), bar = prefix.find(L'|');
        const std::wstring sl = dash == std::wstring::npos ? L"ja" : prefix.substr(0, dash);
        const std::wstring tl = dash == std::wstring::npos || bar == std::wstring::npos ? L"en" : prefix.substr(dash + 1, bar - dash - 1);
        LoadGlossary(game);
        // Four at a time, so a menu fills about four times as fast.
        bool failed = false;
        for (size_t start = 0; start < blocks.size() && !failed; start += 4)
        {
            {
                std::lock_guard<std::mutex> l(m_mx);
                if (m_quit || m_hasReq) break;   // the screen changed: the newest request first
            }
            const size_t n = std::min<size_t>(4, blocks.size() - start);
            std::vector<std::wstring> out(n), errs(n);
            std::vector<std::thread> th;
            for (size_t k = 0; k < n; ++k)
                th.emplace_back([&, k] {
                    // Your glossary first: a whole term as it is, or its terms put in in English.
                    std::wstring src = blocks[start + k];
                    for (const GlossaryTerm& gt : m_glossary)
                        if (src == gt.from) { out[k] = gt.to; return; }
                    for (const GlossaryTerm& gt : m_glossary)
                        for (size_t at = src.find(gt.from); at != std::wstring::npos; at = src.find(gt.from, at + gt.to.size()))
                            src.replace(at, gt.from.size(), gt.to);
                    out[k] = TranslateAny(src, sl, tl, errs[k]);
                });
            for (auto& t : th) t.join();
            std::lock_guard<std::mutex> l(m_mx);
            for (size_t k = 0; k < n; ++k)
            {
                const std::wstring& err = errs[k];
                m_lastError = err == L"STARTING" ? L"" : err;
                if (!err.empty()) { failed = true; continue; }
                std::wstring t = out[k];
                for (auto& ch : t) if (ch == L'\n' || ch == L'\r') ch = L' ';
                m_doneBlocks.push_back(blocks[start + k]);
                m_doneOut.push_back(t.empty() ? std::wstring(1, L'\x01') : t);   // (\x01: no usable translation; not asked again)
                m_donePrefix = prefix;
                m_hasDone = true;
            }
        }
        std::lock_guard<std::mutex> l(m_mx);
        m_busy = false;
        m_failAt = failed ? GetTickCount64() : 0;
    }
}

// The reader thread: the offline reader on the newest picture.
void LiveTranslate::VisionWorker()
{
    for (;;)
    {
        std::vector<uint8_t> px;
        int source = 0;
        UINT w = 0, h = 0;
        float top = 0, left = 0, wfrac = 1, hfrac = 1;
        {
            std::unique_lock<std::mutex> l(m_mx);
            m_vcv.wait(l, [this] { return m_quit || m_visHasReq; });
            if (m_quit) break;
            px.swap(m_visPx); source = m_visSource; w = m_visW; h = m_visH; top = m_visTop;
            left = m_visLeft; wfrac = m_visWFrac; hfrac = m_visHFrac;
            m_visHasReq = false;
            m_visBusy = true;
        }
        std::string e;
        std::vector<std::wstring> blocks;
        std::vector<TrBox> boxes;
        std::wstring err;
        if (m_wantStudy && !m_study->Loaded() && JapaneseStudy::Installed())
        {
            std::string se;
            if (m_study->Load(se)) Log("Learning mode: word splitter and dictionary loaded");
            else Log("Learning mode: %s", se.c_str());
        }
        if ((!m_ocr->Loaded() || m_reloadOcr.exchange(false)) && !m_ocr->Load(ModelsDir(), e))
        {
            err = L"READER ERROR";
            Log("Offline reader: couldn't load (%s)", e.c_str());
        }
        else
        {
            std::vector<OcrLine> read;
            const ULONGLONG t0 = GetTickCount64();
            if (m_ocr->Read(px, (int)w, (int)h, read, e))
            {
                // (The reader found the screen is Korean, or Japanese again: the pieces follow it.)
                const bool ko = m_ocr->Korean();
                if (ko != m_ocrKorean) Log(ko ? "Offline reader: the screen is in Korean, reading Korean" : "Offline reader: the screen is in Japanese again");
                m_ocrKorean = ko;
                const int src = source == 0 && ko ? 3 : source;
                std::vector<OLine> lines;
                for (const OcrLine& r : read) lines.push_back(OLine{ r.text, r.x0, r.y0, r.x1, r.y1 });
                LinesToPieces(lines, src, (float)w, (float)h, top, blocks, boxes, left, wfrac, hfrac);
                if (++m_visCalls == 1 || m_visCalls % 100 == 0)
                    Log("Offline reader: %zu lines, %zu pieces in %llu ms", read.size(), blocks.size(), GetTickCount64() - t0);
            }
            else { err = L"READER ERROR"; Log("Offline reader: %s", e.c_str()); }
        }
        std::lock_guard<std::mutex> l(m_mx);
        m_visBusy = false;
        m_visError = err;
        if (err.empty())
        {
            m_visBlocks.swap(blocks);
            m_visBoxes.swap(boxes);
            m_visHasDone = true;
            m_visFailAt = 0;
        }
        else m_visFailAt = GetTickCount64();
    }
}

std::wstring ProtectKey(const std::wstring& plain)
{
    if (plain.empty()) return {};
    DATA_BLOB in{ (DWORD)(plain.size() * sizeof(wchar_t)), (BYTE*)plain.data() }, out{};
    if (!CryptProtectData(&in, L"StereoForge translation key", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
    DWORD n = 0;
    CryptBinaryToStringW(out.pbData, out.cbData, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, nullptr, &n);
    std::wstring s(n, L'\0');
    CryptBinaryToStringW(out.pbData, out.cbData, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, &s[0], &n);
    s.resize(n);
    LocalFree(out.pbData);
    return s;
}

std::wstring UnprotectKey(const std::wstring& stored)
{
    if (stored.empty()) return {};
    DWORD n = 0;
    if (!CryptStringToBinaryW(stored.c_str(), 0, CRYPT_STRING_BASE64, nullptr, &n, nullptr, nullptr)) return {};
    std::vector<BYTE> bin(n);
    if (!CryptStringToBinaryW(stored.c_str(), 0, CRYPT_STRING_BASE64, bin.data(), &n, nullptr, nullptr)) return {};
    DATA_BLOB in{ n, bin.data() }, out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
    std::wstring s(reinterpret_cast<wchar_t*>(out.pbData), out.cbData / sizeof(wchar_t));
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return s;
}
