// Live translation, made first of all for Japanese-only games (emulated or not):
// the text on screen (dialogue boxes, menus, signs) read on this PC by PaddleOCR
// (ocr.h; or Windows' own text recognition), translated into English by Google
// Translate's free web translator, and shown just below each piece of Japanese
// where it is on the screen (or in one caption bar; TvCaption, tvmenu.h).
// Learning mode adds furigana and romaji (study.h).
#pragma once
#include <windows.h>
#include <atomic>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct Config;
class Renderer;
class TvCaption;
class OfflineOcr;
class JapaneseStudy;

// The languages it translates into (index = Config::trTarget; 0 = English).
int TrTargetCount();
// The translator: 2 Google (free web translator), 3 Microsoft Translator (key: the person's own;
// region: the Azure resource's, empty for a global one).
void SetOnlineTranslator(int engine, const std::wstring& key, const std::wstring& region);   // (1: offline)
bool OfflineTranslatorInstalled();   // Opus-MT, Japanese and Korean into English (models\\translate\\mt_ja, mt_ko)
std::wstring TranslateOnline(const std::wstring& text, const std::wstring& sl, const std::wstring& tl, std::wstring& error);
const wchar_t* TrTargetName(int i);     // in its own language, e.g. "DEUTSCH"
const wchar_t* TrTargetShort(int i);    // e.g. "DE"
// The languages it reads (index = Config::trSource; 0 = Japanese).
int TrSourceCount();
const wchar_t* TrSourceName(int i);
const wchar_t* TrSourceShort(int i);

// Where a box of text is in the game's picture (fractions of its width and height).
struct TrBox { float x0 = 0, y0 = 0, x1 = 0, y1 = 0, lineH = 0; };

class LiveTranslate
{
public:
    LiveTranslate();
    ~LiveTranslate();
    // The offline reader and translator: where their files go, and whether they're all there.
    static std::wstring ModelsDir();
    static bool OfflineInstalled();
    static bool ReaderInstalled(const Config& cfg);       // the screen reader's files (offline reader) are there
    static bool TranslatorInstalled(const Config& cfg);   // the offline model, or Google (nothing to install)
    // Once per frame while 3D (or 2D) is on: reads and translates now and then, updates the caption.
    void Tick(Renderer& r, const Config& cfg, HWND nearWnd, TvCaption& caption);
    // Off, or 3D stopped. freeNow: unload the translator now (3D stopped); otherwise it stays loaded
    // for a few minutes in case translation comes straight back on.
    void Stop(TvCaption& caption, bool freeNow = true);
    // For the TV menu: READY, NO KEY, NOT INSTALLED (offline model), NO JAPANESE READER (etc.), or the last error.
    std::wstring Status(const Config& cfg);
    // Installs Windows' text reader for the source language (asks for admin). True if it started.
    bool InstallReader(const Config& cfg);
    void ClearError() { std::lock_guard<std::mutex> l(m_mx); m_lastError.clear(); }   // (a new key)

    // Learning Japanese: the pieces on screen now (Japanese, English), and the word splitter
    // (for furigana, romaji and the word-by-word breakdown, Ctrl+Alt+K).
    std::vector<std::pair<std::wstring, std::wstring>> OnScreen() const;
    JapaneseStudy& Study() { return *m_study; }
    // An area of the game's picture to translate (Ctrl+Alt+R), as fractions of it; off: the whole picture.
    // The Korean reader was just downloaded: load the reader again, with it.
    void ReloadReader() { m_reloadOcr = true; }
    static bool KoreanInstalled();
    void SetRegion(bool on, float x0 = 0, float y0 = 0, float x1 = 1, float y1 = 1);
    // The game being played (its program name), for its own names in models\translate\glossary.txt.
    void SetGame(const std::wstring& exe) { std::lock_guard<std::mutex> l(m_mx); m_game = exe; }
    bool HasRegion() const { return m_region.on; }

private:
    bool InitOcr(int source);
    bool StartOcr(const std::vector<uint8_t>& gray, UINT w, UINT h);
    int  PollOcr(std::vector<std::wstring>& blocks, std::vector<TrBox>& boxes, int source);   // 0 still running, 1 done, -1 failed
    void UpdateCaption(const Config& cfg, HWND nearWnd, TvCaption& caption, const std::wstring& prefix, const std::wstring& tag);
    void Worker();
    void VisionWorker();                // (the offline reader's thread)
    void EnsureThreads();
    static bool UseOffline(const Config& cfg);   // the offline reader (else Windows' reader)
    std::unique_ptr<OfflineOcr> m_ocr;
    std::atomic<bool> m_ocrKorean{ false };   // the offline reader is reading Korean (it found the screen is Korean)
    std::atomic<bool> m_reloadOcr{ false };   // load the reader again (the Korean reader was just downloaded)
    std::unique_ptr<JapaneseStudy> m_study;
    std::atomic<bool> m_wantStudy{ false };
    bool m_learnShown = false;
    bool m_diskLoaded = false;          // translations saved from earlier sessions read in
    void LoadDiskCache();
    const std::wstring* FindTranslation(const std::wstring& prefix, const std::wstring& text);
    std::map<std::wstring, std::wstring> m_fuzzy;   // text -> the cache key of a near-identical text ("" none)
    void SaveToDiskCache(const std::wstring& ja, const std::wstring& en);
    std::map<std::wstring, std::pair<std::vector<std::pair<std::wstring, std::wstring>>, std::wstring>> m_rubyCache;
    ULONGLONG m_installCheck = 0;
    int m_reqEngine = 0;
    bool m_installed = false;

