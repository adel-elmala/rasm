#include "assets/ktxImage.h"
#include "assets/meshImport.h"
#include "importMeshText.h"
#include "rhi/mipChain.h"

#include "rasm/readback.h"

#include "doctest/doctest.h"
#include "tiny_gltf.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

using namespace rasm;

namespace
{
    float getLength(const unsigned char *texel)
    {
        const float x = texel[0] / 127.5f - 1.0f;
        const float y = texel[1] / 127.5f - 1.0f;
        const float z = texel[2] / 127.5f - 1.0f;
        return std::sqrt(x * x + y * y + z * z);
    }

    // The share of a level's texels whose alpha reaches the cutoff.
    float getCoverage(const TextureRaw &raw, uint32_t level, float cutoff)
    {
        uint64_t first = 0;
        for (uint32_t i = 0; i < level; ++i)
            first += raw.levelSizes[i];
        uint32_t covered = 0;
        for (uint64_t i = 0; i < raw.levelSizes[level]; i += 4)
            covered += static_cast<float>(raw.levels[first + i + 3]) >= cutoff * 255.0f ? 1 : 0;
        return static_cast<float>(covered) * 4.0f / static_cast<float>(raw.levelSizes[level]);
    }

    // Two texels pointing along +x and two along +z: their mean points halfway between, at length 0.71.
    std::vector<unsigned char> makeNormalChecker()
    {
        return {255, 128, 128, 255, 128, 128, 255, 255, 128, 128, 255, 255, 255, 128, 128, 255};
    }
}

TEST_CASE("buildTextureLevels packs level 0 and every mip in one block")
{
    std::vector<unsigned char> pixels(8 * 4 * 4);
    for (size_t i = 0; i < pixels.size(); ++i)
        pixels[i] = static_cast<unsigned char>(i);
    TextureRaw raw;
    REQUIRE(rhi::buildTextureLevels(pixels.data(), 8, 4, Format::R8G8B8A8_UNORM, false, rhi::getFullMipCount(8, 4), raw));

    CHECK(raw.width == 8);
    CHECK(raw.height == 4);
    CHECK(raw.format == Format::R8G8B8A8_UNORM);
    REQUIRE(raw.levelSizes.size() == 4);
    CHECK(raw.levelSizes[0] == 8 * 4 * 4);
    CHECK(raw.levelSizes[1] == 4 * 2 * 4);
    CHECK(raw.levelSizes[2] == 2 * 1 * 4);
    CHECK(raw.levelSizes[3] == 1 * 1 * 4);
    CHECK(raw.levels.size() == (32 + 8 + 2 + 1) * 4);
    CHECK(std::equal(pixels.begin(), pixels.end(), raw.levels.begin()));
}

TEST_CASE("sRGB mips average in linear light, data mips as stored")
{
    // Black and white side by side: the mean light is 0.5, which sRGB stores as 188; the stored numbers average to 128.
    const std::vector<unsigned char> pixels = {0, 0, 0, 255, 255, 255, 255, 255};
    TextureRaw srgb;
    TextureRaw data;
    REQUIRE(rhi::buildTextureLevels(pixels.data(), 2, 1, Format::R8G8B8A8_SRGB, false, 2, srgb));
    REQUIRE(rhi::buildTextureLevels(pixels.data(), 2, 1, Format::R8G8B8A8_UNORM, false, 2, data));
    CHECK(std::abs(static_cast<int>(srgb.levels[8]) - 188) <= 1);
    CHECK(std::abs(static_cast<int>(data.levels[8]) - 128) <= 1);
}

TEST_CASE("normal map mips are made unit length again")
{
    const std::vector<unsigned char> pixels = makeNormalChecker();
    TextureRaw normals;
    TextureRaw plain;
    REQUIRE(rhi::buildTextureLevels(pixels.data(), 2, 2, Format::R8G8B8A8_UNORM, true, 2, normals));
    REQUIRE(rhi::buildTextureLevels(pixels.data(), 2, 2, Format::R8G8B8A8_UNORM, false, 2, plain));

    const unsigned char *mip = normals.levels.data() + normals.levelSizes[0];
    CHECK(getLength(mip) == doctest::Approx(1.0f).epsilon(0.02));
    CHECK(getLength(plain.levels.data() + plain.levelSizes[0]) == doctest::Approx(0.71f).epsilon(0.03));
    // Halfway between +x and +z, alpha kept.
    CHECK(std::abs(static_cast<int>(mip[0]) - static_cast<int>(mip[2])) <= 1);
    CHECK(mip[3] == 255);
    // Level 0 is the file's.
    CHECK(std::equal(pixels.begin(), pixels.end(), normals.levels.begin()));
}

