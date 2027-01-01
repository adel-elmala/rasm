// clang-format off
#pragma once

#include <cstddef>

namespace rasm
{
    // Memory for big, short-lived data such as decoded pixels, straight from the system: freeing it gives it back at once.
    // An allocator keeps the big blocks a program frees, and they still count as the process's (P68). Small sizes, and
    // systems whose allocator gives big blocks back itself, use malloc. size is the one it was allocated with.
    void*                       allocatePages(size_t size);
    void                        freePages(void* data, size_t size);

    // Bytes in such memory. Its size changes seldom: each change moves the bytes.
    class PageBuffer
    {
    public:
                                PageBuffer() = default;
                                PageBuffer(const PageBuffer&) = delete;
                                PageBuffer(PageBuffer&& other) noexcept;
                                ~PageBuffer();
        PageBuffer&             operator=(const PageBuffer&) = delete;
        PageBuffer&             operator=(PageBuffer&& other) noexcept;
        void                    resize(size_t newSize);                         // keeps the bytes that fit; the new ones have no set value
        void                    append(const unsigned char* data, size_t count);
        unsigned char*          data()                          { return bytes; }
        const unsigned char*    data() const                    { return bytes; }
        size_t                  size() const                    { return byteCount; }
        const unsigned char*    begin() const                   { return bytes; }
        const unsigned char*    end() const                     { return bytes + byteCount; }
        unsigned char           operator[](size_t index) const  { return bytes[index]; }

    private:
        unsigned char*          bytes           = nullptr;
        size_t                  byteCount       = 0;
    };
}
// clang-format on
