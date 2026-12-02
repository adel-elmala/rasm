#include "core/threadClock.h"

#include "doctest/doctest.h"

#include <chrono>
#include <cstdint>
#include <thread>

using namespace rasm;

namespace
{
    double getThreadMs(uint64_t start)
    {
        return static_cast<double>(getThreadCpuTicks() - start) / getThreadCpuTicksPerMs();
    }
}

TEST_CASE("the thread clock counts a busy thread's time and not its sleep")
{
    // A busy loop's CPU time is at most its wall time (less when the thread was not scheduled), and above 0; GetThreadTimes,
    // the fallback off x86 Windows, moves in steps of a scheduler tick (about 15.6 ms).
    const uint64_t busyStart = getThreadCpuTicks();
    const auto wallStart = std::chrono::steady_clock::now();
    volatile uint64_t sum = 0;
    while (std::chrono::steady_clock::now() - wallStart < std::chrono::milliseconds(40))
        sum = sum + 1;
    const double wallMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - wallStart).count();
    const double busyMs = getThreadMs(busyStart);
    CHECK(busyMs > 0.0);
    CHECK(busyMs <= wallMs * 1.05 + 16.0);

    const uint64_t sleepStart = getThreadCpuTicks();
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    CHECK(getThreadMs(sleepStart) < 17.0);
}
