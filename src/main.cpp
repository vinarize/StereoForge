// StereoForge: real-time 2D-to-3D for any game, for glasses-free 3D displays.
//
//   game window --(Windows.Graphics.Capture, on the GPU)--> StereoForge
//     -> Depth Anything V2 (ONNX Runtime + DirectML, its own thread)
//     -> edge-aware depth refinement -> occlusion-correct stereo views
//     -> eye-tracked weave on the Samsung Odyssey 3D, done by StereoForge itself
//        through Leia's SR runtime (output = direct), or by Stereo Loom from a
//        shared side-by-side texture (output = stereoloom, Katanga protocol)
//
// StereoForge has no window of its own, so the game keeps focus and your
// controller, keyboard and mouse keep working. It lives in the tray.

#include <windows.h>
#include <dbghelp.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <tlhelp32.h>
#include <dxgi1_6.h>
#include <commdlg.h>

#include <algorithm>
#include <thread>
#include <cmath>
#include <cstdarg>
#include <cwctype>
#include <new>
#include <string>
#include <vector>

#include "capture.h"
#include "config.h"
#include "depth.h"
#include "katanga.h"
#include "sr_direct.h"
#include "gamedepth.h"
#include "sliders.h"
#include "stats.h"
#include "tvmenu.h"
#include "audio.h"
#include "translate.h"
#include "mic.h"
#include "lyrics.h"
#include <array>
#include <map>
#include "study.h"
#include "download.h"
#include "renderer.h"
#include "metric.h"
#include "gputimer.h"
#include "train.h"

#include <atomic>

// Freeze watchdog: the main thread says where it is and that it's alive; a
// small separate thread notices if it stops for 5 seconds and writes down
// where it was stuck (step, call chain, dump file), since a frozen program
// can't write its own log. Plain atomics: no locks to get stuck on.
static std::atomic<const char*> g_step{ "starting" };
static std::atomic<unsigned long long> g_beat{ 0 };
static inline void Step(const char* s) { g_step.store(s, std::memory_order_relaxed); }
static inline void Beat() { g_beat.store(GetTickCount64(), std::memory_order_relaxed); }

namespace
{
    constexpr UINT WM_TRAY = WM_APP + 1;
    constexpr UINT WM_DOWNLOAD_DONE = WM_APP + 7;
    constexpr UINT_PTR kLyricsTimer = 7702;   // karaoke lyrics from LRCLIB: the line shown, ten times a second
    constexpr UINT WM_TR_SETUP = WM_APP + 8;   // a file of the screen reader downloaded (wParam 1 ok)

    enum : int
    {
        HK_TOGGLE = 1, HK_DEPTH_UP, HK_DEPTH_DOWN, HK_POP_MORE, HK_POP_LESS,
        HK_SWAP, HK_SHOW_DEPTH, HK_QUIT, HK_GAME_NEAR, HK_GAME_FAR, HK_SLIDERS, HK_STATS, HK_SAVE_FRAME, HK_TEST, HK_AB, HK_MOTION, HK_GAP, HK_PREVIEW, HK_COLLECT, HK_PAL, HK_TV, HK_2D, HK_TRANSLATE, HK_LEARN, HK_WORDS, HK_AREA,
    };
    enum : UINT
    {
        ID_START = 100, ID_START_DELAYED, ID_STOP, ID_SHOW_DEPTH, ID_SWAP, ID_SETTINGS, ID_RELOAD, ID_LOG, ID_QUIT,
        ID_MODEL_FIRST = 200,   // + index into kModels
        ID_RATE_FIRST = 300,    // + index into kRates
        ID_OUT_DIRECT = 400, ID_OUT_LOOM, ID_GAME_DEPTH, ID_SLIDERS, ID_TV, ID_2D, ID_TRANSLATE, ID_SBS, ID_KBHOOK, ID_STATS, ID_PROFILE,
        ID_PRESET_FIRST = 500,  // + Preset
        ID_LATENCY_FIRST = 600, // + 1..3
        ID_RECT_FIRST = 700,    // + index into kRects
        ID_ANA_STD_FIRST = 1700,   // analogue filter: + 0 off, 1 NTSC, 2 PAL, 3 SECAM
        ID_ANA_SIG_FIRST = 1710,   // + signal 0..5
        ID_ANA_SCAN_FIRST = 1720,  // + scanlines 0..3
        ID_ANA_AMT_FIRST = 1730,   // + strength 0..3 (25, 50, 75, 100%)
        ID_TV_SKIN_FIRST = 1740,   // + TV menu skin (up to 20)
        ID_PIC_MODE_FIRST = 1760,  // + TV picture mode 0..4
        ID_TV_PAGE_FIRST = 1790,   // + 0 PICTURE, 1 ANALOGUE, 2 SOUND, 3 TRANSLATE, 4 KARAOKE (tray: TV menu > Open at)
        ID_KARAOKE_TOGGLE = 1799,
        ID_LOOK_FIRST = 1860,      // + picture look 0..4 (Clean, Anime, Film, Game sharp, Retro TV)
        ID_TV_LANG_FIRST = 1770,   // + TV menu language 0..10
        ID_TR_ENGINE_FIRST = 1790, // live translation: + 0 offline, 2 Google (free web)
        ID_TR_TARGET_FIRST = 1800, // + language 0..8
        ID_TR_AREA_FIRST = 1815,   // + 0 subtitles, 1 whole screen
        ID_TR_PASTE = 1820,         // (now: download the screen reader)
        ID_TR_SOURCE_FIRST = 1825, // + 0 Japanese, 1 English, 2 Chinese, 3 Korean
        ID_TR_CAPTION_FIRST = 1830, // + 0 under the text, 1 bottom, 2 top
        ID_TR_PIXEL = 1835,
        ID_TR_LEARN = 1845, ID_TR_WORDS = 1846, ID_TR_AREA = 1847,
        ID_DL_3D = 1850, ID_DL_3D_ALL = 1851,   // Tools: download the 3D models (the essentials, or every one)
        ID_TR_READER_FIRST = 1840,  // + 0 the offline reader, 1 Windows'
        ID_SAVE_FRAME = 800, ID_TEST, ID_CAPTURES, ID_RESHADE_CHECK,
        ID_PICK_FIRST = 900,        // + index into g.pick (up to 16)
        ID_PROF_AUTO_FIRST = 1000,  // + index into g.profMenu
        ID_PROF_DEL_FIRST = 1100,
        ID_PROF_EXP_FIRST = 1300,   // + index into g.profMenu
        ID_PROF_IMPORT = 1299,
        ID_DOM_FIRST = 1200,        // + 0 none, 1 left, 2 right
        ID_SBS_TAB = 1210, ID_PREVIEW_SHIFTED, ID_MOTION_COMP, ID_GAP_FILL, ID_REAL_DEPTH, ID_CROP_PASS, ID_STEADY, ID_SOFT_EDGES, ID_MODE_GAME, ID_MODE_VIDEO, ID_MODE_AUTO, ID_MODE_CUSTOM, ID_COLLECT, ID_TRAINING_FOLDER, ID_AUTO_CONV, ID_DONATE, ID_AI_GAP,
    };
    // Ready-made boxes to keep flat (tray menu): x, y, width, height.
    struct RectPreset { const wchar_t* name; Config::Rect r; };
    const RectPreset kRects[] = {
        { L"Crosshair (centre)",  { 0.46f, 0.44f, 0.08f, 0.12f } },
        { L"Top-left corner",     { 0.00f, 0.00f, 0.25f, 0.15f } },
        { L"Top-right corner",    { 0.75f, 0.00f, 0.25f, 0.15f } },
        { L"Bottom-left corner",  { 0.00f, 0.80f, 0.25f, 0.20f } },
        { L"Bottom-right corner", { 0.75f, 0.80f, 0.25f, 0.20f } },
    };
    constexpr UINT kRectCount = sizeof(kRects) / sizeof(kRects[0]);
    constexpr UINT kQuality = 0, kBalanced = 1, kPerformance = 2, kCleanerEye = 3, kPresetCount = 4;

    struct App
    {
        Config base;                    // the settings file: main settings and every game's own
        Config cfg;                     // in use now: the main settings with the game's own on top
        std::wstring profile;           // the game (program name) whose own settings are in use, or ""
        FILETIME cfgStamp{};            // the settings file as StereoForge last read or wrote it
        DWORD stampCheck = 0;
        std::wstring dir, cfgPath, logPath, shaderPath;

        Renderer renderer;
        DepthEngine depth;
        MetricCalibrator metric;        // real-world depth: the metric model's calibration
        DepthEngine cropDepth;          // close-up depth: the same model again, on a crop
        unsigned cropCount = 0;         // close-up depth results at the last stats update
        GpuTimer weaveTimer;            // GPU time of the Leia weave
        DepthEngine matte;              // soft hair edges: the matting model (MODNet)
        bool matteOn = false;
        unsigned matteCount = 0;
        bool warnedNoMatte = false;
        std::wstring cropModel;         // what cropDepth is running (empty: stopped)
        std::wstring depthModelPath;    // the main model, for starting cropDepth the same way
        DepthNorm depthNormUsed = DepthNorm::ImageNet;
        DepthOutput depthOutputUsed = DepthOutput::Disparity;
        int warmW = 0, warmH = 0;
        bool warnedNoMetric = false;
        WindowCapture capture;
        KatangaPublisher katanga;
        SRDirect sr;
        GameDepth gameDepth;
        SliderPanel sliders;
        StatsWindow stats;
        TvMenu tv;                      // the retro TV menu (arrow keys)
        TvCaption caption;              // live translation: the caption bar
        LiveTranslate live;             // live translation: reading and translating
        // Karaoke (TV menu KARAOKE page): the mic through the speakers, the lyrics with furigana and
        // romaji (live translation, set up for lyrics), and each song's settings remembered.
        MicMonitor mic;
        bool karaoke = false;           // karaoke mode (live translation set up for lyrics)
        bool karTurnedTrOn = false;     // karaoke mode turned live translation on (so it turns it off again)
        bool karPrevLearn = false, karPrevEnabled = false;
        int karPrevArea = 0, karPrevCaption = 0, karPrevSource = 0, karPrevTarget = 0;
        HWND karWnd = nullptr;          // the window playing the song (the last other program in front)
        std::wstring karSong;           // its song (from the window title)
        std::map<std::wstring, std::array<float, 4>> karSongs;   // song: mic volume, echo, music volume, lyrics timing
        bool karSongsLoaded = false;
        OnlineLyrics lyrics;            // karaoke lyrics from LRCLIB
        bool karOnline = false;         // karaoke mode is showing LRCLIB's lyrics (not reading the screen)
        float karOffset = 0.0f;         // this song's lyrics timing, seconds (remembered per song)
        std::wstring karShown;          // the lyrics on screen now
        bool karSaving = false;
        std::wstring modelKey;          // the model in use (depth_model "auto" picks it)
        bool has3D = true;              // Leia's 3D runtime is on this PC (a glasses-free 3D monitor)
        std::vector<std::wstring> dlQueue;   // Tools > Download 3D models: the models still to come
        bool dlBundle = false;          // a Tools > Download 3D models download is going
        int trWant = 1;                 // what the download gets: 1 the Japanese reader, 2 the Korean reader, 4 the offline translator
        // The TV menu and caption drawn into the 3D picture: what was last handed to the renderer.
        unsigned ovTvSeq = ~0u, ovCapSeq = ~0u;
        RECT ovArea{};
        ModelDownload download;         // a depth model being downloaded from the tray menu
        ModelDownload trDownload;       // the offline reader and translator, file by file
        int trSetupStep = -1;           // which file (-1: not downloading)
        std::wstring downloadKey;
        unsigned statTicks = 0;         // the log gets every second set of numbers
        bool paused = false;            // the game isn't in front: no capture work, no depth
        DWORD idleSince = 0;            // when 3D last went off (for unloading the model)
        bool depthUnloaded = false;
        bool testPattern = false;       // showing the 3D test pattern instead of a game
        bool testScene = false;         // its second stage: a made-up scene through the real 3D path
        RECT testArea{};
        DWORD testDrawn = 0;
        float testStrength = -1.0f;
        bool testSwap = false;
        bool acHookOff = false;         // keyboard hook off for now: the game has anti-cheat
        std::vector<HWND> pick;         // tray menu: the windows that could be the game
        std::vector<std::wstring> profMenu;   // tray menu: games with their own settings
        double msRender = 0, msShow = 0;    // time spent per 2 s, for the log
        bool directFrame = false;       // there is a picture to weave
        unsigned weaves = 0;
        bool vsyncOwed = false;
        unsigned outSeq = 0;             // counts the finished 3D pictures (which one a weave shows)
        bool inYield = false;            // weaving from inside the renderer's frame work
        // Pacing, logged every 10 s: how evenly the weave keeps up with the screen.
        struct Pacing
        {
            long long start = 0, last = 0;   // QPC: the stretch's start, the last weave
            unsigned woven = 0, duringWork = 0, missed = 0, frames = 0;
            unsigned held[7] = {};            // game frames shown for 1..5, 6+ weaves ([0] unused)
            unsigned seq = 0, hold = 0;
            double refreshMs = 0.0;
        } pace;
        DWORD lastPresentTick = 0;      // the last time the built-in weave ran (a watchdog against stalls)
        DWORD delayedStart = 0;
        bool wasFront = true;           // the game was in front at the last weave         // tray "start in 5 s": when to take the front window         // took a refresh slot without presenting: present without waiting
        bool sbs = false;                // the target already shows side-by-side 3D
        bool sbsNext = false;            // tray: treat the next window started as side by side
        bool sbsSession = false;         // side by side for this window only (browsers, players), not remembered
        bool gameDepthNotified = false;
        bool direct = false;            // this session weaves itself (output = direct and the runtime works)
        bool directShown = false;

        HWND hwnd = nullptr;
        HWND anchor = nullptr;          // invisible window over the game's screen (see ShowAnchor)
        NOTIFYICONDATAW nid{};
        bool trayAdded = false;

        HWND target = nullptr;
        HWND userStopped = nullptr;     // don't auto-restart on this window until it changes
        bool active = false;
        bool showDepth = false;
        bool abEven = false;            // A/B hotkey: an even 50/50 split instead of the dominance setting
        bool running = true;
        HANDLE published = nullptr;
        DWORD fgSince = 0;              // when the game came to the front (for the first send)
        DWORD publishNotBefore = 0;     // after switching windows: a pause, so Stereo Loom notices
        DWORD anchorTick = 0;
        RECT anchorRect{};
        bool waitNotified = false;
        DWORD lastSearch = 0;

        unsigned frames = 0;
        DWORD fpsTick = 0;
        float fps = 0.0f;
        unsigned depthCount = 0;
        bool warnedDepthFail = false;
        DWORD captureStart = 0;          // when capture of this window began
        unsigned framesSinceStart = 0;   // frames received from it since
        bool warnedNoFrames = false;
        std::wstring modelLabel;
    } g;

    std::wstring WindowTitle(HWND h)
    {
        wchar_t buf[512] = {};
        GetWindowTextW(h, buf, 512);
        return buf;
    }

    std::wstring Lower(std::wstring s);

    // A short, stable part of a window title to remember a game by.
    std::wstring TitleKey(HWND h)
    {
        std::wstring t = WindowTitle(h);
        while (!t.empty() && (t.back() == L' ' || t.back() == L';')) t.pop_back();
        for (wchar_t& c : t) if (c == L';') c = L' ';
        return t.substr(0, 40);
    }

    bool IsSbsGame(const std::wstring& list, HWND h)
    {
        const std::wstring title = Lower(WindowTitle(h));
        size_t pos = 0;
        while (pos <= list.size())
        {
            size_t end = list.find(L';', pos);
            if (end == std::wstring::npos) end = list.size();
            std::wstring key = list.substr(pos, end - pos);
            while (!key.empty() && key.front() == L' ') key.erase(0, 1);
            while (!key.empty() && key.back() == L' ') key.pop_back();
            if (!key.empty() && title.find(Lower(key)) != std::wstring::npos) return true;
            pos = end + 1;
        }
        return false;
    }

    std::wstring Lower(std::wstring s)
    {
        for (auto& c : s) c = (wchar_t)towlower(c);
        return s;
    }

    void Notify(const std::wstring& text, bool error = false)
    {
        Log("%s", Narrow(text).c_str());
        if (!g.trayAdded) return;
        g.nid.uFlags = NIF_INFO;
        wcsncpy_s(g.nid.szInfoTitle, L"StereoForge", _TRUNCATE);
        wcsncpy_s(g.nid.szInfo, text.c_str(), _TRUNCATE);
        g.nid.dwInfoFlags = error ? NIIF_ERROR : NIIF_INFO;
        Shell_NotifyIconW(NIM_MODIFY, &g.nid);
    }

    // Tones for hotkeys that change something you can't see at a glance
    // (notifications don't show over fullscreen games). Off the UI thread:
    // Beep waits until it has played.
    void Tones(int count, DWORD freq = 880)
    {
        std::thread([count, freq] {
            for (int i = 0; i < count; ++i) { Beep(freq, 90); if (i + 1 < count) Sleep(70); }
        }).detach();
    }

    // Ctrl+Alt+B: compare your dominance setting with an even split, live.
    // One tone = your setting, two = 50/50. Not saved.
    void ToggleDominanceAB()
    {
        if (g.cfg.dominantEye == 0)
        {
            g.abEven = false;
            g.renderer.SetDominanceOverride(-1.0f);
            Tones(1, 330);
            Notify(L"A/B compare needs a dominant eye (tray menu > Dominant eye)");
            return;
        }
        g.abEven = !g.abEven;
        g.renderer.SetDominanceOverride(g.abEven ? 0.5f : -1.0f);
        Tones(g.abEven ? 2 : 1);
        Log("A/B: %s", g.abEven ? "even 50/50 split" : "your dominance setting");
    }

    void UpdateTooltip()
    {
        if (!g.trayAdded) return;
        wchar_t tip[128];
        if (g.active)
            swprintf_s(tip, g.cfg.mode2d ? L"StereoForge: 2D on, %.0f fps" : L"StereoForge: 3D on, %.0f fps\nDepth %.1f%%, pop-out %.2f",
                       g.fps, g.cfg.strength * 100.0f, 1.0f - g.renderer.Convergence(g.cfg));
        else
            swprintf_s(tip, L"StereoForge: waiting\nCtrl+Alt+3 on the game to start");
        g.nid.uFlags = NIF_TIP;
        wcsncpy_s(g.nid.szTip, tip, _TRUNCATE);
        Shell_NotifyIconW(NIM_MODIFY, &g.nid);
    }

    struct FindCtx { std::wstring needle; bool exe = false; std::vector<std::pair<HWND, long>> found; };

