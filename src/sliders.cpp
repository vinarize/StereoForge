#include "sliders.h"
#include "config.h"

#include <commctrl.h>
#include <algorithm>
#include <cmath>
#include <cwchar>

namespace
{
    // Each slider runs 0..1000 and maps to a setting.
    enum { kDepth, kPop, kGun, kCurve, kSpread, kShimmer, kSmooth, kFlat, kScale, kRate, kSteps, kHud, kEdge, kGhost, kDom, kGap, kSharp, kRound, kCount };
    const wchar_t* kNames[kCount] = { L"3D depth", L"Pop-out", L"Close-up pop-out (gun, near objects)", L"Depth spread: left = more 3D in the scenery", L"Game depth: near / far", L"Game depth: shimmer smoothing", L"AI depth smoothing", L"AI depth: keep the bottom flat (subtitles)",
                                     L"Speed: eye resolution (set when you let go)", L"Speed: AI depth updates a second", L"Quality: search steps (cleaner outlines)",
                                     L"HUD depth (in front of the screen)", L"Edge fade (floating window)", L"Ghosting reduction",
                                     L"Dominant eye: the other eye's share of the 3D", L"Gap filling behind objects", L"Sharpen the shifted eye",
                                     L"Real-world depth: roundness (higher = more scenes at full depth)" };
    const int kResetId = 900;
    const int kRange = 1000;

    // 3D depth: 0 .. 5% shift per eye (default 0.8%).
    float DepthFrom(int p) { return 0.05f * p / kRange; }
    int DepthTo(float v) { return (int)std::lround(v / 0.05f * kRange); }
    // Pop-out: 1 - convergence.
    float PopFrom(int p) { return (float)p / kRange; }
    int PopTo(float v) { return (int)std::lround(v * kRange); }
    // Game depth spread: 0.005 .. 1 on a log scale; the slider's left = more depth up close.
    float SpreadFrom(int p) { return 0.005f * std::pow(200.0f, (float)p / kRange); }
    int SpreadTo(float v) { return (int)std::lround(std::log(std::max(v, 0.005f) / 0.005f) / std::log(200.0f) * kRange); }
    // Depth spread (depth_curve): 0.4 .. 2.5 on a log scale, 1 in the middle.
    // Below 1 lifts the far scenery out of the back of the range, so it gets
    // more of the 3D and the step up to the gun or other close-ups is smaller
    // (less for the shifted eye to make up at their outlines).
    float CurveFrom(int p) { return 0.4f * std::pow(6.25f, (float)p / kRange); }
    int CurveTo(float v) { return (int)std::lround(std::log(std::clamp(v, 0.4f, 2.5f) / 0.4f) / std::log(6.25f) * kRange); }
    // Gun pop-out: 0 .. 1.
    float GunFrom(int p) { return (float)p / kRange; }
    int GunTo(float v) { return (int)std::lround(v * kRange); }
    // Game depth shimmer smoothing: 0 .. 0.9.
    float ShimFrom(int p) { return 0.9f * p / kRange; }
    int ShimTo(float v) { return (int)std::lround(v / 0.9f * kRange); }
    // AI smoothing: temporal 0 .. 0.9.
    float SmoothFrom(int p) { return 0.9f * p / kRange; }
    int SmoothTo(float v) { return (int)std::lround(v / 0.9f * kRange); }
    // Flat band at the bottom: 0 .. 30% of the height.
    float FlatFrom(int p) { return 0.3f * p / kRange; }
    int FlatTo(float v) { return (int)std::lround(v / 0.3f * kRange); }
    // Eye resolution: 25% .. 100%.
    float ScaleFrom(int p) { return 0.25f + 0.75f * p / kRange; }
    int ScaleTo(float v) { return (int)std::lround((v - 0.25f) / 0.75f * kRange); }
    // Depth updates: every frame, or a cap; the slider's right = more often.
    const int kRates[] = { 10, 15, 20, 30, 45, 60, 0 };
    const int kRateCount = 7;
    int RateFrom(int p) { return kRates[std::clamp(p * kRateCount / (kRange + 1), 0, kRateCount - 1)]; }
    int RateTo(int v)
    {
        int best = kRateCount - 1;   // 0 = every frame: the right end
        if (v > 0)
        {
            best = 0;
            for (int i = 0; i < kRateCount - 1; ++i) if (std::abs(kRates[i] - v) < std::abs(kRates[best] - v)) best = i;
        }
        return (best * (kRange + 1) + kRange / 2) / kRateCount;
    }
    // Search steps: 8 .. 96.
    int StepsFrom(int p) { return 8 + (int)std::lround(88.0f * p / kRange); }
    int StepsTo(int v) { return (int)std::lround((v - 8) / 88.0f * kRange); }
    // HUD depth: -0.3 (behind) .. 0.5 (in front).
    float HudFrom(int p) { return -0.3f + 0.8f * p / kRange; }
    int HudTo(float v) { return (int)std::lround((v + 0.3f) / 0.8f * kRange); }
    // Edge fade: 0 .. 10% of the width.
    float EdgeFrom(int p) { return 0.1f * p / kRange; }
    int EdgeTo(float v) { return (int)std::lround(v / 0.1f * kRange); }
    // Ghosting reduction: 0 .. 1.
    float GhostFrom(int p) { return (float)p / kRange; }
    int GhostTo(float v) { return (int)std::lround(v * kRange); }
    // Dominance: 0.5 (even) .. 1 (all to the other eye).
    float DomFrom(int p) { return 0.5f + 0.5f * p / kRange; }
    int DomTo(float v) { return (int)std::lround((v - 0.5f) / 0.5f * kRange); }
    // Roundness: 0.05 .. 1.
    float RoundFrom(int p) { return 0.05f + 0.95f * p / kRange; }
    int RoundTo(float v) { return (int)std::lround((v - 0.05f) / 0.95f * kRange); }
}

