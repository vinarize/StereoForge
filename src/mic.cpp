#include "mic.h"
#include "config.h"

#include <mmdeviceapi.h>
#include <audioclient.h>
#include <ksmedia.h>
#include <algorithm>
#include <cmath>
#include <vector>

namespace
{
    // KSDATAFORMAT_SUBTYPE_IEEE_FLOAT (defined here so no extra library is needed).
    const GUID kFloatFormat = { 0x00000003, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };

    template <class T> void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }

    bool IsFloat(const WAVEFORMATEX* f)
    {
        if (f->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) return true;
        if (f->wFormatTag == WAVE_FORMAT_EXTENSIBLE)
            return reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(f)->SubFormat == kFloatFormat;
        return false;
    }

    // A karaoke echo: a repeating delay plus a small reverb (four combs and two all-passes,
    // after Schroeder), on one channel.
    struct Echo
    {
        int rate = 48000;
        std::vector<float> delay;
        size_t dpos = 0;
        struct Comb { std::vector<float> buf; size_t pos = 0; float fb = 0, damp = 0.25f, last = 0; };
        struct AllPass { std::vector<float> buf; size_t pos = 0; };
        Comb comb[4];
        AllPass ap[2];
        void Init(int r)
        {
            rate = r;
            delay.assign((size_t)(r * 0.6), 0.0f);
            const float combMs[4] = { 29.7f, 37.1f, 41.1f, 43.7f }, apMs[2] = { 5.0f, 1.7f };
            for (int i = 0; i < 4; ++i) { comb[i].buf.assign((size_t)(r * combMs[i] / 1000), 0.0f); comb[i].pos = 0; comb[i].last = 0; }
            for (int i = 0; i < 2; ++i) { ap[i].buf.assign((size_t)(r * apMs[i] / 1000), 0.0f); ap[i].pos = 0; }
        }
        float Process(float x, int level)
        {
            if (level <= 0) return x;
            // level 1 room, 2 karaoke, 3 hall
            const float delayS = level == 1 ? 0.07f : level == 2 ? 0.16f : 0.24f;
            const float fb = level == 1 ? 0.15f : level == 2 ? 0.38f : 0.48f;
            const float echoMix = level == 1 ? 0.2f : level == 2 ? 0.45f : 0.5f;
            const float revFb = level == 1 ? 0.70f : level == 2 ? 0.78f : 0.86f;
            const float revMix = level == 1 ? 0.25f : level == 2 ? 0.30f : 0.42f;
            const size_t dlen = std::min(delay.size(), (size_t)(rate * delayS));
            const size_t rd = (dpos + delay.size() - dlen) % delay.size();
            const float d = delay[rd];
            delay[dpos] = x + d * fb;
            dpos = (dpos + 1) % delay.size();
            float rev = 0;
            for (Comb& c : comb)
            {
                const float y = c.buf[c.pos];
                c.last = y * (1 - c.damp) + c.last * c.damp;
                c.buf[c.pos] = x + c.last * revFb;
                c.pos = (c.pos + 1) % c.buf.size();
                rev += y;
            }
            rev *= 0.25f;
            for (AllPass& a : ap)
            {
                const float b = a.buf[a.pos];
                const float y = -rev + b;
                a.buf[a.pos] = rev + b * 0.5f;
                a.pos = (a.pos + 1) % a.buf.size();
                rev = y;
            }
            return x + d * echoMix + rev * revMix;
        }
    };
}

MicMonitor::~MicMonitor() { Stop(); }

bool MicMonitor::Start(std::string& error)
{
    if (m_running) return true;
    if (m_thread.joinable()) m_thread.join();
    m_quit = false;
    m_error.clear();
    m_started = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    m_thread = std::thread(&MicMonitor::Run, this);
    WaitForSingleObject(m_started, 3000);
    CloseHandle(m_started);
    m_started = nullptr;
    if (!m_running)
    {
        error = m_error.empty() ? "the microphone didn't start" : m_error;
        if (m_thread.joinable()) m_thread.join();
        return false;
    }
    return true;
}

void MicMonitor::Stop()
{
    m_quit = true;
    if (m_thread.joinable()) m_thread.join();
    m_running = false;
    m_level = 0;
}

