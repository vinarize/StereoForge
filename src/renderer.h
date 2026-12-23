// The GPU side: copies the game's frame, feeds the depth engine, refines the
// depth along colour edges, and draws both eyes with occlusion-correct parallax
// into a shared side-by-side texture for Stereo Loom.
#pragma once
#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <string>

struct Config;
struct DepthResult;
class DepthEngine;

class Renderer
{
public:
    // Creates the Direct3D 11 device. gpuIndex -1: the card with the most memory.
    bool Init(int gpuIndex);
    bool LoadShaders(const std::wstring& file);
    const std::string& ShaderError() const { return m_shaderError; }

    ID3D11Device* Device() const { return m_dev.Get(); }
    // The graphics driver reset or the card went away (the device must be made again).
    bool DeviceLost() const { return m_dev && m_dev->GetDeviceRemovedReason() != S_OK; }
    int AdapterIndex() const { return m_adapterIndex; }
    const std::wstring& AdapterName() const { return m_adapterName; }

    // One captured frame through every pass. The part used is cropX/Y, cropW x cropH
    // (a window's inside, without its title bar). False on a GPU error.
    bool ProcessFrame(ID3D11Texture2D* frame, UINT cropX, UINT cropY, UINT cropW, UINT cropH,
                      DepthEngine& depth, const Config& cfg, bool showDepth,
                      ID3D11ShaderResourceView* gameDepth = nullptr,    // the game's own depth, if shared
                      bool sbsInput = false);                            // the game already shows side-by-side 3D

    HANDLE SharedHandle() const { return m_sharedHandle; }   // side-by-side output
    ID3D11Texture2D* Output() const { return m_out.Get(); }
    ID3D11ShaderResourceView* OutputSrv() const { return m_outSrv.Get(); }
    ID3D11DeviceContext* Context() const { return m_ctx.Get(); }
    UINT EyeWidth() const { return m_eyeW; }
    UINT EyeHeight() const { return m_eyeH; }
    bool HasDepth() const { return m_haveDepth; }

    void ReleaseFrameResources();

    // Saves the last side-by-side picture as <base>_3d.png and its depth map
    // as <base>_depth.png. False (with the reason) if there's nothing to save.
    bool SaveFrame(const std::wstring& base, std::string& error);
    // Draws a side-by-side test pattern (no game needed): squares behind, at
    // and in front of the screen, and an L / R mark for each eye.
    bool DrawTestPattern(UINT eyeW, UINT eyeH, float strength, bool swapEyes);

private:
    template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;

    bool EnsureSource(UINT w, UINT h);
    bool EnsureHistory();
    bool EnsureMotion(int mw, int mh, int lowW, int lowH);
    bool EnsureOutput(UINT eyeW, UINT eyeH);
    bool EnsureSmall(int w, int h);
    bool EnsureLow(int w, int h, int gw, int gh);
    void UploadDepth(const DepthResult& r);
    void SetParams(float lowTexelX, float lowTexelY, float guideTexelX, float guideTexelY,
                   float eyeSign, const Config& cfg, bool showDepth);
    void Draw(ID3D11RenderTargetView* rtv, float x, float y, float w, float h,
              ID3D11PixelShader* ps, ID3D11ShaderResourceView* const* srvs, UINT count);

    ComPtr<ID3D11Device>        m_dev;
    ComPtr<ID3D11DeviceContext> m_ctx;
    int          m_adapterIndex = 0;
    std::wstring m_adapterName;

    ComPtr<ID3D11VertexShader> m_vs;
    ComPtr<ID3D11PixelShader>  m_psDown, m_psUp, m_psStereo, m_psGame, m_psCopySbs, m_psGrow, m_psMotion, m_psWarp;
    bool m_gameLive = false;
    float m_eyeScale = 1.0f;
    bool  m_previewShifted = false;   // both halves show the shifted eye (flat), for tuning
    float m_domOverride = -1.0f;      // A/B hotkey: a dominance used instead of the setting (-1 = none)
public:
    void SetPreviewShifted(bool on) { m_previewShifted = on; }
    bool PreviewShifted() const { return m_previewShifted; }
    void SetDominanceOverride(float d) { m_domOverride = d; }
    void SetVideoSync(bool on);
    bool VideoSyncActive() const { return m_videoSync; }
    int VideoSyncFrames() const { return m_videoSync ? m_syncShown : 0; }
    bool MotionCompActive() const { return m_mcActive; }
private:   // the eye being drawn: its share of the 3D shift (dominant eye)
    bool m_havePrevGame = false;
    ComPtr<ID3D11Texture2D> m_depthPrev;
    ComPtr<ID3D11ShaderResourceView> m_depthPrevSrv;
    ComPtr<ID3D11Buffer>       m_cb;
    ComPtr<ID3D11SamplerState> m_linear, m_point;
    std::string m_shaderError;

