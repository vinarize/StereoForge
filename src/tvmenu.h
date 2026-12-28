// The TV menu: an on-screen menu for StereoForge's settings in the style of a
// premium Japanese TV (smoked glass, smooth type, glowing sliders), worked like
// a TV remote with keys every keyboard has (no numpad needed). Semi-transparent, click-through and always on top until it's
// closed. While it's open it takes only these keys (never with Ctrl or Alt held):
//
//   Up / Down      choose a line        Left / Right   change it
//   PgUp / PgDn    page (Tab: next)     Enter          switch / next
//   Esc or Backspace  close
#pragma once
#include <windows.h>
#include <functional>
#include <string>
#include <vector>
#include <utility>

struct TvItem
{
    std::wstring label;
    std::function<std::wstring()> value;   // what it's set to now
    std::function<float()> level;          // 0..1 for a bar, or nullptr for none
    std::function<void(int)> change;       // -1 / +1 (Left / Right); Enter sends +1
};

struct TvPage
{
    std::wstring jp;    // page title in Japanese
    std::wstring en;    // and in English
    std::vector<TvItem> items;
    bool live = false;  // redrawn every second while shown (the information page)
};

// The skins: original retro TV looks (none copies a real make), each in a
// Japanese or an English version.
int TvSkinCount();
const wchar_t* TvSkinName(int i);        // for the tray menu, e.g. "Navy (Japanese)"
const wchar_t* TvSkinShort(int i);       // for the TV menu itself, e.g. "NAVY"
int TvSkinFromSetting(const std::wstring& v);   // a saved skin: its name, or its number in older versions
int WindowsMenuLanguage();                 // Windows' display language, as the menu's languages (0 English)

// The menu's languages (tvlang.cpp): 0 automatic (by the skin), 1 English, 2 Japanese, 3 Spanish,
// 4 French, 5 German, 6 Italian, 7 Portuguese, 8 Simplified Chinese, 9 Traditional Chinese, 10 Korean.
int TvLanguageCount();
const wchar_t* TvLanguageName(int i);    // in its own language, e.g. "DEUTSCH"
std::wstring TvTranslate(const std::wstring& en, int lang);   // lang: 0 English .. 9 Korean (the list above minus one)

// A translation placed under the text it came from. The box is where that text is in the
// game's picture, as fractions (0..1) of its width and height; lineH likewise of its height.
struct TvLabel
{
    std::wstring text;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0, lineH = 0;
    // Learning mode: the Japanese with furigana (pieces, each with its reading or ""), and romaji.
    std::vector<std::pair<std::wstring, std::wstring>> ruby;
    std::wstring romaji;
};

// The live translation caption bar: the translated text on a see-through glass
// bar near the bottom of the screen, in the TV menu's skin. Click-through, on top.
class TvCaption
{
public:
    // lang: as for TvTranslate (0 English .. 9 Korean), for the font. Lines in `text` (\n) stay
    // separate (one box of text each). Placed over `nearWnd` (the game), at its bottom or top.
    void Show(const std::wstring& text, const std::wstring& tag, int skin, int lang, HWND nearWnd, bool top = false);
    // Each translation just below its own text (or above it, at the bottom of the picture), on
    // a light dark tint whatever the game or skin, so the game shows through.
    // textBoxes: every piece of text on screen (translated yet or not), which labels keep off.
    void ShowLabels(const std::vector<TvLabel>& labels, const std::vector<TvLabel>& textBoxes, int lang, HWND nearWnd);
    void Hide();
    bool Visible() const { return m_hwnd && IsWindowVisible(m_hwnd) && m_fadeDir >= 0; }
    bool Grab(std::vector<unsigned char>& px, RECT& r, float& alpha) const;   // as TvMenu::Grab
    // Drawn into StereoForge's own 3D picture (Grab) instead of as a window over it: a window on
    // top of the 3D output makes Windows blend the two at every refresh, which costs refreshes.
    void SetEmbedded(bool on);
    unsigned Seq() const { return m_seq; }   // changes whenever what it shows changes

private:
    static LRESULT CALLBACK Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp);
    void Paint();
    void PaintLabels();
    void Present();
    void Open();
    HWND m_hwnd = nullptr;
    std::vector<TvLabel> m_labels, m_textBoxes;
    bool m_labelMode = false;
    std::wstring m_text, m_tag;
    int m_skin = 0, m_lang = 0;
    bool m_top = false;
    HWND m_near = nullptr;
    float m_fade = 0.0f;
    int m_fadeDir = 0;
    HDC m_bdc = nullptr;
    HBITMAP m_bmp = nullptr;
    HGDIOBJ m_oldBmp = nullptr;
    SIZE m_size{};
    POINT m_pos{};
    bool m_embedded = false;
    unsigned m_seq = 0;
};

class TvMenu
{
public:
    void SetSkin(int skin);   // redraws if it's showing
    void SetLanguage(int lang);   // 0 automatic .. 10 (see above)
    // Where it sits (0 left, 1 centre, 2 right), how dark the glass is (0 light, 1 medium, 2 dark), menu sounds.
    void SetStyle(int position, int glass, bool sounds);
    void Show(HINSTANCE inst, HWND nearWnd, std::vector<TvPage> pages, std::function<void()> onClose);
    void Hide();
    bool Visible() const { return m_hwnd && IsWindowVisible(m_hwnd) && m_fadeDir >= 0; }   // (not while fading out)
    void Redraw();      // after a setting changed some other way
    // What it shows right now, for screen captures: premultiplied BGRA, its place on the screen and its fade (0..1).
    bool Grab(std::vector<unsigned char>& px, RECT& r, float& alpha) const;
    void SetEmbedded(bool on);      // as TvCaption::SetEmbedded
    unsigned Seq() const { return m_seq; }
    // The next Show opens on the page with this English title (tray menu: TV menu > Open at).
    void StartAt(const std::wstring& en) { m_startAt = en; }

private:
    static LRESULT CALLBACK Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK Hook(int code, WPARAM wp, LPARAM lp);
    void Create(HINSTANCE inst);
    void Key(UINT vk);
    void Place(HWND nearWnd);
    void Paint();
    void Present();                 // the last drawing, at the current fade
    void Sound(int which);          // 0 move, 1 change, 2 open, 3 close
    void FinishHide();

    HWND m_hwnd = nullptr;
    HHOOK m_hook = nullptr;
    std::vector<TvPage> m_pages;
    int m_page = 0, m_row = 0;
    std::wstring m_startAt;
    float m_u = 2.0f;   // pixels per design unit (2 on a 4K screen)
    int m_position = 0, m_glass = 1;
    bool m_sounds = true;
    RECT m_mon{};                   // the screen it's on
    float m_fade = 0.0f;            // 0..1: fading in and out
    int m_fadeDir = 0;              // +1 opening, -1 closing
    int m_lastMinute = -1;
    bool m_embedded = false;
    unsigned m_seq = 0;
    HDC m_bdc = nullptr;            // the last drawing
    HBITMAP m_bmp = nullptr;
    HGDIOBJ m_oldBmp = nullptr;
    SIZE m_size{};
    POINT m_drawPos{};
    int m_skin = 0;
    int m_lang = 0;
    POINT m_pos{};
    std::function<void()> m_onClose;
};
