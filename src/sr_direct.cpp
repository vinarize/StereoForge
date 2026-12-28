#include "sr_direct.h"
#include <cwchar>
#include "config.h"

#include <cstring>
#include <vector>
#include <d3dcompiler.h>

namespace
{
    const wchar_t* kOutClass = L"StereoForgeOutput";

    LRESULT CALLBACK OutProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
    {
        switch (msg)
        {
        case WM_NCHITTEST:    return HTTRANSPARENT;     // clicks go to the game
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;    // never takes focus
        case WM_ERASEBKGND:   return 1;
        }
        return DefWindowProcW(h, msg, wp, lp);
    }

    template <class T> bool Get(HMODULE m, const char* name, T& fn, std::string& err)
    {
        fn = reinterpret_cast<T>(reinterpret_cast<void*>(GetProcAddress(m, name)));
        if (!fn) { err = std::string("the 3D runtime has no ") + name; return false; }
        return true;
    }
}

bool SRDirect::LoadRuntime()
{
    if (m_core) return true;
    // Where the Odyssey 3D Hub puts Leia's runtime, and a few other places it
    // has been seen; the sr_path setting is tried first.
    wchar_t pf[MAX_PATH] = L"C:\\Program Files", pf86[MAX_PATH] = L"C:\\Program Files (x86)";
    GetEnvironmentVariableW(L"ProgramFiles", pf, MAX_PATH);
    GetEnvironmentVariableW(L"ProgramFiles(x86)", pf86, MAX_PATH);
    std::vector<std::wstring> places;
    if (!m_userFolder.empty()) places.push_back(m_userFolder);
    for (const wchar_t* root : { pf, pf86 })
        for (const wchar_t* sub : { L"\\LeiaSR\\Platform\\bin", L"\\LeiaSR\\bin", L"\\Leia Inc\\LeiaSR\\Platform\\bin",
                                   L"\\Simulated Reality\\Platform\\bin", L"\\Dimenco\\Simulated Reality\\Platform\\bin" })
            places.push_back(std::wstring(root) + sub);
    std::wstring bin;
    for (std::wstring p : places)
    {
        if (!p.empty() && p.back() != L'\\') p += L'\\';
        const bool there = GetFileAttributesW((p + L"SimulatedRealityCore.dll").c_str()) != INVALID_FILE_ATTRIBUTES;
        Log("SR: looking for the runtime in %s: %s", Narrow(p).c_str(), there ? "found" : "not there");
        if (there) { bin = p; break; }
    }
    if (bin.empty())
    {
        m_error = "Leia's 3D runtime isn't installed (it comes with the Odyssey 3D Hub); if it's somewhere else, set sr_path";
        return false;
    }

    auto load = [&](const wchar_t* dll) -> HMODULE {
        // Only from Leia's own folder: never a copy of the same name found elsewhere.
        return LoadLibraryExW((bin + dll).c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    };
    m_core = load(L"SimulatedRealityCore.dll");
    m_displays = load(L"SimulatedRealityDisplays.dll");
    m_dx = load(L"SimulatedRealityDirectX.dll");
    if (!m_core || !m_displays || !m_dx)
    {
        m_error = "Leia's 3D runtime isn't installed (it comes with the Odyssey 3D Hub)";
        return false;
    }

    {
        // StereoForge calls parts of Leia's runtime that Leia doesn't document;
        // its version goes in the log, in case a Leia update changes them.
        const std::wstring dxPath = bin + L"SimulatedRealityDirectX.dll";
        DWORD dummy = 0;
        const DWORD size = GetFileVersionInfoSizeW(dxPath.c_str(), &dummy);
        std::vector<unsigned char> vi(size ? size : 1);
        VS_FIXEDFILEINFO* ffi = nullptr;
        UINT len = 0;
        if (size && GetFileVersionInfoW(dxPath.c_str(), 0, size, vi.data()) &&
            VerQueryValueW(vi.data(), L"\\", reinterpret_cast<void**>(&ffi), &len) && ffi)
        {
            const unsigned v[4] = { HIWORD(ffi->dwFileVersionMS), LOWORD(ffi->dwFileVersionMS),
                                    HIWORD(ffi->dwFileVersionLS), LOWORD(ffi->dwFileVersionLS) };
            Log("SR: Leia runtime %u.%u.%u.%u", v[0], v[1], v[2], v[3]);
            // Versions StereoForge has been run with. Another version is
            // allowed (it usually works), but if Leia changed the parts it
            // calls, 3D may fail or look wrong, so say so once.
            static const unsigned known[][3] = { { 1, 0, 3 } };
            bool ok = false;
            for (const auto& k : known) ok |= (v[0] == k[0] && v[1] == k[1] && v[2] == k[2]);
            if (!ok)
            {
                Log("SR: warning: StereoForge hasn't been tested with this Leia runtime (tested: 1.0.3)");
                wchar_t note[200];
                swprintf_s(note, L"Leia runtime %u.%u.%u is newer or older than the one StereoForge was tested with (1.0.3).\n"
                                 L"If 3D fails or looks wrong, please report it.", v[0], v[1], v[2]);
                m_versionNote = note;
            }
        }
    }
    std::string& e = m_error;
    bool ok = Get(m_core, "newSRContext", m_newContext, e) &&
              Get(m_core, "initializeSRContext", m_initContext, e) &&
              Get(m_core, "deleteSRContext", m_deleteContext, e) &&
              Get(m_displays, "createSwitchableLensHint", m_createLens, e) &&
              Get(m_displays, "lensEnableHint", m_lensEnable, e) &&
              Get(m_displays, "lensDisableHint", m_lensDisable, e) &&
              Get(m_displays, "deleteSwitchableLensHint", m_deleteLens, e) &&
              Get(m_dx, "??0PredictingDX11Weaver@SR@@QEAA@AEAVSRContext@1@PEAUID3D11Device@@PEAUID3D11DeviceContext@@IIPEAUHWND__@@@Z", m_weaverCtor, e) &&
              Get(m_dx, "??1PredictingDX11Weaver@SR@@QEAA@XZ", m_weaverDtor, e) &&
              Get(m_dx, "?setInputFrameBuffer@DX11WeaverBase@SR@@QEAAXPEAUID3D11ShaderResourceView@@@Z", m_setInput, e) &&
              Get(m_dx, "?weave@DX11WeaverBase@SR@@QEAAXII@Z", m_weave, e) &&
              Get(m_dx, "?setShaderSRGBConversion@DX11WeaverBase@SR@@QEAAX_N0@Z", m_setSrgb, e) &&
              Get(m_dx, "?setLatencyInFrames@PredictingDX11Weaver@SR@@QEAAX_K@Z", m_setLatencyFrames, e);
    if (!ok) { Log("SR: %s", e.c_str()); return false; }
    m_lateLatch = reinterpret_cast<LateLatchFn>(reinterpret_cast<void*>(
        GetProcAddress(m_dx, "?enableLateLatching@DX11WeaverBase@SR@@QEAAX_N@Z")));
    Log("SR: runtime loaded from %s", Narrow(bin).c_str());
    return true;
}

bool SRDirect::Init(ID3D11Device* device, ID3D11DeviceContext* context)
{
    if (m_srContext) return true;
    m_dev = device;
    m_ctx = context;
    if (!LoadRuntime()) return false;
    Log("SR: creating the context");
    m_srContext = m_newContext();
    if (!m_srContext)
    {
        m_error = "couldn't connect to the 3D service (SRService)";
        Log("SR: %s", m_error.c_str());
        return false;
    }
    Log("SR: context ready");
    return true;
}

bool SRDirect::EnsureWindow(const RECT& area)
{
    const int w = area.right - area.left, h = area.bottom - area.top;
    if (w <= 0 || h <= 0) return false;
    if (!m_hwnd)
    {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = OutProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = kOutClass;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        RegisterClassExW(&wc);
        // Click-through, never focused, always on top, drawn by DirectComposition.
        m_hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE |
                                 WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP,
                                 kOutClass, L"StereoForge 3D", WS_POPUP,
                                 area.left, area.top, w, h, nullptr, nullptr, wc.hInstance, nullptr);
        if (!m_hwnd) { m_error = "couldn't create the 3D window"; return false; }
        SetLayeredWindowAttributes(m_hwnd, 0, 255, LWA_ALPHA);

        ComPtr<IDXGIDevice> dxgi;
        if (FAILED(m_dev->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(dxgi.GetAddressOf()))) ||
            FAILED(DCompositionCreateDevice(dxgi.Get(), __uuidof(IDCompositionDevice), reinterpret_cast<void**>(m_dcomp.GetAddressOf()))) ||
            FAILED(m_dcomp->CreateTargetForHwnd(m_hwnd, TRUE, m_target.GetAddressOf())) ||
            FAILED(m_dcomp->CreateVisual(m_visual.GetAddressOf())))
        {
            m_error = "couldn't set up DirectComposition";
            return false;
        }
        Log("SR: 3D window created");
    }
    if (!EqualRect(&area, &m_area) || !IsWindowVisible(m_hwnd))
    {
        SetWindowPos(m_hwnd, HWND_TOPMOST, area.left, area.top, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        if (!EqualRect(&area, &m_area))
            Log("SR: 3D window at %ld,%ld %d x %d", area.left, area.top, w, h);
        m_area = area;
    }
    return true;
}

