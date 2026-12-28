#include "lyrics.h"
#include "lyrics_text.h"
#include "config.h"
#include "study.h"
#include "translate.h"

#include <roapi.h>
#include <winstring.h>
#include <inspectable.h>
#include <winhttp.h>
#include <cwctype>
#include <map>

// Windows.Media.Control, called through its raw WinRT interfaces (MinGW has no header for
// it). The IIDs and method order are Windows' own (from its metadata, as in Microsoft's
// windows-rs bindings); only what's used is named. A named namespace, so GCC can't decide
// the calls never happen (see translate.cpp).
namespace sfmedia
{
    struct IManagerStatics : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE RequestAsync(void** op) = 0;
    };
    struct IManager : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE GetCurrentSession(void** session) = 0;
    };
    struct ISession : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE get_SourceAppUserModelId(HSTRING*) = 0;
        virtual HRESULT STDMETHODCALLTYPE TryGetMediaPropertiesAsync(void** op) = 0;
        virtual HRESULT STDMETHODCALLTYPE GetTimelineProperties(void** timeline) = 0;
        virtual HRESULT STDMETHODCALLTYPE GetPlaybackInfo(void** info) = 0;
    };
    struct IMediaProperties : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE get_Title(HSTRING*) = 0;
        virtual HRESULT STDMETHODCALLTYPE get_Subtitle(HSTRING*) = 0;
        virtual HRESULT STDMETHODCALLTYPE get_AlbumArtist(HSTRING*) = 0;
        virtual HRESULT STDMETHODCALLTYPE get_Artist(HSTRING*) = 0;
    };
    struct ITimeline : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE get_StartTime(INT64*) = 0;
        virtual HRESULT STDMETHODCALLTYPE get_EndTime(INT64*) = 0;
        virtual HRESULT STDMETHODCALLTYPE get_MinSeekTime(INT64*) = 0;
        virtual HRESULT STDMETHODCALLTYPE get_MaxSeekTime(INT64*) = 0;
        virtual HRESULT STDMETHODCALLTYPE get_Position(INT64*) = 0;
        virtual HRESULT STDMETHODCALLTYPE get_LastUpdatedTime(INT64*) = 0;
    };
    struct IPlaybackInfo : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE get_Controls(void**) = 0;
        virtual HRESULT STDMETHODCALLTYPE get_PlaybackStatus(int*) = 0;   // 4 playing, 5 paused
    };
    struct IAsyncOp : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE put_Completed(void*) = 0;
        virtual HRESULT STDMETHODCALLTYPE get_Completed(void**) = 0;
        virtual HRESULT STDMETHODCALLTYPE GetResults(void** result) = 0;
    };
    struct IAsyncInfo : IInspectable
    {
        virtual HRESULT STDMETHODCALLTYPE get_Id(UINT32*) = 0;
        virtual HRESULT STDMETHODCALLTYPE get_Status(int* status) = 0;   // 0 started, 1 completed, 2 canceled, 3 error
    };
}
using namespace sfmedia;

namespace
{
    const GUID kIidStatics = { 0x2050c4ee, 0x11a0, 0x57de, { 0xae, 0xd7, 0xc9, 0x7c, 0x70, 0x33, 0x82, 0x45 } };
    const GUID kIidAsyncInfo = { 0x00000036, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };

