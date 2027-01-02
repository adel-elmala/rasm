#include "cookShaders.h"
#include "core/cacheFile.h"
#include "platform/paths.h"
#include "renderer/pipelineWarmup.h"
#include "renderer/shaderCompiler.h"
#include "renderer/shaderPack.h"

#include "doctest/doctest.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

namespace
{
    namespace fs = std::filesystem;

    struct PackFolder
    {
        PackFolder() : root(fs::temp_directory_path() / ("rasm_shader_pack_tests_" + std::to_string(nextId++)))
        {
            fs::remove_all(root);
            fs::create_directories(root / "shaders" / "lib");
            fs::create_directories(root / "shaders" / "passes");
            write(root / "shaders" / "passes" / "rasm.slang", "");
            write(root / "shaders" / "lib" / "common.slang", "uint scale(uint x) { return x * 2; }\n");
        }
        ~PackFolder()
        {
            std::error_code error;
            fs::remove_all(root, error);
        }

        static void write(const fs::path &path, const std::string &text)
        {
            std::ofstream file(path, std::ios::binary | std::ios::trunc);
            file << text;
        }

        static std::string read(const fs::path &path)
        {
            std::ifstream file(path, std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        }

        std::string shaderDir() const { return rasm::pathToUtf8(root / "shaders"); }

        const fs::path root;
        static inline uint32_t nextId = 0;
    };

    rasm::PackedShader makeShader(uint64_t high, const char *name, uint8_t code)
    {
        rasm::PackedShader shader;
        shader.key.high = high;
        shader.key.low = high * 3;
        shader.name = name;
        shader.entryPoint = "main";
        shader.shader.code = {code, 2, 3, 4};
        shader.shader.pushConstants = "Push";
        shader.shader.layouts["Push"] = {.size = 8, .members = {{.name = "items", .offset = 0, .structName = "Item"}}, .fields = {{.name = "items", .typeName = "pointer", .size = 8}}};
        shader.shader.layouts["Item"] = {.size = 4, .members = {{.name = "count", .offset = 0}}, .fields = {{.name = "count", .typeName = "uint", .size = 4}}};
        return shader;
    }

    constexpr const char *SOURCE = R"(#include "common.slang"
struct TestPushConstants
{
    uint *items;
};
[[vk::push_constant]]
ConstantBuffer<TestPushConstants> pc;

[shader("compute")]
[numthreads(1, 1, 1)]
void compMain(uint3 id : SV_DispatchThreadID)
{
    pc.items[id.x] = scale(id.x);
}
)";
}

TEST_CASE("a shader pack gives back each shader with its layouts, and the same shaders give the same bytes in any order")
{
    PackFolder folder;
    const fs::path first = folder.root / "first.rpak";
    const fs::path second = folder.root / "second.rpak";
    std::vector<rasm::PackedShader> shaders = {makeShader(7, "a.comp.slang", 1), makeShader(3, "b.frag.slang", 2), makeShader(5, "c.vert.slang", 3)};
    REQUIRE(rasm::writeShaderPack(first, rasm::ShaderCompiler::Target::SPIRV, "slang 1", "RASM test", shaders));
    std::vector<rasm::PackedShader> reversed = {makeShader(5, "c.vert.slang", 3), makeShader(7, "a.comp.slang", 1), makeShader(3, "b.frag.slang", 2)};
    REQUIRE(rasm::writeShaderPack(second, rasm::ShaderCompiler::Target::SPIRV, "slang 1", "RASM test", reversed));
    CHECK(PackFolder::read(first) == PackFolder::read(second));

    rasm::ShaderPack pack;
    std::string error;
    REQUIRE(pack.open(first, error));
    CHECK(pack.getCount() == 3);
    CHECK(pack.getCompiler() == "slang 1");
    CHECK(pack.getEngine() == "RASM test");
    // One layout record per push constant struct, with no code.
    REQUIRE(pack.getLayouts().size() == 1);
    CHECK(pack.getLayouts()[0].pushConstants == "Push");
    CHECK(pack.getLayouts()[0].code.empty());
    CHECK(pack.getLayouts()[0].layouts.count("Item") == 1);
    rasm::CachedShader shader;
    REQUIRE(pack.find(makeShader(5, "", 0).key, shader));
    CHECK(shader.code == std::vector<uint8_t>{3, 2, 3, 4});
    CHECK(shader.pushConstants == "Push");
    REQUIRE(shader.layouts.count("Item") == 1);
    CHECK(shader.layouts.at("Item").fields[0].name == "count");
    CHECK_FALSE(pack.find(makeShader(4, "", 0).key, shader));

    std::vector<rasm::PackedShader> all;
    REQUIRE(pack.readAll(all));
    REQUIRE(all.size() == 3);
    CHECK(all[0].name == "b.frag.slang");
    CHECK(all[0].entryPoint == "main");
}

