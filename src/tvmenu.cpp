#include "tvmenu.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <vector>
#include <mmsystem.h>

// The look: a flagship TV's on-screen menu. A smoked-glass panel with rounded
// corners, a soft shadow and a fine bright rim; smooth type; a glowing pill
// on the chosen line; slim gradient sliders with a knob. Drawn at the
// screen's own resolution into a see-through (per-pixel alpha) window.
namespace
{
    constexpr UINT WM_TV_KEY = WM_APP + 30;
    constexpr UINT_PTR kTopTimer = 1;    // stays on top; the clock and live pages
    constexpr UINT_PTR kFadeTimer = 2;   // fading in and out

    // Menu sounds: short, quiet, made here (a soft tick, a softer tock, a two-note chime).
    std::vector<char> MakeWav(const std::vector<std::pair<float, float>>& notes, float len, float amp)
    {
        const int rate = 44100, n = (int)(rate * len);
        std::vector<char> w(44 + n * 2);
        auto put32 = [&](int at, uint32_t v) { memcpy(&w[at], &v, 4); };
        auto put16 = [&](int at, uint16_t v) { memcpy(&w[at], &v, 2); };
        memcpy(&w[0], "RIFF", 4); put32(4, (uint32_t)(36 + n * 2)); memcpy(&w[8], "WAVEfmt ", 8);
        put32(16, 16); put16(20, 1); put16(22, 1); put32(24, rate); put32(28, rate * 2); put16(32, 2); put16(34, 16);
        memcpy(&w[36], "data", 4); put32(40, (uint32_t)(n * 2));
        for (int i = 0; i < n; ++i)
        {
            const float t = (float)i / rate;
            float v = 0.0f;
            for (const auto& nt : notes)   // (frequency, start time)
                if (t >= nt.second)
                {
                    const float tt = t - nt.second;
                    v += std::sin(6.2831853f * nt.first * tt) * std::exp(-tt * 38.0f) * std::min(1.0f, tt * 2000.0f);
                }
            const int16_t sv = (int16_t)std::clamp(v * amp * 32767.0f, -32767.0f, 32767.0f);
            memcpy(&w[44 + i * 2], &sv, 2);
        }
        return w;
    }
    const std::vector<char>& SoundWav(int which)
    {
        static const std::vector<char> s[4] = {
            MakeWav({ { 2400.0f, 0.0f } }, 0.06f, 0.10f),                            // move: a soft tick
            MakeWav({ { 1500.0f, 0.0f } }, 0.07f, 0.09f),                            // change: a softer tock
            MakeWav({ { 880.0f, 0.0f }, { 1318.5f, 0.07f } }, 0.22f, 0.08f),          // open: rising chime
            MakeWav({ { 1318.5f, 0.0f }, { 880.0f, 0.07f } }, 0.22f, 0.07f) };        // close: falling chime
        return s[std::clamp(which, 0, 3)];
    }

    struct C3 { float r, g, b; };
    constexpr C3 Rgb(int r, int g, int b) { return C3{ r / 255.0f, g / 255.0f, b / 255.0f }; }

    // A skin: language and colours.
    struct Skin
    {
        const wchar_t* name;
        const wchar_t* shortName;
        bool jp;                    // (unused: the language is its own setting now)
        C3 panelTop, panelBot;      // the glass, top to bottom
        float alphaTop, alphaBot;   // how solid the glass is (still see-through)
        C3 rim;                     // the fine bright edge
        C3 accent, accent2;         // sliders, ON, the page number, the title gem
        C3 title, sub, label, value, dim;
        C3 selTop, selBot, selText; // the chosen line's pill
        float track;                // slider track brightness (white on dark glass, black on light)
        bool light;                 // a light panel (no dark text shadows)
    };
    // The skins: colours only (the menu's language is its own setting). Smoke first: the default.
    const Skin kSkins[] = {
        // Smoke: just a light dark tint, so the game shows through whatever it is.
        { L"Smoke", L"SMOKE", false, Rgb(12, 12, 14), Rgb(0, 0, 0), 0.40f, 0.48f, Rgb(255, 255, 255),
          Rgb(235, 235, 240), Rgb(170, 175, 185), Rgb(255, 255, 255), Rgb(200, 202, 208), Rgb(225, 227, 232), Rgb(255, 255, 255),
          Rgb(165, 168, 176), Rgb(255, 255, 255), Rgb(200, 200, 205), Rgb(10, 10, 14), 0.16f, false },
        // Navy: deep sapphire glass with gold.
        { L"Navy", L"NAVY", false, Rgb(18, 30, 70), Rgb(5, 9, 26), 0.80f, 0.88f, Rgb(140, 175, 255),
          Rgb(255, 210, 110), Rgb(255, 150, 50), Rgb(255, 238, 200), Rgb(165, 185, 230), Rgb(205, 218, 250), Rgb(255, 255, 255),
          Rgb(125, 140, 180), Rgb(70, 120, 235), Rgb(30, 62, 160), Rgb(255, 255, 255), 0.14f, false },
        // Green phosphor: emerald glass.
        { L"Green phosphor", L"GREEN", false, Rgb(8, 34, 20), Rgb(2, 12, 7), 0.80f, 0.88f, Rgb(110, 255, 170),
          Rgb(110, 255, 170), Rgb(20, 190, 100), Rgb(215, 255, 230), Rgb(140, 210, 170), Rgb(160, 240, 190), Rgb(235, 255, 242),
          Rgb(95, 160, 125), Rgb(30, 160, 95), Rgb(10, 90, 50), Rgb(255, 255, 255), 0.14f, false },
        // Amber terminal: smoked bronze glass.
        { L"Amber terminal", L"AMBER", false, Rgb(44, 24, 6), Rgb(16, 8, 2), 0.80f, 0.88f, Rgb(255, 200, 110),
          Rgb(255, 190, 70), Rgb(235, 115, 20), Rgb(255, 230, 185), Rgb(215, 170, 115), Rgb(255, 210, 150), Rgb(255, 244, 225),
          Rgb(175, 130, 85), Rgb(215, 125, 30), Rgb(130, 65, 10), Rgb(255, 255, 255), 0.14f, false },
        // Teletext: black glass with bright primaries.
        { L"Teletext", L"TELETEXT", false, Rgb(14, 14, 20), Rgb(0, 0, 0), 0.82f, 0.90f, Rgb(110, 110, 255),
          Rgb(255, 235, 0), Rgb(0, 210, 255), Rgb(255, 238, 60), Rgb(120, 200, 255), Rgb(0, 230, 255), Rgb(255, 255, 255),
          Rgb(240, 90, 240), Rgb(0, 175, 70), Rgb(0, 100, 40), Rgb(255, 255, 255), 0.14f, false },
        // Showa purple: amethyst glass.
        { L"Showa purple", L"PURPLE", false, Rgb(52, 12, 72), Rgb(20, 3, 32), 0.80f, 0.88f, Rgb(255, 160, 235),
          Rgb(255, 130, 215), Rgb(170, 90, 255), Rgb(255, 228, 250), Rgb(210, 170, 230), Rgb(240, 195, 255), Rgb(255, 255, 255),
          Rgb(185, 140, 200), Rgb(195, 50, 160), Rgb(105, 20, 100), Rgb(255, 255, 255), 0.14f, false },
        // Heisei silver: brushed platinum, a light panel.
        { L"Heisei silver", L"SILVER", false, Rgb(240, 242, 246), Rgb(196, 201, 210), 0.84f, 0.90f, Rgb(255, 255, 255),
          Rgb(40, 115, 235), Rgb(20, 70, 175), Rgb(20, 30, 60), Rgb(80, 90, 120), Rgb(30, 42, 75), Rgb(10, 12, 24),
          Rgb(95, 105, 125), Rgb(70, 140, 245), Rgb(30, 90, 205), Rgb(255, 255, 255), 0.14f, true },
        // Crimson: deep red glass with gold.
        { L"Crimson", L"CRIMSON", false, Rgb(60, 8, 14), Rgb(22, 2, 5), 0.80f, 0.88f, Rgb(255, 140, 140),
          Rgb(255, 205, 110), Rgb(230, 60, 60), Rgb(255, 230, 225), Rgb(220, 160, 160), Rgb(245, 200, 200), Rgb(255, 255, 255),
          Rgb(180, 120, 120), Rgb(210, 40, 55), Rgb(120, 15, 25), Rgb(255, 255, 255), 0.14f, false },
        // Sakura: pale cherry-blossom pink, a light panel.
        { L"Sakura", L"SAKURA", false, Rgb(252, 232, 240), Rgb(236, 200, 215), 0.84f, 0.90f, Rgb(255, 255, 255),
          Rgb(225, 70, 130), Rgb(170, 40, 95), Rgb(70, 20, 40), Rgb(130, 70, 95), Rgb(80, 30, 50), Rgb(40, 10, 25),
          Rgb(150, 105, 125), Rgb(240, 110, 160), Rgb(205, 60, 120), Rgb(255, 255, 255), 0.14f, true },
        // Ocean teal: deep sea glass.
        { L"Ocean teal", L"TEAL", false, Rgb(6, 44, 52), Rgb(2, 16, 20), 0.80f, 0.88f, Rgb(120, 240, 240),
          Rgb(90, 235, 225), Rgb(20, 170, 190), Rgb(215, 255, 252), Rgb(140, 205, 210), Rgb(170, 235, 235), Rgb(255, 255, 255),
          Rgb(100, 160, 165), Rgb(20, 150, 165), Rgb(5, 85, 100), Rgb(255, 255, 255), 0.14f, false },
        // Graphite: dark grey with orange, like studio gear.
        { L"Graphite", L"GRAPHITE", false, Rgb(40, 42, 46), Rgb(16, 17, 19), 0.80f, 0.88f, Rgb(200, 205, 215),
          Rgb(255, 140, 40), Rgb(230, 90, 20), Rgb(240, 240, 240), Rgb(170, 172, 178), Rgb(215, 217, 222), Rgb(255, 255, 255),
          Rgb(135, 138, 145), Rgb(255, 130, 40), Rgb(190, 80, 15), Rgb(255, 255, 255), 0.14f, false },
        // Rose gold: warm copper-pink glass.
        { L"Rose gold", L"ROSE GOLD", false, Rgb(70, 40, 38), Rgb(30, 16, 15), 0.80f, 0.88f, Rgb(255, 200, 180),
          Rgb(240, 180, 150), Rgb(210, 130, 110), Rgb(255, 235, 225), Rgb(215, 175, 165), Rgb(240, 210, 200), Rgb(255, 255, 255),
          Rgb(170, 135, 125), Rgb(205, 135, 115), Rgb(130, 75, 62), Rgb(255, 255, 255), 0.14f, false },
        // Ice: frosted white-blue, a light panel.
        { L"Ice", L"ICE", false, Rgb(238, 246, 252), Rgb(200, 222, 240), 0.84f, 0.90f, Rgb(255, 255, 255),
          Rgb(30, 150, 230), Rgb(20, 100, 190), Rgb(15, 40, 70), Rgb(70, 100, 130), Rgb(25, 50, 80), Rgb(10, 25, 45),
          Rgb(100, 125, 150), Rgb(60, 170, 240), Rgb(25, 120, 215), Rgb(255, 255, 255), 0.14f, true },
        // Sunset: plum to coral.
        { L"Sunset", L"SUNSET", false, Rgb(70, 24, 40), Rgb(30, 8, 30), 0.80f, 0.88f, Rgb(255, 180, 120),
          Rgb(255, 170, 70), Rgb(240, 80, 120), Rgb(255, 232, 215), Rgb(225, 170, 170), Rgb(250, 205, 195), Rgb(255, 255, 255),
          Rgb(180, 130, 140), Rgb(240, 100, 90), Rgb(170, 40, 90), Rgb(255, 255, 255), 0.14f, false },
        // Midnight neon: black glass with pink and cyan.
        { L"Midnight neon", L"NEON", false, Rgb(8, 8, 24), Rgb(0, 0, 8), 0.82f, 0.90f, Rgb(0, 255, 240),
          Rgb(255, 60, 220), Rgb(0, 230, 255), Rgb(230, 240, 255), Rgb(150, 170, 220), Rgb(190, 205, 245), Rgb(255, 255, 255),
          Rgb(110, 120, 170), Rgb(200, 40, 220), Rgb(90, 20, 150), Rgb(255, 255, 255), 0.14f, false },
    };
    constexpr int kSkinCount = (int)(sizeof(kSkins) / sizeof(kSkins[0]));

