#include "config.h"
#include "tvmenu.h"

#include <windows.h>
#include <algorithm>
#include <cstdlib>
#include <cstdarg>
#include <cstdio>
#include <cwctype>
#include <mutex>

namespace
{
    std::wstring LowerAscii(std::wstring s) { for (wchar_t& c : s) if (c < 128) c = (wchar_t)towlower(c); return s; }

    FILE*      g_log = nullptr;
    std::mutex g_logMu;

    std::wstring Trim(const std::wstring& s)
    {
        size_t a = 0, b = s.size();
        while (a < b && iswspace(s[a])) ++a;
        while (b > a && iswspace(s[b - 1])) --b;
        return s.substr(a, b - a);
    }

    std::wstring Lower(std::wstring s)
    {
        std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return (wchar_t)towlower(c); });
        return s;
    }

    float ToFloat(const std::wstring& v, float def) { try { return std::stof(v); } catch (...) { return def; } }
    int   ToInt(const std::wstring& v, int def)     { try { return std::stoi(v); } catch (...) { return def; } }
    bool  ToBool(const std::wstring& v)
    {
        const std::wstring l = Lower(v);
        return l == L"1" || l == L"true" || l == L"yes" || l == L"on";
    }
}

std::wstring Widen(const std::string& s)
{
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

std::string Narrow(const std::wstring& w)
{
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

// Analogue filter choices, as written in the settings file.
std::wstring AnalogStandardName(int i) { static const wchar_t* n[] = { L"ntsc", L"pal", L"secam" }; return n[i < 0 || i > 2 ? 1 : i]; }
std::wstring AnalogSignalName(int i) { static const wchar_t* n[] = { L"rgb", L"component", L"svideo", L"composite", L"rf", L"vhs" }; return n[i < 0 || i > 5 ? 3 : i]; }
std::wstring AnalogScanName(int i) { static const wchar_t* n[] = { L"none", L"soft", L"medium", L"hard" }; return n[i < 0 || i > 3 ? 0 : i]; }

std::wstring PicModeName(int i) { static const wchar_t* n[] = { L"standard", L"vivid", L"cinema", L"game", L"custom" }; return n[i < 0 || i > 4 ? 0 : i]; }
std::wstring PicTempName(int i) { static const wchar_t* n[] = { L"cool", L"normal", L"warm1", L"warm2" }; return n[i < 0 || i > 3 ? 1 : i]; }

std::wstring SndModeName(int i) { static const wchar_t* n[] = { L"standard", L"music", L"movie", L"voice", L"custom" }; return n[i < 0 || i > 4 ? 0 : i]; }

// Sound modes: bass, treble, clear voice, surround width, loudness.
void Config::ApplySndMode(int mode)
{
    static const int kModes[4][5] = {
        { 0, 0, 0, 0, 0 },      // Standard: as it comes
        { 3, 2, 0, 1, 0 },      // Music: richer lows, airy highs, a little wider
        { 4, 1, 1, 2, 0 },      // Movie: deep, wide, dialogue a touch clearer
        { -2, 1, 2, 0, 0 } };   // Voice: speech forward, less boom
    sndMode = std::clamp(mode, 0, 4);
    if (sndMode == 4) return;   // Custom: keeps the values
    const int* v = kModes[sndMode];
    sndBass = v[0]; sndTreble = v[1]; sndVoice = v[2]; sndWidth = v[3]; sndLoudness = v[4] != 0;
}

// Picture modes: brightness, contrast, colour, tint, sharpness, colour temperature, gamma, black boost, noise reduction.
void Config::ApplyPicMode(int mode)
{
    static const int kModes[4][9] = {
        { 0, 0, 0, 0, 0, 1, 0, 0, 0 },          // Standard: as it comes
        { 0, 12, 10, 0, 20, 0, 0, 1, 0 },       // Vivid: punchy, cool, crisp
        { -2, -5, -5, 0, -10, 2, 1, 0, 1 },     // Cinema: softer, warm, deeper mid-tones
        { 3, 5, 5, 0, 10, 1, -1, 1, 0 } };      // Game: a little brighter and crisper, shadows lifted
    picMode = std::clamp(mode, 0, 4);
    if (picMode == 4) return;   // Custom: keeps the values
    const int* v = kModes[picMode];
    picBrightness = v[0]; picContrast = v[1]; picColour = v[2]; picTint = v[3]; picSharpness = v[4];
    picTemp = v[5]; picGamma = v[6]; picBlack = v[7]; picNr = v[8];
}

bool Config::PicNeutral() const
{
    return picBrightness == 0 && picContrast == 0 && picColour == 0 && picTint == 0 && picSharpness == 0 &&
           picTemp == 1 && picGamma == 0 && picBlack == 0 && picNr == 0;
}

std::wstring ExeDir()
{
    wchar_t buf[MAX_PATH * 4] = {};
    GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
    std::wstring p(buf);
    const size_t slash = p.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"." : p.substr(0, slash);
}

void LogInit(const std::wstring& path)
{
    std::lock_guard<std::mutex> lk(g_logMu);
    if (g_log) fclose(g_log);
    // Start the file afresh, then append (so lines written straight to the
    // file in a crash are never written over).
    if (FILE* f = _wfopen(path.c_str(), L"w")) fclose(f);
    g_log = _wfopen(path.c_str(), L"a");
}

void Log(const char* fmt, ...)
{
    char msg[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    SYSTEMTIME t;
    GetLocalTime(&t);
    char line[2200];
    snprintf(line, sizeof(line), "%02d:%02d:%02d.%03d  %s\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, msg);

    OutputDebugStringA(line);
    std::lock_guard<std::mutex> lk(g_logMu);
    if (g_log) { fputs(line, g_log); fflush(g_log); }
}

bool Config::Set(const std::wstring& key, const std::wstring& val)
{
    if      (key == L"window_title") windowTitle = val;
    else if (key == L"auto_start")   autoStart   = ToBool(val);
    else if (key == L"depth_model")  depthModel  = val;
    else if (key == L"model")        // older settings files
    {
        const std::wstring l = Lower(val);
        if (l.find(L"depth_anything_v2_small") == std::wstring::npos) depthModel = val;   // their own model
    }
    else if (key == L"v3_size")      v3Size      = ToInt(val, v3Size);
    else if (key == L"depth_square") depthSquare = ToInt(val, depthSquare);
    else if (key == L"depth_norm")   depthNorm   = Lower(val);
    else if (key == L"depth_output") depthOutput = Lower(val);
    else if (key == L"depth_width")  depthWidth  = ToInt(val, depthWidth);
    else if (key == L"strength")     strength    = ToFloat(val, strength);
    else if (key == L"convergence")  convergence = ToFloat(val, convergence);
    else if (key == L"depth_curve")  depthCurve  = ToFloat(val, depthCurve);
    else if (key == L"temporal")     temporal    = ToFloat(val, temporal);
    else if (key == L"edge_sigma")   edgeSigma   = ToFloat(val, edgeSigma);
    else if (key == L"steps")        steps       = ToInt(val, steps);
    else if (key == L"depth_max_rate") depthMaxRate = ToInt(val, depthMaxRate);
    else if (key == L"render_scale") renderScale = ToFloat(val, renderScale);
    else if (key == L"swap_eyes")    swapEyes    = ToBool(val);
    else if (key == L"sbs_games")    sbsGames    = val;
    else if (key == L"sbs")          sideBySide  = ToBool(val);
    else if (key == L"game_depth")   gameDepth   = ToBool(val);
    else if (key == L"keyboard_hook") keyboardHook = ToBool(val);
    else if (key == L"game_depth_scale") gameDepthScale = ToFloat(val, gameDepthScale);
    else if (key == L"game_depth_smoothing") gameDepthSmoothing = ToFloat(val, gameDepthSmoothing);
    else if (key == L"gun_pop")      gunPop = ToFloat(val, gunPop);
    else if (key == L"gun_range")    gunRange = ToFloat(val, gunRange);
    else if (key == L"near_range")   nearRange = ToFloat(val, nearRange);
    else if (key == L"flat_top")     flatTop = ToFloat(val, flatTop);
    else if (key == L"flat_bottom")  flatBottom = ToFloat(val, flatBottom);
    else if (key == L"flat_rects")   flatRects = RectText([&] { Config c; c.flatRects = val; return c.FlatRectList(); }());
    else if (key == L"idle_unload_minutes") idleUnloadMinutes = ToInt(val, idleUnloadMinutes);
    else if (key == L"dominant_eye")
    {
        const std::wstring l = Lower(val);
        dominantEye = (l == L"left" || l == L"1") ? 1 : (l == L"right" || l == L"2") ? 2 : 0;
    }
    else if (key == L"edge_fade")    edgeFade = ToFloat(val, edgeFade);
    else if (key == L"dominance")    dominance = ToFloat(val, dominance);
    else if (key == L"gap_fill")     gapFill = ToFloat(val, gapFill);
    else if (key == L"shift_sharpen") shiftSharpen = ToFloat(val, shiftSharpen);
    else if (key == L"sharpen_luma") sharpenLuma = ToBool(val);
    else if (key == L"edge_grow") edgeGrow = ToFloat(val, edgeGrow);
    else if (key == L"edge_smooth") edgeSmooth = ToFloat(val, edgeSmooth);
    else if (key == L"hud_depth")    hudDepth = ToFloat(val, hudDepth);
    else if (key == L"ghost_reduction") ghostReduce = ToFloat(val, ghostReduce);
    else if (key == L"motion_comp") motionComp = ToBool(val);
    else if (key == L"gap_memory") {}   // background memory: removed in v55
    else if (key == L"steady_edges") steadyEdges = ToBool(val);
    else if (key == L"mode") mode = val == L"game" ? 1 : val == L"video" ? 2 : val == L"auto" ? 3 : 0;
    else if (key == L"real_depth") realDepth = ToBool(val);
    else if (key == L"crop_pass") cropPass = ToBool(val);
    else if (key == L"collect_frames") collectFrames = ToBool(val);
    else if (key == L"collect_every") collectEvery = ToFloat(val, collectEvery);
    else if (key == L"soft_edges") softEdges = ToBool(val);
    else if (key == L"auto_convergence") autoConvergence = ToBool(val);
    else if (key == L"ai_gap_fill") aiGapFill = ToBool(val);
    else if (key == L"analog_filter" || key == L"pal_filter") analogFilter = ToBool(val);
    else if (key == L"analog_amount" || key == L"pal_amount") analogAmount = ToFloat(val, analogAmount);
    else if (key == L"tv_skin") tvSkin = TvSkinFromSetting(val);
    else if (key == L"tv_position") { const std::wstring v = Lower(val); tvPosition = v == L"centre" || v == L"center" ? 1 : v == L"right" ? 2 : 0; }
    else if (key == L"tv_glass") { const std::wstring v = Lower(val); tvGlass = v == L"light" ? 0 : v == L"dark" ? 2 : 1; }
    else if (key == L"tv_sounds") tvSounds = ToBool(val);
    else if (key == L"tv_language")
    {
        static const wchar_t* codes[] = { L"auto", L"en", L"ja", L"es", L"fr", L"de", L"it", L"pt", L"zh-hans", L"zh-hant", L"ko" };
        const std::wstring v = Lower(val);
        tvLanguage = 0;
        for (int i = 0; i < 11; ++i) if (v == codes[i]) tvLanguage = i;
    }
    else if (key == L"mode_2d") mode2d = ToBool(val);
    else if (key == L"snd_mode")
    {
        const std::wstring v = Lower(val);
        sndMode = v == L"music" ? 1 : v == L"movie" ? 2 : v == L"voice" ? 3 : v == L"custom" ? 4 : 0;
    }
    else if (key == L"snd_bass")     sndBass = (int)ToFloat(val, (float)sndBass);
    else if (key == L"snd_treble")   sndTreble = (int)ToFloat(val, (float)sndTreble);
    else if (key == L"snd_voice")    sndVoice = (int)ToFloat(val, (float)sndVoice);
    else if (key == L"snd_width")    sndWidth = (int)ToFloat(val, (float)sndWidth);
    else if (key == L"snd_loudness") sndLoudness = ToBool(val);
    else if (key == L"tr_enabled") trEnabled = ToBool(val);
    else if (key == L"tr_target")
    {
        static const wchar_t* codes[] = { L"en", L"ja", L"es", L"fr", L"de", L"it", L"pt", L"zh-hans", L"zh-hant", L"ko" };
        const std::wstring v = Lower(val);
        for (int i = 0; i < 10; ++i) if (v == codes[i]) trTarget = i;
    }
    else if (key == L"tr_source")
    {
        static const wchar_t* codes[] = { L"ja", L"en", L"zh", L"ko" };
        const std::wstring v = Lower(val);
        for (int i = 0; i < 4; ++i) if (v == codes[i]) trSource = i;
    }
    else if (key == L"tr_reader") { const std::wstring v = Lower(val); trReader = v == L"windows" ? 1 : 0; }
    else if (key == L"tr_learn") trLearn = ToBool(val);
    else if (key == L"tr_caption_place") { const std::wstring v = Lower(val); trCaption = v == L"bottom" ? 1 : v == L"top" ? 2 : 0; }
    else if (key == L"tr_pixel_fonts") trPixel = ToBool(val);
    else if (key == L"tr_online_told") trOnlineTold = ToBool(val);
    else if (key == L"karaoke_mic_volume") karMicVolume = std::clamp(ToFloat(val, karMicVolume), 0.0f, 1.5f);
    else if (key == L"karaoke_echo") { const std::wstring v = Lower(val); karEcho = v == L"off" ? 0 : v == L"room" ? 1 : v == L"hall" ? 3 : 2; }
    else if (key == L"karaoke_song_language") karLang = Lower(val) == L"english" ? 1 : 0;
    else if (key == L"karaoke_lyrics_from") karSource = Lower(val) == L"lrclib" ? 1 : 0;
    else if (key == L"karaoke_translate") karTranslate = ToBool(val);
    else if (key == L"karaoke_readings") karLearn = ToBool(val);
    else if (key == L"karaoke_remember_songs") karRemember = ToBool(val);
    else if (key == L"tr_engine") { const std::wstring v = Lower(val); trEngine = v == L"microsoft" ? 3 : v == L"offline" ? 1 : 2; }
    else if (key == L"tr_key_microsoft") trKeyMicrosoft = val;
    else if (key == L"tr_microsoft_region") trMsRegion = Lower(val) == L"global" ? L"" : Lower(val);
    else if (key == L"tr_region") { const auto r = ParseRects(val); trRegion = r.empty() ? L"" : RectText({ r[0] }); }
    else if (key == L"tr_avoid") trAvoid = RectText(ParseRects(val));
    else if (key == L"tr_area") { const std::wstring v = Lower(val); trArea = v == L"bottom" || v == L"subtitles" ? 1 : 0; }
    else if (key == L"tr_key") trKeyPlain = val;   // a key pasted in: stored encrypted (as Microsoft's) at once
    else if (key == L"tr_key_deepl") {}
    else if (key == L"tr_key_google") {}
    else if (key == L"tr_key_secure") {}
    else if (key == L"pic_mode")
    {
        const std::wstring v = Lower(val);
        picMode = v == L"vivid" ? 1 : v == L"cinema" ? 2 : v == L"game" ? 3 : v == L"custom" ? 4 : 0;
    }
    else if (key == L"pic_brightness") picBrightness = (int)ToFloat(val, (float)picBrightness);
    else if (key == L"pic_contrast")   picContrast = (int)ToFloat(val, (float)picContrast);
    else if (key == L"pic_colour" || key == L"pic_color") picColour = (int)ToFloat(val, (float)picColour);
    else if (key == L"pic_tint")       picTint = (int)ToFloat(val, (float)picTint);
    else if (key == L"pic_sharpness")  picSharpness = (int)ToFloat(val, (float)picSharpness);
    else if (key == L"pic_temp")
    {
        const std::wstring v = Lower(val);
        picTemp = v == L"cool" ? 0 : v == L"warm1" ? 2 : v == L"warm2" ? 3 : 1;
    }
    else if (key == L"pic_gamma")      picGamma = (int)ToFloat(val, (float)picGamma);
    else if (key == L"pic_black")      picBlack = (int)ToFloat(val, (float)picBlack);
    else if (key == L"pic_nr")         picNr = (int)ToFloat(val, (float)picNr);
    else if (key == L"analog_standard") { const std::wstring v = Lower(val); analogStandard = v == L"ntsc" ? 0 : v == L"secam" ? 2 : 1; }
    else if (key == L"analog_signal")
    {
        const std::wstring v = Lower(val);
        analogSignal = v == L"rgb" ? 0 : v == L"component" ? 1 : v == L"svideo" ? 2 : v == L"rf" ? 4 : v == L"vhs" ? 5 : 3;
    }
    else if (key == L"analog_scanlines") { const std::wstring v = Lower(val); analogScanlines = v == L"soft" ? 1 : v == L"medium" ? 2 : v == L"hard" ? 3 : 0; }
    else if (key == L"soft_every") softEvery = (int)ToFloat(val, (float)softEvery);
    else if (key == L"crop_size") cropSize = ToFloat(val, cropSize);
    else if (key == L"crop_every") cropEvery = (int)ToFloat(val, (float)cropEvery);
    else if (key == L"real_depth_model") realDepthModel = val;
    else if (key == L"roundness") roundness = ToFloat(val, roundness);
    else if (key == L"ipd_mm") ipdMm = ToFloat(val, ipdMm);
    else if (key == L"screen_width_mm") screenWidthMm = ToFloat(val, screenWidthMm);
    else if (key == L"real_depth_every") realDepthEvery = ToFloat(val, realDepthEvery);
    else if (key == L"video_sync") {}   // removed in v42: accepted and dropped, so old files stay tidy
    else if (key == L"sbs_layout")   sbsTab = Lower(val) == L"tab" || Lower(val) == L"top-and-bottom" || Lower(val) == L"topbottom";
    else if (key == L"sr_latency")   srLatency = ToInt(val, srLatency);
    else if (key == L"sr_path")      srPath = val;
    else if (key == L"show_stats")   showStats = ToBool(val);
    else if (key == L"output")       output      = (Lower(val) == L"stereoloom" || Lower(val) == L"stereo_loom") ? L"stereoloom" : L"direct";
    else if (key == L"gpu_index")    gpuIndex    = ToInt(val, gpuIndex);
    else return false;
    return true;
}

std::wstring Config::Get(const std::wstring& key) const
{
    wchar_t buf[64];
    auto f = [&](float v, const wchar_t* fmt) { swprintf(buf, 64, fmt, v); return std::wstring(buf); };
    auto i = [&](int v) { return std::to_wstring(v); };
    auto b = [](bool v) { return std::wstring(v ? L"true" : L"false"); };
    if (key == L"depth_model")  return depthModel;
    if (key == L"v3_size")      return i(v3Size);
    if (key == L"depth_width")  return i(depthWidth);
    if (key == L"strength")     return f(strength, L"%.4f");
    if (key == L"convergence")  return f(convergence, L"%.3f");
    if (key == L"depth_curve")  return f(depthCurve, L"%.3f");
    if (key == L"temporal")     return f(temporal, L"%.3f");
    if (key == L"edge_sigma")   return f(edgeSigma, L"%.3f");
    if (key == L"steps")        return i(steps);
    if (key == L"depth_max_rate") return i(depthMaxRate);
    if (key == L"render_scale") return f(renderScale, L"%.3f");
    if (key == L"swap_eyes")    return b(swapEyes);
    if (key == L"sbs")          return b(sideBySide);
    if (key == L"game_depth")   return b(gameDepth);
    if (key == L"keyboard_hook") return b(keyboardHook);
    if (key == L"game_depth_scale") return f(gameDepthScale, L"%.4f");
    if (key == L"game_depth_smoothing") return f(gameDepthSmoothing, L"%.2f");
    if (key == L"gun_pop")      return f(gunPop, L"%.2f");
    if (key == L"gun_range")    return f(gunRange, L"%.5f");
    if (key == L"near_range")   return f(nearRange, L"%.3f");
    if (key == L"flat_top")     return f(flatTop, L"%.3f");
    if (key == L"flat_bottom")  return f(flatBottom, L"%.3f");
    if (key == L"flat_rects")   return flatRects;
    if (key == L"tr_region")    return trRegion;
    if (key == L"tr_avoid")     return trAvoid;
    if (key == L"dominant_eye") return dominantEye == 1 ? L"left" : dominantEye == 2 ? L"right" : L"none";
    if (key == L"edge_fade")    return f(edgeFade, L"%.3f");
    if (key == L"dominance")    return f(dominance, L"%.2f");
    if (key == L"gap_fill")     return f(gapFill, L"%.2f");
    if (key == L"shift_sharpen") return f(shiftSharpen, L"%.2f");
    if (key == L"edge_grow") return f(edgeGrow, L"%.1f");
    if (key == L"edge_smooth") return f(edgeSmooth, L"%.1f");
    if (key == L"hud_depth")    return f(hudDepth, L"%.3f");
    if (key == L"ghost_reduction") return f(ghostReduce, L"%.2f");
    if (key == L"sbs_layout")   return sbsTab ? L"tab" : L"sbs";
    if (key == L"motion_comp")  return motionComp ? L"true" : L"false";
    if (key == L"steady_edges") return steadyEdges ? L"true" : L"false";
    if (key == L"mode")         return mode == 1 ? L"game" : mode == 2 ? L"video" : mode == 3 ? L"auto" : L"custom";
    if (key == L"real_depth")   return realDepth ? L"true" : L"false";
    if (key == L"crop_pass")    return cropPass ? L"true" : L"false";
    if (key == L"soft_edges")   return softEdges ? L"true" : L"false";
    if (key == L"sharpen_luma") return sharpenLuma ? L"true" : L"false";
    if (key == L"analog_filter")    return analogFilter ? L"true" : L"false";
    if (key == L"analog_amount")    return f(analogAmount, L"%.2f");
    if (key == L"analog_standard")  return AnalogStandardName(analogStandard);
    if (key == L"analog_signal")    return AnalogSignalName(analogSignal);
    if (key == L"analog_scanlines") return AnalogScanName(analogScanlines);
    if (key == L"mode_2d")          return mode2d ? L"true" : L"false";
    if (key == L"pic_mode")         return PicModeName(picMode);
    if (key == L"pic_brightness")   return std::to_wstring(picBrightness);
    if (key == L"pic_contrast")     return std::to_wstring(picContrast);
    if (key == L"pic_colour")       return std::to_wstring(picColour);
    if (key == L"pic_tint")         return std::to_wstring(picTint);
    if (key == L"pic_sharpness")    return std::to_wstring(picSharpness);
    if (key == L"pic_temp")         return PicTempName(picTemp);
    if (key == L"pic_gamma")        return std::to_wstring(picGamma);
    if (key == L"pic_black")        return std::to_wstring(picBlack);
    if (key == L"pic_nr")           return std::to_wstring(picNr);
    if (key == L"auto_convergence") return autoConvergence ? L"true" : L"false";
    if (key == L"roundness")    return f(roundness, L"%.2f");
    return {};
}

const std::vector<std::wstring>& Config::ProfileKeys()
{
    static const std::vector<std::wstring> keys = {
        L"depth_model", L"v3_size", L"depth_width", L"strength", L"convergence", L"depth_curve", L"temporal",
        L"edge_sigma", L"steps", L"depth_max_rate", L"render_scale", L"swap_eyes", L"sbs", L"game_depth",
        L"keyboard_hook", L"game_depth_scale", L"game_depth_smoothing", L"gun_pop", L"gun_range",
        L"near_range", L"flat_top", L"flat_bottom", L"flat_rects", L"dominant_eye", L"edge_fade", L"hud_depth",
        L"ghost_reduction", L"sbs_layout", L"dominance", L"gap_fill", L"shift_sharpen", L"edge_grow", L"edge_smooth", L"motion_comp", L"real_depth", L"roundness", L"crop_pass", L"steady_edges", L"soft_edges", L"auto_convergence", L"analog_filter", L"analog_standard", L"analog_signal", L"analog_scanlines", L"analog_amount",
        L"mode_2d", L"pic_mode", L"pic_brightness", L"pic_contrast", L"pic_colour", L"pic_tint", L"pic_sharpness", L"pic_temp", L"pic_gamma", L"pic_black", L"pic_nr", L"tr_region", L"tr_avoid", L"mode" };
    return keys;
}

Config::Profile Config::CaptureProfile() const
{
    Profile p;
    for (const std::wstring& k : ProfileKeys()) p[k] = Get(k);
    return p;
}

void Config::ApplyProfile(const Profile& p)
{
    for (const auto& kv : p)
        if (kv.first != L"auto_start") Set(kv.first, kv.second);
    Clamp();
}

void Config::Clamp()
{
    depthWidth  = std::clamp(depthWidth, 140, 1022);
    collectEvery = std::clamp(collectEvery, 0.5f, 60.0f);
    {
        const int sizes[] = { 252, 364, 518, 728, 1036 };   // the sizes the V3 model accepts
        int best = 364;
        for (int s : sizes) if (std::abs(s - v3Size) < std::abs(best - v3Size)) best = s;
        v3Size = best;
    }
    depthSquare = std::clamp(depthSquare, 0, 1036);
    strength    = std::clamp(strength, 0.0f, 0.05f);
    convergence = std::clamp(convergence, 0.0f, 1.0f);
    roundness   = std::clamp(roundness, 0.05f, 2.0f);
    ipdMm       = std::clamp(ipdMm, 45.0f, 80.0f);
    screenWidthMm = screenWidthMm <= 0.0f ? 0.0f : std::clamp(screenWidthMm, 100.0f, 3000.0f);
    realDepthEvery = std::clamp(realDepthEvery, 0.5f, 10.0f);
    cropSize    = std::clamp(cropSize, 0.3f, 0.8f);
    cropEvery   = std::clamp(cropEvery, 1, 4);
    softEvery   = std::clamp(softEvery, 1, 4);
    depthCurve  = std::clamp(depthCurve, 0.2f, 5.0f);
    temporal    = std::clamp(temporal, 0.0f, 0.9f);
    edgeSigma   = std::clamp(edgeSigma, 0.01f, 1.0f);
    steps       = std::clamp(steps, 4, 128);
    depthMaxRate = std::clamp(depthMaxRate, 0, 240);
    renderScale = std::clamp(renderScale, 0.25f, 1.0f);
    gameDepthScale = std::clamp(gameDepthScale, 0.001f, 10.0f);
    gameDepthSmoothing = std::clamp(gameDepthSmoothing, 0.0f, 0.9f);
    gunPop = std::clamp(gunPop, 0.0f, 1.0f);
    gunRange = std::clamp(gunRange, 0.00001f, 0.05f);
    nearRange = std::clamp(nearRange, 0.02f, 0.6f);
    flatTop = std::clamp(flatTop, 0.0f, 0.4f);
    flatBottom = std::clamp(flatBottom, 0.0f, 0.4f);
    srLatency = std::clamp(srLatency, 1, 3);
    idleUnloadMinutes = std::clamp(idleUnloadMinutes, 0, 1440);
    dominantEye = std::clamp(dominantEye, 0, 2);
    edgeFade = std::clamp(edgeFade, 0.0f, 0.1f);
    hudDepth = std::clamp(hudDepth, -0.3f, 0.5f);
    ghostReduce = std::clamp(ghostReduce, 0.0f, 1.0f);
    dominance = std::clamp(dominance, 0.5f, 1.0f);
    gapFill = std::clamp(gapFill, 0.0f, 1.0f);
    shiftSharpen = std::clamp(shiftSharpen, 0.0f, 1.0f);
    edgeGrow = std::clamp(edgeGrow, 0.0f, 4.0f);
    edgeSmooth = std::clamp(edgeSmooth, 0.0f, 4.0f);
    analogAmount = std::clamp(analogAmount, 0.0f, 1.0f);
    analogStandard = std::clamp(analogStandard, 0, 2);
    analogSignal = std::clamp(analogSignal, 0, 5);
    analogScanlines = std::clamp(analogScanlines, 0, 3);
    tvSkin = std::clamp(tvSkin, 0, TvSkinCount() - 1);
    trSource = 0; trTarget = 0;        // Japanese to English
    if (trReader != 1) trReader = 0;   // (older "vision" or "auto": the offline reader)
    tvPosition = std::clamp(tvPosition, 0, 2);
    tvGlass = std::clamp(tvGlass, 0, 2);
    tvLanguage = std::clamp(tvLanguage, 0, 10);
    sndMode = std::clamp(sndMode, 0, 4); sndBass = std::clamp(sndBass, -10, 10); sndTreble = std::clamp(sndTreble, -10, 10);
    sndVoice = std::clamp(sndVoice, 0, 2); sndWidth = std::clamp(sndWidth, 0, 2);
    trTarget = std::clamp(trTarget, 0, 9); trSource = std::clamp(trSource, 0, 3); trEngine = trEngine == 3 || trEngine == 1 ? trEngine : 2; trArea = std::clamp(trArea, 0, 1);
    picMode = std::clamp(picMode, 0, 4);
    picBrightness = std::clamp(picBrightness, -50, 50); picContrast = std::clamp(picContrast, -50, 50);
    picColour = std::clamp(picColour, -50, 50); picTint = std::clamp(picTint, -50, 50); picSharpness = std::clamp(picSharpness, -50, 50);
    picTemp = std::clamp(picTemp, 0, 3); picGamma = std::clamp(picGamma, -3, 3); picBlack = std::clamp(picBlack, 0, 2); picNr = std::clamp(picNr, 0, 3);
}

std::vector<Config::Rect> Config::FlatRectList() const { return ParseRects(flatRects); }

std::vector<Config::Rect> Config::ParseRects(const std::wstring& text)
{
    std::vector<Rect> out;
    const std::wstring list = text + L";";
    size_t pos = 0, end;
    while ((end = list.find(L';', pos)) != std::wstring::npos && out.size() < 8)
    {
        const std::wstring item = list.substr(pos, end - pos);
        pos = end + 1;
        float v[4];
        if (swscanf(item.c_str(), L" %f , %f , %f , %f", &v[0], &v[1], &v[2], &v[3]) != 4) continue;
        Rect r{ std::clamp(v[0], 0.0f, 1.0f), std::clamp(v[1], 0.0f, 1.0f), std::clamp(v[2], 0.0f, 1.0f), std::clamp(v[3], 0.0f, 1.0f) };
        if (r.w > 0.0f && r.h > 0.0f) out.push_back(r);
    }
    return out;
}

std::wstring Config::RectText(const std::vector<Rect>& rects)
{
    std::wstring t;
    wchar_t buf[96];
    for (const Rect& r : rects)
    {
        swprintf(buf, 96, L"%.3f,%.3f,%.3f,%.3f", r.x, r.y, r.w, r.h);
        t += (t.empty() ? L"" : L"; ") + std::wstring(buf);
    }
    return t;
}

bool Config::Load(const std::wstring& path)
{
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return false;
    std::string text;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
    fclose(f);
    if (text.size() >= 3 && (unsigned char)text[0] == 0xEF) text.erase(0, 3);   // UTF-8 BOM

    profiles.clear();
    extraLines.clear();
    std::wstring section;     // the game whose profile the lines belong to ("" = main settings)
    bool otherSection = false;
    const std::wstring all = Widen(text);
    size_t pos = 0;
    while (pos <= all.size())
    {
        size_t end = all.find(L'\n', pos);
        if (end == std::wstring::npos) end = all.size();
        std::wstring line = Trim(all.substr(pos, end - pos));
        pos = end + 1;
        if (line.empty() || line[0] == L'#' || line[0] == L';') continue;
        if (line[0] == L'[')
        {
            // [game: doom.exe] starts a game's own settings.
            std::wstring head = Lower(Trim(line.substr(1, line.find(L']') == std::wstring::npos ? std::wstring::npos : line.find(L']') - 1)));
            section.clear();
            otherSection = true;
            if (head.rfind(L"game", 0) == 0)
            {
                head = Trim(head.substr(4));
                if (!head.empty() && head[0] == L':') head = Trim(head.substr(1));
                if (!head.empty()) { section = head; otherSection = false; profiles[section]; }
            }
            continue;
        }
        const size_t eq = line.find(L'=');
        if (eq == std::wstring::npos) continue;
        const std::wstring key = Lower(Trim(line.substr(0, eq)));
        const std::wstring val = Trim(line.substr(eq + 1));

        if (!section.empty()) { profiles[section][key] = val; continue; }
        if (otherSection) continue;
        if (!Set(key, val)) extraLines.push_back(key + L" = " + val);
    }
    sideBySide = false;   // only means something in a game's profile
    Clamp();
    return true;
}

bool Config::Save(const std::wstring& path) const
{
    const std::wstring tmp = path + L".new";
    FILE* f = _wfopen(tmp.c_str(), L"wb");
    if (!f) return false;
    auto b = [](bool v) { return v ? "true" : "false"; };
    fprintf(f,
        "# StereoForge settings. Save this file, then choose \"Reload settings\" in the tray menu.\n"
        "\n"
        "# Games to start 3D on by themselves (if auto_start = true): part of the window's title, or the program's\n"
        "# name (doom.exe), several with ; between them. Games with their own settings (at the end) start too.\n"
        "window_title = %s\n"
        "auto_start = %s\n"
        "\n"
        "# Depth model: auto (ZipDepth HD, the one model in the release; or zipdepth_sharp_1024x576.onnx if you\n"
        "# made one), zipdepthhd, or the path of your own .onnx depth model. Older names (v3, v2, zipdepth) are\n"
        "# no longer included and mean auto.\n"
        "depth_model = %s\n"
        "# Unused since v59o (it was the removed Depth Anything 3 model's input size); kept so old files load.\n"
        "v3_size = %d\n"
        "# Your own model only: input width (a multiple of 14), square input size (0 = keep the picture's\n"
        "# shape), input normalisation (imagenet, half or unit) and output (disparity = bigger is nearer, or\n"
        "# depth = distance). ZipDepth HD ignores these.\n"
        "depth_width = %d\n"
        "depth_square = %d\n"
        "depth_norm = %s\n"
        "depth_output = %s\n"
        "\n"
        "# Max shift per eye as a fraction of the picture width (Ctrl+Alt+Up / Down).\n"
        "strength = %.4f\n"
        "# Depth that sits at the screen, 0 to 1: lower pops more out (Ctrl+Alt+Right / Left).\n"
        "convergence = %.3f\n"
        "# Above 1 pushes more of the scene back, below 1 brings it forward.\n"
        "depth_curve = %.3f\n"
        "# Depth smoothing between frames, 0 to 0.9: higher = steadier. Where the depth or the picture\n"
        "# changes (something moving) the new depth goes straight through anyway.\n"
        "temporal = %.3f\n"
        "# How tightly depth edges follow colour edges (smaller = sharper, may get noisy).\n"
        "edge_sigma = %.3f\n"
        "# Parallax search steps: more = cleaner edges, slower.\n"
        "steps = %d\n"
        "# Most depth updates a second (0 = every frame). Lower leaves more of the GPU to the game,\n"
        "# which helps with the heavy models (Depth Anything 3 Large and Base).\n"
        "depth_max_rate = %d\n"
        "# Each eye's resolution relative to the game (1.0 full, 0.5 half for speed).\n"
        "render_scale = %.3f\n"
        "swap_eyes = %s\n"
        "\n"
        "# Where the 3D goes: direct (StereoForge drives the Odyssey 3D itself, nothing else needed)\n"
        "# or stereoloom (sent to Stereo Loom, which must be running).\n"
        "output = %s\n"
        "\n"
        "# Catch StereoForge's hotkeys even in games that block them (a keyboard hook).\n"
        "# Set false for games with strict anti-cheat (Battlefield 6...); the tray menu still works.\n"
        "keyboard_hook = %s\n"
        "\n"
        "# Use the game's own depth when the StereoForge ReShade add-on shares it (exact, no AI).\n"
        "game_depth = %s\n"
        "# Games that already make side-by-side 3D themselves (wiz3D...): parts of their window titles, ; between.\n"
        "# StereoForge passes their 3D straight through: real stereo, no AI.\n"
        "sbs_games = %s\n"
        "# Game depth: smaller = more depth between things up close, flatter in the distance (Ctrl+Alt+PgUp / PgDn).\n"
        "game_depth_scale = %.4f\n"
        "# Game depth: steadies the shimmer from TAA and upscalers, 0 (off) to 0.9.\n"
        "game_depth_smoothing = %.2f\n"
        "# Close-up pop-out: the gun in your hands (game depth) or the nearest things (AI depth) come further out,\n"
        "# 0 (none) to 1 (as much again as the 3D depth).\n"
        "gun_pop = %.2f\n"
        "# Game depth: how far from the camera counts as the gun (fraction of the far plane; 0.002 is about 2 m).\n"
        "gun_range = %.5f\n"
        "# AI depth: gun_pop also brings the nearest part of the scene out; this is how much counts as near\n"
        "# (0.15 = the nearest 15%% of the depth).\n"
        "near_range = %.3f\n"
        "# AI depth: keep a band along the top or bottom of the picture flat at the screen, for subtitles\n"
        "# and HUD (fraction of the height: 0.12 = the bottom 12%%; 0 = off).\n"
        "flat_top = %.3f\n"
        "flat_bottom = %.3f\n"
        "# Boxes kept flat at the screen (crosshair, minimap...): x,y,width,height as fractions of the picture,\n"
        "# ; between, up to 8. Example, the centre crosshair: 0.46,0.44,0.08,0.12. The tray menu has ready-made ones;\n"
        "# the depth view (Ctrl+Alt+D) shows them tinted blue.\n"
        "flat_rects = %s\n"
        "\n"
        "# Built-in output: refreshes ahead the eye tracking predicts (1 snappiest, 2 Leia's usual, 3 smoothest).\n"
        "sr_latency = %d\n"
        "# Leia's SR runtime folder (the one with SimulatedRealityCore.dll), if it isn't in the usual place. Empty = search.\n"
        "sr_path = %s\n"
        "show_stats = %s\n"
        "# Dominant eye: none, left or right. That eye stays closest to the original picture (game or video)\n"
        "# and the other eye takes most of the 3D shift: fewer warped edges for the eye you rely on most.\n"
        "dominant_eye = %s\n"
        "# With a dominant eye: the other eye's share of the 3D shift, 0.5 (even) to 1 (all of it).\n"
        "# 0.75 keeps the dominant eye nearly untouched and the other eye cleaner than at 1.\n"
        "dominance = %.2f\n"
        "# Gaps behind objects: 0 = stretch the edge (default, usually most natural), 1 = fill from the\n"
        "# background's own texture (can help on big gaps over plain backgrounds; tray menu switches it).\n"
        "gap_fill = %.2f\n"
        "# Sharpen the shifted eye(s), against the slight blur of resampling, 0 to 1. Follows how far\n"
        "# each eye moves: a dominant eye gets much less, the other eye a little more.\n"
        "shift_sharpen = %.2f\n"
        "# AI depth: grow near edges by this much (0 to 4, in the depth model's own pixels, so it suits\n"
        "# low- and high-resolution models alike), so an object's outermost pixels move with it instead\n"
        "# of being left behind as a thin outline on the far side of the gap.\n"
        "edge_grow = %.1f\n"
        "# AI depth: smooth up and down by this much (0 to 4, depth-model rows). The model's coarse rows leave\n"
        "# small wobbles in outlines that show as jagged, scalloped edges in the shifted eye; this evens them out.\n"
        "edge_smooth = %.1f\n"
        "# Floating window: fades each eye's outer edge so things popping out at the sides aren't cut off\n"
        "# by the screen's border (fraction of the width: 0.03 = 3%%; 0 = off).\n"
        "edge_fade = %.3f\n"
        "# Where flat HUD sits (subtitles, the ReShade add-on's HUD, HUD boxes): 0 = at the screen, up to 0.5 in front.\n"
        "hud_depth = %.3f\n"
        "# Ghosting reduction, 0 to 1: lifts pure black and softens the brightest highlights, so less of one\n"
        "# eye's picture shows faintly in the other.\n"
        "ghost_reduction = %.2f\n"
        "# Side-by-side input layout for games and videos that are already 3D: sbs (side by side) or tab (top and bottom).\n"
        "sbs_layout = %s\n"
        "# AI depth follows movement: each new depth map is moved to where things are in the picture now,\n"
        "# so depth doesn't trail behind moving people and objects (no added delay; games and videos).\n"
        "motion_comp = %s\n"
        "# Steadier edges (AI depth): the depth model's edges wobble a little from frame to frame even when\n"
        "# nothing moves, which the shifted eye shows as shimmering outlines. Where the picture hasn't changed,\n"
        "# small depth changes are followed slowly; real changes go straight through.\n"
        "steady_edges = %s\n"
        "# Mode: game (fastest: close-up depth, soft hair edges and real-world depth off, depth model\n"
        "# at most 30 times a second), video (best picture: all of them on, depth model as often as it\n"
        "# can), auto (video for browsers and video players, game for everything else, chosen when 3D\n"
        "# starts) or custom (as set one by one).\n"
        "mode = %s\n"
        "# Training frames (for improving the depth model): while on and 3D is running, a picture is saved\n"
        "# every collect_every seconds in the training folder, one folder per game (near-duplicates such as\n"
        "# menus and standing still are left out). Where the game's own depth is live, it's saved too.\n"
        "collect_frames = %s\n"
        "collect_every = %.1f\n"
        "# Real-world depth (AI depth): a metric depth model, run every real_depth_every seconds, measures\n"
        "# how deep each scene really is, so a close-up face and a wide landscape each get the right amount\n"
        "# of depth. strength is then the most depth allowed, convergence still picks what's at the screen.\n"
        "# roundness: share of true-to-life depth (1 = real life, which the screen can't show without rolling\n"
        "# off the far depth a lot). ipd_mm: the distance between your eyes. screen_width_mm: 0 = ask Windows.\n"
        "real_depth = %s\n"
        "real_depth_model = %s\n"
        "roundness = %.2f\n"
        "ipd_mm = %.1f\n"
        "screen_width_mm = %.0f\n"
        "real_depth_every = %.1f\n"
        "# Close-up depth (AI depth): the depth model runs a second time on a crop around the nearest subject\n"
        "# (crop_size: its width and height as a fraction of the picture's), for about twice the depth detail\n"
        "# on ears, fingers and hair. crop_every: on every Nth depth map (1 = every one, twice the depth\n"
        "# model's graphics time; 2 = half that extra). Off by default: it costs the game some GPU time.\n"
        "crop_pass = %s\n"
        "crop_size = %.2f\n"
        "crop_every = %d\n"
        "# Soft hair edges (AI depth): a matting model (MODNet, 26 MB, downloaded from the tray menu) finds how\n"
        "# much of each pixel is a person, so hair moves with the person and the right background shows\n"
        "# through it in the shifted eye. People only. soft_every: on every Nth depth map. Costs GPU time.\n"
        "soft_edges = %s\n"
        "soft_every = %d\n"
        "# Automatic pop-out (AI depth): finds the main subject and keeps it the same small way out of\n"
        "# the screen in every shot, so close-ups don't fly out much further than wide shots. It glides\n"
        "# slowly and only jumps at scene cuts. The pop-out slider (convergence) then sets how far the subject comes out.\n"
        "auto_convergence = %s\n"
        "# AI gap fill (beta): a small trained network redraws the strip of background beside near objects\n"
        "# that the flat picture never showed (instead of stretching what's beside it). Needs models\\gapnet.bin.\n"
        "ai_gap_fill = %s\n"
        "# Analogue filter: the look of an analogue TV picture, the same in both eyes and still (no noise or\n"
        "# dot crawl). Ctrl+Alt+F switches it. Standard: ntsc, pal or secam. Signal (how the colour travels):\n"
        "# rgb, component, svideo, composite, rf (aerial) or vhs. Scanlines: none, soft, medium or hard.\n"
        "# Amount: 0 to 1.\n"
        "analog_filter = %s\n"
        "analog_standard = %s\n"
        "analog_signal = %s\n"
        "analog_scanlines = %s\n"
        "analog_amount = %.2f\n"
        "# TV menu skin (Ctrl+Alt+N; tray menu > TV menu > Skin), by name: smoke, navy, green, amber,\n"
        "# teletext, purple, silver, crimson, sakura, teal, graphite, rose gold, ice, sunset, neon.\n"
        "tv_skin = %s\n"
        "# TV menu: where it sits (left, centre, right), how dark its glass is (light, medium, dark), soft sounds.\n"
        "tv_position = %s\n"
        "tv_glass = %s\n"
        "tv_sounds = %s\n"
        "# TV menu language: auto (Japanese for the Japanese skins, otherwise English), en, ja, es, fr, de, it, pt,\n"
        "# zh-hans, zh-hant or ko.\n"
        "tv_language = %s\n"
        "# TV sound settings (TV menu: SOUND pages). Volume, mute and balance are Windows' own. Bass, treble\n"
        "# and the effects need Equalizer APO (free) installed: StereoForge writes stereoforge.txt for it.\n"
        "# snd_mode: standard, music, movie, voice or custom. Bass and treble: -10 to 10. snd_voice (clear\n"
        "# voice) and snd_width (surround width): 0 off, 1, 2. snd_loudness: true or false.\n"
        "snd_mode = %s\n"
        "snd_bass = %d\n"
        "snd_treble = %d\n"
        "snd_voice = %d\n"
        "snd_width = %d\n"
        "snd_loudness = %s\n"
        "# Live translation (Ctrl+Alt+L; TV menu: TRANSLATE page), made for Japanese-only games: Japanese text\n"
        "# on screen read on this PC (PaddleOCR, downloaded once into models\\translate) and translated into\n"
        "# English by Google Translate (free, online, no key; unofficial, so it may be limited at times).\n"
        "# tr_area: screen (the whole game) or bottom. tr_engine: offline (Opus-MT on this PC: Japanese and Korean\n"
        "# to English, no limits, simpler English), google (free, no key, limited at times) or\n"
        "# microsoft (Microsoft Translator with your own key; Azure's free tier is 2 million characters a\n"
        "# month). To add a key: paste it here as tr_key = <key> and save; it's stored encrypted for your\n"
        "# Windows account (tr_key_microsoft). tr_microsoft_region: your Translator resource's region\n"
        "# (e.g. australiaeast), or global.\n"
        "# tr_reader: offline (PaddleOCR) or windows (Windows' text recognition).\n"
        "# tr_learn: learning mode, furigana over the kanji and romaji with each translation (Ctrl+Alt+J).\n"
        "# tr_caption_place: under (each translation just below its text), bottom or top (one bar).\n"
        "# tr_pixel_fonts: smooth retro pixel text a little before Windows' reader reads it.\n"
        "# tr_region: read only this part of the picture, x,y,w,h as fractions (0.05,0.70,0.90,0.28 = a\n"
        "# dialogue box at the bottom); set by Ctrl+Alt+R and kept per game; empty = the whole tr_area.\n"
        "# tr_avoid: boxes the captions keep off (prompts, a crosshair), written like flat_rects; flat_rects'\n"
        "# HUD boxes are kept clear too. Your own names and terms: models\\translate\\glossary.txt.\n"
        "tr_enabled = %s\n"
        "tr_region = %s\n"
        "tr_avoid = %s\n"
        "tr_area = %s\n"
        "tr_engine = %s\n"
        "tr_key_microsoft = %s\n"
        "tr_microsoft_region = %s\n"
        "tr_reader = %s\n"
        "tr_learn = %s\n"
        "tr_caption_place = %s\n"
        "tr_pixel_fonts = %s\n"
        "tr_online_told = %s\n"
        "# TV picture settings, like a TV's own picture menu (TV menu: PICTURE and ADVANCED pages), on the\n"
        "# finished picture, the same in both eyes. pic_mode: standard, vivid, cinema, game or custom (the\n"
        "# modes set the values below; changing one makes it custom). Brightness, contrast, colour, tint and\n"
        "# sharpness: -50 to 50 (0 = as it comes). pic_temp: cool, normal, warm1 or warm2. pic_gamma: -3 to 3.\n"
        "# pic_black (black level boost): 0 off, 1 low, 2 high. pic_nr (noise reduction): 0 off to 3 high.\n"
        "# 2D mode (Ctrl+Alt+2): no 3D and no depth model; the lens goes to 2D (built-in output) for full\n"
        "# sharpness, and the TV picture settings and analogue filter still apply.\n"
        "mode_2d = %s\n"
        "pic_mode = %s\n"
        "pic_brightness = %d\n"
        "pic_contrast = %d\n"
        "pic_colour = %d\n"
        "pic_tint = %d\n"
        "pic_sharpness = %d\n"
        "pic_temp = %s\n"
        "pic_gamma = %d\n"
        "pic_black = %d\n"
        "pic_nr = %d\n"
        "# Minutes with 3D off before the depth model is unloaded to free graphics memory (0 = never).\n"
        "idle_unload_minutes = %d\n"
        "\n"
        "# Graphics card number, or -1 for the one with the most memory.\n"
        "gpu_index = %d\n",
        Narrow(windowTitle).c_str(), b(autoStart), Narrow(depthModel).c_str(), v3Size, depthWidth, depthSquare, Narrow(depthNorm).c_str(), Narrow(depthOutput).c_str(),
        strength, convergence, depthCurve, temporal, edgeSigma, steps, depthMaxRate, renderScale, b(swapEyes), Narrow(output).c_str(), b(keyboardHook), b(gameDepth), Narrow(sbsGames).c_str(), gameDepthScale, gameDepthSmoothing, gunPop, gunRange,
        nearRange, flatTop, flatBottom, Narrow(flatRects).c_str(), srLatency, Narrow(srPath).c_str(), b(showStats),
        dominantEye == 1 ? "left" : dominantEye == 2 ? "right" : "none", dominance, gapFill, shiftSharpen, edgeGrow, edgeSmooth, edgeFade, hudDepth, ghostReduce, sbsTab ? "tab" : "sbs", b(motionComp), b(steadyEdges), mode == 1 ? "game" : mode == 2 ? "video" : mode == 3 ? "auto" : "custom", b(collectFrames), collectEvery,
        b(realDepth), Narrow(realDepthModel).c_str(), roundness, ipdMm, screenWidthMm, realDepthEvery,
        b(cropPass), cropSize, cropEvery, b(softEdges), softEvery, b(autoConvergence), b(aiGapFill), b(analogFilter), Narrow(AnalogStandardName(analogStandard)).c_str(), Narrow(AnalogSignalName(analogSignal)).c_str(),
        Narrow(AnalogScanName(analogScanlines)).c_str(), analogAmount, Narrow(LowerAscii(TvSkinShort(tvSkin))).c_str(),
        tvPosition == 1 ? "centre" : tvPosition == 2 ? "right" : "left", tvGlass == 0 ? "light" : tvGlass == 2 ? "dark" : "medium", b(tvSounds),
        [&] { static const char* c[] = { "auto", "en", "ja", "es", "fr", "de", "it", "pt", "zh-hans", "zh-hant", "ko" }; return c[std::clamp(tvLanguage, 0, 10)]; }(),
        Narrow(SndModeName(sndMode)).c_str(), sndBass, sndTreble, sndVoice, sndWidth, b(sndLoudness),
        b(trEnabled), Narrow(trRegion).c_str(), Narrow(trAvoid).c_str(), trArea == 1 ? "bottom" : "screen", trEngine == 3 ? "microsoft" : trEngine == 1 ? "offline" : "google", Narrow(trKeyMicrosoft).c_str(), trMsRegion.empty() ? "global" : Narrow(trMsRegion).c_str(), trReader == 1 ? "windows" : "offline", b(trLearn), trCaption == 1 ? "bottom" : trCaption == 2 ? "top" : "under", b(trPixel), b(trOnlineTold),
        b(mode2d), Narrow(PicModeName(picMode)).c_str(), picBrightness, picContrast, picColour, picTint, picSharpness,
        Narrow(PicTempName(picTemp)).c_str(), picGamma, picBlack, picNr,
        idleUnloadMinutes, gpuIndex);

    fprintf(f,
        "\n"
        "# Karaoke (TV menu, KARAOKE page): the mic's volume through the speakers (0 to 1.5), its echo\n"
        "# (off, room, karaoke or hall), and whether each song's settings are remembered (karaoke_songs.txt).\n"
        "karaoke_mic_volume = %.2f\n"
        "karaoke_echo = %s\n"
        "karaoke_remember_songs = %s\n"
        "# The songs' language: japanese (furigana and romaji on the lyrics, with English) or english\n"
        "# (each line in Japanese, with readings and romaji, for learning Japanese).\n"
        "karaoke_song_language = %s\n"
        "# Furigana, readings and romaji with the lyrics (false: just the translation).\n"
        "karaoke_readings = %s\n"
        "# Where the lyrics come from: screen (the video's own on-screen lyrics) or lrclib (timed lyrics\n"
        "# from lrclib.net for the song Windows' media controls say is playing).\n"
        "karaoke_lyrics_from = %s\n"
        "# Online lyrics: each line translated too (English songs into Japanese, Japanese songs into English).\n"
        "karaoke_translate = %s\n",
        karMicVolume, karEcho == 0 ? "off" : karEcho == 1 ? "room" : karEcho == 3 ? "hall" : "karaoke", b(karRemember), karLang == 1 ? "english" : "japanese", b(karLearn), karSource == 1 ? "lrclib" : "screen", b(karTranslate));

    if (!extraLines.empty())
    {
        fprintf(f, "\n# Settings this version of StereoForge ignores (from an older or newer version). They do nothing;\n# they are only kept so that version still finds them. Delete any you don't need.\n");
        for (const std::wstring& l : extraLines) fprintf(f, "%s\n", Narrow(l).c_str());
    }
    fprintf(f,
        "\n"
        "# Per-game settings: [game: program.exe], then any of the settings above that should be different\n"
        "# for that game (sbs = true: the game shows side-by-side 3D itself; auto_start = false: don't start\n"
        "# 3D by itself). The tray menu's \"Remember these settings for this game\" makes one.\n");
    for (const auto& pr : profiles)
    {
        fprintf(f, "\n[game: %s]\n", Narrow(pr.first).c_str());
        for (const auto& kv : pr.second)
            fprintf(f, "%s = %s\n", Narrow(kv.first).c_str(), Narrow(kv.second).c_str());
    }
    const bool ok = fflush(f) == 0;
    fclose(f);
    if (!ok || !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

void Config::ApplyMode(bool video)
{
    // Game: what costs a lot of graphics time off; the depth model on every frame,
    // like video. Video: everything for the best picture.
    realDepth   = video;
    cropPass    = false;   // close-up depth: no measurable gain on real stereo footage (v57n pruning pass), so off in both
    softEdges   = video;
    steadyEdges = true;
    motionComp  = true;
    autoConvergence = true;   // close-ups come out no further than wide shots, in both
    depthMaxRate = 30;   // depth updated up to 30 times a second in both (leaves the graphics card room for the game or browser)
}