TEST_CASE("equal shaders are in the pack once, and each is found")
{
    PackFolder folder;
    std::vector<rasm::PackedShader> one = {makeShader(3, "rasm.vert.slang", 1)};
    one[0].shader.code.assign(10000, 9);
    std::vector<rasm::PackedShader> two = {one[0], makeShader(5, "rasm.vert.slang", 2), makeShader(7, "rasm.vert.slang", 1)};
    two[2].shader = one[0].shader;
    REQUIRE(rasm::writeShaderPack(folder.root / "one.rpak", rasm::ShaderCompiler::Target::SPIRV, "slang 1", "RASM test", one));
    REQUIRE(rasm::writeShaderPack(folder.root / "two.rpak", rasm::ShaderCompiler::Target::SPIRV, "slang 1", "RASM test", two));
    CHECK(fs::file_size(folder.root / "two.rpak") < fs::file_size(folder.root / "one.rpak") + 1000);
    rasm::ShaderPack pack;
    std::string error;
    REQUIRE(pack.open(folder.root / "two.rpak", error));
    CHECK(pack.getCount() == 3);
    rasm::CachedShader shader;
    for (const rasm::PackedShader &packed : two)
    {
        REQUIRE(pack.find(packed.key, shader));
        CHECK(shader.code == packed.shader.code);
    }
}

TEST_CASE("a damaged shader pack is not used")
{
    PackFolder folder;
    const fs::path file = folder.root / "shaders.rpak";
    std::vector<rasm::PackedShader> shaders = {makeShader(1, "a.comp.slang", 1), makeShader(2, "b.comp.slang", 2)};
    REQUIRE(rasm::writeShaderPack(file, rasm::ShaderCompiler::Target::SPIRV, "slang 1", "RASM test", shaders));
    std::string bytes = PackFolder::read(file);

    SUBCASE("a changed byte in the index")
    {
        bytes[20] = static_cast<char>(bytes[20] ^ 0x40);
        PackFolder::write(file, bytes);
        rasm::ShaderPack pack;
        std::string error;
        CHECK_FALSE(pack.open(file, error));
        CHECK(error == "it is damaged");
    }
    SUBCASE("a changed byte in a shader: that shader is not found, the other is")
    {
        bytes[bytes.size() - 1] = static_cast<char>(bytes[bytes.size() - 1] ^ 0x40);
        PackFolder::write(file, bytes);
        rasm::ShaderPack pack;
        std::string error;
        REQUIRE(pack.open(file, error));
        rasm::CachedShader shader;
        CHECK_FALSE(pack.find(makeShader(2, "", 0).key, shader));
        CHECK(pack.find(makeShader(1, "", 0).key, shader));
    }
    SUBCASE("a file cut short")
    {
        PackFolder::write(file, bytes.substr(0, 12));
        rasm::ShaderPack pack;
        std::string error;
        CHECK_FALSE(pack.open(file, error));
    }
    SUBCASE("another version")
    {
        bytes[4] = static_cast<char>(bytes[4] + 1);
        PackFolder::write(file, bytes);
        rasm::ShaderPack pack;
        std::string error;
        CHECK_FALSE(pack.open(file, error));
        CHECK(error.find("cook it again") != std::string::npos);
    }
}

