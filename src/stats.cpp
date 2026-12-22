#include "stats.h"

#include <vector>

namespace
{
    struct MonCtx { HMONITOR avoid; HMONITOR other = nullptr; };
    BOOL CALLBACK MonProc(HMONITOR m, HDC, LPRECT, LPARAM lp)
    {
        auto* c = reinterpret_cast<MonCtx*>(lp);
        if (m != c->avoid && !c->other) c->other = m;
        return TRUE;
    }
}

void StatsWindow::Show(HINSTANCE inst, HWND game, std::function<void()> onClose)
{
    m_onClose = std::move(onClose);
    if (!m_hwnd) Create(inst);
    if (!m_hwnd) return;
    Place(game);
    ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
    SetWindowPos(m_hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void StatsWindow::Hide()
{
    if (m_hwnd) ShowWindow(m_hwnd, SW_HIDE);
}

void StatsWindow::Create(HINSTANCE inst)
{
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = Proc;
    wc.hInstance = inst;
    wc.lpszClassName = L"StereoForgeStats";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    wc.hIcon = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE);
    RegisterClassExW(&wc);

    const UINT dpi = GetDpiForSystem();
    auto S = [dpi](int v) { return MulDiv(v, (int)dpi, 96); };
    RECT r{ 0, 0, S(430), S(196) };
    AdjustWindowRectEx(&r, WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE);
    m_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, wc.lpszClassName, L"StereoForge stats",
                             WS_CAPTION | WS_SYSMENU, 0, 0, r.right - r.left, r.bottom - r.top,
                             nullptr, nullptr, inst, this);
    if (!m_hwnd) return;
    LOGFONTW lf{};
    lf.lfHeight = -MulDiv(10, (int)dpi, 72);
    lf.lfWeight = FW_NORMAL;
    wcscpy_s(lf.lfFaceName, L"Consolas");
    m_font = CreateFontIndirectW(&lf);
    if (!m_font) m_font = (HFONT)GetStockObject(ANSI_FIXED_FONT);
    m_text = CreateWindowExW(0, L"STATIC", L"Waiting for 3D...", WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
                             S(10), S(8), S(412), S(182), m_hwnd, nullptr, inst, nullptr);
    SendMessageW(m_text, WM_SETFONT, (WPARAM)m_font, FALSE);
}

void StatsWindow::Place(HWND game)
{
    MonCtx c{ game ? MonitorFromWindow(game, MONITOR_DEFAULTTOPRIMARY) : MonitorFromWindow(nullptr, MONITOR_DEFAULTTOPRIMARY) };
    EnumDisplayMonitors(nullptr, nullptr, MonProc, reinterpret_cast<LPARAM>(&c));
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(c.other ? c.other : c.avoid, &mi);
    RECT wr{};
    GetWindowRect(m_hwnd, &wr);
    const int w = wr.right - wr.left, h = wr.bottom - wr.top;
    const int pad = MulDiv(24, (int)GetDpiForSystem(), 96);
    // On another screen: its top-left corner. On the game's own: bottom left,
    // clear of the sliders (bottom right).
    const int x = mi.rcWork.left + pad;
    const int y = c.other ? mi.rcWork.top + pad : mi.rcWork.bottom - h - pad;
    SetWindowPos(m_hwnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
}

void StatsWindow::SetText(const std::wstring& text)
{
    if (!m_text || text == m_last) return;
    m_last = text;
    SetWindowTextW(m_text, text.c_str());
}

LRESULT CALLBACK StatsWindow::Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    StatsWindow* self = reinterpret_cast<StatsWindow*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    switch (msg)
    {
    case WM_NCCREATE:
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        break;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;   // clicking it (to move it) leaves the game in front
    case WM_CLOSE:
        ShowWindow(h, SW_HIDE);
        if (self && self->m_onClose) self->m_onClose();
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}
