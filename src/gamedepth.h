// The game's own depth buffer, from the StereoForge ReShade add-on
// (reshade/StereoForgeDepth.addon64 + StereoForgeDepth.fx).
//
// The add-on says what size it needs ("Local\StereoForgeGameDepth"),
// StereoForge makes a shared texture that size and says where it is
// ("Local\StereoForgeDepthTarget"), and the add-on copies the depth into it
// every frame. (StereoForge makes it because Direct3D 12 games can open a
// Direct3D 11 shared texture, but Direct3D 11 won't open theirs.)
#pragma once
#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <cstdint>

class GameDepth
{
public:
    ~GameDepth() { Close(); }

    // The depth for `target`'s game, or null (then StereoForge uses AI depth).
    ID3D11ShaderResourceView* Poll(ID3D11Device* dev, HWND target);
    bool Live() const { return m_live; }
    bool Failed() const { return m_failed; }   // the add-on is there but sharing didn't work
    void Close();

private:
    struct Request   // from the add-on; kept in step with it
    {
        uint32_t magic, version, pid, width, height, api;
        uint64_t hwnd;
        volatile uint32_t frame;
        uint32_t reserved;
    };
    struct Target    // to the add-on
    {
        uint32_t magic, version, pid, width, height, generation;
        uint64_t handle;
    };

    bool MakeTexture(ID3D11Device* dev, uint32_t w, uint32_t h);
    void DropTexture();

    HANDLE m_reqMap = nullptr;
    const Request* m_req = nullptr;
    HANDLE m_targetMap = nullptr;
    Target* m_target = nullptr;
    DWORD m_lastTry = 0;

    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_tex;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_srv;
    HANDLE m_handle = nullptr;
    uint32_t m_w = 0, m_h = 0, m_generation = 0;
    uint32_t m_lastFrame = 0;
    DWORD m_frameTick = 0, m_madeTick = 0;
    bool m_live = false, m_failed = false, m_everLive = false;
    bool m_otherWindowLogged = false;
};
