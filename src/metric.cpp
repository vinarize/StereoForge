#include "metric.h"
#include "config.h"

#include <algorithm>
#include <cmath>

bool FitInverseDepth(const float* mainRaw, int mw, int mh, const float* metricInv, int ew, int eh,
                     float lo, float hi, float& r, float& quality)
{
    if (!mainRaw || !metricInv || mw < 8 || mh < 8 || ew < 8 || eh < 8 || !(hi > lo)) return false;
    // About 64 x 36 points across the picture, away from the very edges.
    struct P { float x, y; };
    std::vector<P> pts;
    const int nx = 64, ny = 36;
    pts.reserve(nx * ny);
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i)
        {
            const float u = 0.03f + 0.94f * (i + 0.5f) / nx, v = 0.03f + 0.94f * (j + 0.5f) / ny;
            const int mx = std::min(mw - 1, (int)(u * mw)), my = std::min(mh - 1, (int)(v * mh));
            const int ex = std::min(ew - 1, (int)(u * ew)), ey = std::min(eh - 1, (int)(v * eh));
            const float x = mainRaw[(size_t)my * mw + mx];
            const float y = metricInv[(size_t)ey * ew + ex];
            if (std::isfinite(x) && std::isfinite(y) && y > 0.0f) pts.push_back({ x, y });
        }
    if (pts.size() < 200) return false;

    // Least squares y = a x + b, three times, each time without the 20% that
    // fit worst (sky, the model's mistakes, edges where the two disagree).
    double a = 0, b = 0;
    std::vector<P> use = pts;
    std::vector<float> res;
    for (int pass = 0; pass < 4; ++pass)
    {
        double sx = 0, sy = 0, sxx = 0, sxy = 0;
        for (const P& p : use) { sx += p.x; sy += p.y; sxx += (double)p.x * p.x; sxy += (double)p.x * p.y; }
        const double n = (double)use.size();
        const double den = n * sxx - sx * sx;
        if (std::fabs(den) < 1e-12) return false;
        a = (n * sxy - sx * sy) / den;
        b = (sy - a * sx) / n;
        if (pass == 3) break;
        res.clear();
        for (const P& p : pts) res.push_back((float)std::fabs(p.y - (a * p.x + b)));
        std::vector<float> sorted = res;
        const size_t k = (size_t)(sorted.size() * 0.8);
        std::nth_element(sorted.begin(), sorted.begin() + (ptrdiff_t)k, sorted.end());
        const float cut = sorted[k];
        use.clear();
        for (size_t i = 0; i < pts.size(); ++i) if (res[i] <= cut) use.push_back(pts[i]);
        if (use.size() < 100) return false;
    }
    // Correlation of the points kept.
    double mx = 0, my = 0;
    for (const P& p : use) { mx += p.x; my += p.y; }
    mx /= use.size(); my /= use.size();
    double cxy = 0, cxx = 0, cyy = 0;
    for (const P& p : use) { cxy += (p.x - mx) * (p.y - my); cxx += (p.x - mx) * (p.x - mx); cyy += (p.y - my) * (p.y - my); }
    if (cxx <= 0 || cyy <= 0) return false;
    quality = (float)(cxy / std::sqrt(cxx * cyy));
    if (a <= 0) return false;                       // nearer has to be nearer in both
    // 1/distance ~ a (lo + d (hi - lo)) + b  =  A (d + r)
    r = (float)((lo + b / a) / (hi - lo));
    return std::isfinite(r);
}

float RealDepthMap(float d, float gain, float convergence)
{
    // Each side of the convergence depth is handled on its own scale: x = 1
    // is the edge of the strength slider's range there, and the depth reaches
    // x = gain at the end of the scene's range. Up to half the slider's range
    // it's exactly `gain` (true shape); past that it's rolled off smoothly so
    // the scene's far end lands exactly on the slider's limit, still in order.
    // With gain 1 or less nothing is rolled off.
    const float c = std::clamp(convergence, 0.02f, 0.98f);
    const float g = std::max(gain, 1e-3f);
    const float L = d >= c ? 1.0f - c : c;
    const float x = std::fabs(d - c) / L * g;
    float y = x;
    const float k = 0.5f;
    if (g > 1.0f && x > k)
    {
        const float a = (g - k) / (1.0f - k);   // slope 1 where the roll-off starts
        const float t = (x - k) / (g - k);
        y = k + (1.0f - k) * (a * t) / (1.0f + (a - 1.0f) * t);
    }
    y = std::min(y, 1.0f);
    return d >= c ? c + L * y : c - L * y;
}

bool MetricCalibrator::Start(const std::wstring& model, int device)
{
    Stop();
    // The metric model gives distance; the engine turns it into inverse
    // distance (bigger = nearer) and leaves it unscaled.
    if (!m_eng.Start(model, device, DepthNorm::ImageNet, DepthOutput::Depth, true)) return false;
    m_running = true;
    m_force = true;
    m_freshAfterCut = true;
    m_have = false;
    m_pendingTag = -1;
    m_metricBusy = false;
    m_mainTag = -2; m_metricTag = -3;
    m_fits = m_rejected = 0;
    m_eng.Prewarm(504, 280);   // DirectML's slow first run, now rather than at the first calibration
    Log("Real depth: metric model %s", Narrow(model).c_str());
    return true;
}

void MetricCalibrator::Stop()
{
    m_eng.Stop();
    m_running = false;
    m_have = false;
}

