#include "renderer.h"
#include "metric.h"
#include "config.h"
#include "depth.h"

#include <d3d11_4.h>   // ID3D11Multithread
#include <d3dcompiler.h>
#include <wincodec.h>
#include <dxgi1_2.h>
#include <algorithm>
#include <cmath>
#include <climits>
#include <cstring>
#include <vector>

namespace
{
    // Must match cbuffer Params in shaders/stereo.hlsl.
    struct Params
    {
        float lowTexel[2];
        float guideTexel[2];
        float eyeSign;
        float strength;
        float convergence;
        float edgeSigma;
        int   steps;
        int   showDepth;
        float hasDepth;
        float gameScale;
        float depthCurve;
        float gameSmooth;
        float gunPop;
        float gunRange;
        float nearPop;
        float nearRange;
        float flatTop;
        float flatBottom;
        float flatRects[8][4];
        int   rectCount;
        float eyeScale;
        float edgeFade;
        float hudDepth;
        float ghost;
        float sbsTab;
        float gapFill;
        float sharpen;
        float edgeGrow;
        float edgeSmooth;
        float aiGap;           // AI gap fill: pre-fill and mark the gaps (second target)
        float cropOn;          // close-up depth: weight (0..1), plus 2 with motion compensation
        float cropRect[4];     // close-up depth: x, y, width, height
        float softOn;          // soft hair edges: how much (0..1)
        float sharpLuma;       // 1 = sharpen brightness only
        float anaAmount;       // analogue filter: how much (0..1)
        float anaStd;          // 0 NTSC, 1 PAL, 2 SECAM
        float viewX0;          // analogue pass: this eye view's left edge in the output (pixels)
        float viewW;           // analogue pass: the eye view's width and height (pixels)
        float viewH;
        float anaLines;        // visible lines of the standard (480 or 576)
        float lumaSig;         // brightness blur, in samples of a 720-wide picture
        float chromaSig;       // colour blur, the same units
        float ringing;         // edge ringing (overshoot) of brightness
        float chromaOff;       // colour sitting to the right, in samples
        float rfGhost;         // RF: a faint echo to the right
        float sat;             // colour saturation
        float scanDepth;       // scanlines: how dark between lines (0 = none)
        float scanWidth;       // scanlines: beam width (fraction of a line)
        float picBright;       // TV picture: brightness (black level lift, -0.1..0.1)
        float picContrast;     // white level gain - 1 (-0.5..0.5)
        float picColour;       // saturation (0..2, 1 = as it comes)
        float picTint;         // hue turn (radians)
        float picSharp;        // sharpness (-1..1)
        float picGamma;        // mid-tone exponent (1 = as it comes)
        float picBlack;        // black level boost (0..0.6)
        float picNr;           // noise reduction (0..3)
        float tempR, tempG, tempB;   // colour temperature gains
        float picDemo;         // demo split: 1 = settings on the right half only
    };
    static_assert(sizeof(Params) == 384, "Params must match the shader's cbuffer");

    int Round14(float v) { return std::max(14, (int)std::lround(v / 14.0f) * 14); }

    void ModelSize(UINT w, UINT h, int depthWidth, int& mw, int& mh)
    {
        if (w >= h) { mw = Round14((float)depthWidth); mh = Round14((float)depthWidth * h / (float)w); }
        else        { mh = Round14((float)depthWidth); mw = Round14((float)depthWidth * w / (float)h); }
    }

    HRESULT MakeTexture(ID3D11Device* dev, UINT w, UINT h, DXGI_FORMAT fmt, UINT bind, D3D11_USAGE usage,
                        UINT cpu, UINT misc, ID3D11Texture2D** out)
    {
        D3D11_TEXTURE2D_DESC d{};
        d.Width = w;
        d.Height = h;
        d.MipLevels = 1;
        d.ArraySize = 1;
        d.Format = fmt;
        d.SampleDesc.Count = 1;
        d.Usage = usage;
        d.BindFlags = bind;
        d.CPUAccessFlags = cpu;
        d.MiscFlags = misc;
        return dev->CreateTexture2D(&d, nullptr, out);
    }

    HRESULT MakeSrv(ID3D11Device* dev, ID3D11Resource* res, DXGI_FORMAT fmt, ID3D11ShaderResourceView** out)
    {
        D3D11_SHADER_RESOURCE_VIEW_DESC d{};
        d.Format = fmt;
        d.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        d.Texture2D.MipLevels = 1;
        return dev->CreateShaderResourceView(res, &d, out);
    }
}

bool Renderer::Init(int gpuIndex)
{
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(factory.GetAddressOf()))))
    {
        Log("Renderer: CreateDXGIFactory1 failed");
        return false;
    }

    ComPtr<IDXGIAdapter1> chosen;
    SIZE_T bestMem = 0;
    for (UINT i = 0;; ++i)
    {
        ComPtr<IDXGIAdapter1> a;
        if (factory->EnumAdapters1(i, a.GetAddressOf()) == DXGI_ERROR_NOT_FOUND) break;
        DXGI_ADAPTER_DESC1 d{};
        a->GetDesc1(&d);
        Log("GPU %u: %s (%llu MB)", i, Narrow(d.Description).c_str(),
            (unsigned long long)(d.DedicatedVideoMemory >> 20));
        if (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
        const bool pick = gpuIndex >= 0 ? (int)i == gpuIndex : d.DedicatedVideoMemory > bestMem;
        if (pick)
        {
            chosen = a;
            bestMem = d.DedicatedVideoMemory;
            m_adapterIndex = (int)i;
            m_adapterName = d.Description;
        }
    }
    if (!chosen)
    {
        Log("Renderer: no usable graphics card found");
        return false;
    }

    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
    HRESULT hr = D3D11CreateDevice(chosen.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                   levels, 2, D3D11_SDK_VERSION, m_dev.GetAddressOf(), nullptr, m_ctx.GetAddressOf());
    if (FAILED(hr))
    {
        Log("Renderer: D3D11CreateDevice failed 0x%08X", (unsigned)hr);
        return false;
    }

    // The capture system hands frames over from its own threads.
    ComPtr<ID3D11Multithread> mt;
    if (SUCCEEDED(m_ctx.As(&mt))) mt->SetMultithreadProtected(TRUE);
    m_gt.Init(m_dev.Get());

    // Low latency, and our few milliseconds of GPU work ahead of the game's in
    // the queue, so the 3D picture never waits behind a game frame (as Stereo
    // Loom does): at most one frame queued, a higher GPU thread priority, and
    // the process a class up in the GPU scheduler.
    {
        ComPtr<IDXGIDevice1> dxgi1;
        if (SUCCEEDED(m_dev.As(&dxgi1)))
        {
            dxgi1->SetMaximumFrameLatency(1);
            const HRESULT hp = dxgi1->SetGPUThreadPriority(7);
            Log("Renderer: GPU thread priority %s", SUCCEEDED(hp) ? "raised" : "unchanged");
        }
        typedef LONG(WINAPI * SetClassFn)(HANDLE, int);   // D3DKMTSetProcessSchedulingPriorityClass
        if (HMODULE gdi = GetModuleHandleW(L"gdi32.dll"))
            if (auto fn = reinterpret_cast<SetClassFn>(reinterpret_cast<void*>(GetProcAddress(gdi, "D3DKMTSetProcessSchedulingPriorityClass"))))
            {
                LONG st = fn(GetCurrentProcess(), 4);          // high
                if (st != 0) st = fn(GetCurrentProcess(), 3);  // else above normal
                Log("Renderer: GPU scheduling class %s", st == 0 ? "raised" : "unchanged");
            }
    }

    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = sizeof(Params);
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(m_dev->CreateBuffer(&bd, nullptr, m_cb.GetAddressOf()))) return false;

    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(m_dev->CreateSamplerState(&sd, m_linear.GetAddressOf()))) return false;
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    if (FAILED(m_dev->CreateSamplerState(&sd, m_point.GetAddressOf()))) return false;

    Log("Renderer: using GPU %d, %s", m_adapterIndex, Narrow(m_adapterName).c_str());
    return true;
}

bool Renderer::LoadShaders(const std::wstring& file)
{
    m_shaderError.clear();
    auto compile = [&](const char* entry, const char* target, ComPtr<ID3DBlob>& blob) -> bool {
        ComPtr<ID3DBlob> err;
        const HRESULT hr = D3DCompileFromFile(file.c_str(), nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE, entry, target,
                                              D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, blob.GetAddressOf(), err.GetAddressOf());
        if (FAILED(hr))
        {
            m_shaderError = std::string(entry) + ": " +
                (err ? std::string((const char*)err->GetBufferPointer(), err->GetBufferSize()) : "file not found");
            Log("Shader error: %s", m_shaderError.c_str());
            return false;
        }
        return true;
    };

    ComPtr<ID3DBlob> vs, down, up, stereo, game, sbs, grow, motion, warp, vsmooth, global, steady, mattebg, softd, thinf, pal, pic, c2d;
    if (!compile("VSFull", "vs_5_0", vs) || !compile("PSDownscale", "ps_5_0", down) ||
        !compile("PSUpsample", "ps_5_0", up) || !compile("PSStereo", "ps_5_0", stereo) ||
        !compile("PSGameDepth", "ps_5_0", game) || !compile("PSCopySBS", "ps_5_0", sbs) ||
        !compile("PSGrowDepth", "ps_5_0", grow) || !compile("PSMotion", "ps_5_0", motion) ||
        !compile("PSWarpDepth", "ps_5_0", warp) || !compile("PSSmoothDepthV", "ps_5_0", vsmooth) ||
        !compile("PSGlobalMotion", "ps_5_0", global) ||
        !compile("PSSteady", "ps_5_0", steady) ||
        !compile("PSMatteBg", "ps_5_0", mattebg) || !compile("PSSoftDepth", "ps_5_0", softd) ||
        !compile("PSThinFill", "ps_5_0", thinf) || !compile("PSAnalog", "ps_5_0", pal) || !compile("PSPicture", "ps_5_0", pic) || !compile("PSCopy2D", "ps_5_0", c2d))
        return false;

    ComPtr<ID3D11VertexShader> nvs;
    ComPtr<ID3D11PixelShader> nd, nu, ns, ng, nc, ngr, nm, nw, nv, ngl, nst, nmb, nsd, ntf, npal, npic, nc2d;
    if (FAILED(m_dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, nvs.GetAddressOf())) ||
        FAILED(m_dev->CreatePixelShader(down->GetBufferPointer(), down->GetBufferSize(), nullptr, nd.GetAddressOf())) ||
        FAILED(m_dev->CreatePixelShader(up->GetBufferPointer(), up->GetBufferSize(), nullptr, nu.GetAddressOf())) ||
        FAILED(m_dev->CreatePixelShader(stereo->GetBufferPointer(), stereo->GetBufferSize(), nullptr, ns.GetAddressOf())) ||
        FAILED(m_dev->CreatePixelShader(game->GetBufferPointer(), game->GetBufferSize(), nullptr, ng.GetAddressOf())) ||
        FAILED(m_dev->CreatePixelShader(sbs->GetBufferPointer(), sbs->GetBufferSize(), nullptr, nc.GetAddressOf())) ||
        FAILED(m_dev->CreatePixelShader(grow->GetBufferPointer(), grow->GetBufferSize(), nullptr, ngr.GetAddressOf())) ||
        FAILED(m_dev->CreatePixelShader(motion->GetBufferPointer(), motion->GetBufferSize(), nullptr, nm.GetAddressOf())) ||
        FAILED(m_dev->CreatePixelShader(warp->GetBufferPointer(), warp->GetBufferSize(), nullptr, nw.GetAddressOf())) ||
        FAILED(m_dev->CreatePixelShader(vsmooth->GetBufferPointer(), vsmooth->GetBufferSize(), nullptr, nv.GetAddressOf())) ||
        FAILED(m_dev->CreatePixelShader(global->GetBufferPointer(), global->GetBufferSize(), nullptr, ngl.GetAddressOf())) ||
        FAILED(m_dev->CreatePixelShader(steady->GetBufferPointer(), steady->GetBufferSize(), nullptr, nst.GetAddressOf())) ||
        FAILED(m_dev->CreatePixelShader(mattebg->GetBufferPointer(), mattebg->GetBufferSize(), nullptr, nmb.GetAddressOf())) ||
        FAILED(m_dev->CreatePixelShader(softd->GetBufferPointer(), softd->GetBufferSize(), nullptr, nsd.GetAddressOf())) ||
        FAILED(m_dev->CreatePixelShader(thinf->GetBufferPointer(), thinf->GetBufferSize(), nullptr, ntf.GetAddressOf())) ||
        FAILED(m_dev->CreatePixelShader(pal->GetBufferPointer(), pal->GetBufferSize(), nullptr, npal.GetAddressOf())) ||
        FAILED(m_dev->CreatePixelShader(pic->GetBufferPointer(), pic->GetBufferSize(), nullptr, npic.GetAddressOf())) ||
        FAILED(m_dev->CreatePixelShader(c2d->GetBufferPointer(), c2d->GetBufferSize(), nullptr, nc2d.GetAddressOf())))
    {
        m_shaderError = "creating shaders failed";
        return false;
    }
    m_vs = nvs; m_psDown = nd; m_psUp = nu; m_psStereo = ns; m_psGame = ng; m_psCopySbs = nc; m_psGrow = ngr; m_psMotion = nm; m_psWarp = nw; m_psSmoothV = nv; m_psGlobal = ngl; m_psSteady = nst; m_psMatteBg = nmb; m_psSoftDepth = nsd; m_psThinFill = ntf; m_psPal = npal; m_psPicture = npic; m_psCopy2d = nc2d;
    Log("Shaders loaded (edge refinement: 4 halvings + 2 false-position; 2+2 on a dominant eye)");
    return true;
}

void Renderer::ReleaseFrameResources()
{
    if (m_ctx) { m_ctx->ClearState(); m_ctx->Flush(); }
    m_src.Reset(); m_srcSrgb.Reset(); m_srcUnorm.Reset(); m_srcW = m_srcH = 0;
    m_trainImg.Reset(); m_trainDepth.Reset(); m_trainPending = false;
    m_havePrevCur = false;
    for (int k = 0; k < 2; ++k) { m_steady[k].Reset(); m_steadyRtv[k].Reset(); m_steadySrv[k].Reset(); }
    m_steadyW = m_steadyH = 0; m_haveSteady = false;
    m_alphaLow.Reset(); m_alphaLowSrv.Reset(); m_alphaWarp.Reset(); m_alphaWarpSrv.Reset(); m_alphaWarpRtv.Reset();
    m_bgLow.Reset(); m_bgLowSrv.Reset(); m_bgLowRtv.Reset();
    for (int k = 0; k < 2; ++k) { m_soft[k].Reset(); m_softSrv[k].Reset(); m_softRtv[k].Reset(); }
    m_thin.Reset(); m_thinSrv.Reset(); m_thinRtv.Reset();
    m_alphaW = m_alphaH = 0; m_softW = m_softH = 0; m_haveAlpha = false; m_softWeight = 0.0f; m_alphaTag = -100;
    m_testScene = false;
    ReleaseGapNet();
    m_small.Reset(); m_smallRtv.Reset(); m_smallW = m_smallH = 0; m_pendingSlot = -1;
    for (int i = 0; i < kRing; ++i) { m_staging[i].Reset(); m_slotFrame[i] = -1; }
    m_cropSmall.Reset(); m_cropSmallRtv.Reset();
    for (int i = 0; i < kRing; ++i) { m_cropStaging[i].Reset(); m_cropSlotFrame[i] = -1; }
    m_cropDepth.Reset(); m_cropDepthSrv.Reset(); m_cropGuide.Reset(); m_cropGuideSrv.Reset();
    m_cropDW = m_cropDH = m_cropGW = m_cropGH = 0;
    m_cropWeight = 0.0f; m_cropShowTag = -100; m_cropResWaiting = false; m_lastFullTag = -100;
    m_depthLow.Reset(); m_guide.Reset(); m_depthLowSrv.Reset(); m_guideSrv.Reset();
    m_lowW = m_lowH = m_guideW = m_guideH = 0; m_haveDepth = false;
    m_depthFull.Reset(); m_out.Reset(); m_outSrv.Reset(); m_depthFullRtv.Reset(); m_outRtv.Reset(); m_depthFullSrv.Reset();
    m_depthGrow.Reset(); m_depthGrowRtv.Reset(); m_depthGrowSrv.Reset();
    m_depthTmp.Reset(); m_depthTmpRtv.Reset(); m_depthTmpSrv.Reset();
    m_depthPrev.Reset(); m_depthPrevSrv.Reset(); m_havePrevGame = false;
    m_eyeW = m_eyeH = m_fullW = m_fullH = 0; m_sharedHandle = nullptr;
}

bool Renderer::EnsureSource(UINT w, UINT h)
{
    if (m_src && w == m_srcW && h == m_srcH) return true;
    m_src.Reset(); m_srcSrgb.Reset(); m_srcUnorm.Reset();
    if (FAILED(MakeTexture(m_dev.Get(), w, h, DXGI_FORMAT_B8G8R8A8_TYPELESS, D3D11_BIND_SHADER_RESOURCE,
                           D3D11_USAGE_DEFAULT, 0, 0, m_src.GetAddressOf())) ||
        FAILED(MakeSrv(m_dev.Get(), m_src.Get(), DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, m_srcSrgb.GetAddressOf())) ||
        FAILED(MakeSrv(m_dev.Get(), m_src.Get(), DXGI_FORMAT_B8G8R8A8_UNORM, m_srcUnorm.GetAddressOf())))
    {
        Log("Renderer: could not make the %u x %u source texture", w, h);
        m_src.Reset();
        return false;
    }
    m_srcW = w; m_srcH = h;
    return true;
}

// The background memory, two of each so one is read while the other is written.
bool Renderer::EnsureSteady()
{
    if (m_steady[0] && m_steadyW == m_fullW && m_steadyH == m_fullH) return true;
    for (int k = 0; k < 2; ++k) { m_steady[k].Reset(); m_steadyRtv[k].Reset(); m_steadySrv[k].Reset(); }
    m_steadyW = m_steadyH = 0;
    m_haveSteady = false;
    for (int k = 0; k < 2; ++k)
        if (FAILED(MakeTexture(m_dev.Get(), m_fullW, m_fullH, DXGI_FORMAT_R16_FLOAT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE,
                               D3D11_USAGE_DEFAULT, 0, 0, m_steady[k].GetAddressOf())) ||
            FAILED(m_dev->CreateRenderTargetView(m_steady[k].Get(), nullptr, m_steadyRtv[k].GetAddressOf())) ||
            FAILED(m_dev->CreateShaderResourceView(m_steady[k].Get(), nullptr, m_steadySrv[k].GetAddressOf())))
        {
            m_steady[0].Reset();
            return false;
        }
    m_steadyW = m_fullW; m_steadyH = m_fullH;
    return true;
}