void SliderPanel::Show(HINSTANCE inst, Config* cfg, std::function<void(bool)> onChange)
{
    m_cfg = cfg;
    m_onChange = std::move(onChange);
    if (!m_hwnd) Create(inst);
    if (!m_hwnd) return;
    Refresh();
    ShowWindow(m_hwnd, SW_SHOWNORMAL);
    SetForegroundWindow(m_hwnd);
}

void SliderPanel::Create(HINSTANCE inst)
{
    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_BAR_CLASSES };
    InitCommonControlsEx(&icc);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = Proc;
    wc.hInstance = inst;
    wc.lpszClassName = L"StereoForgeSliders";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    wc.hIcon = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE);
    RegisterClassExW(&wc);

    const UINT dpi = GetDpiForSystem();
    auto S = [dpi](int v) { return MulDiv(v, (int)dpi, 96); };
    const int width = S(460), row = S(54);
    RECT r{ 0, 0, width, S(16) + row * kCount + S(44) };
    AdjustWindowRectEx(&r, WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_TOOLWINDOW | WS_EX_TOPMOST);

    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const int w = r.right - r.left, h = r.bottom - r.top;
    m_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, wc.lpszClassName, L"StereoForge 3D sliders",
                             WS_CAPTION | WS_SYSMENU, work.right - w - S(24), work.bottom - h - S(24), w, h,
                             nullptr, nullptr, inst, this);
    if (!m_hwnd) return;

    NONCLIENTMETRICSW ncm{};
    ncm.cbSize = sizeof(ncm);
    if (SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, dpi))
        m_font = CreateFontIndirectW(&ncm.lfMessageFont);
    if (!m_font) m_font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);

    for (int i = 0; i < kCount; ++i)
    {
        const int y = S(10) + i * row;
        HWND label = CreateWindowExW(0, L"STATIC", kNames[i], WS_CHILD | WS_VISIBLE, S(14), y, S(250), S(20), m_hwnd, nullptr, inst, nullptr);
        m_value[i] = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_RIGHT, width - S(130), y, S(116), S(20), m_hwnd, nullptr, inst, nullptr);
        m_track[i] = CreateWindowExW(0, TRACKBAR_CLASSW, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_HORZ | TBS_NOTICKS,
                                     S(8), y + S(20), width - S(16), S(28), m_hwnd, (HMENU)(INT_PTR)(100 + i), inst, nullptr);
        SendMessageW(m_track[i], TBM_SETRANGE, FALSE, MAKELPARAM(0, kRange));
        SendMessageW(m_track[i], TBM_SETPAGESIZE, 0, kRange / 20);
        SendMessageW(label, WM_SETFONT, (WPARAM)m_font, FALSE);
        SendMessageW(m_value[i], WM_SETFONT, (WPARAM)m_font, FALSE);
    }
    HWND reset = CreateWindowExW(0, L"BUTTON", L"Reset to defaults", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                 width - S(150), S(10) + row * kCount + S(4), S(136), S(28), m_hwnd, (HMENU)(INT_PTR)kResetId, inst, nullptr);
    SendMessageW(reset, WM_SETFONT, (WPARAM)m_font, FALSE);
    SetTimer(m_hwnd, 1, 300, nullptr);   // follows changes made with the hotkeys
}

