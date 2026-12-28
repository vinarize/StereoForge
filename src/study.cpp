#include "study.h"

#ifndef SF_STUDY_TEST
#include "config.h"
#include <windows.h>
#endif
#define MECAB_STATIC
#include "mecab/mecab.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <string_view>
#include <unordered_map>
#include <cstdint>
#include <climits>

namespace
{
    std::string ToU8(const std::wstring& w)
    {
        std::string o;
        for (size_t i = 0; i < w.size(); ++i)
        {
            uint32_t c = (uint32_t)w[i];
            if (sizeof(wchar_t) == 2 && c >= 0xD800 && c <= 0xDBFF && i + 1 < w.size()) { c = 0x10000 + ((c - 0xD800) << 10) + ((uint32_t)w[++i] - 0xDC00); }
            if (c < 0x80) o += (char)c;
            else if (c < 0x800) { o += (char)(0xC0 | (c >> 6)); o += (char)(0x80 | (c & 0x3F)); }
            else if (c < 0x10000) { o += (char)(0xE0 | (c >> 12)); o += (char)(0x80 | ((c >> 6) & 0x3F)); o += (char)(0x80 | (c & 0x3F)); }
            else { o += (char)(0xF0 | (c >> 18)); o += (char)(0x80 | ((c >> 12) & 0x3F)); o += (char)(0x80 | ((c >> 6) & 0x3F)); o += (char)(0x80 | (c & 0x3F)); }
        }
        return o;
    }
    std::wstring FromU8(std::string_view s)
    {
        std::wstring o;
        for (size_t i = 0; i < s.size();)
        {
            const unsigned char c = (unsigned char)s[i];
            uint32_t cp = 0;
            int n = 0;
            if (c < 0x80) { cp = c; n = 1; }
            else if ((c >> 5) == 6) { cp = c & 0x1F; n = 2; }
            else if ((c >> 4) == 14) { cp = c & 0x0F; n = 3; }
            else if ((c >> 3) == 30) { cp = c & 0x07; n = 4; }
            else { ++i; continue; }
            if (i + n > s.size()) break;
            for (int k = 1; k < n; ++k) cp = (cp << 6) | ((unsigned char)s[i + k] & 0x3F);
            i += n;
            if (sizeof(wchar_t) == 2 && cp >= 0x10000) { cp -= 0x10000; o += (wchar_t)(0xD800 + (cp >> 10)); o += (wchar_t)(0xDC00 + (cp & 0x3FF)); }
            else o += (wchar_t)cp;
        }
        return o;
    }
    bool IsKatakana(wchar_t c) { return c >= 0x30A1 && c <= 0x30F6; }
    bool IsHiragana(wchar_t c) { return c >= 0x3041 && c <= 0x3096; }
    bool IsKana(wchar_t c) { return IsKatakana(c) || IsHiragana(c) || c == 0x30FC; }
    bool IsKanji(wchar_t c) { return (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0x3400 && c <= 0x4DBF) || c == 0x3005 || c == 0x30F6; }
    std::wstring ToHiragana(const std::wstring& s)
    {
        std::wstring o = s;
        for (wchar_t& c : o) if (c >= 0x30A1 && c <= 0x30F6) c = (wchar_t)(c - 0x60);
        return o;
    }
    std::vector<std::string_view> Split(std::string_view s, char d)
    {
        std::vector<std::string_view> v;
        size_t p = 0;
        for (;;)
        {
            const size_t q = s.find(d, p);
            v.push_back(s.substr(p, q == std::string_view::npos ? std::string_view::npos : q - p));
            if (q == std::string_view::npos) break;
            p = q + 1;
        }
        return v;
    }

