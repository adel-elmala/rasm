#include "cook.h"

#include "assets/cookedMesh.h"
#include "assets/environmentImage.h"
#include "assets/ktxImage.h"
#include "platform/paths.h"
#include "rasm/readback.h"

#include "doctest/doctest.h"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace rasm;

namespace
{
    namespace fs = std::filesystem;

    constexpr uint64_t ALL_FORMATS = ~0ull;

    struct TempFolder
    {
        explicit TempFolder(const char *name) : path(fs::temp_directory_path() / name)
        {
            fs::remove_all(path);
            fs::create_directories(path);
        }
        ~TempFolder()
        {
            std::error_code error;
            fs::remove_all(path, error);
        }
        const fs::path path;
    };

    std::vector<unsigned char> readAll(const fs::path &path)
    {
        std::ifstream file(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    }

    void writeAll(const fs::path &path, const void *data, size_t size)
    {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file.write(static_cast<const char *>(data), static_cast<std::streamsize>(size));
    }

    // A 16 x 16 image whose texels vary with seed.
    void writeImage(const fs::path &path, uint32_t seed)
    {
        ReadbackImage image{.width = 16, .height = 16};
        for (uint32_t i = 0; i < 16 * 16; ++i)
        {
            const auto value = static_cast<uint8_t>((i * 7 + seed * 31) & 255);
            image.pixels.insert(image.pixels.end(), {value, static_cast<uint8_t>(255 - value), static_cast<uint8_t>(seed * 40), 255});
        }
        REQUIRE(writePng(pathToUtf8(path), image));
    }

    // A quad whose material reads a base color, a normal map, and one ORM image as metallic-roughness and occlusion.
    void writeQuad(const fs::path &folder, float size)
    {
        const float positions[] = {0, 0, 0, size, 0, 0, 0, size, 0, size, size, 0};
        const float uvs[] = {0, 0, 1, 0, 0, 1, 1, 1};
        const uint16_t indices[] = {0, 1, 2, 2, 1, 3};
        std::vector<unsigned char> buffer;
        buffer.insert(buffer.end(), reinterpret_cast<const unsigned char *>(positions), reinterpret_cast<const unsigned char *>(positions) + sizeof(positions));
        buffer.insert(buffer.end(), reinterpret_cast<const unsigned char *>(uvs), reinterpret_cast<const unsigned char *>(uvs) + sizeof(uvs));
        buffer.insert(buffer.end(), reinterpret_cast<const unsigned char *>(indices), reinterpret_cast<const unsigned char *>(indices) + sizeof(indices));
        writeAll(folder / "quad.bin", buffer.data(), buffer.size());
        const std::string gltf = R"({"asset":{"version":"2.0"},
            "buffers":[{"uri":"quad.bin","byteLength":92}],
            "bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":48},{"buffer":0,"byteOffset":48,"byteLength":32},{"buffer":0,"byteOffset":80,"byteLength":12}],
            "accessors":[{"bufferView":0,"componentType":5126,"count":4,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},
                         {"bufferView":1,"componentType":5126,"count":4,"type":"VEC2"},
                         {"bufferView":2,"componentType":5123,"count":6,"type":"SCALAR"}],
            "images":[{"uri":"albedo.png"},{"uri":"normal.png"},{"uri":"orm.png"}],
            "samplers":[{"magFilter":9728,"wrapS":33071}],
            "textures":[{"source":0,"sampler":0},{"source":1},{"source":2}],
            "materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":0},"metallicRoughnessTexture":{"index":2}},
                          "normalTexture":{"index":1},"occlusionTexture":{"index":2}}],
            "meshes":[{"primitives":[{"attributes":{"POSITION":0,"TEXCOORD_0":1},"indices":2,"material":0}]}],
            "nodes":[{"mesh":0}],"scenes":[{"nodes":[0]}],"scene":0})";
        writeAll(folder / "quad.gltf", gltf.data(), gltf.size());
    }

    CookOptions makeOptions(const fs::path &source, const fs::path &out, bool withModel)
    {
        CookOptions options{.sourceRoot = pathToUtf8(source), .outDir = pathToUtf8(out), .depfile = pathToUtf8(out / "cook.d"), .quality = CookQuality::FAST, .threads = 2};
        if (withModel)
            options.models.push_back({.path = "models"});
        options.textureFiles.push_back({.path = "textures/sky.png", .slot = KtxSlot::COLOR});
        return options;
    }

    KtxInfo getInfo(const std::vector<unsigned char> &ktx2)
    {
        KtxInfo info;
        std::string error;
        REQUIRE_MESSAGE(readKtxInfo(ktx2.data(), ktx2.size(), info, error), error);
        return info;
    }

    TextureRaw makeLevels(Format format)
    {
        TextureRaw raw{.width = 8, .height = 8, .format = format};
        for (uint32_t size : {8u, 4u, 2u, 1u})
        {
            for (uint32_t i = 0; i < size * size; ++i)
            {
                const unsigned char texel[4] = {static_cast<unsigned char>(i * 30), 200, static_cast<unsigned char>(255 - i * 30), 255};
                raw.levels.append(texel, sizeof(texel));
            }
            raw.levelSizes.push_back(static_cast<uint64_t>(size) * size * 4);
        }
        return raw;
    }
}

