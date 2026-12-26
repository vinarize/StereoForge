// Monocular depth estimation (Depth Anything V2) with ONNX Runtime on DirectML,
// in a thread of its own so the 3D picture never waits for it.
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct DepthResult
{
    int64_t tag = -1;                 // the frame the picture came from (Submit's tag)
    int w = 0, h = 0;                 // depth map size
    std::vector<float> depth;         // 0 = far .. 1 = near, steadied over time
    int gw = 0, gh = 0;               // the picture the depth was made from (edge guide)
    std::vector<uint8_t> guide;       // RGBA8, tightly packed
    double ms = 0.0;                  // model run time
    // For real-world depth (metric calibration):
    std::vector<float> raw;           // the model's own output (bigger = nearer), only when asked for (Submit keepRaw)
    float lo = 0.0f, hi = 1.0f;       // the raw range mapped to 0..1 for this map
    bool cut = false;                 // the scene cut (or depth started afresh) at this map
};

enum class DepthNorm { ImageNet, Half, Unit };   // (x - mean) / std: ImageNet's, 0.5 / 0.5, or plain 0..1
enum class DepthOutput { Disparity, Depth };       // bigger = nearer (most models), or distance (YOLO26: metres)

class DepthEngine
{
public:
    ~DepthEngine() { Stop(); }

    // Loads ONNX Runtime and DirectML from the exe's folder. Done once, at
    // start-up, before Leia's 3D runtime: that one brings its own copies of
    // the Visual C++ runtime, which ONNX Runtime can't load against.
    static bool LoadOrt(std::string& error);
    // Bench: run the models on the CPU instead of DirectML (no graphics card
    // needed, e.g. under Wine). Set before anything starts.
    static void SetCpuOnly(bool on);

    // rawOut: give the model's own output unchanged (no 0..1 mapping, no
    // smoothing), for the metric model that calibrates real-world depth.
    bool Start(const std::wstring& modelPath, int dmlDeviceIndex,
               DepthNorm norm = DepthNorm::ImageNet, DepthOutput output = DepthOutput::Disparity, bool rawOut = false);
    void Stop();

    bool Ready()  const { return m_ready.load(); }
    bool Failed() const { return m_failed.load(); }
    bool Busy()   const { return m_busy.load(); }

    void SetTuning(float curve, float temporal) { m_curve = curve; m_temporal = temporal; }
    void ResetHistory();   // start the depth afresh (and drop a result not yet taken)
    // Runs the model once on a blank picture of this size, so the slow first
    // run (DirectML compiling the network) is over before a game starts.
    void Prewarm(int w, int h);

    // A small RGBA8 picture to work on (rows `pitch` bytes apart). If the engine is
    // busy it is queued, replacing any queued picture that hasn't started.
    // keepRaw: also return the model's own output with this one (DepthResult::raw).
    bool Submit(const uint8_t* rgba, size_t pitch, int w, int h, int64_t tag = -1, bool keepRaw = false);   // tag: the frame it came from, returned with the result
    // The newest result, once.
    bool Take(DepthResult& out);

    double AverageMs() const { return m_avgMs.load(); }
    // A model that only takes one size says so once loaded (0: any size).
    bool FixedSize(int& w, int& h) const { w = m_fixedW.load(); h = m_fixedH.load(); return w > 0 && h > 0; }
    unsigned Results() const { return m_results.load(); }   // depth maps made so far

private:
    void Run();
    void PostProcess(const float* raw, int w, int h, const uint8_t* guide, int gw, int gh, std::vector<float>& out);

    std::wstring m_model;
    int m_device = 0;
    DepthNorm m_norm = DepthNorm::ImageNet;
    DepthOutput m_output = DepthOutput::Disparity;
    bool m_rawOut = false;

    std::thread m_thread;
    std::mutex m_mu;
    std::condition_variable m_cv;
    std::atomic<bool> m_ready{ false }, m_failed{ false }, m_busy{ false }, m_quit{ false }, m_reset{ false };
    std::atomic<float> m_curve{ 1.0f }, m_temporal{ 0.35f };
    std::atomic<double> m_avgMs{ 0.0 };
    std::atomic<unsigned> m_results{ 0 };
    std::atomic<int> m_fixedW{ 0 }, m_fixedH{ 0 };

    std::vector<uint8_t> m_job;
    int m_jw = 0, m_jh = 0;
    int64_t m_jtag = -1;
    bool m_jkeep = false;
    bool m_hasJob = false;
    bool m_jobWarm = false;   // the queued picture is only a warm-up

    DepthResult m_result;
    bool m_hasResult = false;

    // post-processing state (worker thread only)
    std::vector<float> m_prev, m_sample;
    std::vector<uint8_t> m_col, m_prevCol;   // the picture at depth resolution, for colour-aware smoothing
    float m_lo = 0.0f, m_hi = 1.0f;
    bool m_haveRange = false;
    bool m_lastCut = false;
};