// Soft hair edges: this eye's depth textures at the depth's full size.
bool Renderer::EnsureSoftFull()
{
    if (m_soft[0] && m_thin && m_softW == m_fullW && m_softH == m_fullH) return true;
    for (int k = 0; k < 2; ++k) { m_soft[k].Reset(); m_softSrv[k].Reset(); m_softRtv[k].Reset(); }
    m_thin.Reset(); m_thinSrv.Reset(); m_thinRtv.Reset();
    m_softW = m_softH = 0;
    if (FAILED(MakeTexture(m_dev.Get(), m_fullW, m_fullH, DXGI_FORMAT_R16_FLOAT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE,
                           D3D11_USAGE_DEFAULT, 0, 0, m_thin.GetAddressOf())) ||
        FAILED(m_dev->CreateRenderTargetView(m_thin.Get(), nullptr, m_thinRtv.GetAddressOf())) ||
        FAILED(m_dev->CreateShaderResourceView(m_thin.Get(), nullptr, m_thinSrv.GetAddressOf())))
    {
        m_thin.Reset();
        return false;
    }
    for (int k = 0; k < 2; ++k)
        if (FAILED(MakeTexture(m_dev.Get(), m_fullW, m_fullH, DXGI_FORMAT_R16G16_FLOAT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE,
                               D3D11_USAGE_DEFAULT, 0, 0, m_soft[k].GetAddressOf())) ||
            FAILED(m_dev->CreateRenderTargetView(m_soft[k].Get(), nullptr, m_softRtv[k].GetAddressOf())) ||
            FAILED(m_dev->CreateShaderResourceView(m_soft[k].Get(), nullptr, m_softSrv[k].GetAddressOf())))
        {
            m_soft[0].Reset();
            return false;
        }
    m_softW = m_fullW; m_softH = m_fullH;
    return true;
}

// The matting model's picture: 1024 wide, the height to the picture's shape
// in steps of 32 (what MODNet needs). The depth model's picture as it is if
// it's that size already, else resized here.
void Renderer::SubmitMatte(const uint8_t* data, size_t pitch, int w, int h, long long tag, const Config& cfg)
{
    const unsigned every = (unsigned)std::max(1, cfg.softEvery);
    if (m_softCounter++ % every != 0) return;
    if (!m_matteEng || !m_matteEng->Ready() || m_matteEng->Busy() || w <= 0 || h <= 0) return;
    const int tw = 1024;
    // The matte model wants the picture's own shape: a depth model with a square
    // input (Depth Anything 3) gets a squashed copy, so go by the source frame.
    const float aspect = (m_srcW > 0 && m_srcH > 0) ? (float)m_srcH / (float)m_srcW : (float)h / (float)w;
    const int th = std::max(32, (int)std::lround((float)tw * aspect / 32.0f) * 32);
    if (w == tw && h == th) { m_matteEng->Submit(data, pitch, w, h, tag); return; }
    m_matteIn.resize((size_t)tw * th * 4);
    for (int y = 0; y < th; ++y)
    {
        const float sy = std::clamp((y + 0.5f) * h / th - 0.5f, 0.0f, (float)(h - 1));
        const int y0 = (int)sy, y1 = std::min(h - 1, y0 + 1);
        const float fy = sy - y0;
        const uint8_t* r0 = data + (size_t)y0 * pitch;
        const uint8_t* r1 = data + (size_t)y1 * pitch;
        if ((y & 63) == 63) YieldToWeave();   // a long loop on the CPU: don't hold up the weave
        uint8_t* o = &m_matteIn[(size_t)y * tw * 4];
        for (int x = 0; x < tw; ++x)
        {
            const float sx = std::clamp((x + 0.5f) * w / tw - 0.5f, 0.0f, (float)(w - 1));
            const int x0 = (int)sx, x1 = std::min(w - 1, x0 + 1);
            const float fx = sx - x0;
            for (int k = 0; k < 4; ++k)
            {
                const float a = r0[x0 * 4 + k] + (r0[x1 * 4 + k] - r0[x0 * 4 + k]) * fx;
                const float b = r1[x0 * 4 + k] + (r1[x1 * 4 + k] - r1[x0 * 4 + k]) * fx;
                o[x * 4 + k] = (uint8_t)(a + (b - a) * fy + 0.5f);
            }
        }
    }
    m_matteEng->Submit(m_matteIn.data(), (size_t)tw * 4, tw, th, tag);
}

bool Renderer::EnsureMotion(int mw, int mh, int lowW, int lowH)
{
    if (m_cur && mw == m_mcW && mh == m_mcH && lowW == m_mcLowW && lowH == m_mcLowH) return true;
    m_cur.Reset(); m_curRtv.Reset(); m_curSrv.Reset();
    m_motion.Reset(); m_motionRtv.Reset(); m_motionSrv.Reset();
    m_depthWarp.Reset(); m_depthWarpRtv.Reset(); m_depthWarpSrv.Reset();
    m_mcW = m_mcH = m_mcLowW = m_mcLowH = 0;
    auto make = [&](UINT w, UINT h, DXGI_FORMAT f, ComPtr<ID3D11Texture2D>& t, ComPtr<ID3D11RenderTargetView>& rtv,
                    ComPtr<ID3D11ShaderResourceView>& srv) {
        return SUCCEEDED(MakeTexture(m_dev.Get(), w, h, f, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE,
                                     D3D11_USAGE_DEFAULT, 0, 0, t.GetAddressOf())) &&
               SUCCEEDED(m_dev->CreateRenderTargetView(t.Get(), nullptr, rtv.GetAddressOf())) &&
               SUCCEEDED(m_dev->CreateShaderResourceView(t.Get(), nullptr, srv.GetAddressOf()));
    };
    m_prevCur.Reset(); m_prevCurSrv.Reset(); m_havePrevCur = false;
    m_motion2.Reset(); m_motion2Rtv.Reset(); m_motion2Srv.Reset();
    m_global.Reset(); m_globalRtv.Reset(); m_globalSrv.Reset();
    ComPtr<ID3D11RenderTargetView> unusedRtv;
    if (!make((UINT)mw, (UINT)mh, DXGI_FORMAT_R8G8B8A8_UNORM, m_cur, m_curRtv, m_curSrv) ||
        !make((UINT)mw, (UINT)mh, DXGI_FORMAT_R8G8B8A8_UNORM, m_prevCur, unusedRtv, m_prevCurSrv) ||
        !make((UINT)((mw + 15) / 16), (UINT)((mh + 15) / 16), DXGI_FORMAT_R16G16_FLOAT, m_motion2, m_motion2Rtv, m_motion2Srv) ||
        !make(1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, m_global, m_globalRtv, m_globalSrv) ||
        !make((UINT)((mw + 15) / 16), (UINT)((mh + 15) / 16), DXGI_FORMAT_R16G16_FLOAT, m_motion, m_motionRtv, m_motionSrv) ||
        !make((UINT)lowW, (UINT)lowH, DXGI_FORMAT_R32_FLOAT, m_depthWarp, m_depthWarpRtv, m_depthWarpSrv))
    {
        Log("Renderer: motion compensation unavailable (couldn't make its textures)");
        m_cur.Reset();
        return false;
    }
    m_mcW = mw; m_mcH = mh; m_mcLowW = lowW; m_mcLowH = lowH;
    Log("Renderer: motion compensation ready (%d x %d picture, %d x %d blocks)", mw, mh, (mw + 15) / 16, (mh + 15) / 16);
    return true;
}

bool Renderer::EnsureOutput(UINT eyeW, UINT eyeH)
{
    if (m_out && eyeW == m_eyeW && eyeH == m_eyeH) return true;
    m_outFresh = true;
    m_out.Reset(); m_outRtv.Reset(); m_outSrv.Reset(); m_depthFull.Reset(); m_depthFullRtv.Reset(); m_depthFullSrv.Reset();
    m_depthGrow.Reset(); m_depthGrowRtv.Reset(); m_depthGrowSrv.Reset();
    m_depthTmp.Reset(); m_depthTmpRtv.Reset(); m_depthTmpSrv.Reset();
    m_sharedHandle = nullptr;

    // Both eyes side by side, sRGB-typed (Katanga receivers read that as left eye first).
    if (FAILED(MakeTexture(m_dev.Get(), eyeW * 2, eyeH, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,
                           D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DEFAULT, 0,
                           m_noShare ? 0 : D3D11_RESOURCE_MISC_SHARED, m_out.GetAddressOf())) ||
        FAILED(m_dev->CreateRenderTargetView(m_out.Get(), nullptr, m_outRtv.GetAddressOf())) ||
        FAILED(m_dev->CreateShaderResourceView(m_out.Get(), nullptr, m_outSrv.GetAddressOf())))
    {
        Log("Renderer: could not make the %u x %u side-by-side texture", eyeW * 2, eyeH);
        m_out.Reset();
        return false;
    }
    ComPtr<IDXGIResource> res;
    if (!m_noShare && (FAILED(m_out.As(&res)) || FAILED(res->GetSharedHandle(&m_sharedHandle)) || !m_sharedHandle))
    {
        Log("Renderer: could not share the side-by-side texture");
        m_out.Reset();
        return false;
    }

    // The refined depth map: the eye's full resolution, so occlusion edges
    // in the shifted eye are as sharp as the picture (the dominant eye
    // doesn't use it, so the extra work goes only where it helps).
    m_fullW = std::max(1u, eyeW);
    m_fullH = std::max(1u, eyeH);
    if (FAILED(MakeTexture(m_dev.Get(), m_fullW, m_fullH, DXGI_FORMAT_R16_FLOAT,
                           D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DEFAULT, 0, 0,
                           m_depthFull.GetAddressOf())) ||
        FAILED(m_dev->CreateRenderTargetView(m_depthFull.Get(), nullptr, m_depthFullRtv.GetAddressOf())) ||
        FAILED(m_dev->CreateShaderResourceView(m_depthFull.Get(), nullptr, m_depthFullSrv.GetAddressOf())))
    {
        Log("Renderer: could not make the depth texture");
        m_out.Reset();
        return false;
    }
    // The AI depth with its near edges grown (edge_grow); optional, the plain one is used without it.
    m_depthTmp.Reset(); m_depthTmpRtv.Reset(); m_depthTmpSrv.Reset();
    if (FAILED(MakeTexture(m_dev.Get(), m_fullW, m_fullH, DXGI_FORMAT_R16_FLOAT,
                           D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DEFAULT, 0, 0,
                           m_depthTmp.GetAddressOf())) ||
        FAILED(m_dev->CreateRenderTargetView(m_depthTmp.Get(), nullptr, m_depthTmpRtv.GetAddressOf())) ||
        FAILED(m_dev->CreateShaderResourceView(m_depthTmp.Get(), nullptr, m_depthTmpSrv.GetAddressOf())))
    {
        m_depthTmp.Reset(); m_depthTmpRtv.Reset(); m_depthTmpSrv.Reset();
    }
    m_depthGrow.Reset(); m_depthGrowRtv.Reset(); m_depthGrowSrv.Reset();
    if (FAILED(MakeTexture(m_dev.Get(), m_fullW, m_fullH, DXGI_FORMAT_R16_FLOAT,
                           D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DEFAULT, 0, 0,
                           m_depthGrow.GetAddressOf())) ||
        FAILED(m_dev->CreateRenderTargetView(m_depthGrow.Get(), nullptr, m_depthGrowRtv.GetAddressOf())) ||
        FAILED(m_dev->CreateShaderResourceView(m_depthGrow.Get(), nullptr, m_depthGrowSrv.GetAddressOf())))
    {
        m_depthGrow.Reset(); m_depthGrowRtv.Reset(); m_depthGrowSrv.Reset();
    }
    // Last frame's game depth, for the shimmer filter.
    m_depthPrev.Reset(); m_depthPrevSrv.Reset();
    if (SUCCEEDED(MakeTexture(m_dev.Get(), m_fullW, m_fullH, DXGI_FORMAT_R16_FLOAT, D3D11_BIND_SHADER_RESOURCE,
                              D3D11_USAGE_DEFAULT, 0, 0, m_depthPrev.GetAddressOf())))
        m_dev->CreateShaderResourceView(m_depthPrev.Get(), nullptr, m_depthPrevSrv.GetAddressOf());
    m_havePrevGame = false;
    m_eyeW = eyeW; m_eyeH = eyeH;
    Log("Renderer: output %u x %u per eye (side by side %u x %u)", eyeW, eyeH, eyeW * 2, eyeH);
    return true;
}

bool Renderer::EnsureSmall(int w, int h)
{
    if (m_small && w == m_smallW && h == m_smallH) return true;
    m_small.Reset(); m_smallRtv.Reset();
    for (int i = 0; i < kRing; ++i) { m_staging[i].Reset(); m_slotFrame[i] = -1; }
    m_pendingSlot = -1;
    if (FAILED(MakeTexture(m_dev.Get(), w, h, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET,
                           D3D11_USAGE_DEFAULT, 0, 0, m_small.GetAddressOf())) ||
        FAILED(m_dev->CreateRenderTargetView(m_small.Get(), nullptr, m_smallRtv.GetAddressOf())))
    {
        m_small.Reset();
        return false;
    }
    for (int i = 0; i < kRing; ++i)
    {
        if (FAILED(MakeTexture(m_dev.Get(), w, h, DXGI_FORMAT_R8G8B8A8_UNORM, 0, D3D11_USAGE_STAGING,
                               D3D11_CPU_ACCESS_READ, 0, m_staging[i].GetAddressOf())))
        {
            m_small.Reset();
            return false;
        }
    }
    m_smallW = w; m_smallH = h;
    Log("Renderer: depth model input %d x %d", w, h);
    return true;
}

bool Renderer::EnsureCropSmall(int w, int h)
{
    D3D11_TEXTURE2D_DESC d{};
    if (m_cropSmall) m_cropSmall->GetDesc(&d);
    if (m_cropSmall && (int)d.Width == w && (int)d.Height == h) return true;
    m_cropSmall.Reset(); m_cropSmallRtv.Reset();
    for (int i = 0; i < kRing; ++i) { m_cropStaging[i].Reset(); m_cropSlotFrame[i] = -1; }
    if (FAILED(MakeTexture(m_dev.Get(), w, h, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET,
                           D3D11_USAGE_DEFAULT, 0, 0, m_cropSmall.GetAddressOf())) ||
        FAILED(m_dev->CreateRenderTargetView(m_cropSmall.Get(), nullptr, m_cropSmallRtv.GetAddressOf())))
    {
        m_cropSmall.Reset();
        return false;
    }
    for (int i = 0; i < kRing; ++i)
        if (FAILED(MakeTexture(m_dev.Get(), w, h, DXGI_FORMAT_R8G8B8A8_UNORM, 0, D3D11_USAGE_STAGING,
                               D3D11_CPU_ACCESS_READ, 0, m_cropStaging[i].GetAddressOf())))
        {
            m_cropSmall.Reset();
            return false;
        }
    return true;
}

// The crop of this frame, at the depth model's size, into a staging copy.
// The viewport is made larger than the target and moved so that just the
// crop lands on it; the downscale filter is told the larger size.
void Renderer::StageCrop(int slot, int mw, int mh, const Config& cfg)
{
    if (!m_cropTargetSet) { m_cropTarget = ChooseCrop(nullptr, 0, 0, cfg.cropSize); }
    const CropRect r = m_cropTarget;
    const float vw = (float)mw / r.w, vh = (float)mh / r.h;
    SetParams(0, 0, 1.0f / vw, 1.0f / vh, 0, cfg, false);
    ID3D11ShaderResourceView* srvs[1] = { m_srcUnorm.Get() };
    Draw(m_cropSmallRtv.Get(), -r.x * vw, -r.y * vh, vw, vh, m_psDown.Get(), srvs, 1);
    m_ctx->CopyResource(m_cropStaging[slot].Get(), m_cropSmall.Get());
    m_cropSlotRect[slot] = r;
}

void Renderer::SubmitCrop(int slot, int mw, int mh, long long tag, const Config& cfg)
{
    const unsigned every = (unsigned)std::max(1, cfg.cropEvery);
    if (m_cropCounter++ % every != 0) return;
    D3D11_MAPPED_SUBRESOURCE ms{};
    if (FAILED(m_ctx->Map(m_cropStaging[slot].Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &ms))) return;
    if (m_cropEng->Submit(static_cast<const uint8_t*>(ms.pData), ms.RowPitch, mw, mh, tag))
    {
        m_cropJobs[m_cropJobNext] = { tag, m_cropSlotRect[slot] };
        m_cropJobNext = (m_cropJobNext + 1) % 8;
    }
    m_ctx->Unmap(m_cropStaging[slot].Get(), 0);
}

