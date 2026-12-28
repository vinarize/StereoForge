// The offline screen reader for live translation: PaddleOCR's PP-OCRv5 text
// detector and two text-line recognisers (PP-OCRv3 Japanese, strongest on
// kana; PP-OCRv5, strongest on kanji), run on the CPU with ONNX Runtime. Each
// line is read by both and the more confident reading is kept.
//
// The models (Apache 2.0) live in models\translate and are downloaded by
// StereoForge itself (TV menu, TRANSLATE, Status), checked by size and SHA-256.
#pragma once
#include <memory>
#include <string>
#include <vector>

struct OcrLine
{
    std::wstring text;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;   // in the picture's pixels
    float confidence = 0;
};

class OfflineOcr
{
public:
    OfflineOcr();
    ~OfflineOcr();
    // dir: the folder with ocr_det.onnx, ocr_rec_ja.onnx, ocr_rec_v5.onnx, ocr_dict_ja.txt, ocr_dict_v5.txt.
    bool Load(const std::wstring& dir, std::string& error);
    bool Loaded() const;
    // bgra: w x h pixels, 4 bytes each (blue, green, red, unused). Lines top to bottom.
    bool Read(const std::vector<unsigned char>& bgra, int w, int h, std::vector<OcrLine>& lines, std::string& error);

    // The files it needs (for the download and the "installed?" check).
    static const wchar_t* const kFiles[5];
    // Korean (optional: ocr_rec_ko.onnx and ocr_dict_ko.txt, PP-OCRv5's Korean recogniser).
    // The reader switches by itself: to Korean when the screen reads as Korean and not as
    // Japanese, and back. Korean(): reading Korean now.
    static const wchar_t* const kKoreanFiles[2];
    bool HasKorean() const;
    // (ocr_rec_v6.onnx and ocr_dict_v6.yml, PP-OCRv6's recogniser, used instead of v5's when there.)
    static const wchar_t* const kV6Files[2];
    bool Korean() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};