    // Kana (hiragana; katakana are folded) to Hepburn romaji. ー lengthens the vowel before it
    // with a macron (コード -> kōdo); small っ doubles the next consonant; ん before a vowel or y: n'.
    std::wstring KanaToRomaji(const std::wstring& kana)
    {
        static const std::pair<const wchar_t*, const char*> kTable[] = {
            { L"きゃ", "kya" }, { L"きゅ", "kyu" }, { L"きょ", "kyo" }, { L"しゃ", "sha" }, { L"しゅ", "shu" }, { L"しょ", "sho" }, { L"しぇ", "she" },
            { L"ちゃ", "cha" }, { L"ちゅ", "chu" }, { L"ちょ", "cho" }, { L"ちぇ", "che" }, { L"にゃ", "nya" }, { L"にゅ", "nyu" }, { L"にょ", "nyo" },
            { L"ひゃ", "hya" }, { L"ひゅ", "hyu" }, { L"ひょ", "hyo" }, { L"みゃ", "mya" }, { L"みゅ", "myu" }, { L"みょ", "myo" },
            { L"りゃ", "rya" }, { L"りゅ", "ryu" }, { L"りょ", "ryo" }, { L"ぎゃ", "gya" }, { L"ぎゅ", "gyu" }, { L"ぎょ", "gyo" },
            { L"じゃ", "ja" }, { L"じゅ", "ju" }, { L"じょ", "jo" }, { L"じぇ", "je" }, { L"ぢゃ", "ja" }, { L"ぢゅ", "ju" }, { L"ぢょ", "jo" },
            { L"びゃ", "bya" }, { L"びゅ", "byu" }, { L"びょ", "byo" }, { L"ぴゃ", "pya" }, { L"ぴゅ", "pyu" }, { L"ぴょ", "pyo" },
            { L"ふぁ", "fa" }, { L"ふぃ", "fi" }, { L"ふぇ", "fe" }, { L"ふぉ", "fo" }, { L"てぃ", "ti" }, { L"でぃ", "di" }, { L"とぅ", "tu" }, { L"どぅ", "du" },
            { L"うぃ", "wi" }, { L"うぇ", "we" }, { L"うぉ", "wo" }, { L"ゔぁ", "va" }, { L"ゔぃ", "vi" }, { L"ゔぇ", "ve" }, { L"ゔぉ", "vo" },
            { L"つぁ", "tsa" }, { L"つぃ", "tsi" }, { L"つぇ", "tse" }, { L"つぉ", "tso" }, { L"いぇ", "ye" },
            { L"あ", "a" }, { L"い", "i" }, { L"う", "u" }, { L"え", "e" }, { L"お", "o" },
            { L"か", "ka" }, { L"き", "ki" }, { L"く", "ku" }, { L"け", "ke" }, { L"こ", "ko" },
            { L"さ", "sa" }, { L"し", "shi" }, { L"す", "su" }, { L"せ", "se" }, { L"そ", "so" },
            { L"た", "ta" }, { L"ち", "chi" }, { L"つ", "tsu" }, { L"て", "te" }, { L"と", "to" },
            { L"な", "na" }, { L"に", "ni" }, { L"ぬ", "nu" }, { L"ね", "ne" }, { L"の", "no" },
            { L"は", "ha" }, { L"ひ", "hi" }, { L"ふ", "fu" }, { L"へ", "he" }, { L"ほ", "ho" },
            { L"ま", "ma" }, { L"み", "mi" }, { L"む", "mu" }, { L"め", "me" }, { L"も", "mo" },
            { L"や", "ya" }, { L"ゆ", "yu" }, { L"よ", "yo" },
            { L"ら", "ra" }, { L"り", "ri" }, { L"る", "ru" }, { L"れ", "re" }, { L"ろ", "ro" },
            { L"わ", "wa" }, { L"ゐ", "i" }, { L"ゑ", "e" }, { L"を", "o" }, { L"ん", "n" },
            { L"が", "ga" }, { L"ぎ", "gi" }, { L"ぐ", "gu" }, { L"げ", "ge" }, { L"ご", "go" },
            { L"ざ", "za" }, { L"じ", "ji" }, { L"ず", "zu" }, { L"ぜ", "ze" }, { L"ぞ", "zo" },
            { L"だ", "da" }, { L"ぢ", "ji" }, { L"づ", "zu" }, { L"で", "de" }, { L"ど", "do" },
            { L"ば", "ba" }, { L"び", "bi" }, { L"ぶ", "bu" }, { L"べ", "be" }, { L"ぼ", "bo" },
            { L"ぱ", "pa" }, { L"ぴ", "pi" }, { L"ぷ", "pu" }, { L"ぺ", "pe" }, { L"ぽ", "po" },
            { L"ゔ", "vu" }, { L"ぁ", "a" }, { L"ぃ", "i" }, { L"ぅ", "u" }, { L"ぇ", "e" }, { L"ぉ", "o" },
            { L"ゃ", "ya" }, { L"ゅ", "yu" }, { L"ょ", "yo" }, { L"ゎ", "wa" },
        };
        const std::wstring h = ToHiragana(kana);
        std::wstring out;
        bool doubleNext = false;
        for (size_t i = 0; i < h.size();)
        {
            const wchar_t c = h[i];
            if (c == L'っ') { doubleNext = true; ++i; continue; }
            if (c == 0x30FC)   // ー
            {
                if (!out.empty())
                {
                    wchar_t& v = out.back();
                    if (v == L'a') v = 0x0101; else if (v == L'i') v = 0x012B; else if (v == L'u') v = 0x016B;
                    else if (v == L'e') v = 0x0113; else if (v == L'o') v = 0x014D;
                }
                ++i;
                continue;
            }
            const char* rom = nullptr;
            size_t used = 0;
            for (const auto& e : kTable)
            {
                const size_t n = wcslen(e.first);
                if (h.compare(i, n, e.first) == 0) { rom = e.second; used = n; break; }
            }
            if (!rom) { out += c; ++i; doubleNext = false; continue; }
            std::string r = rom;
            if (doubleNext) { r = (r.compare(0, 2, "ch") == 0 ? "t" : r.substr(0, 1)) + r; doubleNext = false; }
            if (!out.empty() && out.back() == L'n' && i > 0 && h[i - 1] == L'ん' && (strchr("aiueoy", r[0]) != nullptr)) out += L'\'';
            for (char ch : r) out += (wchar_t)ch;
            i += used;
        }
        return out;
    }