TEST_CASE("an application's shader list names a shader per line")
{
    std::vector<rasm::ShaderListEntry> entries;
    std::string error;
    REQUIRE(rasm::parseShaderList("# my shaders\r\n\npost vert vertMain shaders/my post.slang\r\n  blur comp blurMain blur.slang\n", entries, error));
    REQUIRE(entries.size() == 2);
    CHECK(entries[0].name == "post");
    CHECK(entries[0].stage == "vert");
    CHECK(entries[0].entryPoint == "vertMain");
    CHECK(entries[0].file == "shaders/my post.slang");
    CHECK(entries[1].stage == "comp");
    CHECK(entries[1].file == "blur.slang");

    entries.clear();
    CHECK_FALSE(rasm::parseShaderList("post pixel fragMain post.slang\n", entries, error));
    CHECK(error.find("line 1") != std::string::npos);
    CHECK_FALSE(rasm::parseShaderList("post frag fragMain\n", entries, error));
}

TEST_CASE("the pack lists every shader the warm-up queues, for each anti-aliasing and device")
{
    std::vector<rasm::ShaderCompiler::Request> packRequests;
    rasm::listPackShaders(RASM_TEST_SHADER_DIR, rasm::ShaderCompiler::Target::SPIRV, {}, packRequests);
    std::set<std::string> packed;
    for (const rasm::ShaderCompiler::Request &request : packRequests)
        packed.insert(request.outputPath + "|" + request.entryPoint + "|" + request.source);
    CHECK(packed.size() > 200);

    for (rasm::AntiAliasing antiAliasing : {rasm::AntiAliasing::NONE, rasm::AntiAliasing::MSAA_4X, rasm::AntiAliasing::TAA})
        for (uint32_t caps = 0; caps < 32; ++caps)
        {
            rasm::RendererConfig config;
            config.shaderDir = RASM_TEST_SHADER_DIR;
            config.antiAliasing = antiAliasing;
            config.ui = (caps & 1u) != 0;
            const rasm::ShaderCaps shaderCaps = {.meshShaders = (caps & 1u) != 0,
                                                 .bufferInt64Atomics = (caps & 2u) != 0,
                                                 .independentBlend = (caps & 4u) != 0,
                                                 .sampleRateShading = (caps & 8u) != 0,
                                                 .encodedSwapchain = (caps & 16u) != 0};
            std::vector<rasm::ShaderCompiler::Request> requests;
            rasm::listWarmupShaders(config, shaderCaps, requests);
            for (bool motion : {false, true})
            {
                rasm::listDebugShaders(config, motion, false, shaderCaps, requests);
                rasm::listDebugShaders(config, motion, true, shaderCaps, requests);
            }
            for (uint32_t kind = 0; kind < 8; ++kind)
                rasm::listClipShaders(config, (kind & 1u) != 0, (kind & 2u) != 0, (kind & 4u) != 0, shaderCaps, requests);
            for (uint32_t kind = 0; kind < 4; ++kind)
                rasm::listOcclusionShaders(config, (kind & 1u) != 0, (kind & 2u) != 0, shaderCaps, requests);
            for (uint32_t kind = 0; kind < 8; ++kind)
            {
                rasm::listFogShaders(config, (kind & 1u) != 0, (kind & 2u) != 0, (kind & 4u) != 0, false, shaderCaps, requests);
                rasm::listSoftShadowShaders(config, (kind & 1u) != 0, (kind & 2u) != 0, (kind & 4u) != 0, shaderCaps, requests);
            }
            for (uint32_t kind = 0; kind < 4; ++kind)
                rasm::listFogShaders(config, (kind & 1u) != 0, (kind & 2u) != 0, false, true, shaderCaps, requests);
            for (const rasm::ShaderCompiler::Request &request : requests)
                CHECK(packed.count(request.outputPath + "|" + request.entryPoint + "|" + request.source) == 1);
        }
}

