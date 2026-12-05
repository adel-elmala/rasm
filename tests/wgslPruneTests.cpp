#include "renderer/wgslPrune.h"

#include <doctest/doctest.h>

#include <string>

namespace
{
    bool hasLine(const std::string &text, const std::string &line)
    {
        return text.find(line + "\n") != std::string::npos || (text.size() >= line.size() && text.compare(text.size() - line.size(), line.size(), line) == 0);
    }
}

TEST_CASE("pruneWgsl removes a load nothing reads")
{
    std::string text = "fn f(x : u32) -> u32\n"
                       "{\n"
                       "    var _S1 : u32 = gPool0_0[(x)/4];\n"
                       "    var _S2 : u32 = gPool0_0[(x + u32(4))/4];\n"
                       "    var _S3 : f32 = bitcast<f32>(_S1);\n"
                       "    return _S2;\n"
                       "}\n";
    rasm::pruneWgsl(text);
    CHECK(!hasLine(text, "    var _S1 : u32 = gPool0_0[(x)/4];"));
    CHECK(!hasLine(text, "    var _S3 : f32 = bitcast<f32>(_S1);"));
    CHECK(hasLine(text, "    var _S2 : u32 = gPool0_0[(x + u32(4))/4];"));
    CHECK(hasLine(text, "    return _S2;"));
}

TEST_CASE("pruneWgsl keeps only the fields of a local struct that are read, through copies")
{
    std::string text = "fn f(x : u32) -> u32\n"
                       "{\n"
                       "    var _S3 : S_0;\n"
                       "    var _S1 : u32 = gPool0_0[(x)/4];\n"
                       "    var _S2 : u32 = gPool0_0[(x + u32(4))/4];\n"
                       "    _S3.a_0 = _S1;\n"
                       "    _S3.b_0 = _S2;\n"
                       "    var _S4 : S_0 = _S3;\n"
                       "    return _S4.b_0;\n"
                       "}\n";
    rasm::pruneWgsl(text);
    CHECK(!hasLine(text, "    _S3.a_0 = _S1;"));
    CHECK(!hasLine(text, "    var _S1 : u32 = gPool0_0[(x)/4];"));
    CHECK(hasLine(text, "    _S3.b_0 = _S2;"));
    CHECK(hasLine(text, "    var _S2 : u32 = gPool0_0[(x + u32(4))/4];"));
    CHECK(hasLine(text, "    var _S4 : S_0 = _S3;"));
}

TEST_CASE("pruneWgsl keeps a struct read whole and a value with a side effect")
{
    std::string text = "fn f(x : u32)\n"
                       "{\n"
                       "    var _S3 : S_0;\n"
                       "    var _S1 : u32 = gPool0_0[(x)/4];\n"
                       "    _S3.a_0 = _S1;\n"
                       "    var _S5 : u32 = atomicAdd(&(gCounters_0[x]), 1u);\n"
                       "    gPool0_0[(x)/4] = 2u;\n"
                       "    use_0(_S3);\n"
                       "}\n";
    const std::string original = text;
    rasm::pruneWgsl(text);
    CHECK(text == original);
}

// A store to some of a vector's components is read by a read of others: color.rgb *= texel.rgb, then color.w (B50).
TEST_CASE("pruneWgsl keeps a store to a vector's components while the vector is read")
{
    std::string text = "fn f(x : u32, t : vec4<f32>) -> f32\n"
                       "{\n"
                       "    var c_0 : vec4<f32> = vec4<f32>(1.0f);\n"
                       "    var _S1 : vec3<f32> = c_0.xyz * t.xyz;\n"
                       "    c_0.x = _S1.x;\n"
                       "    c_0.xyz = _S1;\n"
                       "    return c_0.w + c_0.y;\n"
                       "}\n";
    const std::string original = text;
    rasm::pruneWgsl(text);
    CHECK(text == original);
}
