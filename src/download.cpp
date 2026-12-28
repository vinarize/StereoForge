#include "download.h"
#include "config.h"   // Log, Narrow
#include <winhttp.h>
#include <bcrypt.h>
#include <cstdio>
#include <cwchar>
#include <algorithm>

namespace
{
    struct Handle
    {
        HINTERNET h = nullptr;
        explicit Handle(HINTERNET x = nullptr) : h(x) {}
        ~Handle() { if (h) WinHttpCloseHandle(h); }
        operator HINTERNET() const { return h; }
    };

    unsigned long long FileSize(const std::wstring& path)
    {
        WIN32_FILE_ATTRIBUTE_DATA fa{};
        if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa)) return 0;
        return ((unsigned long long)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
    }
}

std::string Sha256File(const std::wstring& path)
{
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {};
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    std::string out;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 &&
        BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) == 0)
    {
        std::vector<unsigned char> buf(1 << 20);
        DWORD got = 0;
        bool ok = true;
        while (ReadFile(f, buf.data(), (DWORD)buf.size(), &got, nullptr) && got)
            if (BCryptHashData(hash, buf.data(), got, 0) != 0) { ok = false; break; }
        unsigned char digest[32];
        if (ok && BCryptFinishHash(hash, digest, sizeof(digest), 0) == 0)
        {
            char hex[65];
            for (int i = 0; i < 32; ++i) snprintf(hex + i * 2, 3, "%02x", digest[i]);
            out.assign(hex, 64);
        }
    }
    if (hash) BCryptDestroyHash(hash);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    CloseHandle(f);
    return out;
}

ModelDownload::~ModelDownload()
{
    m_cancel = true;
    if (m_thread.joinable()) m_thread.detach();   // a .part file is kept; the next try resumes it
}

std::string ModelDownload::Error() const { return m_busy ? std::string() : m_error; }

bool ModelDownload::Start(const std::wstring& dest, const std::vector<std::wstring>& urls, unsigned long long size,
                          const std::string& sha256Hex, HWND hwnd, UINT msg)
{
    if (m_busy) return false;
    if (m_thread.joinable()) m_thread.join();
    m_dest = dest; m_urls = urls; m_size = size; m_sha = sha256Hex; m_hwnd = hwnd; m_msg = msg;
    m_error.clear(); m_percent = 0; m_cancel = false; m_busy = true;
    m_thread = std::thread([this] { Run(); });
    return true;
}

void ModelDownload::Run()
{
    const std::wstring part = m_dest + L".part";
    bool ok = false;
    for (const auto& url : m_urls)
    {
        if (m_cancel) break;
        Log("Download: %s from %s", Narrow(m_dest).c_str(), Narrow(url).c_str());
        if (Fetch(url, part) && Verify(part))
        {
            ok = MoveFileExW(part.c_str(), m_dest.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
            if (!ok) m_error = "couldn't move the finished file into place";
            break;
        }
        Log("Download: %s", m_error.c_str());
    }
    if (ok) Log("Download: finished and checked, %s", Narrow(m_dest).c_str());
    m_busy = false;
    if (m_hwnd) PostMessageW(m_hwnd, m_msg, ok ? 1 : 0, 0);
}

bool ModelDownload::Fetch(const std::wstring& url, const std::wstring& part)
{
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = {}, path[2048] = {};
    uc.lpszHostName = host; uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path; uc.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc) || uc.nScheme != INTERNET_SCHEME_HTTPS)
    {
        m_error = "bad address (only https is used)";
        return false;
    }
    Handle session(WinHttpOpen(L"StereoForge", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session) session.h = WinHttpOpen(L"StereoForge", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) { m_error = "couldn't start the download"; return false; }
    WinHttpSetTimeouts(session, 15000, 15000, 30000, 60000);
    Handle conn(WinHttpConnect(session, host, uc.nPort, 0));
    Handle req(conn ? WinHttpOpenRequest(conn, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr);
    if (!req) { m_error = "couldn't connect"; return false; }

    // Resume where an earlier try stopped.
    unsigned long long have = FileSize(part);
    if (m_size && have >= m_size) { DeleteFileW(part.c_str()); have = 0; }
    if (have)
    {
        wchar_t range[64];
        swprintf_s(range, L"Range: bytes=%llu-", have);
        WinHttpAddRequestHeaders(req, range, (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD);
    }
    if (!WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(req, nullptr))
    {
        m_error = "no answer from the server (connection or firewall?)";
        return false;
    }
    DWORD status = 0, len = sizeof(status);
    WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &len, WINHTTP_NO_HEADER_INDEX);
    if (status == 200) have = 0;               // the server sent it all again
    else if (status == 416 && !m_size && have) { return true; }   // already complete (size unknown): the hash check decides
    else if (status != 206)
    {
        char b[64]; snprintf(b, sizeof(b), "the server answered %lu", (unsigned long)status);
        m_error = b;
        return false;
    }
    HANDLE f = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, have ? OPEN_ALWAYS : CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) { m_error = "couldn't write to the models folder"; return false; }
    if (have) { LARGE_INTEGER z{}; SetFilePointerEx(f, z, nullptr, FILE_END); }
    std::vector<char> buf(1 << 16);
    unsigned long long done = have;
    // The total for the progress figure: the known size, else what the server says.
    unsigned long long total = m_size;
    if (!total)
    {
        wchar_t cl[32] = {};
        DWORD cll = sizeof(cl);
        if (WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, cl, &cll, WINHTTP_NO_HEADER_INDEX))
            total = have + wcstoull(cl, nullptr, 10);
    }
    bool ok = true;
    for (;;)
    {
        if (m_cancel) { ok = false; m_error = "cancelled"; break; }
        DWORD got = 0;
        if (!WinHttpReadData(req, buf.data(), (DWORD)buf.size(), &got)) { ok = false; m_error = "the connection dropped (try again to resume)"; break; }
        if (!got) break;
        DWORD wrote = 0;
        if (!WriteFile(f, buf.data(), got, &wrote, nullptr) || wrote != got) { ok = false; m_error = "couldn't write (disk full?)"; break; }
        done += got;
        if (total) m_percent = (int)std::min<unsigned long long>(99, done * 100 / total);
    }
    CloseHandle(f);
    return ok;
}

