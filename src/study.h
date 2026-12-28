// Learning Japanese with live translation: each piece of Japanese split into words
// with their readings (MeCab, with the IPADIC dictionary), shown as furigana over the
// kanji and as romaji (Hepburn), and a word-by-word breakdown with English meanings
// (JMdict, from the Electronic Dictionary Research and Development Group, CC BY-SA 4.0).
//
// Files, in models\translate\study: the MeCab dictionary (sys.dic, matrix.bin, char.bin,
// unk.dic, dicrc) and dict_en.tsv (word, reading, meaning; made from JMdict).
#pragma once
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

struct StudyWord
{
    std::wstring surface;     // as written
    std::wstring reading;     // in hiragana ("" for punctuation)
    std::wstring base;        // dictionary form (切り替え -> 切り替える)
    std::wstring romaji;
    bool content = true;      // a word worth looking up (not punctuation)
    bool attach = false;      // romaji runs on from the word before (ます, た, ...)
    std::wstring note;        // for grammar words (particles, verb endings): what it does
};

class JapaneseStudy
{
public:
    JapaneseStudy();
    ~JapaneseStudy();
    static std::wstring Dir();                // models\translate\study
    static bool Installed();
    bool Load(std::string& error);            // (once; thread-safe)
    bool Loaded() const;
    std::vector<StudyWord> Words(const std::wstring& text);
    // Furigana: the text in pieces, each with its reading if it has kanji ("" if not).
    std::vector<std::pair<std::wstring, std::wstring>> Furigana(const std::vector<StudyWord>& words);
    std::wstring Romaji(const std::vector<StudyWord>& words);
    // A word's meaning (dictionary form first, then as written); its reading in the dictionary too.
    std::wstring Meaning(const StudyWord& w);

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};
