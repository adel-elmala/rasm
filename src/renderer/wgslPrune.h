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

    // Slang reads the words of a pool one by one, at byte offsets: gPool0_0[(x + u32(4))/4]. A driver cannot tell that two
    // of them lie side by side, since the sum may wrap, so it reads each alone. Every offset is a multiple of 4: the same
    // word is gPool0_0[(x)/4 + 1u], and neighbours become one wide read (2 to 3 % of a frame on an M4 Pro).
    void                                mergeWgslReads(std::string& text);

    // Slang writes every value as a var, 10,000 of them in the main fragment shader, and Safari allows a function 8192
    // bytes of variables (B58). A local struct used only a field at a time becomes a variable per used field (the
    // particles' advance has six copies of a struct of 1.4 KB, each for one or two fields). A local that nothing writes
    // after its declaration becomes a let, which takes none; one that only copies a uniform goes, and the uniform is
    // read in its place.
    void                                simplifyWgslVariables(std::string& text);

    // A GpuPtr in a uniform struct (the push constants) is a struct of 8 bytes, and WGSL's uniform rules put the field
    // after a struct at a multiple of 16, not at 8, where C++ has it. Chrome takes it at 8, Safari does not (B57). In the
    // structs of the text's uniforms such a field becomes a vec2<u32>, and each read of it makes the GpuPtr. A struct
    // that is used in any other way too (passed to a function that is not inlined) stays, and Safari refuses it.
    void                                unwrapWgslUniformPointers(std::string& text);
}
// clang-format on