    TvMenu* s_self = nullptr;

    // The keys the menu takes while it's open: arrows, page keys, Tab, Enter,
    // Esc and Backspace (the same keys on any keyboard, numpad or not).
    bool IsMenuKey(UINT vk)
    {
        switch (vk)
        {
        case VK_UP: case VK_DOWN: case VK_LEFT: case VK_RIGHT: case VK_PRIOR: case VK_NEXT:
        case VK_TAB: case VK_RETURN: case VK_ESCAPE: case VK_BACK:
            return true;
        }
        return false;
    }

    C3 Mix(C3 a, C3 b, float t) { return C3{ a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t }; }
    float Smooth(float e0, float e1, float x) { const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f); return t * t * (3 - 2 * t); }

    // The picture being drawn: premultiplied colour and alpha, as floats.
    struct Canvas
    {
        int w = 0, h = 0;
        std::vector<float> px;   // r, g, b, a (premultiplied)
        void Init(int W, int H) { w = W; h = H; px.assign((size_t)W * H * 4, 0.0f); }
        void Blend(int x, int y, C3 c, float a)
        {
            if (x < 0 || y < 0 || x >= w || y >= h || a <= 0.0f) return;
            float* p = &px[((size_t)y * w + x) * 4];
            a = std::min(a, 1.0f);
            p[0] = c.r * a + p[0] * (1 - a);
            p[1] = c.g * a + p[1] * (1 - a);
            p[2] = c.b * a + p[2] * (1 - a);
            p[3] = a + p[3] * (1 - a);
        }
    };

    // Signed distance from a point to a rounded rectangle (negative inside).
    float RoundRectDist(float px, float py, float x, float y, float w, float h, float r)
    {
        const float cx = x + w * 0.5f, cy = y + h * 0.5f;
        const float qx = std::fabs(px - cx) - (w * 0.5f - r), qy = std::fabs(py - cy) - (h * 0.5f - r);
        const float ox = std::max(qx, 0.0f), oy = std::max(qy, 0.0f);
        return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f) - r;
    }

    // A rounded rectangle with a top-to-bottom gradient (colour and alpha), smooth edges.
    void FillRR(Canvas& cv, float x, float y, float w, float h, float r, C3 top, C3 bot, float aTop, float aBot)
    {
        const int x0 = (int)std::floor(x) - 1, y0 = (int)std::floor(y) - 1, x1 = (int)std::ceil(x + w) + 1, y1 = (int)std::ceil(y + h) + 1;
        for (int py = y0; py < y1; ++py)
        {
            const float t = std::clamp((py + 0.5f - y) / h, 0.0f, 1.0f);
            const C3 c = Mix(top, bot, t);
            const float a = aTop + (aBot - aTop) * t;
            for (int px = x0; px < x1; ++px)
            {
                const float d = RoundRectDist(px + 0.5f, py + 0.5f, x, y, w, h, r);
                cv.Blend(px, py, c, a * std::clamp(0.5f - d, 0.0f, 1.0f));
            }
        }
    }

    // A thin edge just inside a rounded rectangle, brighter at the top (a lit glass rim).
    void RimRR(Canvas& cv, float x, float y, float w, float h, float r, C3 c, float aTop, float aBot, float width)
    {
        const int x0 = (int)std::floor(x) - 1, y0 = (int)std::floor(y) - 1, x1 = (int)std::ceil(x + w) + 1, y1 = (int)std::ceil(y + h) + 1;
        for (int py = y0; py < y1; ++py)
        {
            const float t = std::clamp((py + 0.5f - y) / h, 0.0f, 1.0f);
            const float a = aTop + (aBot - aTop) * Smooth(0.0f, 0.6f, t);
            for (int px = x0; px < x1; ++px)
            {
                const float d = RoundRectDist(px + 0.5f, py + 0.5f, x, y, w, h, r);
                const float cov = std::clamp(0.5f - d, 0.0f, 1.0f) - std::clamp(0.5f - (d + width), 0.0f, 1.0f);
                cv.Blend(px, py, c, a * cov);
            }
        }
    }

    // A soft glow or shadow around a rounded rectangle, fading out over `spread`.
    void GlowRR(Canvas& cv, float x, float y, float w, float h, float r, C3 c, float a, float spread)
    {
        const int x0 = (int)std::floor(x - spread), y0 = (int)std::floor(y - spread), x1 = (int)std::ceil(x + w + spread), y1 = (int)std::ceil(y + h + spread);
        for (int py = y0; py < y1; ++py)
            for (int px = x0; px < x1; ++px)
            {
                const float d = RoundRectDist(px + 0.5f, py + 0.5f, x, y, w, h, r);
                if (d < 0.0f) continue;
                const float f = 1.0f - Smooth(0.0f, spread, d);
                cv.Blend(px, py, c, a * f * f);
            }
    }

    // A horizontal hairline that fades out at both ends.
    void Hairline(Canvas& cv, float x, float y, float w, float thick, C3 c, float a)
    {
        for (int py = (int)y; py < (int)std::ceil(y + thick); ++py)
            for (int px = (int)x; px < (int)(x + w); ++px)
            {
                const float t = (px + 0.5f - x) / w;
                const float f = Smooth(0.0f, 0.15f, t) * Smooth(1.0f, 0.85f, t);
                cv.Blend(px, py, c, a * f);
            }
    }

    // Text: drawn white on black by GDI (smoothed, not ClearType) into a small
    // mask, then laid on the canvas in its colour, with an optional soft shadow.
    struct Fonts { HFONT title, sub, label, value, foot; };
    int TextWidth(HDC dc, HFONT f, const std::wstring& s)
    {
        HGDIOBJ o = SelectObject(dc, f);
        SIZE sz{};
        GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &sz);
        SelectObject(dc, o);
        return sz.cx;
    }
    void PutText(Canvas& cv, HDC dc, HFONT f, const std::wstring& s, float x, float yMid, C3 c, float a, bool shadow, float u)
    {
        if (s.empty()) return;
        HGDIOBJ o = SelectObject(dc, f);
        SIZE sz{};
        GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &sz);
        const int pad = 3, mw = sz.cx + pad * 2, mh = sz.cy + pad * 2;
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = mw;
        bi.bmiHeader.biHeight = -mh;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!bmp || !bits) { SelectObject(dc, o); return; }
        HDC mdc = CreateCompatibleDC(dc);
        HGDIOBJ ob = SelectObject(mdc, bmp);
        HGDIOBJ of = SelectObject(mdc, f);
        SetBkMode(mdc, TRANSPARENT);
        SetTextColor(mdc, RGB(255, 255, 255));
        TextOutW(mdc, pad, pad, s.c_str(), (int)s.size());
        GdiFlush();
        const uint32_t* m = static_cast<const uint32_t*>(bits);
        const int ox = (int)std::lround(x) - pad, oy = (int)std::lround(yMid - sz.cy * 0.5f) - pad;
        if (shadow)
        {
            // A soft drop shadow: the mask blurred a little, below and to the right.
            const int off = std::max(1, (int)std::lround(1.2f * u));
            for (int yy = 1; yy < mh - 1; ++yy)
                for (int xx = 1; xx < mw - 1; ++xx)
                {
                    float sum = 0.0f;
                    for (int k = -1; k <= 1; ++k)
                        for (int l = -1; l <= 1; ++l) sum += ((m[(yy + k) * mw + xx + l] >> 8) & 255) / 255.0f;
                    cv.Blend(ox + xx + off, oy + yy + off, C3{ 0, 0, 0 }, a * 0.55f * sum / 9.0f);
                }
        }
        for (int yy = 0; yy < mh; ++yy)
            for (int xx = 0; xx < mw; ++xx)
            {
                const float cov = ((m[yy * mw + xx] >> 8) & 255) / 255.0f;
                if (cov > 0.0f) cv.Blend(ox + xx, oy + yy, c, a * cov);
            }
        SelectObject(mdc, of);
        SelectObject(mdc, ob);
        DeleteObject(bmp);
        DeleteDC(mdc);
        SelectObject(dc, o);
    }
}