bool SRDirect::EnsureSwapChain(UINT w, UINT h)
{
    if (m_swap && w == m_swapW && h == m_swapH) return true;
    m_rtv.Reset();
    if (m_swap)
    {
        if (FAILED(m_swap->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT)))
        {
            if (m_waitable) { CloseHandle(m_waitable); m_waitable = nullptr; }
            m_swap.Reset();
        }
    }
    if (!m_swap)
    {
        ComPtr<IDXGIDevice> dxgi;
        ComPtr<IDXGIAdapter> adapter;
        ComPtr<IDXGIFactory2> factory;
        m_dev->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(dxgi.GetAddressOf()));
        if (!dxgi || FAILED(dxgi->GetAdapter(adapter.GetAddressOf())) ||
            FAILED(adapter->GetParent(__uuidof(IDXGIFactory2), reinterpret_cast<void**>(factory.GetAddressOf()))))
        {
            m_error = "no DXGI factory";
            return false;
        }
        DXGI_SWAP_CHAIN_DESC1 sd{};
        sd.Width = w;
        sd.Height = h;
        sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        sd.SampleDesc.Count = 1;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.BufferCount = 2;
        sd.Scaling = DXGI_SCALING_STRETCH;
        sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        sd.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
        if (FAILED(factory->CreateSwapChainForComposition(m_dev, &sd, nullptr, m_swap.GetAddressOf())))
        {
            m_error = "couldn't create the swap chain";
            return false;
        }
        ComPtr<IDXGISwapChain2> swap2;
        if (SUCCEEDED(m_swap.As(&swap2)))
        {
            swap2->SetMaximumFrameLatency(1);
            m_waitable = swap2->GetFrameLatencyWaitableObject();
        }
        m_visual->SetContent(m_swap.Get());
        m_target->SetRoot(m_visual.Get());
        m_dcomp->Commit();
    }
    ComPtr<ID3D11Texture2D> back;
    if (FAILED(m_swap->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(back.GetAddressOf()))))
        return false;
    D3D11_RENDER_TARGET_VIEW_DESC rd{};
    rd.Format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;   // the weave runs on linear colour; this writes it back as sRGB
    rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    if (FAILED(m_dev->CreateRenderTargetView(back.Get(), &rd, m_rtv.GetAddressOf()))) return false;
    m_swapW = w;
    m_swapH = h;
    return true;
}

