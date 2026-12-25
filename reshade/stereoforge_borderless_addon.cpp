// StereoForge borderless add-on for ReShade (StereoForgeBorderless.addon64 / .addon32).
//
// For games with only exclusive fullscreen or a bordered window (Crysis
// Warhead, for one): StereoForge needs the game in a window it can capture,
// filling the screen. This add-on
//   - turns the game's fullscreen request into a window (and refuses later
//     switches to fullscreen, Alt+Enter included),
//   - takes the window's title bar and border away and makes it cover the
//     whole monitor it's on, and keeps it that way if the game tries to put
//     them back,
//   - optionally keeps the mouse inside the game while it's in front, so it
//     can't wander onto a second screen.
//
// Settings, in ReShade.ini (all optional):
//   [StereoForgeBorderless]
//   Enabled=1           0 turns the add-on off
//   ClipCursor=1        keep the mouse inside the game window while it's in front
//   ForceResolution=0   1 makes the game draw at the monitor's resolution
//                       (better: set the game itself to the monitor's resolution)
//
// Direct3D 9, 10, 11 and 12, OpenGL and Vulkan. Needs ReShade "with full
// add-on support". Don't use ReShade in games with anti-cheat.
#include <windows.h>
#include <cstdint>
#include <atomic>
#include <reshade.hpp>

using namespace reshade::api;

extern "C" { __declspec(dllexport) extern const char* NAME; __declspec(dllexport) extern const char* DESCRIPTION; }
const char* NAME = "StereoForge borderless";
const char* DESCRIPTION =
    "Runs the game in a borderless window that fills the screen, for games with no borderless mode (for StereoForge).";

namespace sfbl
{
    bool g_enabled = true, g_clip = true, g_forceRes = false;

    HWND g_hwnd = nullptr;
    WNDPROC g_oldProc = nullptr;
    std::atomic<bool> g_clipped{ false };
    unsigned g_frame = 0;
    // Window changes are done by the window's own thread (asked with this
    // message): the game draws from another thread, and changing a window from
    // a thread that doesn't own it waits for the owner, which may be waiting
    // for the drawing thread itself.
    UINT g_fixMsg = 0;

    void LoadSettings()
    {
        int v = 1;
        if (reshade::get_config_value(nullptr, "StereoForgeBorderless", "Enabled", v)) g_enabled = v != 0;
        v = 1;
        if (reshade::get_config_value(nullptr, "StereoForgeBorderless", "ClipCursor", v)) g_clip = v != 0;
        v = 0;
        if (reshade::get_config_value(nullptr, "StereoForgeBorderless", "ForceResolution", v)) g_forceRes = v != 0;
    }