int TvSkinCount() { return kSkinCount; }

// The menu in Windows' display language when it's one the menu has (0 English .. 9 Korean).
int WindowsMenuLanguage()
{
    const LANGID id = GetUserDefaultUILanguage();
    switch (PRIMARYLANGID(id))
    {
    case LANG_JAPANESE: return 1;
    case LANG_SPANISH: return 2;
    case LANG_FRENCH: return 3;
    case LANG_GERMAN: return 4;
    case LANG_ITALIAN: return 5;
    case LANG_PORTUGUESE: return 6;
    case LANG_CHINESE: return SUBLANGID(id) == SUBLANG_CHINESE_SIMPLIFIED || SUBLANGID(id) == SUBLANG_CHINESE_SINGAPORE ? 7 : 8;
    case LANG_KOREAN: return 9;
    default: return 0;
    }
}

// The skin saved in the settings: by its name, or by its number in older versions' list
// (which had English and Japanese of each, and Smoke last).
int TvSkinFromSetting(const std::wstring& v)
{
    if (!v.empty() && iswdigit(v[0]))
    {
        static const int kOld[12] = { 1, 1, 2, 2, 3, 4, 5, 5, 6, 6, 0, 0 };
        const int i = _wtoi(v.c_str());
        return i >= 0 && i < 12 ? kOld[i] : 0;
    }
    for (int i = 0; i < kSkinCount; ++i)
        if (_wcsicmp(v.c_str(), kSkins[i].name) == 0 || _wcsicmp(v.c_str(), kSkins[i].shortName) == 0) return i;
    return 0;
}
const wchar_t* TvSkinName(int i) { return kSkins[std::clamp(i, 0, kSkinCount - 1)].name; }
const wchar_t* TvSkinShort(int i) { return kSkins[std::clamp(i, 0, kSkinCount - 1)].shortName; }

void TvMenu::SetLanguage(int lang)
{
    m_lang = std::clamp(lang, 0, TvLanguageCount() - 1);
    Redraw();
}

void TvMenu::SetSkin(int skin)
{
    m_skin = std::clamp(skin, 0, kSkinCount - 1);
    Redraw();
}

