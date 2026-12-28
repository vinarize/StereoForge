// The GPU side: copies the game's frame, feeds the depth engine, refines the
// depth along colour edges, and draws both eyes with occlusion-correct parallax
// into a shared side-by-side texture for Stereo Loom.
#pragma once
class MetricCalibrator;
#include <vector>
#include <functional>
#include <cstdint>
#include "crop.h"
#include "gputimer.h"
#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <string>

struct Config;

// Something drawn on top of the 3D picture on the screen (the TV menu, the
// translation caption), for screen captures: premultiplied BGRA.
struct ScreenOverlay
{
    std::vector<BYTE> px;
    RECT rect{};        // where on the screen
    float alpha = 1.0f;
};
struct DepthResult;
class DepthEngine;

// Bench: reads a PNG or JPEG as 32-bit BGRA (rows w * 4 bytes apart).
bool ReadImageBgra(const std::wstring& path, UINT& w, UINT& h, std::vector<BYTE>& px, std::string& error);

class Renderer
{
public:
    // Creates the Direct3D 11 device. gpuIndex -1: the card with the most memory.
    bool Init(int gpuIndex);
    bool LoadShaders(const std::wstring& file);
    // AI gap fill: its shaders (gapnet.hlsl beside the main shader) and trained
    // weights (models\gapnet.bin). False (with the reason in the log) leaves it off.
    bool LoadGapNet(const std::wstring& shaderFile, const std::wstring& weightsFile);
    bool GapNetReady() const { return m_gapReady; }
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
    // The TV menu and caption drawn into the picture itself (both eyes alike, so at screen depth),
    // instead of as windows over the 3D output. SetOverlays: what they show and where on the
    // screen, with the 3D output's place on the screen; none: the picture as it is.
    // Compose (outside the frame's own work): the picture with them, when either changed.
    // Shown / ShownSrv: what to weave (the picture with them, or the plain picture).
    void SetOverlays(const std::vector<ScreenOverlay>& overlays, const RECT& area);
    void Compose(unsigned long long outSeq);
    ID3D11Texture2D* Shown() const { return m_ovActive && m_final ? m_final.Get() : m_out.Get(); }
    ID3D11ShaderResourceView* ShownSrv() const { return m_ovActive && m_final ? m_finalSrv.Get() : m_outSrv.Get(); }
    ID3D11ShaderResourceView* OutputSrv() const { return m_outSrv.Get(); }
    ID3D11DeviceContext* Context() const { return m_ctx.Get(); }
    UINT EyeWidth() const { return m_eyeW; }
    UINT EyeHeight() const { return m_eyeH; }
    // Live translation: the game's picture from `topFrac` of its height down, as grey levels
    // (halved if over 2,560 wide). Double-buffered: it hands over the copy asked for last
    // time and asks for the next, so the graphics card never waits. False until there's one.
    // mode: 0 brightness, 1 the lowest of R, G, B (white text on a coloured box), 2 the highest (coloured text),
    // 3 the colour picture itself (BGRA, 4 bytes a pixel).
    bool ReadSourceGray(float topFrac, std::vector<uint8_t>& gray, UINT& w, UINT& h, int mode = 0);
    bool HasDepth() const { return m_haveDepth; }

    void ReleaseFrameResources();

    // Saves the last side-by-side picture as <base>_3d.png and its depth map
    // as <base>_depth.png. False (with the reason) if there's nothing to save.
    // Also the picture it was made from, as <base>_src.png (unless saveSource
    // is false), so the bench can make the same frame again exactly.
    // overlays/area: what sits on top of the 3D picture on the screen, and where the 3D
    // picture is; with any, _3d.png shows them (as seen) and _3d_clean.png is without.
    bool SaveFrame(const std::wstring& base, std::string& error, bool saveSource = true,
                   const std::vector<ScreenOverlay>* overlays = nullptr, RECT area = RECT{});
    // Training frames: copy the game's picture (and, with game depth live, the
    // depth) to CPU-readable copies now; TakeTrainingCopy hands them out on a
    // later frame, once the copy is done, so nothing waits for the GPU.
    void QueueTrainingCopy();
    // Called between the frame's stages (and in its long CPU loops): lets the
    // owner weave the last finished picture when a screen refresh comes due, so
    // making a new frame never makes the eye-tracked weave miss a refresh.
    void SetYield(std::function<void()> f) { m_yield = std::move(f); }
    // Automatic pop-out: the screen depth in use (or the slider's when it's off).
    float Convergence(const Config& cfg) const;
    bool AutoConvActive() const { return m_autoConv >= 0.0f; }
    float AutoSubject() const { return m_autoSubject; }
    bool TakeTrainingCopy(std::vector<BYTE>& bgra, UINT& w, UINT& h, std::vector<uint16_t>& depth, UINT& dw, UINT& dh, bool& gameDepth);
    // Draws a side-by-side test pattern (no game needed): squares behind, at
    // and in front of the screen, and an L / R mark for each eye.
    bool DrawTestPattern(UINT eyeW, UINT eyeH, float strength, bool swapEyes);
    bool DrawTestScene(UINT eyeW, UINT eyeH, const Config& cfg);   // made-up picture + depth through the real 3D path

private:
    template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;