    template <class T> void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }

    std::wstring Str(HSTRING h)
    {
        if (!h) return L"";
        UINT32 n = 0;
        const wchar_t* p = WindowsGetStringRawBuffer(h, &n);
        std::wstring s(p ? p : L"", n);
        WindowsDeleteString(h);
        return s;
    }

    // Waits up to ms for a WinRT operation, then gives its result (nullptr if it failed or took too long).
    void* Await(void* op, DWORD ms)
    {
        if (!op) return nullptr;
        IAsyncInfo* info = nullptr;
        void* result = nullptr;
        if (SUCCEEDED(reinterpret_cast<IInspectable*>(op)->QueryInterface(kIidAsyncInfo, reinterpret_cast<void**>(&info))) && info)
        {
            int st = 0;
            const ULONGLONG until = GetTickCount64() + ms;
            while (SUCCEEDED(info->get_Status(&st)) && st == 0 && GetTickCount64() < until) Sleep(10);
            if (st == 1) reinterpret_cast<IAsyncOp*>(op)->GetResults(&result);
            info->Release();
        }
        reinterpret_cast<IInspectable*>(op)->Release();
        return result;
    }

    // GET https://lrclib.net<path>: the answer's body and HTTP status (0: no connection).
    int LrclibGet(const std::wstring& path, std::string& body)
    {
        body.clear();
        int status = 0;
        // LRCLIB asks programs to say who they are.
        HINTERNET s = WinHttpOpen(L"StereoForge karaoke (https://github.com/vinarize/StereoForge)", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        HINTERNET c = s ? WinHttpConnect(s, L"lrclib.net", INTERNET_DEFAULT_HTTPS_PORT, 0) : nullptr;
        HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
        if (r)
        {
            WinHttpSetTimeouts(r, 5000, 5000, 8000, 10000);
            if (WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(r, nullptr))
            {
                DWORD code = 0, len = sizeof(code);
                WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &len, WINHTTP_NO_HEADER_INDEX);
                status = (int)code;
                for (;;)
                {
                    DWORD avail = 0;
                    if (!WinHttpQueryDataAvailable(r, &avail) || !avail) break;
                    std::string chunk(avail, '\0');
                    DWORD got = 0;
                    if (!WinHttpReadData(r, &chunk[0], avail, &got) || !got) break;
                    body.append(chunk.data(), got);
                    if (body.size() > 8 * 1024 * 1024) break;
                }
            }
        }
        if (r) WinHttpCloseHandle(r);
        if (c) WinHttpCloseHandle(c);
        if (s) WinHttpCloseHandle(s);
        return status;
    }
}

OnlineLyrics::~OnlineLyrics() { Stop(); }

void OnlineLyrics::Start(JapaneseStudy* study, int songLang, bool readings, bool translate)
{
    {
        std::lock_guard<std::mutex> l(m_mx);
        m_study = study;
        if (m_lang != songLang || m_readings != readings || m_translate != translate) m_settingsChanged = true;
        m_lang = songLang;
        m_readings = readings;
        m_translate = translate;
    }
    if (m_thread.joinable()) return;
    m_settingsChanged = false;   // (starting: nothing to redo)
    m_quit = false;
    m_playerKey.clear();
    m_lines.clear();
    m_status = L"STARTING";
    m_song.clear();
    m_thread = std::thread(&OnlineLyrics::Run, this);
}

void OnlineLyrics::Stop()
{
    m_quit = true;
    m_cv.notify_all();
    if (m_thread.joinable()) m_thread.join();
}

std::wstring OnlineLyrics::Status()
{
    std::lock_guard<std::mutex> l(m_mx);
    if (m_status != L"FOUND" || !m_hasPlayer) return m_status;
    // With where the player is up to, to compare with the video's own clock.
    double pos = m_pos;
    if (m_playing) pos += (GetTickCount64() - m_posAt) / 1000.0;
    wchar_t b[48];
    const int s = std::max(0, (int)pos);
    swprintf(b, 48, L"FOUND  %d:%02d%s", s / 60, s % 60, m_playing ? L"" : L" PAUSED");
    return b;
}
std::wstring OnlineLyrics::Song() { std::lock_guard<std::mutex> l(m_mx); return m_song; }

bool OnlineLyrics::Now(double offset, std::wstring& line, std::wstring& translation, std::wstring& romaji, std::wstring& next)
{
    std::lock_guard<std::mutex> l(m_mx);
    line.clear(); translation.clear(); romaji.clear(); next.clear();
    if (!m_hasPlayer || m_lines.empty()) return false;
    double pos = m_pos + offset;
    if (m_playing) pos += (GetTickCount64() - m_posAt) / 1000.0;
    int k = -1;
    for (size_t i = 0; i < m_lines.size() && m_lines[i].t <= pos; ++i) k = (int)i;
    if (k < 0) { next = m_lines[0].text; return !next.empty(); }   // (before the first line: what's coming)
    const Lyric& ly = m_lines[k];
    line = ly.text; translation = ly.translation; romaji = ly.romaji;
    if (k + 1 < (int)m_lines.size()) next = m_lines[k + 1].text;
    return !line.empty() || !next.empty();
}