void TvMenu::Show(HINSTANCE inst, HWND nearWnd, std::vector<TvPage> pages, std::function<void()> onClose)
{
    m_pages = std::move(pages);
    m_onClose = std::move(onClose);
    if (m_pages.empty()) return;
    if (!m_startAt.empty())
    {
        for (size_t i = 0; i < m_pages.size(); ++i)
            if (m_pages[i].en == m_startAt) { m_page = (int)i; m_row = 0; break; }
        m_startAt.clear();
    }
    m_page = std::clamp(m_page, 0, (int)m_pages.size() - 1);
    m_row = std::clamp(m_row, 0, std::max(0, (int)m_pages[m_page].items.size() - 1));
    if (!m_hwnd) Create(inst);
    if (!m_hwnd) return;
    Place(nearWnd);
    const bool wasShowing = m_hwnd && IsWindowVisible(m_hwnd);
    if (!wasShowing) m_fade = 0.0f;
    m_fadeDir = 1;
    Paint();
    ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
    SetWindowPos(m_hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetTimer(m_hwnd, kTopTimer, 500, nullptr);
    SetTimer(m_hwnd, kFadeTimer, 15, nullptr);
    if (!wasShowing) Sound(2);
    s_self = this;
    if (!m_hook) m_hook = SetWindowsHookExW(WH_KEYBOARD_LL, Hook, GetModuleHandleW(nullptr), 0);
}

void TvMenu::Hide()
{
    // The keys go back to the game at once; the menu fades out.
    if (m_hook) { UnhookWindowsHookEx(m_hook); m_hook = nullptr; }
    if (!m_hwnd || !IsWindowVisible(m_hwnd) || m_fadeDir < 0) return;
    m_fadeDir = -1;
    Sound(3);
    SetTimer(m_hwnd, kFadeTimer, 15, nullptr);
}

void TvMenu::FinishHide()
{
    KillTimer(m_hwnd, kTopTimer);
    KillTimer(m_hwnd, kFadeTimer);
    ShowWindow(m_hwnd, SW_HIDE);
    m_fadeDir = 0;
    ++m_seq;
    if (m_onClose) { auto f = m_onClose; m_onClose = nullptr; f(); }
}

void TvMenu::SetStyle(int position, int glass, bool sounds)
{
    m_position = std::clamp(position, 0, 2);
    m_glass = std::clamp(glass, 0, 2);
    m_sounds = sounds;
    Redraw();
}

void TvMenu::Sound(int which)
{
    if (m_sounds) PlaySoundW(reinterpret_cast<LPCWSTR>(SoundWav(which).data()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}

void TvMenu::Present()
{
    if (!m_hwnd || !m_bdc) return;
    const float t = std::clamp(m_fade, 0.0f, 1.0f);
    const float e = t * t * (3 - 2 * t);
    HDC screen = GetDC(nullptr);
    POINT src0{ 0, 0 };
    ++m_seq;
    // Drawn into the 3D picture: the window itself stays (it gets the keys) but off the screen and clear.
    POINT away{ -30000, -30000 };
    BLENDFUNCTION bf{ AC_SRC_OVER, 0, m_embedded ? (BYTE)0 : (BYTE)std::lround(e * 255.0f), AC_SRC_ALPHA };
    UpdateLayeredWindow(m_hwnd, screen, m_embedded ? &away : &m_drawPos, &m_size, m_bdc, &src0, 0, &bf, ULW_ALPHA);
    ReleaseDC(nullptr, screen);
}

void TvMenu::SetEmbedded(bool on)
{
    if (on == m_embedded) return;
    m_embedded = on;
    if (m_hwnd && IsWindowVisible(m_hwnd)) Present();
}

void TvMenu::Redraw()
{
    if (m_hwnd && IsWindowVisible(m_hwnd)) Paint();
}

void TvMenu::Create(HINSTANCE inst)
{
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = Proc;
    wc.hInstance = inst;
    wc.lpszClassName = L"StereoForgeTvMenu";
    RegisterClassExW(&wc);
    // Layered (per-pixel see-through), click-through, never takes the focus from the game.
    m_hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                             wc.lpszClassName, L"StereoForge TV menu", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, inst, nullptr);
}

void TvMenu::Place(HWND nearWnd)
{
    HMONITOR mon = nearWnd ? MonitorFromWindow(nearWnd, MONITOR_DEFAULTTOPRIMARY) : nullptr;
    if (!mon) { POINT pt{}; GetCursorPos(&pt); mon = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY); }
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(mon, &mi);
    const int mw = mi.rcMonitor.right - mi.rcMonitor.left, mh = mi.rcMonitor.bottom - mi.rcMonitor.top;
    m_u = std::max(1.0f, mh / 1080.0f);   // designed for 1080 lines: 2 on a 4K screen
    m_mon = mi.rcMonitor;
    m_pos = { mi.rcMonitor.left + mw / 25, mi.rcMonitor.top + mh / 12 };
}

void TvMenu::Paint()
{
    if (!m_hwnd || m_pages.empty()) return;
    const Skin& sk = kSkins[std::clamp(m_skin, 0, kSkinCount - 1)];
    const float u = m_u;
    auto U = [u](float v) { return v * u; };
    size_t most = 1;
    for (const TvPage& p : m_pages) most = std::max(most, p.items.size());

    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    // The language: chosen, or Windows' own (English if it isn't one the menu has). L: 0 English .. 9 Korean.
    const int L = m_lang == 0 ? WindowsMenuLanguage() : m_lang - 1;
    auto tr = [L](const std::wstring& en) { return TvTranslate(en, L); };
    // Each language in a Windows font made for it.
    const wchar_t* face = L == 1 ? L"Yu Gothic UI" : L == 7 ? L"Microsoft YaHei UI" : L == 8 ? L"Microsoft JhengHei UI"
                        : L == 9 ? L"Malgun Gothic" : L"Segoe UI";
    const wchar_t* faceSemi = L == 1 ? L"Yu Gothic UI Semibold" : L == 0 || (L >= 2 && L <= 6) ? L"Segoe UI Semibold" : face;
    auto font = [&](float px, const wchar_t* f, int weight) {
        return CreateFontW(-(int)std::lround(U(px)), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS,
                           CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, VARIABLE_PITCH | FF_SWISS, f);
    };
    Fonts F{ font(22, faceSemi, FW_SEMIBOLD), font(13, face, FW_NORMAL), font(17, face, FW_NORMAL),
             font(17, faceSemi, FW_SEMIBOLD), font(13, face, FW_NORMAL) };

    // The texts, in the menu's language.
    auto label = [&](std::wstring l) {
        if (l.rfind(L"\u521d\u671f\u5316 ", 0) == 0) l = l.substr(4);   // the reset line: its word comes from the language
        return tr(l);
    };
    const std::wstring foot = L"\u2191\u2193 " + tr(L"Select") + L"    \u2190\u2192 " + tr(L"Adjust") + L"    PgUp/PgDn " + tr(L"Page") +
                              L"    Enter " + tr(L"OK") + L"    Esc " + tr(L"Close");

    // Layout, in design units (1080-line screen), then scaled.
    const float margin = 28, pad = 22, titleH = 58, rowH = 38, footH = 44, barW = 168, gap = 22;
    int labelW = 0, valueW = TextWidth(dc, F.value, tr(L"EVERY FRAME"));
    for (const TvPage& p : m_pages)
        for (const TvItem& it : p.items)
        {
            labelW = std::max(labelW, TextWidth(dc, F.label, label(it.label)));
            if (it.value) valueW = std::max(valueW, TextWidth(dc, F.value, tr(it.value())));
        }
    const float pw = std::max({ U(540), U(pad + 18) + labelW + U(gap) + U(barW) + U(gap) + valueW + U(pad),
                                (float)TextWidth(dc, F.foot, foot) + U(pad * 2 + 28) + U(12) * (float)(m_pages.size() - 1) + U(8) });   // the key guide, then the page dots
    const float ph = U(titleH + 8 + most * rowH + 8 + footH);
    const float px0 = U(margin), py0 = U(margin);
    const int W = (int)std::ceil(pw + U(margin) * 2), H = (int)std::ceil(ph + U(margin) * 2);
    Canvas cv;
    cv.Init(W, H);
    const float radius = U(18);

    // Panel: soft shadow, the glass, a faint inner sheen at the top, the lit rim.
    GlowRR(cv, px0, py0 + U(6), pw, ph, radius, C3{ 0, 0, 0 }, sk.light ? 0.30f : 0.45f, U(24));
    const float glassK = m_glass == 0 ? 0.72f : m_glass == 2 ? 1.12f : 1.0f;   // light / medium / dark glass
    FillRR(cv, px0, py0, pw, ph, radius, sk.panelTop, sk.panelBot, std::min(0.97f, sk.alphaTop * glassK), std::min(0.97f, sk.alphaBot * glassK));
    FillRR(cv, px0 + 1, py0 + 1, pw - 2, U(titleH), radius - 1, C3{ 1, 1, 1 }, C3{ 1, 1, 1 }, sk.light ? 0.22f : 0.07f, 0.0f);
    RimRR(cv, px0, py0, pw, ph, radius, sk.rim, sk.light ? 0.9f : 0.55f, sk.light ? 0.35f : 0.10f, std::max(1.0f, U(1.0f)));

    const bool shadow = !sk.light;
    const TvPage& pg = m_pages[m_page];

    // Title: a small gem in the accent colour, the page name, and the page number like a channel.
    {
        const float cy = py0 + U(titleH * 0.5f + 2);
        const float gx = px0 + U(pad + 6), gs = U(7);
        for (int yy = (int)(cy - gs - 1); yy <= (int)(cy + gs + 1); ++yy)
            for (int xx = (int)(gx - gs - 1); xx <= (int)(gx + gs + 1); ++xx)
            {
                const float d = std::fabs(xx + 0.5f - gx) + std::fabs(yy + 0.5f - cy) - gs;   // a diamond
                const float t = std::clamp((yy + 0.5f - (cy - gs)) / (2 * gs), 0.0f, 1.0f);
                cv.Blend(xx, yy, Mix(sk.accent, sk.accent2, t), std::clamp(0.5f - d, 0.0f, 1.0f));
            }
        GlowRR(cv, gx - gs * 0.5f, cy - gs * 0.5f, gs, gs, gs * 0.5f, sk.accent, 0.35f, U(8));
        // The page name in the menu's language, with the English one small beside it.
        const std::wstring t1 = L == 1 ? pg.jp : tr(pg.en);
        float tx = gx + gs + U(12);
        PutText(cv, dc, F.title, t1, tx, cy, sk.title, 1.0f, shadow, u);
        tx += TextWidth(dc, F.title, t1) + U(12);
        PutText(cv, dc, F.sub, L == 0 ? std::wstring(L"STEREOFORGE") : pg.en, tx, cy + U(2), sk.sub, 0.95f, shadow, u);
        const std::wstring ch = L"CH " + std::to_wstring(m_page + 1);
        const float chX = px0 + pw - U(pad) - TextWidth(dc, F.value, ch);
        PutText(cv, dc, F.value, ch, chX, cy, sk.accent, 1.0f, shadow, u);
        // A clock, as on a premium set.
        SYSTEMTIME st{};
        GetLocalTime(&st);
        m_lastMinute = st.wHour * 60 + st.wMinute;
        wchar_t clk[16];
        swprintf(clk, 16, L"%02d:%02d", st.wHour, st.wMinute);
        PutText(cv, dc, F.value, clk, chX - U(18) - TextWidth(dc, F.value, clk), cy, sk.sub, 1.0f, shadow, u);
        Hairline(cv, px0 + U(pad * 0.5f), py0 + U(titleH), pw - U(pad), std::max(1.0f, U(1)), sk.accent, 0.55f);
    }

    // The lines.
    const float barX = px0 + U(pad + 18) + labelW + U(gap);
    for (size_t i = 0; i < pg.items.size(); ++i)
    {
        const TvItem& it = pg.items[i];
        const float ry = py0 + U(titleH + 8) + U(rowH) * i, cy = ry + U(rowH * 0.5f);
        const bool sel = (int)i == m_row;
        if (sel)
        {
            // The chosen line: a glowing pill with a highlight along its top.
            const float sx = px0 + U(10), sw = pw - U(20), sh = U(rowH - 6), syy = ry + U(3);
            GlowRR(cv, sx, syy, sw, sh, sh * 0.5f, sk.selTop, 0.35f, U(10));
            FillRR(cv, sx, syy, sw, sh, sh * 0.5f, sk.selTop, sk.selBot, 0.92f, 0.92f);
            RimRR(cv, sx, syy, sw, sh, sh * 0.5f, C3{ 1, 1, 1 }, 0.45f, 0.0f, std::max(1.0f, U(1)));
            PutText(cv, dc, F.value, L"\u203a", px0 + U(pad - 2), cy - U(1), sk.selText, 1.0f, false, u);
        }
        const C3 lc = sel ? sk.selText : sk.label;
        PutText(cv, dc, F.label, label(it.label), px0 + U(pad + 18), cy, lc, 1.0f, shadow && !sel, u);

        const std::wstring v0 = it.value ? it.value() : L"", v = tr(v0);
        if (it.level)
        {
            // A slim track, a gradient fill with a soft glow, and a round knob.
            const float lv = std::clamp(it.level(), 0.0f, 1.0f);
            const float th = U(6), tyy = cy - th * 0.5f, bw = U(barW);
            const C3 trackC = sk.light ? C3{ 0, 0, 0 } : C3{ 1, 1, 1 };
            FillRR(cv, barX, tyy, bw, th, th * 0.5f, trackC, trackC, sel ? 0.25f : sk.track, sel ? 0.25f : sk.track);
            const float fw = std::max(th, bw * lv);
            const C3 f0 = sel ? C3{ 1, 1, 1 } : sk.accent2, f1 = sel ? C3{ 1, 1, 1 } : sk.accent;
            if (lv > 0.0f)
            {
                GlowRR(cv, barX, tyy, fw, th, th * 0.5f, sel ? C3{ 1, 1, 1 } : sk.accent, 0.30f, U(6));
                for (int yy = (int)tyy - 1; yy <= (int)(tyy + th) + 1; ++yy)
                    for (int xx = (int)barX - 1; xx <= (int)(barX + fw) + 1; ++xx)
                    {
                        const float d = RoundRectDist(xx + 0.5f, yy + 0.5f, barX, tyy, fw, th, th * 0.5f);
                        const float t = std::clamp((xx + 0.5f - barX) / bw, 0.0f, 1.0f);
                        cv.Blend(xx, yy, Mix(f0, f1, t), std::clamp(0.5f - d, 0.0f, 1.0f));
                    }
            }
            const float kr = U(7), kx = barX + bw * lv;
            GlowRR(cv, kx - kr, cy - kr, kr * 2, kr * 2, kr, C3{ 0, 0, 0 }, 0.35f, U(4));
            FillRR(cv, kx - kr, cy - kr, kr * 2, kr * 2, kr, C3{ 1, 1, 1 }, Rgb(210, 214, 224), 1.0f, 1.0f);
        }
        // The value: ON in the accent colour, OFF dimmed.
        C3 vc = sel ? sk.selText : sk.value;
        if (!sel && v0 == L"ON") vc = sk.accent;
        if (!sel && v0 == L"OFF") vc = sk.dim;
        PutText(cv, dc, F.value, v, px0 + pw - U(pad) - TextWidth(dc, F.value, v), cy, vc, 1.0f, shadow && !sel, u);
    }

    // Footer: the keys, and a dot for each page.
    {
        const float fy = py0 + ph - U(footH);
        Hairline(cv, px0 + U(pad * 0.5f), fy, pw - U(pad), std::max(1.0f, U(1)), sk.light ? C3{ 0, 0, 0 } : C3{ 1, 1, 1 }, 0.18f);
        const float cy = fy + U(footH * 0.5f);
        PutText(cv, dc, F.foot, foot, px0 + U(pad), cy, sk.dim, 1.0f, false, u);
        const int n = (int)m_pages.size();
        const float dr = U(3.2f), step = U(12);
        float dx = px0 + pw - U(pad) - step * (n - 1);
        for (int k = 0; k < n; ++k, dx += step)
        {
            const bool on = k == m_page;
            if (on) GlowRR(cv, dx - dr, cy - dr, dr * 2, dr * 2, dr, sk.accent, 0.4f, U(5));
            const C3 c = on ? sk.accent : sk.dim;
            FillRR(cv, dx - dr, cy - dr, dr * 2, dr * 2, dr, c, c, on ? 1.0f : 0.55f, on ? 1.0f : 0.55f);
        }
    }

    // Kept as the last drawing (premultiplied BGRA), then shown at the current fade.
    if (m_bdc) { SelectObject(m_bdc, m_oldBmp); DeleteObject(m_bmp); DeleteDC(m_bdc); m_bdc = nullptr; m_bmp = nullptr; }
    BITMAPINFO bo{};
    bo.bmiHeader.biSize = sizeof(bo.bmiHeader);
    bo.bmiHeader.biWidth = W;
    bo.bmiHeader.biHeight = -H;
    bo.bmiHeader.biPlanes = 1;
    bo.bmiHeader.biBitCount = 32;
    bo.bmiHeader.biCompression = BI_RGB;
    void* obits = nullptr;
    m_bmp = CreateDIBSection(screen, &bo, DIB_RGB_COLORS, &obits, nullptr, 0);
    if (m_bmp && obits)
    {
        uint32_t* dst = static_cast<uint32_t*>(obits);
        auto b8 = [](float v) { return (uint32_t)std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f); };
        for (size_t i = 0; i < (size_t)W * H; ++i)
        {
            const float* p = &cv.px[i * 4];
            dst[i] = (b8(p[3]) << 24) | (b8(p[0]) << 16) | (b8(p[1]) << 8) | b8(p[2]);
        }
        m_bdc = CreateCompatibleDC(screen);
        m_oldBmp = SelectObject(m_bdc, m_bmp);
        m_size = { W, H };
        // Where: left, centre or right of the screen, a little down from the top.
        const int mw = m_mon.right - m_mon.left, mh = m_mon.bottom - m_mon.top;
        const int x = m_position == 1 ? m_mon.left + (mw - (int)pw) / 2 : m_position == 2 ? m_mon.right - mw / 25 - (int)pw : m_mon.left + mw / 25;
        m_drawPos = { x - (LONG)px0, m_mon.top + mh / 12 - (LONG)py0 };
        Present();
    }
    else if (m_bmp) { DeleteObject(m_bmp); m_bmp = nullptr; }
    DeleteObject(F.title); DeleteObject(F.sub); DeleteObject(F.label); DeleteObject(F.value); DeleteObject(F.foot);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
}