    bool EnsureSource(UINT w, UINT h);
    bool EnsureMotion(int mw, int mh, int lowW, int lowH);
    void DrawEyes(const Config& cfg, bool showDepth, ID3D11ShaderResourceView* stereoDepth, UINT eyeW, UINT eyeH);
    bool m_testScene = false;
    UINT m_testW = 0, m_testH = 0;
    bool EnsureOutput(UINT eyeW, UINT eyeH);
    bool EnsureSmall(int w, int h);
    bool EnsureLow(int w, int h, int gw, int gh);
    void UploadDepth(const DepthResult& r, const Config& cfg);
    void SetParams(float lowTexelX, float lowTexelY, float guideTexelX, float guideTexelY,
                   float eyeSign, const Config& cfg, bool showDepth);
    void Draw(ID3D11RenderTargetView* rtv, float x, float y, float w, float h,
              ID3D11PixelShader* ps, ID3D11ShaderResourceView* const* srvs, UINT count);

    ComPtr<ID3D11Device>        m_dev;
    ComPtr<ID3D11DeviceContext> m_ctx;
    int          m_adapterIndex = 0;
    std::wstring m_adapterName;

    ComPtr<ID3D11VertexShader> m_vs;
    ComPtr<ID3D11PixelShader>  m_psDown, m_psUp, m_psStereo, m_psGame, m_psCopySbs, m_psGrow, m_psMotion, m_psWarp, m_psSmoothV, m_psGlobal, m_psSteady, m_psMatteBg, m_psSoftDepth, m_psThinFill;
    bool m_gameLive = false;
    float m_eyeScale = 1.0f;
    bool  m_previewShifted = false;   // both halves show the shifted eye (flat), for tuning
    float m_domOverride = -1.0f;      // A/B hotkey: a dominance used instead of the setting (-1 = none)
public:
    void SetPreviewShifted(bool on) { m_previewShifted = on; }
    // Bench: a saved depth map (0 far .. 1 near, after the edge refinement)
    // used in place of the model's, so a capture's frame comes out the same.
    // Empty: the model's own.
    // Bench: the side-by-side picture isn't shared with another program.
    void SetNoShare(bool on) { m_noShare = on; }
    // Bench: SaveFrame also writes the in-between steps (<base>_x_*.png).
    void SetDumpExtras(bool on) { m_dumpExtras = on; }
    void SetDepthOnly16(bool on) { m_depthOnly16 = on; }   // bench: only the depth, as 16-bit (_depth16.png), for training labels
    void SetDepthOverride(std::vector<float> d, UINT w, UINT h) { m_inj = std::move(d); m_injW = w; m_injH = h; }
    // Real-world depth: the metric calibration (null: none).
    void SetMetric(class MetricCalibrator* m) { m_metric = m; }
    // Close-up depth: the second depth engine (same model) for the crop pass (null: none).
    void SetCropEngine(DepthEngine* e) { m_cropEng = e; }
    // Soft hair edges: the matting model's engine (null: none).
    void SetMatteEngine(DepthEngine* e) { m_matteEng = e; }
    bool SoftActive() const { return m_softWeight > 0.5f; }
    // GPU timers for the stats: the stages of a frame.
    enum { GT_SHRINK, GT_DEPTHIN, GT_UPSAMPLE, GT_EDGES, GT_STEADY, GT_EYES };
    GpuTimer& Timer() { return m_gt; }
    // For the stats: is the close-up depth in use, its fit, the crop.
    bool CropActive() const { return m_cropWeight > 0.5f; }
    bool SteadyActive() const { return m_steadyActive; }
    float CropAgreement() const { return m_cropCorr; }
    unsigned CropRejected() const { return m_cropRejected; }
    float RealDepthGain() const { return m_realGain; }   // last gain used (0: not in use)
    bool PreviewShifted() const { return m_previewShifted; }
    void SetDominanceOverride(float d) { m_domOverride = d; }
    bool MotionCompActive() const { return m_mcActive; }
private:
    std::vector<float> m_inj;
    bool m_noShare = false, m_dumpExtras = false, m_depthOnly16 = false;
    UINT m_injW = 0, m_injH = 0;
private:   // the eye being drawn: its share of the 3D shift (dominant eye)
    bool m_havePrevGame = false;
    ComPtr<ID3D11Texture2D> m_depthPrev;
    ComPtr<ID3D11ShaderResourceView> m_depthPrevSrv;
    ComPtr<ID3D11Buffer>       m_cb;
    ComPtr<ID3D11SamplerState> m_linear, m_point;
    std::string m_shaderError;

