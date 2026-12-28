// Karaoke lyrics from LRCLIB (lrclib.net, free timed lyrics): the song playing comes from
// Windows' media controls (browsers report YouTube's title, channel and position there),
// its timed lyrics from LRCLIB, and each line is shown as it's sung. Only the song
// playing is looked up (its name and artist are sent to lrclib.net); nothing is kept
// on disk. For learning: each line translated (Google Translate), with readings and romaji.
#pragma once
#include <windows.h>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <cwctype>
#include <cwchar>
#include "lyrics_text.h"

class JapaneseStudy;

class OnlineLyrics
{
public:
    ~OnlineLyrics();
    // songLang: 0 Japanese (English translation), 1 English (Japanese translation); readings:
    // furigana as 漢字(かんじ) and romaji with the Japanese.
    void Start(JapaneseStudy* study, int songLang, bool readings, bool translate);
    void Stop();
    bool Running() const { return m_thread.joinable(); }

    // What to show now: the line being sung, its translation and romaji ("" if none), with
    // offset seconds added to the player's position. False when there's nothing to show.
    bool Now(double offset, std::wstring& line, std::wstring& translation, std::wstring& romaji, std::wstring& next);
    std::wstring Status();   // for the TV menu: SEARCHING, FOUND, NOT FOUND, NO TIMINGS, NO PLAYER ...
    std::wstring Song();     // "Artist - Song" as found on LRCLIB (or as the player reports it)
    // LRCLIB often has several people's timings for a song: the next or previous one, and which
    // is in use ("2 OF 5  (3:02)", with that version's length).
    void NextVersion(int d);
    std::wstring Version();

private:
    struct Lyric { double t; std::wstring text, translation, romaji; };
    void Run();
    void Fetch(const std::wstring& title, const std::wstring& artist, double duration);
    void Prepare(int songLang, bool readings, bool translate);
    void UseVersion(int i);

    std::thread m_thread, m_prepThread;
    std::atomic<bool> m_quit{ false };
    std::mutex m_mx;
    std::condition_variable m_cv;
    JapaneseStudy* m_study = nullptr;
    int m_lang = 0;
    bool m_readings = true;
    bool m_translate = false;
    bool m_settingsChanged = false;

    // The player (under m_mx).
    std::wstring m_playerKey;        // title + artist as the player reports them
    double m_pos = 0;                // its position, seconds, at m_posAt
    ULONGLONG m_posAt = 0;
    bool m_playing = false;
    bool m_hasPlayer = false;
    // The lyrics (under m_mx).
    std::vector<Lyric> m_lines;
    std::vector<LyricsText::Found> m_versions, m_fileVersions;   // every version with timings, best match first
    int m_version = 0, m_versionWant = -1;
    unsigned m_gen = 0;              // which lines these are (a thread filling in translations checks it)
    std::wstring m_status = L"STARTING", m_song;
};
