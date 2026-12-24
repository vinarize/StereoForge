// Windows.Graphics.Capture through plain COM (no C++/WinRT), so StereoForge
// builds with MinGW as well as Visual Studio. Interface layouts and IDs are
// from the Windows metadata (as published in Microsoft's `windows` bindings).

#include "capture.h"
#include "config.h"

#include <algorithm>
#include <new>
#include <thread>
#include <cstdint>
#include <cwchar>
#include <unknwn.h>
#include <inspectable.h>
#include <roapi.h>
#include <winstring.h>
#include <dxgi.h>

// A named namespace on purpose: GCC treats classes in an anonymous namespace as
// fully known, and since nothing here implements these interfaces it would turn
// calls through them into calls to nothing.
namespace wgcabi
{
    struct SizeInt32 { int32_t Width; int32_t Height; };
    struct EventToken { int64_t value; };
    constexpr int32_t kBGRA8 = 87;   // DirectXPixelFormat::B8G8R8A8UIntNormalized

    // {79C3F95B-31F7-4EC2-A464-632EF5D30760}
    const IID IID_IGraphicsCaptureItem = { 0x79c3f95b, 0x31f7, 0x4ec2, { 0xa4, 0x64, 0x63, 0x2e, 0xf5, 0xd3, 0x07, 0x60 } };
    // {3628E81B-3CAC-4C60-B7F4-23CE0E0C3356}
    const IID IID_IGraphicsCaptureItemInterop = { 0x3628e81b, 0x3cac, 0x4c60, { 0xb7, 0xf4, 0x23, 0xce, 0x0e, 0x0c, 0x33, 0x56 } };
    // {589B103F-6BBC-5DF5-A991-02E28B3B66D5}
    const IID IID_IFramePoolStatics2 = { 0x589b103f, 0x6bbc, 0x5df5, { 0xa9, 0x91, 0x02, 0xe2, 0x8b, 0x3b, 0x66, 0xd5 } };
    // {A37624AB-8D5F-4650-9D3E-9EAE3D9BC670}
    const IID IID_IDirect3DDevice = { 0xa37624ab, 0x8d5f, 0x4650, { 0x9d, 0x3e, 0x9e, 0xae, 0x3d, 0x9b, 0xc6, 0x70 } };
    // {A9B3D012-3DF2-4EE3-B8D1-8695F457D3C1}
    const IID IID_IDxgiInterfaceAccess = { 0xa9b3d012, 0x3df2, 0x4ee3, { 0xb8, 0xd1, 0x86, 0x95, 0xf4, 0x57, 0xd3, 0xc1 } };
    // {2C39AE40-7D2E-5044-804E-8B6799D4CF9E}
    const IID IID_ISession2 = { 0x2c39ae40, 0x7d2e, 0x5044, { 0x80, 0x4e, 0x8b, 0x67, 0x99, 0xd4, 0xcf, 0x9e } };
    // {F2CDD966-22AE-5EA1-9596-3A289344C3BE}
    const IID IID_ISession3 = { 0xf2cdd966, 0x22ae, 0x5ea1, { 0x95, 0x96, 0x3a, 0x28, 0x93, 0x44, 0xc3, 0xbe } };
    // {30D5A829-7FA4-4026-83BB-D75BAE4EA99E}
    const IID IID_IClosable = { 0x30d5a829, 0x7fa4, 0x4026, { 0x83, 0xbb, 0xd7, 0x5b, 0xae, 0x4e, 0xa9, 0x9e } };