void SRDirect::DestroyWeaver()
{
    if (m_weaverAlive)
    {
        m_weaverDtor(m_weaverMem);
        m_weaverAlive = false;
        memset(m_weaverMem, 0, sizeof(m_weaverMem));
    }
    m_weaverW = m_weaverH = 0;
}

bool SRDirect::EnsureWeaver(UINT sbsW, UINT sbsH)
{
    if (m_weaverAlive && sbsW == m_weaverW && sbsH == m_weaverH) return true;
    DestroyWeaver();
    Log("SR: creating the weaver for %u x %u", sbsW, sbsH);
    m_weaverCtor(m_weaverMem, m_srContext, m_dev, m_ctx, sbsW, sbsH, m_hwnd);
    m_weaverAlive = true;
    m_weaverW = sbsW;
    m_weaverH = sbsH;
    m_setSrgb(m_weaverMem, false, false);   // the views already convert sRGB <-> linear
    m_setLatencyFrames(m_weaverMem, (unsigned long long)m_latency);   // eye prediction: refreshes from weave to light
    Log("SR: eye prediction %d refresh%s ahead", m_latency, m_latency == 1 ? "" : "es");
    // Late latching: the eye position is read on the GPU at the last moment
    // before the weave runs, not when it was queued (Stereo Loom's default).
    if (m_lateLatch) { m_lateLatch(m_weaverMem, true); Log("SR: late latching on"); }

    if (!m_initialized)
    {
        Log("SR: starting eye tracking");
        m_initContext(m_srContext);
        m_initialized = true;
        m_lens = m_createLens(m_srContext);
        Log("SR: ready%s", m_lens ? "" : " (no lens control)");
    }
    return true;
}