    // Furigana for one word: its kanji parts and their readings, matching the kana parts of the
    // word against its reading (切り替える / きりかえる -> 切[き] り 替[か] える).
    bool MatchRuns(const std::vector<std::wstring>& runs, const std::vector<bool>& kanjiRun, size_t ri, const std::wstring& rd, size_t pos,
                   std::vector<std::wstring>& out)
    {
        if (ri == runs.size()) return pos == rd.size();
        if (!kanjiRun[ri])
        {
            const std::wstring k = ToHiragana(runs[ri]);
            if (rd.compare(pos, k.size(), k) != 0) return false;
            out[ri] = L"";
            return MatchRuns(runs, kanjiRun, ri + 1, rd, pos + k.size(), out);
        }
        for (size_t len = 1; pos + len <= rd.size(); ++len)
        {
            out[ri] = rd.substr(pos, len);
            if (MatchRuns(runs, kanjiRun, ri + 1, rd, pos + len, out)) return true;
        }
        return false;
    }
}

struct JapaneseStudy::Impl
{
    std::mutex mx;
    mecab_t* tagger = nullptr;
    std::string dictText;                                   // dict_en.tsv as it is
    std::unordered_multimap<std::string_view, uint32_t> dict; // word -> start of its line
    bool tried = false;
    ~Impl() { if (tagger) mecab_destroy(tagger); }
};

JapaneseStudy::JapaneseStudy() : m(new Impl) {}
JapaneseStudy::~JapaneseStudy() = default;

std::wstring JapaneseStudy::Dir()
{
#ifdef SF_STUDY_TEST
    return L"/tmp/study";
#else
    return ExeDir() + L"\\models\\translate\\study";
#endif
}

