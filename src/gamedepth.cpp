#include "gamedepth.h"
#include "config.h"
#include <dxgi1_2.h>

bool GameDepth::MakeTexture(ID3D11Device* dev, uint32_t w, uint32_t h)
{
    DropTexture();
    D3D11_TEXTURE2D_DESC td{};
    td.Width = w;
    td.Height = h;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R32_FLOAT;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    td.MiscFlags = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
    HRESULT hr = dev->CreateTexture2D(&td, nullptr, m_tex.GetAddressOf());
    if (FAILED(hr)) { Log("Game depth: can't make the %u x %u shared texture (0x%08X)", w, h, (unsigned)hr); return false; }

    Microsoft::WRL::ComPtr<IDXGIResource1> res;
    hr = m_tex.As(&res);
    if (SUCCEEDED(hr)) hr = res->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, nullptr, &m_handle);
    if (SUCCEEDED(hr)) hr = dev->CreateShaderResourceView(m_tex.Get(), nullptr, m_srv.GetAddressOf());
    if (FAILED(hr)) { Log("Game depth: can't share the texture (0x%08X)", (unsigned)hr); DropTexture(); return false; }

    // Clear it, so nothing random shows before the first copy arrives.
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv;
    if (SUCCEEDED(dev->CreateRenderTargetView(m_tex.Get(), nullptr, rtv.GetAddressOf())))
    {
        Microsoft::WRL::ComPtr<ID3D11DeviceContext> ctx;
        dev->GetImmediateContext(ctx.GetAddressOf());
        const float farValue[4] = { 1, 1, 1, 1 };
        ctx->ClearRenderTargetView(rtv.Get(), farValue);
        ctx->Flush();
    }

    if (!m_target)
    {
        m_targetMap = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Target), L"Local\\StereoForgeDepthTarget");
        if (m_targetMap) m_target = static_cast<Target*>(MapViewOfFile(m_targetMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Target)));
        if (!m_target) { Log("Game depth: can't tell the add-on where the texture is (%lu)", GetLastError()); DropTexture(); return false; }
    }
    m_w = w; m_h = h;
    ++m_generation;
    m_target->magic = 0;
    MemoryBarrier();
    m_target->version = 2;
    m_target->pid = GetCurrentProcessId();
    m_target->width = w;
    m_target->height = h;
    m_target->generation = m_generation;
    m_target->handle = reinterpret_cast<uint64_t>(m_handle);
    MemoryBarrier();
    m_target->magic = 0x58544653;
    Log("Game depth: made a %u x %u texture for the ReShade add-on", w, h);
    return true;
}

void GameDepth::DropTexture()
{
    if (m_target) { m_target->magic = 0; m_target->handle = 0; MemoryBarrier(); }
    m_srv.Reset();
    m_tex.Reset();
    if (m_handle) CloseHandle(m_handle);
    m_handle = nullptr;
    m_w = m_h = 0;
}

ID3D11ShaderResourceView* GameDepth::Poll(ID3D11Device* dev, HWND target)
{
    const DWORD now = GetTickCount();
    if (!m_req)
    {
        if (now - m_lastTry < 1000) return nullptr;
        m_lastTry = now;
        m_reqMap = OpenFileMappingW(FILE_MAP_READ, FALSE, L"Local\\StereoForgeGameDepth");
        if (!m_reqMap) return nullptr;
        m_req = static_cast<const Request*>(MapViewOfFile(m_reqMap, FILE_MAP_READ, 0, 0, sizeof(Request)));
        if (!m_req) { CloseHandle(m_reqMap); m_reqMap = nullptr; return nullptr; }
    }

    const Request r = *m_req;
    DWORD pid = 0;
    GetWindowThreadProcessId(target, &pid);
    bool wanted = r.magic == 0x44474653 && r.version == 2 && r.pid == pid && r.width > 0 && r.height > 0 &&
                  r.width <= 16384 && r.height <= 16384;
    // The add-on also says which window its depth belongs to. A game can have
    // more than one (a launcher or a second swap chain): only take the depth
    // that's for the window in 3D.
    if (wanted && r.hwnd)
    {
        const HWND from = reinterpret_cast<HWND>(static_cast<uintptr_t>(r.hwnd));
        if (IsWindow(from) && GetAncestor(from, GA_ROOT) != GetAncestor(target, GA_ROOT))
        {
            if (!m_otherWindowLogged) Log("Game depth: the add-on's depth is for another of the game's windows; waiting for this one");
            m_otherWindowLogged = true;
            wanted = false;
        }
    }

    if (wanted && (!m_tex || r.width != m_w || r.height != m_h))
    {
        if (MakeTexture(dev, r.width, r.height)) { m_madeTick = now; m_frameTick = now; m_lastFrame = r.frame; }
        else m_failed = true;
    }
    if (wanted && r.frame != m_lastFrame) { m_lastFrame = r.frame; m_frameTick = now; }

    const bool ok = wanted && m_srv && now - m_frameTick < 500 && m_frameTick != m_madeTick;
    // The add-on asks but never copies: it couldn't open the texture (see ReShade.log).
    if (wanted && m_tex && !ok && !m_everLive && now - m_madeTick > 3000) m_failed = true;
    if (ok) { m_failed = false; m_everLive = true; }

    if (ok != m_live)
    {
        m_live = ok;
        if (ok)
        {
            if (r.api == 1) Log("Game depth: using the game's own depth (%u x %u, Vulkan)", r.width, r.height);
            else Log("Game depth: using the game's own depth (%u x %u, Direct3D %u)", r.width, r.height, r.api);
        }
        else Log("Game depth: not available, using AI depth");
    }
    return ok ? m_srv.Get() : nullptr;
}

void GameDepth::Close()
{
    DropTexture();
    if (m_target) UnmapViewOfFile(m_target);
    if (m_targetMap) CloseHandle(m_targetMap);
    if (m_req) UnmapViewOfFile(m_req);
    if (m_reqMap) CloseHandle(m_reqMap);
    m_target = nullptr; m_targetMap = nullptr;
    m_req = nullptr; m_reqMap = nullptr;
    m_live = m_failed = m_everLive = false;
    m_otherWindowLogged = false;
}
