#include "doctest/doctest.h"

#include "core/pageBuffer.h"

#include <cstddef>
#include <utility>
#include <vector>

namespace
{
    std::vector<unsigned char> makePattern(size_t size, unsigned char first)
    {
        std::vector<unsigned char> bytes(size);
        for (size_t i = 0; i < size; ++i)
            bytes[i] = static_cast<unsigned char>(first + i * 31 + (i >> 8));
        return bytes;
    }

    bool holds(const rasm::PageBuffer &buffer, size_t offset, const std::vector<unsigned char> &expected)
    {
        if (offset + expected.size() > buffer.size())
            return false;
        for (size_t i = 0; i < expected.size(); ++i)
        {
            if (buffer[offset + i] != expected[i])
                return false;
        }
        return true;
    }
}

TEST_CASE("a page buffer keeps its bytes when it grows and shrinks, between the allocator and the system's pages")
{
    const auto small = makePattern(1000, 1);
    const auto large = makePattern(3 * 1024 * 1024 + 5, 7);
    rasm::PageBuffer buffer;
    CHECK(buffer.size() == 0);
    buffer.append(small.data(), 0);
    CHECK(buffer.size() == 0);

    buffer.append(small.data(), small.size());
    buffer.append(large.data(), large.size());
    REQUIRE(buffer.size() == small.size() + large.size());
    CHECK(holds(buffer, 0, small));
    CHECK(holds(buffer, small.size(), large));

    buffer.resize(small.size());
    CHECK(buffer.size() == small.size());
    CHECK(holds(buffer, 0, small));

    buffer.resize(0);
    CHECK(buffer.size() == 0);
    CHECK(buffer.begin() == buffer.end());
}

TEST_CASE("a moved page buffer takes the bytes along")
{
    const auto bytes = makePattern(1024 * 1024, 3);
    rasm::PageBuffer first;
    first.append(bytes.data(), bytes.size());

    rasm::PageBuffer second = std::move(first);
    CHECK(holds(second, 0, bytes));

    rasm::PageBuffer third;
    third = std::move(second);
    CHECK(third.size() == bytes.size());
    CHECK(holds(third, 0, bytes));
}