TEST_CASE("a pack can leave an effect's shaders out, and keeps every other")
{
    std::vector<rasm::ShaderCompiler::Request> all;
    std::vector<rasm::ShaderCompiler::Request> without;
    rasm::listPackShaders(RASM_TEST_SHADER_DIR, rasm::ShaderCompiler::Target::WGSL, {}, all);
    rasm::listPackShaders(RASM_TEST_SHADER_DIR, rasm::ShaderCompiler::Target::WGSL, {.occlusion = false, .fog = false, .softShadows = false}, without);
    const auto usesEffect = [](const rasm::ShaderCompiler::Request &request)
    {
        return request.source.find(rasm::OCCLUSION_DEFINE) != std::string::npos || request.source.find(rasm::FOG_DEFINE) != std::string::npos ||
               request.source.find(rasm::SOFT_SHADOWS_DEFINE) != std::string::npos ||
               request.outputPath.find("ambientOcclusion") == 0 || request.outputPath.find("environmentShadow") == 0;
    };
    CHECK(std::none_of(without.begin(), without.end(), usesEffect));
    std::set<std::string> kept;
    for (const rasm::ShaderCompiler::Request &request : without)
        kept.insert(request.outputPath + "|" + request.entryPoint + "|" + request.source);
    CHECK(std::any_of(all.begin(), all.end(), usesEffect));
    CHECK(std::all_of(all.begin(), all.end(), [&](const rasm::ShaderCompiler::Request &request)
                      { return usesEffect(request) || kept.count(request.outputPath + "|" + request.entryPoint + "|" + request.source) == 1; }));
}

TEST_CASE("WebGPU's and Metal's packs list every shader their warm-up queues, and none WebGPU has no use for")
{
    for (rasm::ShaderCompiler::Target target : {rasm::ShaderCompiler::Target::WGSL, rasm::ShaderCompiler::Target::MSL})
    {
        const bool wgsl = target == rasm::ShaderCompiler::Target::WGSL;
        std::vector<rasm::ShaderCompiler::Request> packRequests;
        rasm::listPackShaders(RASM_TEST_SHADER_DIR, target, {}, packRequests);
        std::set<std::string> packed;
        for (const rasm::ShaderCompiler::Request &request : packRequests)
        {
            packed.insert(request.outputPath + "|" + request.entryPoint + "|" + request.source);
            if (wgsl)
                CHECK(request.outputPath.find(".mesh.") == std::string::npos);
        }
        for (uint32_t caps = 0; caps < 8; ++caps)
        {
            rasm::RendererConfig config;
            config.shaderDir = RASM_TEST_SHADER_DIR;
            config.ui = true;
            const rasm::ShaderCaps shaderCaps = {.meshShaders = !wgsl,
                                                 .bufferInt64Atomics = !wgsl,
                                                 .independentBlend = (caps & 1u) != 0,
                                                 .sampleRateShading = (caps & 2u) != 0,
                                                 .encodedSwapchain = (caps & 4u) != 0,
                                                 .drawSlots = true};
            std::vector<rasm::ShaderCompiler::Request> requests;
            rasm::listWarmupShaders(config, shaderCaps, requests);
            for (bool motion : {false, true})
            {
                rasm::listDebugShaders(config, motion, false, shaderCaps, requests);
                rasm::listDebugShaders(config, motion, true, shaderCaps, requests);
            }
            for (uint32_t kind = 0; kind < 8; ++kind)
                rasm::listClipShaders(config, (kind & 1u) != 0, (kind & 2u) != 0, (kind & 4u) != 0, shaderCaps, requests);
            for (uint32_t kind = 0; kind < 4; ++kind)
                rasm::listOcclusionShaders(config, (kind & 1u) != 0, (kind & 2u) != 0, shaderCaps, requests);
            for (uint32_t kind = 0; kind < 8; ++kind)
            {
                rasm::listFogShaders(config, (kind & 1u) != 0, (kind & 2u) != 0, (kind & 4u) != 0, false, shaderCaps, requests);
                rasm::listSoftShadowShaders(config, (kind & 1u) != 0, (kind & 2u) != 0, (kind & 4u) != 0, shaderCaps, requests);
            }
            for (uint32_t kind = 0; kind < 4; ++kind)
                rasm::listFogShaders(config, (kind & 1u) != 0, (kind & 2u) != 0, false, true, shaderCaps, requests);
            for (const rasm::ShaderCompiler::Request &request : requests)
                CHECK(packed.count(request.outputPath + "|" + request.entryPoint + "|" + request.source) == 1);
        }
    }
}

