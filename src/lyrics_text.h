// Timed lyrics, the plain-text side (no Windows calls, so it can be tested anywhere):
// a song's name and artist from what a player or browser reports (YouTube video
// titles are messy), LRCLIB's JSON answers, and LRC timed lines ("[01:02.50] text").
#pragma once
#include <string>
#include <vector>
#include <cstdint>
#include <cstdlib>
#include <cmath>
#include <algorithm>

namespace LyricsText
{
    struct Line { double t = 0; std::wstring text; };
    struct Found { std::wstring track, artist; double duration = 0; std::wstring synced; bool instrumental = false; std::wstring source = L"LRCLIB"; };

    inline std::wstring FromUtf8(const std::string& s)
    {
        std::wstring o;
        for (size_t i = 0; i < s.size();)
        {
            unsigned char c = (unsigned char)s[i];
            uint32_t cp = c; int n = 0;
            if (c >= 0xF0) { cp = c & 7; n = 3; } else if (c >= 0xE0) { cp = c & 15; n = 2; } else if (c >= 0xC0) { cp = c & 31; n = 1; }
            ++i;
            for (int k = 0; k < n && i < s.size(); ++k, ++i) cp = (cp << 6) | ((unsigned char)s[i] & 63);
            if (cp >= 0x10000) { cp -= 0x10000; o += (wchar_t)(0xD800 + (cp >> 10)); o += (wchar_t)(0xDC00 + (cp & 0x3FF)); }
            else o += (wchar_t)cp;
        }
        return o;
    }