    // OCR
    void* m_engine = nullptr;           // IOcrEngine
    void* m_op = nullptr;               // IAsyncOperation<OcrResult> in flight
    bool m_ocrTried = false, m_ocrOk = false;
    int m_ocrSource = -1;               // the language the reader was made for
    ULONGLONG m_ocrTriedAt = 0;         // (tried again now and then, e.g. after the reader is installed)
    ULONGLONG m_lastGrab = 0;

    // What's on screen: each box of text read, and the ones also read last time
    // (settled: not still printing, fading or scrolling).
    struct Tracked { std::wstring text; TrBox box; ULONGLONG lastSeen; int seen = 0; bool growing = false; };
    std::vector<Tracked> m_tracked;     // what's shown (held steady between reads)
    std::map<std::wstring, int> m_streak[3];   // how many reads in a row each piece has read the same (per kind of read)
    int m_pass = 0, m_readPass = 0;
    ULONGLONG m_lastAnyText = 0;
    std::wstring m_shownKey;            // what the caption shows now (to redraw only on a change)
    ULONGLONG m_emptySince = 0;
    UINT m_ocrW = 0, m_ocrH = 0;        // the picture being read, and the part of the game it is
    float m_ocrTop = 0.0f;

    // The translator thread: one request at a time (the newest wins). Each box of text is
    // translated and cached on its own, so one changing piece doesn't hold up the rest.
    std::thread m_thread;
    std::mutex m_mx;
    std::condition_variable m_cv;
    bool m_quit = false;
    std::vector<std::wstring> m_reqBlocks;
    std::wstring m_reqPrefix;
    std::wstring m_game;            // (under m_mx)
    // models\translate\glossary.txt: your own names and terms (reloaded when the file changes).
    struct GlossaryTerm { std::wstring from, to; };
    std::vector<GlossaryTerm> m_glossary;
    std::wstring m_glossaryGame;
    FILETIME m_glossaryTime{};
    void LoadGlossary(const std::wstring& game);
    bool m_hasReq = false, m_busy = false;
    std::vector<std::wstring> m_doneBlocks, m_doneOut;
    std::wstring m_donePrefix, m_lastError;
    bool m_hasDone = false;
    std::wstring m_reqContext;          // everything on screen, so DeepL knows a word is a menu item

    // Google Cloud Vision: one reading at a time, only when the picture has changed (each costs).
    std::thread m_visThread;
    std::condition_variable m_vcv;
    std::vector<uint8_t> m_visPx;       // the picture for the reader (BGRA)
    std::wstring m_visError;
    int m_visSource = 0;
    UINT m_visW = 0, m_visH = 0;
    float m_visTop = 0.0f, m_visLeft = 0.0f, m_visWFrac = 1.0f, m_visHFrac = 1.0f;
    struct Region { bool on = false; float x0 = 0, y0 = 0, x1 = 1, y1 = 1; } m_region;
    bool m_visHasReq = false, m_visBusy = false, m_visHasDone = false;
    std::vector<std::wstring> m_visBlocks;
    std::vector<TrBox> m_visBoxes;
    std::vector<uint8_t> m_prevThumb, m_sentThumb;
    int m_confirmReads = 0;            // reads made just to confirm new text since the picture last changed
    ULONGLONG m_padReadAt = 0;         // read the screen at this time (a controller button was pressed)
    ULONGLONG m_padPolled = 0;
    WORD m_padButtons = 0;
    ULONGLONG m_visLastCall = 0, m_visFailAt = 0;
    int m_visCalls = 0;
    ULONGLONG m_failAt = 0;             // the last failed request (no new one for a few seconds)
    std::map<std::wstring, std::wstring> m_cache;   // (engine, source, target, text) -> translation
};

// API key storage: encrypted for this Windows user (DPAPI), as text for the settings file.
std::wstring ProtectKey(const std::wstring& plain);
std::wstring UnprotectKey(const std::wstring& stored);
