// GPU timers: how long the graphics card spends on each stage of
// StereoForge's frame, from Direct3D timestamp queries. Results arrive a few
// frames later (read without waiting, so timing never slows anything down).
//
// The times are from one stage's start to its end on the GPU. When a game is
// keeping the card busy too, its work can run in between, so under heavy
// load they're an upper bound.
#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <chrono>

class GpuTimer
{
public:
    static const int kSections = 8;

    void Init(ID3D11Device* dev);
    void Reset();                             // device lost: the queries go
    void Begin(ID3D11DeviceContext* ctx);     // a frame (or other group of work) starts
    void Mark(ID3D11DeviceContext* ctx, int section);   // the end of a section (the time since the last mark)
    void End(ID3D11DeviceContext* ctx);
    void Poll(ID3D11DeviceContext* ctx);      // takes finished results (Begin does this too)

    float Ms(int section) const { return (section >= 0 && section < kSections) ? m_ms[section] : 0.0f; }
    float TotalMs() const { return m_total; }
    float PerSecond() const { return m_rate; }     // groups timed per second
    bool Have() const { return m_have; }

private:
    using ComQ = Microsoft::WRL::ComPtr<ID3D11Query>;
    struct Slot
    {
        ComQ disjoint, start, marks[kSections];
        int section[kSections] = {};
        int n = 0;
        bool pending = false;
    };
    static const int kSlots = 5;
    Slot m_slots[kSlots];
    ID3D11Device* m_dev = nullptr;
    int m_cur = 0;
    bool m_open = false, m_ok = false, m_have = false;
    float m_ms[kSections] = {}, m_total = 0.0f, m_rate = 0.0f;
    float m_sum[kSections] = {};
    float m_sumTotal = 0.0f;
    int m_count = 0;
    std::chrono::steady_clock::time_point m_windowStart{};
};