TEST_CASE("BC textures are cooked in the slot's block format, with every mip")
{
    const struct
    {
        KtxSlot slot;
        Format levels;
        Format expected;
        uint32_t components;
    } cases[] = {{KtxSlot::COLOR, Format::R8G8B8A8_SRGB, Format::BC7_SRGB, 4},
                 {KtxSlot::DATA, Format::R8G8B8A8_UNORM, Format::BC7_UNORM, 4},
                 {KtxSlot::NORMAL, Format::R8G8B8A8_UNORM, Format::BC5_UNORM, 2},
                 {KtxSlot::OCCLUSION, Format::R8G8B8A8_UNORM, Format::BC4_UNORM, 1}};
    for (const auto &test : cases)
    {
        std::vector<unsigned char> ktx2;
        std::string error;
        REQUIRE_MESSAGE(encodeTexture(makeLevels(test.levels), test.slot, CookTextures::BC, CookQuality::FAST, 2, ktx2, error), error);
        const KtxInfo info = getInfo(ktx2);
        CHECK(!info.basis);
        CHECK(info.format == test.expected);
        CHECK(info.levelCount == 4);
        CHECK(chooseKtxFormat(info, test.slot, ALL_FORMATS) == test.expected);
        TextureRaw decoded;
        CHECK(decodeKtx(ktx2.data(), ktx2.size(), test.expected, decoded, error));
        CHECK(decoded.levelSizes.size() == 4);
    }
}

TEST_CASE("a UASTC normal map keeps x and y where the transcoder reads them, so it becomes BC5")
{
    std::vector<unsigned char> ktx2;
    std::string error;
    REQUIRE_MESSAGE(encodeTexture(makeLevels(Format::R8G8B8A8_UNORM), KtxSlot::NORMAL, CookTextures::UASTC, CookQuality::FAST, 1, ktx2, error), error);
    const KtxInfo info = getInfo(ktx2);
    CHECK(info.basis);
    CHECK(info.components == 2);
    CHECK(!info.yInGreen);
    CHECK(chooseKtxFormat(info, KtxSlot::NORMAL, ALL_FORMATS) == Format::BC5_UNORM);

    REQUIRE_MESSAGE(encodeTexture(makeLevels(Format::R8G8B8A8_SRGB), KtxSlot::COLOR, CookTextures::ETC1S, CookQuality::FAST, 1, ktx2, error), error);
    CHECK(getInfo(ktx2).basis);
    CHECK(chooseKtxFormat(getInfo(ktx2), KtxSlot::COLOR, ALL_FORMATS) == Format::BC7_SRGB);
}

