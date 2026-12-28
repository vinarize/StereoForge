// Karaoke mic: the PC's default microphone played through the default speakers or
// headphones, with a karaoke echo, so you hear yourself sing over the music
// (Windows' own audio, WASAPI shared mode; a few hundredths of a second behind).
#pragma once
#include <windows.h>
#include <atomic>
#include <string>
#include <thread>

class MicMonitor
{
public:
    ~MicMonitor();
    bool Start(std::string& error);   // (already running: true)
    void Stop();
    bool Running() const { return m_running; }
    void SetVolume(float v) { m_volume = v; }   // 0..1.5
    void SetEcho(int level) { m_echo = level; } // 0 off, 1 room, 2 karaoke, 3 hall
    float Level() const { return m_level; }     // the mic's loudness just now, 0..1 (for a meter)

private:
    void Run();
    std::thread m_thread;
    std::atomic<bool> m_running{ false }, m_quit{ false };
    std::atomic<float> m_volume{ 0.7f }, m_level{ 0.0f };
    std::atomic<int> m_echo{ 2 };
    std::string m_error;
    HANDLE m_started = nullptr;
};
