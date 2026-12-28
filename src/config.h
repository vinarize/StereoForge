// StereoForge - settings, logging and small helpers.
#pragma once
#include <map>
#include <string>
#include <vector>

struct Config
{
    // Puts a mode's extras into these settings (game: false, video: true).
    void ApplyMode(bool video);
    // Which window to turn into 3D automatically (part of its title, any case).
    std::wstring windowTitle = L"Phantom Blade";
    bool  autoStart   = true;     // start 3D as soon as that window appears

    // Depth model: "zipdepthhd" / "zipdepthsharp" (ZipDepth HD), "zipdepth" (672 x 384),
    // "v3" (Depth Anything 3 Mono Large), "v2" (Depth Anything V2 Small, the fallback),
    // or a path to another .onnx file (relative to StereoForge.exe's folder).
    std::wstring depthModel = L"auto";   // auto: ZipDepth HD (MIT, in the release zip), or your ZipDepth HD Sharp if it is in models
    int   v3Size      = 364;      // V3 input size: 252, 364, 518, 728 or 1036 (bigger = finer, slower)
    int   depthWidth  = 518;      // V2 / other models: input width (multiple of 14)
    int   depthSquare = 0;        // other models: square input of this size (0 = keep the picture's shape)
    std::wstring depthNorm   = L"imagenet";    // other models' input: imagenet, half (0.5/0.5) or unit (0..1)
    std::wstring depthOutput = L"disparity";   // other models' output: disparity (bigger = nearer) or depth

    int   squareSize  = 0;        // (worked out at start-up, not saved: square input in use, or 0)

    // The 3D look.
    float strength    = 0.008f;   // max shift per eye, fraction of picture width (0.008 = 0.8%)
    float convergence = 0.40f;    // depth that sits at the screen: 0 = all pops out, 1 = all behind
    float depthCurve  = 1.0f;     // >1 pushes more of the scene back, <1 brings it forward
    float temporal    = 0.35f;    // 0..0.9 depth smoothing between frames (less flicker, more lag)
    float edgeSigma   = 0.08f;    // how strongly depth edges snap to colour edges (smaller = sharper)
    int   steps       = 48;       // parallax search steps (quality vs speed)
    int   depthMaxRate = 30;      // most depth updates a second (0 = every frame); lower leaves more GPU for the game (and the browser)
    float renderScale = 1.0f;     // per-eye resolution relative to the game (0.5 = half)
    bool  swapEyes    = false;

    // Where the 3D goes: "direct" (StereoForge weaves it for the Odyssey itself) or
    // "stereoloom" (sent to Stereo Loom, which must be running).
    std::wstring output = L"direct";

    // Catch StereoForge's hotkeys with a keyboard hook, so they also work in
    // games that block other programs' hotkeys. Turn off for games with strict
    // anti-cheat (hotkeys then work only where the game allows them).
    bool keyboardHook = true;
    // Window titles (parts of them, ";" between) of games that already show
    // real side-by-side 3D themselves (wiz3D, a game's own 3D mode...).
    std::wstring sbsGames;
    bool halfWidthEyes = false;   // runtime only: the lens shows each eye half the columns, so render half

    // The game's own depth, shared by the StereoForge ReShade add-on, replaces
    // the AI depth whenever it's available.
    bool  gameDepth      = true;
    float gameDepthScale = 0.05f;   // smaller = more depth difference up close, flatter far away
    float gameDepthSmoothing = 0.6f;  // against shimmer from TAA / upscalers: 0 = off
    float gunPop = 0.0f;              // game depth: extra pop-out for the gun, 0 .. 1
    float gunRange = 0.002f;          // game depth: what counts as "the gun" (fraction of the far plane, about 2 m)
    // AI depth: the same close-up pop-out (gun_pop) for the nearest part of the
    // scene (this fraction of the depth range, 0.15 = the nearest 15%).
    float nearRange = 0.15f;
    // AI depth: bands kept flat at the screen (fractions of the picture height),
    // for subtitles, health bars and other HUD along the top or bottom edge.
    float flatTop = 0.0f, flatBottom = 0.0f;
    // Boxes kept flat at the screen (crosshair, minimap, health...), each
    // "x,y,w,h" as fractions of the picture, ";" between, up to 8.
    std::wstring flatRects;
    struct Rect { float x, y, w, h; };
    std::vector<Rect> FlatRectList() const;
    static std::vector<Rect> ParseRects(const std::wstring& text);
    static std::wstring RectText(const std::vector<Rect>& rects);

