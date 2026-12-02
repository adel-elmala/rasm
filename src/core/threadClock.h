// clang-format off
#pragma once

#include <cstdint>

namespace rasm
{
    // The calling thread's CPU time, user and kernel, in ticks: a thread that waits or is not scheduled adds none.
    uint64_t                    getThreadCpuTicks();
    // Ticks per millisecond. On x86 Windows the ticks are the thread's TSC cycles, whose rate is measured against the
    // performance counter since the first call: it is exact to about 1e-5 a second after it.
    double                      getThreadCpuTicksPerMs();
}
// clang-format on
