// Real-world depth: a metric depth model (Depth Anything 3 Metric), run once
// every second or two, tells how far apart things really are, so the 3D has
// the right amount of depth for each scene instead of always the same.
//
// The fast depth model (ZipDepth, Depth Anything...) only knows "nearer or
// farther": its output is the true inverse distance up to an unknown scale
// and an unknown offset. The scale doesn't matter for shape; the offset does.
// It says where infinity sits on the 0..1 depth range:
//
//     1 / distance  ~  d + r        (d = the depth map, 0 far .. 1 near)
//
// A close-up of a face covers a thin slice of distance (r large: little real
// depth); a landscape reaches to the horizon (r near 0: a lot). The metric
// model's map of the same picture gives r by a straight-line fit.
//
// With r known, the screen disparity that shows the scene as a true scaled
// copy of itself, with what's at the convergence depth on the screen, is
//
//     disparity = IPD * (d - convergence) / (convergence + r)
//
// It doesn't depend on how far you sit: leaning in or back scales the scene
// and its depth together. Real depth is several times more than the screen
// shows comfortably, so `roundness` scales it (1 = true to life) and what
// goes past the depth range set by the strength slider is rolled off softly.
#pragma once
#include "depth.h"
#include <chrono>
#include <string>
#include <vector>

// Straight-line fit of the metric model's inverse distance against the fast
// model's raw output, robust to outliers. Gives r on the fast model's 0..1
// scale (lo..hi of its raw range) and a fit quality (correlation, 0..1).
bool FitInverseDepth(const float* mainRaw, int mw, int mh, const float* metricInv, int ew, int eh,
                     float lo, float hi, float& r, float& quality);

// The depth map's value at d (0..1) for real-world depth: gain G (how much
// real depth, relative to the strength slider's range) around the
// convergence depth; past half the slider's range rolled off so it fits.
float RealDepthMap(float d, float gain, float convergence);

class MetricCalibrator
{
public:
    ~MetricCalibrator() { Stop(); }

    bool Start(const std::wstring& model, int device);
    void Stop();
    bool Running() const { return m_running; }
    bool Failed() const { return m_eng.Failed(); }
    void SetInterval(float seconds) { m_interval = seconds; }

    // A calibration is due and the metric model is free: send this picture.
    bool Due() const;
    // The picture the fast model also gets (same tag), any size: resized here.
    void Submit(const uint8_t* rgba, size_t pitch, int w, int h, int64_t tag);
    // Every result of the fast model: keeps its raw output when it's the
    // calibration picture, and notes scene cuts.
    void MainResult(DepthResult& r);
    // Takes a finished metric map and fits. Once per frame.
    void Poll();

    bool Have() const { return m_have; }
    float R() const { return m_r; }
    float Quality() const { return m_quality; }
    double SecondsSinceFit() const;
    double MetricMs() const { return m_eng.AverageMs(); }
    unsigned Fits() const { return m_fits; }
    unsigned Rejected() const { return m_rejected; }

private:
    using Clock = std::chrono::steady_clock;
    DepthEngine m_eng;
    bool m_running = false;
    float m_interval = 1.5f;
    Clock::time_point m_lastSent{}, m_lastFit{};
    bool m_force = true;          // calibrate on the next picture (start, scene cut)
    int64_t m_pendingTag = -1;    // the calibration picture's frame
    bool m_metricBusy = false;

    // the fast model's raw output for the calibration picture
    std::vector<float> m_mainRaw;
    int m_mw = 0, m_mh = 0;
    float m_lo = 0, m_hi = 1;
    int64_t m_mainTag = -2;
    // the metric map, waiting for the fast model's (or the other way round)
    std::vector<float> m_metric;
    int m_ew = 0, m_eh = 0;
    int64_t m_metricTag = -3;

    std::vector<uint8_t> m_resized;
    bool m_have = false;
    bool m_freshAfterCut = true;  // the next fit replaces r instead of blending
    float m_r = 0.5f, m_quality = 0.0f;
    unsigned m_fits = 0, m_rejected = 0;

    void TryFit();
};
