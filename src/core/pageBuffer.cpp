#include "core/pageBuffer.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <new>
#include <utility>

// Windows' heap gives blocks this large back itself, and a web page's memory never shrinks.
#if (defined(__APPLE__) || defined(__linux__)) && !defined(__EMSCRIPTEN__)
#define RASM_MAP_PAGES
#include <sys/mman.h>
#endif

namespace rasm
{
    namespace
    {
#if defined(RASM_MAP_PAGES)
        // Below it, a system call and its page faults cost more than what the allocator would keep is worth.
        constexpr size_t MIN_MAPPED_BYTES = 256 * 1024;
#endif
    }

    void *allocatePages(size_t size)
    {
#if defined(RASM_MAP_PAGES)
        if (size >= MIN_MAPPED_BYTES)
        {
            void *data = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            return data != MAP_FAILED ? data : nullptr;
        }
#endif
        return std::malloc(size);
    }

    void freePages(void *data, [[maybe_unused]] size_t size)
    {
        if (data == nullptr)
            return;
#if defined(RASM_MAP_PAGES)
        if (size >= MIN_MAPPED_BYTES)
        {
            munmap(data, size);
            return;
        }
#endif
        std::free(data);
    }

    PageBuffer::PageBuffer(PageBuffer &&other) noexcept : bytes(std::exchange(other.bytes, nullptr)), byteCount(std::exchange(other.byteCount, 0))
    {
    }

    PageBuffer::~PageBuffer()
    {
        freePages(bytes, byteCount);
    }

    PageBuffer &PageBuffer::operator=(PageBuffer &&other) noexcept
    {
        std::swap(bytes, other.bytes);
        std::swap(byteCount, other.byteCount);
        return *this;
    }

    void PageBuffer::resize(size_t newSize)
    {
        if (newSize == byteCount)
            return;
        unsigned char *moved = nullptr;
        if (newSize > 0)
        {
            moved = static_cast<unsigned char *>(allocatePages(newSize));
            if (moved == nullptr)
                throw std::bad_alloc();
            if (byteCount > 0)
                std::memcpy(moved, bytes, std::min(byteCount, newSize));
        }
        freePages(bytes, byteCount);
        bytes = moved;
        byteCount = newSize;
    }

    void PageBuffer::append(const unsigned char *data, size_t count)
    {
        if (count == 0)
            return;
        const size_t first = byteCount;
        resize(first + count);
        std::memcpy(bytes + first, data, count);
    }
}
