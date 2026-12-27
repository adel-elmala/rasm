// clang-format off
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

namespace rasm
{

    struct CopcWriteDesc
    {
        std::string                 source;                         // a LAS or LAZ file; UTF-8 paths, opened as given
        std::string                 target;                         // the COPC file, replaced when it exists
        uint64_t                    memoryBudget    = 1ull << 30;   // about what it holds of the points at once
        uint32_t                    threads         = 0;            // the caller's is one of them; 0: one for each core
        std::function<void(float)>  progress;                       // called now and then with 0 to 1, on any of the threads
        const std::atomic<bool>*    cancel          = nullptr;      // set it to stop early
    };

    // Sorts a LAS or LAZ file of any size into a COPC file, which CopcFile opens: the same points with the same exact
    // positions, attributes, colors and coordinate system, in point format 6, 7 or 8. Extra bytes and waveforms are left out. It
    // reads the source twice, or three times when its header's bounds are wrong. While it runs it needs 40 to 50 bytes a point
    // of free space beside the target for an aerial scan, and up to four times that for points that fill a volume. Blocks: call
    // it on a thread of your own. False with the reason in error, and then no file is left.
    bool                            writeCopcFile(const CopcWriteDesc& desc, std::string& error);

}
// clang-format on