TEST_CASE("a shader's key does not depend on line ends, in its source or in lib/")
{
    PackFolder folder;
    rasm::ShaderCompiler lf;
    REQUIRE(lf.initialize(rasm::ShaderCompiler::Target::SPIRV, folder.shaderDir(), ""));
    const rasm::CacheKey key = lf.getKey("a\nb\n", "test.comp.slang", "compMain");
    CHECK(lf.getKey("a\r\nb\r\n", "test.comp.slang", "compMain") == key);
    CHECK_FALSE(lf.getKey("a\nc\n", "test.comp.slang", "compMain") == key);

    PackFolder::write(folder.root / "shaders" / "lib" / "common.slang", "uint scale(uint x) { return x * 2; }\r\n");
    rasm::ShaderCompiler crlf;
    REQUIRE(crlf.initialize(rasm::ShaderCompiler::Target::SPIRV, folder.shaderDir(), ""));
    CHECK(crlf.getKey("a\nb\n", "test.comp.slang", "compMain") == key);
}

TEST_CASE("a shader in the pack is read, not compiled, until a file of lib/ changes")
{
    if (!rasm::ShaderCompiler::hasSlang())
        return;
    PackFolder folder;
    const fs::path file = folder.root / "shaders.rpak";
    const rasm::ShaderCompiler::Request request = {.source = SOURCE, .outputPath = "test.comp.slang", .entryPoint = "compMain"};
    std::vector<uint8_t> compiledCode;
    {
        rasm::ShaderCompiler compiler;
        REQUIRE(compiler.initialize(rasm::ShaderCompiler::Target::SPIRV, folder.shaderDir(), ""));
        std::vector<rasm::PackedShader> shaders(1);
        bool packable = false;
        REQUIRE(compiler.compileShaders(&request, 1, &shaders[0].shader, &packable));
        CHECK(packable);
        shaders[0].key = compiler.getKey(request.source, request.outputPath, request.entryPoint);
        shaders[0].name = request.outputPath;
        shaders[0].entryPoint = request.entryPoint;
        compiledCode = shaders[0].shader.code;
        REQUIRE(rasm::writeShaderPack(file, rasm::ShaderCompiler::Target::SPIRV, rasm::ShaderCompiler::getCompilerVersion(rasm::ShaderCompiler::Target::SPIRV), rasm::ShaderCompiler::getEngineVersion(), shaders));
    }

    rasm::ShaderCompiler fromPack;
    REQUIRE(fromPack.initialize(rasm::ShaderCompiler::Target::SPIRV, folder.shaderDir(), rasm::pathToUtf8(folder.root / "cache"), 0, rasm::pathToUtf8(file)));
    CHECK(fromPack.compileFromString(request.source, request.outputPath, request.entryPoint).code == compiledCode);
    CHECK(fromPack.getStats().packHits == 1);
    CHECK(fromPack.getStats().compiles == 0);
    // The inspector reads the layouts the pack holds.
    CHECK(fromPack.findStructLayout("TestPushConstants") != nullptr);

    PackFolder::write(folder.root / "shaders" / "lib" / "common.slang", "uint scale(uint x) { return x * 3; }\n");
    rasm::ShaderCompiler edited;
    REQUIRE(edited.initialize(rasm::ShaderCompiler::Target::SPIRV, folder.shaderDir(), "", 0, rasm::pathToUtf8(file)));
    CHECK(edited.compileFromString(request.source, request.outputPath, request.entryPoint).code != compiledCode);
    CHECK(edited.getStats().packHits == 0);
    CHECK(edited.getStats().compiles == 1);
}

