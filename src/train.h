#pragma once
// Training-frame collector: saves pictures from games and videos (and the
// game's own depth, when it's live) for improving the depth model. The
// renderer copies a frame on the graphics card; this shrinks it, skips
// near-duplicates and writes the files on a thread of its own, so the game
// doesn't hitch.
#include <windows.h>
#include <cstdint>
#include <string>
#include <vector>

namespace Training
{
    // Hands one frame over: BGRA pixels (w x h), and optionally the depth
    // StereoForge used (half floats, dw x dh, brighter = nearer; empty for
    // none). Returns false if the writer is still busy (the frame is dropped).
    bool Submit(const std::wstring& folder, std::vector<BYTE> bgra, UINT w, UINT h,
                std::vector<uint16_t> depthHalf, UINT dw, UINT dh, bool gameDepth);

    int Saved();       // frames saved this session
    int WithDepth();   // of them, with the game's own depth
    int Skipped();     // near-duplicates left out
}