bool MetricCalibrator::Due() const
{
    if (!m_running || !m_eng.Ready() || m_metricBusy || m_eng.Busy()) return false;
    if (m_force) return true;
    return std::chrono::duration<double>(Clock::now() - m_lastSent).count() >= m_interval;
}

void MetricCalibrator::Submit(const uint8_t* rgba, size_t pitch, int w, int h, int64_t tag)
{
    if (!m_running || !rgba || w <= 0 || h <= 0) return;
    int tw = 504, th = 280;                      // the model's size (it says so once loaded)
    int fw = 0, fh = 0;
    if (m_eng.FixedSize(fw, fh)) { tw = fw; th = fh; }
    // Bilinear resize to the model's size (a fraction of a millisecond, once a second).
    m_resized.resize((size_t)tw * th * 4);
    for (int y = 0; y < th; ++y)
    {
        const float sy = std::clamp((y + 0.5f) * h / th - 0.5f, 0.0f, (float)(h - 1));
        const int y0 = (int)sy, y1 = std::min(h - 1, y0 + 1);
        const float fy = sy - y0;
        for (int x = 0; x < tw; ++x)
        {
            const float sx = std::clamp((x + 0.5f) * w / tw - 0.5f, 0.0f, (float)(w - 1));
            const int x0 = (int)sx, x1 = std::min(w - 1, x0 + 1);
            const float fx = sx - x0;
            const uint8_t* a = rgba + (size_t)y0 * pitch + x0 * 4;
            const uint8_t* b = rgba + (size_t)y0 * pitch + x1 * 4;
            const uint8_t* c = rgba + (size_t)y1 * pitch + x0 * 4;
            const uint8_t* d = rgba + (size_t)y1 * pitch + x1 * 4;
            uint8_t* o = &m_resized[((size_t)y * tw + x) * 4];
            for (int k = 0; k < 4; ++k)
                o[k] = (uint8_t)std::lround((a[k] * (1 - fx) + b[k] * fx) * (1 - fy) + (c[k] * (1 - fx) + d[k] * fx) * fy);
        }
    }
    if (m_eng.Submit(m_resized.data(), (size_t)tw * 4, tw, th, tag))
    {
        m_pendingTag = tag;
        m_metricBusy = true;
        m_force = false;
        m_lastSent = Clock::now();
    }
}

void MetricCalibrator::MainResult(DepthResult& r)
{
    if (!m_running) return;
    if (r.cut)
    {
        // A new scene: calibrate again straight away, and let that fit
        // replace the old one instead of blending into it.
        m_force = true;
        m_freshAfterCut = true;
    }
    if (!r.raw.empty())
    {
        m_mainRaw.swap(r.raw);
        r.raw.clear();
        m_mw = r.w; m_mh = r.h;
        m_lo = r.lo; m_hi = r.hi;
        m_mainTag = r.tag;
        TryFit();
    }
}

void MetricCalibrator::Poll()
{
    if (!m_running) return;
    DepthResult r;
    if (m_eng.Take(r))
    {
        m_metricBusy = false;
        if (r.w > 0 && r.h > 0)
        {
            m_metric.swap(r.depth);
            m_ew = r.w; m_eh = r.h;
            m_metricTag = r.tag;
            TryFit();
        }
    }
    else if (m_metricBusy && !m_eng.Busy())
        m_metricBusy = false;
    // A calibration picture the fast model never got to (it took a newer one
    // instead): give up on it after a while.
    if (m_metricBusy && std::chrono::duration<double>(Clock::now() - m_lastSent).count() > 5.0)
        m_metricBusy = false;
}

void MetricCalibrator::TryFit()
{
    if (m_mainTag != m_metricTag || m_mainTag < 0) return;
    const int64_t tag = m_mainTag;
    m_mainTag = -2; m_metricTag = -3;   // used up, either way
    float r = 0, q = 0;
    // Most of the picture has to agree with a straight line: otherwise the
    // metric model has misread the scene (or is broken) and the old value stays.
    const bool ok = FitInverseDepth(m_mainRaw.data(), m_mw, m_mh, m_metric.data(), m_ew, m_eh, m_lo, m_hi, r, q) && q >= 0.75f;
    if (!ok)
    {
        ++m_rejected;
        if (m_rejected <= 5 || m_rejected % 50 == 0)
            Log("Real depth: calibration at frame %lld didn't fit (agreement %.2f); keeping %s", (long long)tag, q,
                m_have ? "the last one" : "the normal depth");
        return;
    }
    // r < 0 would put infinity inside the depth range; above about 8 the
    // scene is so shallow it's as good as flat. Both are clamped.
    r = std::clamp(r, 0.0f, 8.0f);
    if (!m_have || m_freshAfterCut) m_r = r;
    else m_r += 0.35f * (r - m_r);   // steady: small changes of the fit don't make the depth pump
    m_quality = q;
    m_have = true;
    m_freshAfterCut = false;
    m_lastFit = Clock::now();
    if (++m_fits <= 3 || m_fits % 100 == 0)
        Log("Real depth: calibrated (fit %u): infinity at %.2f below the far end of the depth range, agreement %.2f, metric model %.0f ms",
            m_fits, m_r, q, m_eng.AverageMs());
}

double MetricCalibrator::SecondsSinceFit() const
{
    if (!m_have) return -1.0;
    return std::chrono::duration<double>(Clock::now() - m_lastFit).count();
}
