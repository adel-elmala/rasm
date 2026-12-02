#include "core/threadClock.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#if defined(_M_X64) || defined(_M_IX86) || defined(__x86_64__) || defined(__i386__)
#include <intrin.h>
#define RASM_THREAD_CYCLES 1
#endif
#else
#include <time.h>
#endif

namespace rasm
{
    namespace
    {
#if defined(RASM_THREAD_CYCLES)
        struct CycleRate
        {
            uint64_t cycles = __rdtsc();
            LARGE_INTEGER counter = {};
            LARGE_INTEGER frequency = {};

            CycleRate()
            {
                QueryPerformanceCounter(&counter);
                QueryPerformanceFrequency(&frequency);
            }
        };

        const CycleRate &getCycleStart()
        {
            static const CycleRate start;
            return start;
        }
#endif
    }

    // Windows: QueryThreadCycleTime is exact, while GetThreadTimes moves only at the scheduler's tick (about 15.6 ms), too
    // coarse for one frame; it is the fallback where the cycles' rate cannot be measured. POSIX: CLOCK_THREAD_CPUTIME_ID.
    uint64_t getThreadCpuTicks()
    {
#if defined(RASM_THREAD_CYCLES)
        getCycleStart();
        ULONG64 cycles = 0;
        QueryThreadCycleTime(GetCurrentThread(), &cycles);
        return cycles;
#elif defined(_WIN32)
        FILETIME creation = {}, exit = {}, kernel = {}, user = {};
        GetThreadTimes(GetCurrentThread(), &creation, &exit, &kernel, &user);
        return ((static_cast<uint64_t>(kernel.dwHighDateTime) << 32) | kernel.dwLowDateTime) + ((static_cast<uint64_t>(user.dwHighDateTime) << 32) | user.dwLowDateTime);
#else
        timespec time = {};
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &time);
        return static_cast<uint64_t>(time.tv_sec) * 1000000000ull + static_cast<uint64_t>(time.tv_nsec);
#endif
    }

    double getThreadCpuTicksPerMs()
    {
#if defined(RASM_THREAD_CYCLES)
        const CycleRate &start = getCycleStart();
        LARGE_INTEGER counter = {};
        QueryPerformanceCounter(&counter);
        const uint64_t cycles = __rdtsc();
        const double ms = static_cast<double>(counter.QuadPart - start.counter.QuadPart) * 1000.0 / static_cast<double>(start.frequency.QuadPart);
        return ms > 0.0 ? static_cast<double>(cycles - start.cycles) / ms : 1.0e6;
#elif defined(_WIN32)
        return 1.0e4;
#else
        return 1.0e6;
#endif
    }
}