    // After this many minutes with 3D off, the depth model is unloaded to free
    // graphics memory (0 = never). It's loaded and warmed up again for the next game.
    int idleUnloadMinutes = 10;

    // 0: both eyes share the 3D shift; 1 / 2: the left / right eye is
    // dominant and sees the game's picture untouched, the other eye gets
    // all of the shift (fewer warped edges where it matters most).
    int   dominantEye = 1;     // left by default
    float edgeFade = 0.0f;     // "floating window" at the outer edges, fraction of the width (0 = off, 0.03 = 3%)
    float hudDepth = 0.0f;     // flat HUD's place: 0 = at the screen, up to 0.5 in front (negative: behind)
    float ghostReduce = 0.0f;  // 0..1: softer blacks and highlights, less ghosting between the eyes
    bool  sbsTab = false;      // side-by-side pass-through input is top-and-bottom instead
    bool  motionComp = true;   // AI depth follows motion in the picture (no delay)
    // Mode: which extras are on. 0 custom (as set one by one), 1 game (fastest: the extras
    // that cost a lot of graphics time off), 2 video (best picture: all of them), 3 auto
    // (video for browsers and video players, game for everything else).
    int   mode = 3;
    // Training-frame collector (Tools menu): saves a picture every collectEvery
    // seconds while 3D is on, for improving the depth model. Off by default.
    bool  collectFrames = false;
    float collectEvery = 3.0f;
    bool  steadyEdges = true;  // small frame-to-frame wobbles of the depth smoothed out where the picture hasn't changed
    // Real-world depth: a metric depth model, run every second or two, sets how much
    // depth each scene gets from how deep it really is (AI depth only).
    bool  realDepth = false;
    std::wstring realDepthModel = L"models\\da3_metric_large.onnx";
    float roundness = 0.35f;       // share of true-to-life depth (1 = real life; the screen shows far less comfortably)
    float ipdMm = 63.0f;           // the distance between your eyes, millimetres
    float screenWidthMm = 0.0f;    // the 3D screen's width in millimetres (0 = ask Windows)
    float realDepthEvery = 1.5f;   // seconds between calibrations
    // Close-up depth: the depth model runs a second time on a crop around the nearest
    // subject, for sharper depth on ears, fingers and hair (AI depth only; costs GPU time).
    bool  cropPass = false;
    float cropSize = 0.5f;         // the crop's width and height, as a fraction of the picture's
    int   cropEvery = 2;           // the crop on every Nth depth map (1 = every one: twice the depth model's GPU time)
    // Soft hair edges: a matting model (MODNet) finds how much of each pixel is a person,
    // so hair moves with the person and shows the right background through it (people only).
    bool  softEdges = false;
    int   softEvery = 3;           // the matte on every Nth depth map (moved with the picture in between)
    float outputWidthMm = 0.0f;    // (not saved) width of the 3D picture on the screen, set each frame
    float dominance = 0.8f;    // with a dominant eye: the other eye's share of the 3D shift (1 = all, 0.5 = even)
    bool  aiGapFill = false;          // AI gap fill: a trained network redraws the gaps beside near objects
    bool  autoConvergence = true;    // automatic pop-out: keeps the main subject the same way out of the screen in every shot (AI depth)
    float gapFill = 0.0f;      // 0..1: gaps behind objects filled from the background instead of stretched (off by default)
    float shiftSharpen = 0.4f;   // 0..1: light sharpening of the shifted eye(s)
    // Analogue filter (Picture extras > Analogue filter): the look of an analogue TV picture,
    // identical in both eyes and still (no noise, no dot crawl), so it adds nothing between the eyes.
    bool  analogFilter = false;
    int   analogStandard = 1;    // 0 NTSC, 1 PAL, 2 SECAM
    int   analogSignal = 3;      // 0 RGB, 1 component, 2 S-Video, 3 composite, 4 RF (aerial), 5 VHS tape
    int   analogScanlines = 0;   // 0 none, 1 soft, 2 medium, 3 hard
    float analogAmount = 1.0f;   // 0..1: how much of it
    int   tvSkin = 0;            // the TV menu's skin (see tvmenu.cpp); the same for every game
    int   tvPosition = 0;        // TV menu: 0 left, 1 centre, 2 right
    int   tvGlass = 1;           // TV menu glass: 0 light, 1 medium, 2 dark
    bool  tvSounds = true;       // TV menu: soft sounds when moving and changing
    int   tvLanguage = 0;        // TV menu language: 0 automatic (Windows' language), 1 English .. 10 Korean (see tvmenu.h)
    bool  picDemo = false;       // (not saved) demo split: TV picture settings on the right half only
    bool  mode2d = false;        // 2D mode: no 3D (no depth model), the lens in 2D; the TV picture settings and filters still apply

