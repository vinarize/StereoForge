#include "crop.h"

#include <algorithm>
#include <cmath>

namespace
{
    float SampleBilinear(const float* m, int w, int h, float u, float v)
    {
        const float x = std::clamp(u * w - 0.5f, 0.0f, (float)(w - 1));
        const float y = std::clamp(v * h - 0.5f, 0.0f, (float)(h - 1));
        const int x0 = (int)x, y0 = (int)y;
        const int x1 = std::min(w - 1, x0 + 1), y1 = std::min(h - 1, y0 + 1);
        const float fx = x - x0, fy = y - y0;
        const float a = m[(size_t)y0 * w + x0], b = m[(size_t)y0 * w + x1];
        const float c = m[(size_t)y1 * w + x0], d = m[(size_t)y1 * w + x1];
        return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy;
    }

    float Percentile(std::vector<float> v, float p)
    {
        if (v.empty()) return 0.0f;
        const size_t k = std::min(v.size() - 1, (size_t)(p * (v.size() - 1)));
        std::nth_element(v.begin(), v.begin() + (ptrdiff_t)k, v.end());
        return v[k];
    }
}

CropRect ChooseCrop(const float* depth, int w, int h, float size)
{
    CropRect r;
    r.w = r.h = std::clamp(size, 0.2f, 0.9f);
    r.x = r.y = 0.5f - r.w * 0.5f;
    if (!depth || w < 8 || h < 8) return r;

    // What stands out from its own row: much nearer than the row's typical
    // depth. A person against the background does; the ground (near at the
    // bottom, but the same right across) doesn't.
    const int step = std::max(1, std::min(w, h) / 64);
    std::vector<float> xs, ys, row;
    float lo = 1e9f, hi = -1e9f;
    for (int y = 0; y < h; y += step)
    {
        row.clear();
        for (int x = 0; x < w; x += step) row.push_back(depth[(size_t)y * w + x]);
        const float med = Percentile(row, 0.5f);
        for (size_t i = 0; i < row.size(); ++i)
        {
            lo = std::min(lo, row[i]); hi = std::max(hi, row[i]);
            if (row[i] - med > 0.2f) { xs.push_back((i * step + 0.5f) / w); ys.push_back((y + 0.5f) / h); }
        }
    }
    if (hi - lo < 0.05f) return r;   // flat: nothing stands out, keep it centred
    if (xs.size() < 20) return r;
    // Its extent, ignoring stray bits.
    const float x0 = Percentile(xs, 0.05f), x1 = Percentile(xs, 0.95f);
    const float y0 = Percentile(ys, 0.05f), y1 = Percentile(ys, 0.95f);
    r.x = 0.5f * (x0 + x1) - 0.5f * r.w;
    // Fits: centred on it. Taller than the crop (a person): from just above
    // its top, where the head, hair and hands usually are.
    r.y = (y1 - y0 <= r.h * 0.9f) ? 0.5f * (y0 + y1) - 0.5f * r.h : y0 - 0.08f;
    r.x = std::clamp(r.x, 0.0f, 1.0f - r.w);
    r.y = std::clamp(r.y, 0.0f, 1.0f - r.h);
    return r;
}

CropRect GlideCrop(const CropRect& from, const CropRect& to, float amount)
{
    CropRect r;
    r.x = from.x + (to.x - from.x) * amount;
    r.y = from.y + (to.y - from.y) * amount;
    r.w = to.w;   // the size only changes with the setting
    r.h = to.h;
    return r;
}

bool RobustLine(const std::vector<float>& x, const std::vector<float>& y, float& a, float& b, float& corr)
{
    const size_t n0 = std::min(x.size(), y.size());
    if (n0 < 50) return false;
    std::vector<size_t> use(n0);
    for (size_t i = 0; i < n0; ++i) use[i] = i;
    double A = 0, B = 0;
    std::vector<float> res(n0);
    for (int pass = 0; pass < 4; ++pass)
    {
        double sx = 0, sy = 0, sxx = 0, sxy = 0;
        for (size_t i : use) { sx += x[i]; sy += y[i]; sxx += (double)x[i] * x[i]; sxy += (double)x[i] * y[i]; }
        const double n = (double)use.size();
        const double den = n * sxx - sx * sx;
        if (std::fabs(den) < 1e-12) return false;
        A = (n * sxy - sx * sy) / den;
        B = (sy - A * sx) / n;
        if (pass == 3) break;
        for (size_t i = 0; i < n0; ++i) res[i] = (float)std::fabs(y[i] - (A * x[i] + B));
        std::vector<float> sorted = res;
        const size_t k = (size_t)(sorted.size() * 0.8);
        std::nth_element(sorted.begin(), sorted.begin() + (ptrdiff_t)k, sorted.end());
        const float cut = sorted[k];
        use.clear();
        for (size_t i = 0; i < n0; ++i) if (res[i] <= cut) use.push_back(i);
        if (use.size() < 30) return false;
    }
    double mx = 0, my = 0;
    for (size_t i : use) { mx += x[i]; my += y[i]; }
    mx /= use.size(); my /= use.size();
    double cxy = 0, cxx = 0, cyy = 0;
    for (size_t i : use) { cxy += (x[i] - mx) * (y[i] - my); cxx += (x[i] - mx) * (x[i] - mx); cyy += (y[i] - my) * (y[i] - my); }
    if (cxx <= 0 || cyy <= 0) return false;
    corr = (float)(cxy / std::sqrt(cxx * cyy));
    a = (float)A;
    b = (float)B;
    return std::isfinite(a) && std::isfinite(b);
}

bool FitCropDepth(const float* cropRaw, int cw, int ch, const float* full, int fw, int fh,
                  const CropRect& r, std::vector<float>& out, float& corr)
{
    if (!cropRaw || !full || cw < 8 || ch < 8 || fw < 8 || fh < 8) return false;
    // About 48 x 27 points inside the crop, away from its border.
    std::vector<float> xs, ys;
    const int nx = 48, ny = 27;
    xs.reserve(nx * ny); ys.reserve(nx * ny);
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i)
        {
            const float u = 0.05f + 0.9f * (i + 0.5f) / nx, v = 0.05f + 0.9f * (j + 0.5f) / ny;
            const float c = SampleBilinear(cropRaw, cw, ch, u, v);
            const float f = SampleBilinear(full, fw, fh, r.x + u * r.w, r.y + v * r.h);
            if (std::isfinite(c) && std::isfinite(f)) { xs.push_back(c); ys.push_back(f); }
        }
    float a = 0, b = 0;
    corr = 0;
    if (!RobustLine(xs, ys, a, b, corr) || a <= 0.0f || corr < 0.85f) return false;
    out.resize((size_t)cw * ch);
    for (size_t i = 0; i < out.size(); ++i) out[i] = std::clamp(a * cropRaw[i] + b, 0.0f, 1.0f);
    return true;
}