// A crop result and the main depth map it belongs with (the same frame, or
// one apart with the crop every second map): fit the crop's depth to the
// main map's scale and upload it.
void Renderer::ComposeCrop()
{
    if (!m_cropResWaiting || m_lastFullTag < 0 || m_lastFull.empty()) return;
    const long long diff = m_lastFullTag - m_cropResTag;
    if (diff < 0 && diff > -6) return;           // its main map hasn't arrived yet
    m_cropResWaiting = false;
    if (diff > 1 || diff < 0) return;            // too old (or lost track): wait for the next one
    const CropJob* job = nullptr;
    for (const CropJob& j : m_cropJobs) if (j.tag == m_cropResTag) job = &j;
    if (!job) return;
    float corr = 0.0f;
    if (!FitCropDepth(m_cropResDepth.data(), m_cropResW, m_cropResH, m_lastFull.data(), m_lastFullW, m_lastFullH,
                      job->rect, m_cropOut, corr))
    {
        ++m_cropRejected;
        return;
    }
    if (m_lutOn)   // real-world depth's curve, the same as the main map's
        for (float& v : m_cropOut)
        {
            const float x = std::clamp(v, 0.0f, 1.0f) * 1024.0f;
            const int k = std::min(1023, (int)x);
            v = m_lut[k] + (m_lut[k + 1] - m_lut[k]) * (x - (float)k);
        }
    // Textures at the crop result's sizes.
    if (m_cropDW != m_cropResW || m_cropDH != m_cropResH || !m_cropDepth)
    {
        m_cropDepth.Reset(); m_cropDepthSrv.Reset();
        if (FAILED(MakeTexture(m_dev.Get(), m_cropResW, m_cropResH, DXGI_FORMAT_R32_FLOAT, D3D11_BIND_SHADER_RESOURCE,
                               D3D11_USAGE_DYNAMIC, D3D11_CPU_ACCESS_WRITE, 0, m_cropDepth.GetAddressOf())) ||
            FAILED(m_dev->CreateShaderResourceView(m_cropDepth.Get(), nullptr, m_cropDepthSrv.GetAddressOf())))
        { m_cropDepth.Reset(); m_cropDepthSrv.Reset(); return; }
        m_cropDW = m_cropResW; m_cropDH = m_cropResH;
    }
    if (m_cropGW != m_cropResGW || m_cropGH != m_cropResGH || !m_cropGuide)
    {
        m_cropGuide.Reset(); m_cropGuideSrv.Reset();
        if (FAILED(MakeTexture(m_dev.Get(), m_cropResGW, m_cropResGH, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_SHADER_RESOURCE,
                               D3D11_USAGE_DYNAMIC, D3D11_CPU_ACCESS_WRITE, 0, m_cropGuide.GetAddressOf())) ||
            FAILED(m_dev->CreateShaderResourceView(m_cropGuide.Get(), nullptr, m_cropGuideSrv.GetAddressOf())))
        { m_cropGuide.Reset(); m_cropGuideSrv.Reset(); return; }
        m_cropGW = m_cropResGW; m_cropGH = m_cropResGH;
    }
    D3D11_MAPPED_SUBRESOURCE ms{};
    if (SUCCEEDED(m_ctx->Map(m_cropDepth.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms)))
    {
        for (int y = 0; y < m_cropResH; ++y)
            memcpy((uint8_t*)ms.pData + (size_t)y * ms.RowPitch, &m_cropOut[(size_t)y * m_cropResW], (size_t)m_cropResW * sizeof(float));
        m_ctx->Unmap(m_cropDepth.Get(), 0);
    }
    if (m_cropResGuide.size() >= (size_t)m_cropResGW * m_cropResGH * 4 &&
        SUCCEEDED(m_ctx->Map(m_cropGuide.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms)))
    {
        for (int y = 0; y < m_cropResGH; ++y)
            memcpy((uint8_t*)ms.pData + (size_t)y * ms.RowPitch, &m_cropResGuide[(size_t)y * m_cropResGW * 4], (size_t)m_cropResGW * 4);
        m_ctx->Unmap(m_cropGuide.Get(), 0);
    }
    m_cropShow = job->rect;
    m_cropShowTag = m_cropResTag;
    m_cropCorr = corr;
}

bool Renderer::EnsureLow(int w, int h, int gw, int gh)
{
    if (m_depthLow && w == m_lowW && h == m_lowH && gw == m_guideW && gh == m_guideH) return true;
    m_depthLow.Reset(); m_depthLowSrv.Reset(); m_guide.Reset(); m_guideSrv.Reset();
    if (FAILED(MakeTexture(m_dev.Get(), w, h, DXGI_FORMAT_R32_FLOAT, D3D11_BIND_SHADER_RESOURCE,
                           D3D11_USAGE_DYNAMIC, D3D11_CPU_ACCESS_WRITE, 0, m_depthLow.GetAddressOf())) ||
        FAILED(m_dev->CreateShaderResourceView(m_depthLow.Get(), nullptr, m_depthLowSrv.GetAddressOf())) ||
        FAILED(MakeTexture(m_dev.Get(), gw, gh, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_SHADER_RESOURCE,
                           D3D11_USAGE_DYNAMIC, D3D11_CPU_ACCESS_WRITE, 0, m_guide.GetAddressOf())) ||
        FAILED(m_dev->CreateShaderResourceView(m_guide.Get(), nullptr, m_guideSrv.GetAddressOf())))
    {
        m_depthLow.Reset();
        return false;
    }
    m_lowW = w; m_lowH = h; m_guideW = gw; m_guideH = gh;
    return true;
}

void Renderer::UploadDepth(const DepthResult& r, const Config& cfg)
{
    // Real-world depth: re-map the depth so its shift is the scene's true
    // depth (times roundness), rolled off softly into the strength slider's
    // range. The shader then works as always.
    const float* src = r.depth.data();
    m_realGain = 0.0f;
    m_lastFull = r.depth;   // before real-world depth: what the crop pass fits to
    m_lastFullW = r.w; m_lastFullH = r.h;
    m_lastFullTag = r.tag;
    m_lutOn = false;
    if (cfg.realDepth && m_metric && m_metric->Have() && cfg.strength > 0.0f && cfg.outputWidthMm > 0.0f)
    {
        const float conv = std::clamp(Convergence(cfg), 0.02f, 0.98f);
        const float rangeMm = 2.0f * cfg.strength * cfg.outputWidthMm;   // both eyes' shift across the whole 0..1 depth range
        // Never more than the slider's own (linear) depth: a steeper curve
        // around the screen depth snaps soft edges (ears, hair) to near or
        // far, which tears them off. So real-world depth only takes depth
        // away, from scenes that really are shallow.
        const float gain = std::min(1.0f, cfg.roundness * cfg.ipdMm / (rangeMm * (conv + m_metric->R())));
        m_realGain = gain;
        // A table (the depth is 0..1): fast, and the same curve for every pixel.
        float* lut = m_lut;
        m_lutOn = true;
        const float invCurve = cfg.depthCurve != 1.0f ? 1.0f / cfg.depthCurve : 1.0f;
        for (int i = 0; i <= 1024; ++i)
        {
            float d = i / 1024.0f;
            if (invCurve != 1.0f) d = std::pow(d, invCurve);   // back to the model's own (linear) depth
            lut[i] = RealDepthMap(d, gain, conv);
        }
        m_remap.resize(r.depth.size());
        for (size_t i = 0; i < r.depth.size(); ++i)
        {
            const float x = std::clamp(r.depth[i], 0.0f, 1.0f) * 1024.0f;
            const int k = std::min(1023, (int)x);
            const float f = x - (float)k;
            m_remap[i] = lut[k] + (lut[k + 1] - lut[k]) * f;
        }
        src = m_remap.data();
    }
    D3D11_MAPPED_SUBRESOURCE ms{};
    if (SUCCEEDED(m_ctx->Map(m_depthLow.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms)))
    {
        for (int y = 0; y < r.h; ++y)
            memcpy((uint8_t*)ms.pData + (size_t)y * ms.RowPitch, &src[(size_t)y * r.w], (size_t)r.w * sizeof(float));
        m_ctx->Unmap(m_depthLow.Get(), 0);
    }
    if (SUCCEEDED(m_ctx->Map(m_guide.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms)))
    {
        for (int y = 0; y < r.gh; ++y)
            memcpy((uint8_t*)ms.pData + (size_t)y * ms.RowPitch, &r.guide[(size_t)y * r.gw * 4], (size_t)r.gw * 4);
        m_ctx->Unmap(m_guide.Get(), 0);
    }
}