    struct IGraphicsCaptureItem : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE get_DisplayName(HSTRING* value) = 0;
        virtual HRESULT STDMETHODCALLTYPE get_Size(SizeInt32* value) = 0;
        virtual HRESULT STDMETHODCALLTYPE add_Closed(IUnknown* handler, EventToken* token) = 0;
        virtual HRESULT STDMETHODCALLTYPE remove_Closed(EventToken token) = 0;
    };
    struct IGraphicsCaptureItemInterop : IUnknown
    {
        virtual HRESULT STDMETHODCALLTYPE CreateForWindow(HWND window, REFIID riid, void** result) = 0;
        virtual HRESULT STDMETHODCALLTYPE CreateForMonitor(HMONITOR monitor, REFIID riid, void** result) = 0;
    };
    struct IGraphicsCaptureSession : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE StartCapture() = 0;
    };
    struct IGraphicsCaptureSession2 : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE get_IsCursorCaptureEnabled(uint8_t* value) = 0;
        virtual HRESULT STDMETHODCALLTYPE put_IsCursorCaptureEnabled(uint8_t value) = 0;
    };
    struct IGraphicsCaptureSession3 : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE get_IsBorderRequired(uint8_t* value) = 0;
        virtual HRESULT STDMETHODCALLTYPE put_IsBorderRequired(uint8_t value) = 0;
    };
    struct IDirect3D11CaptureFrame : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE get_Surface(IInspectable** value) = 0;
        virtual HRESULT STDMETHODCALLTYPE get_SystemRelativeTime(int64_t* value) = 0;
        virtual HRESULT STDMETHODCALLTYPE get_ContentSize(SizeInt32* value) = 0;
    };
    struct IDirect3D11CaptureFramePool : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE Recreate(IInspectable* device, int32_t format, int32_t buffers, SizeInt32 size) = 0;
        virtual HRESULT STDMETHODCALLTYPE TryGetNextFrame(IDirect3D11CaptureFrame** frame) = 0;
        virtual HRESULT STDMETHODCALLTYPE add_FrameArrived(IUnknown* handler, EventToken* token) = 0;
        virtual HRESULT STDMETHODCALLTYPE remove_FrameArrived(EventToken token) = 0;
        virtual HRESULT STDMETHODCALLTYPE CreateCaptureSession(IGraphicsCaptureItem* item, IGraphicsCaptureSession** session) = 0;
        virtual HRESULT STDMETHODCALLTYPE get_DispatcherQueue(IInspectable** value) = 0;
    };
    struct IDirect3D11CaptureFramePoolStatics2 : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE CreateFreeThreaded(IInspectable* device, int32_t format, int32_t buffers,
                                                             SizeInt32 size, IDirect3D11CaptureFramePool** pool) = 0;
    };
    struct IDirect3DDxgiInterfaceAccess : IUnknown
    {
        virtual HRESULT STDMETHODCALLTYPE GetInterface(REFIID iid, void** p) = 0;
    };
    struct IClosable : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE Close() = 0;
    };

    typedef HRESULT(WINAPI* CreateD3DDeviceFn)(IDXGIDevice*, IInspectable**);

    template <class T> void SafeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

    template <class T> void CloseAndRelease(T*& p)
    {
        if (!p) return;
        IClosable* c = nullptr;
        if (SUCCEEDED(p->QueryInterface(IID_IClosable, reinterpret_cast<void**>(&c))) && c) { c->Close(); c->Release(); }
        p->Release();
        p = nullptr;
    }

    HRESULT GetFactory(const wchar_t* cls, REFIID iid, void** out)
    {
        HSTRING s = nullptr;
        HRESULT hr = WindowsCreateString(cls, (UINT32)wcslen(cls), &s);
        if (FAILED(hr)) return hr;
        hr = RoGetActivationFactory(s, iid, out);
        WindowsDeleteString(s);
        return hr;
    }
}

using namespace wgcabi;

void CaptureGlobalInit()
{
    RoInitialize(RO_INIT_MULTITHREADED);
}

struct WindowCapture::Impl
{
    IInspectable*                device = nullptr;   // IDirect3DDevice
    IGraphicsCaptureItem*        item = nullptr;
    IDirect3D11CaptureFramePool* pool = nullptr;
    IGraphicsCaptureSession*     session = nullptr;
    IDirect3D11CaptureFrame*     current = nullptr;
    SizeInt32 poolSize{};
    SizeInt32 pendingSize{};
    bool needRecreate = false;
    HANDLE frameEvent = nullptr;     // a 1 ms waitable timer: new frames are polled for
    HWND target = nullptr;
    bool running = false;
};