    // The window's program, by file name in lower case ("doomthedarkages.exe"), or "".
    std::wstring ExeName(HWND h)
    {
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!p) return {};
        wchar_t path[MAX_PATH] = {};
        DWORD n = MAX_PATH;
        const bool ok = QueryFullProcessImageNameW(p, 0, path, &n);
        CloseHandle(p);
        if (!ok) return {};
        std::wstring exe = Lower(path);
        return exe.substr(exe.find_last_of(L'\\') + 1);
    }

    // Browsers, Claude, Explorer and editors can have the game's name in their
    // title (a web page or chat about it); the search for the game skips them.
    bool IsNotAGame(HWND h)
    {
        const std::wstring exe = ExeName(h);
        if (exe.empty()) return false;
        static const wchar_t* skip[] = { L"claude.exe", L"chrome.exe", L"msedge.exe", L"firefox.exe", L"opera.exe",
                                         L"brave.exe", L"vivaldi.exe", L"explorer.exe", L"notepad.exe", L"code.exe",
                                         L"discord.exe", L"steamwebhelper.exe" };
        for (const wchar_t* s : skip) if (exe == s) return true;
        return false;
    }

    // Auto mode: is this a browser or a video player (video mode) rather than a game?
    bool IsVideoProgram(HWND h)
    {
        std::wstring exe = ExeName(h);
        for (auto& c : exe) c = (wchar_t)towlower(c);
        if (exe.empty()) return false;
        static const wchar_t* video[] = {
            L"chrome.exe", L"msedge.exe", L"firefox.exe", L"opera.exe", L"opera_gx.exe", L"brave.exe", L"vivaldi.exe",
            L"vlc.exe", L"mpc-hc.exe", L"mpc-hc64.exe", L"mpc-be.exe", L"mpc-be64.exe", L"mpv.exe", L"kodi.exe",
            L"potplayer.exe", L"potplayer64.exe", L"potplayermini.exe", L"potplayermini64.exe", L"wmplayer.exe",
            L"video.ui.exe", L"microsoft.media.player.exe", L"plex.exe", L"plex htpc.exe", L"stremio.exe", L"smplayer.exe" };
        for (const wchar_t* v : video) if (exe == v) return true;
        return false;
    }

    std::wstring ExePath(HWND h)
    {
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!p) return {};
        wchar_t path[MAX_PATH * 2] = {};
        DWORD n = MAX_PATH * 2;
        const bool ok = QueryFullProcessImageNameW(p, 0, path, &n);
        CloseHandle(p);
        return ok ? std::wstring(path) : std::wstring();
    }

    // Does this game use anti-cheat? Looks for the anti-cheat's folder beside
    // the game (and a few folders up) and for its program running. Returns its
    // name, or "". Anti-cheat may object to the low-level keyboard hook.
    std::wstring AntiCheatOf(HWND h)
    {
        static const wchar_t* folders[] = { L"EasyAntiCheat", L"EasyAntiCheat_EOS", L"BattlEye", L"EAAntiCheat", L"Javelin" };
        static const wchar_t* names[]   = { L"Easy Anti-Cheat", L"Easy Anti-Cheat", L"BattlEye", L"EA Javelin", L"EA Javelin" };
        std::wstring dir = ExePath(h);
        for (int up = 0; up < 4 && !dir.empty(); ++up)
        {
            const size_t slash = dir.find_last_of(L'\\');
            if (slash == std::wstring::npos) break;
            dir = dir.substr(0, slash);
            for (size_t i = 0; i < sizeof(folders) / sizeof(folders[0]); ++i)
            {
                const DWORD a = GetFileAttributesW((dir + L"\\" + folders[i]).c_str());
                if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) return names[i];
            }
        }
        static const wchar_t* procs[] = { L"easyanticheat.exe", L"easyanticheat_eos.exe", L"beservice.exe", L"beservice_x64.exe",
                                          L"vgc.exe", L"eaanticheat.gameservicelauncher.exe", L"faceitservice.exe", L"faceit.exe" };
        static const wchar_t* pnames[] = { L"Easy Anti-Cheat", L"Easy Anti-Cheat", L"BattlEye", L"BattlEye",
                                           L"Riot Vanguard", L"EA Javelin", L"FACEIT", L"FACEIT" };
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == INVALID_HANDLE_VALUE) return {};
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        std::wstring found;
        for (BOOL ok = Process32FirstW(snap, &pe); ok && found.empty(); ok = Process32NextW(snap, &pe))
        {
            const std::wstring n = Lower(pe.szExeFile);
            for (size_t i = 0; i < sizeof(procs) / sizeof(procs[0]); ++i)
                if (n == procs[i]) { found = pnames[i]; break; }
        }
        CloseHandle(snap);
        return found;
    }

    BOOL CALLBACK FindProc(HWND h, LPARAM lp)
    {
        auto* ctx = reinterpret_cast<FindCtx*>(lp);
        if (h == g.hwnd || !IsWindowVisible(h) || IsIconic(h)) return TRUE;
        if (ctx->exe ? ExeName(h) != ctx->needle : Lower(WindowTitle(h)).find(ctx->needle) == std::wstring::npos) return TRUE;
        if (!ctx->exe && IsNotAGame(h)) return TRUE;
        RECT r{};
        GetClientRect(h, &r);
        const long area = (r.right - r.left) * (r.bottom - r.top);
        if (area >= 64 * 64) ctx->found.push_back({ h, area });   // not tiny helper windows
        return TRUE;
    }

    // window_title may list several games, ";" between them: parts of window
    // titles, or program names (doom.exe). Games with their own settings count
    // too, unless those say auto_start = false.
    std::vector<HWND> FindGameWindows()
    {
        std::wstring list = g.base.windowTitle + L";";
        for (const auto& pr : g.base.profiles)
        {
            const auto a = pr.second.find(L"auto_start");
            if (a != pr.second.end() && Lower(a->second) != L"true" && a->second != L"1") continue;
            list += pr.first + L";";
        }
        // Every window that matches any of them, biggest first (the game's
        // own window is nearly always bigger than its launcher or a crash reporter).
        std::vector<std::pair<HWND, long>> all;
        size_t pos = 0, end;
        while ((end = list.find(L';', pos)) != std::wstring::npos)
        {
            std::wstring key = list.substr(pos, end - pos);
            pos = end + 1;
            while (!key.empty() && key.front() == L' ') key.erase(0, 1);
            while (!key.empty() && key.back() == L' ') key.pop_back();
            if (key.empty()) continue;
            FindCtx ctx;
            ctx.needle = Lower(key);
            ctx.exe = ctx.needle.size() > 4 && ctx.needle.compare(ctx.needle.size() - 4, 4, L".exe") == 0;
            EnumWindows(FindProc, reinterpret_cast<LPARAM>(&ctx));
            for (const auto& f : ctx.found)
                if (std::none_of(all.begin(), all.end(), [&](const auto& a) { return a.first == f.first; })) all.push_back(f);
        }
        std::sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
        std::vector<HWND> out;
        for (const auto& a : all) out.push_back(a.first);
        return out;
    }

    HWND FindGameWindow()
    {
        const std::vector<HWND> w = FindGameWindows();
        return w.empty() ? nullptr : w.front();
    }

    // The window's inside (no title bar or frame), in screen pixels.
    bool ClientScreenRect(HWND h, RECT& r)
    {
        RECT cr{};
        POINT tl{ 0, 0 };
        if (!GetClientRect(h, &cr) || !ClientToScreen(h, &tl) || cr.right <= 0 || cr.bottom <= 0) return false;
        r = { tl.x, tl.y, tl.x + cr.right, tl.y + cr.bottom };
        return true;
    }

    // Stereo Loom draws a Katanga picture over the sender's own window, falling
    // back to whatever window was last in front. So StereoForge shows one: fully
    // transparent, click-through, never focused, just behind the game and
    // covering the game's whole screen, which makes Stereo Loom fill the display.
    void ShowAnchor(HWND target)
    {
        RECT r{};
        if (!ClientScreenRect(target, r)) return;   // the window's inside (the whole screen for a fullscreen game)
        if (!g.anchor)
        {
            WNDCLASSEXW wc{};
            wc.cbSize = sizeof(wc);
            wc.lpfnWndProc = DefWindowProcW;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.lpszClassName = L"StereoForgeAnchor";
            RegisterClassExW(&wc);
            g.anchor = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                                       wc.lpszClassName, L"StereoForge 3D", WS_POPUP,
                                       r.left, r.top, r.right - r.left, r.bottom - r.top,
                                       nullptr, nullptr, wc.hInstance, nullptr);
            if (!g.anchor) { Log("Could not create the screen anchor window (%lu)", GetLastError()); return; }
            SetLayeredWindowAttributes(g.anchor, 0, 0, LWA_ALPHA);   // fully see-through
        }
        SetWindowPos(g.anchor, target, r.left, r.top, r.right - r.left, r.bottom - r.top,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
        if (!EqualRect(&r, &g.anchorRect))
            Log("Anchor: %ld,%ld %ld x %ld", r.left, r.top, r.right - r.left, r.bottom - r.top);
        g.anchorRect = r;
    }

    void HideAnchor()
    {
        if (g.anchor) ShowWindow(g.anchor, SW_HIDE);
    }

    void UseSettingsFor(const std::wstring& exe);
    bool g_modeVideo = false;
    HWND g_modeTarget = nullptr;   // the window 3D is starting on (before g.target is set)
    void SetKeyboardHook(bool on);

    // keepSettings: 3D is only moving or restarting, so the game's own
    // settings stay in use (no needless model reload).
    void Stop3D(const wchar_t* why, bool keepSettings = false)
    {
        Step("stopping 3D");
        if (!g.active) return;
        g.tv.SetEmbedded(false);
        g.caption.SetEmbedded(false);
        g.ovTvSeq = g.ovCapSeq = ~0u;
        g.live.Stop(g.caption);
        g.capture.Stop();
        g.katanga.Stop();
        HideAnchor();
        g.sr.Hide();
        g.directShown = false;
        g.directFrame = false;
        // The swap chain's "ready for a frame" signal may have been used up
        // by a wait that ended without a frame being shown (the game closed
        // mid-wait). Waiting for it again would never end, so the next 3D
        // session shows its first frame without waiting.
        g.vsyncOwed = true;
        g.wasFront = true;
        g.gameDepth.Close();
        g.gameDepthNotified = false;
        g.renderer.ReleaseFrameResources();
        g.active = false;
        g.published = nullptr;
        g.target = nullptr;
        if (!keepSettings && !g.profile.empty()) UseSettingsFor(L"");   // back to the main settings
        g.paused = false;
        g.idleSince = GetTickCount();
        if (g.acHookOff)
        {
            // Whatever comes next (no game, or another one) is checked afresh.
            g.acHookOff = false;
            SetKeyboardHook(g.cfg.keyboardHook);
        }
        if (why) Notify(why);
        UpdateTooltip();
    }

    // Is Windows HDR on for the screen this window is on? (The Odyssey's 3D
    // modes don't work with HDR.)
    bool HdrOn(HWND h)
    {
        const HMONITOR mon = MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST);
        Microsoft::WRL::ComPtr<IDXGIFactory1> f;
        if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(f.GetAddressOf())))) return false;
        Microsoft::WRL::ComPtr<IDXGIAdapter1> a;
        for (UINT i = 0; f->EnumAdapters1(i, a.ReleaseAndGetAddressOf()) != DXGI_ERROR_NOT_FOUND; ++i)
        {
            Microsoft::WRL::ComPtr<IDXGIOutput> o;
            for (UINT j = 0; a->EnumOutputs(j, o.ReleaseAndGetAddressOf()) != DXGI_ERROR_NOT_FOUND; ++j)
            {
                Microsoft::WRL::ComPtr<IDXGIOutput6> o6;
                DXGI_OUTPUT_DESC1 d{};
                if (FAILED(o.As(&o6)) || FAILED(o6->GetDesc1(&d)) || d.Monitor != mon) continue;
                return d.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
            }
        }
        return false;
    }

    void BringToFront(HWND h);
    void SetKeyboardHook(bool on);
    bool StartDepth();
    void SaveSettings();
    void UpdateRealDepth(bool offerDownload);
    void UpdateCrop();
    void UpdateSoft(bool offerDownload);
    void StopTestPattern();

    void Start3D(HWND target)
    {
        Step("starting 3D");
        if (!target || target == g.hwnd) return;
        if (g.testPattern) StopTestPattern();
        if (g.depthUnloaded && !g.cfg.mode2d)
        {
            g.depthUnloaded = false;
            Log("Depth: loading the model again (it was unloaded while 3D was off, or 2D was on)");
            StartDepth();
            UpdateRealDepth(false);
            UpdateSoft(false);
        }
        g.direct = false;
        // No 3D monitor (no Leia runtime): 2D, on StereoForge's own output (no 3D software needed).
        if (!g.has3D && !g.cfg.mode2d && g.cfg.output == L"direct")
        {
            g.cfg.mode2d = g.base.mode2d = true;
            SaveSettings();
            Notify(L"No 3D monitor found, so it's shown in 2D: picture settings, filters, translation and karaoke all work. "
                   L"(With a glasses-free 3D monitor, install its software and switch 2D mode off.)");
        }
        if (g.cfg.mode2d && g.cfg.output == L"direct" && !g.sr.Init(g.renderer.Device(), g.renderer.Context()))
        {
            g.sr.InitPlain(g.renderer.Device(), g.renderer.Context());
            g.direct = true;
        }
        else if (g.cfg.output == L"direct")
        {
            if (g.sr.Init(g.renderer.Device(), g.renderer.Context())) g.direct = true;
            else
            {
                Log("Output: built-in 3D unavailable (%s); using Stereo Loom", g.sr.Error().c_str());
                Notify(L"Built-in 3D isn't available (" + Widen(g.sr.Error()) + L"), so the 3D goes to Stereo Loom.\nStart Stereo Loom, or see the log.", true);
            }
        }
        if (g.active)
        {
            const bool wasDirect = g.direct;
            Stop3D(nullptr, true);
            g.direct = wasDirect;
            // Stereo Loom picks the window to draw over only when a sender
            // starts, and checks about twice a second: stay quiet long enough
            // for it to see the old picture end.
            if (!g.direct) g.publishNotBefore = GetTickCount() + 1500;
        }
        if (!g.capture.Start(g.renderer.Device(), target))
        {
            if (!g.profile.empty()) UseSettingsFor(L"");
            Notify(L"Couldn't capture \"" + WindowTitle(target) + L"\". Is it a game window (not minimised)?", true);
            return;
        }
        g.captureStart = GetTickCount();
        g.framesSinceStart = 0;
        g.warnedNoFrames = false;
        // This game's own settings, if it has some.
        const std::wstring exe = IsNotAGame(target) ? std::wstring() : ExeName(target);
        g_modeTarget = target;
        UseSettingsFor(exe);
        // Anti-cheat often objects to a low-level keyboard hook: leave it off
        // while this game is on (the tray menu still works).
        std::wstring ac;
        if (g.cfg.keyboardHook && !exe.empty())
        {
            ac = AntiCheatOf(target);
            if (!ac.empty())
            {
                g.acHookOff = true;
                SetKeyboardHook(g.cfg.keyboardHook);   // stays off while acHookOff
                Log("Anti-cheat found (%s): keyboard hook off while this game is on", Narrow(ac).c_str());
            }
        }
        if (!g.direct) ShowAnchor(target);   // before the first frame is sent, so Stereo Loom finds it
        else
        {
            Log("Output: built-in 3D (Leia SR runtime), no Stereo Loom needed");
            static bool warned = false;
            if (!warned && !g.sr.VersionNote().empty()) { warned = true; Notify(g.sr.VersionNote()); }
            // The 3D picture covers the whole game, so you can't see what's
            // really on top underneath it. If another window (the Xbox app,
            // File Explorer...) lies over the game, your clicks would land on
            // it. Put the game on top first.
            BringToFront(target);
        }
        g.fgSince = 0;
        g.waitNotified = false;
        SetForegroundWindow(target);   // may be refused by Windows; Tick waits for it either way
        g.target = target;
        g.active = true;
        g.userStopped = nullptr;
        g.frames = 0;
        g.fpsTick = GetTickCount();
        g.depth.ResetHistory();
        // Side by side: a game on the list, or the "next window is side by side"
        // choice from the tray (for videos in a browser or player).
        g.sbs = g.sbsNext || (g.profile.empty() ? IsSbsGame(g.cfg.sbsGames, target) : g.cfg.sideBySide);
        g.sbsSession = g.sbsNext;
        g.sbsNext = false;
        if (g.sbs) Log("Input: the game shows side-by-side 3D itself; passing it straight through");
        std::wstring msg = std::wstring(g.cfg.mode2d ? L"2D on: " : L"3D on: ") + WindowTitle(target);
        if (g.sbs) msg += L"\n(the game's own side-by-side 3D)";
        if (!g.profile.empty()) msg += L"\n(with this game's own settings)";
        if (!ac.empty()) msg += L"\n" + ac + L" found: keyboard hook off for this game (the tray menu always works)";
        if (HdrOn(target))
        {
            Log("Warning: Windows HDR is on for this screen; the 3D modes don't work with it");
            msg += L"\nWindows HDR is on: the 3D won't work properly. Turn it off with Win+Alt+B.";
        }
        if (!g.depth.Ready() && !g.depth.Failed()) msg += L"\n(the depth model is still loading)";
        Notify(msg);
        UpdateTooltip();
    }

    void StampSettings()
    {
        WIN32_FILE_ATTRIBUTE_DATA fa{};
        if (GetFileAttributesExW(g.cfgPath.c_str(), GetFileExInfoStandard, &fa)) g.cfgStamp = fa.ftLastWriteTime;
    }

    // Saves what's in use: into the game's own settings while a game that has
    // them is on, otherwise into the main settings.
    void SaveSettings()
    {
        // Karaoke changes live translation's settings while it's on; those changes aren't kept
        // (what's saved is how they were before karaoke).
        if (g.karaoke && !g.karSaving)
        {
            g.karSaving = true;
            const Config keep = g.cfg;
            g.cfg.trArea = g.karPrevArea; g.cfg.trCaption = g.karPrevCaption; g.cfg.trLearn = g.karPrevLearn;
            g.cfg.trSource = g.karPrevSource; g.cfg.trTarget = g.karPrevTarget;
            g.cfg.trEnabled = g.karPrevEnabled;
            SaveSettings();
            g.cfg.trArea = keep.trArea; g.cfg.trCaption = keep.trCaption; g.cfg.trLearn = keep.trLearn;
            g.cfg.trSource = keep.trSource; g.cfg.trTarget = keep.trTarget; g.cfg.trEnabled = keep.trEnabled;
            g.karSaving = false;
            return;
        }
        if (!g.profile.empty())
        {
            if (!g.sbsSession) g.cfg.sideBySide = g.sbs;
            Config::Profile p = g.cfg.CaptureProfile();
            const Config::Profile& old = g.base.profiles[g.profile];
            const auto a = old.find(L"auto_start");
            if (a != old.end()) p[L"auto_start"] = a->second;
            Config next = g.cfg;                       // the settings that aren't per game...
            next.ApplyProfile(g.base.CaptureProfile()); // ...with the main values of those that are
            next.profiles = g.base.profiles;
            next.profiles[g.profile] = p;
            next.extraLines = g.base.extraLines;
            next.sideBySide = false;
            g.base = next;
            g.cfg.profiles = g.base.profiles;
        }
        else
        {
            const auto profiles = g.base.profiles;
            g.base = g.cfg;
            g.base.profiles = profiles;
            g.base.sideBySide = false;
        }
        if (!g.base.Save(g.cfgPath)) Log("Couldn't save the settings file (is it open in another program?)");
        StampSettings();
        g.depth.SetTuning(g.cfg.depthCurve, g.cfg.temporal);
        UpdateTooltip();
        g.tv.Redraw();   // the TV menu shows the new values
    }

    void ShowSliders()
    {
        g.sliders.Show(GetModuleHandleW(nullptr), &g.cfg, [](bool save) {
            if (save) SaveSettings();
            else { g.depth.SetTuning(g.cfg.depthCurve, g.cfg.temporal); UpdateTooltip(); }
        });
    }

    // The retro TV menu (arrow keys, like a TV remote): the most-used settings on five pages. Changes
    // go through the same paths as the tray menu, so they're saved per game too.
    void ToggleTvMenu();
    void Toggle2D();
    void ToggleTranslate();
    std::wstring TranslationStatus();
    void OfferTranslatorDownload();
    void OfferKoreanDownload();
    void OfferOfflineTranslatorDownload();
    void ToggleLearn();
    void ShowWords();
    void TranslateArea();
    void ToggleKaraoke();
    void KaraokeLanguage();
    void KaraokeLyricsTick();
    HWND KaraokeWindow();
    void ToggleMic();
    void KaraokeBeat();
    void KaraokeRemember();
    float MusicVolume();
    void SetMusicVolume(float v);

    void ToggleStats()
    {
        if (g.stats.Visible()) g.stats.Hide();
        else g.stats.Show(GetModuleHandleW(nullptr), g.active ? g.target : nullptr, [] {
            g.cfg.showStats = false;
            SaveSettings();
        });
        g.cfg.showStats = g.stats.Visible();
        SaveSettings();
    }

    bool FileExists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

    // The built-in models: file, how each wants its input, what it gives back.
    struct ModelInfo
    {
        const wchar_t* key;
        const wchar_t* file;      // file name in the models folder
        const wchar_t* label;
        DepthNorm norm;
        DepthOutput output;
        int square;               // square input size (0: keeps the picture's shape; -1: the v3_size setting)
        int fixedW = 0, fixedH = 0;   // a model made for one input size (known in advance, for the warm-up)
    };
    const ModelInfo kModels[] = {
        // ZipDepth HD (University of Bologna, MIT): small and fast, distilled from Depth Anything V2
        // Large, with sharp edges; made for 1024x576. The one model in the release zip.
        { L"zipdepthhd", L"zipdepth_1024x576.onnx",          L"ZipDepth HD",                   DepthNorm::Unit,     DepthOutput::Disparity, 0, 1024, 576 },
        // ZipDepth HD fine-tuned locally on your own frames (keeps strands of hair and poles whole).
        // Personal: never in the release. Used instead of ZipDepth HD whenever it's in the models folder.
        { L"zipdepthsharp", L"zipdepth_sharp_1024x576.onnx", L"ZipDepth HD Sharp (fine detail)", DepthNorm::Unit,   DepthOutput::Disparity, 0, 1024, 576 },
    };

    // The model to use: Sharp if it's here, else ZipDepth HD.
    const wchar_t* BestModelKey()
    {
        return GetFileAttributesW((g.dir + L"\\models\\zipdepth_sharp_1024x576.onnx").c_str()) != INVALID_FILE_ATTRIBUTES
               ? L"zipdepthsharp" : L"zipdepthhd";
    }

    const ModelInfo* FindModel(const std::wstring& key)
    {
        for (const ModelInfo& m : kModels) if (key == m.key) return &m;
        return nullptr;
    }

    const int kRates[] = { 0, 30, 20, 15 };   // depth updates a second (0 = every frame)

    std::wstring ModelPath(const ModelInfo& m) { return g.dir + L"\\models\\" + m.file; }

    // Where the downloadable models come from, with their exact size and
    // SHA-256 (taken from the genuine files). The two largest are checked by
    // exact size only. ZipDepth comes in the release zip.
    struct ModelSource
    {
        const wchar_t* key;
        const wchar_t* url1;
        const wchar_t* url2;
        unsigned long long size;
        const char* sha256;
    };
    const ModelSource kSources[] = {
        // ZipDepth HD (University of Bologna, MIT), exported from its published weights at 1024x576 and
        // kept in StereoForge's own GitHub release "models-1" (also in the release zip).
        { L"zipdepthhd", L"https://github.com/vinarize/StereoForge/releases/download/models-1/zipdepth_1024x576.onnx",
          nullptr, 24788280ull, "73b25c0a8ddf3ebea53558fabb3c8b9cfef7e7a2c43aff09f085a321b4618a2d" },
        // Real-world depth's metric model (Depth Anything 3 Metric Large, 280 x 504).
        // Hugging Face shows its SHA-256 but not its exact size, so it's checked by hash.
        // Soft hair edges' matting model (MODNet, Apache-2.0, via Xenova's ONNX export).
        { L"modnet", L"https://huggingface.co/Xenova/modnet/resolve/fa2fa546052fba4c08921230a26cc69a333fca12/onnx/model.onnx",
          nullptr, 25888640ull, "07c308cf0fc7e6e8b2065a12ed7fc07e1de8febb7dc7839d7b7f15dd66584df9" },
        { L"da3metric", L"https://huggingface.co/TillBeemelmanns/Depth-Anything-V3-ONNX/resolve/4a0af9f060c04111a9076a77f2e3ec8a1186798e/DA3METRIC-LARGE.onnx",
          nullptr, 731352693ull, "5bf4335961d5c2191e192e4fd1bcb7ece1427ac1a6fb2706553b7a9c89ef7691" },
    };
    const ModelSource* SourceOf(const wchar_t* key)
    {
        for (const auto& s : kSources) if (!wcscmp(s.key, key)) return &s;
        return nullptr;
    }

    // Tray menu, a model not downloaded yet: offer to download it.
    void OfferDownload(const ModelInfo& mi)
    {
        const ModelSource* src = SourceOf(mi.key);
        if (!src)
        {
            Notify(std::wstring(mi.label) + L" isn't downloaded. " +
                   (wcscmp(mi.key, L"zipdepthsharp") == 0 ? L"It's trained from your own collected frames (Tools > Collect training frames)." :
                    wcsncmp(mi.key, L"zipdepth", 8) == 0 ? L"Tray menu > Tools > Download 3D models gets it."
                                                         : L"Run export_models.bat (needs Python) to make it."), true);
            return;
        }
        if (g.download.Busy())
        {
            Notify(L"Another model is downloading (" + std::to_wstring(g.download.Percent()) + L"%). One at a time.");
            return;
        }
        wchar_t q[400];
        swprintf_s(q, L"Download %ls (about %llu MB) from Hugging Face?\n\nIt's checked when it arrives (%ls) and only used if it matches. "
                      L"StereoForge keeps working meanwhile; an interrupted download resumes next time.",
                   mi.label, src->size / 1000000ull, src->size && src->sha256[0] ? L"size and SHA-256" : src->sha256[0] ? L"SHA-256" : L"exact size");
        if (MessageBoxW(g.hwnd, q, L"StereoForge", MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND) != IDYES) return;
        std::vector<std::wstring> urls{ src->url1 };
        if (src->url2) urls.push_back(src->url2);
        if (g.download.Start(ModelPath(mi), urls, src->size, src->sha256, g.hwnd, WM_DOWNLOAD_DONE))
        {
            g.downloadKey = mi.key;
            Notify(std::wstring(L"Downloading ") + mi.label + L"... (the tray menu shows progress)");
        }
    }

    bool HaveAny3DModel()
    {
        for (const ModelInfo& m : kModels) if (FileExists(ModelPath(m))) return true;
        return false;
    }

    // Where a downloadable model goes (the depth models by their file; the matting and metric models their own).
    std::wstring MatteModelPath();
    std::wstring MetricModelPath();
    std::wstring SourcePath(const ModelSource& s)
    {
        if (!wcscmp(s.key, L"modnet")) return MatteModelPath();
        if (!wcscmp(s.key, L"da3metric")) return MetricModelPath();
        const ModelInfo* m = FindModel(s.key);
        return m ? ModelPath(*m) : std::wstring();
    }

    // Tools > Download 3D models: the next model in the queue (or done).
    void DownloadNextQueued()
    {
        while (!g.dlQueue.empty())
        {
            const std::wstring key = g.dlQueue.front();
            g.dlQueue.erase(g.dlQueue.begin());
            const ModelSource* src = SourceOf(key.c_str());
            if (!src) continue;
            const std::wstring path = SourcePath(*src);
            if (path.empty() || FileExists(path)) continue;
            std::vector<std::wstring> urls{ src->url1 };
            if (src->url2) urls.push_back(src->url2);
            if (g.download.Start(path, urls, src->size, src->sha256, g.hwnd, WM_DOWNLOAD_DONE))
            {
                g.downloadKey = key;
                Log("3D models: downloading %s", Narrow(key).c_str());
                return;
            }
        }
        g.downloadKey.clear();
        g.dlBundle = false;
        Log("3D models: all downloaded");
        Notify(L"Downloaded and checked. Turn them on in the TV menu or tray menu (Soft hair edges, Real-world depth).");
        if (!g.cfg.mode2d) { StartDepth(); UpdateRealDepth(false); UpdateSoft(false); }
        g.tv.Redraw();
    }

    // which: 0 the 3D essentials (ZipDepth HD, ZipDepth, soft hair edges' matting model, about 75 MB);
    // 1 the big ones as well (Depth Anything 3 Large for the Quality preset, Depth Anything 3 Metric for
    // real-world depth, about 1.4 GB more).
    void OfferAll3DModels(int which)
    {
        if (g.download.Busy()) { Notify(L"A model is downloading (" + std::to_wstring(g.download.Percent()) + L"%). One download at a time."); return; }
        std::vector<std::wstring> keys{ L"zipdepthhd", L"modnet" };
        if (which == 1) keys.push_back(L"da3metric");
        unsigned long long total = 0;
        std::vector<std::wstring> missing;
        for (const std::wstring& k : keys)
        {
            const ModelSource* s = SourceOf(k.c_str());
            if (!s) continue;
            const std::wstring p = SourcePath(*s);
            if (!p.empty() && !FileExists(p)) { missing.push_back(k); total += s->size; }
        }
        if (missing.empty()) { Notify(which ? L"All the 3D extras are already here." : L"The soft hair edges model is already here."); return; }
        wchar_t q[600];
        swprintf_s(q, which
            ? L"Download the 3D extras? About %llu MB, once:\n\n  - MODNet for soft hair edges, and Depth Anything 3 Metric for real-world depth\n"
              L"    (both Apache 2.0, from Hugging Face)\n  - ZipDepth HD (MIT) too if it's missing, from StereoForge's GitHub release\n\n"
              L"Each is checked (size and SHA-256) and only used if it matches. StereoForge keeps working meanwhile."
            : L"Download the soft hair edges model? About %llu MB, once:\n\n  - MODNet (Apache 2.0), from Hugging Face\n"
              L"  - ZipDepth HD (MIT) too if it's missing, from StereoForge's GitHub release\n\n"
              L"Each is checked (size and SHA-256) and only used if it matches. StereoForge keeps working meanwhile.",
            total / 1000000ull);
        if (MessageBoxW(g.hwnd, q, L"StereoForge - 3D models", MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND) != IDYES) return;
        CreateDirectoryW((g.dir + L"\\models").c_str(), nullptr);
        g.dlQueue = missing;
        g.dlBundle = true;
        Notify(L"Downloading the 3D models... (the tray menu's Tools shows progress)");
        DownloadNextQueued();
    }

    // ---- Soft hair edges ----

    // The half-precision copy if it's there (the same mattes, much less graphics time), else the download.
    std::wstring MatteModelPath()
    {
        const std::wstring half = g.dir + L"\\models\\modnet_fp16.onnx";
        if (FileExists(half)) return half;
        return g.dir + L"\\models\\modnet.onnx";
    }

    void OfferMatteDownload()
    {
        const ModelSource* src = SourceOf(L"modnet");
        if (!src) return;
        if (g.download.Busy())
        {
            Notify(L"A model is downloading (" + std::to_wstring(g.download.Percent()) + L"%). The matting model can download after it.");
            return;
        }
        const wchar_t* q =
            L"Soft hair edges needs the MODNet matting model (26 MB) from Hugging Face.\n\n"
            L"It finds how much of each pixel is a person, a few milliseconds of graphics time per run. "
            L"It's checked when it arrives (size and SHA-256) and only used if it matches. Download it?";
        if (MessageBoxW(g.hwnd, q, L"StereoForge", MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND) != IDYES) return;
        if (g.download.Start(MatteModelPath(), { src->url1 }, src->size, src->sha256, g.hwnd, WM_DOWNLOAD_DONE))
        {
            g.downloadKey = src->key;
            Notify(L"Downloading the matting model...");
        }
    }

    // Starts or stops the matting model to match the settings.
    void UpdateSoft(bool offerDownload)
    {
        const bool want = g.cfg.softEdges && !g.depthUnloaded;
        if (!want) { if (g.matteOn) { g.matte.Stop(); g.matteOn = false; Log("Soft hair edges: off"); } return; }
        if (g.matteOn && !g.matte.Failed()) return;
        const std::wstring path = MatteModelPath();
        if (!FileExists(path))
        {
            if (offerDownload) OfferMatteDownload();
            else if (!g.warnedNoMatte)
            {
                g.warnedNoMatte = true;
                Notify(L"Soft hair edges is on but its model isn't downloaded. Turn it off and on in the tray menu to download it.");
            }
            return;
        }
        g.matte.Stop();
        if (!g.matte.Start(path, g.renderer.AdapterIndex(), DepthNorm::Half, DepthOutput::Disparity, true))
        {
            Notify(L"Couldn't start the matting model (soft hair edges).", true);
            return;
        }
        g.matte.Prewarm(1024, 576);
        g.matteOn = true;
        Log("Soft hair edges: on (%s, every %d depth map%s)", Narrow(path.substr(path.find_last_of(L'\\') + 1)).c_str(),
            g.cfg.softEvery, g.cfg.softEvery == 1 ? "" : "s");
    }

    // ---- Real-world depth ----

    std::wstring MetricModelPath()
    {
        std::wstring p = g.cfg.realDepthModel;
        if (p.size() < 2 || p[1] != L':') p = g.dir + L"\\" + p;
        return p;
    }

    void OfferMetricDownload()
    {
        const ModelSource* src = SourceOf(L"da3metric");
        if (!src) return;
        if (g.download.Busy())
        {
            Notify(L"A model is downloading (" + std::to_wstring(g.download.Percent()) + L"%). Real-world depth's model can download after it.");
            return;
        }
        const wchar_t* q =
            L"Real-world depth needs the Depth Anything 3 Metric model (about 730 MB) from Hugging Face.\n\n"
            L"It runs once every second or two (a few tens of milliseconds of graphics time each), "
            L"and is checked when it arrives (SHA-256) and only used if it matches. Download it?";
        if (MessageBoxW(g.hwnd, q, L"StereoForge", MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND) != IDYES) return;
        if (g.download.Start(MetricModelPath(), { src->url1 }, src->size, src->sha256, g.hwnd, WM_DOWNLOAD_DONE))
        {
            g.downloadKey = src->key;
            Notify(L"Downloading the metric depth model... (the tray menu shows progress)");
        }
    }

    // Starts or stops the metric model to match the settings.
    void UpdateRealDepth(bool offerDownload)
    {
        const bool want = g.cfg.realDepth && !g.depthUnloaded;
        if (!want) { if (g.metric.Running()) { g.metric.Stop(); Log("Real depth: off"); } return; }
        g.metric.SetInterval(g.cfg.realDepthEvery);
        if (g.metric.Running() && !g.metric.Failed()) return;
        const std::wstring path = MetricModelPath();
        if (!FileExists(path))
        {
            if (offerDownload) OfferMetricDownload();
            else if (!g.warnedNoMetric)
            {
                g.warnedNoMetric = true;
                Notify(L"Real-world depth is on but its model isn't downloaded, so the normal depth is used. "
                       L"Turn it off and on in the tray menu to download it.");
            }
            return;
        }
        if (!g.metric.Start(path, g.renderer.AdapterIndex()))
            Notify(L"Couldn't start the metric depth model; the normal depth is used.", true);
    }

    // The width of one screen pixel in millimetres, for the monitor the game is on.
    float MmPerPixel(HWND w)
    {
        static HMONITOR cachedMon = nullptr;
        static float cachedMm = 0.0f;
        static int cachedPx = 0;
        HMONITOR mon = MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST);
        if (mon != cachedMon)
        {
            MONITORINFOEXW mi{};
            mi.cbSize = sizeof(mi);
            if (!GetMonitorInfoW(mon, &mi)) return 0.0f;
            cachedPx = std::max(1L, mi.rcMonitor.right - mi.rcMonitor.left);
            cachedMm = 0.0f;
            if (HDC dc = CreateDCW(L"DISPLAY", mi.szDevice, nullptr, nullptr))
            {
                cachedMm = (float)GetDeviceCaps(dc, HORZSIZE);   // from the monitor's own description (EDID)
                DeleteDC(dc);
            }
            const bool sane = cachedMm >= 150.0f && cachedMm <= 3000.0f;
            Log("Real depth: monitor %d pixels wide, %s %.0f mm", cachedPx, sane ? "Windows says" : "unknown size, assuming", sane ? cachedMm : 597.0f);
            if (!sane) cachedMm = 597.0f;   // the 27" Odyssey 3D
            cachedMon = mon;
        }
        const float mm = g.cfg.screenWidthMm > 0.0f ? g.cfg.screenWidthMm : cachedMm;
        return mm / (float)cachedPx;
    }

    // Works out which model file to use from the depth_model setting, falling
    // back to V2 if the chosen one hasn't been downloaded, and starts the
    // depth engine on it.
    bool StartDepth()
    {
        std::wstring want = Lower(g.cfg.depthModel);
        if (want == L"midas") want = L"v2";   // MiDaS was removed
        // Retired in v57q (slower than ZipDepth HD without better depth, or beaten
        // by Depth Anything 3 Large): settings that still name one move on.
        // v59o: one model, ZipDepth HD (or your Sharp one). "auto" and every retired model
        // (Depth Anything 3 Large and V2, plain ZipDepth, ...) mean the best one here.
        if (want == L"auto" || (!FindModel(want) && want.find(L'.') == std::wstring::npos))
            want = L"auto";
        const std::wstring use = want == L"auto" ? std::wstring(BestModelKey()) : want;
        if (want != Lower(g.cfg.depthModel)) g.cfg.depthModel = want;
        g.modelKey = use;
        std::wstring model;
        DepthNorm norm = DepthNorm::ImageNet;
        DepthOutput output = DepthOutput::Disparity;
        g.cfg.squareSize = 0;

        int warmW = 0, warmH = 0;
        if (const ModelInfo* m = FindModel(use))
        {
            if (FileExists(ModelPath(*m)))
            {
                warmW = m->fixedW;
                warmH = m->fixedH;
                model = ModelPath(*m);
                norm = m->norm;
                output = m->output;
                g.modelLabel = m->label;
                g.cfg.squareSize = m->square < 0 ? g.cfg.v3Size : m->square;   // fixed-size models also correct this themselves
                if (m->square < 0) g.modelLabel += L", " + std::to_wstring(g.cfg.v3Size);
            }
            else
            {
                // Not downloaded: the other one if it's here.
                for (const wchar_t* k : { L"zipdepthsharp", L"zipdepthhd" })
                    if (const ModelInfo* f = FindModel(k); f && FileExists(ModelPath(*f)))
                    {
                        warmW = f->fixedW; warmH = f->fixedH;
                        model = ModelPath(*f); norm = f->norm; output = f->output;
                        g.modelLabel = f->label;
                        g.modelKey = f->key;
                        g.cfg.squareSize = f->square;
                        break;
                    }
                if (!model.empty())
                    Notify(std::wstring(m->label) + L" isn't downloaded yet, so " + g.modelLabel + L" is used.\n"
                           L"Tray menu > Depth model gets it.");
            }
        }
        else
        {
            model = g.cfg.depthModel;
            if (model.size() < 2 || model[1] != L':') model = g.dir + L"\\" + model;
            if (!FileExists(model)) { Notify(L"Model not found:\n" + model + L"\nUsing ZipDepth HD instead.", true); model.clear(); }
            else
            {
                g.cfg.squareSize = g.cfg.depthSquare;
                norm = g.cfg.depthNorm == L"half" ? DepthNorm::Half : g.cfg.depthNorm == L"unit" ? DepthNorm::Unit : DepthNorm::ImageNet;
                output = g.cfg.depthOutput == L"depth" ? DepthOutput::Depth : DepthOutput::Disparity;
                g.modelLabel = L"your own model";
            }
        }
        if (model.empty() && !FindModel(use))
            for (const wchar_t* k : { L"zipdepthsharp", L"zipdepthhd" })   // (your own model wasn't found)
                if (const ModelInfo* f = FindModel(k); f && FileExists(ModelPath(*f)))
                {
                    warmW = f->fixedW; warmH = f->fixedH;
                    model = ModelPath(*f); norm = f->norm; output = f->output;
                    g.modelLabel = f->label; g.modelKey = f->key;
                    break;
                }

        g.depth.Stop();
        g.depth.SetTuning(g.cfg.depthCurve, g.cfg.temporal);
        g.depth.ResetHistory();
        g.warnedDepthFail = false;
        Log("Depth model: %s", Narrow(model).c_str());
        if (!FileExists(model))
        {
            // No 3D model here at all (the 2D download leaves them out).
            Log("Depth: no depth model downloaded");
            Notify(L"3D needs a depth model, and none is downloaded yet: tray menu > Depth model > ZipDepth HD (25 MB). "
                   L"Until then it's shown in 2D.", true);
            g.cfg.mode2d = true;   // 2D until a model is downloaded (Ctrl+Alt+2 for 3D then)
            g.depthUnloaded = true;
            return false;
        }
        if (!g.depth.Start(model, g.renderer.AdapterIndex(), norm, output))
        {
            Notify(L"The depth model didn't load:\n" + model + L"\nThe release zip has a fresh copy.", true);
            return false;
        }
        // Get the slow first run (DirectML compiling the network) done now, at
        // the size a game on this screen will most likely need, so the 3D
        // doesn't stall for seconds when the game starts.
        int pw = g.cfg.squareSize, ph = g.cfg.squareSize;
        if (warmW > 0) { pw = warmW; ph = warmH; }
        else if (pw <= 0)
        {
            const int sw = std::max(1, GetSystemMetrics(SM_CXSCREEN)), sh = std::max(1, GetSystemMetrics(SM_CYSCREEN));
            auto r14 = [](float v) { return std::max(14, (int)std::lround(v / 14.0f) * 14); };
            if (sw >= sh) { pw = r14((float)g.cfg.depthWidth); ph = r14((float)g.cfg.depthWidth * sh / sw); }
            else          { ph = r14((float)g.cfg.depthWidth); pw = r14((float)g.cfg.depthWidth * sw / sh); }
        }
        g.depth.Prewarm(pw, ph);
        g.depthModelPath = model;
        g.depthNormUsed = norm;
        g.depthOutputUsed = output;
        g.warmW = pw; g.warmH = ph;
        UpdateCrop();
        return true;
    }

    // Starts or stops the close-up depth's second engine to match the settings.
    void UpdateCrop()
    {
        const bool want = g.cfg.cropPass && !g.depthUnloaded && !g.depthModelPath.empty();
        if (!want)
        {
            if (!g.cropModel.empty()) { g.cropDepth.Stop(); g.cropModel.clear(); Log("Close-up depth: off"); }
            return;
        }
        if (g.cropModel == g.depthModelPath && !g.cropDepth.Failed()) return;
        g.cropDepth.Stop();
        g.cropModel.clear();
        if (!g.cropDepth.Start(g.depthModelPath, g.renderer.AdapterIndex(), g.depthNormUsed, g.depthOutputUsed, true))
        {
            Notify(L"Couldn't start the close-up depth (second depth model run).", true);
            return;
        }
        g.cropDepth.Prewarm(g.warmW, g.warmH);
        g.cropModel = g.depthModelPath;
        Log("Close-up depth: on (crop %.0f%%, every %d depth map%s)", g.cfg.cropSize * 100.0f, g.cfg.cropEvery, g.cfg.cropEvery == 1 ? "" : "s");
    }

    // After settings changed as a whole (a game's own settings, a preset, the
    // file reloaded): redo what needs more than a redraw.
    // The translator in use, for live translation and karaoke (Microsoft's key decrypted here).
    void ApplyTranslator()
    {
        std::wstring key = g.cfg.trKeyMicrosoft.empty() ? std::wstring() : UnprotectKey(g.cfg.trKeyMicrosoft);
        SetOnlineTranslator(g.cfg.trEngine, key, g.cfg.trMsRegion);
        if (!key.empty()) SecureZeroMemory(&key[0], key.size() * sizeof(wchar_t));
    }

    void SettingsChanged(const Config& old)
    {
        ApplyTranslator();
        g.depth.SetTuning(g.cfg.depthCurve, g.cfg.temporal);
        if (Lower(old.depthModel) != Lower(g.cfg.depthModel) || old.v3Size != g.cfg.v3Size || old.depthSquare != g.cfg.depthSquare ||
            old.depthNorm != g.cfg.depthNorm || old.depthOutput != g.cfg.depthOutput)
        {
            if (StartDepth()) Log("Depth: now %s", Narrow(g.modelLabel).c_str());   // a different model or size: load it afresh
        }
        else if (old.depthWidth != g.cfg.depthWidth)
            g.depth.ResetHistory();
        if (old.keyboardHook != g.cfg.keyboardHook) SetKeyboardHook(g.cfg.keyboardHook);
        if (old.cropPass != g.cfg.cropPass) UpdateCrop();
        if (old.softEdges != g.cfg.softEdges) UpdateSoft(false);
        if (old.realDepth != g.cfg.realDepth || old.realDepthModel != g.cfg.realDepthModel || old.realDepthEvery != g.cfg.realDepthEvery)
        {
            if (old.realDepthModel != g.cfg.realDepthModel) g.metric.Stop();
            UpdateRealDepth(false);
        }
        g.sr.SetLatency(g.cfg.srLatency);
        g.sr.SetRuntimeFolder(g.cfg.srPath);
        g.sliders.Refresh();
        UpdateTooltip();
    }

    // The settings for this game (program name), or the main ones ("" or a
    // game without its own).
    // ---- Sharing a game's settings: export to a small file, import one ----

    std::wstring DialogFolder()
    {
        wchar_t docs[MAX_PATH] = {};
        if (GetEnvironmentVariableW(L"USERPROFILE", docs, MAX_PATH)) return std::wstring(docs) + L"\\Documents";
        return {};
    }

    void ExportProfile(const std::wstring& exe)
    {
        const auto it = g.base.profiles.find(exe);
        if (it == g.base.profiles.end()) return;
        std::wstring base = exe;
        if (base.size() > 4 && Lower(base.substr(base.size() - 4)) == L".exe") base.resize(base.size() - 4);
        wchar_t file[MAX_PATH] = {};
        wcsncpy_s(file, (base + L" StereoForge settings.ini").c_str(), _TRUNCATE);
        const std::wstring folder = DialogFolder();
        OPENFILENAMEW of{};
        of.lStructSize = sizeof(of);
        of.hwndOwner = g.hwnd;
        of.lpstrFilter = L"StereoForge game settings (*.ini)\0*.ini\0All files\0*.*\0";
        of.lpstrFile = file;
        of.nMaxFile = MAX_PATH;
        of.lpstrInitialDir = folder.empty() ? nullptr : folder.c_str();
        of.lpstrDefExt = L"ini";
        of.lpstrTitle = L"Export this game's StereoForge settings";
        of.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (!GetSaveFileNameW(&of)) return;

        std::string text = "# StereoForge settings for one game. To use them: tray menu >\n"
                           "# Games with their own settings > Import a game's settings...\n";
        text += "[game: " + Narrow(exe) + "]\n";
        for (const auto& kv : it->second) text += Narrow(kv.first) + " = " + Narrow(kv.second) + "\n";
        FILE* f = _wfopen(file, L"wb");
        if (!f || fwrite(text.data(), 1, text.size(), f) != text.size())
        {
            if (f) fclose(f);
            Notify(L"Couldn't write that file.", true);
            return;
        }
        fclose(f);
        Notify(exe + L"'s settings exported.");
    }

    void ImportProfile()
    {
        wchar_t file[MAX_PATH] = {};
        const std::wstring folder = DialogFolder();
        OPENFILENAMEW of{};
        of.lStructSize = sizeof(of);
        of.hwndOwner = g.hwnd;
        of.lpstrFilter = L"StereoForge game settings (*.ini;*.txt)\0*.ini;*.txt\0All files\0*.*\0";
        of.lpstrFile = file;
        of.nMaxFile = MAX_PATH;
        of.lpstrInitialDir = folder.empty() ? nullptr : folder.c_str();
        of.lpstrTitle = L"Import a game's StereoForge settings";
        of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (!GetOpenFileNameW(&of)) return;

        // The same reader as the settings file: [game: x.exe] sections.
        Config in;
        if (!in.Load(file) || in.profiles.empty())
        {
            Notify(L"No game settings found in that file (it needs a [game: program.exe] section).", true);
            return;
        }
        const auto& keys = Config::ProfileKeys();
        int added = 0;
        std::wstring last;
        for (const auto& pr : in.profiles)
        {
            // Only real per-game settings, checked and limited like any others.
            Config::Profile raw;
            for (const auto& kv : pr.second)
                if (std::find(keys.begin(), keys.end(), kv.first) != keys.end()) raw[kv.first] = kv.second;
            if (raw.empty()) continue;
            Config check = g.base;
            check.ApplyProfile(raw);
            Config::Profile p;
            for (const auto& kv : raw) p[kv.first] = check.Get(kv.first);
            const auto a = pr.second.find(L"auto_start");
            p[L"auto_start"] = a != pr.second.end() ? a->second : L"true";

            if (g.base.profiles.count(pr.first))
            {
                const std::wstring q = pr.first + L" already has its own settings.\n\nReplace them with the imported ones?";
                if (MessageBoxW(g.hwnd, q.c_str(), L"StereoForge", MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND) != IDYES)
                    continue;
            }
            g.base.profiles[pr.first] = p;
            last = pr.first;
            ++added;
        }
        if (!added)
        {
            Notify(L"Nothing imported.");
            return;
        }
        g.cfg.profiles = g.base.profiles;
        if (!g.base.Save(g.cfgPath)) Log("Couldn't save the settings file");
        StampSettings();
        // If the game is on right now, it uses its new settings straight away.
        if (g.active)
        {
            const std::wstring exe = ExeName(g.target);
            if (!exe.empty() && g.base.profiles.count(exe)) UseSettingsFor(exe);
        }
        Notify(added == 1 ? L"Imported settings for " + last + L"." : L"Imported settings for " + std::to_wstring(added) + L" games.");
    }

    // The mode's extras (game, video, or auto by the program 3D is on). Custom: as set.
    void ApplyModeExtras()
    {
        if (g.cfg.mode == 0) return;
        const HWND t = g.active ? g.target : g_modeTarget;
        const bool video = g.cfg.mode == 2 || (g.cfg.mode == 3 && t && IsVideoProgram(t));
        g.cfg.ApplyMode(video);
        g_modeVideo = video;
    }

    void UseSettingsFor(const std::wstring& exe)
    {
        const Config old = g.cfg;
        Config next = g.base;
        const auto it = exe.empty() ? g.base.profiles.end() : g.base.profiles.find(exe);
        const std::wstring was = g.profile;
        g.profile = it != g.base.profiles.end() ? exe : std::wstring();
        if (!g.profile.empty()) next.ApplyProfile(it->second);
        next.squareSize = old.squareSize;
        next.halfWidthEyes = old.halfWidthEyes;
        g.cfg = next;
        if (g.profile != was)
            Log(g.profile.empty() ? "Settings: the main ones" : "Settings: %s's own", Narrow(g.profile).c_str());
        ApplyModeExtras();
        SettingsChanged(old);
    }

    void SwitchModel(const wchar_t* which)
    {
        if (g.modelKey == which && Lower(g.cfg.depthModel) == which) return;
        g.cfg.depthModel = which;
        SaveSettings();
        if (StartDepth()) Notify(L"Switching to " + g.modelLabel + L" (takes a few seconds)");
    }

    void LoadGapNet();
    void WeaveIfDue();

    // A translation key just pasted into the settings file (tr_key): kept encrypted
    // for this Windows user instead, as Microsoft Translator's key, and the plain copy dropped.
    bool SecureKey(Config& c)
    {
        if (c.trKeyPlain.empty()) return false;
        std::wstring k = c.trKeyPlain;
        c.trKeyPlain.clear();
        if (!k.empty() && k[0] == L'\x01') k = UnprotectKey(k.substr(1));   // the older single slot
        while (!k.empty() && iswspace(k.back())) k.pop_back();
        while (!k.empty() && iswspace(k.front())) k.erase(0, 1);
        if (k.empty()) return false;
        c.trKeyMicrosoft = ProtectKey(k);
        c.trEngine = 3;
        SecureZeroMemory(&k[0], k.size() * sizeof(wchar_t));
        Log("Translation key: stored encrypted (Microsoft Translator)");
        return true;
    }

    void ReloadSettings(bool quiet = false)
    {
        const Config old = g.cfg;
        Config fresh;
        fresh.Load(g.cfgPath);
        const bool newKey = SecureKey(fresh);
        g.base = fresh;
        if (newKey) { g.base.Save(g.cfgPath); Notify(L"Translation key saved (encrypted for your Windows account)."); }
        StampSettings();
        if (!g.renderer.LoadShaders(g.shaderPath))
            Notify(L"Shader error (kept the old shaders):\n" + Widen(g.renderer.ShaderError()).substr(0, 200), true);
        LoadGapNet();
        UseSettingsFor(g.profile);   // the game's own settings again (they may have changed too)
        if (old.output != g.cfg.output && g.active) { HWND t = g.target; Stop3D(nullptr, true); Start3D(t); }
        Notify(quiet ? L"Settings file changed: reloaded it" : L"Settings reloaded");
    }

    // Three ready-made balances of quality and speed. Saved like any other
    // change: into the game's own settings if it has some.
    void ApplyPreset(int preset)
    {
        const Config old = g.cfg;
        const wchar_t* name = L"";
        if (preset == (int)kCleanerEye)
        {
            // The eye opposite the dominant one, cleaner: a quarter-ish of the
            // shift stays with the dominant eye, more sharpening, more search steps.
            if (g.cfg.dominantEye == 0) g.cfg.dominantEye = 2;
            g.cfg.dominance = 0.8f;
            g.cfg.shiftSharpen = 0.4f;
            g.cfg.steps = std::max(g.cfg.steps, 48);
            SaveSettings();
            SettingsChanged(old);
            Notify(std::wstring(L"Cleaner other eye: 80% of the 3D on the ") + (g.cfg.dominantEye == 1 ? L"right" : L"left") +
                   L" eye, sharpened" + (g.profile.empty() ? L"" : L"\n(saved for this game)"));
            return;
        }
        switch (preset)
        {
        case kQuality:
            g.cfg.depthModel = L"auto";   // (every preset: ZipDepth HD, or your Sharp one)
            g.cfg.v3Size = 518; g.cfg.depthMaxRate = 30; g.cfg.renderScale = 1.0f; g.cfg.steps = 48;
            name = L"Quality";
            break;
        case kBalanced:
            g.cfg.depthModel = L"auto";
            g.cfg.v3Size = 364; g.cfg.depthMaxRate = 30; g.cfg.renderScale = 1.0f; g.cfg.steps = 32;   // depth up to 30 times a second
            name = L"Balanced";
            break;
        default:
            g.cfg.depthModel = L"auto";
            g.cfg.depthMaxRate = 30; g.cfg.renderScale = 0.75f; g.cfg.steps = 24;
            name = L"Performance";
            break;
        }
        g.cfg.mode = 0;   // the preset sets the depth rate: custom
        SaveSettings();
        SettingsChanged(old);
        Notify(std::wstring(name) + L": " + g.modelLabel +
               (g.profile.empty() ? L"" : L"\n(saved for this game)"));
    }

    // Tray menu: is the game's folder set up for game depth? Says what's
    // missing and offers to copy StereoForge's two files in.
    void CheckReShade()
    {
        if (!g.active) return;
        const std::wstring exePath = ExePath(g.target);
        const size_t slash = exePath.find_last_of(L'\\');
        if (slash == std::wstring::npos) return;
        const std::wstring dir = exePath.substr(0, slash);
        auto there = [](const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; };
        const std::wstring ac = AntiCheatOf(g.target);
        const std::wstring addonHere = dir + L"\\StereoForgeDepth.addon64";
        const std::wstring addonVulkan = L"C:\\ProgramData\\ReShade\\StereoForgeDepth.addon64";
        const std::wstring fxDir = dir + L"\\reshade-shaders\\Shaders";
        const std::wstring fx = fxDir + L"\\StereoForgeDepth.fx";
        const bool reshade = there(dir + L"\\ReShade.ini") || there(dir + L"\\ReShade.log");
        const bool addon = there(addonHere) || there(addonVulkan);
        const bool effect = there(fx);
        std::wstring text = L"Game folder:\n" + dir + L"\n\n";
        text += std::wstring(reshade ? L"[x]" : L"[  ]") + L" ReShade installed (with add-on support)\n";
        text += std::wstring(addon ? L"[x]" : L"[  ]") + L" StereoForgeDepth.addon64\n";
        text += std::wstring(effect ? L"[x]" : L"[  ]") + L" reshade-shaders\\Shaders\\StereoForgeDepth.fx\n";
        UINT flags = MB_OK | MB_ICONINFORMATION;
        if (!ac.empty())
        {
            text += L"\nThis game uses " + ac + L". Don't add ReShade to it: anti-cheat can block the game or your account.\n"
                    L"AI depth works without it.";
            flags = MB_OK | MB_ICONWARNING;
        }
        else if (!reshade)
            text += L"\nInstall ReShade \"with full add-on support\" from reshade.me into this game (pick the exe above),\n"
                    L"then choose this again to copy StereoForge's files in.";
        else if (!addon || !effect)
        {
            text += L"\nCopy the missing StereoForge files into the game's folder now?";
            flags = MB_YESNO | MB_ICONQUESTION;
        }
        else
            text += L"\nEverything's there. In the game, press Home for ReShade's menu and tick StereoForgeDepth\n"
                    L"(and check the Add-ons tab). If ReShade can't see the effect, its effect folder may be elsewhere:\n"
                    L"see the README.";
        const int answer = MessageBoxW(nullptr, text.c_str(), L"StereoForge: game depth setup", flags | MB_TOPMOST | MB_SETFOREGROUND);
        if (answer != IDYES) return;
        bool ok = true;
        if (!addon) ok &= CopyFileW((g.dir + L"\\reshade\\StereoForgeDepth.addon64").c_str(), addonHere.c_str(), TRUE) != FALSE;
        if (!effect)
        {
            CreateDirectoryW((dir + L"\\reshade-shaders").c_str(), nullptr);
            CreateDirectoryW(fxDir.c_str(), nullptr);
            ok &= CopyFileW((g.dir + L"\\reshade\\StereoForgeDepth.fx").c_str(), fx.c_str(), TRUE) != FALSE;
        }
        Log("ReShade setup: copied StereoForge's files to %s%s", Narrow(dir).c_str(), ok ? "" : " (some failed)");
        Notify(ok ? L"Copied. Restart the game, then tick StereoForgeDepth in ReShade's menu (Home)."
                  : L"Couldn't copy everything (the game folder may need administrator rights). See the log.", !ok);
    }

    // Stereo Loom output: another program's window in front, over the game?
    // (Stereo Loom's own window and Windows' stand-ins don't count.)
    bool LoomAside()
    {
        HWND fg = GetForegroundWindow();
        if (!fg || fg == g.target || fg == g.hwnd || fg == g.anchor || fg == g.sliders.Window() || fg == g.stats.Window()) return false;
        DWORD fgPid = 0, gamePid = 0;
        GetWindowThreadProcessId(fg, &fgPid);
        GetWindowThreadProcessId(g.target, &gamePid);
        if (fgPid == gamePid || fgPid == GetCurrentProcessId()) return false;
        wchar_t cls[64] = L"";
        GetClassNameW(fg, cls, 64);
        if (wcscmp(cls, L"ForegroundStaging") == 0) return false;
        if (ExeName(fg).find(L"stereoloom") != std::wstring::npos) return false;
        RECT game{}, r{}, o{};
        if (!ClientScreenRect(g.target, game) || FAILED(DwmGetWindowAttribute(fg, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))) return false;
        if (!IntersectRect(&o, &r, &game)) return false;
        const LONG ga = (game.right - game.left) * (game.bottom - game.top);
        return ga > 0 && (o.right - o.left) * (o.bottom - o.top) * 20 > ga;
    }

    // Tools menu or Ctrl+Alt+C: training frames on/off (two tones = on, one = off,
    // since notifications don't show over fullscreen games).
    // Picture looks: the TV picture settings and the analogue filter set together in one go
    // (tray: Picture extras > Picture look; TV menu: PICTURE page). Changing any value after makes it Custom.
    const wchar_t* kLooks[5] = { L"CLEAN", L"ANIME", L"FILM", L"GAME SHARP", L"RETRO TV" };
    int g_look = -1;   // the last look chosen (this session)
    void ApplyLook(int k)
    {
        g_look = std::clamp(k, 0, 4);
        const Config old = g.cfg;
        Config& c = g.cfg;
        c.analogFilter = false;
        switch (k)
        {
        case 1:   // Anime: clean lines and bright flat colour
            c.ApplyPicMode(4);
            c.picBrightness = 0; c.picContrast = 5; c.picColour = 10; c.picTint = 0; c.picSharpness = 15;
            c.picTemp = 1; c.picGamma = 0; c.picBlack = 1; c.picNr = 1;
            break;
        case 2:   // Film: the Cinema picture mode (softer, warm, deeper mid-tones)
            c.ApplyPicMode(2);
            break;
        case 3:   // Game sharp: crisp edges, lifted shadows
            c.ApplyPicMode(4);
            c.picBrightness = 2; c.picContrast = 6; c.picColour = 5; c.picTint = 0; c.picSharpness = 25;
            c.picTemp = 1; c.picGamma = -1; c.picBlack = 1; c.picNr = 0;
            break;
        case 4:   // Retro TV: a warm, soft CRT over composite video (no scanlines)
            c.ApplyPicMode(4);
            c.picBrightness = 0; c.picContrast = 0; c.picColour = -5; c.picTint = 0; c.picSharpness = -10;
            c.picTemp = 2; c.picGamma = 0; c.picBlack = 0; c.picNr = 0;
            c.analogFilter = true; c.analogStandard = 1; c.analogSignal = 3; c.analogScanlines = 0; c.analogAmount = 0.8f;
            break;
        default:  // Clean: as it comes
            c.ApplyPicMode(0);
            break;
        }
        SaveSettings();
        SettingsChanged(old);
        Notify(std::wstring(L"Picture look: ") + kLooks[std::clamp(k, 0, 4)] + (g.profile.empty() ? L"" : L" (for this game)"));
        g.tv.Redraw();
    }

    void ToggleTvMenu()
    {
        if (g.tv.Visible()) { g.tv.Hide(); return; }
        auto cmd = [](UINT id) { SendMessageW(g.hwnd, WM_COMMAND, id, 0); };
        auto apply = [](const std::function<void()>& fn) { const Config old = g.cfg; fn(); SaveSettings(); SettingsChanged(old); };
        auto onOff = [](bool b) { return std::wstring(b ? L"ON" : L"OFF"); };
        auto num = [](const wchar_t* fmt, double v) { wchar_t b[32]; swprintf(b, 32, fmt, v); return std::wstring(b); };
        using F = std::function<float()>;
        std::vector<TvPage> pages;
        // The last line of every page: back to the defaults for that page's settings
        // (Enter or Right; Left does nothing, so it can't happen by accident).
        auto resetItem = [=](const wchar_t* what, std::function<void(const Config&)> fn) {
            return TvItem{ L"\u521d\u671f\u5316 Reset page", [] { return std::wstring(L"ENTER"); }, nullptr,
                [=](int d) {
                    if (d <= 0) return;
                    const Config def;
                    apply([&] { fn(def); });
                    Tones(2);
                    Log("TV menu: %s back to defaults", Narrow(what).c_str());
                } };
        };

        pages.push_back({ L"\u7acb\u4f53\u8abf\u6574", L"3D ADJUST", {
            { L"3D / 2D", [] { return std::wstring(g.cfg.mode2d ? L"2D" : L"3D"); }, nullptr, [](int) { Toggle2D(); } },
            { L"Depth", [=] { return num(L"%.2f%%", g.cfg.strength * 100.0); }, F([] { return g.cfg.strength / 0.05f; }),
              [=](int d) { apply([d] { g.cfg.strength = std::clamp(g.cfg.strength + d * 0.0005f, 0.0f, 0.05f); }); } },
            { L"Pop-out", [=] { return num(L"%.0f%%", (1.0 - g.cfg.convergence) * 100.0); }, F([] { return 1.0f - g.cfg.convergence; }),
              [=](int d) { apply([d] { g.cfg.convergence = std::clamp(g.cfg.convergence - d * 0.02f, 0.0f, 1.0f); }); } },
            { L"Dominant eye", [] { return std::wstring(g.cfg.dominantEye == 1 ? L"LEFT" : g.cfg.dominantEye == 2 ? L"RIGHT" : L"NONE"); }, nullptr,
              [=](int d) { cmd(ID_DOM_FIRST + (UINT)((g.cfg.dominantEye + d + 3) % 3)); } },
            { L"Other eye share", [=] { return num(L"%.0f%%", g.cfg.dominance * 100.0); }, F([] { return (g.cfg.dominance - 0.5f) / 0.5f; }),
              [=](int d) { apply([d] { g.cfg.dominance = std::clamp(g.cfg.dominance + d * 0.05f, 0.5f, 1.0f); }); } },
            { L"Auto pop-out", [=] { return onOff(g.cfg.autoConvergence); }, nullptr, [=](int) { cmd(ID_AUTO_CONV); } },
            { L"Swap eyes", [=] { return onOff(g.cfg.swapEyes); }, nullptr, [](int) { g.cfg.swapEyes = !g.cfg.swapEyes; SaveSettings(); } },
            resetItem(L"3D adjust", [](const Config& d) {
                g.cfg.strength = d.strength; g.cfg.convergence = d.convergence; g.cfg.dominantEye = d.dominantEye;
                g.cfg.dominance = d.dominance; g.cfg.autoConvergence = d.autoConvergence; g.cfg.swapEyes = d.swapEyes;
            }),
        } });

        pages.push_back({ L"\u8f2a\u90ed\u8abf\u6574", L"3D EDGES", {
            { L"Sharpen", [=] { return num(L"%.2f", g.cfg.shiftSharpen); }, F([] { return g.cfg.shiftSharpen; }),
              [=](int d) { apply([d] { g.cfg.shiftSharpen = std::clamp(g.cfg.shiftSharpen + d * 0.05f, 0.0f, 1.0f); }); } },
            { L"Edge smoothing", [=] { return num(L"%.1f", g.cfg.edgeSmooth); }, F([] { return g.cfg.edgeSmooth / 4.0f; }),
              [=](int d) { apply([d] { g.cfg.edgeSmooth = std::clamp(g.cfg.edgeSmooth + d * 0.1f, 0.0f, 4.0f); }); } },
            { L"Edge grow", [=] { return num(L"%.1f", g.cfg.edgeGrow); }, F([] { return g.cfg.edgeGrow / 4.0f; }),
              [=](int d) { apply([d] { g.cfg.edgeGrow = std::clamp(g.cfg.edgeGrow + d * 0.1f, 0.0f, 4.0f); }); } },
            { L"Ghost reduction", [=] { return num(L"%.2f", g.cfg.ghostReduce); }, F([] { return g.cfg.ghostReduce; }),
              [=](int d) { apply([d] { g.cfg.ghostReduce = std::clamp(g.cfg.ghostReduce + d * 0.05f, 0.0f, 1.0f); }); } },
            { L"Floating window", [=] { return num(L"%.1f%%", g.cfg.edgeFade * 100.0); }, F([] { return g.cfg.edgeFade / 0.1f; }),
              [=](int d) { apply([d] { g.cfg.edgeFade = std::clamp(g.cfg.edgeFade + d * 0.005f, 0.0f, 0.1f); }); } },
            resetItem(L"3D edges", [](const Config& d) {
                g.cfg.shiftSharpen = d.shiftSharpen; g.cfg.edgeSmooth = d.edgeSmooth; g.cfg.edgeGrow = d.edgeGrow;
                g.cfg.ghostReduce = d.ghostReduce; g.cfg.edgeFade = d.edgeFade;
            }),
        } });

        // TV picture settings. Changing any value makes the picture mode Custom.
        static const wchar_t* kPicModes[5] = { L"STANDARD", L"VIVID", L"CINEMA", L"GAME", L"CUSTOM" };
        static const wchar_t* kTemps[4] = { L"COOL", L"NORMAL", L"WARM 1", L"WARM 2" };
        static const wchar_t* kLowHigh[4] = { L"OFF", L"LOW", L"MEDIUM", L"HIGH" };
        auto picInt = [=](const wchar_t* name, int Config::* field) {
            return TvItem{ name, [field] { const int v = g.cfg.*field; return (v > 0 ? L"+" : L"") + std::to_wstring(v); },
                [field] { return (g.cfg.*field + 50) / 100.0f; },
                [=](int d) { apply([=] { g.cfg.*field = std::clamp(g.cfg.*field + d * 2, -50, 50); g.cfg.picMode = 4; }); } };
        };
        pages.push_back({ L"\u753b\u8cea\u8abf\u6574", L"PICTURE", {
            { L"Look", [] { return std::wstring(g_look < 0 ? L"-" : kLooks[g_look]); }, nullptr,
              [=](int d) {
                  // Left / Right: the previous or next look (picture settings and analogue filter together).
                  cmd(ID_LOOK_FIRST + (UINT)((std::max(g_look, 0) + (d < 0 ? 4 : 1)) % 5));
              } },
            { L"Picture mode", [] { return std::wstring(kPicModes[std::clamp(g.cfg.picMode, 0, 4)]); }, nullptr,
              [=](int d) { cmd(ID_PIC_MODE_FIRST + (UINT)((g.cfg.picMode + d + 5) % 5)); } },
            picInt(L"Brightness", &Config::picBrightness),
            picInt(L"Contrast", &Config::picContrast),
            picInt(L"Colour", &Config::picColour),
            picInt(L"Tint", &Config::picTint),
            picInt(L"Sharpness", &Config::picSharpness),
            resetItem(L"picture", [](const Config&) { g.cfg.ApplyPicMode(0); }),
        } });
        pages.push_back({ L"\u753b\u8cea\u8a73\u7d30", L"ADVANCED", {
            { L"Colour temp", [] { return std::wstring(kTemps[std::clamp(g.cfg.picTemp, 0, 3)]); }, nullptr,
              [=](int d) { apply([d] { g.cfg.picTemp = std::clamp(g.cfg.picTemp + d, 0, 3); g.cfg.picMode = 4; }); } },
            { L"Gamma", [] { const int v = g.cfg.picGamma; return (v > 0 ? L"+" : L"") + std::to_wstring(v); },
              F([] { return (g.cfg.picGamma + 3) / 6.0f; }),
              [=](int d) { apply([d] { g.cfg.picGamma = std::clamp(g.cfg.picGamma + d, -3, 3); g.cfg.picMode = 4; }); } },
            { L"Black boost", [] { return std::wstring(kLowHigh[std::clamp(g.cfg.picBlack, 0, 2) == 2 ? 3 : g.cfg.picBlack]); }, nullptr,
              [=](int d) { apply([d] { g.cfg.picBlack = std::clamp(g.cfg.picBlack + d, 0, 2); g.cfg.picMode = 4; }); } },
            { L"Noise reduction", [] { return std::wstring(kLowHigh[std::clamp(g.cfg.picNr, 0, 3)]); }, nullptr,
              [=](int d) { apply([d] { g.cfg.picNr = std::clamp(g.cfg.picNr + d, 0, 3); g.cfg.picMode = 4; }); } },
            { L"Demo split", [=] { return onOff(g.cfg.picDemo); }, nullptr,
              [](int) { g.cfg.picDemo = !g.cfg.picDemo; Log("TV picture demo split %s", g.cfg.picDemo ? "on" : "off"); } },
            resetItem(L"advanced picture", [](const Config& d) {
                g.cfg.picTemp = d.picTemp; g.cfg.picGamma = d.picGamma; g.cfg.picBlack = d.picBlack; g.cfg.picNr = d.picNr;
                g.cfg.picDemo = false;
                g.cfg.picMode = g.cfg.picBrightness || g.cfg.picContrast || g.cfg.picColour || g.cfg.picTint || g.cfg.picSharpness ? 4 : 0;
            }),
        } });

        // Sound: Windows' own volume, mute and balance, the 3D program's own volume, and the
        // effects (through Equalizer APO). The same for every game.
        auto snd = [](const std::function<void(Config&)>& fn, bool custom) {
            fn(g.cfg);
            if (custom) g.cfg.sndMode = 4;
            g.base.sndMode = g.cfg.sndMode; g.base.sndBass = g.cfg.sndBass; g.base.sndTreble = g.cfg.sndTreble;
            g.base.sndVoice = g.cfg.sndVoice; g.base.sndWidth = g.cfg.sndWidth; g.base.sndLoudness = g.cfg.sndLoudness;
            SaveSettings();
            static bool told = false;   // (once a session; the menu shows NO APO beside the values)
            if (!Audio::ApplyEffects(g.cfg) && Audio::ProcessorState() != 0 && !told && (told = true))
                Notify(L"Equalizer APO not detected - bass, treble and the sound effects are inactive. "
                       L"SOUND+ > Sound processor installs it (free).");
        };
        // A sound effect's value, with a note when Equalizer APO isn't there to make it work.
        auto apo = [](std::wstring v) { return Audio::ProcessorState() == 0 ? v : v + L"  NO APO"; };
        auto targetPid = [] { DWORD pid = 0; if (g.active && g.target) GetWindowThreadProcessId(g.target, &pid); return pid; };
        static const wchar_t* kSndModes[5] = { L"STANDARD", L"MUSIC", L"MOVIE", L"VOICE", L"CUSTOM" };
        static const wchar_t* kOffLowHigh[3] = { L"OFF", L"LOW", L"HIGH" };
        static const wchar_t* kWidths[3] = { L"OFF", L"WIDE", L"WIDER" };
        auto signedNum = [](int v) { return (v > 0 ? L"+" : L"") + std::to_wstring(v); };
        {
            TvPage sound{ L"\u97f3\u58f0", L"SOUND", {
                { L"Volume", [] { const float v = Audio::Volume(); return v < 0 ? std::wstring(L"-") : std::to_wstring((int)std::lround(v * 100)); },
                  F([] { return std::max(0.0f, Audio::Volume()); }),
                  [](int d) { const float v = Audio::Volume(); if (v >= 0) Audio::SetVolume(v + d * 0.02f); } },
                { L"Mute", [=] { return onOff(Audio::Muted()); }, nullptr, [](int) { Audio::SetMuted(!Audio::Muted()); } },
                { L"Balance", [] {
                      const int b = (int)std::lround(Audio::Balance() * 10);
                      return b == 0 ? std::wstring(L"CENTRE") : (b < 0 ? L"L " : L"R ") + std::to_wstring(std::abs(b)); },
                  F([] { return (Audio::Balance() + 1.0f) * 0.5f; }),
                  [](int d) { Audio::SetBalance(std::round(Audio::Balance() * 10 + d) / 10.0f); } },
                { L"Game volume", [=] { const float v = Audio::AppVolume(targetPid()); return v < 0 ? std::wstring(L"NO SOUND") : std::to_wstring((int)std::lround(v * 100)); },
                  F([=] { return std::max(0.0f, Audio::AppVolume(targetPid())); }),
                  [=](int d) { const DWORD pid = targetPid(); const float v = Audio::AppVolume(pid); if (v >= 0) Audio::SetAppVolume(pid, v + d * 0.02f); } },
                { L"Sound mode", [] { return std::wstring(kSndModes[std::clamp(g.cfg.sndMode, 0, 4)]); }, nullptr,
                  [=](int d) { snd([d](Config& c) { c.ApplySndMode((c.sndMode + d + 5) % 5); }, false); } },
                { L"Bass", [=] { return apo(signedNum(g.cfg.sndBass)); }, F([] { return (g.cfg.sndBass + 10) / 20.0f; }),
                  [=](int d) { snd([d](Config& c) { c.sndBass = std::clamp(c.sndBass + d, -10, 10); }, true); } },
                { L"Treble", [=] { return apo(signedNum(g.cfg.sndTreble)); }, F([] { return (g.cfg.sndTreble + 10) / 20.0f; }),
                  [=](int d) { snd([d](Config& c) { c.sndTreble = std::clamp(c.sndTreble + d, -10, 10); }, true); } },
                resetItem(L"sound", [=](const Config&) { Audio::SetBalance(0.0f); snd([](Config& c) { c.ApplySndMode(0); }, false); }),
            } };
            sound.live = true;   // the volume can change elsewhere too
            pages.push_back(std::move(sound));
        }
        {
            TvPage sound2{ L"\u97f3\u58f0\u8a73\u7d30", L"SOUND+", {
                { L"Clear voice", [=] { return apo(kOffLowHigh[std::clamp(g.cfg.sndVoice, 0, 2)]); }, nullptr,
                  [=](int d) { snd([d](Config& c) { c.sndVoice = std::clamp(c.sndVoice + d, 0, 2); }, true); } },
                { L"Surround width", [=] { return apo(kWidths[std::clamp(g.cfg.sndWidth, 0, 2)]); }, nullptr,
                  [=](int d) { snd([d](Config& c) { c.sndWidth = std::clamp(c.sndWidth + d, 0, 2); }, true); } },
                { L"Loudness", [=] { return apo(onOff(g.cfg.sndLoudness)); }, nullptr,
                  [=](int) { snd([](Config& c) { c.sndLoudness = !c.sndLoudness; }, true); } },
                // Enter: not installed, the official download page (with the steps); installed, its Device Selector.
                { L"Sound processor", [] {
                      const int s = Audio::ProcessorState();
                      return std::wstring(s == 0 ? L"READY" : s == 1 ? L"INSTALL: ENTER" : L"NO ACCESS"); }, nullptr,
                  [=](int d) {
                      if (d <= 0) return;
                      if (Audio::OpenProcessorSetup())
                          Notify(L"Equalizer APO's Device Selector: tick the speakers or headphones you use, then restart the PC if it asks.");
                      else
                          Notify(L"Equalizer APO (free): download it from the page that just opened and run the installer. "
                                 L"At the end, tick the speakers or headphones you use and restart the PC. "
                                 L"The TV menu then shows READY and bass, treble and the effects work.");
                      Audio::ApplyEffects(g.cfg);   // (if it's there now, write the settings)
                  } },
                resetItem(L"sound effects", [=](const Config& d) {
                    snd([&d](Config& c) { c.sndVoice = d.sndVoice; c.sndWidth = d.sndWidth; c.sndLoudness = d.sndLoudness;
                                          c.sndMode = c.sndBass || c.sndTreble ? 4 : 0; }, false); }),
            } };
            sound2.live = true;
            pages.push_back(std::move(sound2));
        }

        // Live translation.
        {
            auto trSave = [](const std::function<void(Config&)>& fn) {
                fn(g.cfg);
                g.base.trTarget = g.cfg.trTarget; g.base.trEngine = g.cfg.trEngine; g.base.trArea = g.cfg.trArea;
                g.base.trKeyMicrosoft = g.cfg.trKeyMicrosoft; g.base.trMsRegion = g.cfg.trMsRegion;
                g.base.trSource = g.cfg.trSource; g.base.trCaption = g.cfg.trCaption; g.base.trReader = g.cfg.trReader; g.base.trPixel = g.cfg.trPixel;
                SaveSettings();
                ApplyTranslator();
                g.live.ClearError();
            };
            static const wchar_t* kMsRegions[] = { L"", L"australiaeast", L"eastasia", L"southeastasia", L"japaneast", L"koreacentral",
                                                    L"eastus", L"westus2", L"westeurope", L"northeurope", L"uksouth", L"centralindia" };
            constexpr int kMsRegionCount = (int)(sizeof(kMsRegions) / sizeof(kMsRegions[0]));
            TvPage tp{ L"\u7ffb\u8a33", L"TRANSLATE", {
                { L"Live translation", [=] { return onOff(g.cfg.trEnabled); }, nullptr, [](int) { ToggleTranslate(); } },
                // The translator: Google's free web translator (no key, limited at times), or Microsoft
                // Translator with your own key (Azure's free tier: 2 million characters a month), which
                // falls back to Google if it can't.
                { L"Translator", [] { return std::wstring(g.cfg.trEngine == 3 ? L"MICROSOFT" : g.cfg.trEngine == 1 ? L"OFFLINE" : L"GOOGLE"); }, nullptr,
                  [=](int d) {
                      // Google, Offline, Microsoft (and round).
                      static const int order[3] = { 2, 1, 3 };
                      int cur = 0;
                      for (int i = 0; i < 3; ++i) if (order[i] == g.cfg.trEngine) cur = i;
                      const int next = order[(cur + (d < 0 ? 2 : 1)) % 3];
                      if (next == 3 && g.cfg.trKeyMicrosoft.empty())
                          Notify(L"Microsoft Translator needs your own key (free from Azure: a Translator resource on the free F0 tier). "
                                 L"Copy the key, then press Enter on Microsoft key.");
                      if (next == 1 && !OfflineTranslatorInstalled())
                          Notify(L"The offline translator isn't downloaded yet: press Enter on Offline translator.");
                      trSave([next](Config& c) { c.trEngine = next; });
                  } },
                // Opus-MT on this PC (Enter downloads it): no limits; Google uses it while it's limiting requests.
                { L"Offline translator", [] { return std::wstring(OfflineTranslatorInstalled() ? L"READY" : L"DOWNLOAD"); }, nullptr,
                  [](int d) { if (d > 0) OfferOfflineTranslatorDownload(); } },
                // Enter: the key copied to the clipboard is stored (encrypted for your Windows account).
                { L"Microsoft key", [] { return std::wstring(g.cfg.trKeyMicrosoft.empty() ? L"PASTE (ENTER)" : L"SET"); }, nullptr,
                  [=](int d) {
                      if (d <= 0) return;
                      std::wstring k;
                      if (OpenClipboard(g.hwnd))
                      {
                          if (HANDLE h = GetClipboardData(CF_UNICODETEXT))
                              if (const wchar_t* p = static_cast<const wchar_t*>(GlobalLock(h))) { k = p; GlobalUnlock(h); }
                          CloseClipboard();
                      }
                      while (!k.empty() && iswspace(k.back())) k.pop_back();
                      while (!k.empty() && iswspace(k.front())) k.erase(0, 1);
                      bool ok = k.size() >= 32 && k.size() <= 128;
                      for (wchar_t c : k) ok = ok && iswalnum(c);
                      if (!ok) { Notify(L"No key on the clipboard. Copy your Microsoft Translator key (Azure portal: your Translator resource, Keys and Endpoint), then press Enter here.", true); return; }
                      const std::wstring stored = ProtectKey(k);
                      SecureZeroMemory(&k[0], k.size() * sizeof(wchar_t));
                      trSave([&stored](Config& c) { c.trKeyMicrosoft = stored; c.trEngine = 3; });
                      Log("Translation key: stored encrypted (Microsoft Translator)");
                      Notify(L"Microsoft Translator key saved (encrypted for your Windows account). Set Microsoft region to your resource's region.");
                  } },
                // The Azure resource's region (Keys and Endpoint shows it), or GLOBAL.
                { L"Microsoft region", [] { std::wstring r = g.cfg.trMsRegion.empty() ? std::wstring(L"GLOBAL") : g.cfg.trMsRegion;
                                                  for (wchar_t& c : r) c = (wchar_t)towupper(c);
                                                  return r; }, nullptr,
                  [=](int d) {
                      int cur = 0;
                      for (int i = 0; i < kMsRegionCount; ++i) if (g.cfg.trMsRegion == kMsRegions[i]) cur = i;
                      cur = (cur + d + kMsRegionCount) % kMsRegionCount;
                      trSave([cur](Config& c) { c.trMsRegion = kMsRegions[cur]; });
                  } },
                // Japanese to English, all on this PC: the offline reader and translator (or Windows' reader).
                { L"Reader", [] { return std::wstring(g.cfg.trReader == 1 ? L"WINDOWS" : L"OFFLINE"); }, nullptr,
                  [=](int) { trSave([](Config& c) { c.trReader = c.trReader == 1 ? 0 : 1; }); } },
                { L"Read from", [] { return std::wstring(g.cfg.trArea == 1 ? L"BOTTOM" : L"WHOLE SCREEN"); }, nullptr,
                  [=](int) { trSave([](Config& c) { c.trArea = 1 - c.trArea; }); } },
                { L"Caption", [] { return std::wstring(g.cfg.trCaption == 1 ? L"BOTTOM" : g.cfg.trCaption == 2 ? L"TOP" : L"UNDER TEXT"); }, nullptr,
                  [=](int d) { trSave([d](Config& c) { c.trCaption = (c.trCaption + d + 3) % 3; }); } },
                // Learning Japanese: furigana and romaji with each translation; the words on screen one by one.
                { L"Learning mode", [=] { return onOff(g.cfg.trLearn); }, nullptr, [](int) { ToggleLearn(); } },
                { L"Word breakdown", [] { return std::wstring(L"ENTER"); }, nullptr,
                  [](int d) { if (d > 0) PostMessageW(g.hwnd, WM_HOTKEY, HK_WORDS, 0); } },
                // Translate just one area (drag a box round it), or the whole screen again.
                { L"Area", [] { return std::wstring(g.live.HasRegion() ? L"PICKED" : L"WHOLE SCREEN"); }, nullptr,
                  [](int d) { if (d > 0) PostMessageW(g.hwnd, WM_HOTKEY, HK_AREA, 0); } },
                // The reader upgrade (Enter downloads it): a better Japanese reader (PP-OCRv6) and the
                // Korean reader, after which Korean screens are read as Korean by themselves.
                { L"Reader upgrade", [] { return std::wstring(LiveTranslate::KoreanInstalled() ? L"READY" : L"DOWNLOAD"); }, nullptr,
                  [](int d) { if (d > 0) OfferKoreanDownload(); } },
                // Status. NOT INSTALLED: Enter downloads the offline reader and translator. A missing
                // Windows reader (Reader: WINDOWS): Enter installs it (asks for admin).
                { L"Status", [] { return TranslationStatus(); }, nullptr,
                  [](int d) {
                      if (d <= 0) return;
                      const std::wstring st = TranslationStatus();
                      if (st == L"NOT INSTALLED") { OfferTranslatorDownload(); return; }
                      if (st.find(L"READER") == std::wstring::npos || g.cfg.trReader != 1) return;
                      if (g.live.InstallReader(g.cfg))
                          Notify(L"Installing Windows' text recognition for Japanese (Windows asked for permission). "
                                 L"It takes a minute; the status changes by itself.");
                      else
                          Notify(L"Couldn't start the install. In Windows Settings > Time & language > Language & region, add Japanese.", true);
                  } },
                resetItem(L"translation", [=](const Config& d) {
                    trSave([&d](Config& c) { c.trArea = d.trArea; c.trCaption = d.trCaption; c.trReader = d.trReader; c.trPixel = d.trPixel; });
                    if (g.cfg.trEnabled) ToggleTranslate();
                }),
            } };
            tp.live = true;
            pages.push_back(std::move(tp));
        }

        // Karaoke, for sing-along videos (YouTube and the like): the mic through the speakers with an
        // echo, the video's own on-screen lyrics with furigana, romaji and English, and each song's
        // mic, echo and music volume remembered.
        {
            auto karSave = [](const std::function<void(Config&)>& fn) {
                fn(g.cfg);
                g.base.karMicVolume = g.cfg.karMicVolume; g.base.karEcho = g.cfg.karEcho; g.base.karRemember = g.cfg.karRemember; g.base.karLang = g.cfg.karLang; g.base.karLearn = g.cfg.karLearn; g.base.karTranslate = g.cfg.karTranslate;
                SaveSettings();
                g.mic.SetVolume(g.cfg.karMicVolume);
                g.mic.SetEcho(g.cfg.karEcho);
                KaraokeRemember();
            };
            static const wchar_t* kEchoes[] = { L"OFF", L"ROOM", L"KARAOKE", L"HALL" };
            TvPage kp{ L"\u30ab\u30e9\u30aa\u30b1", L"KARAOKE", {
                // Lyrics: live translation set up for sing-along videos (reads the lower part of the
                // picture; the translation under each line of the lyrics).
                { L"Lyrics", [=] { return onOff(g.karaoke); }, nullptr, [](int) { ToggleKaraoke(); } },
                // Where the lyrics come from: the video's own on-screen lyrics, or LRCLIB's timed lyrics
                // for the song Windows' media controls say is playing (any video, music videos too).
                { L"Lyrics from", [] { return std::wstring(g.cfg.karSource == 1 ? L"ONLINE + FILES" : L"ON SCREEN"); }, nullptr,
                  [=](int) {
                      const bool on = g.karaoke;
                      if (on) ToggleKaraoke();
                      karSave([](Config& c) { c.karSource = 1 - c.karSource; });
                      if (on) ToggleKaraoke();
                  } },
                { L"Lyrics found", [] {
                      if (g.cfg.karSource != 1) return std::wstring(L"-");
                      if (!g.karaoke) return std::wstring(L"LYRICS OFF");
                      return g.lyrics.Status(); }, nullptr, nullptr },
                // Another person's timings for the same song (LRCLIB often has several).
                { L"Lyrics version", [] { return g.karaoke && g.karOnline ? g.lyrics.Version() : std::wstring(L"-"); }, nullptr,
                  [](int d) { if (g.karaoke && g.karOnline) { g.lyrics.NextVersion(d); g.karShown.clear(); } } },
                // Early or late: LRCLIB's timings are for the song itself; a music video's intro moves them.
                { L"Lyrics timing", [=] { return num(L"%+.2f s", g.karOffset); }, nullptr,
                  [](int d) { g.karOffset = std::clamp(g.karOffset + d * 0.25f, -30.0f, 30.0f); g.karShown.clear(); KaraokeRemember(); } },
                // The songs' language: Japanese (readings on the lyrics, English under them) or English
                // (each line in Japanese, with readings and romaji).
                { L"Song language", [] { return std::wstring(g.cfg.karLang == 1 ? L"ENGLISH" : L"JAPANESE"); }, nullptr,
                  [=](int) {
                      karSave([](Config& c) { c.karLang = 1 - c.karLang; });
                      if (g.karaoke && g.karOnline) g.lyrics.Start(&g.live.Study(), g.cfg.karLang, g.cfg.karLearn, g.cfg.karTranslate);
                      else if (g.karaoke) { KaraokeLanguage(); g.live.Stop(g.caption, false); }
                  } },
                { L"Mic", [] { return std::wstring(g.mic.Running() ? L"ON" : L"OFF"); },
                  F([] { return g.mic.Running() ? g.mic.Level() : 0.0f; }), [](int) { ToggleMic(); } },
                { L"Mic volume", [=] { return std::to_wstring((int)std::lround(g.cfg.karMicVolume * 100)); },
                  F([] { return g.cfg.karMicVolume / 1.5f; }),
                  [=](int d) { karSave([d](Config& c) { c.karMicVolume = std::clamp(c.karMicVolume + d * 0.05f, 0.0f, 1.5f); }); } },
                { L"Echo", [] { return std::wstring(kEchoes[std::clamp(g.cfg.karEcho, 0, 3)]); }, nullptr,
                  [=](int d) { karSave([d](Config& c) { c.karEcho = (c.karEcho + d + 4) % 4; }); } },
                // Online lyrics: each line translated too, or just the song's own words.
                { L"Translation", [=] {
                      if (g.cfg.karSource != 1) return std::wstring(g.cfg.karLang == 1 ? L"JAPANESE" : L"ENGLISH");
                      return g.cfg.karTranslate ? std::wstring(g.cfg.karLang == 1 ? L"JAPANESE" : L"ENGLISH") : std::wstring(L"OFF"); }, nullptr,
                  [=](int) {
                      if (g.cfg.karSource != 1) { Notify(L"Lyrics read off the screen are always translated (that's what they're for). Translation OFF is for online lyrics."); return; }
                      karSave([](Config& c) { c.karTranslate = !c.karTranslate; });
                      if (g.karaoke && g.karOnline) { g.lyrics.Start(&g.live.Study(), g.cfg.karLang, g.cfg.karLearn, g.cfg.karTranslate); g.karShown.clear(); }
                  } },
                // Readings with the lyrics: furigana and romaji for Japanese, romaja for Korean (online lyrics).
                { L"Readings", [=] { return onOff(g.cfg.karLearn); }, nullptr,
                  [=](int) {
                      karSave([](Config& c) { c.karLearn = !c.karLearn; });
                      if (g.karaoke && g.karOnline) g.lyrics.Start(&g.live.Study(), g.cfg.karLang, g.cfg.karLearn, g.cfg.karTranslate);
                      else if (g.karaoke) { KaraokeLanguage(); g.live.Stop(g.caption, false); }
                  } },
                // The song's own volume (the browser's or player's sound), so the mic sits on top.
                { L"Music volume", [] { const float v = MusicVolume(); return v < 0 ? std::wstring(L"NO SOUND") : std::to_wstring((int)std::lround(v * 100)); },
                  F([] { return std::max(0.0f, MusicVolume()); }),
                  [](int d) { const float v = MusicVolume(); if (v >= 0) { SetMusicVolume(v + d * 0.02f); KaraokeRemember(); } } },
                { L"Remember songs", [=] { return onOff(g.cfg.karRemember); }, nullptr,
                  [=](int) { karSave([](Config& c) { c.karRemember = !c.karRemember; }); } },
                { L"Song", [] {
                      std::wstring t = g.karaoke && g.karOnline && !g.lyrics.Song().empty() ? g.lyrics.Song()
                                     : g.karSong.empty() ? std::wstring(L"-") : g.karSong;
                      if (t.size() > 24) t = t.substr(0, 23) + L"\u2026";
                      return t; }, nullptr, nullptr },
                resetItem(L"karaoke", [=](const Config& d) {
                    karSave([&d](Config& c) { c.karMicVolume = d.karMicVolume; c.karEcho = d.karEcho; c.karRemember = d.karRemember; c.karLang = d.karLang; c.karLearn = d.karLearn; c.karTranslate = d.karTranslate; });
                    g.karOffset = 0.0f;
                    if (g.karaoke && g.karOnline) g.lyrics.Start(&g.live.Study(), g.cfg.karLang, g.cfg.karLearn, g.cfg.karTranslate);
                    else if (g.karaoke) { KaraokeLanguage(); g.live.Stop(g.caption, false); } }),
            } };
            kp.live = true;   // (the mic meter and the song)
            pages.push_back(std::move(kp));
        }

        pages.push_back({ L"\u753b\u8cea\u88dc\u6b63", L"EXTRAS", {
            { L"Motion comp", [=] { return onOff(g.cfg.motionComp); }, nullptr, [=](int) { cmd(ID_MOTION_COMP); } },
            { L"Steady edges", [=] { return onOff(g.cfg.steadyEdges); }, nullptr, [=](int) { cmd(ID_STEADY); } },
            { L"Soft hair edges", [=] { return onOff(g.cfg.softEdges); }, nullptr, [=](int) { cmd(ID_SOFT_EDGES); } },
            { L"AI gap fill", [=] { return onOff(g.cfg.aiGapFill); }, nullptr, [=](int) { cmd(ID_AI_GAP); } },
            { L"Fill gaps", [=] { return onOff(g.cfg.gapFill > 0.0f); }, nullptr, [=](int) { cmd(ID_GAP_FILL); } },
            { L"Real-world depth", [=] { return onOff(g.cfg.realDepth); }, nullptr, [=](int) { cmd(ID_REAL_DEPTH); } },
            // Back to the default mode (automatic game / video), which sets these as it should for what's on.
            resetItem(L"extras", [](const Config& d) {
                g.cfg.mode = d.mode;
                ApplyModeExtras();
                g.cfg.aiGapFill = d.aiGapFill; g.cfg.gapFill = d.gapFill;
            }),
        } });

        static const wchar_t* kStd[3] = { L"NTSC", L"PAL", L"SECAM" };
        static const wchar_t* kSig[6] = { L"RGB", L"COMPONENT", L"S-VIDEO", L"COMPOSITE", L"RF AERIAL", L"VHS" };
        static const wchar_t* kScanN[4] = { L"NONE", L"SOFT", L"MEDIUM", L"HARD" };
        pages.push_back({ L"\u30a2\u30ca\u30ed\u30b0", L"ANALOGUE", {
            { L"Filter", [=] { return onOff(g.cfg.analogFilter); }, nullptr,
              [=](int) { cmd(ID_ANA_STD_FIRST + (g.cfg.analogFilter ? 0u : 1u + (UINT)g.cfg.analogStandard)); } },
            { L"Standard", [] { return std::wstring(kStd[std::clamp(g.cfg.analogStandard, 0, 2)]); }, nullptr,
              [=](int d) { cmd(ID_ANA_STD_FIRST + 1 + (UINT)((g.cfg.analogStandard + d + 3) % 3)); } },
            { L"Colour signal", [] { return std::wstring(kSig[std::clamp(g.cfg.analogSignal, 0, 5)]); }, nullptr,
              [=](int d) { cmd(ID_ANA_SIG_FIRST + (UINT)((g.cfg.analogSignal + d + 6) % 6)); } },
            { L"Scanlines", [] { return std::wstring(kScanN[std::clamp(g.cfg.analogScanlines, 0, 3)]); }, nullptr,
              [=](int d) { cmd(ID_ANA_SCAN_FIRST + (UINT)((g.cfg.analogScanlines + d + 4) % 4)); } },
            { L"Strength", [=] { return num(L"%.0f%%", g.cfg.analogAmount * 100.0); }, F([] { return g.cfg.analogAmount; }),
              [=](int d) {
                  const int k = std::clamp((int)std::lround(g.cfg.analogAmount * 4.0f) - 1 + d, 0, 3);
                  cmd(ID_ANA_AMT_FIRST + (UINT)k);
              } },
            resetItem(L"analogue", [](const Config& d) {
                g.cfg.analogFilter = d.analogFilter; g.cfg.analogStandard = d.analogStandard; g.cfg.analogSignal = d.analogSignal;
                g.cfg.analogScanlines = d.analogScanlines; g.cfg.analogAmount = d.analogAmount;
            }),
        } });

        pages.push_back({ L"\u6df1\u5ea6\u8a2d\u5b9a", L"DEPTH", {
            { L"Depth model", [] {
                  const std::wstring k = g.modelKey;
                  return std::wstring(k == L"zipdepthhd" ? L"ZIPDEPTH HD" : k == L"zipdepthsharp" ? L"ZD HD SHARP" : L"OWN MODEL"); }, nullptr,
              [=](int d) {
                  // The next downloaded model in the list, either way.
                  const int n = (int)(sizeof(kModels) / sizeof(kModels[0]));
                  int cur = 0;
                  for (int i = 0; i < n; ++i) if (g.modelKey == kModels[i].key) cur = i;
                  for (int s = 1; s <= n; ++s)
                  {
                      const int i = ((cur + d * s) % n + n) % n;
                      if (FileExists(ModelPath(kModels[i])) ) { cmd(ID_MODEL_FIRST + (UINT)i); break; }
                  }
              } },
            { L"Depth updates", [] { return g.cfg.depthMaxRate == 0 ? std::wstring(L"EVERY FRAME") : std::to_wstring(g.cfg.depthMaxRate) + L" A SEC"; }, nullptr,
              [=](int d) {
                  const int n = (int)(sizeof(kRates) / sizeof(kRates[0]));
                  int cur = 0;
                  for (int i = 0; i < n; ++i) if (kRates[i] == g.cfg.depthMaxRate) cur = i;
                  cmd(ID_RATE_FIRST + (UINT)(((cur + d) % n + n) % n));
              } },
            { L"Show depth map", [=] { return onOff(g.showDepth); }, nullptr, [](int) { g.showDepth = !g.showDepth; } },
            { L"Stats window", [=] { return onOff(g.stats.Visible()); }, nullptr, [](int) { ToggleStats(); } },
            resetItem(L"depth", [](const Config& d) {
                g.cfg.depthModel = d.depthModel;
                Config m = d;
                m.ApplyMode(g_modeVideo);   // the depth rate follows the mode (30 a second)
                g.cfg.depthMaxRate = g.cfg.mode == 0 ? d.depthMaxRate : m.depthMaxRate;
                g.showDepth = false;
            }),
        } });

        pages.push_back({ L"\u8868\u793a\u8a2d\u5b9a", L"MENU STYLE", {
            { L"Skin", [] { return std::wstring(TvSkinShort(g.cfg.tvSkin)); }, nullptr,
              [=](int d) { cmd(ID_TV_SKIN_FIRST + (UINT)((g.cfg.tvSkin + d + TvSkinCount()) % TvSkinCount())); } },
            { L"Language", [] { return std::wstring(TvLanguageName(g.cfg.tvLanguage)); }, nullptr,
              [=](int d) { cmd(ID_TV_LANG_FIRST + (UINT)((g.cfg.tvLanguage + d + TvLanguageCount()) % TvLanguageCount())); } },
            { L"Position", [] { return std::wstring(g.cfg.tvPosition == 1 ? L"CENTRE" : g.cfg.tvPosition == 2 ? L"RIGHT" : L"LEFT"); }, nullptr,
              [](int d) { g.cfg.tvPosition = (g.cfg.tvPosition + d + 3) % 3; g.base.tvPosition = g.cfg.tvPosition; SaveSettings();
                          g.tv.SetStyle(g.cfg.tvPosition, g.cfg.tvGlass, g.cfg.tvSounds); } },
            { L"Glass", [] { return std::wstring(g.cfg.tvGlass == 0 ? L"LIGHT" : g.cfg.tvGlass == 2 ? L"DARK" : L"MEDIUM"); }, nullptr,
              [](int d) { g.cfg.tvGlass = std::clamp(g.cfg.tvGlass + d, 0, 2); g.base.tvGlass = g.cfg.tvGlass; SaveSettings();
                          g.tv.SetStyle(g.cfg.tvPosition, g.cfg.tvGlass, g.cfg.tvSounds); } },
            { L"Menu sounds", [=] { return onOff(g.cfg.tvSounds); }, nullptr,
              [](int) { g.cfg.tvSounds = !g.cfg.tvSounds; g.base.tvSounds = g.cfg.tvSounds; SaveSettings();
                        g.tv.SetStyle(g.cfg.tvPosition, g.cfg.tvGlass, g.cfg.tvSounds); } },
            resetItem(L"menu style", [](const Config& d) {
                g.cfg.tvSkin = d.tvSkin; g.base.tvSkin = d.tvSkin; g.cfg.tvPosition = d.tvPosition; g.base.tvPosition = d.tvPosition;
                g.cfg.tvGlass = d.tvGlass; g.base.tvGlass = d.tvGlass; g.cfg.tvSounds = d.tvSounds; g.base.tvSounds = d.tvSounds;
                g.cfg.tvLanguage = d.tvLanguage; g.base.tvLanguage = d.tvLanguage;
                g.tv.SetSkin(d.tvSkin); g.tv.SetStyle(d.tvPosition, d.tvGlass, d.tvSounds); g.tv.SetLanguage(d.tvLanguage);
            }),
        } });

        // Information, like a TV's info screen: live, nothing to change.
        {
            TvPage info{ L"\u60c5\u5831", L"INFORMATION", {
                { L"Picture", [] { return std::wstring(!g.active ? L"OFF" : g.cfg.mode2d ? L"2D" : L"3D"); }, nullptr, nullptr },
                { L"Source", [] {
                      std::wstring s = g.profile.empty() ? std::wstring(g.active ? L"WINDOW" : L"-") : g.profile;
                      if (s.size() > 20) s = s.substr(0, 19) + L"\u2026";
                      return s; }, nullptr, nullptr },
                { L"Frame rate", [] { wchar_t b[32]; swprintf(b, 32, L"%.0f FPS", g.active ? (double)g.fps : 0.0); return std::wstring(b); }, nullptr, nullptr },
                { L"Depth model", [] {
                      std::wstring s = g.modelLabel.empty() ? std::wstring(L"-") : g.modelLabel;
                      const size_t cut = s.find(L" (");
                      if (cut != std::wstring::npos) s = s.substr(0, cut);
                      if (s.size() > 20) s = s.substr(0, 19) + L"\u2026";
                      return s; }, nullptr, nullptr },
                { L"Depth time", [] { wchar_t b[32]; swprintf(b, 32, L"%.1f MS", g.active ? g.depth.AverageMs() : 0.0); return std::wstring(b); }, nullptr, nullptr },
                { L"Eye width", [] { return g.active ? std::to_wstring(g.renderer.EyeWidth()) + L" PX" : std::wstring(L"-"); }, nullptr, nullptr },
                { L"Mode", [] { return std::wstring(g.cfg.mode == 1 ? L"GAME" : g.cfg.mode == 2 ? L"VIDEO" : g.cfg.mode == 3 ? L"AUTO" : L"CUSTOM"); }, nullptr, nullptr },
            } };
            info.live = true;
            pages.push_back(std::move(info));
        }

        g.tv.SetSkin(g.cfg.tvSkin);
        g.tv.SetStyle(g.cfg.tvPosition, g.cfg.tvGlass, g.cfg.tvSounds);
        g.tv.SetLanguage(g.cfg.tvLanguage);
        g.tv.Show(GetModuleHandleW(nullptr), g.active ? g.target : nullptr, std::move(pages), [] { Log("TV menu closed"); });
        Log("TV menu open (arrows: choose and change; PgUp/PgDn or Tab: page; Enter: switch; Esc: close)");
    }

    // 2D mode on/off (Ctrl+Alt+2, tray, TV menu): no 3D and no depth model, the lens
    // in 2D; the TV picture settings and filters still apply. Saved with this game's settings.
    void Toggle2D()
    {
        if (g.cfg.mode2d && !g.has3D && g.cfg.output == L"direct")
        {
            Notify(L"No 3D monitor found (its 3D software, Leia's runtime, isn't installed), so StereoForge stays in 2D.", true);
            return;
        }
        if (g.cfg.mode2d && !HaveAny3DModel())
        {
            Notify(L"3D needs a depth model: tray menu > Tools > Download 3D models.", true);
            return;
        }
        g.cfg.mode2d = !g.cfg.mode2d;
        if (!g.cfg.mode2d && g.depthUnloaded)
        {
            g.depthUnloaded = false;
            StartDepth();
            UpdateRealDepth(false);
            UpdateSoft(false);
        }
        if (g.active && !g.cfg.mode2d && !g.sr.Has3D())
        {
            // (Started in 2D without the Leia runtime connected: start again for the 3D weave.)
            HWND t = g.target;
            Stop3D(nullptr, true);
            Start3D(t);
        }
        SaveSettings();
        Tones(g.cfg.mode2d ? 1 : 2);   // one tone: 2D, two: 3D
        Log("%s mode", g.cfg.mode2d ? "2D" : "3D");
        Notify(g.cfg.mode2d ? (g.active ? L"2D mode: no 3D, full sharpness. The TV picture settings and filters still work (Ctrl+Alt+2 for 3D)."
                                        : L"2D mode. Start it from the tray menu (Start 2D) or with Ctrl+Alt+3, on the game or video.")
                            : (g.active ? L"3D mode." : L"3D mode. Start it from the tray menu (Start 3D) or with Ctrl+Alt+3."));
    }

    // The screen reader for live translation: what's downloaded, from where, and how each file is
    // checked: PaddleOCR's models (Apache 2.0) from a GitHub release that hosts them as ONNX, and
    // the Japanese character list from PaddleOCR's own repository. (Google Translate translates.)
    struct TrFile { const wchar_t* name; const wchar_t* url; unsigned long long size; const char* sha; int group; };
    // group: 0 the Japanese reader, 1 the Korean reader, 2 the offline translator (each downloaded when asked for).
    const TrFile kTrFiles[] = {
        { L"ocr_det.onnx", L"https://github.com/GreatV/oar-ocr/releases/download/v0.3.0/pp-ocrv5_mobile_det.onnx", 4826518,
          "1eb7b4f7ab657ebd1c66d5f79bca7497f29768a2e3c15e52daecbba1a8e4a039", 0 },
        { L"ocr_rec_ja.onnx", L"https://github.com/GreatV/oar-ocr/releases/download/v0.3.0/japan_pp-ocrv3_mobile_rec.onnx", 10097703,
          "da59d4dbb6786a92a3823c32b3f48179d18e29903d61462842aad9eb422a77a1", 0 },
        { L"ocr_rec_v5.onnx", L"https://github.com/GreatV/oar-ocr/releases/download/v0.3.0/pp-ocrv5_mobile_rec.onnx", 16562373,
          "243a0f06d826761323e9045e9b113ab2c191c3aa50565585e628300b8eda0224", 0 },
        { L"ocr_dict_v5.txt", L"https://github.com/GreatV/oar-ocr/releases/download/v0.3.0/ppocrv5_dict.txt", 74012,
          "d1979e9f794c464c0d2e0b70a7fe14dd978e9dc644c0e71f14158cdf8342af1b", 0 },
        { L"ocr_dict_ja.txt", L"https://raw.githubusercontent.com/PaddlePaddle/PaddleOCR/v2.7.0/ppocr/utils/dict/japan_dict.txt", 17332,
          "1dcfcb41eec90576a945b3084f22ade11ced506e24f14879245b071698f308e8", 0 },
        // Korean (TV menu TRANSLATE: Korean reader): PP-OCRv5's Korean recogniser as ONNX (Hugging Face,
        // a fixed version) and its character list from PaddleOCR's own repository.
        { L"ocr_rec_ko.onnx", L"https://huggingface.co/monkt/paddleocr-onnx/resolve/7b02d0a30a07ba2b92ad1ff5a8941ae2c633de65/languages/korean/rec.onnx", 13401252,
          "322f140154c820fcb83c3d24cfe42c9ec70dd1a1834163306a7338136e4f1eaa", 1 },
        { L"ocr_dict_ko.txt", L"https://raw.githubusercontent.com/PaddlePaddle/PaddleOCR/release/3.1/ppocr/utils/dict/ppocrv5_korean_dict.txt", 47451,
          "a88071c68c01707489baa79ebe0405b7beb5cca229f4fc94cc3ef992328802d7", 1 },
        // With it, PP-OCRv6's recogniser (PaddlePaddle's own ONNX, a fixed version; its character list
        // is in its inference.yml): reads game menus better than v5's.
        { L"ocr_rec_v6.onnx", L"https://huggingface.co/PaddlePaddle/PP-OCRv6_small_rec_onnx/resolve/b8f84f0b80c529de40b4fbb3544b84fa7233a513/inference.onnx", 21159378,
          "5435fd747c9e0efe15a96d0b378d5bd157e9492ed8fd80edf08f30d02fa24634", 1 },
        { L"ocr_dict_v6.yml", L"https://huggingface.co/PaddlePaddle/PP-OCRv6_small_rec_onnx/resolve/b8f84f0b80c529de40b4fbb3544b84fa7233a513/inference.yml", 150579,
          "ab078671bb49f06228eadccd34f1bb501e157f7a047095ffb943ba81512c77d1", 1 },
        // The offline translator (TV menu TRANSLATE: Offline translator): Opus-MT Japanese and Korean to
        // English (Helsinki-NLP, Apache 2.0), as quantised ONNX (Xenova), fixed versions on Hugging Face.
        { L"mt_ja\\encoder.onnx", L"https://huggingface.co/Xenova/opus-mt-ja-en/resolve/1a906cfaaf7c8f4193f67f5885c082aa6dbd9d16/onnx/encoder_model_quantized.onnx", 50705822,
          "345262b16bcdda1468b0f3380c112b7ce79f731176b4b1d21f6edd5b2ae0d25c", 2 },
        { L"mt_ja\\decoder.onnx", L"https://huggingface.co/Xenova/opus-mt-ja-en/resolve/1a906cfaaf7c8f4193f67f5885c082aa6dbd9d16/onnx/decoder_model_quantized.onnx", 57631042,
          "ec639efdbb8dd9a5c458ab3aeeaee34402b21200eb9c24a95a32a16f0bb22d66", 2 },
        { L"mt_ja\\decoder_past.onnx", L"https://huggingface.co/Xenova/opus-mt-ja-en/resolve/1a906cfaaf7c8f4193f67f5885c082aa6dbd9d16/onnx/decoder_with_past_model_quantized.onnx", 54359578,
          "f03825137d2888d654777c9011ff043fe8cd213539c62d054054ae8c7fcee70c", 2 },
        { L"mt_ja\\source.spm", L"https://huggingface.co/Xenova/opus-mt-ja-en/resolve/1a906cfaaf7c8f4193f67f5885c082aa6dbd9d16/source.spm", 781853,
          "d0b5c3b10b5959f056ff2c86e2f2356129242ff1fc72d3a4a34d6a8c0eee4e57", 2 },
        { L"mt_ja\\vocab.json", L"https://huggingface.co/Xenova/opus-mt-ja-en/resolve/1a906cfaaf7c8f4193f67f5885c082aa6dbd9d16/vocab.json", 1622775,
          "a1667b43d021e09c76f385101bd473f20b5691a12cdca7dda43e4a8daff20021", 2 },
        { L"mt_ko\\encoder.onnx", L"https://huggingface.co/Xenova/opus-mt-ko-en/resolve/d9fa1ac6008242100fecb4fff9b0a5917a1be81f/onnx/encoder_model_quantized.onnx", 52899741,
          "210e1d2cb5b457cdeeffe288099cc9d1df9f13c35dc3d39fde4ba252af877380", 2 },
        { L"mt_ko\\decoder.onnx", L"https://huggingface.co/Xenova/opus-mt-ko-en/resolve/d9fa1ac6008242100fecb4fff9b0a5917a1be81f/onnx/decoder_model_quantized.onnx", 59842101,
          "0c961ea33a62ea84e73c9ec94c0737e65d06b5f73a7d0398b018fbbb7262d929", 2 },
        { L"mt_ko\\decoder_past.onnx", L"https://huggingface.co/Xenova/opus-mt-ko-en/resolve/d9fa1ac6008242100fecb4fff9b0a5917a1be81f/onnx/decoder_with_past_model_quantized.onnx", 56570637,
          "196bd1705ae0eac256f1a9ab8c82c243decdad124c5ace67fe073d9e0fc6956e", 2 },
        { L"mt_ko\\source.spm", L"https://huggingface.co/Xenova/opus-mt-ko-en/resolve/d9fa1ac6008242100fecb4fff9b0a5917a1be81f/source.spm", 841805,
          "c9496f7c2be9aecb84c751ae9f35a875915dde8e3892f652a5c76811ab2a0f49", 2 },
        { L"mt_ko\\vocab.json", L"https://huggingface.co/Xenova/opus-mt-ko-en/resolve/d9fa1ac6008242100fecb4fff9b0a5917a1be81f/vocab.json", 1849870,
          "97197044d4803c664a37f8ca2ced9c3405b8a3df6b262a12da22d990b0d756cd", 2 },
    };
    constexpr int kTrFileCount = (int)(sizeof(kTrFiles) / sizeof(kTrFiles[0]));

    bool TrFileThere(const TrFile& f)
    {
        const std::wstring dir = LiveTranslate::ModelsDir();
        return FileExists(dir + L"\\" + f.name);
    }

    // The TV menu's and tray's status line: downloading, or the translator's own status.
    std::wstring TranslationStatus()
    {
        if (g.trSetupStep >= 0)
        {
            wchar_t b[64];
            int total = 0, done = 0;
            for (int i = 0; i < kTrFileCount; ++i)
                if (g.trWant & (1 << kTrFiles[i].group)) { ++total; if (i < g.trSetupStep) ++done; }
            swprintf_s(b, L"DOWNLOADING %d/%d %d%%", done + 1, total, g.trDownload.Percent());
            return b;
        }
        return g.live.Status(g.cfg);
    }

    // The next file still missing (or done).
    void TrSetupNext()
    {
        const std::wstring dir = LiveTranslate::ModelsDir();
        CreateDirectoryW((ExeDir() + L"\\models").c_str(), nullptr);
        CreateDirectoryW(dir.c_str(), nullptr);
        CreateDirectoryW((dir + L"\\mt_ja").c_str(), nullptr);
        CreateDirectoryW((dir + L"\\mt_ko").c_str(), nullptr);
        for (int i = std::max(0, g.trSetupStep); i < kTrFileCount; ++i)
        {
            const TrFile& f = kTrFiles[i];
            if (TrFileThere(f)) continue;
            if (!(g.trWant & (1 << f.group))) continue;   // (only the parts asked for)
            std::string sha = f.sha;
            unsigned long long size = f.size;
            g.trSetupStep = i;
            if (!g.trDownload.Start(dir + L"\\" + f.name, { f.url }, size, sha, g.hwnd, WM_TR_SETUP))
            {
                g.trSetupStep = -1;
                Notify(L"Couldn't start the download.", true);
            }
            return;
        }
        g.trSetupStep = -1;
        Log("Screen reader: downloaded");
        g.live.ReloadReader();
        const int want = g.trWant;
        g.trWant = 1;
        if (want & 4) Notify(L"The offline translator is ready: set Translator to OFFLINE, or leave it on Google and it steps in while Google is limiting requests.");
        else Notify(LiveTranslate::KoreanInstalled() ? L"The screen reader is ready, Korean included. Turn on live translation: Ctrl+Alt+L."
                                                     : L"The screen reader is ready. Turn on live translation: Ctrl+Alt+L.");
        g.tv.Redraw();
    }

    void OfferTranslatorDownload()
    {
        if (g.trSetupStep >= 0) { Notify(L"Already downloading (the TV menu's TRANSLATE page shows progress)."); return; }
        const int ans = MessageBoxW(g.hwnd,
            L"Download the screen reader for live translation? About 31 MB, once:\n\n"
            L"  - PaddleOCR's Japanese text reader (runs on this PC) from GitHub\n\n"
            L"Each file is checked (SHA-256) and only used if it matches. Google Translate then does the translating.",
            L"StereoForge - screen reader", MB_YESNO | MB_ICONQUESTION | MB_TOPMOST);
        if (ans != IDYES) return;
        g.trWant = 1;
        g.trSetupStep = 0;
        Log("Screen reader: downloading");
        Notify(L"Downloading the screen reader... (TV menu, TRANSLATE: Status shows progress)");
        TrSetupNext();
    }

    // The Korean reader (TV menu, TRANSLATE): PP-OCRv5's Korean recogniser, about 13 MB. Once it's
    // there, the reader switches to Korean by itself when a game's screen is in Korean.
    void OfferKoreanDownload()
    {
        if (LiveTranslate::KoreanInstalled()) { Notify(L"The reader upgrade is ready: the newer Japanese reader, and Korean games read as Korean by themselves."); return; }
        if (g.trSetupStep >= 0) { Notify(L"Already downloading (the TV menu's TRANSLATE page shows progress)."); return; }
        const int ans = MessageBoxW(g.hwnd,
            L"Download the screen reader upgrade for live translation? About 35 MB, once:\n\n"
            L"  - PaddleOCR's PP-OCRv6 text reader (reads Japanese game menus better), from Hugging Face\n"
            L"  - PaddleOCR's PP-OCRv5 Korean text reader, from Hugging Face, and its character list from GitHub\n\n"
            L"All run on this PC. Each file is checked (SHA-256) and only used if it matches. With it, Korean games are read as Korean by themselves.",
            L"StereoForge - screen reader upgrade", MB_YESNO | MB_ICONQUESTION | MB_TOPMOST);
        if (ans != IDYES) return;
        g.trWant = 1 | 2;
        g.trSetupStep = 0;
        Log("Screen reader: downloading the Korean reader");
        Notify(L"Downloading the Korean reader... (TV menu, TRANSLATE: Status shows progress)");
        TrSetupNext();
    }

    // The offline translator (TV menu, TRANSLATE): Opus-MT, Japanese and Korean into English, about 340 MB.
    void OfferOfflineTranslatorDownload()
    {
        if (OfflineTranslatorInstalled()) { Notify(L"The offline translator is ready. Translator: OFFLINE uses it always; on Google, it steps in while Google is limiting requests."); return; }
        if (g.trSetupStep >= 0) { Notify(L"Already downloading (the TV menu's TRANSLATE page shows progress)."); return; }
        const int ans = MessageBoxW(g.hwnd,
            L"Download the offline translator? About 340 MB, once:\n\n"
            L"  - Opus-MT Japanese to English and Korean to English (Helsinki-NLP, Apache 2.0), from Hugging Face\n\n"
            L"It runs on this PC: no limits, nothing sent anywhere. Its English is simpler than Google's, fine for menus.\n"
            L"Each file is checked (SHA-256) and only used if it matches.",
            L"StereoForge - offline translator", MB_YESNO | MB_ICONQUESTION | MB_TOPMOST);
        if (ans != IDYES) return;
        g.trWant = 4;
        g.trSetupStep = 0;
        Log("Offline translator: downloading");
        Notify(L"Downloading the offline translator... (TV menu, TRANSLATE: Status shows progress)");
        TrSetupNext();
    }

    // A file arrived: on to the next one.
    void TrSetupDone(bool ok)
    {
        if (g.trSetupStep < 0) return;
        const TrFile& f = kTrFiles[g.trSetupStep];
        if (!ok)
        {
            Log("Screen reader download: %s failed: %s", Narrow(f.name).c_str(), g.trDownload.Error().c_str());
            Notify(L"The download of " + std::wstring(f.name) + L" failed (" + Widen(g.trDownload.Error()) +
                   L"). Press Enter on Status again to carry on where it stopped.", true);
            g.trSetupStep = -1;
            return;
        }
        ++g.trSetupStep;
        TrSetupNext();
    }

    // Live translation on/off (Ctrl+Alt+L, tray, TV menu). The same for every game.
    void ToggleTranslate()
    {
        g.cfg.trEnabled = !g.cfg.trEnabled;
        g.base.trEnabled = g.cfg.trEnabled;
        SaveSettings();
        Tones(g.cfg.trEnabled ? 2 : 1);
        if (!g.cfg.trEnabled) g.live.Stop(g.caption, false);   // (the translator stays loaded a few minutes)
        Log("Live translation %s", g.cfg.trEnabled ? "on" : "off");
        if (g.cfg.trEnabled)
        {
            const std::wstring st = TranslationStatus();
            if (st == L"NOT INSTALLED")
                OfferTranslatorDownload();
            else if (st.find(L"DOWNLOADING") == 0)
                Notify(L"The offline translator is still downloading (TV menu, TRANSLATE: Status shows progress).");
            else if (st.find(L"READER") != std::wstring::npos && g.cfg.trReader == 1)
                Notify(L"Windows' text recognition for that language isn't installed yet: in the TV menu's TRANSLATE page, "
                       L"press Enter on Status to install it (free, from Windows; it asks for permission).");
            else if (g.cfg.trEngine != 1 && !g.base.trOnlineTold)
            {
                // Once: what leaves this PC. The screen is read here; only the text it finds is sent.
                g.cfg.trOnlineTold = g.base.trOnlineTold = true;
                SaveSettings();
                MessageBoxW(g.hwnd, g.cfg.trEngine == 3
                    ? L"Live translation reads the screen on this PC. The text it finds there (never the picture) is sent to "
                      L"Microsoft Translator to be translated.\n\nFor nothing to leave this PC, choose Translator: OFFLINE on the "
                      L"TV menu's TRANSLATE page (a one-time download)."
                    : L"Live translation reads the screen on this PC. The text it finds there (never the picture) is sent to "
                      L"Google Translate to be translated.\n\nFor nothing to leave this PC, choose Translator: OFFLINE on the "
                      L"TV menu's TRANSLATE page (a one-time download).",
                    L"StereoForge - live translation", MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
            }
            else
                Notify(std::wstring(L"Live translation on, with ") + (g.cfg.trEngine == 1 ? L"the offline translator" : g.cfg.trEngine == 3 ? L"Microsoft Translator" : L"Google Translate") +
                       L", shown over the game (Ctrl+Alt+L to stop).");
        }
    }

    // Translate just an area (Ctrl+Alt+R): a dim cover over the game, drag a box round the text
    // (Esc or a right-click cancels). Again: back to the whole screen.
    struct AreaPick { HWND wnd = nullptr; RECT area{}; POINT a{}, b{}; bool drag = false; } g_pick;

    LRESULT CALLBACK AreaPickProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
    {
        switch (msg)
        {
        case WM_LBUTTONDOWN:
            g_pick.drag = true;
            g_pick.a = g_pick.b = POINT{ (short)LOWORD(lp), (short)HIWORD(lp) };
            SetCapture(h);
            InvalidateRect(h, nullptr, TRUE);
            return 0;
        case WM_MOUSEMOVE:
            if (g_pick.drag) { g_pick.b = POINT{ (short)LOWORD(lp), (short)HIWORD(lp) }; InvalidateRect(h, nullptr, TRUE); }
            return 0;
        case WM_LBUTTONUP:
        {
            if (!g_pick.drag) return 0;
            g_pick.drag = false;
            ReleaseCapture();
            const float w = (float)(g_pick.area.right - g_pick.area.left), hh = (float)(g_pick.area.bottom - g_pick.area.top);
            const int dx = std::abs(g_pick.b.x - g_pick.a.x), dy = std::abs(g_pick.b.y - g_pick.a.y);
            DestroyWindow(h);
            g_pick.wnd = nullptr;
            if (dx < 20 || dy < 12 || w < 1 || hh < 1) { Notify(L"That box was too small; nothing changed."); return 0; }
            {
                // Kept (for this game, if it has its own settings): it's read only there from now on.
                const float x0 = std::clamp(std::min(g_pick.a.x, g_pick.b.x) / w, 0.0f, 1.0f), x1 = std::clamp(std::max(g_pick.a.x, g_pick.b.x) / w, 0.0f, 1.0f);
                const float y0 = std::clamp(std::min(g_pick.a.y, g_pick.b.y) / hh, 0.0f, 1.0f), y1 = std::clamp(std::max(g_pick.a.y, g_pick.b.y) / hh, 0.0f, 1.0f);
                g.cfg.trRegion = Config::RectText({ Config::Rect{ x0, y0, x1 - x0, y1 - y0 } });
                SaveSettings();
            }
            if (!g.cfg.trEnabled) ToggleTranslate();
            Log("Translate area: %d,%d - %d,%d", (int)g_pick.a.x, (int)g_pick.a.y, (int)g_pick.b.x, (int)g_pick.b.y);
            Notify(std::wstring(L"Translating just that area") + (g.profile.empty() ? L"" : L" (kept for this game)") +
                   L". Ctrl+Alt+R again goes back to the whole screen.");
            return 0;
        }
        case WM_RBUTTONDOWN:
            DestroyWindow(h);
            g_pick.wnd = nullptr;
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) { DestroyWindow(h); g_pick.wnd = nullptr; }
            return 0;
        case WM_PAINT:
        {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h, &ps);
            RECT rc;
            GetClientRect(h, &rc);
            FillRect(dc, &rc, (HBRUSH)GetStockObject(BLACK_BRUSH));
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(255, 255, 255));
            HFONT f = CreateFontW(-(int)(rc.bottom / 36), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI");
            HGDIOBJ of = SelectObject(dc, f);
            RECT tr = rc;
            tr.top = rc.bottom / 20;
            DrawTextW(dc, L"Drag a box round the text to translate   \u00b7   Esc or right-click cancels", -1, &tr, DT_CENTER | DT_TOP | DT_SINGLELINE);
            SelectObject(dc, of);
            DeleteObject(f);
            if (g_pick.drag)
            {
                HPEN pen = CreatePen(PS_SOLID, std::max(2, (int)(rc.bottom / 400)), RGB(255, 210, 110));
                HGDIOBJ op = SelectObject(dc, pen);
                HGDIOBJ ob = SelectObject(dc, GetStockObject(WHITE_BRUSH));
                Rectangle(dc, std::min(g_pick.a.x, g_pick.b.x), std::min(g_pick.a.y, g_pick.b.y), std::max(g_pick.a.x, g_pick.b.x), std::max(g_pick.a.y, g_pick.b.y));
                SelectObject(dc, ob);
                SelectObject(dc, op);
                DeleteObject(pen);
            }
            EndPaint(h, &ps);
            return 0;
        }
        case WM_SETCURSOR:
            SetCursor(LoadCursorW(nullptr, IDC_CROSS));
            return TRUE;
        }
        return DefWindowProcW(h, msg, wp, lp);
    }

    void TranslateArea()
    {
        if (g.live.HasRegion())
        {
            g.cfg.trRegion.clear();
            SaveSettings();
            Notify(L"Translating the whole screen again.");
            return;
        }
        if (g_pick.wnd) return;
        if (!g.active || !g.target || !ClientScreenRect(g.target, g_pick.area))
        {
            Notify(L"Start 3D (or 2D) on the game first, then pick the area to translate.");
            return;
        }
        static bool registered = false;
        if (!registered)
        {
            WNDCLASSEXW wc{};
            wc.cbSize = sizeof(wc);
            wc.lpfnWndProc = AreaPickProc;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.hCursor = LoadCursorW(nullptr, IDC_CROSS);
            wc.lpszClassName = L"StereoForgeAreaPick";
            RegisterClassExW(&wc);
            registered = true;
        }
        const RECT& a = g_pick.area;
        g_pick.drag = false;
        // (The white box shows through clear-ish: the whole cover is see-through, the box less so.)
        g_pick.wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"StereoForgeAreaPick", L"StereoForge: pick an area",
                                     WS_POPUP, a.left, a.top, a.right - a.left, a.bottom - a.top, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!g_pick.wnd) return;
        SetLayeredWindowAttributes(g_pick.wnd, 0, 110, LWA_ALPHA);
        ShowWindow(g_pick.wnd, SW_SHOW);
        SetForegroundWindow(g_pick.wnd);
        SetFocus(g_pick.wnd);
    }

    // Learning mode (Ctrl+Alt+J): furigana over the kanji and romaji with each translation.
    void ToggleLearn()
    {
        if (!JapaneseStudy::Installed())
        {
            Notify(L"Learning mode's files (the word splitter and dictionary) aren't in models\\translate\\study.", true);
            return;
        }
        g.cfg.trLearn = g.base.trLearn = !g.cfg.trLearn;
        SaveSettings();
        Tones(g.cfg.trLearn ? 2 : 1);
        Log("Learning mode %s", g.cfg.trLearn ? "on" : "off");
        Notify(g.cfg.trLearn ? L"Learning mode on: furigana and romaji with each translation. Ctrl+Alt+K: the words on screen, one by one."
                             : L"Learning mode off.");
        g.tv.Redraw();
    }

    // Karaoke lyrics on/off: live translation set up for sing-along videos (the lower part of the
    // picture, learning mode's furigana and romaji, the bar at the top so it doesn't cover the lyrics).
    // Off puts the translation settings back as they were.
    // Live translation's settings for karaoke: the lower part of the picture (where lyrics are),
    // each line's translation under it, learning mode on. Japanese songs: furigana on the lyrics,
    // romaji and English. English songs: each line in Japanese with its readings and romaji.
    void KaraokeLanguage()
    {
        g.cfg.trArea = 1;
        g.cfg.trCaption = 0;
        g.cfg.trLearn = g.cfg.karLearn && JapaneseStudy::Installed();
        g.cfg.trSource = g.cfg.karLang == 1 ? 1 : 0;
        g.cfg.trTarget = g.cfg.karLang == 1 ? 1 : 0;
    }

    void ToggleKaraoke()
    {
        if (!g.karaoke)
        {
            g.karPrevArea = g.cfg.trArea; g.karPrevCaption = g.cfg.trCaption; g.karPrevLearn = g.cfg.trLearn;
            g.karPrevSource = g.cfg.trSource; g.karPrevTarget = g.cfg.trTarget; g.karPrevEnabled = g.cfg.trEnabled;
            g.karaoke = true;
            g.karOnline = g.cfg.karSource == 1;
            if (g.karOnline)
            {
                // Timed lyrics from LRCLIB for the song Windows' media controls say is playing; live
                // translation of the screen pauses meanwhile (they'd share the caption).
                if (g.cfg.trEnabled) { g.live.Stop(g.caption, false); g.cfg.trEnabled = false; }
                g.karTurnedTrOn = false;
                g.karShown.clear();
                g.lyrics.Start(&g.live.Study(), g.cfg.karLang, g.cfg.karLearn, g.cfg.karTranslate);
                SetTimer(g.hwnd, kLyricsTimer, 100, nullptr);
                Log("Karaoke lyrics on (LRCLIB)");
                Notify(L"Karaoke lyrics on: timed lyrics from LRCLIB (lrclib.net) for the song playing. "
                       L"If they're early or late, change Lyrics timing on the KARAOKE page.");
            }
            else
            {
                KaraokeLanguage();
                g.karTurnedTrOn = !g.cfg.trEnabled;
                if (g.karTurnedTrOn) ToggleTranslate();
                else g.live.Stop(g.caption, false);   // (read the screen again with the new settings)
                Log("Karaoke lyrics on (from the screen)");
                Notify(g.cfg.karLang == 1
                    ? (g.cfg.trLearn ? L"Karaoke lyrics on (English songs): each line of the video's lyrics in Japanese, with readings and romaji. Mic: TV menu, KARAOKE page."
                                     : L"Karaoke lyrics on (English songs): each line of the video's lyrics in Japanese. Mic: TV menu, KARAOKE page.")
                    : (g.cfg.trLearn ? L"Karaoke lyrics on (Japanese songs): furigana on the video's own lyrics, with romaji and English. Mic: TV menu, KARAOKE page."
                                     : L"Karaoke lyrics on (Japanese songs): English under each line of the lyrics. Mic: TV menu, KARAOKE page."));
            }
        }
        else
        {
            g.karaoke = false;
            if (g.karOnline)
            {
                KillTimer(g.hwnd, kLyricsTimer);
                g.lyrics.Stop();
                g.caption.Hide();
                g.karShown.clear();
                g.karOnline = false;
                g.cfg.trEnabled = g.karPrevEnabled;
            }
            else
            {
                g.cfg.trArea = g.karPrevArea; g.cfg.trCaption = g.karPrevCaption; g.cfg.trLearn = g.karPrevLearn;
                g.cfg.trSource = g.karPrevSource; g.cfg.trTarget = g.karPrevTarget;
                if (g.karTurnedTrOn && g.cfg.trEnabled) ToggleTranslate();
                else g.live.Stop(g.caption, false);
                g.karTurnedTrOn = false;
            }
            Tones(1);
            Log("Karaoke lyrics off");
        }
        g.tv.Redraw();
    }

    // Karaoke lyrics from LRCLIB: the line being sung (with its translation and romaji when
    // wanted, and the next line) in the caption bar at the bottom.
    void KaraokeLyricsTick()
    {
        if (!g.karaoke || !g.karOnline) return;
        // No lyrics for this song anywhere: say once where your own can go.
        {
            static std::wstring toldFor;
            const std::wstring st = g.lyrics.Status(), song = g.lyrics.Song();
            if (st == L"NOT FOUND" && !song.empty() && song != toldFor)
            {
                toldFor = song;
                Notify(L"No timed lyrics found for " + song + L". Your own .lrc file can go in " + ExeDir() +
                       L"\\lyrics, named \"Artist - Song.lrc\" (or with [ar:] and [ti:] lines inside).");
            }
        }
        std::wstring line, tr, ro, next;
        std::wstring text;
        if (g.lyrics.Now(g.karOffset, line, tr, ro, next))
        {
            if (!line.empty()) text = line;
            if (!tr.empty()) text += (text.empty() ? L"" : L"\n") + tr;
            if (!ro.empty() && g.cfg.karLearn) text += (text.empty() ? L"" : L"\n") + ro;
            if (!next.empty()) text += (text.empty() ? L"" : L"\n") + std::wstring(L"\u25b8 ") + next;
        }
        if (text == g.karShown) return;
        g.karShown = text;
        if (text.empty()) { g.caption.Hide(); return; }
        g.caption.Show(text, L"LRCLIB", g.cfg.tvSkin, 1, KaraokeWindow(), false);
    }

    void ToggleMic()
    {
        if (g.mic.Running())
        {
            g.mic.Stop();
            Tones(1);
            g.tv.Redraw();
            return;
        }
        g.mic.SetVolume(g.cfg.karMicVolume);
        g.mic.SetEcho(g.cfg.karEcho);
        std::string err;
        if (!g.mic.Start(err))
        {
            Notify(L"The mic didn't start: " + Widen(err) + L".", true);
            return;
        }
        Tones(2);
        Notify(L"Mic on, through your speakers or headphones. With speakers, keep the mic away from them "
               L"(or turn Mic volume down) if it squeals.");
        g.tv.Redraw();
    }

    // The window playing the song: the target window while 3D is on, otherwise the last other
    // program in front (the TV menu and StereoForge's own windows don't count).
    HWND KaraokeWindow()
    {
        if (g.active && g.target && IsWindow(g.target)) return g.target;
        return g.karWnd && IsWindow(g.karWnd) ? g.karWnd : nullptr;
    }

    float MusicVolume()
    {
        DWORD pid = 0;
        if (HWND w = KaraokeWindow()) GetWindowThreadProcessId(w, &pid);
        return Audio::AppVolume(pid);
    }

    void SetMusicVolume(float v)
    {
        DWORD pid = 0;
        if (HWND w = KaraokeWindow()) GetWindowThreadProcessId(w, &pid);
        Audio::SetAppVolume(pid, v);
    }

    std::wstring KaraokeSongsPath() { return ExeDir() + L"\\karaoke_songs.txt"; }

    void LoadKaraokeSongs()
    {
        if (g.karSongsLoaded) return;
        g.karSongsLoaded = true;
        FILE* f = _wfopen(KaraokeSongsPath().c_str(), L"rb");
        if (!f) return;
        char line[2048];
        while (fgets(line, sizeof(line), f))
        {
            std::string l(line);
            while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
            const size_t t1 = l.find('\t'), t2 = t1 == std::string::npos ? t1 : l.find('\t', t1 + 1),
                         t3 = t2 == std::string::npos ? t2 : l.find('\t', t2 + 1), t4 = t3 == std::string::npos ? t3 : l.find('\t', t3 + 1);
            if (t3 == std::string::npos) continue;
            g.karSongs[Widen(l.substr(0, t1))] = { (float)atof(l.substr(t1 + 1).c_str()), (float)atof(l.substr(t2 + 1).c_str()),
                                                   (float)atof(l.substr(t3 + 1).c_str()), t4 == std::string::npos ? 0.0f : (float)atof(l.substr(t4 + 1).c_str()) };
        }
        fclose(f);
    }

    void SaveKaraokeSongs()
    {
        FILE* f = _wfopen(KaraokeSongsPath().c_str(), L"wb");
        if (!f) return;
        for (const auto& kv : g.karSongs)
            fprintf(f, "%s\t%.2f\t%d\t%.2f\t%.2f\n", Narrow(kv.first).c_str(), kv.second[0], (int)kv.second[1], kv.second[2], kv.second[3]);
        fclose(f);
    }

    // A song's name from its window title: "Song - YouTube - Google Chrome" is "Song" (and a
    // "(3) " count of new notifications at the front goes).
    std::wstring SongFromTitle(std::wstring t)
    {
        if (t.size() > 3 && t[0] == L'(')
        {
            const size_t e = t.find(L") ");
            if (e != std::wstring::npos && e < 6) t = t.substr(e + 2);
        }
        for (const wchar_t* tail : { L" - YouTube", L" \u2014 YouTube", L" - Google Chrome", L" - Microsoft\u200b Edge", L" - Microsoft Edge",
                                     L" \u2014 Mozilla Firefox", L" - Mozilla Firefox", L" - Brave", L" - Opera" })
        {
            const size_t p = t.find(tail);
            if (p != std::wstring::npos && p > 0) t = t.substr(0, p);
        }
        while (!t.empty() && t.back() == L' ') t.pop_back();
        for (wchar_t& c : t) if (c == L'\t') c = L' ';
        return t;
    }

    // This song's mic, echo and music volume, saved when one of them changes (Remember songs on).
    void KaraokeRemember()
    {
        if (!g.cfg.karRemember || g.karSong.empty() || (!g.karaoke && !g.mic.Running())) return;
        LoadKaraokeSongs();
        g.karSongs[g.karSong] = { g.cfg.karMicVolume, (float)g.cfg.karEcho, MusicVolume(), g.karOffset };
        SaveKaraokeSongs();
    }

    // Every second: which window is playing the song and, when the song changes, its remembered settings.
    void KaraokeBeat()
    {
        HWND fg = GetForegroundWindow();
        DWORD pid = 0;
        if (fg) GetWindowThreadProcessId(fg, &pid);
        if (fg && pid != GetCurrentProcessId() && IsWindowVisible(fg) && GetWindowTextLengthW(fg) > 0) g.karWnd = fg;
        if (!g.karaoke && !g.mic.Running()) return;
        std::wstring song;
        if (HWND w = KaraokeWindow())
        {
            wchar_t buf[512] = L"";
            GetWindowTextW(w, buf, 512);
            song = SongFromTitle(buf);
        }
        if (song == g.karSong) return;
        g.karSong = song;
        g.karOffset = 0.0f;   // (a new song: its own lyrics timing, if remembered)
        if (song.empty() || !g.cfg.karRemember) return;
        LoadKaraokeSongs();
        const auto it = g.karSongs.find(song);
        if (it == g.karSongs.end()) return;
        g.cfg.karMicVolume = std::clamp(it->second[0], 0.0f, 1.5f);
        g.cfg.karEcho = std::clamp((int)it->second[1], 0, 3);
        g.mic.SetVolume(g.cfg.karMicVolume);
        g.mic.SetEcho(g.cfg.karEcho);
        if (it->second[2] >= 0) SetMusicVolume(it->second[2]);
        g.karOffset = std::clamp(it->second[3], -30.0f, 30.0f);
        Log("Karaoke: settings for this song back (mic %.2f, echo %d, music %.2f)", it->second[0], (int)it->second[1], it->second[2]);
        g.tv.Redraw();
    }

    // The words on screen, one by one (Ctrl+Alt+K): a TV menu page for each piece of text, each
    // word with its reading, romaji and meaning. Arrows and PgUp/PgDn to look through, Esc to close.
    void ShowWords()
    {
        if (!JapaneseStudy::Installed())
        {
            Notify(L"The word breakdown's files (the word splitter and dictionary) aren't in models\\translate\\study.", true);
            return;
        }
        std::string e;
        if (!g.live.Study().Load(e)) { Notify(Widen("Couldn't load the word splitter: " + e), true); return; }
        const auto pieces = g.live.OnScreen();
        if (pieces.empty()) { Notify(L"No Japanese on screen right now (turn on live translation: Ctrl+Alt+L)."); return; }
        std::vector<TvPage> pages;
        const int count = (int)std::min<size_t>(pieces.size(), 15);
        for (int pi = 0; pi < count; ++pi)
        {
            const std::wstring jp = pieces[pi].first, en = pieces[pi].second;
            const std::vector<StudyWord> words = g.live.Study().Words(jp);
            TvPage page;
            page.jp = jp.size() > 12 ? jp.substr(0, 11) + L"\u2026" : jp;
            page.en = L"WORDS " + std::to_wstring(pi + 1) + L"/" + std::to_wstring(count);
            auto shorten = [](std::wstring t, size_t n) {
                if (t.size() > n) { t.resize(n); const size_t sp = t.find_last_of(L" ,;"); if (sp > n / 2 && sp != std::wstring::npos) t.resize(sp); t += L"\u2026"; }
                return t;
            };
            page.items.push_back({ L"\u25b6 " + shorten(g.live.Study().Romaji(words), 34), [en, shorten] { return shorten(en.empty() ? L"(translating...)" : en, 44); }, nullptr, [](int) {} });
            for (const StudyWord& w : words)
            {
                if (!w.content) continue;
                std::wstring label = w.surface;
                if (!w.reading.empty() && w.reading != w.surface) label += L"\u3010" + w.reading + L"\u3011";
                label += L"  " + w.romaji;
                std::wstring meaning = g.live.Study().Meaning(w);
                const size_t semi = meaning.find(L';');
                if (semi != std::wstring::npos && semi > 8) meaning.resize(semi);   // (the first sense)
                meaning = shorten(meaning, 40);
                page.items.push_back({ label, [meaning] { return meaning.empty() ? std::wstring(L"\u2014") : meaning; }, nullptr, [](int) {} });
                if (page.items.size() >= 14) break;
            }
            pages.push_back(std::move(page));
        }
        g.tv.SetSkin(g.cfg.tvSkin);
        g.tv.SetStyle(g.cfg.tvPosition, g.cfg.tvGlass, g.cfg.tvSounds);
        g.tv.SetLanguage(g.cfg.tvLanguage);
        g.tv.Show(GetModuleHandleW(nullptr), g.active ? g.target : nullptr, std::move(pages), [] {});
        Log("Word breakdown: %d pieces", count);
    }

    // Analogue filter on/off with its last choices (Ctrl+Alt+F), saved with this game's settings.
    void TogglePal()
    {
        g.cfg.analogFilter = !g.cfg.analogFilter;
        SaveSettings();
        Tones(g.cfg.analogFilter ? 2 : 1);
        Log("Analogue filter %s", g.cfg.analogFilter ? "on" : "off");
    }

    void ToggleCollect()
    {
        g.cfg.collectFrames = !g.cfg.collectFrames;
        SaveSettings();
        Tones(g.cfg.collectFrames ? 2 : 1);
        Log("Training frames: collecting %s (one every %.1f s while 3D is on)", g.cfg.collectFrames ? "on" : "off", g.cfg.collectEvery);
        Notify(g.cfg.collectFrames ? L"Collecting training frames while 3D is on (training folder)." : L"Stopped collecting training frames.");
    }

    // Training frames (Tools menu): every collectEvery seconds the game's
    // picture is copied on the GPU, picked up a frame or two later, and saved
    // by a background thread (training\<game>\...jpg, plus _gamedepth.png
    // when the game's own depth is live). Side-by-side input is left out.
    void CollectTrainingFrame()
    {
        static ULONGLONG last = 0;
        std::vector<BYTE> px;
        std::vector<uint16_t> depth;
        UINT w = 0, h = 0, dw = 0, dh = 0;
        bool gameDepth = false;
        if (g.renderer.TakeTrainingCopy(px, w, h, depth, dw, dh, gameDepth))
        {
            std::wstring game = ExeName(g.target);
            if (game.size() > 4 && Lower(game.substr(game.size() - 4)) == L".exe") game.resize(game.size() - 4);
            for (wchar_t& c : game) if (!(iswalnum(c) || c == L' ' || c == L'-' || c == L'_' || c == L'.')) c = L'_';
            if (game.empty()) game = L"other";
            const std::wstring dir = g.dir + L"\\training";
            CreateDirectoryW(dir.c_str(), nullptr);
            Training::Submit(dir + L"\\" + game, std::move(px), w, h, std::move(depth), dw, dh, gameDepth);
        }
        const ULONGLONG now = GetTickCount64();
        if (now - last >= (ULONGLONG)(g.cfg.collectEvery * 1000.0f))
        {
            g.renderer.QueueTrainingCopy();
            last = now;
        }
    }

    // Ctrl+Alt+P: the 3D picture and its depth map as PNGs, in the captures folder.
    void SaveFrameNow()
    {
        const std::wstring dir = g.dir + L"\\captures";
        CreateDirectoryW(dir.c_str(), nullptr);
        SYSTEMTIME t;
        GetLocalTime(&t);
        wchar_t name[64];
        swprintf_s(name, L"\\%04d-%02d-%02d_%02d%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
        std::string err;
        // The TV menu and the translation caption, as they sit on the screen.
        std::vector<ScreenOverlay> over;
        RECT area{};
        if (g.target && ClientScreenRect(g.target, area))
        {
            ScreenOverlay o;
            if (g.caption.Grab(o.px, o.rect, o.alpha)) over.push_back(std::move(o));
            ScreenOverlay m;
            if (g.tv.Grab(m.px, m.rect, m.alpha)) over.push_back(std::move(m));
        }
        if (g.renderer.SaveFrame(dir + name, err, true, over.empty() ? nullptr : &over, area))
        {
            Log("Saved this frame: captures%s_3d.png (and _depth.png%s)", Narrow(name).c_str(), over.empty() ? "" : ", _3d_clean.png without the menu");
            Notify(L"Saved this frame in the captures folder (3D picture and depth map).");
        }
        else Notify(L"Couldn't save the frame: " + Widen(err), true);
    }

    // The 3D test pattern on the Odyssey, without a game: checks the eye
    // tracking, which eye is which, and the depth and pop-out settings.
    void StopTestPattern()
    {
        if (!g.testPattern) return;
        g.testPattern = false;
        g.testScene = false;
        g.sr.Hide();
        g.renderer.ReleaseFrameResources();
        Log("Test pattern off");
    }

    void StartTestPattern()
    {
        if (g.active) Stop3D(nullptr);
        if (!g.sr.Init(g.renderer.Device(), g.renderer.Context()))
        {
            Notify(L"The test pattern needs the built-in 3D output (" + Widen(g.sr.Error()) + L").", true);
            return;
        }
        // On the screen the mouse is on.
        POINT pt{};
        GetCursorPos(&pt);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY), &mi);
        g.testArea = mi.rcMonitor;
        g.testStrength = -1.0f;
        g.testPattern = true;
        Log("Test pattern on");
        Notify(L"3D test pattern: blue square behind the screen, green at it, red in front.\n"
               L"Shut your right eye: you should see L. Ctrl+Alt+T again for a 3D scene through the real 3D engine.");
    }

    // Ctrl+Alt+T: the eye check, then the 3D-path scene, then off.
    void NextTestStage()
    {
        if (!g.testPattern) { StartTestPattern(); return; }
        if (!g.testScene)
        {
            g.testScene = true;
            Log("Test pattern: 3D scene through the real 3D path");
            Notify(L"3D test scene: made-up shapes through StereoForge's real 3D engine, with your settings.\n"
                   L"Watch the edges of the squares, the thin pole and the ball for tearing or smearing. Ctrl+Alt+T again to end.");
            return;
        }
        StopTestPattern();
    }

    void PresentTestPattern()
    {
        const UINT eyeW = (UINT)std::max<LONG>(64, (g.testArea.right - g.testArea.left) / 2);
        const UINT eyeH = (UINT)std::max<LONG>(64, g.testArea.bottom - g.testArea.top);
        if (g.testScene)
        {
            if (!g.renderer.DrawTestScene(eyeW, eyeH, g.cfg)) { StopTestPattern(); return; }
            g.sr.Present(g.testArea, g.renderer.Output(), g.renderer.OutputSrv(), eyeW * 2, eyeH);
            return;
        }
        if (g.testStrength != g.cfg.strength || g.testSwap != g.cfg.swapEyes || !g.renderer.Output())
        {
            if (!g.renderer.DrawTestPattern(eyeW, eyeH, std::max(g.cfg.strength, 0.004f), g.cfg.swapEyes)) { StopTestPattern(); return; }
            g.testStrength = g.cfg.strength;
            g.testSwap = g.cfg.swapEyes;
        }
        g.sr.Present(g.testArea, g.renderer.Output(), g.renderer.OutputSrv(), eyeW * 2, eyeH);
    }

    // Tray menu: a ready-made box kept flat, on or off.
    void ToggleRect(UINT i)
    {
        auto rects = g.cfg.FlatRectList();
        const Config::Rect& want = kRects[i].r;
        auto same = [&](const Config::Rect& r) {
            return std::fabs(r.x - want.x) < 0.002f && std::fabs(r.y - want.y) < 0.002f &&
                   std::fabs(r.w - want.w) < 0.002f && std::fabs(r.h - want.h) < 0.002f; };
        const auto it = std::find_if(rects.begin(), rects.end(), same);
        if (it != rects.end()) rects.erase(it);
        else if (rects.size() < 8) rects.push_back(want);
        g.cfg.flatRects = Config::RectText(rects);
        SaveSettings();
    }

    bool HasRect(UINT i)
    {
        for (const auto& r : g.cfg.FlatRectList())
            if (std::fabs(r.x - kRects[i].r.x) < 0.002f && std::fabs(r.y - kRects[i].r.y) < 0.002f &&
                std::fabs(r.w - kRects[i].r.w) < 0.002f && std::fabs(r.h - kRects[i].r.h) < 0.002f) return true;
        return false;
    }

    // Ctrl+Alt+3: 3D on the window in front; again on the same window: off;
    // on a different window: move the 3D to it.
    // Another window of the game's own program that's a real window of its
    // own (a browser's new or private window): visible, not a tool window or
    // a popup, and big. Those count as a different window, not the game; the
    // rest (DOOM's hidden focus window, menus, dialogs) still count as the game.
    bool SeparateMainWindow(HWND w)
    {
        if (!w || w == g.target || !IsWindowVisible(w) || IsIconic(w)) return false;
        if (GetWindow(w, GW_OWNER)) return false;
        const LONG_PTR ex = GetWindowLongPtrW(w, GWL_EXSTYLE);
        if (ex & WS_EX_TOOLWINDOW) return false;
        RECT r{};
        if (!GetWindowRect(w, &r)) return false;
        return (r.right - r.left) >= 640 && (r.bottom - r.top) >= 360;
    }

    void ToggleFromForeground()
    {
        HWND fg = GetForegroundWindow();
        wchar_t cls[64] = L"";
        if (fg) GetClassNameW(fg, cls, 64);
        const bool staging = wcscmp(cls, L"ForegroundStaging") == 0;   // Windows' stand-in while focus moves
        const bool usable = fg && !staging && fg != g.hwnd && fg != g.anchor && fg != GetDesktopWindow() && fg != GetShellWindow();
        DWORD fgPid = 0, gamePid = 0;
        if (fg) GetWindowThreadProcessId(fg, &fgPid);
        if (g.active) GetWindowThreadProcessId(g.target, &gamePid);
        if (g.active && (!usable || fg == g.target || (fgPid && fgPid == gamePid && !SeparateMainWindow(fg)) || fg == g.sr.Window()))
        {
            g.userStopped = g.target;
            Stop3D(g.cfg.mode2d ? L"2D off" : L"3D off");
            return;
        }
        if (!usable)
        {
            Notify(L"Click on the game or window first, then press Ctrl+Alt+3.");
            return;
        }
        Start3D(fg);
    }

    void ShowMenu()
    {
        HMENU m = CreatePopupMenu();
        AppendMenuW(m, MF_STRING, ID_SLIDERS, L"3D sliders...\tCtrl+Alt+A");
        {
            // Live translation (Japanese to English, offline): on/off, where it reads from, the caption, the download.
            HMENU trM = CreatePopupMenu();
            AppendMenuW(trM, MF_STRING | (g.cfg.trEnabled ? MF_CHECKED : 0), ID_TRANSLATE, L"Live translation on\tCtrl+Alt+L");
            AppendMenuW(trM, MF_SEPARATOR, 0, nullptr);
            HMENU arM = CreatePopupMenu();
            AppendMenuW(arM, MF_STRING | (g.cfg.trArea == 0 ? MF_CHECKED : 0), ID_TR_AREA_FIRST, L"The whole game screen (dialogue, menus, signs)");
            AppendMenuW(arM, MF_STRING | (g.cfg.trArea == 1 ? MF_CHECKED : 0), ID_TR_AREA_FIRST + 1, L"The bottom (dialogue boxes, subtitles)");
            AppendMenuW(trM, MF_POPUP, (UINT_PTR)arM, L"Read from");
            HMENU cpM = CreatePopupMenu();
            AppendMenuW(cpM, MF_STRING | (g.cfg.trCaption == 0 ? MF_CHECKED : 0), ID_TR_CAPTION_FIRST, L"Under each piece of text (where it is on screen)");
            AppendMenuW(cpM, MF_STRING | (g.cfg.trCaption == 1 ? MF_CHECKED : 0), ID_TR_CAPTION_FIRST + 1, L"One bar at the bottom");
            AppendMenuW(cpM, MF_STRING | (g.cfg.trCaption == 2 ? MF_CHECKED : 0), ID_TR_CAPTION_FIRST + 2, L"One bar at the top");
            AppendMenuW(trM, MF_POPUP, (UINT_PTR)cpM, L"Caption");
            HMENU rdM = CreatePopupMenu();
            AppendMenuW(rdM, MF_STRING | (g.cfg.trReader != 1 ? MF_CHECKED : 0), ID_TR_READER_FIRST, L"Offline reader (PaddleOCR, on this PC; best on game fonts)");
            AppendMenuW(rdM, MF_STRING | (g.cfg.trReader == 1 ? MF_CHECKED : 0), ID_TR_READER_FIRST + 1, L"Windows' text recognition");
            AppendMenuW(trM, MF_POPUP, (UINT_PTR)rdM, L"Reads the screen with");
            AppendMenuW(trM, MF_STRING | (g.cfg.trPixel ? MF_CHECKED : 0), ID_TR_PIXEL, L"Smooth pixel fonts before reading (Windows' reader)");
            AppendMenuW(trM, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(trM, MF_STRING | (g.cfg.trLearn ? MF_CHECKED : 0), ID_TR_LEARN, L"Learning mode: furigana and romaji\tCtrl+Alt+J");
            AppendMenuW(trM, MF_STRING, ID_TR_WORDS, L"The words on screen, one by one\tCtrl+Alt+K");
            AppendMenuW(trM, MF_STRING | (g.live.HasRegion() ? MF_CHECKED : 0), ID_TR_AREA,
                        g.live.HasRegion() ? L"Translating a picked area (choose to go back to the whole screen)\tCtrl+Alt+R"
                                           : L"Translate just an area of the screen...\tCtrl+Alt+R");
            AppendMenuW(trM, MF_SEPARATOR, 0, nullptr);
            const std::wstring st = TranslationStatus();
            if (st == L"NOT INSTALLED") AppendMenuW(trM, MF_STRING, ID_TR_PASTE, L"Download the screen reader (about 31 MB, once)...");
            else AppendMenuW(trM, MF_STRING | MF_GRAYED, 0, (L"Status: " + st).c_str());
            AppendMenuW(m, MF_POPUP, (UINT_PTR)trM, g.cfg.trEnabled ? L"Live translation (on)" : L"Live translation");
        }
        AppendMenuW(m, MF_STRING | (g.cfg.mode2d ? MF_CHECKED : 0), ID_2D, L"2D mode (then Start 2D: picture settings and filters, no 3D)\tCtrl+Alt+2");
        {
            // TV menu: open / close, and its skin.
            HMENU tvM = CreatePopupMenu();
            AppendMenuW(tvM, MF_STRING | (g.tv.Visible() ? MF_CHECKED : 0), ID_TV, L"Show TV menu (arrow keys)\tCtrl+Alt+N");
            {
                // Straight to a page of it.
                HMENU atM = CreatePopupMenu();
                const wchar_t* names[] = { L"Picture", L"Analogue filter", L"Sound", L"Translation", L"Karaoke" };
                for (UINT k = 0; k < 5; ++k) AppendMenuW(atM, MF_STRING, ID_TV_PAGE_FIRST + k, names[k]);
                AppendMenuW(tvM, MF_POPUP, (UINT_PTR)atM, L"Open at");
            }
            AppendMenuW(tvM, MF_STRING | (g.karaoke ? MF_CHECKED : 0), ID_KARAOKE_TOGGLE, L"Karaoke");
            AppendMenuW(tvM, MF_SEPARATOR, 0, nullptr);
            HMENU skM = CreatePopupMenu();
            for (int k = 0; k < TvSkinCount(); ++k)
                AppendMenuW(skM, MF_STRING | (g.cfg.tvSkin == k ? MF_CHECKED : 0), ID_TV_SKIN_FIRST + (UINT)k, TvSkinName(k));
            AppendMenuW(tvM, MF_POPUP, (UINT_PTR)skM, L"Skin");
            HMENU lgM = CreatePopupMenu();
            for (int k = 0; k < TvLanguageCount(); ++k)
                AppendMenuW(lgM, MF_STRING | (g.cfg.tvLanguage == k ? MF_CHECKED : 0), ID_TV_LANG_FIRST + (UINT)k,
                            k == 0 ? L"Automatic (Windows' language)" : TvLanguageName(k));
            AppendMenuW(tvM, MF_POPUP, (UINT_PTR)lgM, L"Language");
            AppendMenuW(m, MF_POPUP, (UINT_PTR)tvM, L"TV menu");
        }
        AppendMenuW(m, MF_STRING | (g.stats.Visible() ? MF_CHECKED : 0), ID_STATS, L"Stats window\tCtrl+Alt+I");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        // "3D" or "2D" in the start and stop lines, by the mode (2D mode works through the same start).
        const std::wstring dd = g.cfg.mode2d ? L"2D" : L"3D";
        if (g.active) AppendMenuW(m, MF_STRING, ID_STOP, (L"Stop " + dd + L" on \"" + WindowTitle(g.target).substr(0, 40) + L"\"").c_str());
        else
        {
            g.pick = FindGameWindows();
            if (g.pick.size() > 16) g.pick.resize(16);
            if (g.pick.size() > 1)
            {
                // More than one window could be the game (a launcher, a crash reporter...): you choose.
                HMENU pm = CreatePopupMenu();
                for (size_t i = 0; i < g.pick.size(); ++i)
                {
                    RECT r{};
                    GetClientRect(g.pick[i], &r);
                    const std::wstring t = WindowTitle(g.pick[i]).substr(0, 50) + L"  (" + ExeName(g.pick[i]) + L", " +
                                           std::to_wstring(r.right) + L" x " + std::to_wstring(r.bottom) + L")";
                    AppendMenuW(pm, MF_STRING, ID_PICK_FIRST + (UINT)i, t.c_str());
                }
                AppendMenuW(m, MF_POPUP, (UINT_PTR)pm, (L"Start " + dd + L" on...").c_str());
            }
            else
            AppendMenuW(m, MF_STRING, ID_START, (L"Start " + dd + L" on the game").c_str());
            AppendMenuW(m, MF_STRING, ID_START_DELAYED, (L"Start " + dd + L" on the window I switch to (5 s)").c_str());
        }
        {
            // Mode: its own submenu, near the top, named with the mode now.
            HMENU modes = CreatePopupMenu();
            AppendMenuW(modes, MF_STRING | (g.cfg.mode == 3 ? MF_CHECKED : 0), ID_MODE_AUTO, L"Auto (video for browsers and players, game for the rest)");
            AppendMenuW(modes, MF_STRING | (g.cfg.mode == 1 ? MF_CHECKED : 0), ID_MODE_GAME, L"Game (fastest: the costly extras off)");
            AppendMenuW(modes, MF_STRING | (g.cfg.mode == 2 ? MF_CHECKED : 0), ID_MODE_VIDEO, L"Video (best picture: all the extras on)");
            AppendMenuW(modes, MF_STRING | (g.cfg.mode == 0 ? MF_CHECKED : 0), ID_MODE_CUSTOM, L"Custom (the extras as you set them)");
            const wchar_t* now = g.cfg.mode == 1 ? L"Game" : g.cfg.mode == 2 ? L"Video" : g.cfg.mode == 0 ? L"Custom"
                               : (g.active ? (g_modeVideo ? L"Auto (video now)" : L"Auto (game now)") : L"Auto");
            AppendMenuW(m, MF_POPUP, (UINT_PTR)modes, (std::wstring(L"Mode: ") + now).c_str());
        }
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);

        // Picture extras: the features a mode switches.
        HMENU xM = CreatePopupMenu();
        AppendMenuW(xM, MF_STRING | (g.cfg.steadyEdges ? MF_CHECKED : 0), ID_STEADY,
                    L"Steadier edges (no shimmering outlines)");
        {
            std::wstring label = L"Real-world depth (each scene as deep as it really is)";
            if (g.download.Busy() && g.downloadKey == L"da3metric")
                label += L" (downloading " + std::to_wstring(g.download.Percent()) + L"%)";
            else if (!FileExists(MetricModelPath())) label += L" (download...)";
            AppendMenuW(xM, MF_STRING | (g.cfg.realDepth ? MF_CHECKED : 0), ID_REAL_DEPTH, label.c_str());
        }
        {
            std::wstring label = L"Soft hair edges (people; runs a matting model: costs GPU time)";
            if (g.download.Busy() && g.downloadKey == L"modnet")
                label += L" (downloading " + std::to_wstring(g.download.Percent()) + L"%)";
            else if (!FileExists(MatteModelPath())) label += L" (download...)";
            AppendMenuW(xM, MF_STRING | (g.cfg.softEdges ? MF_CHECKED : 0), ID_SOFT_EDGES, label.c_str());
        }
        AppendMenuW(xM, MF_STRING | (g.cfg.cropPass ? MF_CHECKED : 0), ID_CROP_PASS,
                    L"Sharper close-up depth (runs the depth model again: costs GPU time)");
        AppendMenuW(xM, MF_STRING | (g.cfg.aiGapFill ? MF_CHECKED : 0) | (g.renderer.GapNetReady() ? 0 : MF_GRAYED), ID_AI_GAP,
                    g.renderer.GapNetReady() ? L"AI gap fill (beta): redraws the background beside near objects"
                                             : L"AI gap fill (beta): models\\gapnet.bin missing");
        AppendMenuW(xM, MF_STRING | (g.cfg.autoConvergence ? MF_CHECKED : 0), ID_AUTO_CONV,
                    L"Automatic pop-out (the main subject comes out the same in every shot)");
        AppendMenuW(xM, MF_STRING | (g.cfg.gapFill > 0.0f ? MF_CHECKED : 0), ID_GAP_FILL,
                    L"Fill gaps behind objects (instead of stretching)");
        AppendMenuW(xM, MF_STRING | (g.cfg.motionComp ? MF_CHECKED : 0), ID_MOTION_COMP,
                    L"Depth follows movement (motion compensation)");
        {
            // TV picture mode (the values themselves: TV menu, PICTURE and ADVANCED pages).
            HMENU pmM = CreatePopupMenu();
            const wchar_t* modes[5] = { L"Standard (as it comes)", L"Vivid", L"Cinema", L"Game", L"Custom (set in the TV menu)" };
            for (int k = 0; k < 5; ++k)
                AppendMenuW(pmM, MF_STRING | (g.cfg.picMode == k ? MF_CHECKED : 0) | (k == 4 && g.cfg.picMode != 4 ? MF_GRAYED : 0),
                            ID_PIC_MODE_FIRST + (UINT)k, modes[k]);
            AppendMenuW(xM, MF_POPUP, (UINT_PTR)pmM, L"TV picture mode");
            HMENU lkM = CreatePopupMenu();
            const wchar_t* looks[5] = { L"Clean (as it comes, filter off)", L"Anime", L"Film", L"Game sharp", L"Retro TV (analogue filter, no scanlines)" };
            for (UINT k = 0; k < 5; ++k) AppendMenuW(lkM, MF_STRING, ID_LOOK_FIRST + k, looks[k]);
            AppendMenuW(xM, MF_POPUP, (UINT_PTR)lkM, L"Picture look (picture + filter in one)");
        }
        {
            // Analogue filter: standard, then how the colour travels, scanlines and strength.
            HMENU aM = CreatePopupMenu();
            const bool on = g.cfg.analogFilter;
            AppendMenuW(aM, MF_STRING | (!on ? MF_CHECKED : 0), ID_ANA_STD_FIRST, L"Off\tCtrl+Alt+F");
            const wchar_t* stds[3] = { L"NTSC (480 lines; softer, I and Q colour)", L"PAL (576 lines; colour shared with the line above)",
                                       L"SECAM (576 lines; sharper, colour on alternate lines)" };
            for (int k = 0; k < 3; ++k)
                AppendMenuW(aM, MF_STRING | (on && g.cfg.analogStandard == k ? MF_CHECKED : 0), ID_ANA_STD_FIRST + 1 + k, stds[k]);
            AppendMenuW(aM, MF_SEPARATOR, 0, nullptr);
            HMENU sigM = CreatePopupMenu();
            const wchar_t* sigs[6] = { L"RGB (clean, sharpest)", L"Component (sharp colour)", L"S-Video (softer colour)",
                                       L"Composite (colour bleed, edge ringing)", L"RF aerial (soft, faint ghosting)", L"VHS tape (very soft, smeared colour)" };
            for (int k = 0; k < 6; ++k)
                AppendMenuW(sigM, MF_STRING | (g.cfg.analogSignal == k ? MF_CHECKED : 0), ID_ANA_SIG_FIRST + k, sigs[k]);
            AppendMenuW(aM, MF_POPUP, (UINT_PTR)sigM, L"Colour signal");
            HMENU scM = CreatePopupMenu();
            const wchar_t* scans[4] = { L"None", L"Soft", L"Medium", L"Hard" };
            for (int k = 0; k < 4; ++k)
                AppendMenuW(scM, MF_STRING | (g.cfg.analogScanlines == k ? MF_CHECKED : 0), ID_ANA_SCAN_FIRST + k, scans[k]);
            AppendMenuW(aM, MF_POPUP, (UINT_PTR)scM, L"Scanlines");
            HMENU amM = CreatePopupMenu();
            for (int k = 0; k < 4; ++k)
            {
                const float a = 0.25f * (k + 1);
                AppendMenuW(amM, MF_STRING | (std::fabs(g.cfg.analogAmount - a) < 0.01f ? MF_CHECKED : 0), ID_ANA_AMT_FIRST + k,
                            (std::to_wstring(25 * (k + 1)) + L"%").c_str());
            }
            AppendMenuW(aM, MF_POPUP, (UINT_PTR)amM, L"Strength");
            AppendMenuW(xM, MF_POPUP, (UINT_PTR)aM, on ? L"Analogue filter (on)" : L"Analogue filter");
        }
        AppendMenuW(m, MF_POPUP, (UINT_PTR)xM, L"Picture extras");

        // Depth: the model, how often, presets, flat boxes, the depth view.
        HMENU depthM = CreatePopupMenu();
        HMENU models = CreatePopupMenu();
        const std::wstring cur = g.modelKey;
        for (size_t i = 0; i < sizeof(kModels) / sizeof(kModels[0]); ++i)
        {
            const ModelInfo& mi = kModels[i];
            const bool have = FileExists(ModelPath(mi));
            if (!have && !SourceOf(mi.key)) continue;   // (Sharp: only where you made it)
            const bool downloading = g.download.Busy() && g.downloadKey == mi.key;
            std::wstring text = mi.label;
            if (downloading) text += L"  (downloading " + std::to_wstring(g.download.Percent()) + L"%)";
            else if (!have) text += SourceOf(mi.key) ? L"  (download...)" : L"  (not downloaded)";
            AppendMenuW(models, MF_STRING | (cur == mi.key ? MF_CHECKED : 0) | (downloading ? MF_GRAYED : 0),
                        ID_MODEL_FIRST + (UINT)i, text.c_str());
        }
        AppendMenuW(depthM, MF_POPUP, (UINT_PTR)models, L"Depth model");
        HMENU rates = CreatePopupMenu();
        for (size_t i = 0; i < sizeof(kRates) / sizeof(kRates[0]); ++i)
        {
            const std::wstring text = kRates[i] == 0 ? std::wstring(L"Every frame") : std::to_wstring(kRates[i]) + L" a second";
            AppendMenuW(rates, MF_STRING | (g.cfg.depthMaxRate == kRates[i] ? MF_CHECKED : 0), ID_RATE_FIRST + (UINT)i, text.c_str());
        }
        AppendMenuW(depthM, MF_POPUP, (UINT_PTR)rates, L"Depth updates");
        HMENU presets = CreatePopupMenu();
        AppendMenuW(presets, MF_STRING, ID_PRESET_FIRST + kQuality, L"Quality (finest 3D, most GPU)");
        AppendMenuW(presets, MF_STRING, ID_PRESET_FIRST + kBalanced, L"Balanced");
        AppendMenuW(presets, MF_STRING, ID_PRESET_FIRST + kPerformance, L"Performance (most frame rate for the game)");
        AppendMenuW(presets, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(presets, MF_STRING, ID_PRESET_FIRST + kCleanerEye, L"Cleaner other eye (keeps the model)");
        AppendMenuW(depthM, MF_POPUP, (UINT_PTR)presets, L"Quality / speed preset");
        HMENU boxes = CreatePopupMenu();
        for (UINT i = 0; i < kRectCount; ++i)
            AppendMenuW(boxes, MF_STRING | (HasRect(i) ? MF_CHECKED : 0), ID_RECT_FIRST + i, kRects[i].name);
        AppendMenuW(boxes, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(boxes, MF_STRING | MF_GRAYED, 0, L"Your own boxes: flat_rects in the settings file");
        AppendMenuW(boxes, MF_STRING | MF_GRAYED, 0, L"The depth view (Ctrl+Alt+D) shows them in blue");
        AppendMenuW(depthM, MF_POPUP, (UINT_PTR)boxes, L"Keep HUD boxes flat");
        AppendMenuW(depthM, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(depthM, MF_STRING | (g.showDepth ? MF_CHECKED : 0), ID_SHOW_DEPTH, L"Show depth map\tCtrl+Alt+D");
        AppendMenuW(m, MF_POPUP, (UINT_PTR)depthM, L"Depth");

        // Eyes
        HMENU eyesM = CreatePopupMenu();
        AppendMenuW(eyesM, MF_STRING | (g.cfg.swapEyes ? MF_CHECKED : 0), ID_SWAP, L"Swap eyes\tCtrl+Alt+S");
        AppendMenuW(eyesM, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(eyesM, MF_STRING | MF_GRAYED, 0, L"Dominant eye:");
        AppendMenuW(eyesM, MF_STRING | (g.cfg.dominantEye == 0 ? MF_CHECKED : 0), ID_DOM_FIRST + 0, L"None: both eyes share the 3D");
        AppendMenuW(eyesM, MF_STRING | (g.cfg.dominantEye == 1 ? MF_CHECKED : 0), ID_DOM_FIRST + 1, L"Left: left eye stays closest to the original");
        AppendMenuW(eyesM, MF_STRING | (g.cfg.dominantEye == 2 ? MF_CHECKED : 0), ID_DOM_FIRST + 2, L"Right: right eye stays closest to the original");
        AppendMenuW(eyesM, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(eyesM, MF_STRING | (g.renderer.PreviewShifted() ? MF_CHECKED : 0), ID_PREVIEW_SHIFTED,
                    L"Show only the shifted eye (flat, for tuning)");
        AppendMenuW(m, MF_POPUP, (UINT_PTR)eyesM, L"Eyes");

        // Output: where the 3D goes, and side-by-side input.
        HMENU outM = CreatePopupMenu();
        const bool wantDirect = g.cfg.output == L"direct";
        AppendMenuW(outM, MF_STRING | (wantDirect ? MF_CHECKED : 0), ID_OUT_DIRECT, L"Built-in (no Stereo Loom needed)");
        AppendMenuW(outM, MF_STRING | (wantDirect ? 0 : MF_CHECKED), ID_OUT_LOOM, L"Stereo Loom");
        AppendMenuW(outM, MF_SEPARATOR, 0, nullptr);
        const wchar_t* lat[3] = { L"Eye tracking: snappiest (1 refresh ahead)", L"Eye tracking: Leia's usual (2 ahead)",
                                  L"Eye tracking: smoothest (3 ahead)" };
        for (int i = 1; i <= 3; ++i)
            AppendMenuW(outM, MF_STRING | (g.cfg.srLatency == i ? MF_CHECKED : 0) | (wantDirect ? 0 : MF_GRAYED),
                        ID_LATENCY_FIRST + i, lat[i - 1]);
        
        AppendMenuW(outM, MF_SEPARATOR, 0, nullptr);
        if (g.active)
            AppendMenuW(outM, MF_STRING | (g.sbs ? MF_CHECKED : 0), ID_SBS, L"This window shows side-by-side 3D (game or video)");
        else
            AppendMenuW(outM, MF_STRING | (g.sbsNext ? MF_CHECKED : 0), ID_SBS, L"The next window I start is side-by-side 3D (game or video)");
        AppendMenuW(outM, MF_STRING | (g.cfg.sbsTab ? MF_CHECKED : 0), ID_SBS_TAB, L"...that 3D is top-and-bottom, not side by side");
        AppendMenuW(m, MF_POPUP, (UINT_PTR)outM, L"Output");

        // Games: this game, games with their own settings, game depth, hotkeys.
        HMENU gameM = CreatePopupMenu();
        if (g.active && !IsNotAGame(g.target))
        {
            const std::wstring exe = ExeName(g.target);
            if (!exe.empty())
                AppendMenuW(gameM, MF_STRING | (g.profile.empty() ? 0 : MF_CHECKED), ID_PROFILE,
                            (L"Remember these settings for this game (" + exe + L")").c_str());
            AppendMenuW(gameM, MF_STRING, ID_RESHADE_CHECK, L"Check this game's game-depth (ReShade) setup...");
        }
        g.profMenu.clear();
        {
            HMENU pm = CreatePopupMenu();
            for (const auto& pr : g.base.profiles)
            {
                if (g.profMenu.size() >= 100) break;
                const UINT i = (UINT)g.profMenu.size();
                g.profMenu.push_back(pr.first);
                const auto a = pr.second.find(L"auto_start");
                const bool autoOn = a == pr.second.end() || Lower(a->second) == L"true" || a->second == L"1";
                HMENU one = CreatePopupMenu();
                AppendMenuW(one, MF_STRING | (autoOn ? MF_CHECKED : 0), ID_PROF_AUTO_FIRST + i, L"Start on it by itself");
                AppendMenuW(one, MF_STRING, ID_PROF_EXP_FIRST + i, L"Export to a file...");
                AppendMenuW(one, MF_STRING, ID_PROF_DEL_FIRST + i, L"Forget its own settings");
                AppendMenuW(pm, MF_POPUP, (UINT_PTR)one, (pr.first + (pr.first == g.profile ? L"  (in use)" : L"")).c_str());
            }
            if (!g.profMenu.empty()) AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(pm, MF_STRING, ID_PROF_IMPORT, L"Import a game's settings...");
            AppendMenuW(gameM, MF_POPUP, (UINT_PTR)pm, L"Games with their own settings");
        }
        AppendMenuW(gameM, MF_STRING | (g.cfg.keyboardHook && !g.acHookOff ? MF_CHECKED : 0), ID_KBHOOK,
                    g.acHookOff ? L"Hotkeys work in every game (off: this game has anti-cheat)"
                                : L"Hotkeys work in every game (turn off for strict anti-cheat)");
        AppendMenuW(gameM, MF_STRING | (g.cfg.gameDepth ? MF_CHECKED : 0), ID_GAME_DEPTH,
                    g.gameDepth.Live() ? L"Use the game's depth (in use)" : L"Use the game's depth (ReShade add-on)");
        AppendMenuW(m, MF_POPUP, (UINT_PTR)gameM, L"Games");

        // Tools: test pattern, saving frames, files.
        HMENU toolsM = CreatePopupMenu();
        {
            // 3D models: not included (2D needs none), downloaded here when wanted.
            std::wstring dl = L"Download 3D extra: soft hair edges (26 MB)...";
            if (g.dlBundle && g.download.Busy()) dl += L"  (downloading " + std::to_wstring(g.download.Percent()) + L"%)";
            AppendMenuW(toolsM, MF_STRING, ID_DL_3D, dl.c_str());
            AppendMenuW(toolsM, MF_STRING, ID_DL_3D_ALL, L"Download every 3D extra (adds real-world depth, about 760 MB)...");
            AppendMenuW(toolsM, MF_SEPARATOR, 0, nullptr);
        }
        AppendMenuW(toolsM, MF_STRING | (g.testPattern ? MF_CHECKED : 0), ID_TEST, L"3D test pattern (no game needed)\tCtrl+Alt+T");
        AppendMenuW(toolsM, MF_STRING | (g.active ? 0 : MF_GRAYED), ID_SAVE_FRAME, L"Save this frame (3D picture + depth map)\tCtrl+Alt+P");
        AppendMenuW(toolsM, MF_STRING, ID_CAPTURES, L"Open the saved frames folder");
        AppendMenuW(toolsM, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(toolsM, MF_STRING | (g.cfg.collectFrames ? MF_CHECKED : 0), ID_COLLECT, L"Collect training frames (for improving the depth model)\tCtrl+Alt+C");
        AppendMenuW(toolsM, MF_STRING, ID_TRAINING_FOLDER, L"Open the training frames folder");
        AppendMenuW(toolsM, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(toolsM, MF_STRING, ID_SETTINGS, L"Open settings file");
        AppendMenuW(toolsM, MF_STRING, ID_RELOAD, L"Reload settings");
        AppendMenuW(toolsM, MF_STRING, ID_LOG, L"Open log");
        AppendMenuW(m, MF_POPUP, (UINT_PTR)toolsM, L"Tools");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_STRING, ID_DONATE, L"Donate (PayPal)...");
        AppendMenuW(m, MF_STRING, ID_QUIT, L"Quit StereoForge\tCtrl+Alt+Q");

        POINT pt;
        GetCursorPos(&pt);
        SetForegroundWindow(g.hwnd);   // so the menu closes when you click elsewhere
        TrackPopupMenu(m, TPM_RIGHTBUTTON, pt.x, pt.y, 0, g.hwnd, nullptr);
        PostMessageW(g.hwnd, WM_NULL, 0, 0);
        DestroyMenu(m);
    }

    void Command(UINT id)
    {
        switch (id)
        {
        case ID_START:
            if (HWND h = FindGameWindow()) Start3D(h);
            else Notify(L"No window titled \"" + g.cfg.windowTitle + L"\" found. Click on the game and press Ctrl+Alt+3.");
            break;
        case ID_START_DELAYED:
            g.delayedStart = GetTickCount() + 5000;
            Notify(L"Switch to the game now: 3D starts on it in 5 seconds.");
            break;
        case ID_STOP:        g.userStopped = g.target; Stop3D(g.cfg.mode2d ? L"2D off" : L"3D off"); break;
        case ID_SHOW_DEPTH:  g.showDepth = !g.showDepth; break;
        case ID_SWAP:        g.cfg.swapEyes = !g.cfg.swapEyes; SaveSettings(); break;
        case ID_SETTINGS:    ShellExecuteW(nullptr, L"open", L"notepad.exe", (L"\"" + g.cfgPath + L"\"").c_str(), nullptr, SW_SHOWNORMAL); break;
        case ID_RELOAD:      ReloadSettings(); break;
        case ID_DONATE:      ShellExecuteW(nullptr, L"open", L"https://paypal.me/vinarize", nullptr, nullptr, SW_SHOWNORMAL); break;
        case ID_SLIDERS:     ShowSliders(); break;
        case ID_TV:          ToggleTvMenu(); break;
        case ID_KARAOKE_TOGGLE: ToggleKaraoke(); break;
        case ID_LOOK_FIRST: case ID_LOOK_FIRST + 1: case ID_LOOK_FIRST + 2: case ID_LOOK_FIRST + 3: case ID_LOOK_FIRST + 4:
            ApplyLook((int)(id - ID_LOOK_FIRST)); break;
        case ID_TV_PAGE_FIRST: case ID_TV_PAGE_FIRST + 1: case ID_TV_PAGE_FIRST + 2: case ID_TV_PAGE_FIRST + 3: case ID_TV_PAGE_FIRST + 4:
        {
            static const wchar_t* en[] = { L"PICTURE", L"ANALOGUE", L"SOUND", L"TRANSLATE", L"KARAOKE" };
            if (g.tv.Visible()) g.tv.Hide();
            g.tv.StartAt(en[id - ID_TV_PAGE_FIRST]);
            ToggleTvMenu();
            break;
        }
        case ID_2D:          Toggle2D(); break;
        case ID_TRANSLATE:   ToggleTranslate(); break;
        case ID_STATS:       ToggleStats(); break;
        case ID_SAVE_FRAME:  SaveFrameNow(); break;
        case ID_COLLECT: ToggleCollect(); break;
        case ID_DL_3D: OfferAll3DModels(0); break;
        case ID_DL_3D_ALL: OfferAll3DModels(1); break;
        case ID_TRAINING_FOLDER:
        {
            const std::wstring dir = g.dir + L"\\training";
            CreateDirectoryW(dir.c_str(), nullptr);
            ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            break;
        }
        case ID_RESHADE_CHECK: CheckReShade(); break;
        case ID_TEST:        NextTestStage(); break;
        case ID_CAPTURES:
        {
            const std::wstring dir = g.dir + L"\\captures";
            CreateDirectoryW(dir.c_str(), nullptr);
            ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            break;
        }
        case ID_PROFILE:
        {
            if (!g.active) break;
            const std::wstring exe = ExeName(g.target);
            if (exe.empty()) break;
            if (g.profile.empty())
            {
                // From now on this game keeps its own settings: what's in use now.
                g.cfg.sideBySide = g.sbs;
                Config::Profile p = g.cfg.CaptureProfile();
                p[L"auto_start"] = L"true";
                g.base.profiles[exe] = p;
                g.cfg.profiles = g.base.profiles;
                g.profile = exe;
                SaveSettings();
                Notify(L"This game now has its own settings (" + exe + L").\nChanges you make while it's on are kept for it, and 3D starts on it by itself.");
            }
            else
            {
                g.base.profiles.erase(g.profile);
                g.cfg.profiles = g.base.profiles;
                if (!g.base.Save(g.cfgPath)) Log("Couldn't save the settings file");
                StampSettings();
                UseSettingsFor(L"");
                g.sbs = IsSbsGame(g.cfg.sbsGames, g.target);
                Notify(L"This game uses the main settings again.");
            }
            break;
        }
        case ID_KBHOOK:
            if (g.acHookOff && g.cfg.keyboardHook) g.acHookOff = false;   // on for this anti-cheat game anyway: your call
            else { g.cfg.keyboardHook = !g.cfg.keyboardHook; SaveSettings(); }
            SetKeyboardHook(g.cfg.keyboardHook);
            Notify(g.cfg.keyboardHook ? L"Hotkeys now work in every game." :
                                        L"Keyboard hook off. Some games block StereoForge's hotkeys; the tray menu always works.");
            break;
        case ID_SBS:
            if (!g.active)
            {
                g.sbsNext = !g.sbsNext;
                if (g.sbsNext) Notify(L"The next window you start 3D on is treated as side-by-side 3D.\nFor a video: make it fullscreen, then start 3D on it.");
                break;
            }
            if (!g.profile.empty() && !g.sbsSession)
            {
                g.sbs = !g.sbs;   // kept in the game's own settings
                SaveSettings();
            }
            else if (IsNotAGame(g.target) || g.sbsSession)
            {
                // Browsers and video players: just for now. Their titles change
                // with every video, so there's nothing worth remembering.
                g.sbs = !g.sbs;
                g.sbsSession = g.sbs;
            }
            else
            {
                const std::wstring key = TitleKey(g.target);
                if (g.sbs)
                {
                    // Take out every entry that matches this game.
                    std::wstring kept, list = g.cfg.sbsGames + L";";
                    size_t pos = 0, end;
                    while ((end = list.find(L';', pos)) != std::wstring::npos)
                    {
                        std::wstring k = list.substr(pos, end - pos);
                        while (!k.empty() && k.front() == L' ') k.erase(0, 1);
                        while (!k.empty() && k.back() == L' ') k.pop_back();
                        if (!k.empty() && Lower(WindowTitle(g.target)).find(Lower(k)) == std::wstring::npos)
                            kept += (kept.empty() ? L"" : L";") + k;
                        pos = end + 1;
                    }
                    g.cfg.sbsGames = kept;
                }
                else if (!key.empty())
                    g.cfg.sbsGames += (g.cfg.sbsGames.empty() ? L"" : L";") + key;
                SaveSettings();
                g.sbs = IsSbsGame(g.cfg.sbsGames, g.target);
            }
            Log(g.sbs ? "Input: side-by-side 3D from the window" : "Input: 2D, StereoForge makes the 3D");
            Notify(g.sbs ? L"Showing this window's side-by-side 3D on the Odyssey." : L"Back to StereoForge's 2D-to-3D.");
            break;
        case ID_GAME_DEPTH:  g.cfg.gameDepth = !g.cfg.gameDepth; SaveSettings(); break;
        case ID_OUT_DIRECT:
        case ID_OUT_LOOM:
        {
            const std::wstring want = id == ID_OUT_DIRECT ? L"direct" : L"stereoloom";
            if (want != g.cfg.output)
            {
                g.cfg.output = want;
                SaveSettings();
                if (g.active) { HWND t = g.target; Stop3D(nullptr); Start3D(t); }
            }
            break;
        }
        default:
            if (id >= ID_MODEL_FIRST && id < ID_MODEL_FIRST + sizeof(kModels) / sizeof(kModels[0]))
            {
                const ModelInfo& mi = kModels[id - ID_MODEL_FIRST];
                if (FileExists(ModelPath(mi))) SwitchModel(mi.key);
                else OfferDownload(mi);
            }
            else if (id >= ID_DOM_FIRST && id <= ID_DOM_FIRST + 2)
            {
                g.cfg.dominantEye = (int)(id - ID_DOM_FIRST);
                SaveSettings();
            }
            else if (id == ID_PREVIEW_SHIFTED)
            {
                g.renderer.SetPreviewShifted(!g.renderer.PreviewShifted());
                Notify(g.renderer.PreviewShifted()
                    ? L"Showing only the shifted eye, flat in both eyes: judge its quality while you move the sliders. Same item to go back to 3D."
                    : L"Back to 3D.");
            }
            else if (id == ID_MODE_GAME || id == ID_MODE_VIDEO || id == ID_MODE_AUTO || id == ID_MODE_CUSTOM)
            {
                const Config old = g.cfg;
                g.cfg.mode = id == ID_MODE_GAME ? 1 : id == ID_MODE_VIDEO ? 2 : id == ID_MODE_AUTO ? 3 : 0;
                ApplyModeExtras();
                SaveSettings();
                SettingsChanged(old);
                if ((g.cfg.softEdges && !FileExists(MatteModelPath())) ) OfferMatteDownload();
                else if (g.cfg.realDepth && !FileExists(MetricModelPath())) OfferMetricDownload();
                Notify(g.cfg.mode == 1 ? L"Game mode: close-up depth, soft hair edges and real-world depth off, depth model at most 30 times a second."
                     : g.cfg.mode == 2 ? L"Video mode: close-up depth, soft hair edges and real-world depth on, depth model up to 30 times a second."
                     : g.cfg.mode == 3 ? (std::wstring(L"Auto mode: video mode for browsers and video players, game mode for everything else.") +
                                          (g.active ? (g_modeVideo ? L" (Video mode now.)" : L" (Game mode now.)") : L""))
                     : L"Custom: the extras stay as you set them.");
            }
            else if (id == ID_AI_GAP)
            {
                const Config old = g.cfg;
                g.cfg.aiGapFill = !g.cfg.aiGapFill;
                SaveSettings();
                SettingsChanged(old);
                Log("AI gap fill %s", g.cfg.aiGapFill ? "on" : "off");
                Notify(g.cfg.aiGapFill ? L"AI gap fill on: the strips of background beside near objects are redrawn instead of stretched."
                                       : L"AI gap fill off: gaps are stretched as before.");
            }
            else if (id == ID_AUTO_CONV)
            {
                const Config old = g.cfg;
                g.cfg.autoConvergence = !g.cfg.autoConvergence;
                g.cfg.mode = 0;   // set by hand: custom
                SaveSettings();
                SettingsChanged(old);
                Log("Automatic pop-out %s", g.cfg.autoConvergence ? "on" : "off");
                Notify(g.cfg.autoConvergence
                    ? (g.gameDepth.Live() ? L"Automatic pop-out on. (Not used with the game's own depth, which is already true to scale.)"
                                          : L"Automatic pop-out on: close-ups no longer fly out further than wide shots. The pop-out slider sets how far the subject comes out.")
                    : L"Automatic pop-out off: the screen depth is the pop-out slider's.");
            }
            else if (id == ID_SOFT_EDGES)
            {
                const Config old = g.cfg;
                g.cfg.softEdges = !g.cfg.softEdges;
                g.cfg.mode = 0;   // set by hand: custom
                g.warnedNoMatte = false;
                SaveSettings();
                SettingsChanged(old);
                if (g.cfg.softEdges && !FileExists(MatteModelPath())) OfferMatteDownload();
                else Notify(g.cfg.softEdges ? L"Soft hair edges on: hair moves with people and shows the right background through it."
                                            : L"Soft hair edges off.");
            }
            else if (id == ID_STEADY)
            {
                g.cfg.steadyEdges = !g.cfg.steadyEdges;
                g.cfg.mode = 0;   // set by hand: custom
                SaveSettings();
                Notify(g.cfg.steadyEdges ? L"Steadier edges on." : L"Steadier edges off.");
            }
            else if (id == ID_CROP_PASS)
            {
                const Config old = g.cfg;
                g.cfg.cropPass = !g.cfg.cropPass;
                g.cfg.mode = 0;   // set by hand: custom
                SaveSettings();
                SettingsChanged(old);
                Notify(g.cfg.cropPass ? L"Sharper close-up depth on: the depth model also runs on a crop around the subject (more GPU time)."
                                      : L"Sharper close-up depth off.");
            }
            else if (id == ID_REAL_DEPTH)
            {
                const Config old = g.cfg;
                g.cfg.realDepth = !g.cfg.realDepth;
                g.cfg.mode = 0;   // set by hand: custom
                g.warnedNoMetric = false;
                SaveSettings();
                SettingsChanged(old);
                if (g.cfg.realDepth && !FileExists(MetricModelPath())) OfferMetricDownload();
                else Notify(g.cfg.realDepth ? L"Real-world depth on: the depth now follows how deep each scene really is (from the next calibration, a second or two)."
                                            : L"Real-world depth off.");
            }
            else if (id == ID_GAP_FILL)
            {
                const Config old = g.cfg;
                g.cfg.gapFill = g.cfg.gapFill > 0.0f ? 0.0f : 1.0f;
                SaveSettings();
                SettingsChanged(old);
            }
            else if (id >= ID_TR_AREA_FIRST && id < ID_TR_AREA_FIRST + 2)
            {
                g.cfg.trArea = g.base.trArea = (int)(id - ID_TR_AREA_FIRST);
                SaveSettings();
                g.live.ClearError();
            }
            else if (id == ID_TR_PASTE)
                OfferTranslatorDownload();
            else if (id == ID_TR_LEARN)
                ToggleLearn();
            else if (id == ID_TR_WORDS)
                ShowWords();
            else if (id == ID_TR_AREA)
                TranslateArea();
            else if ((id >= ID_TR_SOURCE_FIRST && id < ID_TR_SOURCE_FIRST + (UINT)TrSourceCount()) || (id >= ID_TR_CAPTION_FIRST && id <= ID_TR_CAPTION_FIRST + 2) || id == ID_TR_PIXEL ||
                     (id >= ID_TR_READER_FIRST && id <= ID_TR_READER_FIRST + 1))
            {
                if (id == ID_TR_PIXEL) g.cfg.trPixel = !g.cfg.trPixel;
                else if (id >= ID_TR_READER_FIRST) g.cfg.trReader = id == ID_TR_READER_FIRST + 1 ? 1 : 0;
                else if (id >= ID_TR_CAPTION_FIRST) g.cfg.trCaption = (int)(id - ID_TR_CAPTION_FIRST);
                else g.cfg.trSource = (int)(id - ID_TR_SOURCE_FIRST);
                g.base.trSource = g.cfg.trSource; g.base.trCaption = g.cfg.trCaption; g.base.trReader = g.cfg.trReader; g.base.trPixel = g.cfg.trPixel;
                SaveSettings();
                g.live.ClearError();
            }
            else if (id >= ID_TV_LANG_FIRST && id < ID_TV_LANG_FIRST + (UINT)TvLanguageCount())
            {
                // The TV menu's language: the same for every game.
                g.cfg.tvLanguage = (int)(id - ID_TV_LANG_FIRST);
                g.base.tvLanguage = g.cfg.tvLanguage;
                SaveSettings();
                g.tv.SetLanguage(g.cfg.tvLanguage);
                Log("TV menu language: %d", g.cfg.tvLanguage);
            }
            else if (id >= ID_PIC_MODE_FIRST && id < ID_PIC_MODE_FIRST + 5)
            {
                // TV picture mode: Standard / Vivid / Cinema / Game set all the picture values; Custom keeps them.
                g.cfg.ApplyPicMode((int)(id - ID_PIC_MODE_FIRST));
                SaveSettings();
                Log("TV picture mode: %s", Narrow(PicModeName(g.cfg.picMode)).c_str());
            }
            else if (id >= ID_TV_SKIN_FIRST && id < ID_TV_SKIN_FIRST + (UINT)TvSkinCount())
            {
                // The TV menu's skin: the same for every game, so it goes into the main settings.
                g.cfg.tvSkin = (int)(id - ID_TV_SKIN_FIRST);
                g.base.tvSkin = g.cfg.tvSkin;
                SaveSettings();
                g.tv.SetSkin(g.cfg.tvSkin);
                Log("TV menu skin: %s", Narrow(TvSkinName(g.cfg.tvSkin)).c_str());
            }
            else if (id >= ID_ANA_STD_FIRST && id < ID_ANA_AMT_FIRST + 4)
            {
                // Analogue filter: the standard (or off), signal, scanlines or strength.
                const int k = (int)(id % 10);
                if (id < ID_ANA_SIG_FIRST)
                {
                    g.cfg.analogFilter = k > 0;
                    if (k > 0) g.cfg.analogStandard = k - 1;
                }
                else if (id < ID_ANA_SCAN_FIRST) { g.cfg.analogSignal = k; g.cfg.analogFilter = true; }
                else if (id < ID_ANA_AMT_FIRST) { g.cfg.analogScanlines = k; g.cfg.analogFilter = true; }
                else { g.cfg.analogAmount = 0.25f * (k + 1); g.cfg.analogFilter = true; }
                SaveSettings();
                Log("Analogue filter: %s, %s, %s, scanlines %s, %.0f%%", g.cfg.analogFilter ? "on" : "off",
                    Narrow(AnalogStandardName(g.cfg.analogStandard)).c_str(), Narrow(AnalogSignalName(g.cfg.analogSignal)).c_str(),
                    Narrow(AnalogScanName(g.cfg.analogScanlines)).c_str(), g.cfg.analogAmount * 100.0f);
            }
            else if (id == ID_MOTION_COMP)
            {
                g.cfg.motionComp = !g.cfg.motionComp;
                g.cfg.mode = 0;   // set by hand: custom
                SaveSettings();
            }
            else if (id == ID_SBS_TAB)
            {
                g.cfg.sbsTab = !g.cfg.sbsTab;
                SaveSettings();
            }
            else if (id >= ID_PICK_FIRST && id < ID_PICK_FIRST + g.pick.size())
            {
                const HWND h = g.pick[id - ID_PICK_FIRST];
                if (IsWindow(h)) Start3D(h);
            }
            else if (id >= ID_PROF_AUTO_FIRST && id < ID_PROF_AUTO_FIRST + g.profMenu.size())
            {
                auto& pr = g.base.profiles[g.profMenu[id - ID_PROF_AUTO_FIRST]];
                const auto a = pr.find(L"auto_start");
                const bool autoOn = a == pr.end() || Lower(a->second) == L"true" || a->second == L"1";
                pr[L"auto_start"] = autoOn ? L"false" : L"true";
                g.cfg.profiles = g.base.profiles;
                if (!g.base.Save(g.cfgPath)) Log("Couldn't save the settings file");
                StampSettings();
            }
            else if (id >= ID_PROF_EXP_FIRST && id < ID_PROF_EXP_FIRST + g.profMenu.size())
                ExportProfile(g.profMenu[id - ID_PROF_EXP_FIRST]);
            else if (id == ID_PROF_IMPORT)
                ImportProfile();
            else if (id >= ID_PROF_DEL_FIRST && id < ID_PROF_DEL_FIRST + g.profMenu.size())
            {
                const std::wstring exe = g.profMenu[id - ID_PROF_DEL_FIRST];
                g.base.profiles.erase(exe);
                g.cfg.profiles = g.base.profiles;
                if (!g.base.Save(g.cfgPath)) Log("Couldn't save the settings file");
                StampSettings();
                if (exe == g.profile)
                {
                    UseSettingsFor(L"");
                    if (g.active) g.sbs = IsSbsGame(g.cfg.sbsGames, g.target);
                }
                Notify(exe + L" uses the main settings again.");
            }
            else if (id >= ID_RECT_FIRST && id < ID_RECT_FIRST + kRectCount)
                ToggleRect(id - ID_RECT_FIRST);
            else if (id >= ID_PRESET_FIRST && id < ID_PRESET_FIRST + kPresetCount)
                ApplyPreset((int)(id - ID_PRESET_FIRST));
            else if (id > ID_LATENCY_FIRST && id <= ID_LATENCY_FIRST + 3)
            {
                g.cfg.srLatency = (int)(id - ID_LATENCY_FIRST);
                g.sr.SetLatency(g.cfg.srLatency);
                SaveSettings();
            }
            else if (id >= ID_RATE_FIRST && id < ID_RATE_FIRST + sizeof(kRates) / sizeof(kRates[0]))
            {
                g.cfg.depthMaxRate = kRates[id - ID_RATE_FIRST];
                SaveSettings();
            }
            break;
        case ID_LOG:         ShellExecuteW(nullptr, L"open", L"notepad.exe", (L"\"" + g.logPath + L"\"").c_str(), nullptr, SW_SHOWNORMAL); break;
        case ID_QUIT:        g.running = false; break;
        }
    }

    void Hotkey(int id)
    {
        switch (id)
        {
        case HK_TOGGLE:      ToggleFromForeground(); break;
        case HK_DEPTH_UP:    g.cfg.strength = std::min(0.05f, g.cfg.strength + 0.001f); SaveSettings(); break;
        case HK_DEPTH_DOWN:  g.cfg.strength = std::max(0.0f, g.cfg.strength - 0.001f); SaveSettings(); break;
        case HK_POP_MORE:    g.cfg.convergence = std::max(0.0f, g.cfg.convergence - 0.03f); SaveSettings(); break;
        case HK_POP_LESS:    g.cfg.convergence = std::min(1.0f, g.cfg.convergence + 0.03f); SaveSettings(); break;
        case HK_SWAP:        g.cfg.swapEyes = !g.cfg.swapEyes; SaveSettings(); break;
        case HK_SHOW_DEPTH:  g.showDepth = !g.showDepth; break;
        case HK_QUIT:        g.running = false; break;
        case HK_SLIDERS:     ShowSliders(); break;
        case HK_STATS:       ToggleStats(); break;
        case HK_SAVE_FRAME:  SaveFrameNow(); break;
        case HK_TEST:        NextTestStage(); break;
        case HK_AB:          ToggleDominanceAB(); break;
        // Quick switches for comparing in the moment. Two tones = on, one = off.
        case HK_MOTION:
        {
            const Config old = g.cfg;
            g.cfg.motionComp = !g.cfg.motionComp;
            g.cfg.mode = 0;
            SaveSettings(); SettingsChanged(old);
            Tones(g.cfg.motionComp ? 2 : 1);
            Log("Hotkey: depth follows movement %s", g.cfg.motionComp ? "on" : "off");
            break;
        }
        case HK_GAP:
        {
            const Config old = g.cfg;
            g.cfg.gapFill = g.cfg.gapFill > 0.0f ? 0.0f : 1.0f;
            SaveSettings(); SettingsChanged(old);
            Tones(g.cfg.gapFill > 0.0f ? 2 : 1);
            Log("Hotkey: gap fill %s", g.cfg.gapFill > 0.0f ? "on" : "off (stretch)");
            break;
        }
        case HK_COLLECT:
            ToggleCollect();
            break;
        case HK_PAL:
            TogglePal();
            break;
        case HK_TV:
            ToggleTvMenu();
            break;
        case HK_2D:
            Toggle2D();
            break;
        case HK_TRANSLATE:
            ToggleTranslate();
            break;
        case HK_LEARN:
            ToggleLearn();
            break;
        case HK_WORDS:
            ShowWords();
            break;
        case HK_AREA:
            TranslateArea();
            break;
        case HK_PREVIEW:
            g.renderer.SetPreviewShifted(!g.renderer.PreviewShifted());
            Tones(g.renderer.PreviewShifted() ? 2 : 1);
            Log("Hotkey: shifted-eye preview %s", g.renderer.PreviewShifted() ? "on" : "off");
            break;
        case HK_GAME_NEAR:   g.cfg.gameDepthScale = std::max(0.001f, g.cfg.gameDepthScale / 1.25f); SaveSettings(); break;
        case HK_GAME_FAR:    g.cfg.gameDepthScale = std::min(10.0f, g.cfg.gameDepthScale * 1.25f); SaveSettings(); break;
        }
    }

    const UINT_PTR kBeatTimer = 7701;
    LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
    {
        static UINT taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
        if (msg == taskbarCreated && g.trayAdded)
        {
            g.nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
            Shell_NotifyIconW(NIM_ADD, &g.nid);   // Explorer restarted
            return 0;
        }
        switch (msg)
        {
        case WM_TIMER:
            if (wp == kBeatTimer) { Beat(); KaraokeBeat(); return 0; }
            if (wp == kLyricsTimer) { KaraokeLyricsTick(); return 0; }
            break;
        case WM_HOTKEY:
            Step("a hotkey");
            Hotkey((int)wp);
            return 0;
        case WM_TR_SETUP:
            TrSetupDone(wp != 0);
            return 0;
        case WM_DOWNLOAD_DONE:
            if (g.dlBundle)
            {
                // Part of Tools > Download 3D models: on to the next.
                if (!wp)
                {
                    Notify(L"Download failed: " + Widen(g.download.Error()) + L". Tools > Download 3D models carries on where it stopped.", true);
                    g.dlQueue.clear();
                    g.dlBundle = false;
                    return 0;
                }
                DownloadNextQueued();
                return 0;
            }
            if (wp && g.downloadKey == L"modnet")
            {
                Notify(L"The matting model downloaded and checked. Soft hair edges starts now.");
                UpdateSoft(false);
            }
            else if (wp && g.downloadKey == L"da3metric")
            {
                Notify(L"The metric depth model downloaded and checked. Real-world depth starts now.");
                UpdateRealDepth(false);
            }
            else if (wp)
            {
                const ModelInfo* mi = FindModel(g.downloadKey.c_str());
                Notify(std::wstring(mi ? mi->label : L"The model") + L" downloaded and checked. Switching to it.");
                if (mi) SwitchModel(mi->key);
            }
            else
                Notify(L"Download failed: " + Widen(g.download.Error()), true);
            return 0;
        case WM_TRAY:
            if (LOWORD(lp) == WM_RBUTTONUP || LOWORD(lp) == WM_CONTEXTMENU || LOWORD(lp) == WM_LBUTTONUP) ShowMenu();
            return 0;
        case WM_COMMAND:
            Step("a tray menu command");
            Command(LOWORD(wp));
            return 0;
        case WM_CLOSE:
        case WM_ENDSESSION:
            g.running = false;
            return 0;
        }
        return DefWindowProcW(h, msg, wp, lp);
    }

    struct HK { int id; UINT mods; UINT vk; const char* name; };
    const HK kKeys[] = {
            { HK_TOGGLE,     MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, '3',      "Ctrl+Alt+3" },
            { HK_DEPTH_UP,   MOD_CONTROL | MOD_ALT,                VK_UP,    "Ctrl+Alt+Up" },
            { HK_DEPTH_DOWN, MOD_CONTROL | MOD_ALT,                VK_DOWN,  "Ctrl+Alt+Down" },
            { HK_POP_MORE,   MOD_CONTROL | MOD_ALT,                VK_RIGHT, "Ctrl+Alt+Right" },
            { HK_POP_LESS,   MOD_CONTROL | MOD_ALT,                VK_LEFT,  "Ctrl+Alt+Left" },
            { HK_SWAP,       MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'S',      "Ctrl+Alt+S" },
            { HK_SHOW_DEPTH, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'D',      "Ctrl+Alt+D" },
            { HK_QUIT,       MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'Q',      "Ctrl+Alt+Q" },
            { HK_GAME_NEAR,  MOD_CONTROL | MOD_ALT,                VK_PRIOR, "Ctrl+Alt+PgUp" },
            { HK_GAME_FAR,   MOD_CONTROL | MOD_ALT,                VK_NEXT,  "Ctrl+Alt+PgDn" },
            { HK_SLIDERS,    MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'A',      "Ctrl+Alt+A" },
            { HK_STATS,      MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'I',      "Ctrl+Alt+I" },
            { HK_SAVE_FRAME, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'P',      "Ctrl+Alt+P" },
            { HK_TEST,       MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'T',      "Ctrl+Alt+T" },
            { HK_AB,         MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'B',      "Ctrl+Alt+B" },
            { HK_MOTION,     MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'M',      "Ctrl+Alt+M" },
            { HK_GAP,        MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'G',      "Ctrl+Alt+G" },
            { HK_PREVIEW,    MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'V',      "Ctrl+Alt+V" },
            { HK_COLLECT,    MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'C',      "Ctrl+Alt+C" },
            { HK_PAL,        MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'F',      "Ctrl+Alt+F" },
            { HK_TV,         MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'N',      "Ctrl+Alt+N" },
            { HK_2D,         MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, '2',      "Ctrl+Alt+2" },
            { HK_TRANSLATE,  MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'L',      "Ctrl+Alt+L" },
            { HK_LEARN,      MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'J',      "Ctrl+Alt+J" },
            { HK_WORDS,      MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'K',      "Ctrl+Alt+K" },
            { HK_AREA,       MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'R',      "Ctrl+Alt+R" },
    };

    // Some games (DOOM: The Dark Ages among them) switch off other programs'
    // hotkeys while they have focus. A low-level keyboard hook still sees the
    // keys, so it catches StereoForge's combinations first and hands them on;
    // the normal hotkeys stay as a backup in case Windows drops the hook.
    HHOOK g_kbHook = nullptr;
    bool g_keyDown[256] = {};

    LRESULT CALLBACK KeyboardHook(int code, WPARAM wp, LPARAM lp)
    {
        if (code == HC_ACTION)
        {
            const auto* k = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lp);
            const UINT vk = k->vkCode & 0xFF;
            const bool down = wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN;
            const bool up = wp == WM_KEYUP || wp == WM_SYSKEYUP;
            const bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
            const bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
            if ((down || up) && ctrl && alt && !(k->flags & LLKHF_INJECTED))
                for (const HK& h : kKeys)
                    if (h.vk == vk)
                    {
                        if (down)
                        {
                            const bool repeat = g_keyDown[vk];
                            g_keyDown[vk] = true;
                            if (!(repeat && (h.mods & MOD_NOREPEAT)))
                                PostMessageW(g.hwnd, WM_HOTKEY, (WPARAM)h.id, 0);
                        }
                        else g_keyDown[vk] = false;
                        return 1;   // handled: the game doesn't see it, and the hotkey doesn't fire twice
                    }
            if (up) g_keyDown[vk] = false;
        }
        return CallNextHookEx(g_kbHook, code, wp, lp);
    }

    // The hook as wanted (the keyboard_hook setting), but never while a game
    // with anti-cheat is on.
    void SetKeyboardHook(bool want)
    {
        const bool on = want && !g.acHookOff;
        if (on && !g_kbHook)
        {
            g_kbHook = SetWindowsHookExW(WH_KEYBOARD_LL, KeyboardHook, GetModuleHandleW(nullptr), 0);
            if (g_kbHook) Log("Keyboard hook on: hotkeys work in games that block them");
            else Log("Keyboard hook unavailable (%lu): hotkeys may not work in some games", GetLastError());
        }
        else if (!on && g_kbHook)
        {
            UnhookWindowsHookEx(g_kbHook);
            g_kbHook = nullptr;
            Log("Keyboard hook off: only standard hotkeys (some games block them; the tray menu always works)");
        }
    }

    void RegisterHotkeys()
    {
        for (const HK& k : kKeys)
            if (!RegisterHotKey(g.hwnd, k.id, k.mods, k.vk))
                Log("Hotkey %s is taken by another program", k.name);
        SetKeyboardHook(g.cfg.keyboardHook);
        if (!g_kbHook) Log("Keyboard hook off: only standard hotkeys");
    }

    void BringToFront(HWND h)
    {
        HWND fg = GetForegroundWindow();
        if (fg == h) return;
        if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
        const DWORD me = GetCurrentThreadId();
        const DWORD them = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
        if (them && them != me) AttachThreadInput(me, them, TRUE);
        BringWindowToTop(h);
        SetForegroundWindow(h);
        if (them && them != me) AttachThreadInput(me, them, FALSE);
        Log("Output: put %s in front of the other windows%s", Narrow(WindowTitle(h)).c_str(),
            GetForegroundWindow() == h ? "" : " (Windows refused: click on the game once)");
    }

    // Is a real, visible window lying over a good part of the game? (Our own
    // windows, cloaked ones and click-through overlays don't count.)
    HWND g_coveredBy = nullptr;
    bool GameCovered(HWND target, const RECT& game)
    {
        g_coveredBy = nullptr;
        const LONG gameArea = (game.right - game.left) * (game.bottom - game.top);
        if (gameArea <= 0) return false;
        HWND top = target;
        while (GetAncestor(top, GA_ROOT) != top) top = GetAncestor(top, GA_ROOT);
        for (HWND w = GetWindow(top, GW_HWNDPREV); w; w = GetWindow(w, GW_HWNDPREV))
        {
            if (w == g.hwnd || w == g.anchor || w == g.sr.Window() || w == g.sliders.Window() || w == g.stats.Window()) continue;
            if (!IsWindowVisible(w) || IsIconic(w)) continue;
            BOOL cloaked = FALSE;
            DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
            if (cloaked) continue;
            const LONG_PTR ex = GetWindowLongPtrW(w, GWL_EXSTYLE);
            if ((ex & WS_EX_TRANSPARENT) && (ex & WS_EX_LAYERED)) continue;   // click-through overlays (FPS counters etc.)
            RECT r{}, o{};
            if (FAILED(DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))) GetWindowRect(w, &r);
            if (!IntersectRect(&o, &r, &game)) continue;
            const LONG area = (o.right - o.left) * (o.bottom - o.top);
            if (area * 20 > gameArea) { g_coveredBy = w; return true; }   // more than 5% of the game hidden
        }
        return false;
    }

    // The graphics driver reset (a crash in a game, a driver update) or the card
    // was removed: everything on the old device is gone. Make it all again and
    // carry on, instead of the 3D silently stopping until StereoForge restarts.
    void RecoverDevice()
    {
        Step("restarting the graphics device");
        const HRESULT why = g.renderer.Device() ? g.renderer.Device()->GetDeviceRemovedReason() : E_FAIL;
        Log("Graphics device lost (0x%08lX): starting it again", (unsigned long)why);
        const HWND t = g.target;
        const bool was = g.active;
        Stop3D(nullptr, true);
        g.sr.Shutdown();
        g.renderer.~Renderer();
        new (&g.renderer) Renderer();
        Sleep(500);   // give the driver a moment to come back
        if (!g.renderer.Init(g.cfg.gpuIndex) || !g.renderer.LoadShaders(g.shaderPath))
        {
            Notify(L"The graphics driver reset and StereoForge couldn't start it again. Restart StereoForge.", true);
            g.running = false;
            return;
        }
        g.renderer.SetMetric(&g.metric);
        g.renderer.SetCropEngine(&g.cropDepth);
        g.renderer.SetYield([] { WeaveIfDue(); });   // the new renderer needs the mid-frame weave again
        LoadGapNet();
        g.weaveTimer.Init(g.renderer.Device());
        g.renderer.SetMatteEngine(&g.matte);
        g.matte.Stop(); g.matteOn = false;
        g.cropDepth.Stop(); g.cropModel.clear();
        StartDepth();   // the AI model's GPU session went with it
        g.metric.Stop();
        UpdateRealDepth(false);
        UpdateSoft(false);
        if (was && IsWindow(t)) Start3D(t);
        Notify(L"The graphics driver reset. 3D is back on.");
    }

    // The built-in weave, redone at every screen refresh (not only when the game
    // makes a new frame), so the 3D follows your eyes smoothly, as Stereo Loom does.
    // How fast the game's screen refreshes (Hz), 0 if unknown.
    double RefreshHz(HWND w)
    {
        MONITORINFOEXW mi{};
        mi.cbSize = sizeof(mi);
        HMONITOR mon = MonitorFromWindow(w ? w : GetDesktopWindow(), MONITOR_DEFAULTTONEAREST);
        if (!mon || !GetMonitorInfoW(mon, &mi)) return 0.0;
        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        if (!EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) || dm.dmDisplayFrequency <= 1) return 0.0;
        return (double)dm.dmDisplayFrequency;
    }

    void PacingWeave(bool duringWork)
    {
        LARGE_INTEGER now, qf;
        QueryPerformanceCounter(&now);
        QueryPerformanceFrequency(&qf);
        auto& p = g.pace;
        if (!p.start) { p.start = now.QuadPart; const double hz = RefreshHz(g.target); p.refreshMs = hz > 0 ? 1000.0 / hz : 0.0; }
        if (p.last && p.refreshMs > 0)
        {
            const double ms = 1000.0 * double(now.QuadPart - p.last) / double(qf.QuadPart);
            if (ms < 250.0)   // longer: a pause (game not in front), not a miss
            {
                const int slots = (int)std::floor(ms / p.refreshMs + 0.5);
                if (slots > 1) p.missed += (unsigned)(slots - 1);
            }
        }
        p.last = now.QuadPart;
        ++p.woven;
        if (duringWork) ++p.duringWork;
        if (g.outSeq != p.seq)
        {
            if (p.seq && p.hold) { ++p.held[std::min(6u, p.hold)]; ++p.frames; }
            p.seq = g.outSeq;
            p.hold = 0;
        }
        ++p.hold;
    }

    void PacingLog()
    {
        auto& p = g.pace;
        LARGE_INTEGER now, qf;
        QueryPerformanceCounter(&now);
        QueryPerformanceFrequency(&qf);
        if (p.start && p.woven > 0)
        {
            const double secs = double(now.QuadPart - p.start) / double(qf.QuadPart);
            const double hz = p.refreshMs > 0 ? 1000.0 / p.refreshMs : 0.0;
            std::string held;
            const char* names[7] = { "", "1", "2", "3", "4", "5", "6+" };
            for (int i = 1; i <= 6; ++i)
                if (p.held[i] && p.frames)
                {
                    char t[32];
                    snprintf(t, sizeof(t), "%s%s x %.0f%%", held.empty() ? "" : ", ", names[i], 100.0 * p.held[i] / p.frames);
                    held += t;
                }
            Log("Pacing (%.0f s, %.0f Hz): %u weaves, %u of them during frame work, %u refreshes missed; %u game frames held for %s weaves",
                secs, hz, p.woven, p.duringWork, p.missed, p.frames, held.empty() ? "-" : held.c_str());
        }
        const unsigned seq = p.seq, hold = p.hold;
        p = std::remove_reference_t<decltype(p)>{};
        p.seq = seq; p.hold = hold;
    }

    void PresentDirect(bool duringWork = false)
    {
        if (!g.active || !g.direct || !g.directFrame) return;
        g.lastPresentTick = GetTickCount();
        // Only while the game is in front: the 3D window sits on top of
        // everything, so it steps aside (and the lens goes 2D) when you
        // switch to something else.
        HWND fg = GetForegroundWindow();
        RECT area{};
        // "In front" also counts any other window of the game's own program
        // (some games, DOOM: The Dark Ages among them, move the focus to
        // another of their windows when you click) and the 3D window itself.
        DWORD fgPid = 0, gamePid = 0;
        if (fg) GetWindowThreadProcessId(fg, &fgPid);
        GetWindowThreadProcessId(g.target, &gamePid);
        bool front = fg == g.target || fg == g.hwnd || (fg && fg == g.sliders.Window()) || (fg && fg == g.stats.Window()) ||
                     (fg && fg == g.sr.Window()) || (fgPid && fgPid == gamePid && !SeparateMainWindow(fg));
        // Windows' own stand-in while the focus changes hands ("ForegroundStaging",
        // which some fullscreen games leave in front for good after a click), or
        // no window at all: nothing really changed, so keep things as they were.
        if (!front)
        {
            wchar_t cls[64] = L"";
            if (fg) GetClassNameW(fg, cls, 64);
            if (!fg || wcscmp(cls, L"ForegroundStaging") == 0) front = g.wasFront;
            // Some games hand the focus to odd system windows (the task switcher
            // host, for one) and leave it there while you keep playing. What
            // matters is whether anything is really drawn over the game, so
            // check that instead.
            else if (!IsIconic(g.target) && ClientScreenRect(g.target, area) && !GameCovered(g.target, area)) front = true;
        }
        g.wasFront = front;
        if (front && ClientScreenRect(g.target, area) && !IsIconic(g.target))
        {
            LARGE_INTEGER t0, t1, qf;
            QueryPerformanceFrequency(&qf);
            QueryPerformanceCounter(&t0);
            // (Not timed inside the frame's work: its own GPU timer is running then.)
            if (!duringWork) g.weaveTimer.Begin(g.renderer.Context());
            // The TV menu and caption go into the picture itself (a window over the 3D output makes
            // Windows blend the two at every refresh, which costs refreshes). Not in the middle of
            // the frame's own work: that has the graphics pipeline set up for itself.
            g.tv.SetEmbedded(true);
            g.caption.SetEmbedded(true);
            if (!duringWork)
            {
                const unsigned tvSeq = g.tv.Seq(), capSeq = g.caption.Seq();
                if (tvSeq != g.ovTvSeq || capSeq != g.ovCapSeq || !EqualRect(&area, &g.ovArea))
                {
                    std::vector<ScreenOverlay> over;
                    ScreenOverlay o;
                    if (g.caption.Grab(o.px, o.rect, o.alpha)) over.push_back(std::move(o));
                    ScreenOverlay m;
                    if (g.tv.Grab(m.px, m.rect, m.alpha)) over.push_back(std::move(m));
                    g.renderer.SetOverlays(over, area);
                    g.ovTvSeq = tvSeq; g.ovCapSeq = capSeq; g.ovArea = area;
                }
                g.renderer.Compose(g.outSeq);
            }
            Step("Leia weave and show (SR present)");
            // 2D mode: the plain picture with the lens in 2D; otherwise the eye-tracked 3D weave.
            const bool shown = g.cfg.mode2d ? g.sr.Present2D(area, g.renderer.ShownSrv())
                                            : g.sr.Present(area, g.renderer.Shown(), g.renderer.ShownSrv(), g.renderer.EyeWidth() * 2, g.renderer.EyeHeight());
            Step("after the Leia weave");
            if (!duringWork)
            {
                g.weaveTimer.Mark(g.renderer.Context(), 0);
                g.weaveTimer.End(g.renderer.Context());
            }
            if (shown) PacingWeave(duringWork);
            g.vsyncOwed = !shown;
            QueryPerformanceCounter(&t1);
            g.msShow += 1000.0 * double(t1.QuadPart - t0.QuadPart) / double(qf.QuadPart);
            ++g.weaves;
            if (shown)
            {
                if (!g.directShown) Log("Output: weaving %u x %u per eye", g.renderer.EyeWidth(), g.renderer.EyeHeight());
                g.directShown = true;
            }
        }
        else
        {
            // (The 3D picture isn't on the screen: the menu and caption are windows again.)
            g.tv.SetEmbedded(false);
            g.caption.SetEmbedded(false);
            g.ovTvSeq = g.ovCapSeq = ~0u;
            g.vsyncOwed = true;
            g.pace.last = 0;   // a pause, not missed refreshes
            if (g.directShown)
            {
                wchar_t cls[96] = L"";
                if (fg) GetClassNameW(fg, cls, 96);
                Log("Output: 3D steps aside, %s is in front (class %s)",
                    fg ? Narrow(WindowTitle(fg)).c_str() : "nothing", Narrow(cls).c_str());
                if (g_coveredBy)
                {
                    wchar_t cc[96] = L"";
                    GetClassNameW(g_coveredBy, cc, 96);
                    Log("  covered by: %s (class %s)", Narrow(WindowTitle(g_coveredBy)).c_str(), Narrow(cc).c_str());
                }
                Step("Leia 3D window stepping aside (SR hide)");
                g.sr.Hide();
                Step("after SR hide");
                g.directShown = false;
            }
        }
    }

    // AI gap fill: its shaders and trained weights (the menu item is greyed out without them).
    void LoadGapNet()
    {
        g.renderer.LoadGapNet(g.dir + L"\\shaders\\gapnet.hlsl", g.dir + L"\\models\\gapnet.bin");
    }

    // From inside the renderer's work on a new frame: if a screen refresh has
    // come due, weave the last finished picture now rather than after the frame
    // (which used to miss about one refresh in seven when a frame took 5-6 ms).
    void WeaveIfDue()
    {
        if (g.inYield || !g.active || !g.direct || !g.directFrame || !g.sr.FrameWaitable()) return;
        if (WaitForSingleObject(g.sr.FrameWaitable(), 0) != WAIT_OBJECT_0) return;
        const char* step = g_step.load(std::memory_order_relaxed);
        g.inYield = true;
        PresentDirect(true);
        g.inYield = false;
        Step(step);
    }

    // A window covering its whole monitor (fullscreen, exclusive or borderless).
    bool FillsItsScreen(HWND h)
    {
        RECT r{};
        if (!GetWindowRect(h, &r)) return false;
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (!GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi)) return false;
        return r.left <= mi.rcMonitor.left && r.top <= mi.rcMonitor.top && r.right >= mi.rcMonitor.right && r.bottom >= mi.rcMonitor.bottom;
    }

    void Tick()
    {
        if (g.capture.Closed() || !IsWindow(g.target))
        {
            Stop3D(L"The game window closed. 3D off.");
            return;
        }

        if (g.depth.Failed() && !g.warnedDepthFail)
        {
            g.warnedDepthFail = true;
            Notify(L"The depth model failed to load, so the picture stays 2D. See the log (tray menu).", true);
        }

        ID3D11Texture2D* tex = nullptr;
        UINT cw = 0, ch = 0;
        Step("taking the game's picture (capture)");
        if (!g.capture.AcquireLatest(&tex, cw, ch))
        {
            // Not one picture in 5 s from a window that fills its screen:
            // most likely exclusive fullscreen, which Windows won't let
            // anything capture. Say so instead of silently staying 2D.
            if (!g.framesSinceStart && !g.warnedNoFrames && GetTickCount() - g.captureStart > 5000 && FillsItsScreen(g.target))
            {
                g.warnedNoFrames = true;
                Log("Capture: no frames in 5 s from a fullscreen window (exclusive fullscreen?)");
                Notify(L"No picture from \"" + WindowTitle(g.target) + L"\". If it's in exclusive fullscreen, switch the game to "
                       L"borderless (or windowed) fullscreen in its display settings: Windows can't capture exclusive fullscreen.", true);
            }
            return;
        }
        ++g.framesSinceStart;

        // The game isn't in front (the 3D has stepped aside), or it's minimised:
        // nothing is shown, so skip the work and leave the GPU to everything else.
        const bool aside = (g.direct && g.directFrame && !g.wasFront) || IsIconic(g.target) || (!g.direct && LoomAside());
        if (aside != g.paused)
        {
            g.paused = aside;
            Log(aside ? "Paused: the game isn't in front, so no 3D work" : "Resumed");
        }
        if (aside)
        {
            tex->Release();
            g.capture.ReleaseFrame();
            return;
        }

        // Use only the window's inside: the capture includes the title bar and
        // frame, but Stereo Loom draws over the inside. (A fullscreen game's
        // inside is the whole frame.)
        UINT cx = 0, cy = 0, cwid = cw, chgt = ch;
        RECT ext{}, inside{};
        if (SUCCEEDED(DwmGetWindowAttribute(g.target, DWMWA_EXTENDED_FRAME_BOUNDS, &ext, sizeof(ext))) &&
            ClientScreenRect(g.target, inside))
        {
            const long ox = inside.left - ext.left, oy = inside.top - ext.top;
            const long iw = inside.right - inside.left, ih = inside.bottom - inside.top;
            if (ox >= 0 && oy >= 0 && iw > 16 && ih > 16 && ox + iw <= (long)cw && oy + ih <= (long)ch)
            {
                cx = (UINT)ox; cy = (UINT)oy; cwid = (UINT)iw; chgt = (UINT)ih;
            }
        }
        ID3D11ShaderResourceView* game = (g.cfg.gameDepth && !g.sbs) ? g.gameDepth.Poll(g.renderer.Device(), g.target) : nullptr;
        if (!g.gameDepthNotified && (game || g.gameDepth.Failed()))
        {
            g.gameDepthNotified = true;
            if (game) Notify(L"Using the game's own depth (exact 3D, no AI).");
            else Notify(L"The ReShade add-on is running but the depth sharing didn't work, so AI depth is used. See ReShade.log.", true);
        }
        g.cfg.halfWidthEyes = g.direct;
        if (g.cfg.realDepth)
        {
            g.metric.Poll();
            RECT ar{};
            g.cfg.outputWidthMm = ClientScreenRect(g.target, ar) ? (float)(ar.right - ar.left) * MmPerPixel(g.target) : 0.0f;
        }
        LARGE_INTEGER t0, t1, qf;
        QueryPerformanceFrequency(&qf);
        QueryPerformanceCounter(&t0);
        Step("making the 3D picture (renderer)");
        const bool ok = g.renderer.ProcessFrame(tex, cx, cy, cwid, chgt, g.depth, g.cfg, g.showDepth, game, g.sbs);
        Step("after the 3D picture");
        QueryPerformanceCounter(&t1);
        g.msRender += 1000.0 * double(t1.QuadPart - t0.QuadPart) / double(qf.QuadPart);
        tex->Release();
        g.capture.ReleaseFrame();

        if (!ok)
        {
            if (g.renderer.DeviceLost()) RecoverDevice();
            return;
        }
        if (g.cfg.collectFrames && !g.sbs) CollectTrainingFrame();
        if (g.cfg.trEnabled)
        {
            // This game's read area (tr_region) and name (for its glossary terms), when they change.
            static std::wstring region = L"-";
            static HWND gameWnd = nullptr;
            if (g.cfg.trRegion != region)
            {
                region = g.cfg.trRegion;
                const auto r = Config::ParseRects(region);
                if (r.empty()) g.live.SetRegion(false);
                else g.live.SetRegion(true, r[0].x, r[0].y, r[0].x + r[0].w, r[0].y + r[0].h);
            }
            if (g.target != gameWnd) { gameWnd = g.target; g.live.SetGame(gameWnd ? ExeName(gameWnd) : L""); }
            g.live.Tick(g.renderer, g.cfg, g.target, g.caption);
        }
        if (g.direct)
        {
            g.directFrame = true;   // a new picture: shown at the next screen refresh
            ++g.outSeq;
            if (!g.sr.FrameWaitable()) PresentDirect();   // first one makes the swap chain
        }
        else if (g.renderer.SharedHandle() != g.published)
        {
            // Stereo Loom places a new sender's picture over the window that was
            // last in front (Windows 11 hides the details it would use to find
            // the sender itself). So the first send waits until the game has
            // been in front for a moment: then the 3D fills the game's screen.
            if (!g.published)
            {
                const DWORD t = GetTickCount();
                if ((int)(g.publishNotBefore - t) > 0) return;
                if (GetForegroundWindow() != g.target)
                {
                    g.fgSince = 0;
                    if (!g.waitNotified)
                    {
                        g.waitNotified = true;
                        Notify(L"Click on the window (or Alt+Tab to it) and the 3D will start.");
                    }
                    return;
                }
                if (!g.fgSince) g.fgSince = t;
                if (t - g.fgSince < 400) return;
            }
            if (g.katanga.Publish(g.renderer.SharedHandle()))
            {
                g.published = g.renderer.SharedHandle();
                Log("Output: sending %u x %u per eye to Stereo Loom (Katanga)", g.renderer.EyeWidth(), g.renderer.EyeHeight());
            }
            else
            {
                Log("Output: could not create the Katanga mapping (error %lu)", GetLastError());
            }
        }

        ++g.frames;
        const DWORD now = GetTickCount();
        if (!g.direct && now - g.anchorTick >= 250)   // keep the anchor on the window as it moves
        {
            g.anchorTick = now;
            ShowAnchor(g.target);
        }
        if (now - g.fpsTick >= 1000)
        {
            const float secs = (float)(now - g.fpsTick) / 1000.0f;
            const unsigned results = g.depth.Results();
            g.fps = g.frames / secs;
            const float depthRate = (results - g.depthCount) / secs;
            g.depthCount = results;
            const unsigned cropResults = g.cropDepth.Results();
            const float cropRate = g.cfg.cropPass && !g.cropModel.empty() ? (cropResults - g.cropCount) / secs : 0.0f;
            g.cropCount = cropResults;
            const unsigned matteResults = g.matte.Results();
            const float matteRate = g.matteOn ? (matteResults - g.matteCount) / secs : 0.0f;
            g.matteCount = matteResults;
            // GPU time: StereoForge's own stages (timestamps), the weave, and the
            // models (their run time, on the same card).
            GpuTimer& gt = g.renderer.Timer();
            gt.Poll(g.renderer.Context());
            g.weaveTimer.Poll(g.renderer.Context());
            const bool aiDepth = !g.sbs && !g.gameDepth.Live();
            // ms of GPU per second: the average per frame times how many frames there really were
            // (not every frame gets timed)
            const float gFrame = gt.Have() ? gt.TotalMs() * (float)g.fps : 0.0f;
            const float gWeave = g.weaveTimer.Have() ? g.weaveTimer.TotalMs() * (g.weaves / (float)secs) : 0.0f;
            const float gDepth = aiDepth ? (float)g.depth.AverageMs() * depthRate : 0.0f;
            const float gCrop = aiDepth ? (float)g.cropDepth.AverageMs() * cropRate : 0.0f;
            const float gMetric = aiDepth && g.metric.Running() && g.metric.Have() ? (float)g.metric.MetricMs() / g.cfg.realDepthEvery : 0.0f;
            const float gMatte = aiDepth ? (float)g.matte.AverageMs() * matteRate : 0.0f;
            const float gAll = gFrame + gWeave + gDepth + gCrop + gMetric + gMatte;
            const double perRender = g.frames ? g.msRender / g.frames : 0, perShow = g.weaves ? g.msShow / g.weaves : 0;
            const float weaveRate = g.weaves / secs;
            g.msRender = g.msShow = 0;
            g.weaves = 0;
            g.frames = 0;
            g.fpsTick = now;
            if (g.direct && g.statTicks % 10 == 9) PacingLog();
            if (++g.statTicks % 2 == 0)
            {
                Log("  per frame: StereoForge %.1f ms; weave + show %.1f ms, %.0f times/s", perRender, perShow, weaveRate);
                if (g.sbs) Log("%.0f fps, the game's own side-by-side 3D", g.fps);
                else if (g.gameDepth.Live()) Log("%.0f fps, game depth", g.fps);
                else Log("%.0f fps, depth %.0f updates/s, depth model %.1f ms", g.fps, depthRate, g.depth.AverageMs());
                if (gt.Have())
                    Log("  GPU: about %.0f%% of the card - frame %.2f ms x %.0f/s (shrink %.2f, depth in %.2f, edges %.2f + %.2f, steady/soft %.2f, eyes %.2f), "
                        "weave %.2f ms, depth model %.0f%%, close-up %.0f%%, real-world %.0f%%",
                        gAll / 10.0f, gt.TotalMs(), g.fps, gt.Ms(Renderer::GT_SHRINK), gt.Ms(Renderer::GT_DEPTHIN),
                        gt.Ms(Renderer::GT_UPSAMPLE), gt.Ms(Renderer::GT_EDGES), gt.Ms(Renderer::GT_STEADY), gt.Ms(Renderer::GT_EYES),
                        g.weaveTimer.TotalMs(), gDepth / 10.0f, gCrop / 10.0f, gMetric / 10.0f);
                if (gMatte > 0.0f) Log("  GPU: soft hair edges (MODNet) %.1f ms x %.0f/s = %.0f%%", g.matte.AverageMs(), matteRate, gMatte / 10.0f);
            }
            if (g.stats.Visible())
            {
                wchar_t t[2000], outLine[200], gpuLine[600];
                if (!gt.Have()) wcscpy_s(gpuLine, L"measuring...");
                else
                {
                    wchar_t models[200] = L"";
                    if (aiDepth)
                    {
                        swprintf_s(models, L"\n  depth model %.1f ms x %.0f/s = %.0f%%", g.depth.AverageMs(), depthRate, gDepth / 10.0f);
                        if (gCrop > 0.0f)
                            swprintf_s(models + wcslen(models), 200 - wcslen(models), L", close-up %.0f%%", gCrop / 10.0f);
                        if (gMetric > 0.0f)
                            swprintf_s(models + wcslen(models), 200 - wcslen(models), L", real-world %.0f%%", gMetric / 10.0f);
                        if (gMatte > 0.0f)
                            swprintf_s(models + wcslen(models), 200 - wcslen(models), L", soft edges %.0f%%", gMatte / 10.0f);
                    }
                    swprintf_s(gpuLine,
                        L"about %.0f%% of the card's time\n"
                        L"  frame %.2f ms x %.0f/s = %.0f%%: shrink %.2f, depth in %.2f,\n"
                        L"  edges %.2f + %.2f, steady edges + soft hair %.2f, 3D eyes %.2f\n"
                        L"  Leia weave %.2f ms x %.0f/s = %.0f%%%ls",
                        gAll / 10.0f, gt.TotalMs(), g.fps, gFrame / 10.0f,
                        gt.Ms(Renderer::GT_SHRINK), gt.Ms(Renderer::GT_DEPTHIN), gt.Ms(Renderer::GT_UPSAMPLE), gt.Ms(Renderer::GT_EDGES),
                        gt.Ms(Renderer::GT_STEADY), gt.Ms(Renderer::GT_EYES),
                        g.weaveTimer.TotalMs(), weaveRate, gWeave / 10.0f, models);
                }
                if (g.direct)
                    swprintf_s(outLine, L"built-in, %u x %u per eye\n         woven %.0f times/s, %.1f ms each%ls",
                               g.renderer.EyeWidth(), g.renderer.EyeHeight(), weaveRate, perShow,
                               g.directShown ? L"" : L" (stepped aside)");
                else wcscpy_s(outLine, L"Stereo Loom");
                const std::wstring exe = ExeName(g.target);
                std::wstring depthLine;
                wchar_t d[200];
                if (g.sbs) depthLine = L"the game's own side-by-side 3D (no depth needed)";
                else if (g.gameDepth.Live()) depthLine = L"the game's own (ReShade add-on), exact";
                else
                {
                    swprintf_s(d, L"AI, %ls\n         %.0f updates/s, model %.1f ms each", g.modelLabel.c_str(), depthRate, g.depth.AverageMs());
                    depthLine = d;
                }
                wchar_t eyesLine[120];
                if (g.cfg.dominantEye == 0) wcscpy_s(eyesLine, L"even split, no dominant eye");
                else
                {
                    const float dom = g.abEven ? 0.5f : g.cfg.dominance;
                    swprintf_s(eyesLine, L"%ls dominant, %.0f%% of the 3D on the %ls%ls",
                               g.cfg.dominantEye == 1 ? L"left" : L"right", dom * 100.0f,
                               g.cfg.dominantEye == 1 ? L"right" : L"left", g.abEven ? L" (A/B: 50/50)" : L"");
                }
                wchar_t softLine[120];
                if (!g.cfg.softEdges) wcscpy_s(softLine, L"off");
                else if (g.gameDepth.Live()) wcscpy_s(softLine, L"not needed (exact game depth)");
                else if (!g.matteOn) wcscpy_s(softLine, L"model not downloaded");
                else if (g.matte.Failed()) wcscpy_s(softLine, L"the matting model failed (see the log)");
                else if (g.renderer.SoftActive()) swprintf_s(softLine, L"on, %.1f ms x %.0f/s", g.matte.AverageMs(), matteRate);
                else wcscpy_s(softLine, L"waiting for the matte");
                wchar_t cropLine[160];
                if (!g.cfg.cropPass) wcscpy_s(cropLine, L"off");
                else if (g.gameDepth.Live()) wcscpy_s(cropLine, L"not needed (exact game depth)");
                else if (g.cropDepth.Failed()) wcscpy_s(cropLine, L"the second run failed (see the log)");
                else if (g.renderer.CropActive())
                    swprintf_s(cropLine, L"on, crop %.0f%%, every %d, agreement %.2f, %.1f ms", g.cfg.cropSize * 100.0f,
                               g.cfg.cropEvery, g.renderer.CropAgreement(), g.cropDepth.AverageMs());
                else swprintf_s(cropLine, L"waiting (%u didn't fit)", g.renderer.CropRejected());
                wchar_t realLine[200];
                if (!g.cfg.realDepth) wcscpy_s(realLine, L"off");
                else if (g.gameDepth.Live()) wcscpy_s(realLine, L"not needed (exact game depth)");
                else if (!g.metric.Running()) wcscpy_s(realLine, L"model not downloaded");
                else if (g.metric.Failed()) wcscpy_s(realLine, L"the metric model failed (see the log)");
                else if (!g.metric.Have()) swprintf_s(realLine, L"calibrating... (%u didn't fit)", g.metric.Rejected());
                else
                {
                    const float gain = g.renderer.RealDepthGain();
                    swprintf_s(realLine, L"on, %.0f s ago (agreement %.2f)\n         %.0f%% of the slider's depth%ls, metric model %.0f ms",
                               g.metric.SecondsSinceFit(), g.metric.Quality(), gain * 100.0f,
                               gain >= 0.999f ? L" (a deep scene)" : L" (a shallow scene)", g.metric.MetricMs());
                }
                wchar_t trainLine[96];
                if (g.cfg.collectFrames || Training::Saved())
                    swprintf_s(trainLine, L"%ls, %d saved (%d with game depth), %d duplicates left out",
                               g.cfg.collectFrames ? L"collecting" : L"stopped", Training::Saved(), Training::WithDepth(), Training::Skipped());
                else wcscpy_s(trainLine, L"off");
                swprintf_s(t,
                    L"Game:    %ls\n"
                    L"Program: %ls%ls\n"
                    L"Game frames: %.0f a second\n"
                    L"Depth:   %ls\n"
                    L"StereoForge per frame: %.1f ms\n"
                    L"Output:  %ls\n"
                    L"3D: depth %.2f%%, pop-out %.0f%%%ls, close-up %.0f%%\n"
                    L"Eyes:    %ls\n"
                    L"Depth follows movement: %ls\n"

                    L"Mode:    %ls\n"
                    L"Steadier edges: %ls\n"
                    L"Soft hair edges: %ls\n"
                    L"Real-world depth: %ls\n"
                    L"Close-up depth: %ls\n"
                    L"Training frames: %ls\n"
                    L"GPU: %ls",
                    WindowTitle(g.target).substr(0, 44).c_str(),
                    exe.c_str(), g.profile.empty() ? L" (main settings)" : L" (its own settings)",
                    g.fps, depthLine.c_str(), perRender,
                    outLine,
                    g.cfg.strength * 100.0f, (1.0f - g.renderer.Convergence(g.cfg)) * 100.0f,
                    g.renderer.AutoConvActive() ? L" (auto)" : g.cfg.autoConvergence ? L" (auto: waiting for depth)" : L"", g.cfg.gunPop * 100.0f,
                    eyesLine,
                    g.renderer.MotionCompActive() ? L"on" : !g.cfg.motionComp ? L"off" : g.gameDepth.Live() ? L"not needed (exact game depth)" : L"waiting for depth",
                    g.cfg.mode == 1 ? L"game" : g.cfg.mode == 2 ? L"video" : g.cfg.mode == 3 ? (g_modeVideo ? L"auto (video now)" : L"auto (game now)") : L"custom",
                    g.renderer.SteadyActive() ? L"on" : !g.cfg.steadyEdges ? L"off" : g.gameDepth.Live() ? L"not needed (exact game depth)" : L"waiting for depth",
                    softLine,
                    realLine, cropLine, trainLine, gpuLine);
                g.stats.SetText(t);
            }
            UpdateTooltip();
        }
    }

    // ---- The bench: saved pictures through the real 3D path, both eyes to PNGs.
    // StereoForge.exe --bench <picture or folder> <output folder> [options]
    //   --frames N      frames per picture (default 24): the depth, close-up and
    //                   matte models finish and the steadying settles
    //   --cpu           the models on the CPU (no DirectML), e.g. under Wine
    //   --mode M        video (default), game, or keep (as the settings file says)
    //   --set key=value a setting, after the mode (any number of them)
    //   --shaders DIR   stereo.hlsl and gapnet.hlsl from another folder
    //   --ini FILE      another settings file (never written to)
    //   --full-eyes     each eye at the picture's full width (Stereo Loom output)
    //                   instead of half (the built-in weave, as captures are)
    //   --dump          also the in-between steps: <name>_x_*.png
    //   --model-depth   the depth model's own depth even where a saved one is
    //                   beside the picture (<name>_depth.png, used by default)
    //   --depth16       only the depth map, as a 16-bit <name>_depth16.png (training labels)
    //   --gap-model F   another AI gap fill model from the models folder (a name
    //                   like gapnet_movie.bin, no folders), to compare models
    //   --sequence      the pictures are consecutive video frames (<clip>_<number>.png):
    //                   nothing is reset between frames of one clip, each frame is shown
    //                   for its share of a 60 Hz display at --fps (default 24) in real time
    //                   while the models run at their own pace, as in playback, and every
    //                   frame is saved. For flicker and the steadying passes, which a
    //                   single still can't show. Settings: <clip>_set.txt.
    // Pictures: <name>_src.png (saved with every capture), or any PNG/JPEG; a
    // capture's <name>_3d.png gives its left eye, stretched back to full width.
    // A picture's own settings can go in <name>_set.txt beside it (key = value).
    // Writes <output>\<name>_3d.png and _depth.png, and bench.log.
    int BenchMain(int argc, wchar_t** argv)
    {
        std::wstring in = argc > 2 ? argv[2] : L"", out = argc > 3 ? argv[3] : L"", shaderDir, ini, mode = L"video", gapModel = L"gapnet.bin";
        int frames = 24, fps = 24;
        bool cpu = false, useSaved = true, fullEyes = false, dump = false, depth16 = false, sequence = false;
        std::vector<std::pair<std::wstring, std::wstring>> sets;
        for (int i = 4; i < argc; ++i)
        {
            const std::wstring a = argv[i];
            const bool more = i + 1 < argc;
            if (a == L"--frames" && more) frames = std::max(3, _wtoi(argv[++i]));
            else if (a == L"--cpu") cpu = true;
            else if (a == L"--model-depth") useSaved = false;
            else if (a == L"--full-eyes") fullEyes = true;
            else if (a == L"--dump") dump = true;
            else if (a == L"--depth16") depth16 = true;
            else if (a == L"--sequence") sequence = true;
            else if (a == L"--fps" && more) fps = std::clamp(_wtoi(argv[++i]), 1, 60);
            else if (a == L"--mode" && more) mode = argv[++i];
            else if (a == L"--shaders" && more) shaderDir = argv[++i];
            else if (a == L"--gap-model" && more)
            {
                gapModel = argv[++i];
                if (gapModel.find_first_of(L"\\/:") != std::wstring::npos || gapModel.find(L"..") != std::wstring::npos)
                    gapModel = L"gapnet.bin";   // a plain name in the models folder only
            }
            else if (a == L"--ini" && more) ini = argv[++i];
            else if (a == L"--set" && more)
            {
                const std::wstring kv = argv[++i];
                const size_t eq = kv.find(L'=');
                if (eq != std::wstring::npos) sets.push_back({ kv.substr(0, eq), kv.substr(eq + 1) });
            }
        }
        if (in.empty() || out.empty()) return 1;
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        CreateDirectoryW(out.c_str(), nullptr);
        g.dir = ExeDir();
        g.logPath = out + L"\\bench.log";
        LogInit(g.logPath);
        Log("StereoForge v59p bench: %s -> %s", Narrow(in).c_str(), Narrow(out).c_str());
        if (shaderDir.empty()) shaderDir = g.dir + L"\\shaders";
        g.shaderPath = shaderDir + L"\\stereo.hlsl";
        g.cfgPath = ini.empty() ? g.dir + L"\\StereoForge.ini" : ini;
        if (!g.base.Load(g.cfgPath)) Log("Bench: no settings file; defaults");
        g.cfg = g.base;
        if (mode == L"video") g.cfg.ApplyMode(true);
        else if (mode == L"game") g.cfg.ApplyMode(false);
        for (const auto& kv : sets)
            if (!g.cfg.Set(kv.first, kv.second)) Log("Bench: %s isn't a setting", Narrow(kv.first).c_str());
            else Log("Bench: %s = %s", Narrow(kv.first).c_str(), Narrow(kv.second).c_str());
        g.cfg.halfWidthEyes = !fullEyes;   // as on the Odyssey with the built-in weave (each eye half the width)
        const Config runCfg = g.cfg;
        DepthEngine::SetCpuOnly(cpu);

        if (!g.renderer.Init(g.cfg.gpuIndex)) { Log("Bench: no Direct3D 11"); return 2; }
        g.renderer.SetNoShare(true);
        g.renderer.SetDumpExtras(dump);
        g.renderer.SetDepthOnly16(depth16);
        if (!g.renderer.LoadShaders(g.shaderPath)) { Log("Bench: shader error: %s", g.renderer.ShaderError().c_str()); return 3; }
        g.renderer.LoadGapNet(shaderDir + L"\\gapnet.hlsl", g.dir + L"\\models\\" + gapModel);
        Log("Bench: AI gap fill model %s", Narrow(gapModel).c_str());
        {
            std::string err;
            if (!DepthEngine::LoadOrt(err)) { Log("Bench: %s", err.c_str()); return 4; }
        }
        g.renderer.SetMetric(&g.metric);
        g.renderer.SetCropEngine(&g.cropDepth);
        g.renderer.SetMatteEngine(&g.matte);
        if (!StartDepth()) return 5;
        UpdateRealDepth(false);
        UpdateSoft(false);
        auto idle = [](DWORD timeoutMs) {
            const DWORD t0 = GetTickCount();
            Sleep(30);
            while ((g.depth.Busy() || g.cropDepth.Busy() || g.matte.Busy()) && GetTickCount() - t0 < timeoutMs) Sleep(10);
        };
        {
            const DWORD t0 = GetTickCount();   // the models loaded and warmed up
            while (!g.depth.Ready() && !g.depth.Failed() && GetTickCount() - t0 < 900000) Sleep(50);
            idle(900000);
            Log("Bench: models ready after %.1f s", (GetTickCount() - t0) / 1000.0);
        }

        // The pictures.
        std::vector<std::wstring> files;
        const DWORD attr = GetFileAttributesW(in.c_str());
        if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY))
        {
            WIN32_FIND_DATAW fd{};
            HANDLE h = FindFirstFileW((in + L"\\*").c_str(), &fd);
            std::vector<std::wstring> all;
            if (h != INVALID_HANDLE_VALUE)
            {
                do if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) all.push_back(fd.cFileName);
                while (FindNextFileW(h, &fd));
                FindClose(h);
            }
            std::sort(all.begin(), all.end());
            auto ends = [](const std::wstring& s, const wchar_t* e) { const size_t n = wcslen(e); return s.size() >= n && _wcsicmp(s.c_str() + s.size() - n, e) == 0; };
            for (const auto& f : all)
            {
                if (!(ends(f, L".png") || ends(f, L".jpg") || ends(f, L".jpeg")) || ends(f, L"_depth.png")) continue;
                if (ends(f, L"_3d.png"))   // a capture: only if its source wasn't saved with it
                {
                    const std::wstring src = f.substr(0, f.size() - 7) + L"_src.png";
                    if (std::find(all.begin(), all.end(), src) != all.end()) continue;
                }
                files.push_back(in + L"\\" + f);
            }
        }
        else files.push_back(in);

        int done = 0;
        std::wstring lastClip;
        for (const auto& path : files)
        {
            UINT w = 0, h = 0;
            std::vector<BYTE> px;
            std::string err;
            if (!ReadImageBgra(path, w, h, px, err)) { Log("Bench: %s: %s", Narrow(path).c_str(), err.c_str()); continue; }
            std::wstring name = path.substr(path.find_last_of(L"\\/") + 1);
            name = name.substr(0, name.find_last_of(L'.'));
            auto cut = [&](const wchar_t* e) { const size_t n = wcslen(e); if (name.size() > n && name.compare(name.size() - n, n, e) == 0) { name.resize(name.size() - n); return true; } return false; };
            if (cut(L"_3d"))
            {
                // A capture's left eye (half the width on the Odyssey), stretched back.
                std::vector<BYTE> full((size_t)w * h * 4);
                for (UINT y = 0; y < h; ++y)
                    for (UINT x = 0; x < w; ++x)
                        memcpy(&full[((size_t)y * w + x) * 4], &px[((size_t)y * w + x / 2) * 4], 4);
                px.swap(full);
                Log("Bench: %s is a capture without its source: its left eye is used", Narrow(name).c_str());
            }
            else cut(L"_src");
            // The capture's saved depth, if there is one beside it: the depth model's
            // own is replaced by it (the same frame exactly, without the model).
            {
                const std::wstring dir = path.substr(0, path.find_last_of(L"\\/") + 1);
                UINT dw = 0, dh = 0;
                std::vector<BYTE> dp;
                std::string derr;
                std::vector<float> dv;
                if (useSaved && GetFileAttributesW((dir + name + L"_depth.png").c_str()) != INVALID_FILE_ATTRIBUTES &&
                    ReadImageBgra(dir + name + L"_depth.png", dw, dh, dp, derr))
                {
                    dv.resize((size_t)dw * dh);
                    for (size_t i = 0; i < dv.size(); ++i) dv[i] = dp[i * 4 + 1] / 255.0f;
                    Log("Bench: %s: its saved depth (%u x %u) is used", Narrow(name).c_str(), dw, dh);
                }
                g.renderer.SetDepthOverride(std::move(dv), dw, dh);
            }

            Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
            D3D11_TEXTURE2D_DESC td{};
            td.Width = w; td.Height = h; td.MipLevels = 1; td.ArraySize = 1;
            td.Format = DXGI_FORMAT_B8G8R8A8_UNORM; td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA init{ px.data(), w * 4, 0 };
            if (FAILED(g.renderer.Device()->CreateTexture2D(&td, &init, tex.GetAddressOf()))) { Log("Bench: no texture for %s", Narrow(name).c_str()); continue; }

            // Settings for this picture alone: <name>_set.txt beside it (key = value
            // lines), on top of the run's own.
            // In a sequence, the clip is the name up to its last '_' (av_00012 -> av).
            const std::wstring clip = sequence && name.find_last_of(L'_') != std::wstring::npos ? name.substr(0, name.find_last_of(L'_')) : name;
            const bool newClip = !sequence || clip != lastClip;
            lastClip = clip;
            {
                g.cfg = runCfg;
                const std::wstring dir = path.substr(0, path.find_last_of(L"\\/") + 1);
                if (FILE* sf = _wfopen((dir + (sequence ? clip : name) + L"_set.txt").c_str(), L"rb"))
                {
                    char line[512];
                    while (fgets(line, sizeof(line), sf))
                    {
                        std::wstring l = Widen(line);
                        const size_t eq = l.find(L'=');
                        if (eq == std::wstring::npos) continue;
                        auto trim = [](std::wstring t) { while (!t.empty() && iswspace(t.back())) t.pop_back(); size_t i = 0; while (i < t.size() && iswspace(t[i])) ++i; return t.substr(i); };
                        const std::wstring k = trim(l.substr(0, eq)), v = trim(l.substr(eq + 1));
                        if (!g.cfg.Set(k, v)) Log("Bench: %s: %s isn't a setting", Narrow(name).c_str(), Narrow(k).c_str());
                    }
                    fclose(sf);
                }
            }
            // Each picture (or each clip, in a sequence) from scratch: nothing carried
            // over from the last one.
            if (newClip)
            {
                g.renderer.ReleaseFrameResources();
                g.depth.ResetHistory();
                g.cropDepth.ResetHistory();
                g.matte.ResetHistory();
            }
            const DWORD t0 = GetTickCount();
            bool ok = true;
            const bool wantSoft = g.cfg.softEdges && g.matte.Ready();
            if (sequence && !newClip)
            {
                // Playback: this frame for its share of a 60 Hz display, in real time,
                // the models working at their own pace in the background.
                const int shows = std::max(1, (int)std::lround(60.0 / fps));
                for (int i = 0; i < shows && ok; ++i)
                {
                    const DWORD f0 = GetTickCount();
                    ok = g.renderer.ProcessFrame(tex.Get(), 0, 0, w, h, g.depth, g.cfg, false);
                    g.renderer.Context()->Flush();
                    const DWORD spent = GetTickCount() - f0;
                    if (spent < 16) Sleep(16 - spent);
                }
            }
            else
            {
                // First until the depth map (and the matte, with soft edges) is in, then
                // the set number of frames: the models' newer results come in, then
                // the steadying settles. (A sequence's first frame: the same, as if the
                // video had been playing.)
                for (int i = 0; i < 80 && ok && !(g.renderer.HasDepth() && (!wantSoft || g.renderer.SoftActive())); ++i)
                {
                    ok = g.renderer.ProcessFrame(tex.Get(), 0, 0, w, h, g.depth, g.cfg, false);
                    g.renderer.Context()->Flush();
                    idle(300000);
                }
                if (!g.renderer.HasDepth()) Log("Bench: %s: no depth map came", Narrow(name).c_str());
                for (int i = 0; i < frames && ok; ++i)
                {
                    ok = g.renderer.ProcessFrame(tex.Get(), 0, 0, w, h, g.depth, g.cfg, false);
                    g.renderer.Context()->Flush();
                    if (i < frames / 2) idle(300000);
                    else Sleep(5);
                }
            }
            if (!ok) { Log("Bench: %s: GPU error", Narrow(name).c_str()); continue; }
            if (!g.renderer.SaveFrame(out + L"\\" + name, err, false)) { Log("Bench: %s: %s", Narrow(name).c_str(), err.c_str()); continue; }
            ++done;
            Log("Bench: %s done in %.1f s (soft %s, close-up %s, steady %s, AI gap %s)", Narrow(name).c_str(), (GetTickCount() - t0) / 1000.0,
                g.renderer.SoftActive() ? "on" : "off", g.renderer.CropActive() ? "on" : "off", g.renderer.SteadyActive() ? "on" : "off",
                g.renderer.GapNetReady() && g.cfg.aiGapFill ? "on" : "off");
        }
        Log("Bench: %d of %u pictures", done, (unsigned)files.size());
        g.depth.Stop(); g.cropDepth.Stop(); g.matte.Stop();
        return done == (int)files.size() && done > 0 ? 0 : 6;
    }

    void AutoAttach()
    {
        if (!g.cfg.autoStart) return;
        const DWORD now = GetTickCount();
        if (now - g.lastSearch < 1000) return;
        g.lastSearch = now;
        HWND h = FindGameWindow();
        if (!h) { g.userStopped = nullptr; return; }
        if (h == g.userStopped) return;
        Start3D(h);
    }
}