void Renderer::SetParams(float lowTexelX, float lowTexelY, float guideTexelX, float guideTexelY,
                         float eyeSign, const Config& cfg, bool showDepth)
{
    D3D11_MAPPED_SUBRESOURCE ms{};
    if (FAILED(m_ctx->Map(m_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return;
    Params p{};
    p.lowTexel[0] = lowTexelX;   p.lowTexel[1] = lowTexelY;
    p.guideTexel[0] = guideTexelX; p.guideTexel[1] = guideTexelY;
    p.eyeSign = eyeSign;
    p.strength = cfg.strength;
    p.convergence = Convergence(cfg);
    p.edgeSigma = cfg.edgeSigma;
    // Search steps: about one per 1.5 pixels of the largest possible shift
    // (the refinement after the hit gets sub-pixel accuracy), up to the setting.
    // The eye being drawn may carry more than half of the shift (dominant
    // eye): its search gets proportionally more steps, up to that many times the setting.
    const float share = std::max(m_eyeScale, 1.0f);
    const float shiftPx = cfg.strength * (1.0f + cfg.gunPop + std::max(cfg.hudDepth, 0.0f)) * share * (float)m_eyeW;
    p.steps = std::clamp((int)std::ceil(shiftPx / 1.5f), 8, std::max(8, (int)std::lround(cfg.steps * share)));
    p.showDepth = showDepth ? 1 : 0;
    p.hasDepth = (m_haveDepth || m_gameLive) ? 1.0f : 0.0f;
    p.gameScale = cfg.gameDepthScale;
    p.depthCurve = cfg.depthCurve;
    p.gameSmooth = m_havePrevGame ? cfg.gameDepthSmoothing : 0.0f;
    p.gunPop = m_gameLive ? cfg.gunPop : 0.0f;
    p.gunRange = cfg.gunRange;
    p.nearPop = m_gameLive ? 0.0f : cfg.gunPop;
    p.nearRange = cfg.nearRange;
    p.flatTop = m_gameLive ? 0.0f : cfg.flatTop;
    p.flatBottom = m_gameLive ? 0.0f : cfg.flatBottom;
    p.eyeScale = m_eyeScale;
    p.edgeFade = cfg.edgeFade;
    p.hudDepth = cfg.hudDepth;
    p.ghost = cfg.ghostReduce;
    p.sbsTab = cfg.sbsTab ? 1.0f : 0.0f;
    p.gapFill = cfg.gapFill;
    p.sharpen = cfg.shiftSharpen;
    p.sharpLuma = cfg.sharpenLuma ? 1.0f : 0.0f;
    p.viewX0 = m_viewX0;
    p.viewW = m_viewW;
    p.viewH = m_viewH;
    {
        // Analogue filter. Signal: brightness blur, colour blur, ringing, colour offset, ghost, saturation
        // (in samples of a 720-wide picture). Standard: how much detail brightness keeps, and the lines.
        static const float kSig[6][6] = {
            { 0.35f, 0.35f, 0.00f, 0.0f, 0.00f, 1.00f },   // RGB
            { 0.45f, 0.90f, 0.10f, 0.0f, 0.00f, 1.00f },   // component
            { 0.55f, 2.00f, 0.20f, 0.2f, 0.00f, 1.00f },   // S-Video
            { 0.70f, 2.30f, 0.35f, 0.4f, 0.00f, 0.95f },   // composite
            { 1.00f, 3.00f, 0.45f, 0.6f, 0.07f, 0.90f },   // RF
            { 1.60f, 5.00f, 0.25f, 1.0f, 0.00f, 0.85f } }; // VHS
        static const float kStdLuma[3] = { 1.2f, 1.0f, 0.85f };   // NTSC 4.2 MHz, PAL 5 MHz, SECAM 6 MHz
        static const float kScan[4][2] = { { 0.0f, 0.3f }, { 0.30f, 0.36f }, { 0.50f, 0.30f }, { 0.75f, 0.22f } };
        const int sg = std::clamp(cfg.analogSignal, 0, 5), sd = std::clamp(cfg.analogStandard, 0, 2), sc = std::clamp(cfg.analogScanlines, 0, 3);
        p.anaAmount = cfg.analogAmount;
        p.anaStd = (float)sd;
        p.anaLines = sd == 0 ? 480.0f : 576.0f;
        p.lumaSig = kSig[sg][0] * kStdLuma[sd];
        p.chromaSig = kSig[sg][1];
        p.ringing = kSig[sg][2];
        p.chromaOff = kSig[sg][3];
        p.rfGhost = kSig[sg][4];
        p.sat = kSig[sg][5];
        p.scanDepth = kScan[sc][0];
        p.scanWidth = kScan[sc][1];
    }
    {
        // TV picture settings.
        static const float kTemp[4][3] = { { 0.92f, 0.98f, 1.10f }, { 1.0f, 1.0f, 1.0f }, { 1.05f, 1.0f, 0.90f }, { 1.08f, 0.98f, 0.80f } };
        p.picBright = cfg.picBrightness * 0.002f;
        p.picContrast = cfg.picContrast * 0.01f;
        p.picColour = 1.0f + cfg.picColour / 50.0f;
        p.picTint = cfg.picTint * (0.6f / 50.0f);   // up to about 34 degrees either way
        p.picSharp = cfg.picSharpness / 50.0f;
        p.picGamma = 1.0f + cfg.picGamma * 0.06f;
        p.picBlack = cfg.picBlack * 0.3f;
        p.picNr = (float)cfg.picNr;
        const int t = std::clamp(cfg.picTemp, 0, 3);
        p.tempR = kTemp[t][0]; p.tempG = kTemp[t][1]; p.tempB = kTemp[t][2];
        p.picDemo = cfg.picDemo ? 1.0f : 0.0f;
    }
    // In the depth model's pixels: a 518-wide model needs about twice the
    // growth (in output pixels) of a 1024-wide one, its edges being that much coarser.
    p.edgeGrow = m_guideW > 0 ? std::min(8.0f, std::round(cfg.edgeGrow * (float)m_fullW / (float)m_guideW)) : 0.0f;
    p.aiGap = m_paramAiGap;
    p.cropOn = m_paramCropOn;
    p.softOn = m_paramSoftOn;
    p.cropRect[0] = m_cropShow.x; p.cropRect[1] = m_cropShow.y; p.cropRect[2] = m_cropShow.w; p.cropRect[3] = m_cropShow.h;
    p.edgeSmooth = m_guideH > 0 ? std::min(8.0f, cfg.edgeSmooth * (float)m_fullH / (float)m_guideH) : 0.0f;
    {
        const auto rects = cfg.FlatRectList();
        p.rectCount = (int)std::min<size_t>(rects.size(), 8);
        for (int k = 0; k < p.rectCount; ++k)
        {
            p.flatRects[k][0] = rects[k].x; p.flatRects[k][1] = rects[k].y;
            p.flatRects[k][2] = rects[k].w; p.flatRects[k][3] = rects[k].h;
        }
    }
    memcpy(ms.pData, &p, sizeof(p));
    m_ctx->Unmap(m_cb.Get(), 0);
}

void Renderer::Draw(ID3D11RenderTargetView* rtv, float x, float y, float w, float h,
                    ID3D11PixelShader* ps, ID3D11ShaderResourceView* const* srvs, UINT count)
{
    ID3D11ShaderResourceView* none[16] = {};
    m_ctx->PSSetShaderResources(0, 16, none);   // nothing bound for reading may be drawn into
    ID3D11RenderTargetView* rtvs[2] = { rtv, m_secondRtv };
    m_ctx->OMSetRenderTargets(m_secondRtv ? 2 : 1, rtvs, nullptr);
    D3D11_VIEWPORT vp{ x, y, w, h, 0.0f, 1.0f };
    m_ctx->RSSetViewports(1, &vp);
    m_ctx->IASetInputLayout(nullptr);
    m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    m_ctx->VSSetShader(m_vs.Get(), nullptr, 0);
    m_ctx->PSSetShader(ps, nullptr, 0);
    m_ctx->PSSetConstantBuffers(0, 1, m_cb.GetAddressOf());
    ID3D11SamplerState* samplers[2] = { m_linear.Get(), m_point.Get() };
    m_ctx->PSSetSamplers(0, 2, samplers);
    m_ctx->PSSetShaderResources(0, count, srvs);
    m_ctx->Draw(3, 0);
}

namespace
{
    // Bench: a depth map stretched to another size (bilinear).
    void ResampleDepth(const std::vector<float>& s, UINT sw, UINT sh, std::vector<float>& d, UINT dw, UINT dh)
    {
        d.resize((size_t)dw * dh);
        for (UINT y = 0; y < dh; ++y)
        {
            const float fy = std::clamp((y + 0.5f) * sh / dh - 0.5f, 0.0f, (float)sh - 1.0f);
            const UINT y0 = (UINT)fy, y1 = std::min(y0 + 1, sh - 1);
            const float ty = fy - y0;
            for (UINT x = 0; x < dw; ++x)
            {
                const float fx = std::clamp((x + 0.5f) * sw / dw - 0.5f, 0.0f, (float)sw - 1.0f);
                const UINT x0 = (UINT)fx, x1 = std::min(x0 + 1, sw - 1);
                const float tx = fx - x0;
                const float a = s[(size_t)y0 * sw + x0] * (1 - tx) + s[(size_t)y0 * sw + x1] * tx;
                const float b = s[(size_t)y1 * sw + x0] * (1 - tx) + s[(size_t)y1 * sw + x1] * tx;
                d[(size_t)y * dw + x] = a * (1 - ty) + b * ty;
            }
        }
    }
    uint16_t ToHalf(float f)
    {
        uint32_t x; memcpy(&x, &f, 4);
        const uint32_t e = (x >> 23) & 0xFF;
        if (e < 103) return 0;
        if (e > 142) return (uint16_t)(((x >> 16) & 0x8000) | 0x7BFF);
        return (uint16_t)(((x >> 16) & 0x8000) | ((e - 112) << 10) | ((x >> 13) & 0x3FF));
    }
}

bool Renderer::ProcessFrame(ID3D11Texture2D* frame, UINT cropX, UINT cropY, UINT cw, UINT ch, DepthEngine& depth,
                            const Config& cfg, bool showDepth, ID3D11ShaderResourceView* gameDepth, bool sbsInput)
{
    m_gameLive = gameDepth != nullptr && m_psGame;
    if (!m_gameLive) m_havePrevGame = false;
    if (!m_vs || !EnsureSource(cw, ch)) return false;

    m_gt.Begin(m_ctx.Get());
    D3D11_BOX box{ cropX, cropY, 0, cropX + cw, cropY + ch, 1 };
    m_ctx->CopySubresourceRegion(m_src.Get(), 0, 0, 0, 0, frame, 0, &box);
    const long long cur = m_srcNo++;
    YieldToWeave();

    // On the Odyssey's lens each eye only ever sees half of the screen's
    // columns, so with the built-in weave each eye is made half as wide: the
    // same sharpness on screen for half the work.
    // (Side-by-side input already has each eye at half the width; top-and-bottom at half the height.)
    const bool tabInput = sbsInput && cfg.sbsTab;
    // 2D mode: one full-width picture (the lens is in 2D, so every column counts).
    const float eyeScaleX = cfg.renderScale * (((cfg.halfWidthEyes && !cfg.mode2d) || (sbsInput && !tabInput)) ? 0.5f : 1.0f);
    const UINT eyeW = std::max(64u, (UINT)std::lround(cw * eyeScaleX));
    const UINT eyeH = std::max(64u, (UINT)std::lround(ch * cfg.renderScale * (tabInput ? 0.5f : 1.0f)));
    if (!EnsureOutput(eyeW, eyeH)) return false;

    if ((sbsInput && m_psCopySbs) || (cfg.mode2d && m_psCopy2d))
    {
        // Real stereo from the game: each half straight to its eye. 2D mode: the
        // picture as it is in both halves (the left eye's half is what's shown),
        // or a side-by-side game's left eye. No depth model at all.
        for (int eye = 0; eye < 2; ++eye)
        {
            float sign = eye == 0 ? 1.0f : -1.0f;
            if (cfg.swapEyes) sign = -sign;
            if (cfg.mode2d) sign = 1.0f;
            SetParams(0, 0, 0, 0, sign, cfg, false);
            ID3D11ShaderResourceView* srvs[1] = { m_srcSrgb.Get() };
            Draw(m_outRtv.Get(), (float)(eye * eyeW), 0, (float)eyeW, (float)eyeH,
                 sbsInput ? m_psCopySbs.Get() : m_psCopy2d.Get(), srvs, 1);
        }
        // The TV's own processing, as on the 3D path: the analogue signal, then the picture settings.
        if (cfg.analogFilter && cfg.analogAmount > 0.0f && !showDepth) RunPost(cfg, eyeW, eyeH, m_psPal.Get());
        if (!cfg.PicNeutral() && !showDepth) RunPost(cfg, eyeW, eyeH, m_psPicture.Get());
        ID3D11ShaderResourceView* none[3] = {};
        m_ctx->PSSetShaderResources(0, 3, none);
        ID3D11RenderTargetView* noRtv = nullptr;
        m_ctx->OMSetRenderTargets(1, &noRtv, nullptr);
        m_outFresh = false;
        m_gt.Mark(m_ctx.Get(), GT_EYES);
        m_gt.End(m_ctx.Get());
        m_ctx->Flush();
        return true;
    }

    int mw = 0, mh = 0;
    if (!depth.FixedSize(mw, mh))
    {
        if (cfg.squareSize > 0) mw = mh = cfg.squareSize;   // squeezed square: the depth is stretched back by UV
        else ModelSize(cw, ch, cfg.depthWidth, mw, mh);
    }
    if (!m_gameLive && !EnsureSmall(mw, mh)) return false;
    // Close-up depth: a second run of the depth model on a crop around the subject.
    const bool cropWanted = cfg.cropPass && m_cropEng && m_cropEng->Ready() && !m_gameLive && !m_testScene && EnsureCropSmall(mw, mh);
    if (!cropWanted) { m_cropWeight = 0.0f; m_cropResWaiting = false; }
    const bool softWanted = cfg.softEdges && m_matteEng && m_matteEng->Ready() && !m_gameLive && !m_testScene;
    if (!softWanted) m_softWeight = 0.0f;

    // 1. Feed the depth model every frame: shrink this frame into the ring, then
    //    hand over the newest earlier copy the GPU has finished. The engine
    //    queues it if still busy, replacing any older one that hasn't started,
    //    so it always works on the freshest picture and never sits idle.
    LARGE_INTEGER now, freq;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    if (m_gameLive)
    {
        // The game's own depth: exact, so the AI model gets a rest.
        if (m_depthPrev && m_havePrevGame) m_ctx->CopyResource(m_depthPrev.Get(), m_depthFull.Get());
        SetParams(0, 0, 0, 0, 0, cfg, showDepth);
        ID3D11ShaderResourceView* srvs[3] = { nullptr, gameDepth, m_depthPrevSrv.Get() };
        Draw(m_depthFullRtv.Get(), 0, 0, (float)m_fullW, (float)m_fullH, m_psGame.Get(), srvs, 3);
        m_havePrevGame = m_depthPrev != nullptr;
    }
    else if (depth.Ready() && cfg.depthMaxRate > 0)
    {
        // Capped: shrink and copy a frame when one is due, read it back on a
        // later frame, then wait. The GPU time saved goes to the game.
        const double since = (double)(now.QuadPart - m_lastFeed.QuadPart) / (double)freq.QuadPart;
        if (m_pendingSlot >= 0)
        {
            D3D11_MAPPED_SUBRESOURCE ms{};
            const HRESULT hr = m_ctx->Map(m_staging[m_pendingSlot].Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &ms);
            if (SUCCEEDED(hr))
            {
                const bool cal = m_metric && cfg.realDepth && m_metric->Due();
                depth.Submit(static_cast<const uint8_t*>(ms.pData), ms.RowPitch, mw, mh, m_pendingSrc, cal);
                if (cal) m_metric->Submit(static_cast<const uint8_t*>(ms.pData), ms.RowPitch, mw, mh, m_pendingSrc);
                if (softWanted) SubmitMatte(static_cast<const uint8_t*>(ms.pData), ms.RowPitch, mw, mh, m_pendingSrc, cfg);
                m_ctx->Unmap(m_staging[m_pendingSlot].Get(), 0);
                if (cropWanted && m_cropSlotFrame[0] == m_pendingSrc) SubmitCrop(0, mw, mh, m_pendingSrc, cfg);
                m_pendingSlot = -1;
            }
            else if (hr != DXGI_ERROR_WAS_STILL_DRAWING)
                m_pendingSlot = -1;
        }
        else if (since >= 1.0 / cfg.depthMaxRate && !depth.Busy())
        {
            SetParams(0, 0, 1.0f / mw, 1.0f / mh, 0, cfg, false);
            ID3D11ShaderResourceView* srvs[1] = { m_srcUnorm.Get() };
            Draw(m_smallRtv.Get(), 0, 0, (float)mw, (float)mh, m_psDown.Get(), srvs, 1);
            m_ctx->CopyResource(m_staging[0].Get(), m_small.Get());
            m_pendingSlot = 0;
            m_pendingSrc = cur;
            if (cropWanted) { StageCrop(0, mw, mh, cfg); m_cropSlotFrame[0] = cur; }
            m_lastFeed = now;
        }
    }
    else if (depth.Ready())
    {
        m_pendingSlot = -1;
        const int slot = (int)(m_frameNo % kRing);
        SetParams(0, 0, 1.0f / mw, 1.0f / mh, 0, cfg, false);
        ID3D11ShaderResourceView* srvs[1] = { m_srcUnorm.Get() };
        Draw(m_smallRtv.Get(), 0, 0, (float)mw, (float)mh, m_psDown.Get(), srvs, 1);
        m_ctx->CopyResource(m_staging[slot].Get(), m_small.Get());
        m_slotFrame[slot] = m_frameNo;
        m_slotSrc[slot] = cur;
        if (cropWanted) { StageCrop(slot, mw, mh, cfg); m_cropSlotFrame[slot] = m_frameNo; }

        for (int age = 1; age < kRing; ++age)   // newest first
        {
            if (m_frameNo < age) break;
            const int s = (int)((m_frameNo - age) % kRing);
            if (m_slotFrame[s] != m_frameNo - age) continue;   // empty, or already handed over
            D3D11_MAPPED_SUBRESOURCE ms{};
            const HRESULT hr = m_ctx->Map(m_staging[s].Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &ms);
            if (hr == DXGI_ERROR_WAS_STILL_DRAWING) continue;
            if (SUCCEEDED(hr))
            {
                const bool cal = m_metric && cfg.realDepth && m_metric->Due();
                depth.Submit(static_cast<const uint8_t*>(ms.pData), ms.RowPitch, mw, mh, m_slotSrc[s], cal);
                if (cal) m_metric->Submit(static_cast<const uint8_t*>(ms.pData), ms.RowPitch, mw, mh, m_slotSrc[s]);
                if (softWanted) SubmitMatte(static_cast<const uint8_t*>(ms.pData), ms.RowPitch, mw, mh, m_slotSrc[s], cfg);
                m_ctx->Unmap(m_staging[s].Get(), 0);
                if (cropWanted && m_cropSlotFrame[s] == m_slotFrame[s]) SubmitCrop(s, mw, mh, m_slotSrc[s], cfg);
            }
            for (int k = age; k < kRing; ++k)   // this one and anything older are done with
            {
                if (m_frameNo < k) break;
                const int o = (int)((m_frameNo - k) % kRing);
                if (m_slotFrame[o] == m_frameNo - k) m_slotFrame[o] = -1;
            }
            break;
        }
        ++m_frameNo;
    }

    // The depth model stopped working: show the picture flat instead of
    // freezing the last depth map over a scene it no longer matches.
    if (depth.Failed() && !m_gameLive) m_haveDepth = false;

    m_gt.Mark(m_ctx.Get(), GT_SHRINK);
    YieldToWeave();

    // 2. A new depth map?
    DepthResult r;
    if (!m_gameLive && depth.Take(r) && r.w > 0 && r.h > 0 && r.gw > 0 && r.gh > 0)
    {
        if (m_metric) m_metric->MainResult(r);
        if (!m_inj.empty()) ResampleDepth(m_inj, m_injW, m_injH, r.depth, (UINT)r.w, (UINT)r.h);   // bench: the saved depth
        if (EnsureLow(r.w, r.h, r.gw, r.gh))
        {
            AutoConvFromDepth(r, cfg);
            UploadDepth(r, cfg);
            m_haveDepth = true;
            if (cropWanted)
            {
                // Where the crop goes next: glides after the subject, jumps at a scene cut.
                const CropRect t = ChooseCrop(m_lastFull.data(), m_lastFullW, m_lastFullH, cfg.cropSize);
                m_cropTarget = (!m_cropTargetSet || r.cut) ? t : GlideCrop(m_cropTarget, t, 0.08f);
                m_cropTargetSet = true;
                ComposeCrop();
            }

        }
    }

    // 2b. Close-up depth: a finished crop?
    if (cropWanted)
    {
        DepthResult cr;
        if (m_cropEng->Take(cr) && cr.w > 0 && cr.h > 0)
        {
            m_cropResDepth.swap(cr.depth);
            m_cropResGuide.swap(cr.guide);
            m_cropResW = cr.w; m_cropResH = cr.h; m_cropResGW = cr.gw; m_cropResGH = cr.gh;
            m_cropResTag = cr.tag;
            m_cropResWaiting = true;
            ComposeCrop();
        }
        // In use while the crop on screen is from (nearly) the main map's frame;
        // faded in and out over a few frames.
        const float target = (m_cropDepthSrv && m_cropGuideSrv && m_cropShowTag >= m_lastFullTag - 2 && m_cropShowTag <= m_lastFullTag) ? 1.0f : 0.0f;
        m_cropWeight += std::clamp(target - m_cropWeight, -0.15f, 0.15f);
    }
    // Soft hair edges: a new matte?
    if (softWanted)
    {
        DepthResult ar;
        if (m_matteEng->Take(ar) && ar.w > 0 && ar.h > 0)
        {
            if (ar.w != m_alphaW || ar.h != m_alphaH || !m_alphaLow)
            {
                m_alphaLow.Reset(); m_alphaLowSrv.Reset(); m_alphaWarp.Reset(); m_alphaWarpSrv.Reset(); m_alphaWarpRtv.Reset();
                m_bgLow.Reset(); m_bgLowSrv.Reset(); m_bgLowRtv.Reset();
                m_haveAlpha = false;
                const bool ok =
                    SUCCEEDED(MakeTexture(m_dev.Get(), ar.w, ar.h, DXGI_FORMAT_R32_FLOAT, D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DYNAMIC,
                                          D3D11_CPU_ACCESS_WRITE, 0, m_alphaLow.GetAddressOf())) &&
                    SUCCEEDED(m_dev->CreateShaderResourceView(m_alphaLow.Get(), nullptr, m_alphaLowSrv.GetAddressOf())) &&
                    SUCCEEDED(MakeTexture(m_dev.Get(), ar.w, ar.h, DXGI_FORMAT_R16_FLOAT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE,
                                          D3D11_USAGE_DEFAULT, 0, 0, m_alphaWarp.GetAddressOf())) &&
                    SUCCEEDED(m_dev->CreateRenderTargetView(m_alphaWarp.Get(), nullptr, m_alphaWarpRtv.GetAddressOf())) &&
                    SUCCEEDED(m_dev->CreateShaderResourceView(m_alphaWarp.Get(), nullptr, m_alphaWarpSrv.GetAddressOf())) &&
                    SUCCEEDED(MakeTexture(m_dev.Get(), ar.w, ar.h, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE,
                                          D3D11_USAGE_DEFAULT, 0, 0, m_bgLow.GetAddressOf())) &&
                    SUCCEEDED(m_dev->CreateRenderTargetView(m_bgLow.Get(), nullptr, m_bgLowRtv.GetAddressOf())) &&
                    SUCCEEDED(m_dev->CreateShaderResourceView(m_bgLow.Get(), nullptr, m_bgLowSrv.GetAddressOf()));
                if (ok) { m_alphaW = ar.w; m_alphaH = ar.h; }
                else { m_alphaLow.Reset(); m_alphaW = m_alphaH = 0; }
            }
            D3D11_MAPPED_SUBRESOURCE ms{};
            if (m_alphaLow && SUCCEEDED(m_ctx->Map(m_alphaLow.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms)))
            {
                for (int y = 0; y < ar.h; ++y)
                {
                    float* dst = (float*)((uint8_t*)ms.pData + (size_t)y * ms.RowPitch);
                    const float* src = &ar.depth[(size_t)y * ar.w];
                    for (int x = 0; x < ar.w; ++x) dst[x] = std::clamp(src[x], 0.0f, 1.0f);
                }
                m_ctx->Unmap(m_alphaLow.Get(), 0);
                m_alphaTag = ar.tag;
                m_haveAlpha = true;
            }
        }
        // In use while the matte is from (nearly) the depth map's frame; faded in and out.
        // (Up to 6 picture frames apart: the matte comes every few depth maps, and in
        // between it's moved with the picture like the depth.)
        // (The bench shows one still picture: any matte of it fits.)
        const float target = (m_haveAlpha && (m_noShare || (m_alphaTag >= m_lastFullTag - 6 && m_alphaTag <= m_lastFullTag + 1))) ? 1.0f : 0.0f;
        m_softWeight += std::clamp(target - m_softWeight, -0.15f, 0.15f);
    }

    // 2c. Motion compensation: move the depth (made from an earlier frame) to
    // where things are in the picture now. Each 16 x 16 block of the small
    // picture is matched against the depth's own picture, and the depth
    // follows; where nothing matches well it stays put.
    ID3D11ShaderResourceView* upDepth = m_depthLowSrv.Get();
    ID3D11ShaderResourceView* upGuide = m_guideSrv.Get();
    m_mcActive = false;
    // The current picture, as small as the depth's: for motion compensation
    // and the background memory.
    const bool curReady = (cfg.motionComp || cfg.steadyEdges) && m_haveDepth && !m_gameLive && m_psMotion && m_depthLowSrv &&
                          m_guideSrv && m_guideW == mw && m_guideH == mh && EnsureMotion(mw, mh, m_lowW, m_lowH);
    if (curReady)
    {
        SetParams(0, 0, 1.0f / mw, 1.0f / mh, 0, cfg, false);
        ID3D11ShaderResourceView* s1[1] = { m_srcUnorm.Get() };
        Draw(m_curRtv.Get(), 0, 0, (float)mw, (float)mh, m_psDown.Get(), s1, 1);
    }
    else m_havePrevCur = false;
    if (curReady && cfg.motionComp && m_psWarp)
    {
        const int bw = (mw + 15) / 16, bh = (mh + 15) / 16;
        SetParams(1.0f / m_lowW, 1.0f / m_lowH, 1.0f / mw, 1.0f / mh, 0, cfg, false);
        ID3D11ShaderResourceView* s2[4] = { nullptr, nullptr, m_guideSrv.Get(), m_curSrv.Get() };
        Draw(m_motionRtv.Get(), 0, 0, (float)bw, (float)bh, m_psMotion.Get(), s2, 4);
        ID3D11ShaderResourceView* s3[5] = { nullptr, m_depthLowSrv.Get(), m_guideSrv.Get(), m_curSrv.Get(), m_motionSrv.Get() };
        Draw(m_depthWarpRtv.Get(), 0, 0, (float)m_lowW, (float)m_lowH, m_psWarp.Get(), s3, 5);
        upDepth = m_depthWarpSrv.Get();
        upGuide = m_curSrv.Get();   // the depth now belongs to this picture
        m_mcActive = true;
    }

    m_gt.Mark(m_ctx.Get(), GT_DEPTHIN);
    YieldToWeave();

    // 3. Refine the depth to the picture's edges (half the eye's resolution).
    if (m_haveDepth && !m_gameLive)
    {
        const bool useCrop = m_cropWeight > 0.01f && m_cropDepthSrv && m_cropGuideSrv;
        m_paramCropOn = useCrop ? m_cropWeight + (m_mcActive ? 2.0f : 0.0f) : 0.0f;
        SetParams(1.0f / m_lowW, 1.0f / m_lowH, 1.0f / m_guideW, 1.0f / m_guideH, 0, cfg, showDepth);
        m_paramCropOn = 0.0f;
        ID3D11ShaderResourceView* srvs[11] = { m_srcUnorm.Get(), upDepth, upGuide,
                                               m_mcActive ? m_curSrv.Get() : nullptr, m_mcActive ? m_motionSrv.Get() : nullptr,
                                               nullptr, nullptr, nullptr,
                                               m_cropDepthSrv.Get(), m_cropGuideSrv.Get(), m_mcActive ? m_guideSrv.Get() : nullptr };
        Draw(m_depthFullRtv.Get(), 0, 0, (float)m_fullW, (float)m_fullH, m_psUp.Get(), srvs, useCrop ? 11 : 3);
        if (!m_inj.empty())
        {
            // Bench: the saved depth (made after this pass) instead.
            std::vector<float> f;
            ResampleDepth(m_inj, m_injW, m_injH, f, m_fullW, m_fullH);
            std::vector<uint16_t> hv(f.size());
            for (size_t i = 0; i < f.size(); ++i) hv[i] = ToHalf(f[i]);
            m_ctx->UpdateSubresource(m_depthFull.Get(), 0, nullptr, hv.data(), m_fullW * 2, 0);
        }
    }

    m_gt.Mark(m_ctx.Get(), GT_UPSAMPLE);
    YieldToWeave();

    // 3b. AI depth: grow near edges a couple of pixels sideways. The model's
    // edges sit a pixel or two inside the picture's (and are soft), so an
    // object's outermost pixels counted as background and stayed behind when
    // it shifted: a thin copy of its outline on the far side of the gap.
    // Before that, smooth it up and down a little (edge_smooth): the model's
    // coarse rows leave small row-to-row wobbles in outlines, which the
    // shifted eye shows as jagged, scalloped edges.
    ID3D11ShaderResourceView* stereoDepth = m_depthFullSrv.Get();
    if (m_haveDepth && !m_gameLive && cfg.edgeSmooth > 0.0f && m_psSmoothV && m_depthTmpRtv)
    {
        SetParams(0, 0, 0, 0, 0, cfg, showDepth);
        ID3D11ShaderResourceView* srvs[2] = { nullptr, m_depthFullSrv.Get() };
        Draw(m_depthTmpRtv.Get(), 0, 0, (float)m_fullW, (float)m_fullH, m_psSmoothV.Get(), srvs, 2);
        stereoDepth = m_depthTmpSrv.Get();
    }
    if (m_haveDepth && !m_gameLive && cfg.edgeGrow > 0.0f && m_psGrow && m_depthGrowRtv)
    {
        SetParams(0, 0, 0, 0, 0, cfg, showDepth);
        ID3D11ShaderResourceView* srvs[2] = { m_srcSrgb.Get(), stereoDepth };   // the picture: colour-aware growth up and down
        Draw(m_depthGrowRtv.Get(), 0, 0, (float)m_fullW, (float)m_fullH, m_psGrow.Get(), srvs, 2);
        stereoDepth = m_depthGrowSrv.Get();
    }

    m_gt.Mark(m_ctx.Get(), GT_EDGES);
    YieldToWeave();

    // 3c. The picture's motion since the last frame (for steadier edges): blocks of this picture against the last one, and
    // the camera's overall motion and scene cuts from them.
    const bool wantSteady = cfg.steadyEdges && m_haveDepth && !m_gameLive && !showDepth && m_psSteady;
    bool haveMotion2 = false;
    if (curReady && wantSteady && m_psGlobal)
    {
        const int bw = (mw + 15) / 16, bh = (mh + 15) / 16;
        if (m_havePrevCur)
        {
            SetParams(0, 0, 1.0f / mw, 1.0f / mh, 0, cfg, false);
            ID3D11ShaderResourceView* a[4] = { nullptr, nullptr, m_prevCurSrv.Get(), m_curSrv.Get() };
            Draw(m_motion2Rtv.Get(), 0, 0, (float)bw, (float)bh, m_psMotion.Get(), a, 4);
            ID3D11ShaderResourceView* b[5] = { nullptr, nullptr, m_prevCurSrv.Get(), m_curSrv.Get(), m_motion2Srv.Get() };
            Draw(m_globalRtv.Get(), 0, 0, 1.0f, 1.0f, m_psGlobal.Get(), b, 5);
            haveMotion2 = true;
        }
        else
        {
            const float startOver[4] = { 0.0f, 0.0f, 1.0f, 0.0f };   // no last frame: start afresh
            m_ctx->ClearRenderTargetView(m_globalRtv.Get(), startOver);
        }
    }

    // 3d. Steadier edges (see the shader): small frame-to-frame wobbles of the
    // depth are smoothed out where the picture hasn't changed.
    m_steadyActive = false;
    if (wantSteady && curReady && EnsureSteady())
    {
        const int rd = m_steadyIdx, wr = 1 - m_steadyIdx;
        SetParams(0, 0, 1.0f / mw, 1.0f / mh, 0, cfg, false);
        // No last frame yet (or no motion): last frame's depth is this one's.
        ID3D11ShaderResourceView* prev = (m_haveSteady && haveMotion2) ? m_steadySrv[rd].Get() : stereoDepth;
        ID3D11ShaderResourceView* srvs[13] = { nullptr, stereoDepth, nullptr, m_curSrv.Get(), m_motion2Srv.Get(),
                                               nullptr, nullptr, m_globalSrv.Get(), nullptr, nullptr, nullptr,
                                               prev, m_prevCurSrv.Get() };
        Draw(m_steadyRtv[wr].Get(), 0, 0, (float)m_fullW, (float)m_fullH, m_psSteady.Get(), srvs, 13);
        m_steadyIdx = wr;
        m_haveSteady = true;
        m_steadyActive = true;
        stereoDepth = m_steadySrv[wr].Get();
    }
    else m_haveSteady = false;

    if (curReady)
    {
        m_ctx->CopyResource(m_prevCur.Get(), m_cur.Get());
        m_havePrevCur = true;
    }

    // 3e. Soft hair edges: the matte moved with the picture like the depth
    // (motion compensation), and the background colour around people's edges.
    m_softFrame = false;
    m_alphaUse = nullptr;
    if (softWanted && m_softWeight > 0.01f && m_haveAlpha && m_haveDepth && !showDepth && m_psSoftDepth && m_psMatteBg && EnsureSoftFull())
    {
        m_alphaUse = m_alphaLowSrv.Get();
        if (m_mcActive)
        {
            SetParams(1.0f / m_lowW, 1.0f / m_lowH, 1.0f / mw, 1.0f / mh, 0, cfg, false);
            ID3D11ShaderResourceView* w[5] = { nullptr, m_alphaLowSrv.Get(), m_guideSrv.Get(), m_curSrv.Get(), m_motionSrv.Get() };
            Draw(m_alphaWarpRtv.Get(), 0, 0, (float)m_alphaW, (float)m_alphaH, m_psWarp.Get(), w, 5);
            m_alphaUse = m_alphaWarpSrv.Get();
        }
        SetParams(0, 0, 0, 0, 0, cfg, false);
        ID3D11ShaderResourceView* b[14] = { m_srcSrgb.Get(), nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                                            nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, m_alphaUse };
        Draw(m_bgLowRtv.Get(), 0, 0, (float)m_alphaW, (float)m_alphaH, m_psMatteBg.Get(), b, 14);
        // Thin parts of people (fingers) keep the person's depth (see the shader).
        m_paramSoftOn = m_softWeight;
        SetParams(0, 0, 0, 0, 0, cfg, false);
        m_paramSoftOn = 0.0f;
        ID3D11ShaderResourceView* t[14] = { m_srcSrgb.Get(), stereoDepth, nullptr, nullptr, nullptr, nullptr, nullptr,
                                            nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, m_alphaUse };
        Draw(m_thinRtv.Get(), 0, 0, (float)m_fullW, (float)m_fullH, m_psThinFill.Get(), t, 14);
        stereoDepth = m_thinSrv.Get();
        m_softFrame = true;
    }

    m_gt.Mark(m_ctx.Get(), GT_STEADY);
    YieldToWeave();
    AutoConvStep(cfg);   // the screen depth for this frame's eyes

    // 4. Both eyes, side by side.
    m_aiGapOn = cfg.aiGapFill && m_gapReady && !showDepth && !m_previewShifted && EnsureGapNet(eyeW, eyeH);
    m_gapEye[0] = m_gapEye[1] = false;
    DrawEyes(cfg, showDepth, stereoDepth, eyeW, eyeH);
    if (m_aiGapOn) RunGapNet(eyeW, eyeH);
    m_aiGapOn = false;
    // Like a TV: the analogue signal first, then the TV's own picture settings.
    if (cfg.analogFilter && cfg.analogAmount > 0.0f && !showDepth && !m_previewShifted) RunPost(cfg, eyeW, eyeH, m_psPal.Get());
    if (!cfg.PicNeutral() && !showDepth && !m_previewShifted) RunPost(cfg, eyeW, eyeH, m_psPicture.Get());
    m_outFresh = false;
    m_gt.Mark(m_ctx.Get(), GT_EYES);
    m_gt.End(m_ctx.Get());

    ID3D11ShaderResourceView* none[8] = {};
    m_ctx->PSSetShaderResources(0, 8, none);
    ID3D11RenderTargetView* noRtv = nullptr;
    m_ctx->OMSetRenderTargets(1, &noRtv, nullptr);
    m_ctx->Flush();   // let the receiver see the finished picture as soon as possible
    return true;
}

// ---------------------------------------------------------------------------
// Saving a frame and the test pattern.

namespace
{
    // A picture to PNG through Windows' own image library.
    bool WritePng(const std::wstring& path, UINT w, UINT h, UINT stride, const BYTE* data, const GUID& format, std::string& error)
    {
        Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
        Microsoft::WRL::ComPtr<IWICStream> stream;
        Microsoft::WRL::ComPtr<IWICBitmapEncoder> enc;
        Microsoft::WRL::ComPtr<IWICBitmapFrameEncode> frame;
        Microsoft::WRL::ComPtr<IPropertyBag2> props;
        HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.GetAddressOf()));
        if (SUCCEEDED(hr)) hr = factory->CreateStream(stream.GetAddressOf());
        if (SUCCEEDED(hr)) hr = stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE);
        if (SUCCEEDED(hr)) hr = factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, enc.GetAddressOf());
        if (SUCCEEDED(hr)) hr = enc->Initialize(stream.Get(), WICBitmapEncoderNoCache);
        if (SUCCEEDED(hr)) hr = enc->CreateNewFrame(frame.GetAddressOf(), props.GetAddressOf());
        if (SUCCEEDED(hr)) hr = frame->Initialize(props.Get());
        if (SUCCEEDED(hr)) hr = frame->SetSize(w, h);
        WICPixelFormatGUID pf = format;
        if (SUCCEEDED(hr)) hr = frame->SetPixelFormat(&pf);
        if (SUCCEEDED(hr) && pf != format) hr = E_FAIL;
        if (SUCCEEDED(hr)) hr = frame->WritePixels(h, stride, stride * h, const_cast<BYTE*>(data));
        if (SUCCEEDED(hr)) hr = frame->Commit();
        if (SUCCEEDED(hr)) hr = enc->Commit();
        if (FAILED(hr))
        {
            char b[64];
            snprintf(b, sizeof(b), "couldn't write the PNG (0x%08lX)", (unsigned long)hr);
            error = b;
            return false;
        }
        return true;
    }

    float Half(uint16_t h)
    {
        const uint32_t sign = (h & 0x8000u) << 16, exp = (h >> 10) & 0x1F, man = h & 0x3FF;
        uint32_t f;
        if (exp == 0) { if (!man) f = sign; else { float v = std::ldexp((float)man, -24); return (h & 0x8000) ? -v : v; } }
        else if (exp == 31) f = sign | 0x7F800000u | (man << 13);
        else f = sign | ((exp + 112) << 23) | (man << 13);
        float out;
        memcpy(&out, &f, 4);
        return out;
    }
}