TEST_CASE("a shader's variant key is its name, entry point and the #define lines before its file, not the file")
{
    const rasm::ShaderCompiler compiler;
    const rasm::CacheKey bare = compiler.getVariantKey("", "rasm.frag.slang", "fragMain");
    CHECK(compiler.getVariantKey("struct A {};\n", "rasm.frag.slang", "fragMain") == bare);
    const rasm::CacheKey variant = compiler.getVariantKey("#define RASM_MOTION_VECTORS 1\n#line 1\nstruct A {};\n", "rasm.frag.slang", "fragMain");
    CHECK_FALSE(variant == bare);
    CHECK(compiler.getVariantKey("#define RASM_MOTION_VECTORS 1\r\n#line 1\n", "rasm.frag.slang", "fragMain") == variant);
    CHECK_FALSE(compiler.getVariantKey("", "rasm.frag.slang", "pickMain") == bare);
    CHECK_FALSE(compiler.getVariantKey("", "rasmMask.frag.slang", "fragMain") == bare);
}

TEST_CASE("a pack-only renderer asks for the shaders the pack holds: the lists give the same variant keys without the files")
{
    const rasm::ShaderCompiler compiler;
    std::vector<rasm::ShaderCompiler::Request> packRequests;
    rasm::listPackShaders(RASM_TEST_SHADER_DIR, rasm::ShaderCompiler::Target::SPIRV, {}, packRequests);
    std::map<std::string, std::string> sources;
    std::set<std::string> variants;
    for (const rasm::ShaderCompiler::Request &request : packRequests)
    {
        const std::string variant = rasm::toHex(compiler.getVariantKey(request.source, request.outputPath, request.entryPoint));
        const auto [found, inserted] = sources.emplace(variant, request.source);
        // A variant names one source, as rasm-cook shaders checks.
        CHECK(found->second == request.source);
        variants.insert(variant);
    }

    for (bool packOnly : {false, true})
    {
        rasm::RendererConfig config;
        config.shaderDir = RASM_TEST_SHADER_DIR;
        config.shaderPackOnly = packOnly;
        config.ui = true;
        config.antiAliasing = rasm::AntiAliasing::TAA;
        const rasm::ShaderCaps caps = {.meshShaders = true, .bufferInt64Atomics = true, .independentBlend = true, .sampleRateShading = true, .encodedSwapchain = true};
        std::vector<rasm::ShaderCompiler::Request> requests;
        rasm::listWarmupShaders(config, caps, requests);
        rasm::listDebugShaders(config, true, false, caps, requests);
        rasm::listDebugShaders(config, true, true, caps, requests);
        for (const rasm::ShaderCompiler::Request &request : requests)
        {
            // Without the files a request's source is only its defines.
            if (packOnly)
            {
                std::istringstream lines(request.source);
                for (std::string line; std::getline(lines, line);)
                    CHECK((line.rfind("#define ", 0) == 0 || line == "#line 1"));
            }
            CHECK(variants.count(rasm::toHex(compiler.getVariantKey(request.source, request.outputPath, request.entryPoint))) == 1);
        }
    }
}