WindowCapture::WindowCapture() : m(std::make_unique<Impl>())
{
    m->frameEvent = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!m->frameEvent) m->frameEvent = CreateWaitableTimerW(nullptr, FALSE, nullptr);
}

WindowCapture::~WindowCapture()
{
    Stop();
    if (m->frameEvent) CloseHandle(m->frameEvent);
}

bool WindowCapture::Running() const { return m->running; }
bool WindowCapture::Closed() const { return m->target && !IsWindow(m->target); }
HANDLE WindowCapture::FrameEvent() const { return m->frameEvent; }

bool WindowCapture::Start(ID3D11Device* d3d, HWND target)
{
    Stop();
    HRESULT hr = S_OK;
    const char* step = "";
    IDXGIDevice* dxgi = nullptr;
    IInspectable* insp = nullptr;
    IGraphicsCaptureItemInterop* interop = nullptr;
    IDirect3D11CaptureFramePoolStatics2* statics = nullptr;

    do
    {
        step = "D3D device";
        static const CreateD3DDeviceFn createDevice = reinterpret_cast<CreateD3DDeviceFn>(
            reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"d3d11.dll"), "CreateDirect3D11DeviceFromDXGIDevice")));
        if (!createDevice) { hr = E_NOINTERFACE; break; }
        if (FAILED(hr = d3d->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgi)))) break;
        if (FAILED(hr = createDevice(dxgi, &insp))) break;
        if (FAILED(hr = insp->QueryInterface(IID_IDirect3DDevice, reinterpret_cast<void**>(&m->device)))) break;

        step = "capture item";
        if (FAILED(hr = GetFactory(L"Windows.Graphics.Capture.GraphicsCaptureItem", IID_IGraphicsCaptureItemInterop,
                                   reinterpret_cast<void**>(&interop)))) break;
        if (FAILED(hr = interop->CreateForWindow(target, IID_IGraphicsCaptureItem, reinterpret_cast<void**>(&m->item)))) break;
        if (FAILED(hr = m->item->get_Size(&m->poolSize))) break;

        step = "frame pool";
        if (FAILED(hr = GetFactory(L"Windows.Graphics.Capture.Direct3D11CaptureFramePool", IID_IFramePoolStatics2,
                                   reinterpret_cast<void**>(&statics)))) break;
        if (FAILED(hr = statics->CreateFreeThreaded(m->device, kBGRA8, 2, m->poolSize, &m->pool))) break;

        step = "session";
        if (FAILED(hr = m->pool->CreateCaptureSession(m->item, &m->session))) break;
        IGraphicsCaptureSession2* s2 = nullptr;
        if (SUCCEEDED(m->session->QueryInterface(IID_ISession2, reinterpret_cast<void**>(&s2))) && s2)
        {
            s2->put_IsCursorCaptureEnabled(0);
            s2->Release();
        }
        IGraphicsCaptureSession3* s3 = nullptr;
        if (SUCCEEDED(m->session->QueryInterface(IID_ISession3, reinterpret_cast<void**>(&s3))) && s3)
        {
            if (FAILED(s3->put_IsBorderRequired(0))) Log("Capture: Windows keeps the yellow capture border (harmless)");
            s3->Release();
        }

        step = "start";
        if (FAILED(hr = m->session->StartCapture())) break;
    } while (false);

    SafeRelease(dxgi);
    SafeRelease(insp);
    SafeRelease(interop);
    SafeRelease(statics);

    if (FAILED(hr))
    {
        Log("Capture: failed at %s (0x%08X)", step, (unsigned)hr);
        Stop();
        return false;
    }

    LARGE_INTEGER due{};
    due.QuadPart = -10000;   // 1 ms, then every 1 ms
    SetWaitableTimer(m->frameEvent, &due, 1, nullptr, nullptr, FALSE);

    m->target = target;
    m->running = true;
    Log("Capture: started, %d x %d", m->poolSize.Width, m->poolSize.Height);
    return true;
}