void SliderPanel::Refresh()
{
    if (!m_hwnd || !m_cfg) return;
    const int pos[kCount] = { DepthTo(m_cfg->strength), PopTo(1.0f - m_cfg->convergence), GunTo(m_cfg->gunPop), CurveTo(m_cfg->depthCurve),
                              SpreadTo(m_cfg->gameDepthScale), ShimTo(m_cfg->gameDepthSmoothing), SmoothTo(m_cfg->temporal), FlatTo(m_cfg->flatBottom),
                              ScaleTo(m_cfg->renderScale), RateTo(m_cfg->depthMaxRate), StepsTo(m_cfg->steps),
                              HudTo(m_cfg->hudDepth), EdgeTo(m_cfg->edgeFade), GhostTo(m_cfg->ghostReduce),
                              DomTo(m_cfg->dominance), GhostTo(m_cfg->gapFill), GhostTo(m_cfg->shiftSharpen), RoundTo(m_cfg->roundness) };
    for (int i = 0; i < kCount; ++i)
        if (GetCapture() != m_track[i] && (int)SendMessageW(m_track[i], TBM_GETPOS, 0, 0) != pos[i])
            SendMessageW(m_track[i], TBM_SETPOS, TRUE, std::clamp(pos[i], 0, kRange));
    UpdateLabels();
}

void SliderPanel::UpdateLabels()
{
    wchar_t t[64];
    swprintf(t, 64, L"%.2f%%", m_cfg->strength * 100.0f);
    SetWindowTextW(m_value[kDepth], t);
    swprintf(t, 64, L"%.0f%%", (1.0f - m_cfg->convergence) * 100.0f);
    SetWindowTextW(m_value[kPop], t);
    swprintf(t, 64, L"%.0f%%", m_cfg->gunPop * 100.0f);
    SetWindowTextW(m_value[kGun], t);
    if (m_cfg->realDepth) swprintf(t, 64, L"%.2f (real-world on)", m_cfg->depthCurve);
    else if (std::fabs(m_cfg->depthCurve - 1.0f) < 0.02f) wcscpy_s(t, L"1.00 (even)");
    else swprintf(t, 64, L"%.2f", m_cfg->depthCurve);
    SetWindowTextW(m_value[kCurve], t);
    swprintf(t, 64, L"%.3f", m_cfg->gameDepthScale);
    SetWindowTextW(m_value[kSpread], t);
    swprintf(t, 64, L"%.2f", m_cfg->gameDepthSmoothing);
    SetWindowTextW(m_value[kShimmer], t);
    swprintf(t, 64, L"%.2f", m_cfg->temporal);
    SetWindowTextW(m_value[kSmooth], t);
    if (m_cfg->flatBottom <= 0.0f) wcscpy_s(t, L"off");
    else swprintf(t, 64, L"bottom %.0f%%", m_cfg->flatBottom * 100.0f);
    SetWindowTextW(m_value[kFlat], t);
    const int sp = (int)SendMessageW(m_track[kScale], TBM_GETPOS, 0, 0);
    swprintf(t, 64, L"%.0f%%", ScaleFrom(sp) * 100.0f);
    SetWindowTextW(m_value[kScale], t);
    if (m_cfg->depthMaxRate <= 0) wcscpy_s(t, L"every frame");
    else swprintf(t, 64, L"%d", m_cfg->depthMaxRate);
    SetWindowTextW(m_value[kRate], t);
    swprintf(t, 64, L"%d", m_cfg->steps);
    SetWindowTextW(m_value[kSteps], t);
    if (std::fabs(m_cfg->hudDepth) < 0.005f) wcscpy_s(t, L"at the screen");
    else swprintf(t, 64, m_cfg->hudDepth > 0 ? L"%.2f in front" : L"%.2f behind", std::fabs(m_cfg->hudDepth));
    SetWindowTextW(m_value[kHud], t);
    if (m_cfg->edgeFade <= 0.0f) wcscpy_s(t, L"off");
    else swprintf(t, 64, L"%.1f%%", m_cfg->edgeFade * 100.0f);
    SetWindowTextW(m_value[kEdge], t);
    if (m_cfg->ghostReduce <= 0.0f) wcscpy_s(t, L"off");
    else swprintf(t, 64, L"%.0f%%", m_cfg->ghostReduce * 100.0f);
    SetWindowTextW(m_value[kGhost], t);
    if (m_cfg->dominantEye == 0) wcscpy_s(t, L"(no dominant eye set)");
    else swprintf(t, 64, L"%.0f%% / %.0f%%", (1.0f - m_cfg->dominance) * 100.0f, m_cfg->dominance * 100.0f);
    SetWindowTextW(m_value[kDom], t);
    if (m_cfg->gapFill <= 0.0f) wcscpy_s(t, L"off (stretch)");
    else swprintf(t, 64, L"%.0f%%", m_cfg->gapFill * 100.0f);
    SetWindowTextW(m_value[kGap], t);
    if (m_cfg->shiftSharpen <= 0.0f) wcscpy_s(t, L"off");
    else swprintf(t, 64, L"%.0f%%", m_cfg->shiftSharpen * 100.0f);
    SetWindowTextW(m_value[kSharp], t);
    swprintf(t, 64, m_cfg->realDepth ? L"%.0f%%" : L"%.0f%% (off)", m_cfg->roundness * 100.0f);
    SetWindowTextW(m_value[kRound], t);
}