// If StereoForge crashes, say where in the log, so it can be fixed. This runs
// in a broken program, so it does as little as possible: no heap, no locks,
// just plain writes to the log file through a handle opened at start-up.
static HANDLE g_crashLog = INVALID_HANDLE_VALUE;
// A crash dump (StereoForge_crash.dmp, next to the log) for real debugging.
// Everything it needs is prepared at start-up: the filter can't safely load
// libraries or allocate.
typedef BOOL(WINAPI* MiniDumpWriteDumpFn)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION,
                                         PMINIDUMP_USER_STREAM_INFORMATION, PMINIDUMP_CALLBACK_INFORMATION);
static MiniDumpWriteDumpFn g_miniDump = nullptr;
static wchar_t g_dumpPath[MAX_PATH] = {};

static void CrashWrite(const char* fmt, ...)
{
    if (g_crashLog == INVALID_HANDLE_VALUE) return;
    char line[1100];   // wvsprintfA writes at most 1024
    va_list ap;
    va_start(ap, fmt);
    int n = wvsprintfA(line, fmt, ap);   // user32's formatter: no C runtime locks
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof(line) - 3) n = (int)sizeof(line) - 3;
    line[n++] = '\r';
    line[n++] = '\n';
    DWORD w = 0;
    WriteFile(g_crashLog, line, (DWORD)n, &w, nullptr);
}