void WindowCapture::Stop()
{
    if (m->frameEvent) CancelWaitableTimer(m->frameEvent);
    // Closing a capture asks Windows' capture service (in another process) to
    // end it, and that call waits for the answer. When the game is closing or
    // stuck itself, the answer can take a long time or never come (this froze
    // StereoForge when Battlefield 6 closed). So the closing happens on a
    // thread of its own and StereoForge carries on at once. The objects are
    // free-threaded and this process's threads share one Windows Runtime
    // apartment, so another thread may close them.
    struct Old { IDirect3D11CaptureFrame* current; IGraphicsCaptureSession* session; IDirect3D11CaptureFramePool* pool;
                 IGraphicsCaptureItem* item; IInspectable* device; };
    Old* old = new (std::nothrow) Old{ m->current, m->session, m->pool, m->item, m->device };
    m->current = nullptr; m->session = nullptr; m->pool = nullptr; m->item = nullptr; m->device = nullptr;
    auto closeAll = [](Old* o) {
        const ULONGLONG t0 = GetTickCount64();
        CloseAndRelease(o->current);
        CloseAndRelease(o->session);
        CloseAndRelease(o->pool);
        SafeRelease(o->item);
        SafeRelease(o->device);
        const ULONGLONG ms = GetTickCount64() - t0;
        if (ms >= 1000) Log("Capture: closing the old capture took %.1f s (done in the background)", ms / 1000.0);
        delete o;
    };
    if (old)
    {
        bool started = false;
        try
        {
            std::thread([closeAll, old] {
                RoInitialize(RO_INIT_MULTITHREADED);
                closeAll(old);
                RoUninitialize();
            }).detach();
            started = true;
        }
        catch (...) {}
        if (!started) closeAll(old);   // no thread to be had: close here, as before
    }
    m->needRecreate = false;
    m->running = false;
    m->target = nullptr;
}

bool WindowCapture::AcquireLatest(ID3D11Texture2D** texture, UINT& contentW, UINT& contentH)
{
    *texture = nullptr;
    if (!m->running || !m->pool) return false;

    IDirect3D11CaptureFrame* latest = nullptr;
    for (;;)
    {
        IDirect3D11CaptureFrame* f = nullptr;
        if (FAILED(m->pool->TryGetNextFrame(&f)) || !f) break;
        CloseAndRelease(latest);
        latest = f;
    }
    if (!latest) return false;

    CloseAndRelease(m->current);
    m->current = latest;

    SizeInt32 cs{};
    latest->get_ContentSize(&cs);
    if (cs.Width > 0 && cs.Height > 0 && (cs.Width != m->poolSize.Width || cs.Height != m->poolSize.Height))
    {
        m->pendingSize = cs;
        m->needRecreate = true;
    }

    IInspectable* surface = nullptr;
    IDirect3DDxgiInterfaceAccess* access = nullptr;
    HRESULT hr = latest->get_Surface(&surface);
    if (SUCCEEDED(hr) && surface) hr = surface->QueryInterface(IID_IDxgiInterfaceAccess, reinterpret_cast<void**>(&access));
    if (SUCCEEDED(hr) && access) hr = access->GetInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(texture));
    SafeRelease(access);
    SafeRelease(surface);
    if (FAILED(hr) || !*texture) { *texture = nullptr; return false; }

    D3D11_TEXTURE2D_DESC d{};
    (*texture)->GetDesc(&d);
    const int cw = cs.Width > 0 ? cs.Width : (int)d.Width;
    const int ch = cs.Height > 0 ? cs.Height : (int)d.Height;
    contentW = (UINT)std::max(1, std::min((int)d.Width, cw));
    contentH = (UINT)std::max(1, std::min((int)d.Height, ch));
    return true;
}

void WindowCapture::ReleaseFrame()
{
    CloseAndRelease(m->current);
    if (m->needRecreate && m->pool && m->pendingSize.Width > 0 && m->pendingSize.Height > 0)
    {
        m->poolSize = m->pendingSize;
        if (SUCCEEDED(m->pool->Recreate(m->device, kBGRA8, 2, m->poolSize)))
            Log("Capture: window resized to %d x %d", m->poolSize.Width, m->poolSize.Height);
    }
    m->needRecreate = false;
}
