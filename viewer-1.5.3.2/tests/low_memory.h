/* As when the app has nearly used up its memory: as long as this exists, there is no free piece of that size or larger, but one with the size "spare", if given. */
#ifndef LOW_MEMORY_H
#define LOW_MEMORY_H
#include <windows.h>

class LowMemory {
public:
    explicit LowMemory(size_t largest, size_t spare = 0)
    {
        void *const kept = spare ? VirtualAlloc(nullptr, spare, MEM_RESERVE, PAGE_NOACCESS) : nullptr;
        for (size_t n = size_t(1) << 30; n >= largest; n /= 2)
            while (m_count < MOST && (m_blocks[m_count] = VirtualAlloc(nullptr, n, MEM_RESERVE, PAGE_NOACCESS)) != nullptr) m_count++;
        if (kept) VirtualFree(kept, 0, MEM_RELEASE);
    }
    ~LowMemory() { while (m_count) VirtualFree(m_blocks[--m_count], 0, MEM_RELEASE); }
    LowMemory(const LowMemory &) = delete;
    LowMemory &operator=(const LowMemory &) = delete;

private:
    enum { MOST = 4096 };
    void *m_blocks[MOST];
    int m_count = 0;
};
#endif