void TvMenu::Key(UINT vk)
{
    if (m_pages.empty()) return;
    const int n = (int)m_pages[m_page].items.size();
    auto change = [&](int dir) {
        if (m_row < n && m_pages[m_page].items[m_row].change) m_pages[m_page].items[m_row].change(dir);
    };
    if (m_fadeDir < 0) return;   // closing
    const bool hasChange = m_row < n && m_pages[m_page].items[m_row].change;
    switch (vk)
    {
    case VK_UP: if (n) m_row = (m_row + n - 1) % n; Sound(0); break;
    case VK_DOWN: if (n) m_row = (m_row + 1) % n; Sound(0); break;
    case VK_LEFT: change(-1); if (hasChange) Sound(1); break;
    case VK_RIGHT: case VK_RETURN: change(+1); if (hasChange) Sound(1); break;   // Enter: switch / next
    case VK_PRIOR:                                                        // PgUp: page back
        Sound(0);
        m_page = (m_page + (int)m_pages.size() - 1) % (int)m_pages.size();
        m_row = std::min(m_row, std::max(0, (int)m_pages[m_page].items.size() - 1));
        break;
    case VK_NEXT: case VK_TAB:                                            // PgDn or Tab: page on
        Sound(0);
        m_page = (m_page + 1) % (int)m_pages.size();
        m_row = std::min(m_row, std::max(0, (int)m_pages[m_page].items.size() - 1));
        break;
    case VK_ESCAPE: case VK_BACK: Hide(); return;                         // Esc or Backspace: close
    default: return;
    }
    Paint();
}

LRESULT CALLBACK TvMenu::Hook(int code, WPARAM wp, LPARAM lp)
{
    if (code == HC_ACTION && s_self && s_self->Visible())
    {
        const auto* k = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lp);
        // Never with Ctrl, Alt or Windows held: StereoForge's Ctrl+Alt hotkeys and Alt+Tab still work.
        const bool mods = (GetAsyncKeyState(VK_CONTROL) & 0x8000) || (GetAsyncKeyState(VK_MENU) & 0x8000) ||
                          (GetAsyncKeyState(VK_LWIN) & 0x8000) || (GetAsyncKeyState(VK_RWIN) & 0x8000);
        if (!mods && !(k->flags & LLKHF_INJECTED) && IsMenuKey(k->vkCode))
        {
            if (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN)
                PostMessageW(s_self->m_hwnd, WM_TV_KEY, k->vkCode, 0);
            return 1;   // these keys belong to the menu while it's open
        }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

LRESULT CALLBACK TvMenu::Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_TV_KEY:
        if (s_self) s_self->Key((UINT)wp);
        return 0;
    case WM_TIMER:
        if (wp == kTopTimer && s_self)
        {
            // Stay on top of the game and of the 3D picture; keep the clock and live pages current.
            SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            SYSTEMTIME st{};
            GetLocalTime(&st);
            const bool live = !s_self->m_pages.empty() && s_self->m_pages[s_self->m_page].live;
            if (s_self->m_fadeDir >= 0 && (live || st.wHour * 60 + st.wMinute != s_self->m_lastMinute)) s_self->Paint();
        }
        else if (wp == kFadeTimer && s_self)
        {
            s_self->m_fade = std::clamp(s_self->m_fade + s_self->m_fadeDir * 0.12f, 0.0f, 1.0f);
            s_self->Present();
            if (s_self->m_fadeDir > 0 && s_self->m_fade >= 1.0f) KillTimer(h, kFadeTimer);
            else if (s_self->m_fadeDir < 0 && s_self->m_fade <= 0.0f) s_self->FinishHide();
        }
        return 0;
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// ---------------------------------------------------------------------------
// The live translation caption bar.
namespace { TvCaption* s_caption = nullptr; constexpr UINT_PTR kCapFade = 3; }

void TvCaption::Show(const std::wstring& text, const std::wstring& tag, int skin, int lang, HWND nearWnd, bool top)
{
    m_text = text; m_tag = tag; m_skin = skin; m_lang = lang; m_near = nearWnd; m_top = top;
    m_labelMode = false;
    Open();
}

void TvCaption::ShowLabels(const std::vector<TvLabel>& labels, const std::vector<TvLabel>& textBoxes, int lang, HWND nearWnd)
{
    m_labels = labels; m_textBoxes = textBoxes; m_lang = lang; m_near = nearWnd;
    m_labelMode = true;
    Open();
}

void TvCaption::Open()
{
    s_caption = this;
    if (!m_hwnd)
    {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = Proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"StereoForgeCaption";
        RegisterClassExW(&wc);
        m_hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                 wc.lpszClassName, L"StereoForge caption", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, wc.hInstance, nullptr);
        if (!m_hwnd) return;
    }
    const bool wasShowing = IsWindowVisible(m_hwnd) && m_fadeDir >= 0;
    if (!IsWindowVisible(m_hwnd)) m_fade = 0.0f;
    m_fadeDir = 1;
    Paint();
    ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
    SetWindowPos(m_hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    if (!wasShowing || m_fade < 1.0f) SetTimer(m_hwnd, kCapFade, 15, nullptr);
}

void TvCaption::Hide()
{
    if (!m_hwnd || !IsWindowVisible(m_hwnd) || m_fadeDir < 0) return;
    m_fadeDir = -1;
    SetTimer(m_hwnd, kCapFade, 15, nullptr);
}

void TvCaption::Present()
{
    if (!m_hwnd || !m_bdc) return;
    const float t = std::clamp(m_fade, 0.0f, 1.0f), e = t * t * (3 - 2 * t);
    HDC screen = GetDC(nullptr);
    POINT src0{ 0, 0 };
    ++m_seq;
    POINT away{ -30000, -30000 };
    BLENDFUNCTION bf{ AC_SRC_OVER, 0, m_embedded ? (BYTE)0 : (BYTE)std::lround(e * 255.0f), AC_SRC_ALPHA };
    UpdateLayeredWindow(m_hwnd, screen, m_embedded ? &away : &m_pos, &m_size, m_bdc, &src0, 0, &bf, ULW_ALPHA);
    ReleaseDC(nullptr, screen);
}

void TvCaption::SetEmbedded(bool on)
{
    if (on == m_embedded) return;
    m_embedded = on;
    if (m_hwnd && IsWindowVisible(m_hwnd)) Present();
}

void TvCaption::Paint()
{
    if (m_labelMode) { PaintLabels(); return; }
    const Skin& sk = kSkins[std::clamp(m_skin, 0, kSkinCount - 1)];
    HMONITOR mon = m_near ? MonitorFromWindow(m_near, MONITOR_DEFAULTTOPRIMARY) : MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(mon, &mi);
    const int mw = mi.rcMonitor.right - mi.rcMonitor.left, mh = mi.rcMonitor.bottom - mi.rcMonitor.top;
    const float u = std::max(1.0f, mh / 1080.0f);
    auto U = [u](float v) { return v * u; };
    // The game's own area (an emulator may be in a window): the caption goes over it.
    RECT area = mi.rcMonitor;
    if (m_near && IsWindow(m_near) && !IsIconic(m_near))
    {
        RECT cr{};
        GetClientRect(m_near, &cr);
        POINT tl{ cr.left, cr.top }, br{ cr.right, cr.bottom };
        ClientToScreen(m_near, &tl);
        ClientToScreen(m_near, &br);
        if (br.x - tl.x > 200 && br.y - tl.y > 150) area = RECT{ tl.x, tl.y, br.x, br.y };
    }
    const int aw = area.right - area.left, ah = area.bottom - area.top;

    const int L = m_lang;
    const wchar_t* face = L == 1 ? L"Yu Gothic UI" : L == 7 ? L"Microsoft YaHei UI" : L == 8 ? L"Microsoft JhengHei UI" : L == 9 ? L"Malgun Gothic" : L"Segoe UI";
    const wchar_t* faceSemi = L == 1 ? L"Yu Gothic UI Semibold" : L == 0 || (L >= 2 && L <= 6) ? L"Segoe UI Semibold" : face;
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    HFONT ft = CreateFontW(-(int)std::lround(U(30)), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS,
                           CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, VARIABLE_PITCH | FF_SWISS, faceSemi);
    HFONT fs = CreateFontW(-(int)std::lround(U(13)), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS,
                           CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, VARIABLE_PITCH | FF_SWISS, L"Segoe UI Semibold");

    // Each box of text on its own line(s), wrapped to at most 85% of the game's width (and of the
    // screen's), six lines at most. Chinese, Japanese and Korean can break between any two
    // characters; the others between words.
    const float maxW = std::min(aw * 0.85f, mw * 0.80f) - U(60);
    const bool cjk = L == 1 || L == 7 || L == 8;
    std::vector<std::wstring> lines;
    {
        std::vector<std::wstring> paras;
        {
            std::wstring cur;
            for (wchar_t c : m_text) { if (c == L'\n') { paras.push_back(cur); cur.clear(); } else cur += c; }
            paras.push_back(cur);
        }
        for (const std::wstring& para : paras)
        {
            std::vector<std::wstring> tokens;
            if (cjk) for (wchar_t c : para) tokens.push_back(std::wstring(1, c));
            else
            {
                std::wstring cur;
                for (wchar_t c : para) { cur += c; if (c == L' ') { tokens.push_back(cur); cur.clear(); } }
                if (!cur.empty()) tokens.push_back(cur);
            }
            std::wstring line;
            for (const std::wstring& t : tokens)
            {
                const std::wstring next = line + t;
                if (!line.empty() && TextWidth(dc, ft, next) > maxW) { lines.push_back(line); line = (t == L" " ? L"" : t); }
                else line = next;
            }
            if (!line.empty()) lines.push_back(line);
        }
        for (auto& l : lines) while (!l.empty() && l.back() == L' ') l.pop_back();
        lines.erase(std::remove_if(lines.begin(), lines.end(), [](const std::wstring& l) { return l.empty(); }), lines.end());
        if (lines.size() > 6) { lines.resize(6); lines[5] += L"\u2026"; }
        if (lines.empty()) lines.push_back(L"");
    }
    int textW = 0;
    for (const auto& l : lines) textW = std::max(textW, TextWidth(dc, ft, l));
    const float pad = U(26), tagH = U(20), lineH = U(42), margin = U(28);
    const float pw = std::max(U(260), textW + pad * 2), ph = pad * 0.8f + tagH + lineH * lines.size() + pad * 0.7f;
    const int W = (int)std::ceil(pw + margin * 2), H = (int)std::ceil(ph + margin * 2);
    Canvas cv;
    cv.Init(W, H);
    const float x0 = margin, y0 = margin, radius = U(20);
    GlowRR(cv, x0, y0 + U(6), pw, ph, radius, C3{ 0, 0, 0 }, sk.light ? 0.30f : 0.45f, U(24));
    FillRR(cv, x0, y0, pw, ph, radius, sk.panelTop, sk.panelBot, sk.alphaTop, sk.alphaBot);
    RimRR(cv, x0, y0, pw, ph, radius, sk.rim, sk.light ? 0.9f : 0.55f, sk.light ? 0.35f : 0.10f, std::max(1.0f, U(1)));
    const bool shadow = !sk.light;
    // The language pair, small, in the accent colour, then the text, centred.
    PutText(cv, dc, fs, m_tag, x0 + pad, y0 + pad * 0.8f + tagH * 0.5f, sk.accent, 1.0f, shadow, u);
    for (size_t i = 0; i < lines.size(); ++i)
    {
        const float cy = y0 + pad * 0.8f + tagH + lineH * (i + 0.5f);
        PutText(cv, dc, ft, lines[i], x0 + (pw - TextWidth(dc, ft, lines[i])) * 0.5f, cy, sk.value, 1.0f, shadow, u);
    }

    if (m_bdc) { SelectObject(m_bdc, m_oldBmp); DeleteObject(m_bmp); DeleteDC(m_bdc); m_bdc = nullptr; m_bmp = nullptr; }
    BITMAPINFO bo{};
    bo.bmiHeader.biSize = sizeof(bo.bmiHeader);
    bo.bmiHeader.biWidth = W;
    bo.bmiHeader.biHeight = -H;
    bo.bmiHeader.biPlanes = 1;
    bo.bmiHeader.biBitCount = 32;
    bo.bmiHeader.biCompression = BI_RGB;
    void* obits = nullptr;
    m_bmp = CreateDIBSection(screen, &bo, DIB_RGB_COLORS, &obits, nullptr, 0);
    if (m_bmp && obits)
    {
        uint32_t* dst = static_cast<uint32_t*>(obits);
        auto b8 = [](float v) { return (uint32_t)std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f); };
        for (size_t i = 0; i < (size_t)W * H; ++i)
        {
            const float* p = &cv.px[i * 4];
            dst[i] = (b8(p[3]) << 24) | (b8(p[0]) << 16) | (b8(p[1]) << 8) | b8(p[2]);
        }
        m_bdc = CreateCompatibleDC(screen);
        m_oldBmp = SelectObject(m_bdc, m_bmp);
        m_size = { W, H };
        // Centred over the game, a little in from its bottom (or top).
        const int cx = area.left + (aw - W) / 2;
        m_pos = { std::clamp(cx, (int)mi.rcMonitor.left, std::max((int)mi.rcMonitor.left, (int)mi.rcMonitor.right - W)),
                  m_top ? area.top + (int)(ah * 0.04f) - (int)margin : area.bottom - (int)(ah * 0.05f) - H + (int)margin };
        Present();
    }
    else if (m_bmp) { DeleteObject(m_bmp); m_bmp = nullptr; }
    DeleteObject(ft); DeleteObject(fs);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
}

