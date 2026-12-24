#include "gputimer.h"

void GpuTimer::Init(ID3D11Device* dev)
{
    Reset();
    m_dev = dev;
    if (!dev) return;
    D3D11_QUERY_DESC dj{ D3D11_QUERY_TIMESTAMP_DISJOINT, 0 };
    D3D11_QUERY_DESC ts{ D3D11_QUERY_TIMESTAMP, 0 };
    for (Slot& s : m_slots)
    {
        if (FAILED(dev->CreateQuery(&dj, s.disjoint.GetAddressOf())) || FAILED(dev->CreateQuery(&ts, s.start.GetAddressOf()))) return;
        for (ComQ& q : s.marks)
            if (FAILED(dev->CreateQuery(&ts, q.GetAddressOf()))) return;
    }
    m_ok = true;
    m_windowStart = std::chrono::steady_clock::now();
}

void GpuTimer::Reset()
{
    for (Slot& s : m_slots)
    {
        s.disjoint.Reset(); s.start.Reset();
        for (ComQ& q : s.marks) q.Reset();
        s.n = 0; s.pending = false;
    }
    m_ok = m_open = m_have = false;
    m_cur = 0;
    m_dev = nullptr;
}

void GpuTimer::Begin(ID3D11DeviceContext* ctx)
{
    m_open = false;
    if (!m_ok || !ctx) return;
    Poll(ctx);
    Slot& s = m_slots[m_cur];
    if (s.pending) return;            // the GPU is far behind: skip timing this one
    ctx->Begin(s.disjoint.Get());
    ctx->End(s.start.Get());
    s.n = 0;
    m_open = true;
}

void GpuTimer::Mark(ID3D11DeviceContext* ctx, int section)
{
    if (!m_open || section < 0 || section >= kSections) return;
    Slot& s = m_slots[m_cur];
    if (s.n >= kSections) return;
    ctx->End(s.marks[s.n].Get());
    s.section[s.n++] = section;
}

void GpuTimer::End(ID3D11DeviceContext* ctx)
{
    if (!m_open) return;
    Slot& s = m_slots[m_cur];
    ctx->End(s.disjoint.Get());
    s.pending = true;
    m_cur = (m_cur + 1) % kSlots;
    m_open = false;
}

void GpuTimer::Poll(ID3D11DeviceContext* ctx)
{
    if (!m_ok || !ctx) return;
    for (int k = 0; k < kSlots; ++k)
    {
        Slot& s = m_slots[(m_cur + k) % kSlots];   // oldest first
        if (!s.pending) continue;
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj{};
        if (ctx->GetData(s.disjoint.Get(), &dj, sizeof(dj), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) break;   // not yet
        s.pending = false;
        if (dj.Disjoint || dj.Frequency == 0) continue;   // the GPU's clock changed meanwhile: no good
        UINT64 t0 = 0;
        if (ctx->GetData(s.start.Get(), &t0, sizeof(t0), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) continue;
        float sec[kSections] = {};
        UINT64 prev = t0;
        bool good = true;
        for (int i = 0; i < s.n; ++i)
        {
            UINT64 t = 0;
            if (ctx->GetData(s.marks[i].Get(), &t, sizeof(t), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK || t < prev) { good = false; break; }
            sec[s.section[i]] += (float)((double)(t - prev) * 1000.0 / (double)dj.Frequency);
            prev = t;
        }
        if (!good) continue;
        for (int i = 0; i < kSections; ++i) m_sum[i] += sec[i];
        m_sumTotal += (float)((double)(prev - t0) * 1000.0 / (double)dj.Frequency);
        ++m_count;
    }
    // Averages over about a second, so the figures are steady enough to read.
    const auto now = std::chrono::steady_clock::now();
    const double el = std::chrono::duration<double>(now - m_windowStart).count();
    if (el >= 1.0)
    {
        if (m_count > 0)
        {
            for (int i = 0; i < kSections; ++i) { m_ms[i] = m_sum[i] / m_count; m_sum[i] = 0.0f; }
            m_total = m_sumTotal / m_count;
            m_have = true;
        }
        m_rate = (float)(m_count / el);
        m_sumTotal = 0.0f;
        m_count = 0;
        m_windowStart = now;
    }
}