// Finds the song on LRCLIB: by name, artist and length first, then a search by name and
// artist, then a search of everything for the name.
void OnlineLyrics::Fetch(const std::wstring& title, const std::wstring& artist, double duration)
{
    using namespace LyricsText;
    std::wstring track, who;
    CleanSong(title, artist, track, who);
    Log("Karaoke lyrics: looking up \"%s\" by \"%s\" on LRCLIB (player: \"%s\" / \"%s\", %.0f s)",
        Narrow(track).c_str(), Narrow(who).c_str(), Narrow(title).c_str(), Narrow(artist).c_str(), duration);
    // All the versions LRCLIB has: the exact match (name, artist, length) and a search by name and
    // artist; a search of everything for the name too if that finds less than two.
    std::vector<Found> found;
    std::string body;
    int status = 0;
    auto add = [&](const std::wstring& path) {
        const int st = LrclibGet(path, body);
        if (st != 0) status = st == 404 && status != 0 ? status : st;
        if (st == 200) for (Found& f : ParseLrclib(body)) found.push_back(std::move(f));
    };
    if (!track.empty() && !who.empty() && duration > 0)
        add(L"/api/get?track_name=" + UrlEncode(track) + L"&artist_name=" + UrlEncode(who) + L"&duration=" + std::to_wstring((int)std::lround(duration)));
    if (!track.empty() && !who.empty())
        add(L"/api/search?track_name=" + UrlEncode(track) + L"&artist_name=" + UrlEncode(who));
    if (Rank(found, track, who, duration).size() < 2 && !track.empty())
        add(L"/api/search?q=" + UrlEncode(who.empty() ? track : who + L" " + track));
    // Your own .lrc files (the lyrics folder next to StereoForge) come first when they match.
    {
        std::vector<Found> files;
        WIN32_FIND_DATAW fd;
        const std::wstring dir = ExeDir() + L"\\lyrics\\";
        HANDLE h = FindFirstFileW((dir + L"*.lrc").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE)
        {
            do
            {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                FILE* fp = _wfopen((dir + fd.cFileName).c_str(), L"rb");
                if (!fp) continue;
                std::string raw;
                char buf[16384];
                size_t n;
                while ((n = fread(buf, 1, sizeof(buf), fp)) > 0 && raw.size() < 1024 * 1024) raw.append(buf, n);
                fclose(fp);
                if (raw.size() >= 3 && (unsigned char)raw[0] == 0xEF && (unsigned char)raw[1] == 0xBB && (unsigned char)raw[2] == 0xBF) raw.erase(0, 3);
                Found f = LrcFileInfo(fd.cFileName, FromUtf8(raw));
                if (!f.synced.empty()) files.push_back(std::move(f));
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
        const std::vector<int> fileOrder = Rank(files, track, who, duration);
        if (!fileOrder.empty()) Log("Karaoke lyrics: %zu of your own lyrics files match", fileOrder.size());
        std::vector<Found> merged;
        for (int i : fileOrder) merged.push_back(files[i]);
        if (!merged.empty() && status == 0) status = 200;   // (no internet needed for these)
        // (Then LRCLIB's, after them: kept apart so a file always comes first.)
        std::lock_guard<std::mutex> l(m_mx);
        m_fileVersions = std::move(merged);
    }
    if (m_quit) return;
    const std::vector<int> order = Rank(found, track, who, duration);
    std::lock_guard<std::mutex> l(m_mx);
    m_versions = std::move(m_fileVersions);
    m_fileVersions.clear();
    for (int i : order) m_versions.push_back(found[i]);
    m_version = 0;
    if (status == 0) { m_status = L"NO INTERNET"; Log("Karaoke lyrics: couldn't reach lrclib.net"); return; }
    if (m_versions.empty())
    {
        bool instrumental = false, plain = false;
        for (const Found& f : found) { instrumental |= f.instrumental; plain |= !f.instrumental; }
        m_status = found.empty() ? L"NOT FOUND" : instrumental && !plain ? L"INSTRUMENTAL" : L"NO TIMINGS";
        m_song = who.empty() ? track : who + L" - " + track;
        Log("Karaoke lyrics: %s (%zu results)", Narrow(m_status).c_str(), found.size());
        return;
    }
    UseVersion(0);
    Log("Karaoke lyrics: found %s, %zu version(s) with timings", Narrow(m_song).c_str(), m_versions.size());
}

// One of the versions found (m_mx held): its lines, ready for translations and readings.
void OnlineLyrics::UseVersion(int i)
{
    using namespace LyricsText;
    if (m_versions.empty()) return;
    m_version = std::clamp(i, 0, (int)m_versions.size() - 1);
    const Found& f = m_versions[m_version];
    m_lines.clear();
    ++m_gen;
    for (const Line& ln : ParseLrc(f.synced)) m_lines.push_back(Lyric{ ln.t, ln.text, L"", L"" });
    m_song = f.artist + L" - " + f.track;
    m_status = m_lines.empty() ? L"NO TIMINGS" : L"FOUND";
    Log("Karaoke lyrics: version %d of %zu (%zu timed lines, %.0f s, first line at %.1f s)", m_version + 1, m_versions.size(),
        m_lines.size(), f.duration, m_lines.empty() ? 0.0 : m_lines[0].t);
}

void OnlineLyrics::NextVersion(int d)
{
    std::lock_guard<std::mutex> l(m_mx);
    if (m_versions.size() < 2) return;
    m_versionWant = (m_version + d + (int)m_versions.size()) % (int)m_versions.size();
}

std::wstring OnlineLyrics::Version()
{
    std::lock_guard<std::mutex> l(m_mx);
    if (m_versions.empty()) return L"-";
    const int v = m_versionWant >= 0 ? m_versionWant : m_version;
    const int s = (int)std::lround(m_versions[v].duration);
    wchar_t b[48];
    swprintf(b, 48, L"%d OF %zu %s (%d:%02d)", v + 1, m_versions.size(), m_versions[v].source == L"FILE" ? L"FILE" : L"", s / 60, s % 60);
    return b;
}

// The translations and readings for each line (the lines show straight away; these fill in).
void OnlineLyrics::Prepare(int songLang, bool readings, bool translate)
{
    std::vector<std::wstring> texts;
    unsigned gen;
    {
        std::lock_guard<std::mutex> l(m_mx);
        gen = m_gen;
        for (Lyric& ly : m_lines) { ly.translation.clear(); ly.romaji.clear(); texts.push_back(ly.text); }
    }
    // Readings from the word splitter (loaded the first time; it's big).
    if (readings && m_study && !m_study->Loaded() && JapaneseStudy::Installed())
    {
        std::string err;
        if (!m_study->Load(err)) Log("Karaoke lyrics: the word splitter didn't load (%s)", err.c_str());
    }
    const bool canRead = readings && m_study && m_study->Loaded();
    auto annotate = [&](const std::wstring& ja, std::wstring& withReadings, std::wstring& romaji) {
        const std::vector<StudyWord> words = m_study->Words(ja);
        withReadings.clear();
        for (const auto& pc : m_study->Furigana(words)) withReadings += pc.second.empty() ? pc.first : pc.first + L"(" + pc.second + L")";
        romaji = m_study->Romaji(words);
    };
    // Korean lines (K-pop mixes them with English): romaja, Korea's official romanization.
    if (readings)
    {
        std::lock_guard<std::mutex> l(m_mx);
        if (m_gen != gen) return;
        for (Lyric& ly : m_lines) if (LyricsText::HasHangul(ly.text)) ly.romaji = LyricsText::Romaja(ly.text);
    }
    // Japanese songs: the line itself gets its readings (straight away, no translating needed).
    if (songLang == 0 && canRead)
    {
        std::lock_guard<std::mutex> l(m_mx);
        if (m_gen != gen) return;
        for (Lyric& ly : m_lines)
            if (!ly.text.empty() && !LyricsText::HasHangul(ly.text)) { std::wstring wr, ro; annotate(ly.text, wr, ro); if (!wr.empty()) ly.text = wr; ly.romaji = ro; }
    }
    if (!translate) return;
    // Each different line translated once, four at a time.
    std::map<std::wstring, std::wstring> done;
    std::vector<std::wstring> todo;
    for (const std::wstring& t : texts) if (!t.empty() && !done.count(t)) { done[t] = L""; todo.push_back(t); }
    const std::wstring sl = songLang == 1 ? L"en" : L"ja", tl = songLang == 1 ? L"ja" : L"en";
    for (size_t start = 0; start < todo.size(); start += 4)
    {
        if (m_quit) return;
        {
            std::lock_guard<std::mutex> l(m_mx);
            if (m_gen != gen) return;   // (another song, or the settings changed)
        }
        const size_t n = std::min<size_t>(4, todo.size() - start);
        std::vector<std::wstring> out(n), errs(n);
        std::vector<std::thread> th;
        for (size_t k = 0; k < n; ++k)
            th.emplace_back([&, k] {
                // (A Korean line is translated from Korean, whatever the song's language.)
                out[k] = TranslateOnline(todo[start + k], LyricsText::HasHangul(todo[start + k]) ? std::wstring(L"ko") : sl, tl, errs[k]);
            });
        for (auto& t : th) t.join();
        std::lock_guard<std::mutex> l(m_mx);
        if (m_gen != gen) return;
        for (size_t k = 0; k < n; ++k)
        {
            if (!errs[k].empty()) continue;
            std::wstring tr = out[k], ro;
            for (wchar_t& c : tr) if (c == L'\n' || c == L'\r') c = L' ';
            if (songLang == 1 && canRead) { std::wstring wr; annotate(out[k], wr, ro); if (!wr.empty()) tr = wr; }
            for (size_t i = 0; i < texts.size() && i < m_lines.size(); ++i)
                if (texts[i] == todo[start + k]) { m_lines[i].translation = tr; if (songLang == 1 && !LyricsText::HasHangul(texts[i])) m_lines[i].romaji = ro; }
        }
    }
}

void OnlineLyrics::Run()
{
    RoInitialize(RO_INIT_MULTITHREADED);
    IManager* mgr = nullptr;
    {
        HSTRING cls = nullptr;
        const wchar_t* name = L"Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager";
        WindowsCreateString(name, (UINT32)wcslen(name), &cls);
        IManagerStatics* st = nullptr;
        if (SUCCEEDED(RoGetActivationFactory(cls, kIidStatics, reinterpret_cast<void**>(&st))) && st)
        {
            void* op = nullptr;
            if (SUCCEEDED(st->RequestAsync(&op))) mgr = static_cast<IManager*>(Await(op, 5000));
            st->Release();
        }
        WindowsDeleteString(cls);
    }
    if (!mgr)
    {
        std::lock_guard<std::mutex> l(m_mx);
        m_status = L"NO MEDIA CONTROLS";
        Log("Karaoke lyrics: Windows' media controls aren't available");
        RoUninitialize();
        return;
    }
    Log("Karaoke lyrics: reading the player from Windows' media controls");
    ULONGLONG lastProps = 0, lastLog = 0;
    INT64 prevReported = -1;
    std::wstring title, artist;
    bool prepared = false;
    while (!m_quit)
    {
        ISession* session = nullptr;
        mgr->GetCurrentSession(reinterpret_cast<void**>(&session));
        if (!session)
        {
            std::lock_guard<std::mutex> l(m_mx);
            m_hasPlayer = false;
            if (m_status != L"NO PLAYER") { m_status = L"NO PLAYER"; m_lines.clear(); m_playerKey.clear(); m_song.clear(); }
        }
        else
        {
            const ULONGLONG now = GetTickCount64();
            // The song's name (once a second; it's slower to ask for).
            if (now - lastProps > 1000)
            {
                lastProps = now;
                void* op = nullptr;
                if (SUCCEEDED(session->TryGetMediaPropertiesAsync(&op)))
                    if (IMediaProperties* p = static_cast<IMediaProperties*>(Await(op, 1500)))
                    {
                        HSTRING h = nullptr;
                        p->get_Title(&h); title = Str(h);
                        h = nullptr; p->get_Artist(&h); artist = Str(h);
                        p->Release();
                    }
            }
            // Where it's up to: the position the player last reported, moved on by the time since.
            double pos = 0, duration = 0;
            bool playing = false, timed = false;
            void* tlp = nullptr;
            if (SUCCEEDED(session->GetTimelineProperties(&tlp)) && tlp)
            {
                ITimeline* tl = static_cast<ITimeline*>(tlp);
                INT64 p = 0, upd = 0, st = 0, en = 0;
                tl->get_Position(&p); tl->get_LastUpdatedTime(&upd); tl->get_StartTime(&st); tl->get_EndTime(&en);
                duration = (en - st) / 1e7;
                timed = en > st;
                pos = p / 1e7;
                void* ip = nullptr;
                if (SUCCEEDED(session->GetPlaybackInfo(&ip)) && ip)
                {
                    int ps = 0;
                    static_cast<IPlaybackInfo*>(ip)->get_PlaybackStatus(&ps);
                    playing = ps == 4;
                    static_cast<IPlaybackInfo*>(ip)->Release();
                }
                // (A player that says it isn't playing while the position it reports keeps moving is playing.)
                if (!playing && prevReported >= 0 && p != prevReported) playing = true;
                prevReported = p;
                FILETIME ft;
                GetSystemTimeAsFileTime(&ft);
                const INT64 nowFt = ((INT64)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
                const double since = upd > 0 ? (nowFt - upd) / 1e7 : 0.0;
                if (playing && since > 0 && since < 3600) pos += since;
                if (now - lastLog > 5000 && en > st)
                {
                    lastLog = now;
                    Log("Karaoke lyrics: player at %.1f s (%s; it reported %.1f s, %.1f s ago)", pos, playing ? "playing" : "not playing", p / 1e7, since);
                }
                tl->Release();
            }
            session->Release();
            std::wstring key = title + L"\x1f" + artist;
            bool newSong = false;
            {
                std::lock_guard<std::mutex> l(m_mx);
                m_hasPlayer = timed;
                m_pos = pos; m_posAt = GetTickCount64(); m_playing = playing;
                if (!timed && m_status != L"NO TIMING") { if (m_lines.empty()) m_status = L"NO TIMING"; }
                if (!title.empty() && key != m_playerKey)
                {
                    m_playerKey = key;
                    m_lines.clear();
                    ++m_gen;
                    m_status = L"SEARCHING";
                    m_song = title;
                    newSong = true;
                }
            }
            if (newSong)
            {
                Fetch(title, artist, duration);
                prepared = false;
            }
            {
                // Another version of the lyrics picked on the TV menu.
                std::lock_guard<std::mutex> l(m_mx);
                if (m_versionWant >= 0) { UseVersion(m_versionWant); m_versionWant = -1; prepared = false; }
            }
            int lang;
            bool readings, changed, translate;
            {
                std::lock_guard<std::mutex> l(m_mx);
                lang = m_lang; readings = m_readings; translate = m_translate; changed = m_settingsChanged; m_settingsChanged = false;
            }
            if (changed && !newSong && !prepared)
            {
                // Settings changed before the lines were ready: fetch again for clean lines.
                std::lock_guard<std::mutex> l(m_mx);
                m_playerKey.clear();
            }
            else if (changed)
            {
                std::lock_guard<std::mutex> l(m_mx);
                m_playerKey.clear();   // (the readings went into the lines: fetch them again, cleanly)
                prepared = false;
            }
            else if (!prepared)
            {
                bool have;
                { std::lock_guard<std::mutex> l(m_mx); have = !m_lines.empty(); }
                // (On a thread of its own, so the player's position keeps being read meanwhile.)
                if (m_prepThread.joinable()) m_prepThread.join();
                if (have) m_prepThread = std::thread(&OnlineLyrics::Prepare, this, lang, readings, translate);
                prepared = true;
            }
        }
        std::unique_lock<std::mutex> l(m_mx);
        m_cv.wait_for(l, std::chrono::milliseconds(250), [this] { return m_quit.load(); });
    }
    if (m_prepThread.joinable()) m_prepThread.join();
    mgr->Release();
    RoUninitialize();
}