void SRDirect::SetLens(bool on)
{
    if (!m_lens || on == m_lensOn) return;
    if (on) m_lensEnable(m_lens); else m_lensDisable(m_lens);
    m_lensOn = on;
    Log("SR: lens %s", on ? "3D" : "2D");
}

bool SRDirect::Present(const RECT& area, ID3D11Texture2D* sbs, ID3D11ShaderResourceView* sbsSrv, UINT sbsW, UINT sbsH)
{
    if (!m_srContext || !sbsSrv) return false;
    const UINT w = UINT(area.right - area.left), h = UINT(area.bottom - area.top);
    if (!EnsureWindow(area) || !EnsureSwapChain(w, h) || !EnsureWeaver(sbsW, sbsH))
    {
        if (!m_error.empty()) Log("SR: %s", m_error.c_str());
        return false;
    }
    SetLens(true);

    ID3D11RenderTargetView* rtv = m_rtv.Get();
    m_ctx->OMSetRenderTargets(1, &rtv, nullptr);
    D3D11_VIEWPORT vp{ 0, 0, float(w), float(h), 0, 1 };
    m_ctx->RSSetViewports(1, &vp);
    m_setInput(m_weaverMem, sbsSrv);
    m_weave(m_weaverMem, w, h);
    ID3D11RenderTargetView* none = nullptr;
    m_ctx->OMSetRenderTargets(1, &none, nullptr);
    ID3D11ShaderResourceView* noSrv[8] = {};
    m_ctx->PSSetShaderResources(0, 8, noSrv);
    // Once per screen refresh. (Without the vsync, some games let this run
    // hundreds of times a second: wasted work with nothing gained.)
    m_swap->Present(1, 0);
    return true;
}