void TvCaption::PaintLabels()
{
    HMONITOR mon = m_near ? MonitorFromWindow(m_near, MONITOR_DEFAULTTOPRIMARY) : MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(mon, &mi);
    const float u = std::max(1.0f, (mi.rcMonitor.bottom - mi.rcMonitor.top) / 1080.0f);
    RECT area = mi.rcMonitor;
    if (m_near && IsWindow(m_near) && !IsIconic(m_near))
    {
        RECT cr{};
        GetClientRect(m_near, &cr);
        POINT tl{ cr.left, cr.top }, br{ cr.right, cr.bottom };
        ClientToScreen(m_near, &tl);
        ClientToScreen(m_near, &br);
        if (br.x - tl.x > 200 && br.y - tl.y > 150) area = RECT{ tl.x, tl.y, br.x, br.y };
    }
    const float aw = (float)(area.right - area.left), ah = (float)(area.bottom - area.top);
    const int L = m_lang;
    const wchar_t* face = L == 1 ? L"Yu Gothic UI Semibold" : L == 7 ? L"Microsoft YaHei UI" : L == 8 ? L"Microsoft JhengHei UI" : L == 9 ? L"Malgun Gothic" : L"Segoe UI Semibold";
    const bool cjk = L == 1 || L == 7 || L == 8;
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);

    // Lay each one out: the size follows the text it translates (within limits), wrapped to about
    // that text's width, just below it; above it if there's no room below; never on top of another.
    struct Placed
    {
        std::vector<std::wstring> lines; HFONT font; float fpx, x, y, w, h; bool left;
        // Learning mode: the Japanese with furigana (rows of pieces) and romaji, above the English.
        std::vector<std::vector<std::pair<std::wstring, std::wstring>>> ruby;
        std::vector<std::wstring> rom;
        HFONT jf = nullptr, rf = nullptr, romf = nullptr;
        float head = 0;
        bool furi = false;      // a furigana reading over the game's own kanji
    };
    std::vector<Placed> placed, furi;
    // Every piece of text on screen, in screen pixels: labels keep off them.
    struct R { float x0, y0, x1, y1; };
    std::vector<R> texts;
    for (const TvLabel& t : m_textBoxes)
        texts.push_back(R{ area.left + t.x0 * aw, area.top + t.y0 * ah, area.left + t.x1 * aw, area.top + t.y1 * ah });

    // Learning mode, laid out as a whole so it reads cleanly: short items (menu choices) get their
    // romaji and English beside them, and the items of one column share one size and one left
    // edge, a tidy column of translations just right of the longest item. Long text (dialogue,
    // descriptions) keeps its label under it.
    struct Beside { bool on = false; float x = 0, fpx = 0, maxW = 0; };
    std::vector<Beside> bes(m_labels.size());
    {
        auto rect = [&](const TvLabel& l) { return R{ area.left + l.x0 * aw, area.top + l.y0 * ah, area.left + l.x1 * aw, area.top + l.y1 * ah }; };
        std::vector<int> cand;
        for (size_t i = 0; i < m_labels.size(); ++i)
        {
            const TvLabel& l = m_labels[i];
            if (l.ruby.empty()) continue;
            size_t chars = 0;
            for (const auto& pc : l.ruby) chars += pc.first.size();
            const R r = rect(l);
            if (chars <= 14 && (r.x1 - r.x0) < aw * 0.35f) cand.push_back((int)i);
        }
        std::vector<bool> used(m_labels.size(), false);
        for (int i : cand)
        {
            if (used[i]) continue;
            // This item's column: the candidates whose left edges line up with it.
            const R ri = rect(m_labels[i]);
            const float lhi = std::max(1.0f, m_labels[i].lineH * ah);
            std::vector<int> col;
            for (int j : cand)
            {
                const R rj = rect(m_labels[j]);
                if (!used[j] && std::fabs(rj.x0 - ri.x0) < lhi * 1.2f) col.push_back(j);
            }
            float colRight = 0, roomR = 1e9f;
            std::vector<float> sizes;
            for (int j : col)
            {
                const R rj = rect(m_labels[j]);
                colRight = std::max(colRight, rj.x1);
                sizes.push_back(std::max(1.0f, m_labels[j].lineH * ah));
            }
            for (int j : col)
            {
                // Room to the right of the column on this item's row (to the next text there, or the edge).
                const R rj = rect(m_labels[j]);
                float room = area.right - colRight;
                for (const R& t : texts)
                    if (t.y0 < rj.y1 && t.y1 > rj.y0 && t.x0 >= colRight - 1) room = std::min(room, t.x0 - colRight);
                roomR = std::min(roomR, room);
            }
            std::sort(sizes.begin(), sizes.end());
            const float med = sizes[sizes.size() / 2];
            const float f = std::clamp(med * 0.4f, 11.0f * u, 26.0f * u);
            const bool ok = roomR > f * 10.0f;
            for (int j : col)
            {
                used[j] = true;
                if (!ok) continue;
                bes[j].on = true;
                bes[j].fpx = f;
                bes[j].x = colRight + f * 0.9f;
                bes[j].maxW = roomR - f * 1.6f;
            }
        }
    }

    size_t labelIndex = 0;
    for (const TvLabel& lb : m_labels)
    {
        const Beside bz = bes[std::min(labelIndex, bes.size() - 1)];
        ++labelIndex;
        if (lb.text.empty()) continue;
        const float srcLh = std::max(1.0f, lb.lineH * ah);
        const float bx0 = area.left + lb.x0 * aw, bx1 = area.left + lb.x1 * aw;
        const float by0 = area.top + lb.y0 * ah, by1 = area.top + lb.y1 * ah;
        // Room below its own text (down to the next text under it) and above it.
        float roomBelow = area.bottom - by1, roomAbove = by0 - area.top;
        for (const R& t : texts)
        {
            if (t.x1 <= bx0 - srcLh || t.x0 >= bx1 + srcLh) continue;   // not under or over it
            if (t.y0 >= by1 - 1) roomBelow = std::min(roomBelow, t.y0 - by1);
            if (t.y1 <= by0 + 1) roomAbove = std::min(roomAbove, by0 - t.y1);
        }
        // The size follows the text it translates, made smaller to fit the room below it (a menu's
        // rows sit close); if there's much more room above, it goes there instead.
        const float want = std::clamp(srcLh * 0.5f, 13.0f * u, 28.0f * u), minF = 11.0f * u, k = 1.95f;
        float fpx = want;
        bool above = false;
        const bool learn = !lb.ruby.empty() || !lb.romaji.empty();
        // (Learning mode: the next row's furigana sits in the same gap; leave room for it.)
        if (learn) roomBelow = std::max(0.0f, roomBelow - std::clamp(srcLh * 0.3f, 9.0f * u, 16.0f * u) * 1.7f);
        // Learning mode on a close-packed menu: romaji and English beside the Japanese, on the same
        // row, when there isn't room under it but there is to its right (it lines up with its button).
        const bool beside = learn && bz.on;
        // (Learning mode: romaji and English under the text, so two lines need the room.)
        const float kk = learn ? 3.0f : k;
        if (want * kk > roomBelow && !beside)
        {
            if (want * kk <= roomAbove && roomAbove > roomBelow) above = true;
            else if (roomAbove > roomBelow * 1.3f) { above = true; fpx = std::max(minF, roomAbove / kk); }
            else fpx = std::max(minF, roomBelow / kk);
        }
        if (beside) fpx = bz.fpx;   // (one size for the whole column)
        HFONT f = CreateFontW(-(int)std::lround(fpx), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS,
                              CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, VARIABLE_PITCH | FF_SWISS, face);
        const float boxW = (lb.x1 - lb.x0) * aw;
        const float padX = fpx * 0.55f, padY = fpx * 0.22f, adv = fpx * 1.25f;
        const float maxW = beside ? bz.maxW - padX * 2
                                  : std::min(std::max(boxW * 1.15f, fpx * 20.0f), aw * 0.92f) - padX * 2;
        std::vector<std::wstring> tokens, lines;
        if (cjk) for (wchar_t ch : lb.text) tokens.push_back(std::wstring(1, ch));
        else
        {
            std::wstring cur;
            for (wchar_t ch : lb.text) { cur += ch; if (ch == L' ') { tokens.push_back(cur); cur.clear(); } }
            if (!cur.empty()) tokens.push_back(cur);
        }
        std::wstring line;
        for (const std::wstring& t : tokens)
        {
            const std::wstring next = line + t;
            if (!line.empty() && TextWidth(dc, f, next) > maxW) { lines.push_back(line); line = t == L" " ? L"" : t; }
            else line = next;
        }
        if (!line.empty()) lines.push_back(line);
        for (auto& l : lines) while (!l.empty() && l.back() == L' ') l.pop_back();
        lines.erase(std::remove_if(lines.begin(), lines.end(), [](const std::wstring& l) { return l.empty(); }), lines.end());
        if (lines.empty()) { DeleteObject(f); continue; }
        if (lines.size() > 4) { lines.resize(4); lines[3] += L"\u2026"; }
        int tw = 0;
        for (const auto& l : lines) tw = std::max(tw, TextWidth(dc, f, l));
        Placed p{ lines, f, fpx, 0, 0, tw + padX * 2, adv * lines.size() + padY * 2, false };
        if (learn)
        {
            // Learning mode: furigana on the game's own Japanese (small readings over its kanji,
            // placed by where each character falls in the text's box), and the romaji with the
            // English in this label under it.
            p.romf = CreateFontW(-(int)std::lround(fpx * 0.85f), 0, 0, 0, FW_NORMAL, TRUE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS,
                                 CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, VARIABLE_PITCH | FF_SWISS, L"Segoe UI");
            std::wstring rl, word;
            auto flushWord = [&] {
                const std::wstring next = rl.empty() ? word : rl + L" " + word;
                if (!rl.empty() && TextWidth(dc, p.romf, next) > maxW) { p.rom.push_back(rl); rl = word; }
                else rl = next;
                word.clear();
            };
            for (wchar_t ch : lb.romaji) { if (ch == L' ') { if (!word.empty()) flushWord(); } else word += ch; }
            if (!word.empty()) flushWord();
            if (!rl.empty()) p.rom.push_back(rl);
            if (p.rom.size() > 2) p.rom.resize(2);
            // Short ones on one line when there isn't room for two: "Gēmu ni modoru · Return to the game".
            const bool tight = (roomBelow < fpx * 3.0f && !above) || beside;
            if (tight && p.rom.size() == 1 && p.lines.size() == 1)
            {
                const std::wstring joined = p.rom[0] + L"  \u00b7  " + p.lines[0];
                if (TextWidth(dc, f, joined) <= maxW * (beside ? 1.0f : 1.4f)) { p.lines[0] = joined; p.rom.clear(); }
            }
            float widest = 0;
            for (const auto& l : p.lines) widest = std::max(widest, (float)TextWidth(dc, f, l));
            for (const auto& r : p.rom) widest = std::max(widest, (float)TextWidth(dc, p.romf, r));
            p.head = p.rom.size() * fpx * 1.08f;
            p.w = widest + padX * 2;
            p.h = adv * p.lines.size() + padY * 2 + p.head;

            // The furigana, each its own small label just above its kanji.
            size_t count = 0;
            for (const auto& piece : lb.ruby) count += piece.first.size();
            if (count > 0)
            {
                const float inset = srcLh * 0.12f;                       // (the reader's box is padded a little)
                const float tx0 = bx0 + inset, cw = std::max(1.0f, (bx1 - bx0 - 2 * inset) / count);
                const float rpx = std::clamp(srcLh * 0.3f, 9.0f * u, 16.0f * u);
                size_t at = 0;
                for (const auto& piece : lb.ruby)
                {
                    if (!piece.second.empty())
                    {
                        Placed fr{};
                        fr.lines = { piece.second };
                        fr.font = CreateFontW(-(int)std::lround(rpx), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, SHIFTJIS_CHARSET, OUT_TT_PRECIS,
                                              CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, VARIABLE_PITCH | FF_SWISS, L"Yu Gothic UI Semibold");
                        fr.fpx = rpx;
                        fr.furi = true;
                        fr.w = TextWidth(dc, fr.font, piece.second) + rpx * 0.5f;
                        fr.h = rpx * 1.69f;
                        const float cx = tx0 + cw * (at + piece.first.size() * 0.5f);
                        fr.x = std::clamp(cx - fr.w * 0.5f, (float)area.left, std::max((float)area.left, area.right - fr.w));
                        fr.y = std::max((float)area.top, by0 - fr.h + srcLh * 0.06f);
                        furi.push_back(fr);
                    }
                    at += piece.first.size();
                }
            }
        }
        // A wide box (a dialogue box) keeps its left edge; a short one (a menu item) is centred.
        p.left = boxW >= p.w;
        p.x = p.left ? bx0 : (bx0 + bx1) * 0.5f - p.w * 0.5f;
        p.x = std::clamp(p.x, (float)area.left, std::max((float)area.left, area.right - p.w));
        const float gap = std::max(1.0f, fpx * 0.08f);
        p.y = above ? by0 - gap - p.h : by1 + gap;
        if (p.y + p.h > area.bottom) p.y = by0 - gap - p.h;
        if (beside && p.rom.empty() && p.lines.size() == 1)   // (only when it fits on one line beside it)
        {
            p.left = true;
            p.x = bz.x;   // (the column's shared left edge)
            p.y = (by0 + by1) * 0.5f - p.h * 0.5f;
        }
        for (int tries = 0; tries < 12; ++tries)
        {
            bool moved = false;
            for (const Placed& q : placed)
                if (p.x < q.x + q.w && p.x + p.w > q.x && p.y < q.y + q.h && p.y + p.h > q.y) { p.y = q.y + q.h + 2 * u; moved = true; }
            if (!moved) break;
        }
        p.y = std::clamp(p.y, (float)area.top, std::max((float)area.top, area.bottom - p.h));
        placed.push_back(p);
    }

    placed.insert(placed.end(), furi.begin(), furi.end());   // (furigana last: drawn over the rest)
    if (m_bdc) { SelectObject(m_bdc, m_oldBmp); DeleteObject(m_bmp); DeleteDC(m_bdc); m_bdc = nullptr; m_bmp = nullptr; }
    if (placed.empty())
    {
        DeleteDC(dc);
        ReleaseDC(nullptr, screen);
        if (m_hwnd) ShowWindow(m_hwnd, SW_HIDE);
        ++m_seq;
        return;
    }
    // One window over all of them.
    const float m = 6 * u;
    float ux0 = 1e9f, uy0 = 1e9f, ux1 = -1e9f, uy1 = -1e9f;
    for (const Placed& p : placed) { ux0 = std::min(ux0, p.x); uy0 = std::min(uy0, p.y); ux1 = std::max(ux1, p.x + p.w); uy1 = std::max(uy1, p.y + p.h); }
    const int X0 = (int)std::floor(ux0 - m), Y0 = (int)std::floor(uy0 - m);
    const int W = (int)std::ceil(ux1 + m) - X0, H = (int)std::ceil(uy1 + m) - Y0;
    BITMAPINFO bo{};
    bo.bmiHeader.biSize = sizeof(bo.bmiHeader);
    bo.bmiHeader.biWidth = W;
    bo.bmiHeader.biHeight = -H;
    bo.bmiHeader.biPlanes = 1;
    bo.bmiHeader.biBitCount = 32;
    bo.bmiHeader.biCompression = BI_RGB;
    void* obits = nullptr;
    m_bmp = CreateDIBSection(screen, &bo, DIB_RGB_COLORS, &obits, nullptr, 0);
    if (m_bmp && obits)
    {
        uint32_t* dst = static_cast<uint32_t*>(obits);
        memset(dst, 0, (size_t)W * H * 4);
        auto b8 = [](float v) { return (uint32_t)std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f); };
        for (const Placed& p : placed)
        {
            // Each on its own small picture: a slight dark tint with soft corners, white text with a soft shadow.
            const int lw = (int)std::ceil(p.w + m * 2), lh = (int)std::ceil(p.h + m * 2);
            Canvas cv;
            cv.Init(lw, lh);
            const float r = p.fpx * 0.32f;
            GlowRR(cv, m, m + u, p.w, p.h, r, C3{ 0, 0, 0 }, 0.18f, 4 * u);
            FillRR(cv, m, m, p.w, p.h, r, C3{ 0.02f, 0.02f, 0.025f }, C3{ 0, 0, 0 }, 0.40f, 0.48f);
            const float padX = p.fpx * 0.55f, padY = p.fpx * 0.22f, adv = p.fpx * 1.25f;
            if (!p.jf && !p.rom.empty())
            {
                // Learning mode: the romaji (pale blue, italic) above the English.
                float y = m + padY;
                for (const auto& r : p.rom)
                {
                    const float rw = (float)TextWidth(dc, p.romf, r);
                    PutText(cv, dc, p.romf, r, p.left ? m + padX : m + (p.w - rw) * 0.5f, y + p.fpx * 0.54f, C3{ 0.72f, 0.85f, 1.0f }, 1.0f, true, u);
                    y += p.fpx * 1.08f;
                }
            }
            if (p.jf)
            {
                // The Japanese with furigana (soft gold, half size, centred over its kanji), then romaji (pale blue, italic).
                float y = m + padY;
                for (const auto& row : p.ruby)
                {
                    float rowW = 0;
                    std::vector<float> ws;
                    for (const auto& pt : row)
                    {
                        ws.push_back((float)std::max(TextWidth(dc, p.jf, pt.first), pt.second.empty() ? 0 : TextWidth(dc, p.rf, pt.second)));
                        rowW += ws.back();
                    }
                    float x = p.left ? m + padX : m + (p.w - rowW) * 0.5f;
                    for (size_t i = 0; i < row.size(); ++i)
                    {
                        const float bw = (float)TextWidth(dc, p.jf, row[i].first);
                        if (!row[i].second.empty())
                        {
                            const float rw = (float)TextWidth(dc, p.rf, row[i].second);
                            PutText(cv, dc, p.rf, row[i].second, x + (ws[i] - rw) * 0.5f, y + p.fpx * 0.3f, C3{ 1.0f, 0.86f, 0.55f }, 1.0f, true, u);
                        }
                        PutText(cv, dc, p.jf, row[i].first, x + (ws[i] - bw) * 0.5f, y + p.fpx * 0.6f + p.fpx * 0.62f, C3{ 1, 1, 1 }, 1.0f, true, u);
                        x += ws[i];
                    }
                    y += p.fpx * 1.85f;
                }
                for (const auto& r : p.rom)
                {
                    const float rw = (float)TextWidth(dc, p.romf, r);
                    PutText(cv, dc, p.romf, r, p.left ? m + padX : m + (p.w - rw) * 0.5f, y + p.fpx * 0.5f, C3{ 0.72f, 0.85f, 1.0f }, 1.0f, true, u);
                    y += p.fpx * 1.0f;
                }
            }
            for (size_t i = 0; i < p.lines.size(); ++i)
            {
                const float lwid = (float)TextWidth(dc, p.font, p.lines[i]);
                const float tx = p.left ? m + padX : m + (p.w - lwid) * 0.5f;
                PutText(cv, dc, p.font, p.lines[i], p.furi ? m + (p.w - lwid) * 0.5f : tx, m + padY + p.head + adv * (i + 0.5f),
                        p.furi ? C3{ 1.0f, 0.86f, 0.55f } : C3{ 1, 1, 1 }, 1.0f, true, u);
            }
            const int ox = (int)std::lround(p.x - m) - X0, oy = (int)std::lround(p.y - m) - Y0;
            for (int y = 0; y < lh; ++y)
            {
                const int dy = oy + y;
                if (dy < 0 || dy >= H) continue;
                for (int x = 0; x < lw; ++x)
                {
                    const int dx = ox + x;
                    if (dx < 0 || dx >= W) continue;
                    const float* s = &cv.px[((size_t)y * lw + x) * 4];
                    if (s[3] <= 0.0f) continue;
                    uint32_t& d = dst[(size_t)dy * W + dx];
                    // Over whatever is already there (labels can sit close together).
                    const float da = (d >> 24) / 255.0f, k = 1.0f - s[3];
                    const float dr = ((d >> 16) & 255) / 255.0f, dg = ((d >> 8) & 255) / 255.0f, db = (d & 255) / 255.0f;
                    d = (b8(s[3] + da * k) << 24) | (b8(s[0] + dr * k) << 16) | (b8(s[1] + dg * k) << 8) | b8(s[2] + db * k);
                }
            }
        }
        m_bdc = CreateCompatibleDC(screen);
        m_oldBmp = SelectObject(m_bdc, m_bmp);
        m_size = { W, H };
        m_pos = { X0, Y0 };
        Present();
    }
    else if (m_bmp) { DeleteObject(m_bmp); m_bmp = nullptr; }
    for (const Placed& p : placed)
    {
        DeleteObject(p.font);
        if (p.jf) DeleteObject(p.jf);
        if (p.rf) DeleteObject(p.rf);
        if (p.romf) DeleteObject(p.romf);
    }
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
}