    // TV sound settings (the same for every game). Bass, treble and the effects need Equalizer APO (see audio.h).
    int   sndMode = 0;           // 0 Standard, 1 Music, 2 Movie, 3 Voice, 4 Custom
    int   sndBass = 0, sndTreble = 0;   // -10..+10 (1.2 dB a step)
    int   sndVoice = 0;          // clear voice: 0 off, 1 low, 2 high
    int   sndWidth = 0;          // surround width: 0 off, 1 wide, 2 wider
    bool  sndLoudness = false;   // fuller lows and highs (for listening quietly)
    void  ApplySndMode(int mode);

    // Live translation (TV menu: TRANSLATE page; Ctrl+Alt+L). The same for every game.
    // Made first of all for Japanese-only games: Japanese to English by default.
    bool  trEnabled = false;
    int   trSource = 0;          // from: 0 Japanese, 1 English, 2 Chinese, 3 Korean
    int   trTarget = 0;          // into: 0 English, 1 Japanese, 2 Spanish, 3 French, 4 German, 5 Italian, 6 Portuguese, 7/8 Chinese, 9 Korean
    int   trEngine = 2;          // the translator: 1 offline (Opus-MT), 2 Google Translate (free web translator, no key), 3 Microsoft Translator (own key)
    std::wstring trKeyMicrosoft; // the Microsoft Translator key, encrypted for this Windows user (tr_key_microsoft)
    std::wstring trMsRegion;     // its Azure resource's region (empty: a global resource)
    std::wstring trRegion;           // tr_region: the one part of the picture to read (x,y,w,h, fractions), "" = all; per game
    std::wstring trAvoid;            // tr_avoid: boxes captions keep off (the game's prompts, a crosshair), as flat_rects; per game
    int   trArea = 0;            // 0 the whole game picture, 1 its lower part (where dialogue boxes usually are)
    int   trReader = 0;          // what reads the screen: 0 the offline reader (PaddleOCR), 1 Windows' text recognition
    bool  trLearn = false;       // learning mode: furigana and romaji with each translation (Ctrl+Alt+J)
    int   trCaption = 0;         // where the English goes: 0 under each piece of Japanese, 1 a bar at the bottom, 2 at the top
    bool  trOnlineTold = false;  // tr_online_told: the one-time note that read text goes to Google / Microsoft
    bool  trPixel = true;        // smooth pixel fonts a little before reading (retro games)