bool Renderer::SaveFrame(const std::wstring& base, std::string& error, bool saveSource, const std::vector<ScreenOverlay>* overlays, RECT area)
{
    if (!m_out) { error = "there's no 3D picture yet (start 3D on a game first)"; return false; }
    auto readBack = [&](ID3D11Texture2D* tex, DXGI_FORMAT fmt, UINT& w, UINT& h, std::vector<BYTE>& px, UINT bpp) -> bool {
        D3D11_TEXTURE2D_DESC d{};
        tex->GetDesc(&d);
        w = d.Width; h = d.Height;
        ComPtr<ID3D11Texture2D> staging;
        if (FAILED(MakeTexture(m_dev.Get(), w, h, fmt, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, 0, staging.GetAddressOf())))
            return false;
        m_ctx->CopyResource(staging.Get(), tex);
        D3D11_MAPPED_SUBRESOURCE ms{};
        if (FAILED(m_ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &ms))) return false;
        px.resize((size_t)w * h * bpp);
        for (UINT y = 0; y < h; ++y) memcpy(&px[(size_t)y * w * bpp], (const BYTE*)ms.pData + (size_t)y * ms.RowPitch, (size_t)w * bpp);
        m_ctx->Unmap(staging.Get(), 0);
        return true;
    };

    UINT w = 0, h = 0;
    std::vector<BYTE> px;
    if (m_depthOnly16)
    {
        // Bench (--depth16): just the depth map, 16 bits (0..65535 = 0..1), for training labels.
        if (!m_depthFull || !m_haveDepth) { error = "no depth yet"; return false; }
        std::vector<BYTE> raw;
        if (!readBack(m_depthFull.Get(), DXGI_FORMAT_R16_FLOAT, w, h, raw, 2)) { error = "couldn't read the depth back"; return false; }
        std::vector<uint16_t> d16((size_t)w * h);
        for (size_t i = 0; i < d16.size(); ++i)
        {
            uint16_t v;
            memcpy(&v, &raw[i * 2], 2);
            d16[i] = (uint16_t)std::lround(std::clamp(Half(v), 0.0f, 1.0f) * 65535.0f);
        }
        return WritePng(base + L"_depth16.png", w, h, w * 2, (const BYTE*)d16.data(), GUID_WICPixelFormat16bppGray, error);
    }
    if (!readBack(m_out.Get(), DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, w, h, px, 4)) { error = "couldn't read the 3D picture back"; return false; }
    for (size_t i = 0; i < px.size(); i += 4) { std::swap(px[i], px[i + 2]); px[i + 3] = 255; }   // RGBA -> BGRA, opaque
    const int areaW = area.right - area.left, areaH = area.bottom - area.top;
    if (overlays && !overlays->empty() && areaW > 0 && areaH > 0)
    {
        // As seen on the screen: Windows draws them flat on top of the 3D
        // picture, so they land in the same place in both eyes.
        if (!WritePng(base + L"_3d_clean.png", w, h, w * 4, px.data(), GUID_WICPixelFormat32bppBGRA, error)) return false;
        const int views = 2, viewW = (int)w / views;   // side by side (in 2D the left half is what's shown)
        const float sx = (float)viewW / areaW, sy = (float)h / areaH;
        for (const ScreenOverlay& o : *overlays)
        {
            const int ow = o.rect.right - o.rect.left, oh = o.rect.bottom - o.rect.top;
            if (ow <= 0 || oh <= 0 || o.px.size() < (size_t)ow * oh * 4) continue;
            const float a0 = std::clamp(o.alpha, 0.0f, 1.0f);
            const int y0 = std::max(0, (int)std::floor((o.rect.top - area.top) * sy)), y1 = std::min((int)h, (int)std::ceil((o.rect.bottom - area.top) * sy));
            const int x0 = std::max(0, (int)std::floor((o.rect.left - area.left) * sx)), x1 = std::min(viewW, (int)std::ceil((o.rect.right - area.left) * sx));
            for (int y = y0; y < y1; ++y)
            {
                // Each picture pixel takes the overlay pixel under its centre.
                const int oy = std::clamp((int)(((y + 0.5f) / sy + area.top) - o.rect.top), 0, oh - 1);
                for (int x = x0; x < x1; ++x)
                {
                    const int ox = std::clamp((int)(((x + 0.5f) / sx + area.left) - o.rect.left), 0, ow - 1);
                    const BYTE* s = &o.px[((size_t)oy * ow + ox) * 4];
                    const float sa = s[3] / 255.0f * a0;
                    if (sa <= 0.0f) continue;
                    for (int v = 0; v < views; ++v)
                    {
                        BYTE* d = &px[((size_t)y * w + (size_t)v * viewW + x) * 4];
                        for (int c = 0; c < 3; ++c)
                            d[c] = (BYTE)std::clamp((int)std::lround(s[c] * a0 + d[c] * (1.0f - sa)), 0, 255);
                    }
                }
            }
        }
    }
    if (!WritePng(base + L"_3d.png", w, h, w * 4, px.data(), GUID_WICPixelFormat32bppBGRA, error)) return false;

    if (m_depthFull && (m_haveDepth || m_gameLive))
    {
        std::vector<BYTE> raw;
        if (readBack(m_depthFull.Get(), DXGI_FORMAT_R16_FLOAT, w, h, raw, 2))
        {
            std::vector<BYTE> grey((size_t)w * h);
            for (size_t i = 0; i < grey.size(); ++i)
            {
                uint16_t v;
                memcpy(&v, &raw[i * 2], 2);
                grey[i] = (BYTE)std::lround(std::clamp(Half(v), 0.0f, 1.0f) * 255.0f);
            }
            if (!WritePng(base + L"_depth.png", w, h, w, grey.data(), GUID_WICPixelFormat8bppGray, error)) return false;
        }
    }
    if (m_dumpExtras)
    {
        // Bench: the in-between steps, as 8-bit pictures.
        auto grey8 = [&](ID3D11Texture2D* t, DXGI_FORMAT f, UINT bpp, int chan, const wchar_t* suffix) {
            if (!t) return;
            UINT tw = 0, th = 0;
            std::vector<BYTE> raw;
            if (!readBack(t, f, tw, th, raw, bpp)) return;
            std::vector<BYTE> gy((size_t)tw * th);
            for (size_t i = 0; i < gy.size(); ++i)
            {
                uint16_t v;
                memcpy(&v, &raw[i * bpp + chan * 2], 2);
                gy[i] = (BYTE)std::lround(std::clamp(Half(v), 0.0f, 1.0f) * 255.0f);
            }
            std::string e2;
            WritePng(base + suffix, tw, th, tw, gy.data(), GUID_WICPixelFormat8bppGray, e2);
        };
        grey8(m_thin.Get(), DXGI_FORMAT_R16_FLOAT, 2, 0, L"_x_thin.png");          // depth after the thin-parts pass (both eyes)
        grey8(m_soft[0].Get(), DXGI_FORMAT_R16G16_FLOAT, 4, 0, L"_x_eye0.png");    // each eye's depth after the soft edges
        grey8(m_soft[1].Get(), DXGI_FORMAT_R16G16_FLOAT, 4, 0, L"_x_eye1.png");
        grey8(m_aux.Get(), DXGI_FORMAT_R16G16_FLOAT, 4, 0, L"_x_gapmask.png");     // where the AI gap fill works
        if (m_outCopy)
        {
            UINT tw = 0, th = 0;
            std::vector<BYTE> c;
            if (readBack(m_outCopy.Get(), DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, tw, th, c, 4))
            {
                for (size_t i = 0; i < c.size(); i += 4) { std::swap(c[i], c[i + 2]); c[i + 3] = 255; }
                std::string e2;
                WritePng(base + L"_x_beforeai.png", tw, th, tw * 4, c.data(), GUID_WICPixelFormat32bppBGRA, e2);   // the eyes before the AI gap fill
            }
        }
    }
    if (saveSource && m_src)
    {
        std::vector<BYTE> src;
        if (readBack(m_src.Get(), DXGI_FORMAT_B8G8R8A8_UNORM, w, h, src, 4))
        {
            for (size_t i = 3; i < src.size(); i += 4) src[i] = 255;
            if (!WritePng(base + L"_src.png", w, h, w * 4, src.data(), GUID_WICPixelFormat32bppBGRA, error)) return false;
        }
    }
    return true;
}