TEST_CASE("a cut-out's mips keep its coverage")
{
    // Leaves of 4 x 4 texels on a third of the image: in the mean with the clear texels around them they fall under the cutoff.
    std::mt19937 random(7);
    std::vector<unsigned char> pixels(128 * 128 * 4, 90);
    for (uint32_t y = 0; y < 128; y += 4)
    {
        for (uint32_t x = 0; x < 128; x += 4)
        {
            const unsigned char alpha = random() % 3 == 0 ? 255 : 0;
            for (uint32_t i = 0; i < 16; ++i)
                pixels[((y + i / 4) * 128 + x + i % 4) * 4 + 3] = alpha;
        }
    }
    TextureRaw plain;
    TextureRaw kept;
    REQUIRE(rhi::buildTextureLevels(pixels.data(), 128, 128, Format::R8G8B8A8_SRGB, false, 8, plain));
    REQUIRE(rhi::buildTextureLevels(pixels.data(), 128, 128, Format::R8G8B8A8_SRGB, false, 8, kept, 0.5f));

    const float whole = getCoverage(kept, 0, 0.5f);
    CHECK(whole == doctest::Approx(0.33f).epsilon(0.15));
    CHECK(std::equal(pixels.begin(), pixels.end(), kept.levels.begin()));
    for (uint32_t level = 1; level < 6; ++level)
        CHECK(std::abs(getCoverage(kept, level, 0.5f) - whole) < 0.1f);
    CHECK(getCoverage(plain, 4, 0.5f) < 0.1f);
    // Only alpha changes.
    for (size_t i = 0; i < kept.levels.size(); ++i)
    {
        if (i % 4 != 3 && kept.levels[i] != plain.levels[i])
            FAIL("color " << i << " changed");
    }

    // An image with no holes has nothing to keep.
    std::fill(pixels.begin(), pixels.end(), static_cast<unsigned char>(200));
    REQUIRE(rhi::buildTextureLevels(pixels.data(), 128, 128, Format::R8G8B8A8_SRGB, false, 8, kept, 0.5f));
    CHECK(kept.levels[kept.levels.size() - 1] == 200);
}

TEST_CASE("a fence's mips keep its coverage at every cutoff, down to the last level")
{
    // Bars of some of every 8 texels.
    const auto makeFence = [](uint32_t size, uint32_t bar, uint32_t offset)
    {
        std::vector<unsigned char> pixels(size_t{size} * size * 4, 90);
        for (uint32_t y = 0; y < size; ++y)
        {
            for (uint32_t x = 0; x < size; ++x)
                pixels[(size_t{y} * size + x) * 4 + 3] = (x + offset) % 8 < bar ? 255 : 0;
        }
        return pixels;
    };
    for (const float cutoff : {0.2f, 0.35f, 0.4f, 0.5f, 0.6f, 0.8f})
    {
        for (const uint32_t bar : {3u, 5u})
        {
            TextureRaw kept;
            REQUIRE(rhi::buildTextureLevels(makeFence(128, bar, 0).data(), 128, 128, Format::R8G8B8A8_SRGB, false, 8, kept, cutoff));
            CHECK(std::abs(getCoverage(kept, 1, cutoff) - static_cast<float>(bar) / 8.0f) < 0.15f);
            // The last level, of one alpha: nearer to none for 3 of 8, and to all for 5 of 8, and then not far over the cutoff.
            CHECK(getCoverage(kept, 7, cutoff) == (bar == 3 ? 0.0f : 1.0f));
            if (bar == 5)
                CHECK(static_cast<float>(kept.levels.data()[kept.levels.size() - 1]) <= cutoff * 255.0f + 2.0f);
        }
    }
    // A large image is counted at each of its texels, wherever its bars lie.
    for (uint32_t offset = 0; offset < 4; ++offset)
    {
        TextureRaw kept;
        REQUIRE(rhi::buildTextureLevels(makeFence(2048, 2, offset).data(), 2048, 2048, Format::R8G8B8A8_SRGB, false, 12, kept, 0.5f));
        CHECK(getCoverage(kept, 1, 0.5f) > 0.1f);
        CHECK(getCoverage(kept, 11, 0.5f) == 0.0f);
    }
}

TEST_CASE("an image is cut out where its MASK materials say")
{
    const GLTFRaw raw = importMeshText(R"({"asset":{"version":"2.0"},"images":[{"uri":"a.png"},{"uri":"b.png"},{"uri":"c.png"}],
        "textures":[{"source":0},{"source":1},{"source":2}],"materials":[
        {"alphaMode":"MASK","alphaCutoff":0.3,"pbrMetallicRoughness":{"baseColorTexture":{"index":0},"baseColorFactor":[1,1,1,0.5]}},
        {"alphaMode":"MASK","pbrMetallicRoughness":{"baseColorTexture":{"index":1}}},
        {"alphaMode":"BLEND","pbrMetallicRoughness":{"baseColorTexture":{"index":1}}},
        {"pbrMetallicRoughness":{"baseColorTexture":{"index":2}}}]})",
                                       ".gltf");
    REQUIRE(raw.model);
    CHECK(getImageCutoff(*raw.model, 0) == doctest::Approx(0.6f));
    CHECK(getImageCutoff(*raw.model, 1) == 0.0f);
    CHECK(getImageCutoff(*raw.model, 2) == 0.0f);
}