    inline std::string ToUtf8(const std::wstring& w)
    {
        std::string o;
        for (size_t i = 0; i < w.size(); ++i)
        {
            uint32_t cp = (uint16_t)w[i];
            if (cp >= 0xD800 && cp < 0xDC00 && i + 1 < w.size()) { cp = 0x10000 + ((cp - 0xD800) << 10) + ((uint16_t)w[++i] - 0xDC00); }
            if (cp < 0x80) o += (char)cp;
            else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 63)); }
            else if (cp < 0x10000) { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 63)); o += (char)(0x80 | (cp & 63)); }
            else { o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 63)); o += (char)(0x80 | ((cp >> 6) & 63)); o += (char)(0x80 | (cp & 63)); }
        }
        return o;
    }

    // For a web address: letters and digits as they are, everything else %XX (UTF-8).
    inline std::wstring UrlEncode(const std::wstring& w)
    {
        static const char* hex = "0123456789ABCDEF";
        std::wstring q;
        for (unsigned char c : ToUtf8(w))
        {
            if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' || c == '_' || c == '.' || c == '~') q += (wchar_t)c;
            else { q += L'%'; q += (wchar_t)hex[c >> 4]; q += (wchar_t)hex[c & 15]; }
        }
        return q;
    }

    inline std::wstring Trim(std::wstring s)
    {
        const wchar_t* ws = L" \t\r\n-|:\u3000\u2014\u2013\u00b7";
        const size_t a = s.find_first_not_of(ws);
        if (a == std::wstring::npos) return L"";
        const size_t b = s.find_last_not_of(ws);
        return s.substr(a, b - a + 1);
    }

    inline std::wstring Lower(std::wstring s) { for (wchar_t& c : s) if (c < 128) c = (wchar_t)towlower(c); return s; }

    // Bracketed parts go: "(Official MV)", "[Lyrics]", "【MV】", "(캣츠아이)" ...
    inline std::wstring DropBrackets(std::wstring s)
    {
        const wchar_t* open = L"([{\u3010\u300c\uff08";
        const wchar_t* close = L")]}\u3011\u300d\uff09";
        for (bool again = true; again;)
        {
            again = false;
            for (int k = 0; open[k]; ++k)
            {
                const size_t a = s.find(open[k]);
                if (a == std::wstring::npos) continue;
                const size_t b = s.find(close[k], a + 1);
                if (b == std::wstring::npos) continue;
                s.erase(a, b - a + 1);
                again = true;
            }
        }
        return s;
    }

    // Words that video titles add after the song's name.
    inline std::wstring DropVideoWords(std::wstring s)
    {
        static const wchar_t* tails[] = { L"official music video", L"official lyric video", L"official video", L"official audio", L"official mv",
                                          L"music video", L"lyric video", L"lyrics video", L"visualizer", L"official", L" m/v", L" mv", L" lyrics",
                                          L" audio", L" performance video", L" dance practice", L" 4k" };
        for (bool again = true; again;)
        {
            again = false;
            const std::wstring lo = Lower(s);
            for (const wchar_t* t : tails)
            {
                const std::wstring tl = t;
                if (lo.size() >= tl.size() && lo.compare(lo.size() - tl.size(), tl.size(), tl) == 0)
                {
                    s = Trim(s.substr(0, s.size() - tl.size()));
                    again = true;
                    break;
                }
            }
        }
        return s;
    }

    // The song's name and artist from what the player reports. YouTube in a browser gives the
    // video's title and the channel's name: 'Artist - Song (Official Video)', 'ARTIST "SONG" MV',
    // 'Song' from the channel 'Artist - Topic' or 'ArtistVEVO'.
    // " feat. Someone", " ft. Someone", " featuring Someone", "(feat. ...)" already gone with the brackets:
    // the guest isn't part of the song's name, and LRCLIB rarely lists them.
    inline std::wstring DropFeat(std::wstring s)
    {
        const std::wstring lo = Lower(s);
        size_t cut = std::wstring::npos;
        for (const wchar_t* w : { L" feat. ", L" feat ", L" ft. ", L" ft ", L" featuring " })
        {
            const size_t p = lo.find(w);
            if (p != std::wstring::npos && p > 0 && p < cut) cut = p;
        }
        return cut == std::wstring::npos ? s : Trim(s.substr(0, cut));
    }

    inline void CleanSongBase(const std::wstring& title, const std::wstring& artist, std::wstring& track, std::wstring& who);
    inline void CleanSong(const std::wstring& title, const std::wstring& artist, std::wstring& track, std::wstring& who)
    {
        CleanSongBase(title, artist, track, who);
        track = DropFeat(track);
        who = DropFeat(who);
    }

    inline void CleanSongBase(const std::wstring& title, const std::wstring& artist, std::wstring& track, std::wstring& who)
    {
        std::wstring t = title, a = artist;
        for (const wchar_t* tail : { L" - Topic", L"VEVO", L" Official" })
        {
            const std::wstring tl = tail;
            if (a.size() > tl.size() && a.compare(a.size() - tl.size(), tl.size(), tl) == 0) a = a.substr(0, a.size() - tl.size());
        }
        a = Trim(a);
        // A song name in quotes: ARTIST "SONG" or ARTIST 'SONG' (K-pop and J-pop channels do this).
        for (const wchar_t* q : { L"\"", L"\u201c", L"\u2018", L"'", L"\u300c", L"\u300e" })   // (also 「曲名」 and 『曲名』)
        {
            const wchar_t qc = q[0], qe = qc == L'\u201c' ? L'\u201d' : qc == L'\u2018' ? L'\u2019' : qc == L'\u300c' ? L'\u300d'
                                       : qc == L'\u300e' ? L'\u300f' : qc;
            const size_t p = t.find(qc);
            const size_t e = p == std::wstring::npos ? p : t.find(qe, p + 1);
            if (e != std::wstring::npos && e > p + 1)
            {
                const std::wstring before = Trim(DropBrackets(t.substr(0, p)));
                track = Trim(t.substr(p + 1, e - p - 1));
                who = before.empty() ? a : before;
                return;
            }
        }
        t = Trim(DropVideoWords(Trim(DropBrackets(t))));
        for (const wchar_t* sep : { L" - ", L" \u2013 ", L" \u2014 ", L" | " })
        {
            const size_t p = t.find(sep);
            if (p != std::wstring::npos)
            {
                who = Trim(t.substr(0, p));
                track = Trim(DropVideoWords(Trim(t.substr(p + wcslen(sep)))));
                const size_t bar = track.find(L" | ");   // 'Song | Album' leftovers
                if (bar != std::wstring::npos) track = Trim(track.substr(0, bar));
                return;
            }
        }
        // Japanese titles: '曲名 / アーティスト'.
        {
            const size_t p = t.find(L" / ");
            if (p != std::wstring::npos)
            {
                track = Trim(t.substr(0, p));
                who = Trim(t.substr(p + 3));
                return;
            }
        }
        // "feat." and what follows isn't part of the name either.
        for (const wchar_t* f : { L" feat.", L" ft.", L" Feat.", L" Ft." })
        {
            const size_t p = t.find(f);
            if (p != std::wstring::npos) t = Trim(t.substr(0, p));
        }
        track = t;
        who = a;
    }

    // A JSON string starting at s[i] == '"': decoded; i moves past it.
    inline std::wstring JsonString(const std::string& s, size_t& i)
    {
        std::string out;
        ++i;
        while (i < s.size() && s[i] != '"')
        {
            char c = s[i++];
            if (c != '\\' || i >= s.size()) { out += c; continue; }
            char e = s[i++];
            switch (e)
            {
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'b': case 'f': break;
            case 'u':
            {
                if (i + 4 > s.size()) break;
                uint32_t cp = (uint32_t)strtoul(s.substr(i, 4).c_str(), nullptr, 16);
                i += 4;
                if (cp >= 0xD800 && cp < 0xDC00 && i + 6 <= s.size() && s[i] == '\\' && s[i + 1] == 'u')
                {
                    const uint32_t lo = (uint32_t)strtoul(s.substr(i + 2, 4).c_str(), nullptr, 16);
                    if (lo >= 0xDC00 && lo < 0xE000) { cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); i += 6; }
                }
                std::wstring w;
                if (cp >= 0x10000) { cp -= 0x10000; w += (wchar_t)(0xD800 + (cp >> 10)); w += (wchar_t)(0xDC00 + (cp & 0x3FF)); }
                else w += (wchar_t)cp;
                out += ToUtf8(w);
                break;
            }
            default: out += e; break;
            }
        }
        ++i;
        return FromUtf8(out);
    }

    // The tracks in an LRCLIB answer (one object from /api/get, or a list from /api/search).
    inline std::vector<Found> ParseLrclib(const std::string& json)
    {
        std::vector<Found> out;
        Found cur;
        bool inObj = false;
        int depth = 0;
        for (size_t i = 0; i < json.size(); ++i)
        {
            const char c = json[i];
            // (Only braces count: a track is an object at the top, or one in the top list.)
            if (c == '{') { if (++depth == 1) { cur = Found(); inObj = true; } continue; }
            if (c == '}') { if (depth-- == 1 && inObj) { out.push_back(cur); inObj = false; } continue; }
            if (c != '"' || !inObj || depth != 1) continue;
            const std::wstring key = JsonString(json, i);
            while (i < json.size() && (json[i] == ' ' || json[i] == ':')) ++i;
            if (i >= json.size()) break;
            if (json[i] == '"')
            {
                const std::wstring v = JsonString(json, i);
                if (key == L"trackName") cur.track = v;
                else if (key == L"artistName") cur.artist = v;
                else if (key == L"syncedLyrics") cur.synced = v;
            }
            else if (key == L"duration") cur.duration = atof(json.c_str() + i);
            else if (key == L"instrumental") cur.instrumental = json.compare(i, 4, "true") == 0;
            --i;   // (the loop's ++i)
        }
        return out;
    }

    // An .lrc file's own song details: [ti:], [ar:], [length:]; the file name ("Artist - Song.lrc")
    // if it has no tags. The length is the last line's time if it doesn't say.
    inline Found LrcFileInfo(const std::wstring& name, const std::wstring& lrc)
    {
        Found f;
        f.source = L"FILE";
        f.synced = lrc;
        size_t p = 0;
        double last = 0;
        while (p < lrc.size())
        {
            size_t e = lrc.find(L'\n', p);
            if (e == std::wstring::npos) e = lrc.size();
            const std::wstring l = lrc.substr(p, e - p);
            p = e + 1;
            auto tag = [&](const wchar_t* t) -> std::wstring {
                const std::wstring tt = std::wstring(L"[") + t + L":";
                if (l.compare(0, tt.size(), tt) != 0) return L"\x01";
                const size_t c = l.find(L']');
                return c == std::wstring::npos ? L"" : Trim(l.substr(tt.size(), c - tt.size()));
            };
            std::wstring v;
            if ((v = tag(L"ti")) != L"\x01") f.track = v;
            else if ((v = tag(L"ar")) != L"\x01") f.artist = v;
            else if ((v = tag(L"length")) != L"\x01")
            {
                const size_t c = v.find(L':');
                f.duration = c == std::wstring::npos ? wcstod(v.c_str(), nullptr) : wcstod(v.substr(0, c).c_str(), nullptr) * 60 + wcstod(v.substr(c + 1).c_str(), nullptr);
            }
            else if (l.size() > 3 && l[0] == L'[' && iswdigit(l[1]))
            {
                const size_t colon = l.find(L':'), c = l.find(L']');
                if (colon != std::wstring::npos && c != std::wstring::npos && colon < c)
                    last = std::max(last, wcstod(l.substr(1, colon - 1).c_str(), nullptr) * 60 + wcstod(l.substr(colon + 1, c - colon - 1).c_str(), nullptr));
            }
        }
        if (f.track.empty() || f.artist.empty())
        {
            std::wstring stem = name;
            const size_t dot = stem.rfind(L'.');
            if (dot != std::wstring::npos) stem = stem.substr(0, dot);
            const size_t d = stem.find(L" - ");
            if (d != std::wstring::npos) { if (f.artist.empty()) f.artist = Trim(stem.substr(0, d)); if (f.track.empty()) f.track = Trim(stem.substr(d + 3)); }
            else if (f.track.empty()) f.track = Trim(stem);
        }
        if (f.duration <= 0) f.duration = last;
        return f;
    }

    // LRC: "[mm:ss.xx] text" lines (a line can have more than one time); [ar:...] tags and blank
    // lines are left out. In time order.
    inline std::vector<Line> ParseLrc(const std::wstring& lrc)
    {
        std::vector<Line> out;
        size_t p = 0;
        while (p < lrc.size())
        {
            size_t e = lrc.find(L'\n', p);
            if (e == std::wstring::npos) e = lrc.size();
            std::wstring l = lrc.substr(p, e - p);
            p = e + 1;
            std::vector<double> times;
            size_t q = 0;
            while (q < l.size() && l[q] == L'[')
            {
                const size_t c = l.find(L']', q);
                if (c == std::wstring::npos) break;
                const std::wstring tag = l.substr(q + 1, c - q - 1);
                const size_t colon = tag.find(L':');
                if (colon != std::wstring::npos && colon > 0 && iswdigit(tag[0]))
                {
                    const double m = wcstod(tag.substr(0, colon).c_str(), nullptr);
                    const double s = wcstod(tag.substr(colon + 1).c_str(), nullptr);
                    times.push_back(m * 60.0 + s);
                }
                q = c + 1;
            }
            if (times.empty()) continue;
            std::wstring text = l.substr(q);
            while (!text.empty() && (text.back() == L'\r' || text.back() == L' ')) text.pop_back();
            while (!text.empty() && text[0] == L' ') text.erase(0, 1);
            for (double t : times) out.push_back(Line{ t, text });
        }
        std::stable_sort(out.begin(), out.end(), [](const Line& a, const Line& b) { return a.t < b.t; });
        return out;
    }

    inline bool IsHangulSyllable(wchar_t c) { return c >= 0xAC00 && c <= 0xD7A3; }
    inline bool HasHangul(const std::wstring& s) { for (wchar_t c : s) if (IsHangulSyllable(c)) return true; return false; }

    // Korean in Latin letters: Revised Romanization (Korea's official system), with the sound
    // changes between syllables that are always made (a final consonant carried over to a
    // following vowel, nasal and ㄹ assimilation, ㅎ making the next consonant aspirated,
    // 같이 as gachi). Words not in Hangul stay as they are.
    inline std::wstring Romaja(const std::wstring& text)
    {
        static const wchar_t* kInit[19] = { L"g", L"kk", L"n", L"d", L"tt", L"r", L"m", L"b", L"pp", L"s", L"ss", L"", L"j", L"jj", L"ch", L"k", L"t", L"p", L"h" };
        static const wchar_t* kVowel[21] = { L"a", L"ae", L"ya", L"yae", L"eo", L"e", L"yeo", L"ye", L"o", L"wa", L"wae", L"oe", L"yo", L"u", L"wo", L"we", L"wi", L"yu", L"eu", L"ui", L"i" };
        // Each final: how it sounds at the end of a syllable (a class: 0 none, 1 k, 2 n, 3 t, 4 l, 5 m, 6 p, 7 ng),
        // and what it becomes carried over to a vowel (the part left behind first, then the part that moves).
        struct Fin { int cls; const wchar_t* stay; const wchar_t* move; };
        static const Fin kFin[28] = {
            { 0, L"", L"" }, { 1, L"", L"g" }, { 1, L"", L"kk" }, { 1, L"k", L"s" }, { 2, L"", L"n" }, { 2, L"n", L"j" }, { 2, L"", L"n" },
            { 3, L"", L"d" }, { 4, L"", L"r" }, { 1, L"l", L"g" }, { 5, L"l", L"m" }, { 4, L"l", L"b" }, { 4, L"l", L"s" }, { 4, L"l", L"t" },
            { 6, L"l", L"p" }, { 4, L"", L"r" }, { 5, L"", L"m" }, { 6, L"", L"b" }, { 6, L"p", L"s" }, { 3, L"", L"s" }, { 3, L"", L"ss" },
            { 7, L"ng", L"" }, { 3, L"", L"j" }, { 3, L"", L"ch" }, { 1, L"", L"k" }, { 3, L"", L"t" }, { 6, L"", L"p" }, { 3, L"", L"" } };
        static const wchar_t* kClass[8] = { L"", L"k", L"n", L"t", L"l", L"m", L"p", L"ng" };
        std::wstring out;
        for (size_t i = 0; i < text.size(); ++i)
        {
            const wchar_t c = text[i];
            if (!IsHangulSyllable(c)) { out += c; continue; }
            const int sidx = c - 0xAC00, L = sidx / 588, V = (sidx % 588) / 28, T = sidx % 28;
            // The next syllable, if it follows straight on (same word).
            int nL = -1, nV = -1;
            if (i + 1 < text.size() && IsHangulSyllable(text[i + 1]))
            {
                const int n = text[i + 1] - 0xAC00;
                nL = n / 588; nV = (n % 588) / 28;
            }
            (void)nV;
            // This syllable's start: decided by the previous syllable's end (handled there), so only plain here.
            if (!(out.size() && out.back() == L'\x01')) out += kInit[L];
            else out.pop_back();   // (\x01: the start was already written by the sound change)
            out += kVowel[V];
            if (T == 0) continue;
            const Fin& f = kFin[T];
            std::wstring add;
            bool startDone = false;
            if (nL == 11)   // ㅇ: no sound of its own, the final carries over
            {
                if (T == 21) add = L"ng";                         // ㅇ stays
                else if (T == 27) add = L"";                      // ㅎ goes quiet
                else
                {
                    std::wstring mv = f.move;
                    if ((T == 7 || T == 25) && nV == 20) mv = T == 7 ? L"j" : L"ch";   // 같이 gachi, 굳이 guji
                    add = std::wstring(f.stay) + mv;
                }
            }
            else if (nL >= 0)
            {
                const int cls = f.cls;
                if (T == 27 || T == 6 || T == 15)   // ㅎ (ㄶ, ㅀ): the next ㄱ ㄷ ㅈ become ㅋ ㅌ ㅊ
                {
                    const wchar_t* asp = nL == 0 ? L"k" : nL == 3 ? L"t" : nL == 12 ? L"ch" : nullptr;
                    add = T == 6 ? L"n" : T == 15 ? L"l" : L"";
                    if (asp) { add += asp; startDone = true; }
                    else if (T == 27 && nL == 2) add = L"n";   // 놓는 non-neun
                }
                else if ((nL == 2 || nL == 6) && (cls == 1 || cls == 3 || cls == 6))   // before ㄴ ㅁ: k t p become ng n m
                    add = cls == 1 ? L"ng" : cls == 3 ? L"n" : L"m";
                else if (nL == 5 && cls == 4) { add = L"l"; add += L"l"; startDone = true; }          // ㄹㄹ ll
                else if (nL == 2 && cls == 4) { add = L"l"; add += L"l"; startDone = true; }          // ㄹㄴ ll
                else if (nL == 5 && cls == 2) { add = L"l"; add += L"l"; startDone = true; }          // ㄴㄹ ll (신라 silla)
                else if (nL == 5 && (cls == 5 || cls == 7)) { add = kClass[cls]; add += L"n"; startDone = true; }   // ㅁㄹ ㅇㄹ: ㄹ becomes n
                else if (nL == 5 && (cls == 1 || cls == 6)) { add = cls == 1 ? L"ng" : L"m"; add += L"n"; startDone = true; }   // 국립 gungnip
                else add = kClass[cls];
            }
            else add = kClass[f.cls];
            if (nL == 11 && T != 21 && T != 27) startDone = false;   // (the moved consonant is this syllable's; the next starts with its vowel)
            out += add;
            if (startDone) out += L'\x01';
        }
        std::wstring clean;
        for (wchar_t ch : out) if (ch != L'\x01') clean += ch;
        return clean;
    }

    // Every found version with timed lyrics, best first (as Pick chooses), each lyric text once,
    // and only versions of this song (a search of everything also finds other songs).
    inline std::vector<int> Rank(const std::vector<Found>& f, const std::wstring& track, const std::wstring& artist, double duration)
    {
        std::vector<std::pair<double, int>> scored;
        const std::wstring la = Lower(artist), lt = Lower(track);
        for (size_t i = 0; i < f.size(); ++i)
        {
            if (f[i].synced.empty()) continue;
            bool dup = false;
            for (const auto& s : scored) if (f[s.second].synced == f[i].synced) { dup = true; break; }
            if (dup) continue;
            const std::wstring ft = Lower(f[i].track), fa = Lower(f[i].artist);
            if (!lt.empty() && ft.find(lt) == std::wstring::npos && lt.find(ft) == std::wstring::npos) continue;
            const bool artistOk = !la.empty() && (fa.find(la) != std::wstring::npos || la.find(fa) != std::wstring::npos);
            scored.push_back({ (artistOk ? 0 : 1000) + (duration > 0 ? std::fabs(f[i].duration - duration) : 0) + i * 0.01, (int)i });
        }
        std::stable_sort(scored.begin(), scored.end());
        std::vector<int> out;
        for (const auto& s : scored) out.push_back(s.second);
        return out;
    }

    // Which of the found tracks to use: one with timed lyrics, the artist matching if possible,
    // the length closest to the video's (music videos run longer, so only as a tie-break). -1: none.
    inline int Pick(const std::vector<Found>& f, const std::wstring& artist, double duration)
    {
        int best = -1;
        double bestScore = 1e18;
        const std::wstring la = Lower(artist);
        for (size_t i = 0; i < f.size(); ++i)
        {
            if (f[i].synced.empty()) continue;
            const std::wstring fa = Lower(f[i].artist);
            const bool artistOk = !la.empty() && (fa.find(la) != std::wstring::npos || la.find(fa) != std::wstring::npos);
            double score = (artistOk ? 0 : 1000) + (duration > 0 ? std::fabs(f[i].duration - duration) : 0) + i * 0.01;
            if (score < bestScore) { bestScore = score; best = (int)i; }
        }
        return best;
    }
}