// "module.dll+0x1234" for an address, into buf.
static void ModuleOf(uintptr_t a, char* buf, size_t size)
{
    buf[0] = 0;
    HMODULE mod = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(a), &mod) || !mod)
        return;
    char path[MAX_PATH] = "?";
    GetModuleFileNameA(mod, path, MAX_PATH);
    const char* name = path;
    for (const char* c = path; *c; ++c) if (*c == '\\' || *c == '/') name = c + 1;
    const unsigned long long off = (unsigned long long)(a - (uintptr_t)mod);
    wsprintfA(buf, "%s+0x%08lx%08lx", name, (unsigned long)(off >> 32), (unsigned long)(off & 0xFFFFFFFF));
    (void)size;
}

// The real chain of calls from a thread's registers, unwound frame by frame,
// then which StereoForge code is anywhere on its stack.
static void LogCallChain(CONTEXT c, const char* tag)
{
    char where[MAX_PATH + 40];
    const DWORD64 rsp0 = c.Rsp;
    for (int frame = 0; frame < 40 && c.Rip; ++frame)
    {
        ModuleOf((uintptr_t)c.Rip, where, sizeof(where));
        CrashWrite("%s:   call[%d] %s", tag, frame, where[0] ? where : "(not in any module)");
        DWORD64 base = 0;
        PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(c.Rip, &base, nullptr);
        if (!fn)
        {
            // A leaf function: the return address is on top of the stack.
            MEMORY_BASIC_INFORMATION mbi{};
            if (!c.Rsp || !VirtualQuery(reinterpret_cast<void*>(c.Rsp), &mbi, sizeof(mbi)) || mbi.State != MEM_COMMIT) break;
            c.Rip = *reinterpret_cast<DWORD64*>(c.Rsp);
            c.Rsp += 8;
            continue;
        }
        PVOID handlerData = nullptr;
        DWORD64 establisher = 0;
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, fn, &c, &handlerData, &establisher, nullptr);
    }
    const uintptr_t* sp = reinterpret_cast<const uintptr_t*>(rsp0);
    HMODULE self = GetModuleHandleW(nullptr);
    int found = 0;
    for (int i = 0; i < 4096 && found < 12; ++i)
    {
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(sp + i, &mbi, sizeof(mbi)) || mbi.State != MEM_COMMIT) break;
        HMODULE mod = nullptr;
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(sp[i]), &mod) && mod == self)
        {
            ModuleOf(sp[i], where, sizeof(where));
            CrashWrite("%s:   StereoForge stack[%d] %s", tag, i, where);
            ++found;
        }
    }
}

