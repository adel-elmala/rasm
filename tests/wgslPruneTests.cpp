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

TEST_CASE("mergeWgslReads counts a pool's words in place of its bytes")
{
    std::string text = "    let a : u32 = gPool0_0[(x)/4];\n"
                       "    let b : u32 = gPool0_0[(x + u32(4))/4];\n"
                       "    gPool12_0[(x + y * u32(68) + u32(64))/4] = c;\n"
                       "    let d : u32 = gPool0_0[(x + u32(6))/4];\n"
                       "    let e : u32 = other_0[(x + u32(8))/4];\n"
                       "    let f : u32 = gPool0_0[(rows_0[u32(1)] + u32(8))/4];\n"
                       "    let g : u32 = gPool0_0[(u32(8))/4];\n"
                       "    let h : u32 = gPool0_0[(gPool1_0[(x + u32(4))/4] + u32(8))/4];";
    rasm::mergeWgslReads(text);
    CHECK(text == "    let a : u32 = gPool0_0[(x)/4];\n"
                  "    let b : u32 = gPool0_0[(x)/4 + 1u];\n"
                  "    gPool12_0[(x + y * u32(68))/4 + 16u] = c;\n"
                  "    let d : u32 = gPool0_0[(x + u32(6))/4];\n"
                  "    let e : u32 = other_0[(x + u32(8))/4];\n"
                  "    let f : u32 = gPool0_0[(rows_0[u32(1)] + u32(8))/4];\n"
                  "    let g : u32 = gPool0_0[(u32(8))/4];\n"
                  "    let h : u32 = gPool0_0[(gPool1_0[(x)/4 + 1u] + u32(8))/4];");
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

TEST_CASE("simplifyWgslVariables makes a let of a local nothing writes again")
{
    std::string text = "fn f(x : u32) -> u32\n"
                       "{\n"
                       "    var a_0 : u32 = x << 2u;\n"
                       "    var b_0 : u32 = a_0;\n"
                       "    var c_0 : vec2<u32> = vec2<u32>(a_0);\n"
                       "    var d_0 : S_0 = S_0(1u);\n"
                       "    var e_0 : u32 = 0u;\n"
                       "    var f_0 : u32 = 0u;\n"
                       "    var g_0 : u32;\n"
                       "    b_0 = b_0 + 1u;\n"
                       "    c_0[a_0] = 2u;\n"
                       "    use_0(&(d_0));\n"
                       "    if (a_0 == b_0 && a_0 <= 4u) { e_0++; }\n"
                       "    f_0 <<= 1u;\n"
                       "    g_0 = a_0;\n"
                       "    return a_0;\n"
                       "}\n";
    rasm::simplifyWgslVariables(text);
    CHECK(hasLine(text, "    let a_0 : u32 = x << 2u;"));
    CHECK(hasLine(text, "    var b_0 : u32 = a_0;"));
    CHECK(hasLine(text, "    var c_0 : vec2<u32> = vec2<u32>(a_0);"));
    CHECK(hasLine(text, "    var d_0 : S_0 = S_0(1u);"));
    CHECK(hasLine(text, "    var e_0 : u32 = 0u;"));
    CHECK(hasLine(text, "    var f_0 : u32 = 0u;"));
    CHECK(hasLine(text, "    var g_0 : u32;"));
}

TEST_CASE("simplifyWgslVariables reads a uniform in place of its copy")
{
    std::string text = "@binding(8) @group(0) var<uniform> gRows_0 : Rows_0;\n"
                       "fn f() -> u32\n"
                       "{\n"
                       "    var rows_1 : Rows_0 = gRows_0;\n"
                       "    var rows_2 : Rows_0 = gRows_0;\n"
                       "    rows_2.a_0 = 1u;\n"
                       "    return rows_1.a_0 + rows_2.a_0 + s_0.rows_1;\n"
                       "}\n"
                       "fn g() -> u32\n"
                       "{\n"
                       "    var rows_3 : Rows_0 = gRows_0;\n"
                       "    return rows_3.a_0;\n"
                       "}\n"
                       "fn h() -> u32\n"
                       "{\n"
                       "    var rows_3 : Rows_0 = makeRows_0();\n"
                       "    return rows_3.a_0;\n"
                       "}";
    rasm::simplifyWgslVariables(text);
    CHECK(!hasLine(text, "    var rows_1 : Rows_0 = gRows_0;"));
    CHECK(hasLine(text, "    var rows_2 : Rows_0 = gRows_0;"));
    CHECK(hasLine(text, "    return gRows_0.a_0 + rows_2.a_0 + s_0.rows_1;"));
    CHECK(hasLine(text, "    let rows_3 : Rows_0 = gRows_0;")); // h has another rows_3
    CHECK(hasLine(text, "}"));
}

TEST_CASE("unwrapWgslUniformPointers declares a uniform's GpuPtr as two words")
{
    std::string text = "struct GpuPtr_std430_0\n"
                       "{\n"
                       "    @align(8) bits_0 : vec2<u32>,\n"
                       "};\n"
                       "struct Push_0\n"
                       "{\n"
                       "    @align(8) scene_0 : GpuPtr_std430_0,\n"
                       "    @align(8) draw_0 : u32,\n"
                       "    @align(8) scene_01 : GpuPtr_std430_0,\n"
                       "};\n"
                       "@binding(0) @group(0) var<uniform> pc_0 : Push_0;\n"
                       "fn f() -> u32\n"
                       "{\n"
                       "    let p_0 : GpuPtr_std430_0 = pc_0.scene_0;\n"
                       "    return use_0(pc_0.scene_01, pc_0.draw_0) + apc_0.scene_0;\n"
                       "}\n";
    rasm::unwrapWgslUniformPointers(text);
    CHECK(hasLine(text, "    @align(8) scene_0 : vec2<u32>,"));
    CHECK(hasLine(text, "    @align(8) draw_0 : u32,"));
    CHECK(hasLine(text, "    @align(8) scene_01 : vec2<u32>,"));
    CHECK(hasLine(text, "    let p_0 : GpuPtr_std430_0 = GpuPtr_std430_0(pc_0.scene_0);"));
    CHECK(hasLine(text, "    return use_0(GpuPtr_std430_0(pc_0.scene_01), pc_0.draw_0) + apc_0.scene_0;"));
}

TEST_CASE("simplifyWgslVariables splits a local struct used only a field at a time")
{
    std::string text = "struct S_0\n"
                       "{\n"
                       "    @align(16) a_0 : vec3<f32>,\n"
                       "    @align(4) b_0 : array<f32, i32(64)>,\n"
                       "    @align(4) c_0 : u32,\n"
                       "};\n"
                       "fn f() -> f32\n"
                       "{\n"
                       "    var s_1 : S_0;\n"
                       "    var t_1 : S_0;\n"
                       "    s_1.b_0[1] = 2.0f;\n"
                       "    s_1.c_0 = 1u;\n"
                       "    t_1.c_0 = s_1.c_0;\n"
                       "    use_0(t_1);\n"
                       "    return s_1.b_0[s_1.c_0] + u_0.s_1;\n"
                       "}\n";
    rasm::simplifyWgslVariables(text);
    CHECK(hasLine(text, "    var s_1_field_b_0 : array<f32, i32(64)>; var s_1_field_c_0 : u32; "));
    CHECK(hasLine(text, "    s_1_field_b_0[1] = 2.0f;"));
    CHECK(hasLine(text, "    return s_1_field_b_0[s_1_field_c_0] + u_0.s_1;"));
    CHECK(hasLine(text, "    var t_1 : S_0;")); // passed whole
    CHECK(hasLine(text, "    t_1.c_0 = s_1_field_c_0;"));
}

TEST_CASE("unwrapWgslUniformPointers wraps the reads of every uniform of the type")
{
    std::string text = "diagnostic(off, derivative_uniformity);struct GpuPtr_std140_0\n"
                       "{\n"
                       "    @align(16) bits_0 : vec2<u32>,\n"
                       "};\n"
                       "struct GpuPtrRange_0\n"
                       "{\n"
                       "    @align(16) p_0 : GpuPtr_std140_0,\n"
                       "    @align(8) count_0 : u32,\n"
                       "};\n"
                       "struct View_0\n"
                       "{\n"
                       "    @align(16) a_0 : GpuPtr_std140_0,\n"
                       "    @align(16) a_0_0 : GpuPtr_std140_0,\n"
                       "    @align(16) range_0 : GpuPtrRange_0,\n"
                       "};\n"
                       "@binding(0) @group(0) var<uniform> viewA_0 : View_0;\n"
                       "@binding(1) @group(0) var<uniform> viewB_0 : View_0;\n"
                       "fn f() -> u32\n"
                       "{\n"
                       "    let x_0 : u32 = viewA_0.a_0_0.bits_0.x + viewA_0.a_0.bits_0.x;\n"
                       "    let y_0 : GpuPtr_std140_0 = viewB_0.a_0;\n"
                       "    let z_0 : GpuPtr_std140_0 = viewB_0.range_0.p_0;\n"
                       "}\n";
    rasm::unwrapWgslUniformPointers(text);
    CHECK(hasLine(text, "    @align(16) a_0_0 : vec2<u32>,"));
    CHECK(hasLine(text, "    @align(16) p_0 : GpuPtr_std140_0,"));
    CHECK(hasLine(text, "    @align(16) range_0 : GpuPtrRange_0,"));
    CHECK(hasLine(text, "    let x_0 : u32 = GpuPtr_std140_0(viewA_0.a_0_0).bits_0.x + GpuPtr_std140_0(viewA_0.a_0).bits_0.x;"));
    CHECK(hasLine(text, "    let y_0 : GpuPtr_std140_0 = GpuPtr_std140_0(viewB_0.a_0);"));
    CHECK(hasLine(text, "    let z_0 : GpuPtr_std140_0 = viewB_0.range_0.p_0;"));
}

TEST_CASE("unwrapWgslUniformPointers leaves a uniform's struct that a function takes whole")
{
    std::string text = "struct GpuPtr_std430_0\n"
                       "{\n"
                       "    @align(8) bits_0 : vec2<u32>,\n"
                       "};\n"
                       "struct Push_0\n"
                       "{\n"
                       "    @align(8) data_0 : GpuPtr_std430_0,\n"
                       "    @align(8) count_0 : u32,\n"
                       "};\n"
                       "@binding(0) @group(0) var<uniform> pc_0 : Push_0;\n"
                       "fn sum_0( p_0 : ptr<function, Push_0>) -> u32\n"
                       "{\n"
                       "    return (*p_0).data_0.bits_0.x;\n"
                       "}\n"
                       "fn f() -> u32\n"
                       "{\n"
                       "    var copy_0 : Push_0 = pc_0;\n"
                       "    return sum_0(&(copy_0)) + pc_0.data_0.bits_0.x;\n"
                       "}\n";
    const std::string original = text;
    rasm::unwrapWgslUniformPointers(text);
    CHECK(text == original);
}