TEST_CASE("a glTF's PNG images get their mips on import, renormalized in a normal slot")
{
    const std::string name = "rasm_tests_" + std::to_string(std::random_device{}()) + ".png";
    const std::filesystem::path path = std::filesystem::temp_directory_path() / name;
    ReadbackImage image = {.width = 2, .height = 2, .pixels = makeNormalChecker()};
    REQUIRE(writePng(path.string(), image));

    // Image 0 is material 0's normal map and material 1's occlusion: two sets of levels.
    const GLTFRaw raw = importMeshText(R"({"asset":{"version":"2.0"},"images":[{"uri":")" + name + R"("}],"textures":[{"source":0}],
        "materials":[{"normalTexture":{"index":0}},{"occlusionTexture":{"index":0}},{"pbrMetallicRoughness":{"metallicRoughnessTexture":{"index":0}}}]})",
                                       ".gltf");
    std::filesystem::remove(path);

    REQUIRE(raw.loaded);
    CHECK(raw.imageLevels.size() == 2);
    REQUIRE(raw.imageLevels.contains(getImageLevelsKey(0, KtxSlot::NORMAL)));
    REQUIRE(raw.imageLevels.contains(getImageLevelsKey(0, KtxSlot::OCCLUSION)));
    CHECK(getImageLevelsKey(0, KtxSlot::OCCLUSION) == getImageLevelsKey(0, KtxSlot::DATA));

    const TextureRaw &normals = *raw.imageLevels.at(getImageLevelsKey(0, KtxSlot::NORMAL));
    const TextureRaw &data = *raw.imageLevels.at(getImageLevelsKey(0, KtxSlot::DATA));
    CHECK(normals.format == Format::R8G8B8A8_UNORM);
    REQUIRE(normals.levelSizes.size() == 2);
    CHECK(getLength(normals.levels.data() + normals.levelSizes[0]) == doctest::Approx(1.0f).epsilon(0.02));
    CHECK(getLength(data.levels.data() + data.levelSizes[0]) == doctest::Approx(0.71f).epsilon(0.03));
    // The decoded pixels go once the levels are made.
    CHECK(raw.model->images[0].image.empty());
}

TEST_CASE("a 16-bit image keeps its bits in a data slot, where the device samples them")
{
    // 2 x 2 texels of 16-bit RGB: normals along +x and +z. Material 0 reads it as a normal map, material 1 as color.
    const std::string gltf = R"({"asset":{"version":"2.0"},"images":[{"uri":"data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAIAAAACEAIAAACtREYwAAAAFElEQVR42mP4/7+BAQL//4dSECEAnbIL+WID/rEAAAAASUVORK5CYII="}],
        "textures":[{"source":0}],"materials":[{"normalTexture":{"index":0}},{"pbrMetallicRoughness":{"baseColorTexture":{"index":0}}}]})";

    const GLTFRaw raw = importMeshText(gltf, ".gltf", formatBit(Format::R16G16B16A16_UNORM));
    REQUIRE(raw.loaded);
    REQUIRE(raw.imageLevels.contains(getImageLevelsKey(0, KtxSlot::NORMAL)));
    REQUIRE(raw.imageLevels.contains(getImageLevelsKey(0, KtxSlot::COLOR)));
    const TextureRaw &normals = *raw.imageLevels.at(getImageLevelsKey(0, KtxSlot::NORMAL));
    CHECK(normals.format == Format::R16G16B16A16_UNORM);
    REQUIRE(normals.levelSizes.size() == 2);
    CHECK(normals.levelSizes[0] == 2 * 2 * 8);
    CHECK(normals.levelSizes[1] == 8);
    uint16_t texels[5 * 4];
    REQUIRE(normals.levels.size() == sizeof(texels));
    std::memcpy(texels, normals.levels.data(), sizeof(texels));
    CHECK(texels[0] == 65535);
    CHECK(texels[1] == 32768);
    CHECK(texels[3] == 65535);
    // The mip points halfway between +x and +z, at unit length: 0.7071 of 32767.5, within what 8 bits could not hold.
    const uint16_t *mip = texels + 4 * 4;
    CHECK(std::abs(static_cast<int>(mip[0]) - 55938) <= 4);
    CHECK(std::abs(static_cast<int>(mip[2]) - 55938) <= 4);
    CHECK(mip[3] == 65535);
    // Color stays 8 bits of sRGB.
    CHECK(raw.imageLevels.at(getImageLevelsKey(0, KtxSlot::COLOR))->format == Format::R8G8B8A8_SRGB);

    // A device that can't sample the format gets 8 bits.
    const GLTFRaw narrow = importMeshText(gltf, ".gltf");
    REQUIRE(narrow.loaded);
    CHECK(narrow.imageLevels.at(getImageLevelsKey(0, KtxSlot::NORMAL))->format == Format::R8G8B8A8_UNORM);
}
