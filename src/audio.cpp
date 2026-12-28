#include "audio.h"
#include <vector>
#include <cwctype>
#include "config.h"

#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <audiopolicy.h>
#include <shellapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace
{
    using Microsoft::WRL::ComPtr;

    // The Core Audio GUIDs, spelled out (so nothing depends on the headers' uuid declarations).
    const GUID kClsidEnumerator = { 0xBCDE0395, 0xE52F, 0x467C, { 0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E } };
    const GUID kIidEnumerator   = { 0xA95664D2, 0x9614, 0x4F35, { 0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6 } };
    const GUID kIidEndpointVol  = { 0x5CDF2C82, 0x841E, 0x4546, { 0x97, 0x22, 0x0C, 0xF7, 0x40, 0x78, 0x22, 0x9A } };
    const GUID kIidSessionMgr2  = { 0x77AA99A0, 0x1BD6, 0x484F, { 0x8B, 0xC7, 0x2C, 0x65, 0x4C, 0x9A, 0x9B, 0x6F } };
    const GUID kIidSessionCtl2  = { 0xBFB7FF88, 0x7239, 0x4FC9, { 0x8F, 0xA2, 0x07, 0xC9, 0x50, 0xBE, 0x9C, 0x6D } };
    const GUID kIidSimpleVolume = { 0x87CE5498, 0x68D6, 0x44E5, { 0x92, 0x15, 0x6D, 0xA4, 0x7E, 0xF8, 0x83, 0xD8 } };

    ComPtr<IMMDevice> DefaultOutput()
    {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);   // (already done on this thread: harmless)
        ComPtr<IMMDeviceEnumerator> en;
        ComPtr<IMMDevice> dev;
        if (FAILED(CoCreateInstance(kClsidEnumerator, nullptr, CLSCTX_ALL, kIidEnumerator, reinterpret_cast<void**>(en.GetAddressOf()))) ||
            FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, dev.GetAddressOf())))
            return nullptr;
        return dev;
    }
    ComPtr<IAudioEndpointVolume> EndpointVolume()
    {
        ComPtr<IMMDevice> dev = DefaultOutput();
        ComPtr<IAudioEndpointVolume> v;
        if (!dev || FAILED(dev->Activate(kIidEndpointVol, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(v.GetAddressOf())))) return nullptr;
        return v;
    }
    std::wstring ImageName(DWORD pid)
    {
        std::wstring name;
        if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid))
        {
            wchar_t buf[MAX_PATH];
            DWORD n = MAX_PATH;
            if (QueryFullProcessImageNameW(h, 0, buf, &n)) name = buf;
            CloseHandle(h);
            const size_t sl = name.find_last_of(L'\\');
            if (sl != std::wstring::npos) name = name.substr(sl + 1);
            for (wchar_t& c : name) c = towlower(c);
        }
        return name;
    }

    // The volume controls of a program's sound on the default output: its own audio sessions or,
    // if it has none, those of programs with the same name (browsers play sound from a helper
    // process of their own, so a YouTube tab's sound isn't in the window's process).
    std::vector<ComPtr<ISimpleAudioVolume>> SessionVolumes(DWORD pid)
    {
        std::vector<ComPtr<ISimpleAudioVolume>> own, same;
        if (!pid) return own;
        ComPtr<IMMDevice> dev = DefaultOutput();
        ComPtr<IAudioSessionManager2> mgr;
        ComPtr<IAudioSessionEnumerator> list;
        if (!dev || FAILED(dev->Activate(kIidSessionMgr2, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(mgr.GetAddressOf()))) ||
            FAILED(mgr->GetSessionEnumerator(list.GetAddressOf())))
            return own;
        const std::wstring name = ImageName(pid);
        int n = 0;
        list->GetCount(&n);
        for (int i = 0; i < n; ++i)
        {
            ComPtr<IAudioSessionControl> ctl;
            ComPtr<IAudioSessionControl2> ctl2;
            DWORD p = 0;
            if (FAILED(list->GetSession(i, ctl.GetAddressOf())) ||
                FAILED(ctl->QueryInterface(kIidSessionCtl2, reinterpret_cast<void**>(ctl2.GetAddressOf()))) ||
                FAILED(ctl2->GetProcessId(&p)) || !p)
                continue;
            const bool mine = p == pid;
            if (!mine && (name.empty() || ImageName(p) != name)) continue;
            ComPtr<ISimpleAudioVolume> v;
            if (SUCCEEDED(ctl->QueryInterface(kIidSimpleVolume, reinterpret_cast<void**>(v.GetAddressOf()))))
                (mine ? own : same).push_back(v);
        }
        return own.empty() ? same : own;
    }

    float g_balance = 0.0f;   // the balance last set here (Windows keeps it as two channel levels)

    // Equalizer APO's settings folder (from its registry entry), or "" if it isn't installed.
    std::wstring EapoFolder()
    {
        wchar_t buf[MAX_PATH] = L"";
        DWORD size = sizeof(buf);
        if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\EqualizerAPO", L"ConfigPath", RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY,
                         nullptr, buf, &size) != ERROR_SUCCESS)
            return L"";
        return buf;
    }
    int g_procState = -1;   // the last ProcessorState()
}