LRESULT CALLBACK TvCaption::Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_TIMER:
        if (wp == kCapFade && s_caption)
        {
            TvCaption& c = *s_caption;
            c.m_fade = std::clamp(c.m_fade + c.m_fadeDir * 0.12f, 0.0f, 1.0f);
            c.Present();
            if (c.m_fadeDir > 0 && c.m_fade >= 1.0f) KillTimer(h, kCapFade);
            else if (c.m_fadeDir < 0 && c.m_fade <= 0.0f) { KillTimer(h, kCapFade); ShowWindow(h, SW_HIDE); c.m_fadeDir = 0; ++c.m_seq; }
        }
        return 0;
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

namespace
{
    bool GrabBitmap(HWND hwnd, HBITMAP bmp, SIZE size, POINT pos, float fade, std::vector<unsigned char>& px, RECT& r, float& alpha)
    {
        if (!hwnd || !bmp || !IsWindowVisible(hwnd) || size.cx <= 0 || size.cy <= 0) return false;
        DIBSECTION ds{};
        if (GetObjectW(bmp, sizeof(ds), &ds) != sizeof(ds) || !ds.dsBm.bmBits) return false;
        const int w = size.cx, h = size.cy;
        if (ds.dsBm.bmWidth < w || std::abs(ds.dsBm.bmHeight) < h) return false;
        GdiFlush();
        px.resize((size_t)w * h * 4);
        const unsigned char* bits = static_cast<const unsigned char*>(ds.dsBm.bmBits);
        for (int y = 0; y < h; ++y) memcpy(&px[(size_t)y * w * 4], bits + (size_t)y * ds.dsBm.bmWidthBytes, (size_t)w * 4);
        r = RECT{ pos.x, pos.y, pos.x + w, pos.y + h };
        const float t = std::clamp(fade, 0.0f, 1.0f);
        alpha = t * t * (3 - 2 * t);
        return alpha > 0.01f;
    }
}

bool TvMenu::Grab(std::vector<unsigned char>& px, RECT& r, float& alpha) const
{
    return GrabBitmap(m_hwnd, m_bmp, m_size, m_drawPos, m_fade, px, r, alpha);
}

bool TvCaption::Grab(std::vector<unsigned char>& px, RECT& r, float& alpha) const
{
    return GrabBitmap(m_hwnd, m_bmp, m_size, m_pos, m_fade, px, r, alpha);
}