bool ReadImageBgra(const std::wstring& path, UINT& w, UINT& h, std::vector<BYTE>& px, std::string& error)
{
    Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
    Microsoft::WRL::ComPtr<IWICBitmapDecoder> dec;
    Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
    Microsoft::WRL::ComPtr<IWICFormatConverter> conv;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.GetAddressOf()));
    if (SUCCEEDED(hr)) hr = factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, dec.GetAddressOf());
    if (SUCCEEDED(hr)) hr = dec->GetFrame(0, frame.GetAddressOf());
    if (SUCCEEDED(hr)) hr = factory->CreateFormatConverter(conv.GetAddressOf());
    if (SUCCEEDED(hr)) hr = conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom);
    if (SUCCEEDED(hr)) hr = conv->GetSize(&w, &h);
    if (SUCCEEDED(hr)) { px.resize((size_t)w * h * 4); hr = conv->CopyPixels(nullptr, w * 4, (UINT)px.size(), px.data()); }
    if (FAILED(hr))
    {
        char b[64];
        snprintf(b, sizeof(b), "couldn't read the picture (0x%08lX)", (unsigned long)hr);
        error = b;
        return false;
    }
    return true;
}

void Renderer::QueueTrainingCopy()
{
    if (m_trainPending || !m_src) return;
    D3D11_TEXTURE2D_DESC sd{};
    m_src->GetDesc(&sd);
    D3D11_TEXTURE2D_DESC td{};
    if (m_trainImg) m_trainImg->GetDesc(&td);
    if (!m_trainImg || td.Width != sd.Width || td.Height != sd.Height || td.Format != sd.Format)
    {
        m_trainImg.Reset();
        if (FAILED(MakeTexture(m_dev.Get(), sd.Width, sd.Height, sd.Format, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, 0,
                               m_trainImg.GetAddressOf())))
            return;
    }
    m_ctx->CopyResource(m_trainImg.Get(), m_src.Get());
    m_trainHasDepth = false;
    if (m_gameLive && m_depthFull)
    {
        D3D11_TEXTURE2D_DESC dd{}, cd{};
        m_depthFull->GetDesc(&dd);
        if (m_trainDepth) m_trainDepth->GetDesc(&cd);
        if (!m_trainDepth || cd.Width != dd.Width || cd.Height != dd.Height)
        {
            m_trainDepth.Reset();
            MakeTexture(m_dev.Get(), dd.Width, dd.Height, DXGI_FORMAT_R16_FLOAT, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, 0,
                        m_trainDepth.GetAddressOf());
        }
        if (m_trainDepth)
        {
            m_ctx->CopyResource(m_trainDepth.Get(), m_depthFull.Get());
            m_trainHasDepth = true;
        }
    }
    m_trainPending = true;
    m_trainAge = 0;
}

bool Renderer::TakeTrainingCopy(std::vector<BYTE>& bgra, UINT& w, UINT& h, std::vector<uint16_t>& depth, UINT& dw, UINT& dh, bool& gameDepth)
{
    if (!m_trainPending || !m_trainImg) return false;
    // Not ready yet: try again next frame (after a few frames, wait for it).
    const UINT flags = ++m_trainAge < 8 ? D3D11_MAP_FLAG_DO_NOT_WAIT : 0;
    D3D11_MAPPED_SUBRESOURCE ms{};
    HRESULT hr = m_ctx->Map(m_trainImg.Get(), 0, D3D11_MAP_READ, flags, &ms);
    if (hr == DXGI_ERROR_WAS_STILL_DRAWING) return false;
    m_trainPending = false;
    if (FAILED(hr)) return false;
    D3D11_TEXTURE2D_DESC d{};
    m_trainImg->GetDesc(&d);
    w = d.Width; h = d.Height;
    bgra.resize((size_t)w * h * 4);
    for (UINT y = 0; y < h; ++y) memcpy(&bgra[(size_t)y * w * 4], (const BYTE*)ms.pData + (size_t)y * ms.RowPitch, (size_t)w * 4);
    m_ctx->Unmap(m_trainImg.Get(), 0);
    depth.clear(); dw = dh = 0;
    gameDepth = false;
    if (m_trainHasDepth && m_trainDepth && SUCCEEDED(m_ctx->Map(m_trainDepth.Get(), 0, D3D11_MAP_READ, 0, &ms)))
    {
        D3D11_TEXTURE2D_DESC dd{};
        m_trainDepth->GetDesc(&dd);
        dw = dd.Width; dh = dd.Height;
        depth.resize((size_t)dw * dh);
        for (UINT y = 0; y < dh; ++y) memcpy(&depth[(size_t)y * dw], (const BYTE*)ms.pData + (size_t)y * ms.RowPitch, (size_t)dw * 2);
        m_ctx->Unmap(m_trainDepth.Get(), 0);
        gameDepth = true;
    }
    return true;
}

// Both eyes into the side-by-side texture, from the picture in m_src and the
// depth in stereoDepth.
void Renderer::DrawEyes(const Config& cfg, bool showDepth, ID3D11ShaderResourceView* stereoDepth, UINT eyeW, UINT eyeH)
{
    for (int eye = 0; eye < 2; ++eye)
    {
        float sign = eye == 0 ? 1.0f : -1.0f;   // +1: left eye
        if (cfg.swapEyes) sign = -sign;
        // Tuning preview: both halves show the eye that carries the shift
        // (the one opposite the dominant eye; the right without one), flat.
        if (m_previewShifted) sign = cfg.dominantEye == 2 ? 1.0f : -1.0f;
        // Dominant eye: it sees the game's own picture and the other eye
        // takes all of the 3D shift (the same depth in total).
        const bool leftView = sign > 0.0f;
        // `dominance` is the other eye's share of the total shift: 1 = all of it, 0.5 = even.
        const float dom = m_domOverride >= 0.0f ? m_domOverride : cfg.dominance;
        m_eyeScale = cfg.dominantEye == 0 ? 1.0f
                   : ((cfg.dominantEye == 1) == leftView ? 2.0f * (1.0f - dom) : 2.0f * dom);
        ID3D11ShaderResourceView* eyeDepth = stereoDepth;
        const bool soft = m_softFrame && !showDepth && m_eyeScale > 0.0f;
        m_paramSoftOn = soft ? m_softWeight : 0.0f;
        // AI gap fill: in the eye(s) carrying at least a quarter of the shift
        // (the dominant eye's gaps are small, and stretching suits them).
        const bool gapEye = m_aiGapOn && m_eyeScale >= 0.5f;
        m_gapEye[eye] = gapEye;
        m_paramAiGap = gapEye ? 1.0f : 0.0f;
        SetParams(m_lowW ? 1.0f / m_lowW : 0, m_lowH ? 1.0f / m_lowH : 0, 0, 0, sign, cfg, showDepth);
        if (soft)
        {
            // This eye's depth with people's soft rims (only the side this eye
            // sees them move over the background).
            ID3D11ShaderResourceView* sd[14] = { nullptr, stereoDepth, nullptr, nullptr, nullptr, nullptr, nullptr,
                                                 nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, m_alphaUse };
            Draw(m_softRtv[eye].Get(), 0, 0, (float)m_fullW, (float)m_fullH, m_psSoftDepth.Get(), sd, 14);
            eyeDepth = m_softSrv[eye].Get();
        }
        ID3D11ShaderResourceView* srvs[16] = { m_srcSrgb.Get(), eyeDepth, nullptr, nullptr, nullptr,
                                               nullptr, nullptr,
                                               nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                                               soft ? m_alphaUse : nullptr, soft ? m_softSrv[eye].Get() : nullptr,
                                               soft ? m_bgLowSrv.Get() : nullptr };
        m_secondRtv = gapEye ? m_auxRtv.Get() : nullptr;   // where the gaps are, for the network
        Draw(m_outRtv.Get(), (float)(eye * eyeW), 0, (float)eyeW, (float)eyeH, m_psStereo.Get(), srvs, soft ? 16 : 2);
        m_secondRtv = nullptr;
        m_paramSoftOn = 0.0f;
        m_paramAiGap = 0.0f;
    }
    m_eyeScale = 1.0f;
}

// The 3D test scene: a made-up picture and depth map through the real 3D path
// (the parallax search, refinement, gap handling and sharpening), so changes
// to it can be judged on known shapes. Blue square behind the screen, green
// at it, red in front, a thin pole, a ball and a striped background (stripes
// show stretching or tearing at once).
bool Renderer::DrawTestScene(UINT eyeW, UINT eyeH, const Config& cfg)
{
    const UINT sw = eyeW * 2, sh = eyeH;   // the picture at the screen's full width, like a game
    if (!EnsureSource(sw, sh) || !EnsureOutput(eyeW, eyeH)) return false;
    if (!m_testScene || m_testW != eyeW || m_testH != eyeH)
    {
        std::vector<uint32_t> px((size_t)sw * sh);
        std::vector<uint16_t> dp((size_t)m_fullW * m_fullH);
        auto bgra = [](int r, int g, int b) { return (uint32_t)b | ((uint32_t)g << 8) | ((uint32_t)r << 16) | 0xFF000000u; };
        auto half = [](float f) {   // float to 16-bit float (values 0..1 here)
            uint32_t x; memcpy(&x, &f, 4);
            const uint32_t e = (x >> 23) & 0xFF;
            if (e < 103) return (uint16_t)0;
            return (uint16_t)(((x >> 16) & 0x8000) | ((e - 112) << 10) | ((x >> 13) & 0x3FF));
        };
        // Each object: its picture and its depth (0 far .. 1 near), in 0..1 coordinates.
        auto depthAt = [&](float u, float v, int* obj) {
            float n = 0.12f + 0.35f * std::max(0.0f, (v - 0.7f) / 0.3f);   // a wall, the floor coming nearer
            *obj = 0;
            const float a = (float)sh / (float)sw * 2.0f;                  // keeps squares square on screen
            const struct { float cx, cy, half, n; int id; } sq[3] = {
                { 0.20f, 0.45f, 0.10f, 0.22f, 1 }, { 0.42f, 0.45f, 0.10f, cfg.convergence, 2 }, { 0.64f, 0.45f, 0.10f, 0.9f, 3 } };
            for (const auto& q : sq)
                if (std::fabs(u - q.cx) < q.half * a && std::fabs(v - q.cy) < q.half) { n = q.n; *obj = q.id; }
            if (std::fabs(u - 0.80f) < 0.006f && v > 0.15f && v < 0.85f) { n = 0.8f; *obj = 4; }   // thin pole
            const float du = (u - 0.88f) / a, dv = v - 0.62f, r2 = du * du + dv * dv;
            if (r2 < 0.012f) { n = 0.6f + 0.35f * std::sqrt(1.0f - r2 / 0.012f); *obj = 5; }    // ball
            return n;
        };
        for (UINT y = 0; y < sh; ++y)
            for (UINT x = 0; x < sw; ++x)
            {
                const float u = (x + 0.5f) / sw, v = (y + 0.5f) / sh;
                int obj; depthAt(u, v, &obj);
                uint32_t c;
                switch (obj)
                {
                case 1: c = bgra(60, 110, 240); break;
                case 2: c = bgra(60, 200, 90); break;
                case 3: c = bgra(235, 70, 55); break;
                case 4: c = bgra(240, 220, 80); break;
                case 5: { const int k = 150 + (int)(90 * (1.0f - std::fabs(u - 0.88f) * 20)); c = bgra(std::clamp(k, 0, 255), 120, 200); break; }
                default:
                {
                    const bool stripe = ((x / std::max(1u, sw / 160)) & 1) != 0;   // narrow vertical stripes
                    const bool grid = (y % std::max(1u, sh / 12)) < 2;
                    const int base = v > 0.7f ? 70 : 45;
                    c = grid ? bgra(130, 130, 140) : stripe ? bgra(base + 40, base + 40, base + 50) : bgra(base, base, base + 6);
                }
                }
                // a white frame round each object, to see its edges
                int o2;
                if (obj && (depthAt(u - 3.0f / sw, v, &o2), o2 != obj || (depthAt(u + 3.0f / sw, v, &o2), o2 != obj) ||
                            (depthAt(u, v - 3.0f / sh, &o2), o2 != obj) || (depthAt(u, v + 3.0f / sh, &o2), o2 != obj)))
                    c = bgra(245, 245, 245);
                px[(size_t)y * sw + x] = c;
            }
        for (UINT y = 0; y < m_fullH; ++y)
            for (UINT x = 0; x < m_fullW; ++x)
            {
                int obj;
                dp[(size_t)y * m_fullW + x] = half(depthAt((x + 0.5f) / m_fullW, (y + 0.5f) / m_fullH, &obj));
            }
        m_ctx->UpdateSubresource(m_src.Get(), 0, nullptr, px.data(), sw * 4, 0);
        m_ctx->UpdateSubresource(m_depthFull.Get(), 0, nullptr, dp.data(), m_fullW * 2, 0);
        m_testScene = true; m_testW = eyeW; m_testH = eyeH;
    }
    const bool hadDepth = m_haveDepth, hadGame = m_gameLive;
    m_haveDepth = true; m_gameLive = false;
    DrawEyes(cfg, false, m_depthFullSrv.Get(), eyeW, eyeH);
    m_haveDepth = hadDepth; m_gameLive = hadGame;
    ID3D11ShaderResourceView* none[8] = {};
    m_ctx->PSSetShaderResources(0, 8, none);
    m_ctx->Flush();
    return true;
}

bool Renderer::DrawTestPattern(UINT eyeW, UINT eyeH, float strength, bool swapEyes)
{
    if (!EnsureOutput(eyeW, eyeH)) return false;
    const UINT W = eyeW * 2, H = eyeH;
    std::vector<uint32_t> px((size_t)W * H);
    auto rgba = [](int r, int g, int b) { return (uint32_t)r | ((uint32_t)g << 8) | ((uint32_t)b << 16) | 0xFF000000u; };
    const uint32_t bg = rgba(40, 40, 46), grid = rgba(110, 110, 120), white = rgba(240, 240, 240);
    const int cell = std::max(8, (int)eyeH / 12);
    // A tiny 5 x 7 font: L, R.
    static const char* kL[7] = { "X....", "X....", "X....", "X....", "X....", "X....", "XXXXX" };
    static const char* kR[7] = { "XXXX.", "X...X", "X...X", "XXXX.", "X.X..", "X..X.", "X...X" };

    for (int eye = 0; eye < 2; ++eye)
    {
        const bool left = (eye == 0) != swapEyes;   // what this half shows
        const int x0 = eye * (int)eyeW;
        auto put = [&](int x, int y, uint32_t c) {
            if (x >= 0 && y >= 0 && x < (int)eyeW && y < (int)H) px[(size_t)y * W + x0 + x] = c;
        };
        // Background with a grid: at the screen (the same in both eyes).
        for (int y = 0; y < (int)H; ++y)
            for (int x = 0; x < (int)eyeW; ++x)
                put(x, y, ((x % cell) < 2 || (y % cell) < 2) ? grid : bg);
        // Three squares: behind the screen (blue), at it (green), in front (red).
        // An object out of the screen is further right in the left eye's view.
        const float shift = strength * (float)eyeW;
        const int size = (int)H / 5;
        const struct { float cx; float depth; uint32_t c; } sq[3] = {
            { 0.22f, -1.0f, rgba(60, 120, 255) }, { 0.50f, 0.0f, rgba(60, 220, 90) }, { 0.78f, 1.0f, rgba(240, 70, 60) } };
        for (const auto& q : sq)
        {
            const int cx = (int)std::lround(q.cx * eyeW + (left ? 1.0f : -1.0f) * q.depth * shift);
            const int cy = (int)H / 2;
            for (int y = cy - size / 2; y < cy + size / 2; ++y)
                for (int x = cx - size / 2; x < cx + size / 2; ++x)
                {
                    const bool edge = x < cx - size / 2 + 4 || x >= cx + size / 2 - 4 || y < cy - size / 2 + 4 || y >= cy + size / 2 - 4;
                    put(x, y, edge ? white : q.c);
                }
        }
        // L in the left eye's view (top left), R in the right's (top right):
        // with one eye shut you should see only that eye's letter.
        const char** glyph = left ? kL : kR;
        const int scale = std::max(4, (int)H / 40);
        const int gx = left ? scale * 3 : (int)eyeW - scale * 8, gy = scale * 3;
        for (int r = 0; r < 7; ++r)
            for (int c = 0; c < 5; ++c)
                if (glyph[r][c] == 'X')
                    for (int y = 0; y < scale; ++y)
                        for (int x = 0; x < scale; ++x) put(gx + c * scale + x, gy + r * scale + y, white);
    }
    m_ctx->UpdateSubresource(m_out.Get(), 0, nullptr, px.data(), W * 4, 0);
    m_ctx->Flush();
    return true;
}

// ---------------------------------------------------------------------------
// Automatic pop-out (convergence). The depth maps are 0 (far) .. 1 (near) for
// each frame, so a close-up's face sits near 1 and, with a fixed screen depth,
// flies much further out of the screen than a person in a wider shot (more
// ghosting, more strain). This finds the main subject (centre-weighted, leaning
// to nearer things: what you look at) and puts the screen where the subject
// comes out as far as it would in a typical shot at the slider's setting. It
// glides, ignores small wobbles and jumps only at scene cuts.

float Renderer::Convergence(const Config& cfg) const { return m_autoConv >= 0.0f ? m_autoConv : cfg.convergence; }