static LONG WINAPI CrashFilter(EXCEPTION_POINTERS* ep)
{
    char where[MAX_PATH + 40];
    const uintptr_t addr = (uintptr_t)ep->ExceptionRecord->ExceptionAddress;
    ModuleOf(addr, where, sizeof(where));
    CrashWrite("CRASH: exception 0x%08lX at %s, thread %lu", ep->ExceptionRecord->ExceptionCode,
               where[0] ? where : "(not in any module)", GetCurrentThreadId());
    if (ep->ExceptionRecord->NumberParameters >= 2)
        CrashWrite("CRASH: %s address 0x%08lx%08lx", ep->ExceptionRecord->ExceptionInformation[0] ? "writing" : "reading",
                   (unsigned long)((unsigned long long)ep->ExceptionRecord->ExceptionInformation[1] >> 32),
                   (unsigned long)(ep->ExceptionRecord->ExceptionInformation[1] & 0xFFFFFFFF));
    LogCallChain(*ep->ContextRecord, "CRASH");
    FlushFileBuffers(g_crashLog);
    // Then the dump, after the plain-text record, so a failure here loses nothing.
    if (g_miniDump && g_dumpPath[0])
    {
        HANDLE f = CreateFileW(g_dumpPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f != INVALID_HANDLE_VALUE)
        {
            MINIDUMP_EXCEPTION_INFORMATION mei{};
            mei.ThreadId = GetCurrentThreadId();
            mei.ExceptionPointers = ep;
            mei.ClientPointers = FALSE;
            const BOOL ok = g_miniDump(GetCurrentProcess(), GetCurrentProcessId(), f,
                                       (MINIDUMP_TYPE)(MiniDumpWithIndirectlyReferencedMemory | MiniDumpScanMemory | MiniDumpWithThreadInfo),
                                       &mei, nullptr, nullptr);
            CloseHandle(f);
            CrashWrite(ok ? "CRASH: dump written to StereoForge_crash.dmp" : "CRASH: couldn't write the dump file");
            FlushFileBuffers(g_crashLog);
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

// The freeze watchdog (see Step and Beat at the top).
static DWORD g_mainThreadId = 0;
static wchar_t g_freezeDumpPath[MAX_PATH] = {};

static DWORD WINAPI WatchdogThread(void*)
{
    HANDLE mainThread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, g_mainThreadId);
    bool stuck = false;
    unsigned long long stuckSince = 0;
    int dumps = 0;
    for (;;)
    {
        Sleep(1000);
        const unsigned long long beat = g_beat.load(std::memory_order_relaxed);
        if (!beat) continue;
        const unsigned long long now = GetTickCount64();
        if (!stuck && now - beat >= 5000)
        {
            stuck = true;
            stuckSince = beat;
            SYSTEMTIME t;
            GetLocalTime(&t);
            const char* step = g_step.load(std::memory_order_relaxed);
            CrashWrite("%02d:%02d:%02d.%03d  FREEZE: StereoForge has been stuck for 5 s, in: %s", t.wHour, t.wMinute, t.wSecond,
                       t.wMilliseconds, step ? step : "?");
            // Where exactly: the main thread's registers, read while it's held
            // still for a moment, then its chain of calls (it isn't moving anyway).
            if (mainThread)
            {
                CONTEXT c{};
                c.ContextFlags = CONTEXT_FULL;
                bool have = false;
                if (SuspendThread(mainThread) != (DWORD)-1)
                {
                    have = GetThreadContext(mainThread, &c) != FALSE;
                    ResumeThread(mainThread);
                }
                if (have) LogCallChain(c, "FREEZE");
            }
            FlushFileBuffers(g_crashLog);
            // And a dump of every thread, for real debugging (at most 3 a run).
            if (g_miniDump && g_freezeDumpPath[0] && dumps < 3)
            {
                HANDLE f = CreateFileW(g_freezeDumpPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (f != INVALID_HANDLE_VALUE)
                {
                    const BOOL ok = g_miniDump(GetCurrentProcess(), GetCurrentProcessId(), f,
                                               (MINIDUMP_TYPE)(MiniDumpWithIndirectlyReferencedMemory | MiniDumpScanMemory | MiniDumpWithThreadInfo),
                                               nullptr, nullptr, nullptr);
                    CloseHandle(f);
                    ++dumps;
                    CrashWrite(ok ? "FREEZE: dump written to StereoForge_freeze.dmp" : "FREEZE: couldn't write the dump file");
                    FlushFileBuffers(g_crashLog);
                }
            }
        }
        else if (stuck && beat > stuckSince)
        {
            stuck = false;
            SYSTEMTIME t;
            GetLocalTime(&t);
            CrashWrite("%02d:%02d:%02d.%03d  FREEZE: over, StereoForge is running again after %lu s", t.wHour, t.wMinute, t.wSecond,
                       t.wMilliseconds, (unsigned long)((beat - stuckSince) / 1000));
        }
    }
}

static void StartWatchdog()
{
    g_mainThreadId = GetCurrentThreadId();
    Beat();
    if (HANDLE h = CreateThread(nullptr, 64 * 1024, WatchdogThread, nullptr, 0, nullptr))
    {
        SetThreadPriority(h, THREAD_PRIORITY_ABOVE_NORMAL);
        CloseHandle(h);
    }
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int)
{
    SetUnhandledExceptionFilter(CrashFilter);
    {
        int argc = 0;
        wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv && argc > 1 && wcscmp(argv[1], L"--bench") == 0) return BenchMain(argc, argv);
    }
    HANDLE single = CreateMutexW(nullptr, TRUE, L"StereoForge.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS)
    {
        MessageBoxW(nullptr, L"StereoForge is already running (look for its icon in the tray).", L"StereoForge", MB_ICONINFORMATION);
        return 0;
    }

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CaptureGlobalInit();

    g.dir = ExeDir();
    g.cfgPath = g.dir + L"\\StereoForge.ini";
    g.logPath = g.dir + L"\\StereoForge.log";
    g.shaderPath = g.dir + L"\\shaders\\stereo.hlsl";
    LogInit(g.logPath);
    g_crashLog = CreateFileW(g.logPath.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    {
        // Prepared now, used only if StereoForge crashes.
        std::wstring dump = g.logPath;
        const size_t slash = dump.find_last_of(L"\\/");
        dump = (slash == std::wstring::npos ? std::wstring() : dump.substr(0, slash + 1)) + L"StereoForge_crash.dmp";
        if (dump.size() < MAX_PATH) wcscpy_s(g_dumpPath, dump.c_str());
        const std::wstring fdump = dump.substr(0, dump.size() - wcslen(L"StereoForge_crash.dmp")) + L"StereoForge_freeze.dmp";
        if (fdump.size() < MAX_PATH) wcscpy_s(g_freezeDumpPath, fdump.c_str());
        wchar_t sys[MAX_PATH] = {};
        GetSystemDirectoryW(sys, MAX_PATH);
        if (HMODULE dh = LoadLibraryW((std::wstring(sys) + L"\\dbghelp.dll").c_str()))
            g_miniDump = reinterpret_cast<MiniDumpWriteDumpFn>(GetProcAddress(dh, "MiniDumpWriteDump"));
    }
    Log("StereoForge v59p starting in %s (main thread %lu)", Narrow(g.dir).c_str(), GetCurrentThreadId());

    const bool firstRun = !g.base.Load(g.cfgPath);
    if (firstRun) Log("No settings file yet; using defaults");
    SecureKey(g.base);
    if (!g.base.Save(g.cfgPath)) Log("Couldn't write the settings file");   // written out with comments, so it is easy to edit
    StampSettings();
    g.cfg = g.base;
    ApplyTranslator();
    Log("Settings: %u game%s with their own settings", (unsigned)g.base.profiles.size(), g.base.profiles.size() == 1 ? "" : "s");
    g.sr.SetLatency(g.cfg.srLatency);
    g.sr.SetRuntimeFolder(g.cfg.srPath);
    g.idleSince = GetTickCount();

    // A hidden window: it receives the hotkeys and the tray icon's clicks.
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.lpszClassName = L"StereoForgeHidden";
    RegisterClassExW(&wc);
    g.hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"StereoForge", WS_POPUP,
                             0, 0, 0, 0, nullptr, nullptr, inst, nullptr);

    g.nid.cbSize = sizeof(g.nid);
    g.nid.hWnd = g.hwnd;
    g.nid.uID = 1;
    g.nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g.nid.uCallbackMessage = WM_TRAY;
    // StereoForge's own icon, at the tray's size for this screen.
    g.nid.hIcon = static_cast<HICON>(LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                                GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    if (!g.nid.hIcon) g.nid.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wcsncpy_s(g.nid.szTip, L"StereoForge", _TRUNCATE);
    g.trayAdded = Shell_NotifyIconW(NIM_ADD, &g.nid) != FALSE;

    RegisterHotkeys();

    if (!g.renderer.Init(g.cfg.gpuIndex))
    {
        MessageBoxW(nullptr, L"Couldn't start Direct3D 11 on your graphics card. See StereoForge.log.", L"StereoForge", MB_ICONERROR);
        return 1;
    }
    if (!g.renderer.LoadShaders(g.shaderPath))
    {
        MessageBoxW(nullptr, (L"The shaders didn't compile:\n\n" + Widen(g.renderer.ShaderError())).c_str(), L"StereoForge", MB_ICONERROR);
        return 1;
    }
    LoadGapNet();

    {
        std::string err;
        if (!DepthEngine::LoadOrt(err)) Log("Depth: %s", err.c_str());
    }
    g.renderer.SetMetric(&g.metric);
    g.renderer.SetCropEngine(&g.cropDepth);
    g.weaveTimer.Init(g.renderer.Device());
    g.renderer.SetMatteEngine(&g.matte);
    // A 3D monitor? (Leia's runtime comes with the Odyssey 3D Hub and other glasses-free 3D monitors' software.)
    g.sr.SetRuntimeFolder(g.cfg.srPath);
    g.has3D = g.sr.HasRuntime();
    Log(g.has3D ? "3D monitor software found (Leia SR runtime)" : "No 3D monitor software (Leia SR runtime) found: 2D only");
    if (firstRun && !g.has3D)
    {
        // First run on a PC with an ordinary monitor: 2D, with nothing 3D loaded.
        g.cfg.mode2d = g.base.mode2d = true;
        SaveSettings();
    }
    if (g.cfg.mode2d)
    {
        // 2D: no depth model loaded (it loads when 3D is switched on).
        g.depthUnloaded = true;
        Notify(firstRun ? (g.has3D ? L"StereoForge is ready, in 2D mode. Press Ctrl+Alt+3 on a game or video window. Ctrl+Alt+2 switches to 3D."
                                   : L"StereoForge is ready in 2D (no 3D monitor found): press Ctrl+Alt+3 on a game or video window for picture settings, "
                                     L"filters, translation (Ctrl+Alt+L) and karaoke. Ctrl+Alt+N opens the TV menu.")
                        : L"2D mode: press Ctrl+Alt+3 on a game or video window.");
    }
    else if (StartDepth())
        Notify(L"Running on " + g.renderer.AdapterName() + L" with " + g.modelLabel +
               L".\nStart the game; 3D starts by itself, or press Ctrl+Alt+3 on the game.");
    if (!g.cfg.mode2d) { UpdateRealDepth(false); UpdateSoft(false); }
    UpdateTooltip();
    if (g.cfg.showStats) g.stats.Show(inst, nullptr, [] { g.cfg.showStats = false; SaveSettings(); });

    g.renderer.SetYield([] { WeaveIfDue(); });
    SetTimer(g.hwnd, kBeatTimer, 1000, nullptr);
    StartWatchdog();
    while (g.running)
    {
        Beat();
        Step("waiting for the next frame");
        HANDLE waits[2];
        DWORD n = 0, vsyncIndex = MAXDWORD;
        if (g.active && g.capture.FrameEvent()) waits[n++] = g.capture.FrameEvent();
        if (g.active && g.direct && g.directFrame && g.sr.FrameWaitable() && !g.vsyncOwed) { vsyncIndex = n; waits[n++] = g.sr.FrameWaitable(); }
        else if (g.testPattern && g.sr.FrameWaitable()) { vsyncIndex = n; waits[n++] = g.sr.FrameWaitable(); }
        const DWORD r = MsgWaitForMultipleObjectsEx(n, n ? waits : nullptr, (g.active || g.testPattern) ? 50 : 500, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        bool refresh = vsyncIndex != MAXDWORD && r == WAIT_OBJECT_0 + vsyncIndex;

        Beat();
        Step("handling window messages");
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            if (msg.message == WM_QUIT) g.running = false;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!g.running) break;

        // The settings file edited by hand (in Notepad...): use it straight away,
        // so a later hotkey or slider doesn't save over the edit.
        if (GetTickCount() - g.stampCheck >= 1000)
        {
            g.stampCheck = GetTickCount();
            WIN32_FILE_ATTRIBUTE_DATA fa{};
            if (GetFileAttributesExW(g.cfgPath.c_str(), GetFileExInfoStandard, &fa) &&
                CompareFileTime(&fa.ftLastWriteTime, &g.cfgStamp) != 0)
            {
                Log("The settings file was changed outside StereoForge: reloading it");
                ReloadSettings(true);
            }
            if (g.renderer.DeviceLost()) RecoverDevice();
            // A long time with 3D off: give the model's graphics memory back.
            if (!g.active && !g.testPattern && !g.depthUnloaded && g.cfg.idleUnloadMinutes > 0 && g.depth.Ready() &&
                GetTickCount() - g.idleSince >= (DWORD)g.cfg.idleUnloadMinutes * 60000u)
            {
                g.depth.Stop();
                g.metric.Stop();
                g.cropDepth.Stop(); g.cropModel.clear();
                g.matte.Stop(); g.matteOn = false;
                g.depthUnloaded = true;
                Log("Depth: model unloaded after %d minutes with 3D off (it loads again for the next game)", g.cfg.idleUnloadMinutes);
            }
        }

        if (g.testPattern)
        {
            if (refresh || WaitForSingleObject(g.sr.FrameWaitable(), 0) == WAIT_OBJECT_0 || !g.sr.FrameWaitable())
                PresentTestPattern();
        }
        else if (g.active)
        {
            // Weave once per screen refresh, when the swap chain says it's ready:
            // first, as it's the one thing with a deadline (the new frame's work
            // can weave too, between its stages, if a refresh comes due meanwhile).
            if (g.direct && g.directFrame && g.sr.FrameWaitable() &&
                (refresh || g.vsyncOwed || WaitForSingleObject(g.sr.FrameWaitable(), 0) == WAIT_OBJECT_0 ||
                 GetTickCount() - g.lastPresentTick > 250))   // never stall: the signal can get lost
                PresentDirect();
            Step("frame start");
            Tick();
            Beat();
            // A refresh that came due at the very end of the frame's work.
            if (g.direct && g.directFrame && g.sr.FrameWaitable() &&
                (g.vsyncOwed || WaitForSingleObject(g.sr.FrameWaitable(), 0) == WAIT_OBJECT_0))
                PresentDirect();
        }
        else { Step("looking for a game window"); AutoAttach(); }

        if (g.delayedStart && (LONG)(GetTickCount() - g.delayedStart) >= 0)
        {
            g.delayedStart = 0;
            HWND fg = GetForegroundWindow();
            if (fg && fg != g.hwnd && fg != g.sliders.Window() && fg != g.stats.Window())
            {
                if (g.active) Stop3D(nullptr);
                Start3D(fg);
            }
            else Notify(L"No game window was in front. Try again and switch to the game within 5 seconds.");
        }
    }

    Log("Quitting");
    // The tray icon goes at once. Leia's 3D runtime can hang while it's shut down (seen in
    // SimulatedRealityDisplays.dll); if closing takes over 3 seconds StereoForge ends anyway
    // (settings are already saved; the offline translator ends with it).
    if (g.trayAdded) { Shell_NotifyIconW(NIM_DELETE, &g.nid); g.trayAdded = false; }
    g.mic.Stop();
    g.lyrics.Stop();
    std::thread([] {
        Sleep(3000);
        Log("Quitting took over 3 s (Leia's 3D runtime didn't let go): closing anyway");
        TerminateProcess(GetCurrentProcess(), 0);
    }).detach();
    StopTestPattern();
    Stop3D(nullptr);
    g.sr.Shutdown();
    if (g_kbHook) UnhookWindowsHookEx(g_kbHook);
    g.metric.Stop();
    g.cropDepth.Stop();
    g.matte.Stop();
    g.depth.Stop();
    if (g.trayAdded) Shell_NotifyIconW(NIM_DELETE, &g.nid);
    if (g.anchor) DestroyWindow(g.anchor);
    DestroyWindow(g.hwnd);
    if (single) CloseHandle(single);
    return 0;
}