void MicMonitor::Run()
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator* en = nullptr;
    IMMDevice *micDev = nullptr, *outDev = nullptr;
    IAudioClient *cap = nullptr, *ren = nullptr;
    IAudioCaptureClient* capC = nullptr;
    IAudioRenderClient* renC = nullptr;
    WAVEFORMATEX *cf = nullptr, *rf = nullptr;
    auto fail = [&](const char* what) {
        m_error = what;
        Log("Karaoke mic: %s", what);
        if (m_started) SetEvent(m_started);
    };
    do
    {
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)))) { fail("no Windows audio"); break; }
        if (FAILED(en->GetDefaultAudioEndpoint(eCapture, eConsole, &micDev))) { fail("no microphone found (Windows sound settings: input)"); break; }
        if (FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, &outDev))) { fail("no speakers or headphones found"); break; }
        if (FAILED(micDev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&cap))) ||
            FAILED(outDev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&ren)))) { fail("couldn't open the audio devices"); break; }
        cap->GetMixFormat(&cf);
        ren->GetMixFormat(&rf);
        if (!cf || !rf) { fail("couldn't read the audio formats"); break; }
        const REFERENCE_TIME buf = 200000;   // 20 ms
        if (FAILED(cap->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, buf, 0, cf, nullptr)) ||
            FAILED(ren->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, buf * 2, 0, rf, nullptr))) { fail("the microphone or speakers are busy (another program may have them)"); break; }
        if (FAILED(cap->GetService(IID_PPV_ARGS(&capC))) || FAILED(ren->GetService(IID_PPV_ARGS(&renC)))) { fail("couldn't open the audio streams"); break; }
        UINT32 renFrames = 0;
        ren->GetBufferSize(&renFrames);
        if (FAILED(cap->Start()) || FAILED(ren->Start())) { fail("couldn't start the audio streams"); break; }
        m_running = true;
        if (m_started) SetEvent(m_started);
        Log("Karaoke mic on: %lu Hz in, %lu Hz out", cf->nSamplesPerSec, rf->nSamplesPerSec);

        const bool cFloat = IsFloat(cf), rFloat = IsFloat(rf);
        const int cCh = cf->nChannels, rCh = rf->nChannels;
        const double step = (double)cf->nSamplesPerSec / rf->nSamplesPerSec;   // input samples per output sample
        Echo echo;
        echo.Init((int)rf->nSamplesPerSec);
        std::vector<float> in;      // mono, input rate
        std::vector<float> out;     // mono, output rate, waiting to be played
        double frac = 0;
        float peak = 0;
        while (!m_quit)
        {
            Sleep(4);
            // 1. What the mic picked up, as mono floats.
            UINT32 pkt = 0;
            while (SUCCEEDED(capC->GetNextPacketSize(&pkt)) && pkt)
            {
                BYTE* data = nullptr;
                UINT32 n = 0;
                DWORD flags = 0;
                if (FAILED(capC->GetBuffer(&data, &n, &flags, nullptr, nullptr))) break;
                for (UINT32 i = 0; i < n; ++i)
                {
                    float s = 0;
                    if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT))
                        for (int c = 0; c < cCh; ++c)
                            s += cFloat ? reinterpret_cast<const float*>(data)[i * cCh + c]
                                        : reinterpret_cast<const int16_t*>(data)[i * cCh + c] / 32768.0f;
                    in.push_back(s / cCh);
                }
                capC->ReleaseBuffer(n);
            }
            // 2. To the output rate (linear), with the volume and the echo.
            const float vol = m_volume;
            const int lvl = m_echo;
            while (frac + 1 < in.size())
            {
                const size_t i = (size_t)frac;
                const float t = (float)(frac - i);
                float s = (in[i] * (1 - t) + in[i + 1] * t) * vol;
                peak = std::max(peak * 0.9995f, std::fabs(s));
                s = echo.Process(s, lvl);
                out.push_back(std::clamp(s, -1.0f, 1.0f));
                frac += step;
            }
            const size_t used = (size_t)frac;
            if (used) { in.erase(in.begin(), in.begin() + std::min(used, in.size())); frac -= used; }
            m_level = std::min(1.0f, peak * 1.5f);
            // 3. Into the speakers, keeping the delay small (old sound is dropped, not queued up).
            const size_t maxLag = rf->nSamplesPerSec / 25;   // 40 ms
            if (out.size() > maxLag) out.erase(out.begin(), out.begin() + (out.size() - maxLag));
            UINT32 pad = 0;
            if (FAILED(ren->GetCurrentPadding(&pad))) continue;
            const UINT32 room = renFrames - pad;
            const UINT32 n = (UINT32)std::min<size_t>(room, out.size());
            if (!n) continue;
            BYTE* dst = nullptr;
            if (FAILED(renC->GetBuffer(n, &dst))) continue;
            for (UINT32 i = 0; i < n; ++i)
                for (int c = 0; c < rCh; ++c)
                {
                    if (rFloat) reinterpret_cast<float*>(dst)[i * rCh + c] = out[i];
                    else reinterpret_cast<int16_t*>(dst)[i * rCh + c] = (int16_t)(out[i] * 32767.0f);
                }
            renC->ReleaseBuffer(n, 0);
            out.erase(out.begin(), out.begin() + n);
        }
        cap->Stop();
        ren->Stop();
        Log("Karaoke mic off");
    } while (false);
    m_running = false;
    if (cf) CoTaskMemFree(cf);
    if (rf) CoTaskMemFree(rf);
    Rel(capC); Rel(renC); Rel(cap); Rel(ren); Rel(micDev); Rel(outDev); Rel(en);
    CoUninitialize();
}