void Renderer::AutoConvFromDepth(const DepthResult& r, const Config& cfg)
{
    if (!cfg.autoConvergence || m_gameLive || r.w <= 0 || r.h <= 0 || r.depth.size() < (size_t)r.w * r.h)
    {
        m_autoConv = m_autoTarget = m_autoRaw = -1.0f;
        return;
    }
    constexpr int GW = 96, GH = 54, BINS = 128;
    float hist[BINS] = {};
    float edge[GH * 8];
    int nEdge = 0;
    const float* d = r.depth.data();
    for (int gy = 0; gy < GH; ++gy)
    {
        const float v = (gy + 0.5f) / GH;
        if (v < cfg.flatTop || v > 1.0f - cfg.flatBottom) continue;   // HUD bands: not the scene
        const int y = std::min(r.h - 1, (int)(v * r.h));
        for (int gx = 0; gx < GW; ++gx)
        {
            const float u = (gx + 0.5f) / GW;
            const int x = std::min(r.w - 1, (int)(u * r.w));
            const float z = std::clamp(d[(size_t)y * r.w + x], 0.0f, 1.0f);
            const float du = (u - 0.5f) / 0.22f, dv = (v - 0.45f) / 0.28f;
            const float nearW = 0.3f + z;
            hist[std::min(BINS - 1, (int)(z * BINS))] += std::exp(-0.5f * (du * du + dv * dv)) * nearW * nearW;
            if ((u < 0.06f || u > 0.94f) && nEdge < GH * 8) edge[nEdge++] = z;
        }
    }
    float total = 0.0f;
    for (float h : hist) total += h;
    if (total <= 0.0f) return;
    float acc = 0.0f, subject = 0.5f;
    for (int i = 0; i < BINS; ++i)
    {
        if (acc + hist[i] >= 0.5f * total)
        {
            subject = (i + (0.5f * total - acc) / std::max(hist[i], 1e-6f)) / BINS;
            break;
        }
        acc += hist[i];
    }
    // The slider still sets the look: at the default 0.40 a subject at a typical
    // 0.55 comes out 0.15, and auto keeps every subject out by that much.
    constexpr float kTypicalSubject = 0.55f;
    float target = subject + cfg.convergence - kTypicalSubject;
    // Something big and near cut off by the side of the picture shouldn't pop out
    // far (it looks wrong against the screen's edge), but never at the cost of
    // putting the subject more than a little behind the screen.
    if (nEdge > 8)
    {
        const int k = (int)(nEdge * 0.9f);
        std::nth_element(edge, edge + k, edge + nEdge);
        const float edgeFloor = std::min(edge[k] - 0.35f, subject + 0.05f);
        target = std::max(target, edgeFloor);
    }
    target = std::clamp(target, 0.15f, 0.85f);
    m_autoSubject = subject;
    if (m_autoRaw < 0.0f || r.cut)
    {
        m_autoRaw = m_autoTarget = target;
        m_autoSnap = true;   // a new shot: straight there
        return;
    }
    m_autoRaw += 0.3f * (target - m_autoRaw);                        // calm the measurement
    if (std::fabs(m_autoRaw - m_autoTarget) > 0.03f) m_autoTarget = m_autoRaw;   // ignore small wobbles
}

void Renderer::AutoConvStep(const Config& cfg)
{
    if (!cfg.autoConvergence || m_gameLive || m_autoTarget < 0.0f)
    {
        m_autoConv = -1.0f;
        if (!cfg.autoConvergence || m_gameLive) m_autoTarget = m_autoRaw = -1.0f;
        return;
    }
    LARGE_INTEGER now, qf;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&qf);
    const float dt = m_autoLastQpc ? std::clamp((float)(now.QuadPart - m_autoLastQpc) / (float)qf.QuadPart, 0.0f, 0.1f) : 0.0f;
    m_autoLastQpc = now.QuadPart;
    if (m_autoConv < 0.0f || m_autoSnap)
    {
        m_autoConv = m_autoTarget;
        m_autoSnap = false;
        return;
    }
    // Eases in and out over about a second; never faster than 0.25 of the depth range a second.
    float step = (m_autoTarget - m_autoConv) * (1.0f - std::exp(-dt / 0.5f));
    const float maxStep = 0.25f * dt;
    m_autoConv += std::clamp(step, -maxStep, maxStep);
}

// ---------------------------------------------------------------------------
// AI gap fill. PSStereo pre-fills each gap from its background side and marks
// it (m_aux: x = gap, y = depth); a small trained U-Net (gapnet.hlsl, weights
// in models\gapnet.bin) then redraws the gaps. It runs only near gaps: each
// layer has an "activity" map (the gaps grown by how far that layer's output
// still matters), so the costly full-size layers touch only a strip a few
// pixels round each gap.

namespace
{
    struct GapCb
    {
        int outSize[2], sizeA[2], sizeB[2];
        int slicesA, slicesB, stride, dil, upA, firstLayer, wOff, bOff, actScale, eyeX, eyeW, radius, axis, padG;
    };
    static_assert(sizeof(GapCb) == 80, "GapCb must match gapnet.hlsl");
    constexpr int kGapRadius[7] = { 19, 15, 11, 6, 4, 3, 2 };
    constexpr int kGapLayerMap[14] = { 0, 0, 0, 0, 0, 1, 1, 2, 3, 4, 5, 5, 6, 6 };
    constexpr int kGapOc4[15] = { 3, 4, 4, 6, 6, 6, 8, 8, 8, 6, 6, 4, 4, 3, 1 };
}

bool Renderer::LoadGapNet(const std::wstring& shaderFile, const std::wstring& weightsFile)
{
    m_gapReady = false;
    auto compile = [&](const char* entry, const char* target, ComPtr<ID3DBlob>& blob) -> bool {
        ComPtr<ID3DBlob> err;
        if (FAILED(D3DCompileFromFile(shaderFile.c_str(), nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE, entry, target,
                                      D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, blob.GetAddressOf(), err.GetAddressOf())))
        {
            Log("AI gap fill: shader %s didn't compile: %s", entry,
                err ? std::string((const char*)err->GetBufferPointer(), err->GetBufferSize()).c_str() : "gapnet.hlsl not found");
            return false;
        }
        return true;
    };
    ComPtr<ID3DBlob> act, dil, c3, c4, c6, c8, out;
    if (!compile("CSActivity", "cs_5_0", act) || !compile("CSDilate", "cs_5_0", dil) || !compile("CSConv3", "cs_5_0", c3) ||
        !compile("CSConv4", "cs_5_0", c4) || !compile("CSConv6", "cs_5_0", c6) || !compile("CSConv8", "cs_5_0", c8) ||
        !compile("PSGapOut", "ps_5_0", out))
        return false;
    auto cs = [&](ComPtr<ID3DBlob>& b, ComPtr<ID3D11ComputeShader>& s) {
        return SUCCEEDED(m_dev->CreateComputeShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, s.ReleaseAndGetAddressOf()));
    };
    if (!cs(act, m_csGapAct) || !cs(dil, m_csGapDilate) || !cs(c3, m_csGapConv[3]) || !cs(c4, m_csGapConv[4]) ||
        !cs(c6, m_csGapConv[6]) || !cs(c8, m_csGapConv[8]) ||
        FAILED(m_dev->CreatePixelShader(out->GetBufferPointer(), out->GetBufferSize(), nullptr, m_psGapOut.ReleaseAndGetAddressOf())))
    {
        Log("AI gap fill: creating its shaders failed");
        return false;
    }

    // Weights: "SFGN", version, layer count, per layer 8 ints, float4 count, the float4s.
    FILE* f = _wfopen(weightsFile.c_str(), L"rb");
    if (!f) { Log("AI gap fill: %s not found", Narrow(weightsFile).c_str()); return false; }
    char magic[4] = {};
    int version = 0, count = 0, n4 = 0;
    bool ok = fread(magic, 1, 4, f) == 4 && memcmp(magic, "SFGN", 4) == 0 &&
              fread(&version, 4, 1, f) == 1 && version == 1 && fread(&count, 4, 1, f) == 1 && count == 15;
    std::vector<GapLayer> layers(ok ? count : 0);
    for (int k = 0; ok && k < count; ++k)
        ok = fread(&layers[k], sizeof(GapLayer), 1, f) == 1 && layers[k].oc4 == kGapOc4[k];
    ok = ok && fread(&n4, 4, 1, f) == 1 && n4 > 0 && n4 < (1 << 22);
    std::vector<float> w(ok ? (size_t)n4 * 4 : 0);
    ok = ok && fread(w.data(), 16, n4, f) == (size_t)n4;
    fclose(f);
    for (const auto& L : layers) ok = ok && L.wOff >= 0 && L.bOff >= 0 && L.bOff + L.oc4 <= n4;
    if (!ok) { Log("AI gap fill: %s isn't a gap-fill model this version can use", Narrow(weightsFile).c_str()); return false; }

    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = (UINT)(n4 * 16);
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    bd.StructureByteStride = 16;
    D3D11_SUBRESOURCE_DATA init{ w.data(), 0, 0 };
    D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
    sd.Format = DXGI_FORMAT_UNKNOWN;
    sd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    sd.Buffer.NumElements = (UINT)n4;
    D3D11_BUFFER_DESC cbd{};
    cbd.ByteWidth = sizeof(GapCb);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(m_dev->CreateBuffer(&bd, &init, m_gapWts.ReleaseAndGetAddressOf())) ||
        FAILED(m_dev->CreateShaderResourceView(m_gapWts.Get(), &sd, m_gapWtsSrv.ReleaseAndGetAddressOf())) ||
        FAILED(m_dev->CreateBuffer(&cbd, nullptr, m_gapCb.ReleaseAndGetAddressOf())))
    {
        Log("AI gap fill: couldn't load its weights onto the graphics card");
        return false;
    }
    m_gapLayers = layers;
    m_gapReady = true;
    Log("AI gap fill ready (%d layers, %d weights)", count, n4 * 4);
    return true;
}

void Renderer::ReleaseGapNet()
{
    m_aux.Reset(); m_auxRtv.Reset(); m_auxSrv.Reset(); m_outCopy.Reset(); m_outCopySrv.Reset();
    GapArray* arrays[] = { &m_gE0, &m_gD0, &m_gT1, &m_gE1, &m_gT2, &m_gU2, &m_gE2, &m_gT3, &m_gU3 };
    for (GapArray* a : arrays) *a = GapArray{};
    m_gActRaw = GapMap{}; m_gActTmp = GapMap{};
    for (auto& a : m_gAct) a = GapMap{};
    m_gapEyeW = m_gapEyeH = 0;
}

bool Renderer::EnsureGapNet(UINT eyeW, UINT eyeH)
{
    if (!m_gapReady) return false;
    // Buffers by capacity (sizes rounded up to 32), so a window whose size
    // wobbles by a pixel doesn't remake them; only the copy of the 3D picture
    // has to match it exactly.
    const UINT capW = (eyeW + 31) & ~31u, capH = (eyeH + 31) & ~31u;
    if (m_gE0.tex && m_gapEyeW == capW && m_gapEyeH == capH && EnsureGapTargets()) return true;
    ReleaseGapNet();
    eyeW = capW; eyeH = capH;
    auto array = [&](GapArray& a, int w, int h, int slices) -> bool {
        D3D11_TEXTURE2D_DESC d{};
        d.Width = w; d.Height = h; d.MipLevels = 1; d.ArraySize = slices;
        d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DEFAULT;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
        D3D11_SHADER_RESOURCE_VIEW_DESC s{};
        s.Format = d.Format; s.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
        s.Texture2DArray.MipLevels = 1; s.Texture2DArray.ArraySize = slices;
        D3D11_UNORDERED_ACCESS_VIEW_DESC u{};
        u.Format = d.Format; u.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2DARRAY; u.Texture2DArray.ArraySize = slices;
        a.w = w; a.h = h; a.slices = slices;
        return SUCCEEDED(m_dev->CreateTexture2D(&d, nullptr, a.tex.GetAddressOf())) &&
               SUCCEEDED(m_dev->CreateShaderResourceView(a.tex.Get(), &s, a.srv.GetAddressOf())) &&
               SUCCEEDED(m_dev->CreateUnorderedAccessView(a.tex.Get(), &u, a.uav.GetAddressOf()));
    };
    auto map = [&](GapMap& m, int w, int h) -> bool {
        return SUCCEEDED(MakeTexture(m_dev.Get(), w, h, DXGI_FORMAT_R8_UNORM, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS,
                                     D3D11_USAGE_DEFAULT, 0, 0, m.tex.GetAddressOf())) &&
               SUCCEEDED(MakeSrv(m_dev.Get(), m.tex.Get(), DXGI_FORMAT_R8_UNORM, m.srv.GetAddressOf())) &&
               SUCCEEDED(m_dev->CreateUnorderedAccessView(m.tex.Get(), nullptr, m.uav.GetAddressOf()));
    };
    const int w0 = (int)eyeW, h0 = (int)eyeH, w1 = (w0 + 1) / 2, h1 = (h0 + 1) / 2, w2 = (w1 + 1) / 2, h2 = (h1 + 1) / 2,
              w3 = (w2 + 1) / 2, h3 = (h2 + 1) / 2, wa = (w0 + 7) / 8, ha = (h0 + 7) / 8;
    bool ok =
        EnsureGapTargets() &&
        array(m_gE0, w0, h0, 3) && array(m_gD0, w0, h0, 3) && array(m_gT1, w1, h1, 4) && array(m_gE1, w1, h1, 4) &&
        array(m_gT2, w2, h2, 6) && array(m_gU2, w2, h2, 6) && array(m_gE2, w2, h2, 6) && array(m_gT3, w3, h3, 8) && array(m_gU3, w3, h3, 8) &&
        map(m_gActRaw, wa, ha) && map(m_gActTmp, wa, ha);
    for (auto& a : m_gAct) ok = ok && map(a, wa, ha);
    if (!ok)
    {
        Log("AI gap fill: not enough graphics memory for it at %ux%u per eye; left off", eyeW, eyeH);
        ReleaseGapNet();
        m_gapReady = false;
        return false;
    }
    m_gapEyeW = eyeW; m_gapEyeH = eyeH;
    Log("AI gap fill: buffers for up to %ux%u per eye", eyeW, eyeH);
    return true;
}

