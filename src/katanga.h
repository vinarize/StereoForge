// Publishes the side-by-side 3D picture over the Katanga shared-texture protocol,
// which Stereo Loom (and other Katanga receivers) read directly from the GPU.
//
// The protocol: a named file mapping "Local\KatangaMappedFile" holding one
// 64-bit value, the DXGI shared handle of a Direct3D 11 texture with both eyes
// side by side. A texture typed R8G8B8A8_UNORM_SRGB is read as left eye first.
// The mapping exists only while 3D is running, so receivers can tell when the
// sender has stopped.
#pragma once
#include <windows.h>
#include <cstdint>

class KatangaPublisher
{
public:
    ~KatangaPublisher() { Stop(); }

    bool Publish(HANDLE sharedTextureHandle)
    {
        if (!m_map)
        {
            m_map = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                       sizeof(uint64_t), L"Local\\KatangaMappedFile");
            if (!m_map) return false;
            m_view = static_cast<volatile uint64_t*>(
                MapViewOfFile(m_map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(uint64_t)));
            if (!m_view) { CloseHandle(m_map); m_map = nullptr; return false; }
        }
        *m_view = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(sharedTextureHandle));
        return true;
    }

    void Stop()
    {
        if (m_view)
        {
            *m_view = 0;
            UnmapViewOfFile(const_cast<uint64_t*>(m_view));
            m_view = nullptr;
        }
        if (m_map) { CloseHandle(m_map); m_map = nullptr; }
    }

    bool Active() const { return m_map != nullptr; }

private:
    HANDLE m_map = nullptr;
    volatile uint64_t* m_view = nullptr;
};