TEST_CASE("rasm-cook cooks a model and a texture, skips what did not change and gives the same bytes again")
{
    TempFolder temp("rasm_cook_tests");
    const fs::path source = temp.path / "source";
    fs::create_directories(source / "models");
    fs::create_directories(source / "textures");
    writeQuad(source / "models", 1.0f);
    writeImage(source / "models" / "albedo.png", 1);
    writeImage(source / "models" / "normal.png", 2);
    writeImage(source / "models" / "orm.png", 3);
    writeImage(source / "textures" / "sky.png", 4);
    const fs::path out = temp.path / "out";

    CookStats stats;
    REQUIRE(cookAssets(makeOptions(source, out, true), stats));
    CHECK(stats.cooked == 2);
    CHECK(stats.texturesEncoded == 4);
    REQUIRE(fs::is_regular_file(out / "models" / "quad.rmesh"));
    REQUIRE(fs::is_regular_file(out / "textures" / "sky.ktx2"));
    CHECK(getInfo(readAll(out / "textures" / "sky.ktx2")).format == Format::BC7_SRGB);

    // The ORM image is one BC7 data texture, which occlusion reads too; the normal map is BC5.
    CookedModel model;
    GLTFRaw raw;
    std::string error;
    model.bytes = readAll(out / "models" / "quad.rmesh");
    REQUIRE_MESSAGE(readCookedMesh(model, raw, error), error);
    CHECK((model.flags & COOKED_FLAG_BLOCK_TEXTURES) != 0);
    REQUIRE(model.materials.size() == 1);
    REQUIRE(model.textures.size() == 3);
    REQUIRE(model.blobs.size() == 3);
    const int32_t *textures = model.materials[0].textures;
    CHECK(textures[static_cast<uint32_t>(PbrSlot::OCCLUSION)] == textures[static_cast<uint32_t>(PbrSlot::METALLIC)]);
    CHECK(model.textures[textures[static_cast<uint32_t>(PbrSlot::ALBEDO)]].sampler == SamplerType::NEAREST_CLAMP_REPEAT);
    for (const CookedTexture &texture : model.textures)
    {
        const CookedBlob &blob = model.blobs[texture.blob];
        const std::vector<unsigned char> ktx2(model.bytes.begin() + static_cast<std::ptrdiff_t>(blob.offset), model.bytes.begin() + static_cast<std::ptrdiff_t>(blob.offset + blob.size));
        const Format expected = texture.slot == KtxSlot::COLOR ? Format::BC7_SRGB : texture.slot == KtxSlot::NORMAL ? Format::BC5_UNORM
                                                                                                                    : Format::BC7_UNORM;
        CHECK(getInfo(ktx2).format == expected);
    }
    const std::string depfile(reinterpret_cast<const char *>(readAll(out / "cook.d").data()), readAll(out / "cook.d").size());
    CHECK(depfile.find("quad.bin") != std::string::npos);
    CHECK(depfile.find("orm.png") != std::string::npos);

    stats = {};
    REQUIRE(cookAssets(makeOptions(source, out, true), stats));
    CHECK(stats.cooked == 0);
    CHECK(stats.upToDate == 2);

    // A file the glTF names changed: the model is cooked again, and its textures come from the cache.
    const std::vector<unsigned char> before = readAll(out / "models" / "quad.rmesh");
    writeQuad(source / "models", 2.0f);
    stats = {};
    REQUIRE(cookAssets(makeOptions(source, out, true), stats));
    CHECK(stats.cooked == 1);
    CHECK(stats.upToDate == 1);
    CHECK(stats.texturesEncoded == 0);
    CHECK(stats.texturesReused == 3);
    CHECK(readAll(out / "models" / "quad.rmesh") != before);

    // Another folder, no cache, other threads: the same bytes.
    const fs::path again = temp.path / "again";
    CookOptions options = makeOptions(source, again, true);
    options.threads = 1;
    stats = {};
    REQUIRE(cookAssets(options, stats));
    CHECK(stats.texturesEncoded == 4);
    CHECK(readAll(again / "models" / "quad.rmesh") == readAll(out / "models" / "quad.rmesh"));
    CHECK(readAll(again / "textures" / "sky.ktx2") == readAll(out / "textures" / "sky.ktx2"));

    // An input left out of the list leaves the package.
    stats = {};
    REQUIRE(cookAssets(makeOptions(source, out, false), stats));
    CHECK(!fs::exists(out / "models" / "quad.rmesh"));
    const std::vector<unsigned char> manifest = readAll(out / "rasm-cook.json");
    CHECK(std::string(manifest.begin(), manifest.end()).find("quad") == std::string::npos);
}

TEST_CASE("rasm-cook refuses an input outside the source root, and two inputs cooked to one file")
{
    TempFolder temp("rasm_cook_tests_refuse");
    fs::create_directories(temp.path / "source");
    writeImage(temp.path / "outside.png", 1);
    writeImage(temp.path / "source" / "a.png", 1);
    writeImage(temp.path / "source" / "a.jpg", 1);
    CookOptions options{.sourceRoot = pathToUtf8(temp.path / "source"), .outDir = pathToUtf8(temp.path / "out"), .quality = CookQuality::FAST};
    options.textureFiles.push_back({.path = pathToUtf8(temp.path / "outside.png")});
    CookStats stats;
    CHECK(!cookAssets(options, stats));

    options.textureFiles = {{.path = "a.png"}, {.path = "a.jpg"}};
    CHECK(!cookAssets(options, stats));
}

