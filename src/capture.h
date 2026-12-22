// Window capture with Windows.Graphics.Capture: reads the game's frames straight
// from the desktop compositor on the GPU, even while other windows cover it.
#pragma once
#include <windows.h>
#include <d3d11.h>
#include <memory>

void CaptureGlobalInit();   // once, at start-up (Windows Runtime apartment)

class WindowCapture
{
public:
    WindowCapture();
    ~WindowCapture();

    bool Start(ID3D11Device* device, HWND target);
    void Stop();
    bool Running() const;
    bool Closed() const;          // the window went away
    HANDLE FrameEvent() const;    // signalled when a new frame arrives

    // The newest frame, if one arrived since last time. The texture is AddRef'd
    // (Release it) and stays valid until ReleaseFrame(). contentW/H: the valid area.
    bool AcquireLatest(ID3D11Texture2D** texture, UINT& contentW, UINT& contentH);
    void ReleaseFrame();

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};