TEST_CASE("a pack-only compiler finds shaders by their variant, refuses a pack of another RASM, layout or target, and takes its target's pack")
{
    PackFolder folder;
    const fs::path file = folder.root / "shaders.rpak";
    const rasm::ShaderCompiler keys;
    std::vector<rasm::PackedShader> shaders = {makeShader(1, "test.comp.slang", 1), makeShader(2, "test.comp.slang", 2)};
    shaders[0].entryPoint = "compMain";
    shaders[0].variantKey = keys.getVariantKey("", "test.comp.slang", "compMain");
    shaders[1].entryPoint = "compMain";
    shaders[1].variantKey = keys.getVariantKey("#define WIDE 1\n", "test.comp.slang", "compMain");

    SUBCASE("this RASM's pack")
    {
        REQUIRE(rasm::writeShaderPack(file, rasm::ShaderCompiler::Target::SPIRV, "slang 1", rasm::ShaderCompiler::getEngineVersion(), shaders));
        rasm::ShaderCompiler compiler;
        // No shader folder: it is not read.
        REQUIRE(compiler.initialize(rasm::ShaderCompiler::Target::SPIRV, rasm::pathToUtf8(folder.root / "absent"), "", 0, rasm::pathToUtf8(file), true));
        CHECK(compiler.compileFromString("", "test.comp.slang", "compMain").code == std::vector<uint8_t>{1, 2, 3, 4});
        CHECK(compiler.compileFromString("#define WIDE 1\n#line 1\nvoid compMain() {}\n", "test.comp.slang", "compMain").code == std::vector<uint8_t>{2, 2, 3, 4});
        CHECK(compiler.compileFromString("#define NARROW 1\n", "test.comp.slang", "compMain").code.empty());
        CHECK(compiler.compileFromString("", "other.comp.slang", "compMain").code.empty());
        CHECK(compiler.getStats().packHits == 2);
        CHECK(compiler.getStats().compiles == 0);
    }
    SUBCASE("a pack another RASM cooked")
    {
        REQUIRE(rasm::writeShaderPack(file, rasm::ShaderCompiler::Target::SPIRV, "slang 1", "RASM 0.0.1 (shader key version 1)", shaders));
        rasm::ShaderCompiler compiler;
        CHECK_FALSE(compiler.initialize(rasm::ShaderCompiler::Target::SPIRV, folder.shaderDir(), "", 0, rasm::pathToUtf8(file), true));
    }
    SUBCASE("a pack with other struct layouts")
    {
        shaders[0].shader.pushConstants = "ToneMapPushConstants";
        shaders[0].shader.layouts["ToneMapPushConstants"] = {.size = 4, .fields = {{.name = "source", .typeName = "uint", .size = 4, .type = rasm::FieldType::UINT}}};
        REQUIRE(rasm::writeShaderPack(file, rasm::ShaderCompiler::Target::SPIRV, "slang 1", rasm::ShaderCompiler::getEngineVersion(), shaders));
        rasm::ShaderCompiler compiler;
        CHECK_FALSE(compiler.initialize(rasm::ShaderCompiler::Target::SPIRV, folder.shaderDir(), "", 0, rasm::pathToUtf8(file), true));
    }
    SUBCASE("a pack of another target")
    {
        REQUIRE(rasm::writeShaderPack(file, rasm::ShaderCompiler::Target::DXIL, "slang 1", rasm::ShaderCompiler::getEngineVersion(), shaders));
        rasm::ShaderPack pack;
        std::string error;
        REQUIRE(pack.open(file, error));
        CHECK(pack.getTarget() == rasm::ShaderCompiler::Target::DXIL);
        rasm::ShaderCompiler compiler;
        CHECK_FALSE(compiler.initialize(rasm::ShaderCompiler::Target::SPIRV, folder.shaderDir(), "", 0, rasm::pathToUtf8(file), true));
    }
    SUBCASE("{target} in the path is the backend's pack")
    {
        REQUIRE(rasm::writeShaderPack(folder.root / "shaders.spirv.rpak", rasm::ShaderCompiler::Target::SPIRV, "slang 1", rasm::ShaderCompiler::getEngineVersion(), shaders));
        REQUIRE(rasm::writeShaderPack(folder.root / "shaders.dxil.rpak", rasm::ShaderCompiler::Target::DXIL, "slang 1", rasm::ShaderCompiler::getEngineVersion(), shaders));
        const std::string pattern = rasm::pathToUtf8(folder.root / "shaders.{target}.rpak");
        rasm::ShaderCompiler spirv;
        CHECK(spirv.initialize(rasm::ShaderCompiler::Target::SPIRV, folder.shaderDir(), "", 0, pattern, true));
        rasm::ShaderCompiler dxil;
        CHECK(dxil.initialize(rasm::ShaderCompiler::Target::DXIL, folder.shaderDir(), "", 0, pattern, true));
        rasm::ShaderCompiler msl;
        CHECK_FALSE(msl.initialize(rasm::ShaderCompiler::Target::MSL, folder.shaderDir(), "", 0, pattern, true));
    }
    SUBCASE("no pack")
    {
        rasm::ShaderCompiler compiler;
        CHECK_FALSE(compiler.initialize(rasm::ShaderCompiler::Target::SPIRV, folder.shaderDir(), "", 0, "", true));
    }
}