    RECT MonitorRectOf(HWND h)
    {
        MONITORINFO mi{ sizeof(mi) };
        HMONITOR mon = MonitorFromWindow(h, MONITOR_DEFAULTTOPRIMARY);
        if (!GetMonitorInfoW(mon, &mi)) return RECT{ 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
        return mi.rcMonitor;
    }

    const LONG_PTR kFrameBits = WS_CAPTION | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_BORDER | WS_DLGFRAME;
    const LONG_PTR kFrameExBits = WS_EX_DLGMODALFRAME | WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE | WS_EX_STATICEDGE;

    // Borderless and covering the monitor. Safe to call again and again: it
    // only changes anything that isn't right yet.
    void MakeBorderless(HWND h)
    {
        if (!h || !IsWindow(h) || IsIconic(h)) return;
        const LONG_PTR style = GetWindowLongPtrW(h, GWL_STYLE);
        const LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
        const LONG_PTR newStyle = (style & ~kFrameBits) | WS_POPUP;
        const LONG_PTR newEx = ex & ~kFrameExBits;
        const RECT m = MonitorRectOf(h);
        RECT r{};
        GetWindowRect(h, &r);
        const bool styleOk = newStyle == style && newEx == ex;
        const bool rectOk = r.left == m.left && r.top == m.top && r.right == m.right && r.bottom == m.bottom;
        if (styleOk && rectOk) return;
        if (!styleOk)
        {
            SetWindowLongPtrW(h, GWL_STYLE, newStyle);
            SetWindowLongPtrW(h, GWL_EXSTYLE, newEx);
        }
        SetWindowPos(h, nullptr, m.left, m.top, m.right - m.left, m.bottom - m.top,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
    }

    void Unclip()
    {
        if (g_clipped.exchange(false)) ClipCursor(nullptr);
    }

    // Keeps the game from putting its title bar back or moving the window off
    // the monitor (many games restyle the window whenever it's resized or
    // activated). Minimizing still works.
    LRESULT CALLBACK Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
    {
        if (msg == g_fixMsg && g_fixMsg) { MakeBorderless(h); return 0; }
        switch (msg)
        {
        case WM_STYLECHANGING:
            if (wp == (WPARAM)GWL_STYLE)
            {
                auto* ss = reinterpret_cast<STYLESTRUCT*>(lp);
                if (!(ss->styleNew & WS_MINIMIZE)) ss->styleNew = (ss->styleNew & ~(DWORD)kFrameBits) | WS_POPUP;
            }
            else if (wp == (WPARAM)GWL_EXSTYLE)
            {
                auto* ss = reinterpret_cast<STYLESTRUCT*>(lp);
                ss->styleNew &= ~(DWORD)kFrameExBits;
            }
            break;
        case WM_WINDOWPOSCHANGING:
        {
            auto* wpos = reinterpret_cast<WINDOWPOS*>(lp);
            if (!IsIconic(h) && !(wpos->flags & SWP_NOSIZE && wpos->flags & SWP_NOMOVE))
            {
                const RECT m = MonitorRectOf(h);
                wpos->x = m.left; wpos->y = m.top;
                wpos->cx = m.right - m.left; wpos->cy = m.bottom - m.top;
                wpos->flags &= ~(SWP_NOSIZE | SWP_NOMOVE);
            }
            break;
        }
        case WM_ACTIVATEAPP:
            if (!wp) Unclip();
            break;
        case WM_DESTROY:
            Unclip();
            break;
        }
        return CallWindowProcW(g_oldProc, h, msg, wp, lp);
    }

    void Attach(HWND h)
    {
        if (!h || h == g_hwnd) return;
        if (g_hwnd && g_oldProc && IsWindow(g_hwnd)) SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, (LONG_PTR)g_oldProc);
        g_hwnd = h;
        g_oldProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)&Proc));
        PostMessageW(h, g_fixMsg, 0, 0);
    }

    // Asked for fullscreen: give the game a window instead.
    bool OnCreateSwapchain(device_api, swapchain_desc& desc, void* hwnd)
    {
        if (!g_enabled) return false;
        bool changed = false;
        if (desc.fullscreen_state)
        {
            desc.fullscreen_state = false;
            desc.fullscreen_refresh_rate = 0;
            changed = true;
        }
        if (g_forceRes && hwnd)
        {
            const RECT m = MonitorRectOf(static_cast<HWND>(hwnd));
            const uint32_t w = uint32_t(m.right - m.left), hgt = uint32_t(m.bottom - m.top);
            if (desc.back_buffer.texture.width != w || desc.back_buffer.texture.height != hgt)
            {
                desc.back_buffer.texture.width = w;
                desc.back_buffer.texture.height = hgt;
                changed = true;
            }
        }
        return changed;
    }

    void OnInitSwapchain(swapchain* sc, bool)
    {
        if (!g_enabled || !sc) return;
        Attach(static_cast<HWND>(sc->get_hwnd()));
    }

    // Alt+Enter or the game's own switch to fullscreen: refused.
    bool OnSetFullscreen(swapchain*, bool fullscreen, void*)
    {
        return g_enabled && fullscreen;
    }

    void OnPresent(command_queue*, swapchain* sc, const rect*, const rect*, uint32_t, const rect*)
    {
        if (!g_enabled || !sc) return;
        HWND h = static_cast<HWND>(sc->get_hwnd());
        if (h != g_hwnd) Attach(h);
        // About twice a second: still borderless and filling the screen? Mouse kept in?
        if ((++g_frame & 31) != 0) return;
        PostMessageW(h, g_fixMsg, 0, 0);
        if (g_clip)
        {
            if (GetForegroundWindow() == h && !IsIconic(h))
            {
                RECT r{};
                GetWindowRect(h, &r);
                ClipCursor(&r);
                g_clipped = true;
            }
            else Unclip();
        }
    }

    void OnDestroySwapchain(swapchain* sc, bool resize)
    {
        if (resize || !sc) return;
        if (static_cast<HWND>(sc->get_hwnd()) == g_hwnd)
        {
            Unclip();
            if (g_oldProc && IsWindow(g_hwnd)) SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, (LONG_PTR)g_oldProc);
            g_hwnd = nullptr;
            g_oldProc = nullptr;
        }
    }
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID)
{
    switch (reason)
    {
    case DLL_PROCESS_ATTACH:
        if (!reshade::register_addon(module)) return FALSE;
        sfbl::LoadSettings();
        sfbl::g_fixMsg = RegisterWindowMessageW(L"StereoForgeBorderlessFix");
        reshade::register_event<reshade::addon_event::create_swapchain>(sfbl::OnCreateSwapchain);
        reshade::register_event<reshade::addon_event::init_swapchain>(sfbl::OnInitSwapchain);
        reshade::register_event<reshade::addon_event::set_fullscreen_state>(sfbl::OnSetFullscreen);
        reshade::register_event<reshade::addon_event::present>(sfbl::OnPresent);
        reshade::register_event<reshade::addon_event::destroy_swapchain>(sfbl::OnDestroySwapchain);
        break;
    case DLL_PROCESS_DETACH:
        sfbl::Unclip();
        reshade::unregister_addon(module);
        break;
    }
    return TRUE;
}