// 2D mode: a full-screen triangle that draws the left eye's picture (the
// texture's left half; sRGB views on both sides keep the colours exact).
bool SRDirect::EnsureBlit()
{
    if (m_blitPs) return true;
    static const char kSrc[] =
        "Texture2D t : register(t0); SamplerState s : register(s0);\n"
        "struct V { float4 p : SV_Position; float2 uv : TEXCOORD0; };\n"
        "V VS(uint id : SV_VertexID) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1); return o; }\n"
        "float4 PS(V i) : SV_Target { return float4(t.SampleLevel(s, float2(i.uv.x * 0.5, i.uv.y), 0).rgb, 1); }\n";
    ComPtr<ID3DBlob> vs, ps, err;
    if (FAILED(D3DCompile(kSrc, sizeof(kSrc) - 1, "blit", nullptr, nullptr, "VS", "vs_5_0", 0, 0, vs.GetAddressOf(), err.GetAddressOf())) ||
        FAILED(D3DCompile(kSrc, sizeof(kSrc) - 1, "blit", nullptr, nullptr, "PS", "ps_5_0", 0, 0, ps.GetAddressOf(), err.GetAddressOf())) ||
        FAILED(m_dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, m_blitVs.GetAddressOf())) ||
        FAILED(m_dev->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, m_blitPs.GetAddressOf())))
    {
        m_error = "the 2D picture shader didn't compile";
        m_blitVs.Reset(); m_blitPs.Reset();
        return false;
    }
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    m_dev->CreateSamplerState(&sd, m_blitSampler.GetAddressOf());
    return true;
}

bool SRDirect::Present2D(const RECT& area, ID3D11ShaderResourceView* sbsSrv)
{
    if (!m_dev || !sbsSrv) return false;
    const UINT w = UINT(area.right - area.left), h = UINT(area.bottom - area.top);
    if (!EnsureWindow(area) || !EnsureSwapChain(w, h) || !EnsureBlit())
    {
        if (!m_error.empty()) Log("SR: %s", m_error.c_str());
        return false;
    }
    SetLens(false);   // a plain 2D picture: the lens out of the way, full sharpness
    ID3D11RenderTargetView* rtv = m_rtv.Get();
    m_ctx->OMSetRenderTargets(1, &rtv, nullptr);
    D3D11_VIEWPORT vp{ 0, 0, float(w), float(h), 0, 1 };
    m_ctx->RSSetViewports(1, &vp);
    m_ctx->IASetInputLayout(nullptr);
    m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    m_ctx->VSSetShader(m_blitVs.Get(), nullptr, 0);
    m_ctx->PSSetShader(m_blitPs.Get(), nullptr, 0);
    ID3D11SamplerState* smp = m_blitSampler.Get();
    m_ctx->PSSetSamplers(0, 1, &smp);
    m_ctx->PSSetShaderResources(0, 1, &sbsSrv);
    m_ctx->Draw(3, 0);
    ID3D11RenderTargetView* none = nullptr;
    m_ctx->OMSetRenderTargets(1, &none, nullptr);
    ID3D11ShaderResourceView* noSrv[1] = {};
    m_ctx->PSSetShaderResources(0, 1, noSrv);
    m_swap->Present(1, 0);
    return true;
}

void SRDirect::Hide()
{
    if (m_hwnd && IsWindowVisible(m_hwnd)) ShowWindow(m_hwnd, SW_HIDE);
    SetLens(false);
}

void SRDirect::Shutdown()
{
    Hide();
    DestroyWeaver();
    if (m_lens) { m_deleteLens(m_lens); m_lens = nullptr; }
    m_rtv.Reset();
    if (m_waitable) { CloseHandle(m_waitable); m_waitable = nullptr; }
    m_swap.Reset();
    m_visual.Reset();
    m_target.Reset();
    m_dcomp.Reset();
    if (m_hwnd) { DestroyWindow(m_hwnd); m_hwnd = nullptr; }
    if (m_srContext) { m_deleteContext(m_srContext); m_srContext = nullptr; }
    m_initialized = false;
    m_swapW = m_swapH = 0;
    SetRectEmpty(&m_area);
}