TEST_CASE("a shader record keeps each shader asked for that the pack lacks, the newest source of each variant")
{
    PackFolder folder;
    const fs::path record = folder.root / "record" / "shaders.rrec";
    const fs::path pack = folder.root / "shaders.rpak";
    rasm::ShaderCompiler keys;
    REQUIRE(keys.initialize(rasm::ShaderCompiler::Target::SPIRV, folder.shaderDir(), ""));
    std::vector<rasm::PackedShader> packed = {makeShader(0, "packed.comp.slang", 1)};
    packed[0].key = keys.getKey("packed source", "packed.comp.slang", "main");
    REQUIRE(rasm::writeShaderPack(pack, rasm::ShaderCompiler::Target::SPIRV, "slang 1", rasm::ShaderCompiler::getEngineVersion(), packed));
    {
        rasm::ShaderCompiler compiler;
        REQUIRE(compiler.initialize(rasm::ShaderCompiler::Target::SPIRV, folder.shaderDir(), "", 0, rasm::pathToUtf8(pack), false, rasm::pathToUtf8(record)));
        compiler.compileFromString("packed source", "packed.comp.slang", "main");
        compiler.compileFromString("old", "post.frag.slang", "fragMain");
        compiler.compileFromString("#define WIDE 1\nold", "post.frag.slang", "fragMain");
        compiler.shutdown();
    }
    {
        rasm::ShaderCompiler compiler;
        REQUIRE(compiler.initialize(rasm::ShaderCompiler::Target::SPIRV, folder.shaderDir(), "", 0, "", false, rasm::pathToUtf8(record)));
        compiler.compileFromString("new", "post.frag.slang", "fragMain");
        // Within a run, the source asked for last.
        compiler.compileFromString("newest", "post.frag.slang", "fragMain");
        compiler.shutdown();
    }
    std::vector<rasm::ShaderCompiler::Request> requests;
    std::string error;
    REQUIRE(rasm::readShaderRecord(record, requests, error));
    REQUIRE(requests.size() == 2);
    std::set<std::string> sources;
    for (const rasm::ShaderCompiler::Request &request : requests)
    {
        CHECK(request.outputPath == "post.frag.slang");
        CHECK(request.entryPoint == "fragMain");
        sources.insert(request.source);
    }
    CHECK(sources == std::set<std::string>{"newest", "#define WIDE 1\nold"});

    PackFolder::write(record, "not a record");
    CHECK_FALSE(rasm::readShaderRecord(record, requests, error));
}
