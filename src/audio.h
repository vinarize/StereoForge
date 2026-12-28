// Sound controls for the TV menu.
//
//   Volume, mute, balance: the PC's sound output (Windows' own endpoint volume).
//   Game volume: the 3D program's own volume (its audio session).
//   Bass, treble, clear voice, surround width, loudness: Windows has no
//   built-in way for a program to change these for all sound, so they're
//   done by Equalizer APO (a free system-wide sound processor) when it's
//   installed: StereoForge writes its own small settings file for it
//   (stereoforge.txt) and includes it from Equalizer APO's config.txt.
#pragma once
#include <windows.h>
#include <string>

struct Config;

namespace Audio
{
    float Volume();                 // 0..1, or -1 if there's no sound output
    void  SetVolume(float v);
    bool  Muted();
    void  SetMuted(bool m);
    float Balance();                // -1 (left) .. +1 (right)
    void  SetBalance(float b);
    float AppVolume(DWORD pid);     // 0..1 for that program's sound, or -1 if it has none playing
    void  SetAppVolume(DWORD pid, float v);

    // Equalizer APO: 0 ready, 1 not installed, 2 couldn't write its settings.
    int   ProcessorState();
    // Writes the sound effects (bass, treble, clear voice, width, loudness) for Equalizer APO.
    bool  ApplyEffects(const Config& cfg);
    // Not installed: opens Equalizer APO's official download page. Installed: opens its
    // Device Selector (which speakers or headphones it works on). Returns true if it was installed.
    bool  OpenProcessorSetup();
}