void Renderer::RunGapNet(UINT eyeW, UINT eyeH)
{
    if (!m_gapReady || !m_aux || (!m_gapEye[0] && !m_gapEye[1])) return;
    ID3D11DeviceContext* c = m_ctx.Get();
    c->OMSetRenderTargets(0, nullptr, nullptr);
    ID3D11ShaderResourceView* noSrv[16] = {};
    c->PSSetShaderResources(0, 16, noSrv);
    c->CopyResource(m_outCopy.Get(), m_out.Get());
    ID3D11UnorderedAccessView* noUav[2] = {};
    auto setCb = [&](const GapCb& g) {
        D3D11_MAPPED_SUBRESOURCE ms;
        if (SUCCEEDED(c->Map(m_gapCb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) { memcpy(ms.pData, &g, sizeof(g)); c->Unmap(m_gapCb.Get(), 0); }
    };
    // One compute pass: unbind outputs first (a texture can't be read and written at once).
    auto dispatch = [&](ID3D11ComputeShader* cs, const GapCb& g, ID3D11ShaderResourceView* a, ID3D11ShaderResourceView* b,
                        ID3D11ShaderResourceView* act, ID3D11UnorderedAccessView* out0, ID3D11UnorderedAccessView* out1) {
        setCb(g);
        c->CSSetUnorderedAccessViews(0, 2, noUav, nullptr);
        ID3D11ShaderResourceView* srvs[6] = { a, b, m_outCopySrv.Get(), m_auxSrv.Get(), act, m_gapWtsSrv.Get() };
        c->CSSetShaderResources(0, 6, srvs);
        ID3D11UnorderedAccessView* uavs[2] = { out0, out1 };
        c->CSSetUnorderedAccessViews(0, 2, uavs, nullptr);
        c->CSSetShader(cs, nullptr, 0);
        c->CSSetConstantBuffers(0, 1, m_gapCb.GetAddressOf());
        c->Dispatch((UINT)(g.outSize[0] + 7) / 8, (UINT)(g.outSize[1] + 7) / 8, 1);
    };
    const int wa = (int)(eyeW + 7) / 8, ha = (int)(eyeH + 7) / 8;
    for (int e = 0; e < 2; ++e)
    {
        if (!m_gapEye[e]) continue;
        GapCb g{};
        g.eyeX = e * (int)eyeW; g.eyeW = (int)eyeW;
        // Where the gaps are, by 8x8 blocks, then grown for each group of layers.
        g.outSize[0] = wa; g.outSize[1] = ha; g.sizeB[0] = (int)eyeW; g.sizeB[1] = (int)eyeH;
        dispatch(m_csGapAct.Get(), g, nullptr, nullptr, nullptr, nullptr, m_gActRaw.uav.Get());
        for (int k = 0; k < 7; ++k)
        {
            g.radius = kGapRadius[k];
            g.axis = 0; dispatch(m_csGapDilate.Get(), g, nullptr, nullptr, m_gActRaw.srv.Get(), nullptr, m_gActTmp.uav.Get());
            g.axis = 1; dispatch(m_csGapDilate.Get(), g, nullptr, nullptr, m_gActTmp.srv.Get(), nullptr, m_gAct[k].uav.Get());
        }
        g.radius = 0; g.axis = 0;
        c->CSSetShaderResources(0, 6, noSrv);
        // Each level's size for this frame (the buffers may be a little bigger).
        int lw[4] = { (int)eyeW }, lh[4] = { (int)eyeH };
        for (int k = 1; k < 4; ++k) { lw[k] = (lw[k - 1] + 1) / 2; lh[k] = (lh[k - 1] + 1) / 2; }
        auto level = [](int scale) { return scale == 1 ? 0 : scale == 2 ? 1 : scale == 4 ? 2 : 3; };
        // The 14 convolutions: (input A, skip B, output, eye pixels per output pixel).
        struct Step { GapArray* a; GapArray* b; GapArray* out; int scale; };
        const Step steps[14] = {
            { nullptr, nullptr, &m_gE0, 1 }, { &m_gE0, nullptr, &m_gT1, 2 }, { &m_gT1, nullptr, &m_gE1, 2 },
            { &m_gE1, nullptr, &m_gT2, 4 }, { &m_gT2, nullptr, &m_gU2, 4 }, { &m_gU2, nullptr, &m_gE2, 4 },
            { &m_gE2, nullptr, &m_gT3, 8 }, { &m_gT3, nullptr, &m_gU3, 8 }, { &m_gU3, nullptr, &m_gT3, 8 },
            { &m_gT3, &m_gE2, &m_gT2, 4 }, { &m_gT2, nullptr, &m_gU2, 4 },
            { &m_gU2, &m_gE1, &m_gT1, 2 }, { &m_gT1, nullptr, &m_gE1, 2 },
            { &m_gE1, &m_gE0, &m_gD0, 1 } };
        for (int k = 0; k < 14; ++k)
        {
            const GapLayer& L = m_gapLayers[k];
            const Step& s = steps[k];
            GapCb q = g;
            const int lo = level(s.scale);
            q.outSize[0] = lw[lo]; q.outSize[1] = lh[lo];
            if (L.first) { q.sizeA[0] = (int)eyeW; q.sizeA[1] = (int)eyeH; }
            else
            {
                const int la = level(L.up ? s.scale * 2 : s.scale / L.stride);
                q.sizeA[0] = lw[la]; q.sizeA[1] = lh[la]; q.slicesA = s.a->slices;
            }
            q.sizeB[0] = lw[lo]; q.sizeB[1] = lh[lo];
            q.slicesB = s.b ? s.b->slices : 0;
            q.stride = L.stride; q.dil = L.dil; q.upA = L.up; q.firstLayer = L.first;
            q.wOff = L.wOff; q.bOff = L.bOff; q.actScale = s.scale;
            dispatch(m_csGapConv[L.oc4].Get(), q, s.a ? s.a->srv.Get() : nullptr, s.b ? s.b->srv.Get() : nullptr,
                     m_gAct[kGapLayerMap[k]].srv.Get(), s.out->uav.Get(), nullptr);
        }
        c->CSSetUnorderedAccessViews(0, 2, noUav, nullptr);
        c->CSSetShaderResources(0, 6, noSrv);
        // The last layer and the result, drawn over this eye.
        const GapLayer& L = m_gapLayers[14];
        GapCb o = g;
        o.outSize[0] = (int)eyeW; o.outSize[1] = (int)eyeH; o.wOff = L.wOff; o.bOff = L.bOff;
        setCb(o);
        ID3D11RenderTargetView* rtv = m_outRtv.Get();
        c->OMSetRenderTargets(1, &rtv, nullptr);
        D3D11_VIEWPORT vp{ (float)(e * eyeW), 0.0f, (float)eyeW, (float)eyeH, 0.0f, 1.0f };
        c->RSSetViewports(1, &vp);
        c->IASetInputLayout(nullptr);
        c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        c->VSSetShader(m_vs.Get(), nullptr, 0);
        c->PSSetShader(m_psGapOut.Get(), nullptr, 0);
        c->PSSetConstantBuffers(0, 1, m_gapCb.GetAddressOf());
        ID3D11ShaderResourceView* ps[6] = { m_gD0.srv.Get(), nullptr, m_outCopySrv.Get(), m_auxSrv.Get(), nullptr, m_gapWtsSrv.Get() };
        c->PSSetShaderResources(0, 6, ps);
        c->Draw(3, 0);
        c->PSSetShaderResources(0, 16, noSrv);
        c->OMSetRenderTargets(0, nullptr, nullptr);
    }
    c->PSSetConstantBuffers(0, 1, m_cb.GetAddressOf());
}

bool Renderer::ReadSourceGray(float topFrac, std::vector<uint8_t>& gray, UINT& w, UINT& h, int mode)
{
    if (!m_src || !m_srcW || !m_srcH) return false;
    const UINT y0 = std::min(m_srcH - 1, (UINT)std::lround(m_srcH * std::clamp(topFrac, 0.0f, 0.95f)));
    const UINT rw = m_srcW, rh = m_srcH - y0;
    if (rw != m_ocrW || rh != m_ocrH || y0 != m_ocrY0)
    {
        for (auto& t : m_ocrStage) t.Reset();
        m_ocrPend[0] = m_ocrPend[1] = false;
        m_ocrW = rw; m_ocrH = rh; m_ocrY0 = y0;
        for (auto& t : m_ocrStage)
            if (FAILED(MakeTexture(m_dev.Get(), rw, rh, DXGI_FORMAT_B8G8R8A8_TYPELESS, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, 0, t.GetAddressOf())))
                return false;
    }
    bool got = false;
    // The copy asked for last time (long since finished), as grey.
    const int prev = m_ocrIdx ^ 1;
    if (m_ocrPend[prev])
    {
        D3D11_MAPPED_SUBRESOURCE ms{};
        if (SUCCEEDED(m_ctx->Map(m_ocrStage[prev].Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &ms)))
        {
            const int s = rw > 2560 ? 2 : 1;   // the text reader's largest picture is about 2,600 pixels
            w = rw / s; h = rh / s;
            const size_t bpp = mode == 3 ? 4 : 1;
            gray.resize((size_t)w * h * bpp);
            for (UINT y = 0; y < h; ++y)
            {
                const uint8_t* row = static_cast<const uint8_t*>(ms.pData) + (size_t)y * s * ms.RowPitch;
                for (UINT x = 0; x < w; ++x)
                {
                    const uint8_t* p = row + (size_t)x * s * 4;   // B, G, R, A
                    if (mode == 3) { uint8_t* d = &gray[((size_t)y * w + x) * 4]; d[0] = p[0]; d[1] = p[1]; d[2] = p[2]; d[3] = 255; continue; }
                    gray[(size_t)y * w + x] = mode == 1 ? std::min(p[0], std::min(p[1], p[2]))
                                            : mode == 2 ? std::max(p[0], std::max(p[1], p[2]))
                                                        : (uint8_t)((p[0] * 29 + p[1] * 150 + p[2] * 77) >> 8);
                }
            }
            m_ctx->Unmap(m_ocrStage[prev].Get(), 0);
            m_ocrPend[prev] = false;
            got = true;
        }
    }
    // Ask for the next one.
    D3D11_BOX box{ 0, y0, 0, rw, m_srcH, 1 };
    m_ctx->CopySubresourceRegion(m_ocrStage[m_ocrIdx].Get(), 0, 0, 0, 0, m_src.Get(), 0, &box);
    m_ocrPend[m_ocrIdx] = true;
    m_ocrIdx ^= 1;
    return got;
}

// A pass over the finished side-by-side picture (the analogue filter, the TV
// picture settings), one eye view at a time, reading a copy of it. Each view
// is filtered in its own coordinates, so both eyes get exactly the same
// treatment at the same spot.
void Renderer::RunPost(const Config& cfg, UINT eyeW, UINT eyeH, ID3D11PixelShader* ps)
{
    D3D11_TEXTURE2D_DESC od{}, cd{};
    m_out->GetDesc(&od);
    if (m_palCopy) m_palCopy->GetDesc(&cd);
    if (!m_palCopy || cd.Width != od.Width || cd.Height != od.Height || cd.Format != od.Format)
    {
        m_palCopy.Reset(); m_palCopySrv.Reset();
        if (FAILED(MakeTexture(m_dev.Get(), od.Width, od.Height, od.Format, D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DEFAULT, 0, 0,
                               m_palCopy.GetAddressOf())) ||
            FAILED(MakeSrv(m_dev.Get(), m_palCopy.Get(), DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, m_palCopySrv.GetAddressOf())))
        {
            m_palCopy.Reset(); m_palCopySrv.Reset();
            return;
        }
    }
    ID3D11ShaderResourceView* none[16] = {};
    m_ctx->PSSetShaderResources(0, 16, none);
    ID3D11RenderTargetView* noRtv = nullptr;
    m_ctx->OMSetRenderTargets(1, &noRtv, nullptr);
    m_ctx->CopyResource(m_palCopy.Get(), m_out.Get());
    for (int eye = 0; eye < 2; ++eye)
    {
        m_viewX0 = (float)(eye * eyeW); m_viewW = (float)eyeW; m_viewH = (float)eyeH;
        SetParams(0, 0, 1.0f / od.Width, 1.0f / od.Height, 0, cfg, false);
        ID3D11ShaderResourceView* s[1] = { m_palCopySrv.Get() };
        Draw(m_outRtv.Get(), (float)(eye * eyeW), 0, (float)eyeW, (float)eyeH, ps, s, 1);
    }
    m_viewX0 = 0.0f; m_viewW = 0.0f; m_viewH = 0.0f;
}

// The gap marks (drawn as a second target beside the 3D picture, so exactly
// its size: Direct3D draws nothing if two targets differ) and the copy of the
// 3D picture the network reads. Remade whenever the 3D picture is.
bool Renderer::EnsureGapTargets()
{
    D3D11_TEXTURE2D_DESC od{}, ad{}, cd{};
    m_out->GetDesc(&od);
    if (m_aux) m_aux->GetDesc(&ad);
    if (m_outCopy) m_outCopy->GetDesc(&cd);
    if (m_aux && m_outCopy && ad.Width == od.Width && ad.Height == od.Height &&
        cd.Width == od.Width && cd.Height == od.Height && cd.Format == od.Format)
        return true;
    m_aux.Reset(); m_auxRtv.Reset(); m_auxSrv.Reset(); m_outCopy.Reset(); m_outCopySrv.Reset();
    return SUCCEEDED(MakeTexture(m_dev.Get(), od.Width, od.Height, DXGI_FORMAT_R16G16_FLOAT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE,
                                 D3D11_USAGE_DEFAULT, 0, 0, m_aux.GetAddressOf())) &&
           SUCCEEDED(m_dev->CreateRenderTargetView(m_aux.Get(), nullptr, m_auxRtv.GetAddressOf())) &&
           SUCCEEDED(MakeSrv(m_dev.Get(), m_aux.Get(), DXGI_FORMAT_R16G16_FLOAT, m_auxSrv.GetAddressOf())) &&
           SUCCEEDED(MakeTexture(m_dev.Get(), od.Width, od.Height, od.Format, D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DEFAULT, 0, 0,
                                 m_outCopy.GetAddressOf())) &&
           SUCCEEDED(MakeSrv(m_dev.Get(), m_outCopy.Get(), od.Format, m_outCopySrv.GetAddressOf()));
}


// ---- The TV menu and caption in the picture ----------------------------------------------

namespace
{
    // A rectangle of the target (the viewport) filled from the overlay's picture, which is
    // premultiplied (Windows' layered-window bitmaps are), so it's laid over with "one, one minus alpha".
    const char kOverlayHlsl[] =
        "Texture2D t0 : register(t0); SamplerState s0 : register(s0);\n"
        "struct V { float4 p : SV_Position; float2 uv : TEXCOORD0; };\n"
        "V vs(uint id : SV_VertexID) { V o; float2 uv = float2((id << 1) & 2, id & 2); o.uv = uv;\n"
        "  o.p = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1); return o; }\n"
        "float4 ps(V i) : SV_Target { return t0.Sample(s0, i.uv); }\n";
}

void Renderer::SetOverlays(const std::vector<ScreenOverlay>& overlays, const RECT& area)
{
    m_ovDirty = true;
    m_ovCount = 0;
    const float aw = (float)(area.right - area.left), ah = (float)(area.bottom - area.top);
    if (overlays.empty() || aw < 16 || ah < 16 || !m_eyeW || !m_eyeH || m_ovFailed) { m_ovActive = false; return; }
    if (m_overlays.size() < overlays.size()) m_overlays.resize(overlays.size());
    for (const ScreenOverlay& so : overlays)
    {
        const UINT w = (UINT)(so.rect.right - so.rect.left), h = (UINT)(so.rect.bottom - so.rect.top);
        if (!w || !h || so.px.size() < (size_t)w * h * 4) continue;
        Overlay& o = m_overlays[m_ovCount];
        if (!o.tex || o.w != w || o.h != h)
        {
            o.tex.Reset(); o.srv.Reset();
            if (FAILED(MakeTexture(m_dev.Get(), w, h, DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DEFAULT, 0, 0, o.tex.GetAddressOf())) ||
                FAILED(m_dev->CreateShaderResourceView(o.tex.Get(), nullptr, o.srv.GetAddressOf())))
            {
                o.tex.Reset();
                continue;
            }
            o.w = w; o.h = h;
        }
        // The fade, put into the picture (it's premultiplied, so all four channels scale).
        if (so.alpha < 0.999f)
        {
            std::vector<BYTE> faded(so.px.begin(), so.px.begin() + (size_t)w * h * 4);
            const int a = (int)std::lround(std::clamp(so.alpha, 0.0f, 1.0f) * 256.0f);
            for (BYTE& b : faded) b = (BYTE)((b * a) >> 8);
            m_ctx->UpdateSubresource(o.tex.Get(), 0, nullptr, faded.data(), w * 4, 0);
        }
        else m_ctx->UpdateSubresource(o.tex.Get(), 0, nullptr, so.px.data(), w * 4, 0);
        // Where it goes in each eye's picture (the eye pictures are the output stretched to the screen).
        o.x = (so.rect.left - area.left) * m_eyeW / aw;
        o.y = (so.rect.top - area.top) * m_eyeH / ah;
        o.sw = w * m_eyeW / aw;
        o.sh = h * m_eyeH / ah;
        ++m_ovCount;
    }
    m_ovActive = m_ovCount > 0;
}

void Renderer::Compose(unsigned long long outSeq)
{
    if (!m_ovActive || !m_out) return;
    if (!m_ovDirty && outSeq == m_composedSeq && m_final) return;
    D3D11_TEXTURE2D_DESC od{};
    m_out->GetDesc(&od);
    D3D11_TEXTURE2D_DESC fd{};
    if (m_final) m_final->GetDesc(&fd);
    if (!m_final || fd.Width != od.Width || fd.Height != od.Height)
    {
        m_final.Reset(); m_finalRtv.Reset(); m_finalSrv.Reset();
        if (FAILED(MakeTexture(m_dev.Get(), od.Width, od.Height, od.Format, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE,
                               D3D11_USAGE_DEFAULT, 0, 0, m_final.GetAddressOf())) ||
            FAILED(m_dev->CreateRenderTargetView(m_final.Get(), nullptr, m_finalRtv.GetAddressOf())) ||
            FAILED(m_dev->CreateShaderResourceView(m_final.Get(), nullptr, m_finalSrv.GetAddressOf())))
        {
            Log("Renderer: couldn't make the picture for the menu (%u x %u); the menu stays a window", od.Width, od.Height);
            m_final.Reset();
            m_ovFailed = true;
            m_ovActive = false;
            return;
        }
    }
    if (!m_ovVs || !m_ovPs || !m_ovBlend)
    {
        ComPtr<ID3DBlob> vb, pb, err;
        if (FAILED(D3DCompile(kOverlayHlsl, sizeof(kOverlayHlsl) - 1, "overlay", nullptr, nullptr, "vs", "vs_5_0", 0, 0, vb.GetAddressOf(), err.GetAddressOf())) ||
            FAILED(D3DCompile(kOverlayHlsl, sizeof(kOverlayHlsl) - 1, "overlay", nullptr, nullptr, "ps", "ps_5_0", 0, 0, pb.GetAddressOf(), err.ReleaseAndGetAddressOf())) ||
            FAILED(m_dev->CreateVertexShader(vb->GetBufferPointer(), vb->GetBufferSize(), nullptr, m_ovVs.GetAddressOf())) ||
            FAILED(m_dev->CreatePixelShader(pb->GetBufferPointer(), pb->GetBufferSize(), nullptr, m_ovPs.GetAddressOf())))
        {
            Log("Renderer: the menu's shader didn't compile (%s); the menu stays a window", err ? (const char*)err->GetBufferPointer() : "");
            m_ovFailed = true;
            m_ovActive = false;
            return;
        }
        D3D11_BLEND_DESC bd{};
        bd.RenderTarget[0].BlendEnable = TRUE;
        bd.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.DepthClipEnable = TRUE;
        rd.ScissorEnable = TRUE;
        if (FAILED(m_dev->CreateBlendState(&bd, m_ovBlend.GetAddressOf())) || FAILED(m_dev->CreateRasterizerState(&rd, m_ovRaster.GetAddressOf())))
        {
            m_ovFailed = true;
            m_ovActive = false;
            return;
        }
    }
    m_ctx->CopyResource(m_final.Get(), m_out.Get());
    ID3D11ShaderResourceView* none[2] = {};
    m_ctx->PSSetShaderResources(0, 2, none);
    ID3D11RenderTargetView* rtv = m_finalRtv.Get();
    m_ctx->OMSetRenderTargets(1, &rtv, nullptr);
    const float bf[4] = { 0, 0, 0, 0 };
    m_ctx->OMSetBlendState(m_ovBlend.Get(), bf, 0xffffffff);
    m_ctx->IASetInputLayout(nullptr);
    m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    m_ctx->VSSetShader(m_ovVs.Get(), nullptr, 0);
    m_ctx->PSSetShader(m_ovPs.Get(), nullptr, 0);
    ID3D11SamplerState* smp = m_linear.Get();
    m_ctx->PSSetSamplers(0, 1, &smp);
    for (size_t i = 0; i < m_ovCount; ++i)
    {
        const Overlay& o = m_overlays[i];
        m_ctx->PSSetShaderResources(0, 1, o.srv.GetAddressOf());
        for (int eye = 0; eye < 2; ++eye)   // the same place in both eyes: at the screen's depth
        {
            D3D11_VIEWPORT vp{ o.x + eye * (float)m_eyeW, o.y, o.sw, o.sh, 0.0f, 1.0f };
            // (Kept inside its own eye's half, so a menu at the edge doesn't spill into the other eye.)
            const float lo = eye * (float)m_eyeW, hi = lo + m_eyeW;
            if (vp.TopLeftX >= hi || vp.TopLeftX + vp.Width <= lo) continue;
            D3D11_RECT sc{ (LONG)lo, 0, (LONG)hi, (LONG)m_eyeH };
            m_ctx->RSSetViewports(1, &vp);
            m_ctx->RSSetScissorRects(1, &sc);
            m_ctx->RSSetState(m_ovRaster.Get());
            m_ctx->Draw(3, 0);
        }
    }
    m_ctx->PSSetShaderResources(0, 2, none);
    m_ctx->OMSetBlendState(nullptr, bf, 0xffffffff);
    m_ctx->RSSetState(nullptr);
    m_ctx->OMSetRenderTargets(0, nullptr, nullptr);
    m_composedSeq = outSeq;
    m_ovDirty = false;
}