    // the game's frame (typeless: read as sRGB for the picture, as plain for the model)
    ComPtr<ID3D11Texture2D>          m_trainImg, m_trainDepth;
    bool m_trainPending = false, m_trainHasDepth = false;
    int  m_trainAge = 0;
    ComPtr<ID3D11Texture2D>          m_src;
    ComPtr<ID3D11ShaderResourceView> m_srcSrgb, m_srcUnorm;
    UINT m_srcW = 0, m_srcH = 0;

    // the model's input, and a ring of copies the processor reads back a frame
    // or two later (so neither side ever waits for the other)
    static const int kRing = 3;
    GpuTimer m_gt;
    // Close-up depth (crop pass)
    DepthEngine* m_cropEng = nullptr;
    ComPtr<ID3D11Texture2D> m_cropSmall, m_cropStaging[kRing];
    ComPtr<ID3D11RenderTargetView> m_cropSmallRtv;
    long long m_cropSlotFrame[kRing] = { -1, -1, -1 };
    CropRect m_cropSlotRect[kRing];
    ComPtr<ID3D11Texture2D> m_cropDepth, m_cropGuide;
    ComPtr<ID3D11ShaderResourceView> m_cropDepthSrv, m_cropGuideSrv;
    int m_cropDW = 0, m_cropDH = 0, m_cropGW = 0, m_cropGH = 0;
    CropRect m_cropTarget, m_cropShow;
    bool m_cropTargetSet = false;
    struct CropJob { long long tag = -1; CropRect rect; };
    CropJob m_cropJobs[8];
    int m_cropJobNext = 0;
    unsigned m_cropCounter = 0;
    // a crop result waiting for its main depth map
    std::vector<float> m_cropResDepth;
    std::vector<uint8_t> m_cropResGuide;
    int m_cropResW = 0, m_cropResH = 0, m_cropResGW = 0, m_cropResGH = 0;
    long long m_cropResTag = -1;
    bool m_cropResWaiting = false;
    long long m_cropShowTag = -100;    // the frame the crop on screen came from
    float m_cropWeight = 0.0f, m_cropCorr = 0.0f;
    unsigned m_cropRejected = 0;
    float m_paramCropOn = 0.0f;        // what SetParams puts in the constant buffer
    std::vector<float> m_lastFull;     // the newest main depth map (before real-world depth), for fitting
    int m_lastFullW = 0, m_lastFullH = 0;
    long long m_lastFullTag = -100;
    float m_lut[1025];                 // real-world depth's curve for the newest map
    bool m_lutOn = false;
    std::vector<float> m_cropOut;
    bool EnsureCropSmall(int w, int h);
    void StageCrop(int slot, int mw, int mh, const Config& cfg);
    void SubmitCrop(int slot, int mw, int mh, long long tag, const Config& cfg);
    void ComposeCrop();
    ComPtr<ID3D11Texture2D>        m_small, m_staging[kRing];
    ComPtr<ID3D11RenderTargetView> m_smallRtv;
    int m_smallW = 0, m_smallH = 0;
    long long m_slotFrame[kRing] = { -1, -1, -1 };   // frame each copy holds (-1: none / used)
    long long m_frameNo = 0;
    int m_pendingSlot = -1;          // with a depth rate cap: the copy waiting to be read back
    long long m_slotSrc[kRing] = { -1, -1, -1 };   // source frame number in each copy (the depth job's tag)
    long long m_pendingSrc = -1;

    long long m_srcNo = 0;           // every source frame, numbered (tags the depth jobs)