TEST_CASE("a failed cook keeps the last good output, and a renamed source keeps its output")
{
    TempFolder temp("rasm_cook_tests_keep");
    const fs::path source = temp.path / "source";
    fs::create_directories(source / "models");
    fs::create_directories(source / "textures");
    writeQuad(source / "models", 1.0f);
    writeImage(source / "models" / "albedo.png", 1);
    writeImage(source / "models" / "normal.png", 2);
    writeImage(source / "models" / "orm.png", 3);
    writeImage(source / "textures" / "sky.png", 4);
    const fs::path out = temp.path / "out";
    CookStats stats;
    REQUIRE(cookAssets(makeOptions(source, out, true), stats));
    const std::vector<unsigned char> good = readAll(out / "models" / "quad.rmesh");

    // An image the model names is missing: the cook fails, and the package keeps the model as it was.
    fs::remove(source / "models" / "orm.png");
    stats = {};
    CHECK(!cookAssets(makeOptions(source, out, true), stats));
    CHECK(stats.failed == 1);
    CHECK(readAll(out / "models" / "quad.rmesh") == good);
    const std::vector<unsigned char> manifest = readAll(out / "rasm-cook.json");
    CHECK(std::string(manifest.begin(), manifest.end()).find("models/quad.gltf") != std::string::npos);

    // sky.png becomes sky.jpg, which cooks to the same sky.ktx2: removing sky.png's output must not remove it.
    writeImage(source / "models" / "orm.png", 3);
    fs::rename(source / "textures" / "sky.png", source / "textures" / "sky.jpg");
    CookOptions options = makeOptions(source, out, true);
    options.textureFiles = {{.path = "textures/sky.jpg", .slot = KtxSlot::COLOR}};
    stats = {};
    REQUIRE(cookAssets(options, stats));
    CHECK(fs::is_regular_file(out / "textures" / "sky.ktx2"));

    // One texture for two slots is refused, instead of cooking one of them.
    options.textureFiles.push_back({.path = "textures/sky.jpg", .slot = KtxSlot::DATA});
    CHECK(!cookAssets(options, stats));
}

TEST_CASE("rasm-cook cooks an environment into the RGBA16F texels loadEnvironment makes of the .hdr")
{
    TempFolder temp("rasm_cook_tests_environment");
    fs::create_directories(temp.path / "source" / "sky");
    // A flat (not run-length) Radiance image of 4 x 2 texels, bright to dark: RGBE, one shared exponent.
    std::string hdr = "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 2 +X 4\n";
    const unsigned char texels[8][4] = {{255, 128, 0, 145}, {200, 100, 50, 136}, {128, 128, 128, 129}, {1, 2, 3, 100}, {255, 255, 255, 160}, {0, 0, 0, 0}, {64, 32, 16, 120}, {10, 20, 30, 128}};
    hdr.append(reinterpret_cast<const char *>(texels), sizeof(texels));
    writeAll(temp.path / "source" / "sky" / "sunset.hdr", hdr.data(), hdr.size());
    CookOptions options{.sourceRoot = pathToUtf8(temp.path / "source"), .outDir = pathToUtf8(temp.path / "out")};
    options.environments.push_back("sky/sunset.hdr");
    CookStats stats;
    REQUIRE(cookAssets(options, stats));
    CHECK(stats.cooked == 1);
    const std::string manifest(reinterpret_cast<const char *>(readAll(temp.path / "out" / "rasm-cook.json").data()), readAll(temp.path / "out" / "rasm-cook.json").size());
    CHECK(manifest.find("\"kind\": \"environment\"") != std::string::npos);

    EnvironmentRaw source;
    REQUIRE(decodeHdrEnvironment(pathToUtf8(temp.path / "source" / "sky" / "sunset.hdr"), source));
    const std::vector<unsigned char> cooked = readAll(temp.path / "out" / "sky" / "sunset.ktx2");
    EnvironmentRaw raw;
    std::string error;
    REQUIRE(decodeKtxEnvironment(cooked.data(), cooked.size(), raw, error));
    CHECK(raw.width == 4);
    CHECK(raw.height == 2);
    CHECK(raw.pixels == source.pixels);
    uint32_t width = 0;
    uint32_t height = 0;
    CHECK(readKtxEnvironmentSize(pathToUtf8(temp.path / "out" / "sky" / "sunset.ktx2"), width, height, error));
    CHECK(width == 4);

    // A color texture's KTX2 is no environment.
    writeImage(temp.path / "source" / "a.png", 1);
    options.environments.clear();
    options.textureFiles.push_back({.path = "a.png"});
    REQUIRE(cookAssets(options, stats));
    CHECK_FALSE(readKtxEnvironmentSize(pathToUtf8(temp.path / "out" / "a.ktx2"), width, height, error));
    const std::vector<unsigned char> texture = readAll(temp.path / "out" / "a.ktx2");
    CHECK_FALSE(decodeKtxEnvironment(texture.data(), texture.size(), raw, error));

    options.environments.push_back("a.png");
    CHECK_FALSE(cookAssets(options, stats));
}