bool JapaneseStudy::Installed()
{
#ifdef SF_STUDY_TEST
    return true;
#else
    for (const wchar_t* f : { L"sys.dic", L"matrix.bin", L"char.bin", L"unk.dic", L"dicrc", L"mecabrc", L"dict_en.tsv" })
        if (GetFileAttributesW((Dir() + L"\\" + f).c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    return true;
#endif
}

bool JapaneseStudy::Loaded() const { return m->tagger != nullptr; }

bool JapaneseStudy::Load(std::string& error)
{
    std::lock_guard<std::mutex> l(m->mx);
    if (m->tagger) return true;
    if (m->tried) { error = "couldn't load the word splitter"; return false; }
    m->tried = true;
    const std::string dir = ToU8(Dir());
#ifdef SF_STUDY_TEST
    const std::string rc = dir + "/mecabrc", tsv = dir + "/dict_en.tsv";
#else
    const std::string rc = dir + "\\mecabrc", tsv = dir + "\\dict_en.tsv";
#endif
    std::string a0 = "mecab", a1 = "-d", a2 = dir, a3 = "-r", a4 = rc;
    char* argv[] = { &a0[0], &a1[0], &a2[0], &a3[0], &a4[0] };
    m->tagger = mecab_new(5, argv);
    if (!m->tagger)
    {
        error = std::string("MeCab: ") + mecab_strerror(nullptr);
        return false;
    }
    // The meanings: one line per word and meaning (word, reading, meaning), looked up by word.
#ifdef SF_STUDY_TEST
    std::ifstream f(tsv, std::ios::binary);
#else
    std::ifstream f((Dir() + L"\\dict_en.tsv").c_str(), std::ios::binary);
#endif
    if (f)
    {
        m->dictText.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
        const std::string_view all(m->dictText);
        m->dict.reserve(450000);
        size_t p = 0;
        while (p < all.size())
        {
            size_t e = all.find('\n', p);
            if (e == std::string_view::npos) e = all.size();
            const size_t t = all.find('\t', p);
            if (t != std::string_view::npos && t < e) m->dict.emplace(all.substr(p, t - p), (uint32_t)p);
            p = e + 1;
        }
    }
    return true;
}

std::vector<StudyWord> JapaneseStudy::Words(const std::wstring& text)
{
    std::vector<StudyWord> words;
    std::lock_guard<std::mutex> l(m->mx);
    if (!m->tagger || text.empty()) return words;
    const std::string u = ToU8(text);
    for (const mecab_node_t* n = mecab_sparse_tonode(m->tagger, u.c_str()); n; n = n->next)
    {
        if (n->stat == MECAB_BOS_NODE || n->stat == MECAB_EOS_NODE) continue;
        StudyWord w;
        w.surface = FromU8(std::string_view(n->surface, n->length));
        // IPADIC's features: part of speech, 3 sub-types, conjugation type, form, base form, reading, pronunciation.
        const std::vector<std::string_view> f = Split(n->feature ? n->feature : "", ',');
        const std::string_view pos = f.size() > 0 ? f[0] : std::string_view();
        const std::string_view sub = f.size() > 1 ? f[1] : std::string_view();
        w.base = f.size() > 6 && f[6] != "*" ? FromU8(f[6]) : w.surface;
        std::wstring pron;
        if (f.size() > 7 && f[7] != "*") w.reading = ToHiragana(FromU8(f[7]));
        if (f.size() > 8 && f[8] != "*") pron = FromU8(f[8]);
        bool allKana = !w.surface.empty();
        for (wchar_t c : w.surface) if (!IsKana(c)) allKana = false;
        if (w.reading.empty() && allKana) w.reading = ToHiragana(w.surface);
        const bool symbol = pos == "\xe8\xa8\x98\xe5\x8f\xb7";   // 記号
        w.content = !symbol;
        // ます, た, ない... run on from the verb before them in romaji (shimasu, not shi masu).
        w.attach = pos == "\xe5\x8a\xa9\xe5\x8b\x95\xe8\xa9\x9e" ||                        // 助動詞
                   sub == "\xe6\x8e\xa5\xe5\xb0\xbe" || sub == "\xe9\x9d\x9e\xe8\x87\xaa\xe7\xab\x8b" ||   // 接尾, 非自立
                   (pos == "\xe5\x8a\xa9\xe8\xa9\x9e" && sub == "\xe6\x8e\xa5\xe7\xb6\x9a\xe5\x8a\xa9\xe8\xa9\x9e");   // 助詞,接続助詞 (て)
        // Grammar words get what they do rather than a dictionary entry (を is "(object marker)",
        // not "indicates direct object of action...", and ます isn't "to increase").
        static const std::pair<const wchar_t*, const wchar_t*> kGrammar[] = {
            { L"を", L"(marks the object)" }, { L"は", L"(marks the topic)" }, { L"が", L"(marks the subject; or: but)" },
            { L"に", L"(to, at, in, for)" }, { L"で", L"(at, in, by, with)" }, { L"の", L"(of, 's)" }, { L"と", L"(and, with; quoting)" },
            { L"も", L"(also, too)" }, { L"へ", L"(towards)" }, { L"から", L"(from; because)" }, { L"まで", L"(until, up to)" },
            { L"より", L"(than; from)" }, { L"や", L"(and, among others)" }, { L"か", L"(question marker; or)" }, { L"ね", L"(isn't it? right?)" },
            { L"よ", L"(emphasis: you know)" }, { L"て", L"(links verbs: and then, -ing)" }, { L"ば", L"(if)" }, { L"けど", L"(but)" },
            { L"ます", L"(polite verb ending)" }, { L"です", L"(polite: is, are)" }, { L"だ", L"(is, are)" }, { L"た", L"(past tense)" },
            { L"ない", L"(not)" }, { L"ぬ", L"(not)" }, { L"う", L"(let's; probably)" }, { L"たい", L"(want to)" }, { L"れる", L"(passive; can)" },
            { L"られる", L"(passive; can)" }, { L"せる", L"(make someone do)" }, { L"させる", L"(make someone do)" },
            { L"する", L"to do" }, { L"お", L"(polite prefix)" }, { L"ご", L"(polite prefix)" },
        };
        const bool grammarPos = pos == "\xe5\x8a\xa9\xe8\xa9\x9e" || pos == "\xe5\x8a\xa9\xe5\x8b\x95\xe8\xa9\x9e" ||   // 助詞, 助動詞
                                pos == "\xe6\x8e\xa5\xe9\xa0\xad\xe8\xa9\x9e" || w.base == L"する";              // 接頭詞, する
        if (grammarPos)
            for (const auto& g : kGrammar) if (w.base == g.first) { w.note = g.second; break; }
        // です and だ stand apart in romaji (hōhō desu); the other endings run on (shimasu).
        if (w.base == L"です" || w.base == L"だ") w.attach = false;
        if (symbol) w.romaji = w.surface;
        else if (!pron.empty()) w.romaji = KanaToRomaji(pron);           // (は as a particle is "wa" here)
        else if (!w.reading.empty()) w.romaji = KanaToRomaji(w.reading);
        else w.romaji = w.surface;
        words.push_back(w);
    }
    return words;
}

std::vector<std::pair<std::wstring, std::wstring>> JapaneseStudy::Furigana(const std::vector<StudyWord>& words)
{
    std::vector<std::pair<std::wstring, std::wstring>> out;
    for (const StudyWord& w : words)
    {
        bool anyKanji = false;
        for (wchar_t c : w.surface) if (IsKanji(c)) anyKanji = true;
        if (!anyKanji || w.reading.empty()) { out.emplace_back(w.surface, L""); continue; }
        std::vector<std::wstring> runs;
        std::vector<bool> kanjiRun;
        for (wchar_t c : w.surface)
        {
            const bool k = !IsKana(c);
            if (runs.empty() || kanjiRun.back() != k) { runs.emplace_back(); kanjiRun.push_back(k); }
            runs.back() += c;
        }
        std::vector<std::wstring> rd(runs.size());
        if (MatchRuns(runs, kanjiRun, 0, w.reading, 0, rd))
            for (size_t i = 0; i < runs.size(); ++i) out.emplace_back(runs[i], kanjiRun[i] ? rd[i] : L"");
        else
            out.emplace_back(w.surface, w.reading);
    }
    // Neighbouring pieces without furigana joined (fewer, longer pieces).
    std::vector<std::pair<std::wstring, std::wstring>> merged;
    for (auto& p : out)
    {
        if (!merged.empty() && p.second.empty() && merged.back().second.empty()) merged.back().first += p.first;
        else merged.push_back(p);
    }
    return merged;
}

std::wstring JapaneseStudy::Romaji(const std::vector<StudyWord>& words)
{
    std::wstring s;
    for (const StudyWord& w : words)
    {
        if (w.romaji.empty()) continue;
        const bool punct = !w.content;
        if (!s.empty() && !w.attach && !punct) s += L' ';
        if (punct)
        {
            // Japanese punctuation as English punctuation.
            std::wstring p = w.romaji;
            for (auto& c : p)
                c = c == 0x3002 ? L'.' : c == 0x3001 ? L',' : c == 0xFF01 ? L'!' : c == 0xFF1F ? L'?' : c == 0xFF1A ? L':' :
                    c == 0x300C || c == 0x300D || c == 0x300E || c == 0x300F ? L'"' : c == 0x3000 ? L' ' : c;
            s += p;
        }
        else s += w.romaji;
    }
    // Sentence-style: the first letter capitalised.
    if (!s.empty() && s[0] >= L'a' && s[0] <= L'z') s[0] = (wchar_t)(s[0] - 32);
    return s;
}

std::wstring JapaneseStudy::Meaning(const StudyWord& w)
{
    if (!w.note.empty()) return w.note;
    std::lock_guard<std::mutex> l(m->mx);
    if (m->dict.empty()) return {};
    const std::wstring hira = w.reading;
    for (const std::wstring& key : { w.base, w.surface })
    {
        const std::string k = ToU8(key);
        auto range = m->dict.equal_range(std::string_view(k));
        // (The file lists each word's best entry first: the lowest place wins; one read the same way first.)
        uint32_t best = UINT32_MAX, bestSame = UINT32_MAX;
        for (auto it = range.first; it != range.second; ++it)
        {
            const std::string_view all(m->dictText);
            size_t e = all.find('\n', it->second);
            if (e == std::string_view::npos) e = all.size();
            const std::vector<std::string_view> f = Split(all.substr(it->second, e - it->second), '\t');
            if (f.size() < 3) continue;
            best = std::min(best, it->second);
            if (!hira.empty() && ToHiragana(FromU8(f[1])) == hira) bestSame = std::min(bestSame, it->second);
        }
        const uint32_t pick = bestSame != UINT32_MAX ? bestSame : best;
        if (pick != UINT32_MAX)
        {
            const std::string_view all(m->dictText);
            size_t e = all.find('\n', pick);
            if (e == std::string_view::npos) e = all.size();
            const std::vector<std::string_view> f = Split(all.substr(pick, e - pick), '\t');
            if (f.size() >= 3) return FromU8(f[2]);
        }
    }
    return {};
}