float Audio::Volume()
{
    ComPtr<IAudioEndpointVolume> v = EndpointVolume();
    float lv = -1.0f;
    if (v) v->GetMasterVolumeLevelScalar(&lv);
    return lv;
}

void Audio::SetVolume(float vol)
{
    ComPtr<IAudioEndpointVolume> v = EndpointVolume();
    if (!v) return;
    v->SetMasterVolumeLevelScalar(std::clamp(vol, 0.0f, 1.0f), nullptr);
    if (g_balance != 0.0f) SetBalance(g_balance);   // keep the balance at the new level
}

bool Audio::Muted()
{
    ComPtr<IAudioEndpointVolume> v = EndpointVolume();
    BOOL m = FALSE;
    if (v) v->GetMute(&m);
    return m != FALSE;
}

void Audio::SetMuted(bool m)
{
    if (ComPtr<IAudioEndpointVolume> v = EndpointVolume()) v->SetMute(m ? TRUE : FALSE, nullptr);
}

float Audio::Balance()
{
    return g_balance;
}

void Audio::SetBalance(float b)
{
    g_balance = std::clamp(b, -1.0f, 1.0f);
    ComPtr<IAudioEndpointVolume> v = EndpointVolume();
    UINT ch = 0;
    if (!v || FAILED(v->GetChannelCount(&ch)) || ch < 2) return;
    float master = 0.0f;
    v->GetMasterVolumeLevelScalar(&master);
    // The side it leans away from is turned down; the other stays at the volume.
    const float l = master * (g_balance > 0.0f ? 1.0f - g_balance : 1.0f);
    const float r = master * (g_balance < 0.0f ? 1.0f + g_balance : 1.0f);
    v->SetChannelVolumeLevelScalar(0, l, nullptr);
    v->SetChannelVolumeLevelScalar(1, r, nullptr);
}

float Audio::AppVolume(DWORD pid)
{
    const auto vs = SessionVolumes(pid);
    float lv = -1.0f;
    if (!vs.empty()) vs.front()->GetMasterVolume(&lv);
    return lv;
}

void Audio::SetAppVolume(DWORD pid, float vol)
{
    for (const auto& v : SessionVolumes(pid)) v->SetMasterVolume(std::clamp(vol, 0.0f, 1.0f), nullptr);
}

bool Audio::OpenProcessorSetup()
{
    if (EapoFolder().empty())
    {
        // The official project page (SourceForge): the person downloads and runs the installer themselves.
        ShellExecuteW(nullptr, L"open", L"https://sourceforge.net/projects/equalizerapo/", nullptr, nullptr, SW_SHOWNORMAL);
        return false;
    }
    wchar_t dir[MAX_PATH] = L"";
    DWORD size = sizeof(dir);
    std::wstring exe = L"C:\\Program Files\\EqualizerAPO\\DeviceSelector.exe";
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\EqualizerAPO", L"InstallPath", RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY,
                     nullptr, dir, &size) == ERROR_SUCCESS && dir[0])
        exe = std::wstring(dir) + L"\\DeviceSelector.exe";
    ShellExecuteW(nullptr, L"open", exe.c_str(), nullptr, nullptr, SW_SHOWNORMAL);   // it asks for admin itself
    return true;
}