    // the game's frame (typeless: read as sRGB for the picture, as plain for the model)
    ComPtr<ID3D11Texture2D>          m_src;
    ComPtr<ID3D11ShaderResourceView> m_srcSrgb, m_srcUnorm;
    UINT m_srcW = 0, m_srcH = 0;

    // the model's input, and a ring of copies the processor reads back a frame
    // or two later (so neither side ever waits for the other)
    static const int kRing = 3;
    ComPtr<ID3D11Texture2D>        m_small, m_staging[kRing];
    ComPtr<ID3D11RenderTargetView> m_smallRtv;
    int m_smallW = 0, m_smallH = 0;
    long long m_slotFrame[kRing] = { -1, -1, -1 };   // frame each copy holds (-1: none / used)
    long long m_frameNo = 0;
    int m_pendingSlot = -1;          // with a depth rate cap: the copy waiting to be read back
    long long m_slotSrc[kRing] = { -1, -1, -1 };   // source frame number in each copy (the depth job's tag)
    long long m_pendingSrc = -1;

    // Video sync: the last few source frames, so the picture shown can be the
    // one the newest depth map was made from (videos only: it adds a delay).
    static const int kHist = 6;
    ComPtr<ID3D11Texture2D> m_hist[kHist];
    long long m_histId[kHist] = { -1, -1, -1, -1, -1, -1 };
    UINT m_histW = 0, m_histH = 0;
    long long m_srcNo = 0;           // every source frame, numbered
    long long m_depthTag = -1;       // the frame the depth map in use was made from
    float m_syncLag = 0.0f;          // how far the depth runs behind, in frames (smoothed)
    int m_syncShown = 0;             // how far behind the picture shown is
    bool m_videoSync = false;

    // Motion compensation: the current picture (small), each block's motion
    // since the depth's frame, and the depth moved to match.
    ComPtr<ID3D11Texture2D>          m_cur, m_motion, m_depthWarp;
    ComPtr<ID3D11RenderTargetView>   m_curRtv, m_motionRtv, m_depthWarpRtv;
    ComPtr<ID3D11ShaderResourceView> m_curSrv, m_motionSrv, m_depthWarpSrv;
    int m_mcW = 0, m_mcH = 0, m_mcLowW = 0, m_mcLowH = 0;
    bool m_mcActive = false;
    LARGE_INTEGER m_lastFeed{};      // when the depth engine was last fed

    // the depth map as it came from the model, and the picture it was made from
    ComPtr<ID3D11Texture2D>          m_depthLow, m_guide;
    ComPtr<ID3D11ShaderResourceView> m_depthLowSrv, m_guideSrv;
    int m_lowW = 0, m_lowH = 0, m_guideW = 0, m_guideH = 0;
    bool m_haveDepth = false;

    // the refined depth map (half the eye's size) and the shared side-by-side picture
    ComPtr<ID3D11Texture2D>          m_depthFull, m_out;
    ComPtr<ID3D11RenderTargetView>   m_depthFullRtv, m_outRtv;
    ComPtr<ID3D11ShaderResourceView> m_outSrv;
    ComPtr<ID3D11ShaderResourceView> m_depthFullSrv;
    ComPtr<ID3D11Texture2D>          m_depthGrow;
    ComPtr<ID3D11RenderTargetView>   m_depthGrowRtv;
    ComPtr<ID3D11ShaderResourceView> m_depthGrowSrv;
    UINT m_eyeW = 0, m_eyeH = 0, m_fullW = 0, m_fullH = 0;
    HANDLE m_sharedHandle = nullptr;
};
