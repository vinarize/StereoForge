// A small always-on-top window with live numbers: frame rate, depth updates,
// how long each step takes, and what StereoForge is doing. It never takes the
// focus, so the game keeps your keyboard and mouse.
#pragma once
#include <windows.h>
#include <functional>
#include <string>

class StatsWindow
{
public:
    // Opens on a screen other than the game's, if there is one (the 3D lens
    // makes flat text on the Odyssey hard to read).
    void Show(HINSTANCE inst, HWND game, std::function<void()> onClose);
    void Hide();
    bool Visible() const { return m_hwnd && IsWindowVisible(m_hwnd); }
    void SetText(const std::wstring& text);
    HWND Window() const { return m_hwnd; }

private:
    static LRESULT CALLBACK Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp);
    void Create(HINSTANCE inst);
    void Place(HWND game);

    HWND m_hwnd = nullptr;
    HWND m_text = nullptr;
    HFONT m_font = nullptr;
    std::wstring m_last;
    std::function<void()> m_onClose;
};