    // Motion compensation: the current picture (small), each block's motion
    // since the depth's frame, and the depth moved to match.
    ComPtr<ID3D11Texture2D>          m_cur, m_motion, m_depthWarp;
    ComPtr<ID3D11RenderTargetView>   m_curRtv, m_motionRtv, m_depthWarpRtv;
    ComPtr<ID3D11ShaderResourceView> m_curSrv, m_motionSrv, m_depthWarpSrv;
    int m_mcW = 0, m_mcH = 0, m_mcLowW = 0, m_mcLowH = 0;
    bool m_mcActive = false;
    // Background memory (see the shader): last frame's small picture, the
    // camera's motion since, and two copies of the memory (read one, write the other).
    ComPtr<ID3D11Texture2D>          m_prevCur, m_motion2, m_global;
    ComPtr<ID3D11ShaderResourceView> m_prevCurSrv, m_motion2Srv, m_globalSrv;
    ComPtr<ID3D11RenderTargetView>   m_motion2Rtv, m_globalRtv;
    bool m_havePrevCur = false;
    // Steadier edges
    ComPtr<ID3D11Texture2D> m_steady[2];
    ComPtr<ID3D11RenderTargetView> m_steadyRtv[2];
    ComPtr<ID3D11ShaderResourceView> m_steadySrv[2];
    UINT m_steadyW = 0, m_steadyH = 0;
    int m_steadyIdx = 0;
    bool m_haveSteady = false, m_steadyActive = false;
    bool EnsureSteady();
    // Soft hair edges
    DepthEngine* m_matteEng = nullptr;
    ComPtr<ID3D11Texture2D> m_alphaLow, m_alphaWarp, m_bgLow, m_soft[2], m_thin;
    ComPtr<ID3D11ShaderResourceView> m_alphaLowSrv, m_alphaWarpSrv, m_bgLowSrv, m_softSrv[2], m_thinSrv;
    ComPtr<ID3D11RenderTargetView> m_alphaWarpRtv, m_bgLowRtv, m_softRtv[2], m_thinRtv;
    int m_alphaW = 0, m_alphaH = 0;
    UINT m_softW = 0, m_softH = 0;
    long long m_alphaTag = -100;
    bool m_haveAlpha = false;
    float m_softWeight = 0.0f, m_paramSoftOn = 0.0f;
    float m_viewX0 = 0.0f, m_viewW = 0.0f, m_viewH = 0.0f;   // PAL pass: the eye view being filtered
    ComPtr<ID3D11PixelShader> m_psPal, m_psPicture, m_psCopy2d;
    ComPtr<ID3D11Texture2D> m_palCopy;
    ComPtr<ID3D11ShaderResourceView> m_palCopySrv;
    unsigned m_softCounter = 0;
    std::vector<uint8_t> m_matteIn;
    ID3D11ShaderResourceView* m_alphaUse = nullptr;   // this frame's matte (moved with the picture, or as it came)
    bool m_softFrame = false;                         // soft edges drawn this frame
    void SubmitMatte(const uint8_t* data, size_t pitch, int w, int h, long long tag, const Config& cfg);
    bool EnsureSoftFull();
    ID3D11RenderTargetView* m_secondRtv = nullptr;   // a second target for the next Draw (memory update)
    LARGE_INTEGER m_lastFeed{};      // when the depth engine was last fed