    // Karaoke (TV menu KARAOKE page). The mic itself always starts off.
    float karMicVolume = 0.7f;   // the mic through the speakers, 0..1.5
    int   karEcho = 2;           // 0 off, 1 room, 2 karaoke, 3 hall
    int   karLang = 0;           // the song's language: 0 Japanese (readings on its lyrics, English), 1 English (each line in Japanese with readings and romaji)
    int   karSource = 0;         // where the lyrics come from: 0 the video itself (read off the screen), 1 LRCLIB (timed lyrics online)
    bool  karTranslate = false;  // online lyrics: each line translated too (English songs into Japanese, Japanese songs into English)
    bool  karLearn = true;       // furigana, readings and romaji with the lyrics (off: just the translation)
    bool  karRemember = true;    // remember mic, echo and music volume for each song (by its window title)
    std::wstring trKeyPlain;     // (not saved) an API key just pasted into the settings file as tr_key
    std::wstring trKeyDeepl;     // the DeepL key, encrypted for this Windows user (tr_key_deepl)
    std::wstring trKeyGoogle;    // the Google key, the same way (tr_key_google)
    const std::wstring& TrKeyFor(int engine) const { static const std::wstring none; return engine == 1 ? trKeyDeepl : engine == 2 ? trKeyGoogle : none; }

    // TV picture settings, like a TV's own picture menu: on the finished picture, the same in both eyes.
    // Values -50..+50 (0 = as it comes). Picture mode sets them all; changing one makes it Custom.
    int   picMode = 0;           // 0 Standard, 1 Vivid, 2 Cinema, 3 Game, 4 Custom
    int   picBrightness = 0, picContrast = 0, picColour = 0, picTint = 0, picSharpness = 0;
    int   picTemp = 1;           // 0 Cool, 1 Normal, 2 Warm 1, 3 Warm 2
    int   picGamma = 0;          // -3..+3 (+ = darker mid-tones, like a cinema gamma)
    int   picBlack = 0;          // black level boost: 0 Off, 1 Low, 2 High
    int   picNr = 0;             // noise reduction (within each frame): 0 Off, 1 Low, 2 Medium, 3 High
    void  ApplyPicMode(int mode);   // Standard / Vivid / Cinema / Game set the values above
    bool  PicNeutral() const;       // all as it comes (nothing to do)
    bool  sharpenLuma = true;    // sharpen brightness only, not each colour channel (no colour fringes; won the bench)
    float edgeSmooth = 0.5f;     // AI depth: smoothed up and down by this many depth-model rows (steadier outlines). 0.5 measured best on real stereo footage
    float edgeGrow = 1.4f;       // AI depth: near edges grown by this many depth-model pixels, so an object's outline moves with it

    // Built-in output: how many refreshes ahead the eye tracking predicts.
    // 1 = snappiest, 2 = Leia's usual, 3 = smoothest on slow frame rates.
    int srLatency = 2;
    // Where Leia's SR runtime is, if not in the usual place (the folder with SimulatedRealityCore.dll).
    std::wstring srPath;
    bool showStats = false;           // the stats window is open (remembered)

    // Per-game settings, by the game's program name (lower case, "doom.exe").
    // Each holds setting = value pairs that replace the main ones while 3D is
    // on that game; "sbs" = true means it shows side-by-side 3D itself.
    using Profile = std::map<std::wstring, std::wstring>;
    std::map<std::wstring, Profile> profiles;
    bool sideBySide = false;          // only in a game's profile: its own side-by-side 3D
    std::vector<std::wstring> extraLines;   // settings this version doesn't know: kept as they were

    int   gpuIndex    = -1;       // -1: the graphics card with the most memory

    bool Load(const std::wstring& path);
    bool Save(const std::wstring& path) const;   // to a new file first, then swapped in (never half-written)

    bool Set(const std::wstring& key, const std::wstring& value);   // false: not a setting
    std::wstring Get(const std::wstring& key) const;                // "" for keys it doesn't know
    void Clamp();
    static const std::vector<std::wstring>& ProfileKeys();          // the settings a game's profile holds
    Profile CaptureProfile() const;                                 // those settings as they are now
    void ApplyProfile(const Profile& p);
};

std::wstring ExeDir();
std::wstring AnalogStandardName(int i);   // analogue filter choices as written in the settings file
std::wstring AnalogSignalName(int i);
std::wstring AnalogScanName(int i);
std::wstring PicModeName(int i);   // TV picture settings, as written in the settings file
std::wstring PicTempName(int i);
std::wstring SndModeName(int i);   // TV sound modes, as written in the settings file
std::wstring Widen(const std::string& s);
std::string  Narrow(const std::wstring& s);

void LogInit(const std::wstring& path);
void Log(const char* fmt, ...);
