// The offline translator: Opus-MT (Helsinki-NLP, Apache 2.0; ONNX versions by Xenova), small
// Marian models for Japanese to English and Korean to English, run on the CPU with ONNX Runtime.
// No limits and nothing sent anywhere; weaker than Google's on long sentences, fine for menus.
// Used when Translator is OFFLINE, and instead of Google while Google is limiting requests.
#pragma once
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

// SentencePiece's unigram model (the .spm file), just enough to split text into its pieces.
class SpmUnigram
{
public:
    bool Load(const std::wstring& path);
    // text: UTF-8, already normalised (NFKC). The pieces, best split first.
    std::vector<std::string> Encode(const std::string& text) const;

private:
    std::unordered_map<std::string, float> m_score;
    size_t m_maxLen = 1;   // the longest piece, in bytes
    float m_unkScore = -20.0f;
};

class OfflineTranslator
{
public:
    OfflineTranslator();
    ~OfflineTranslator();
    // dir: the folder with the model's files (Files()); lang: "ja" or "ko".
    bool Load(const std::wstring& dir, std::string& error);
    bool Loaded() const;
    // One piece of text (a line or two) into English. Thread-safe (one at a time).
    std::wstring Translate(const std::wstring& text, std::string& error);

    // Each model's files: in models\translate\mt_ja and models\translate\mt_ko.
    static const wchar_t* const kFiles[5];

private:
    struct Impl;
    std::unique_ptr<Impl> m;
    std::mutex m_mx;
};
