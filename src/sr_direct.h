// Built-in 3D output: drives Leia's SR runtime (installed with the Odyssey 3D
// Hub) directly, so StereoForge needs no other program to show 3D.
//
//   side-by-side picture -> Leia's PredictingDX11Weaver (eye-tracked weaving)
//     -> a click-through, never-focused window over the game -> the 3D lens
//
// The runtime is loaded at run time from its install folder. It is called the
// way Samsung's own Odyssey 3D plug-in calls it: the SR context and the lens
// through the runtime's C functions, the weaver through its plain (non-virtual)
// member functions on an object that only holds a pointer to Leia's internals.
#pragma once
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_3.h>
#include <dcomp.h>
#include <wrl/client.h>
#include <string>

class SRDirect
{
public:
    ~SRDirect() { Shutdown(); }

    // Loads the runtime and makes the SR context (once). False if the runtime
    // isn't installed or can't be reached; Error() says why.
    bool Init(ID3D11Device* device, ID3D11DeviceContext* context);
    const std::string& Error() const { return m_error; }
    const std::wstring& VersionNote() const { return m_versionNote; }   // set when the Leia runtime is one StereoForge wasn't tested with
    // Refreshes ahead the eye tracking predicts (1..3); used from the next weaver.
    // Is Leia's 3D runtime on this PC (a glasses-free 3D monitor's software)? Loads it if so.
    bool HasRuntime() { return LoadRuntime(); }
    // For 2D only (no 3D monitor): StereoForge's own output window, no Leia runtime needed.
    void InitPlain(ID3D11Device* device, ID3D11DeviceContext* context) { if (!m_dev) { m_dev = device; m_ctx = context; } }
    bool Has3D() const { return m_srContext != nullptr; }
    // A folder to look in first for Leia's runtime (the sr_path setting).
    void SetRuntimeFolder(const std::wstring& folder) { m_userFolder = folder; }
    void SetLatency(int frames) { if (frames != m_latency) { m_latency = frames; DestroyWeaver(); } }
    bool Ready() const { return m_srContext != nullptr; }

    // Shows the 3D over `area` (screen pixels): weaves the side-by-side texture
    // `sbs` (both eyes, sbsW x sbsH, left eye first) and presents it.
    bool Present(const RECT& area, ID3D11Texture2D* sbs, ID3D11ShaderResourceView* sbsSrv, UINT sbsW, UINT sbsH);

    // 2D mode: shows the left half of the side-by-side texture over `area` as a
    // plain picture, with the lens in 2D (full sharpness, no weave).
    bool Present2D(const RECT& area, ID3D11ShaderResourceView* sbsSrv);

    void Hide();       // 3D off: window hidden, lens back to 2D

    // Signalled when the swap chain can take the next picture (once per screen
    // refresh): the weave is redone then, with the newest eye position.
    HANDLE FrameWaitable() const { return m_waitable; }
    HWND Window() const { return m_hwnd; }
    void Shutdown();

private:
    template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;

    bool LoadRuntime();
    bool EnsureWindow(const RECT& area);
    bool EnsureSwapChain(UINT w, UINT h);
    bool EnsureWeaver(UINT sbsW, UINT sbsH);
    void DestroyWeaver();
    void SetLens(bool on);
    bool EnsureBlit();
    ComPtr<ID3D11VertexShader> m_blitVs;    // 2D mode: the picture straight to the screen
    ComPtr<ID3D11PixelShader> m_blitPs;
    ComPtr<ID3D11SamplerState> m_blitSampler;

    // runtime entry points
    typedef void* (*NewContextFn)();
    typedef void  (*CtxFn)(void*);
    typedef void* (*CreateLensFn)(void*);
    typedef void  (*LensFn)(void*);
    typedef void  (*WeaverCtorFn)(void* self, void* srContext, ID3D11Device*, ID3D11DeviceContext*, unsigned, unsigned, HWND);
    typedef void  (*WeaverDtorFn)(void* self);
    typedef void  (*SetInputFn)(void* self, ID3D11ShaderResourceView*);
    typedef void  (*WeaveFn)(void* self, unsigned, unsigned);
    typedef void  (*SrgbFn)(void* self, bool, bool);
    typedef void  (*LatencyFramesFn)(void* self, unsigned long long);
    typedef void  (*LateLatchFn)(void* self, bool);

    HMODULE m_core = nullptr, m_displays = nullptr, m_dx = nullptr;
    NewContextFn m_newContext = nullptr;
    CtxFn m_initContext = nullptr, m_deleteContext = nullptr;
    CreateLensFn m_createLens = nullptr;
    LensFn m_lensEnable = nullptr, m_lensDisable = nullptr, m_deleteLens = nullptr;
    WeaverCtorFn m_weaverCtor = nullptr;
    WeaverDtorFn m_weaverDtor = nullptr;
    SetInputFn m_setInput = nullptr;
    WeaveFn m_weave = nullptr;
    SrgbFn m_setSrgb = nullptr;
    LatencyFramesFn m_setLatencyFrames = nullptr;
    LateLatchFn m_lateLatch = nullptr;   // optional

    void* m_srContext = nullptr;
    void* m_lens = nullptr;
    bool m_initialized = false;
    bool m_lensOn = false;

    alignas(16) unsigned char m_weaverMem[4096] = {};   // the weaver object (Leia's holds one pointer; room to spare)
    bool m_weaverAlive = false;
    int m_latency = 2;
    std::wstring m_userFolder;
    UINT m_weaverW = 0, m_weaverH = 0;

    ID3D11Device* m_dev = nullptr;
    ID3D11DeviceContext* m_ctx = nullptr;

    HWND m_hwnd = nullptr;
    RECT m_area{};
    ComPtr<IDXGISwapChain1> m_swap;
    HANDLE m_waitable = nullptr;
    ComPtr<ID3D11RenderTargetView> m_rtv;
    UINT m_swapW = 0, m_swapH = 0;
    ComPtr<IDCompositionDevice> m_dcomp;
    ComPtr<IDCompositionTarget> m_target;
    ComPtr<IDCompositionVisual> m_visual;

    std::string m_error;
    std::wstring m_versionNote;
};