    // ---- AI gap fill (gapnet.hlsl): a small U-Net that redraws the gaps ----
    struct GapLayer { int oc4, ic4, wOff, bOff, stride, dil, up, first; };
    struct GapArray { ComPtr<ID3D11Texture2D> tex; ComPtr<ID3D11ShaderResourceView> srv; ComPtr<ID3D11UnorderedAccessView> uav; int w = 0, h = 0, slices = 0; };
    struct GapMap   { ComPtr<ID3D11Texture2D> tex; ComPtr<ID3D11ShaderResourceView> srv; ComPtr<ID3D11UnorderedAccessView> uav; };
    bool m_gapReady = false;
    std::vector<GapLayer> m_gapLayers;
    ComPtr<ID3D11ComputeShader> m_csGapAct, m_csGapDilate, m_csGapConv[9];   // conv by output groups: [3], [4], [6], [8]
    ComPtr<ID3D11PixelShader>   m_psGapOut;
    ComPtr<ID3D11Buffer> m_gapCb, m_gapWts;
    ComPtr<ID3D11ShaderResourceView> m_gapWtsSrv;
    ComPtr<ID3D11Texture2D> m_aux, m_outCopy;
    ComPtr<ID3D11RenderTargetView> m_auxRtv;
    ComPtr<ID3D11ShaderResourceView> m_auxSrv, m_outCopySrv;
    GapArray m_gE0, m_gD0, m_gT1, m_gE1, m_gT2, m_gU2, m_gE2, m_gT3, m_gU3;
    GapMap m_gActRaw, m_gActTmp, m_gAct[7];   // where each layer works: the gaps grown by 19, 15, 11, 6, 4, 3, 2 activity texels (8 eye pixels each)
    UINT m_gapEyeW = 0, m_gapEyeH = 0;
    float m_paramAiGap = 0.0f;
    bool m_aiGapOn = false;              // this frame: AI gap fill in use
    bool m_gapEye[2] = { false, false };   // which eyes this frame's gaps were marked in
    bool EnsureGapNet(UINT eyeW, UINT eyeH);
    bool EnsureGapTargets();
    void ReleaseGapNet();
    void RunGapNet(UINT eyeW, UINT eyeH);
    void RunPost(const Config& cfg, UINT eyeW, UINT eyeH, ID3D11PixelShader* ps);
    ComPtr<ID3D11Texture2D> m_ocrStage[2];   // live translation: the picture's lower part, read back
    UINT m_ocrW = 0, m_ocrH = 0, m_ocrY0 = 0;
    bool m_ocrPend[2] = {};
    int m_ocrIdx = 0;

    // the depth map as it came from the model, and the picture it was made from
    ComPtr<ID3D11Texture2D>          m_depthLow, m_guide;
    ComPtr<ID3D11ShaderResourceView> m_depthLowSrv, m_guideSrv;
    int m_lowW = 0, m_lowH = 0, m_guideW = 0, m_guideH = 0;
    bool m_haveDepth = false;

    // the refined depth map (half the eye's size) and the shared side-by-side picture
    ComPtr<ID3D11Texture2D>          m_depthFull, m_out;
    // The picture with the TV menu and caption in it.
    struct Overlay { ComPtr<ID3D11Texture2D> tex; ComPtr<ID3D11ShaderResourceView> srv; UINT w = 0, h = 0; float x = 0, y = 0, sw = 0, sh = 0; };
    std::vector<Overlay> m_overlays;
    size_t m_ovCount = 0;
    bool m_ovActive = false, m_ovDirty = false;
    unsigned long long m_composedSeq = ~0ull;
    ComPtr<ID3D11Texture2D> m_final;
    ComPtr<ID3D11RenderTargetView> m_finalRtv;
    ComPtr<ID3D11ShaderResourceView> m_finalSrv;
    ComPtr<ID3D11VertexShader> m_ovVs;
    ComPtr<ID3D11PixelShader> m_ovPs;
    ComPtr<ID3D11BlendState> m_ovBlend;
    ComPtr<ID3D11RasterizerState> m_ovRaster;
    bool m_ovFailed = false;
    ComPtr<ID3D11RenderTargetView>   m_depthFullRtv, m_outRtv;
    ComPtr<ID3D11ShaderResourceView> m_outSrv;
    ComPtr<ID3D11ShaderResourceView> m_depthFullSrv;
    ComPtr<ID3D11Texture2D>          m_depthTmp;
    ComPtr<ID3D11RenderTargetView>   m_depthTmpRtv;
    ComPtr<ID3D11ShaderResourceView> m_depthTmpSrv;
    ComPtr<ID3D11Texture2D>          m_depthGrow;
    ComPtr<ID3D11RenderTargetView>   m_depthGrowRtv;
    ComPtr<ID3D11ShaderResourceView> m_depthGrowSrv;
    UINT m_eyeW = 0, m_eyeH = 0, m_fullW = 0, m_fullH = 0;
    HANDLE m_sharedHandle = nullptr;
    class MetricCalibrator* m_metric = nullptr;
    std::vector<float> m_remap;
    float m_realGain = 0.0f;
    std::function<void()> m_yield;
    bool m_outFresh = false;   // the 3D picture was just remade (new size): nothing to weave until this frame's eyes are drawn
    void YieldToWeave() { if (m_yield && !m_outFresh) m_yield(); }
    // Automatic pop-out: the screen depth gliding toward the target the depth maps give.
    float m_autoConv = -1.0f, m_autoTarget = -1.0f, m_autoRaw = -1.0f, m_autoSubject = 0.0f;
    bool m_autoSnap = false;
    long long m_autoLastQpc = 0;
    void AutoConvFromDepth(const DepthResult& r, const Config& cfg);
    void AutoConvStep(const Config& cfg);
};
