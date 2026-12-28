#pragma once
// Downloads a depth model in the background: resumes an interrupted download
// (a .part file next to it), then checks the size and SHA-256 before putting
// the file in place, so a broken or altered file is never used.
#include <windows.h>
#include <atomic>
#include <string>
#include <thread>
#include <vector>

class ModelDownload
{
public:
    ~ModelDownload();
    // Posts msg to hwnd when finished: wParam 1 = ok, 0 = failed (see Error()).
    bool Start(const std::wstring& dest, const std::vector<std::wstring>& urls, unsigned long long size,
               const std::string& sha256Hex, HWND hwnd, UINT msg);
    bool Busy() const { return m_busy; }
    int Percent() const { return m_percent; }
    const std::wstring& Dest() const { return m_dest; }
    std::string Error() const;

private:
    void Run();
    bool Fetch(const std::wstring& url, const std::wstring& part);
    bool Verify(const std::wstring& part);

    std::thread m_thread;
    std::atomic<bool> m_busy{ false }, m_cancel{ false };
    std::atomic<int> m_percent{ 0 };
    std::wstring m_dest;
    std::vector<std::wstring> m_urls;
    unsigned long long m_size = 0;
    std::string m_sha;
    HWND m_hwnd = nullptr;
    UINT m_msg = 0;
    std::string m_error;
};

// SHA-256 of a file as lowercase hex ("" if it can't be read).
std::string Sha256File(const std::wstring& path);

// A Hugging Face file's published SHA-256 and size (from its download link's headers).
bool HuggingFaceFileInfo(const std::wstring& url, std::string& sha256Hex, unsigned long long& size);