int Audio::ProcessorState()
{
    if (EapoFolder().empty()) return 1;
    return g_procState == 2 ? 2 : 0;
}

bool Audio::ApplyEffects(const Config& cfg)
{
    const std::wstring folder = EapoFolder();
    if (folder.empty()) { g_procState = 1; return false; }

    // The effects, as Equalizer APO filters. Bass and treble: shelves at 100 Hz and 8 kHz (1.2 dB a step).
    // Clear voice: a lift around 2.5 kHz, where speech is clearest. Loudness: fuller lows and highs.
    // Surround width: the difference between the channels turned up (a wider stereo picture).
    const float bass = cfg.sndBass * 1.2f, treble = cfg.sndTreble * 1.2f;
    const float voice = cfg.sndVoice == 2 ? 6.0f : cfg.sndVoice == 1 ? 3.0f : 0.0f;
    const float loudLow = cfg.sndLoudness ? 4.0f : 0.0f, loudHigh = cfg.sndLoudness ? 2.0f : 0.0f;
    const float width = cfg.sndWidth == 2 ? 0.5f : cfg.sndWidth == 1 ? 0.25f : 0.0f;
    // Headroom so the boosts can't clip.
    const float boost = std::max({ 0.0f, bass + loudLow, treble + loudHigh, voice }) + (width > 0.0f ? 20.0f * std::log10(1.0f + 2.0f * width) : 0.0f);

    std::ostringstream o;
    o << "# Written by StereoForge (TV menu, sound settings). It's rewritten whenever they change.\n";
    char line[160];
    if (boost > 0.0f) { snprintf(line, sizeof(line), "Preamp: %.1f dB\n", -boost); o << line; }
    if (bass != 0.0f) { snprintf(line, sizeof(line), "Filter: ON LS Fc 100 Hz Gain %.1f dB\n", bass); o << line; }
    if (treble != 0.0f) { snprintf(line, sizeof(line), "Filter: ON HS Fc 8000 Hz Gain %.1f dB\n", treble); o << line; }
    if (voice > 0.0f) { snprintf(line, sizeof(line), "Filter: ON PK Fc 2500 Hz Gain %.1f dB Q 1.0\n", voice); o << line; }
    if (loudLow > 0.0f)
    {
        snprintf(line, sizeof(line), "Filter: ON LS Fc 60 Hz Gain %.1f dB\nFilter: ON HS Fc 12000 Hz Gain %.1f dB\n", loudLow, loudHigh);
        o << line;
    }
    if (width > 0.0f)
    {
        snprintf(line, sizeof(line), "Copy: L=%.2f*L+%.2f*R R=%.2f*R+%.2f*L\n", 1.0f + width, -width, 1.0f + width, -width);
        o << line;
    }

    // Our own file, then make sure Equalizer APO's config.txt includes it.
    const std::wstring ours = folder + L"\\stereoforge.txt", main = folder + L"\\config.txt";
    {
        FILE* f = _wfopen(ours.c_str(), L"wb");
        if (!f) { g_procState = 2; Log("Sound: couldn't write %s (no access?)", Narrow(ours).c_str()); return false; }
        const std::string t = o.str();
        fwrite(t.data(), 1, t.size(), f);
        fclose(f);
    }
    std::string text;
    if (FILE* in = _wfopen(main.c_str(), L"rb"))
    {
        char buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), in)) > 0) text.append(buf, n);
        fclose(in);
    }
    if (text.find("stereoforge.txt") == std::string::npos)
    {
        FILE* f = _wfopen(main.c_str(), L"ab");
        if (!f) { g_procState = 2; Log("Sound: couldn't add StereoForge to %s (no access?)", Narrow(main).c_str()); return false; }
        const std::string add = std::string(text.empty() || text.back() == '\n' ? "" : "\r\n") + "Include: stereoforge.txt\r\n";
        fwrite(add.data(), 1, add.size(), f);
        fclose(f);
        Log("Sound: Equalizer APO now includes StereoForge's sound settings");
    }
    g_procState = 0;
    return true;
}