bool ModelDownload::Verify(const std::wstring& part)
{
    const unsigned long long size = FileSize(part);
    if (m_size && size != m_size)
    {
        char b[96]; snprintf(b, sizeof(b), "wrong size (%llu bytes, expected %llu)", size, m_size);
        m_error = b;
        if (size > m_size) DeleteFileW(part.c_str());
        return false;
    }
    if (!m_sha.empty())
    {
        const std::string got = Sha256File(part);
        if (got != m_sha)
        {
            m_error = "the file doesn't match its known SHA-256, so it wasn't used (deleted)";
            DeleteFileW(part.c_str());
            return false;
        }
    }
    return true;
}

// Hugging Face publishes each large file's SHA-256 and size in the headers of its download
// link (X-Linked-ETag, X-Linked-Size), before the redirect to its file store.
bool HuggingFaceFileInfo(const std::wstring& url, std::string& sha256Hex, unsigned long long& size)
{
    sha256Hex.clear();
    size = 0;
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = L"", path[2048] = L"";
    uc.lpszHostName = host; uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path; uc.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc) || uc.nScheme != INTERNET_SCHEME_HTTPS) return false;
    bool ok = false;
    HINTERNET s = WinHttpOpen(L"StereoForge", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET c = s ? WinHttpConnect(s, host, uc.nPort, 0) : nullptr;
    HINTERNET r = c ? WinHttpOpenRequest(c, L"HEAD", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
    if (r)
    {
        DWORD noRedirect = WINHTTP_DISABLE_REDIRECTS;
        WinHttpSetOption(r, WINHTTP_OPTION_DISABLE_FEATURE, &noRedirect, sizeof(noRedirect));
        WinHttpSetTimeouts(r, 8000, 8000, 10000, 10000);
        if (WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(r, nullptr))
        {
            wchar_t buf[256];
            DWORD len = sizeof(buf);
            if (WinHttpQueryHeaders(r, WINHTTP_QUERY_CUSTOM, L"X-Linked-ETag", buf, &len, WINHTTP_NO_HEADER_INDEX))
            {
                std::string v;
                for (const wchar_t* p = buf; *p; ++p)
                    if ((*p >= L'0' && *p <= L'9') || (*p >= L'a' && *p <= L'f')) v += (char)*p;
                if (v.size() == 64) { sha256Hex = v; ok = true; }
            }
            len = sizeof(buf);
            if (WinHttpQueryHeaders(r, WINHTTP_QUERY_CUSTOM, L"X-Linked-Size", buf, &len, WINHTTP_NO_HEADER_INDEX))
                size = wcstoull(buf, nullptr, 10);
        }
    }
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    if (s) WinHttpCloseHandle(s);
    return ok;
}
