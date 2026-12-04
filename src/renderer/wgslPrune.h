// clang-format off
#pragma once

#include <string>

namespace rasm
{
    // Slang 2026.2's WGSL reads a whole struct for each (*p).field of a GpuPtr: a word load per field in each pool's case
    // of gpuPtr.slang's switch, stored into a local struct, of which the code then reads one field. It keeps every load
    // (the cull shader's WGSL was 61 MB, each read of SceneData's 620 words six times over), and Tint and the driver's
    // compiler take minutes on it. This removes, until none is left, the statements whose result nothing reads: a store
    // to a field of a local struct that is never read, an assignment to a local that is never read, and the declaration
    // of a local that is never used, where the value they compute has no side effect (loads, bitcasts, arithmetic,
    // constructors). It reads Slang's output a statement per line; a line it does not know stays.
    void                                pruneWgsl(std::string& text);
}
// clang-format on
