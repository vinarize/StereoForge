// A small always-on-top window with sliders for the 3D look. Changes show at
// once; they're saved when you let go of a slider.
#pragma once
#include <windows.h>
#include <functional>

struct Config;

class SliderPanel
{
public:
    // onChange(save): called on every move (save = false) and on letting go (save = true).
    void Show(HINSTANCE inst, Config* cfg, std::function<void(bool)> onChange);
    void Refresh();            // after the hotkeys changed a value
    HWND Window() const { return m_hwnd; }

private:
    static LRESULT CALLBACK Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp);
    void Create(HINSTANCE inst);
    void ReadSlider(int index, bool save);
    void UpdateLabels();

    HWND m_hwnd = nullptr;
    HWND m_track[16] = {};
    HWND m_value[16] = {};
    HFONT m_font = nullptr;
    Config* m_cfg = nullptr;
    std::function<void(bool)> m_onChange;
};