void SliderPanel::ReadSlider(int i, bool save)
{
    const int p = (int)SendMessageW(m_track[i], TBM_GETPOS, 0, 0);
    switch (i)
    {
    case kDepth:  m_cfg->strength = DepthFrom(p); break;
    case kPop:    m_cfg->convergence = 1.0f - PopFrom(p); break;
    case kSpread: m_cfg->gameDepthScale = SpreadFrom(p); break;
    case kGun:    m_cfg->gunPop = GunFrom(p); break;
    case kCurve:  m_cfg->depthCurve = CurveFrom(p); break;
    case kShimmer: m_cfg->gameDepthSmoothing = ShimFrom(p); break;
    case kSmooth: m_cfg->temporal = SmoothFrom(p); break;
    case kFlat:   m_cfg->flatBottom = FlatFrom(p); break;
    // A new eye resolution remakes the 3D pictures and the weaver: only once
    // you let go, not on every step of the drag.
    case kScale:  if (save) m_cfg->renderScale = ScaleFrom(p); break;
    case kRate:   m_cfg->depthMaxRate = RateFrom(p); break;
    case kSteps:  m_cfg->steps = StepsFrom(p); break;
    case kHud:    m_cfg->hudDepth = HudFrom(p); break;
    case kEdge:   m_cfg->edgeFade = EdgeFrom(p); break;
    case kGhost:  m_cfg->ghostReduce = GhostFrom(p); break;
    case kDom:    m_cfg->dominance = DomFrom(p); break;
    case kGap:    m_cfg->gapFill = GhostFrom(p); break;
    case kSharp:  m_cfg->shiftSharpen = GhostFrom(p); break;
    case kRound:  m_cfg->roundness = RoundFrom(p); break;
    }
    UpdateLabels();
    if (m_onChange) m_onChange(save);
}

LRESULT CALLBACK SliderPanel::Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    SliderPanel* self = reinterpret_cast<SliderPanel*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    switch (msg)
    {
    case WM_NCCREATE:
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        break;
    case WM_HSCROLL:
        if (self && lp)
            for (int i = 0; i < kCount; ++i)
                if ((HWND)lp == self->m_track[i])
                {
                    const int code = LOWORD(wp);
                    self->ReadSlider(i, code == TB_ENDTRACK || code == TB_THUMBPOSITION);
                }
        return 0;
    case WM_COMMAND:
        if (self && LOWORD(wp) == kResetId)
        {
            const Config d;
            self->m_cfg->strength = d.strength;
            self->m_cfg->convergence = d.convergence;
            self->m_cfg->gameDepthScale = d.gameDepthScale;
            self->m_cfg->temporal = d.temporal;
            self->m_cfg->gameDepthSmoothing = d.gameDepthSmoothing;
            self->m_cfg->gunPop = d.gunPop;
            self->m_cfg->depthCurve = d.depthCurve;
            self->m_cfg->flatBottom = d.flatBottom;
            self->m_cfg->renderScale = d.renderScale;
            self->m_cfg->depthMaxRate = d.depthMaxRate;
            self->m_cfg->steps = d.steps;
            self->m_cfg->hudDepth = d.hudDepth;
            self->m_cfg->edgeFade = d.edgeFade;
            self->m_cfg->ghostReduce = d.ghostReduce;
            self->m_cfg->dominance = d.dominance;
            self->m_cfg->gapFill = d.gapFill;
            self->m_cfg->shiftSharpen = d.shiftSharpen;
            self->m_cfg->roundness = d.roundness;
            self->Refresh();
            if (self->m_onChange) self->m_onChange(true);
        }
        return 0;
    case WM_TIMER:
        if (self && IsWindowVisible(h)) self->Refresh();
        return 0;
    case WM_CLOSE:
        ShowWindow(h, SW_HIDE);   // kept for next time
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}
