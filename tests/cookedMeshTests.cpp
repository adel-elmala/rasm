#include "assets/cookedMesh.h"
#include "assets/meshLod.h"
#include "assets/meshlets.h"

#include "doctest/doctest.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

using namespace rasm;

namespace
{
    // A wavy grid of 48 x 48 cells: enough triangles for LODs and meshlets.
    ObjRaw makeGrid(bool meshlets = true)
    {
        ObjRaw raw;
        const uint32_t cells = 48;
        for (uint32_t y = 0; y <= cells; ++y)
        {
            for (uint32_t x = 0; x <= cells; ++x)
            {
                Vertex vertex = {};
                vertex.pos = glm::vec3(static_cast<float>(x), std::sin(static_cast<float>(x) * 0.3f) * std::cos(static_cast<float>(y) * 0.2f), static_cast<float>(y));
                vertex.normal = glm::vec3(0.0f, 1.0f, 0.0f);
                vertex.uv[0] = glm::vec2(static_cast<float>(x), static_cast<float>(y)) / static_cast<float>(cells);
                raw.vertices.push_back(vertex);
                raw.colors.push_back(packVertexColor(glm::vec4(static_cast<float>(x) / cells, 0.5f, 0.25f, 1.0f)));
            }
        }
        for (uint32_t y = 0; y < cells; ++y)
        {
            for (uint32_t x = 0; x < cells; ++x)
            {
                const uint32_t i = y * (cells + 1) + x;
                raw.indices.insert(raw.indices.end(), {i, i + cells + 1, i + 1, i + 1, i + cells + 1, i + cells + 2});
            }
        }
        buildMeshLods(raw);
        if (meshlets)
            buildMeshlets(raw);
        return raw;
    }

    // A grid, and a skinned and morphed triangle with an animation that moves its node and its weights.
    void makeModel(GLTFRaw &raw, CookedModel &model)
    {
        SubGLTFRaw grid{.objRaw = makeGrid(), .transform = glm::mat4(2.0f), .materialIndex = 0};
        SubGLTFRaw triangle{.transform = glm::mat4(1.0f), .materialIndex = -1, .node = 1, .animatedNode = 0, .skin = 0, .firstJoint = 0, .jointCount = 2, .jointSpheres = {glm::vec4(0, 0, 0, 1), glm::vec4(1, 0, 0, -1)}, .firstWeight = 0};
        for (uint32_t i = 0; i < 3; ++i)
        {
            Vertex vertex = {};
            vertex.pos = glm::vec3(static_cast<float>(i), static_cast<float>(i * i), 0.0f);
            triangle.objRaw.vertices.push_back(vertex);
            triangle.objRaw.skin.push_back({.joints = {0, 1, 0, 0}, .weights = {40000, 25535, 0, 0}});
            triangle.objRaw.morphs.push_back({.position = glm::vec3(0.0f, 0.1f * static_cast<float>(i), 0.0f), .normalTangent = {1, 2, 3}});
        }
        triangle.objRaw.indices = {0, 1, 2};
        triangle.objRaw.morphTargetCount = 1;
        triangle.objRaw.closed = true; // as the file says it, which the reader must keep
        // A second node that places the grid.
        const SubGLTFRaw sharedGrid{.transform = glm::mat4(3.0f), .materialIndex = 0, .node = 2, .sharedWith = 0};
        raw.subGltfRaws = {grid, triangle, sharedGrid};

        raw.animation.nodes = {AnimationNode{.parent = -1, .translation = glm::vec3(1, 2, 3)}, AnimationNode{.parent = 0}};
        AnimationClipRaw clip{.info = {.name = "Wave", .duration = 2.0f}};
        clip.samplers.push_back({.interpolation = AnimationInterpolation::LINEAR, .times = {0.0f, 2.0f}, .values = {glm::vec4(0.0f), glm::vec4(1.0f)}});
        clip.samplers.push_back({.interpolation = AnimationInterpolation::CUBICSPLINE, .times = {0.0f}, .values = {glm::vec4(0.0f), glm::vec4(0.5f), glm::vec4(0.0f)}});
        clip.channels = {{.node = 0, .path = AnimationPath::TRANSLATION, .sampler = 0}, {.node = 0, .path = AnimationPath::WEIGHTS, .sampler = 1}};
        raw.animation.clips = {clip};
        raw.animation.joints = {{.node = 0, .inverseBind = glm::mat4(1.0f)}, {.node = 1, .inverseBind = glm::mat4(3.0f)}};
        raw.animation.morphWeights = {0.25f};
        raw.animation.morphTargetNames = {"smile"};
        raw.animation.nodeNames = {"hips", "hand"};

        ImportMaterial material;
        material.material.type = MaterialType::PBR;
        material.material.alphaMode = AlphaMode::MASK;
        material.material.alphaCutoff = 0.3f;
        material.material.doubleSided = true;
        material.material.params[static_cast<uint32_t>(PbrParam::ROUGHNESS)] = 0.7f;
        material.material.texCoords[static_cast<uint32_t>(PbrSlot::NORMAL)] = 1;
        material.material.textureTransforms[static_cast<uint32_t>(PbrSlot::ALBEDO)] = {.offset = glm::vec2(0.5f), .rotation = 0.25f, .scale = glm::vec2(2.0f)};
        material.textures[static_cast<uint32_t>(PbrSlot::ALBEDO)] = 0;
        material.textures[static_cast<uint32_t>(PbrSlot::NORMAL)] = 1;
        model.materials = {material};
        model.textures = {{.name = "albedo.png", .sampler = SamplerType::NEAREST_CLAMP, .slot = KtxSlot::COLOR, .blob = 0},
                          {.name = "normal.png", .sampler = SamplerType::LINEAR_REPEAT, .slot = KtxSlot::NORMAL, .blob = 1}};
        model.bytes = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20};
        model.blobs = {{.offset = 0, .size = 3}, {.offset = 3, .size = 17}};
        model.contentHash = {.high = 7, .low = 9};
        model.flags = COOKED_FLAG_BLOCK_TEXTURES;
    }

    std::vector<unsigned char> writeTestModel()
    {
        GLTFRaw raw;
        CookedModel model;
        makeModel(raw, model);
        return writeCookedMesh(raw, model);
    }

    bool readBytes(const std::vector<unsigned char> &bytes, GLTFRaw &raw, CookedModel &model, std::string &error)
    {
        model.bytes = bytes;
        return readCookedMesh(model, raw, error);
    }

    bool sameBytes(const void *a, const void *b, size_t size)
    {
        return size == 0 || std::memcmp(a, b, size) == 0;
    }

    CookedHeader getHeader(const std::vector<unsigned char> &bytes)
    {
        CookedHeader header = {};
        std::memcpy(&header, bytes.data(), sizeof(header));
        return header;
    }

    void setHeader(std::vector<unsigned char> &bytes, const CookedHeader &header)
    {
        std::memcpy(bytes.data(), &header, sizeof(header));
    }
}

TEST_CASE("a cooked mesh reads back exactly what was written")
{
    GLTFRaw source;
    CookedModel sourceModel;
    makeModel(source, sourceModel);
    REQUIRE(!source.subGltfRaws[0].objRaw.lods.empty());
    REQUIRE(!source.subGltfRaws[0].objRaw.meshlets.empty());

    GLTFRaw raw;
    CookedModel model;
    std::string error;
    REQUIRE_MESSAGE(readBytes(writeCookedMesh(source, sourceModel), raw, model, error), error);

    REQUIRE(raw.subGltfRaws.size() == source.subGltfRaws.size());
    for (size_t i = 0; i < raw.subGltfRaws.size(); ++i)
    {
        const SubGLTFRaw &a = source.subGltfRaws[i];
        const SubGLTFRaw &b = raw.subGltfRaws[i];
        CHECK(b.transform == a.transform);
        CHECK(b.materialIndex == a.materialIndex);
        CHECK(b.node == a.node);
        CHECK(b.animatedNode == a.animatedNode);
        CHECK(b.skin == a.skin);
        CHECK(b.firstJoint == a.firstJoint);
        CHECK(b.jointCount == a.jointCount);
        CHECK(b.firstWeight == a.firstWeight);
        CHECK(b.jointSpheres == a.jointSpheres);
        CHECK(b.sharedWith == a.sharedWith);
        CHECK(b.objRaw.morphTargetCount == a.objRaw.morphTargetCount);
        CHECK(b.objRaw.closed == a.objRaw.closed);
        REQUIRE(b.objRaw.vertices.size() == a.objRaw.vertices.size());
        CHECK(sameBytes(b.objRaw.vertices.data(), a.objRaw.vertices.data(), a.objRaw.vertices.size() * sizeof(Vertex)));
        CHECK(b.objRaw.indices == a.objRaw.indices);
        REQUIRE(b.objRaw.lods.size() == a.objRaw.lods.size());
        for (size_t lod = 0; lod < a.objRaw.lods.size(); ++lod)
        {
            CHECK(b.objRaw.lods[lod].indices == a.objRaw.lods[lod].indices);
            CHECK(b.objRaw.lods[lod].error == a.objRaw.lods[lod].error);
        }
        REQUIRE(b.objRaw.meshlets.size() == a.objRaw.meshlets.size());
        CHECK(sameBytes(b.objRaw.meshlets.data(), a.objRaw.meshlets.data(), a.objRaw.meshlets.size() * sizeof(Meshlet)));
        CHECK(b.objRaw.lodMeshletCounts == a.objRaw.lodMeshletCounts);
        CHECK(b.objRaw.meshletData == a.objRaw.meshletData);
        CHECK(b.objRaw.colors == a.objRaw.colors);
        REQUIRE(b.objRaw.skin.size() == a.objRaw.skin.size());
        CHECK(sameBytes(b.objRaw.skin.data(), a.objRaw.skin.data(), a.objRaw.skin.size() * sizeof(SkinVertex)));
        REQUIRE(b.objRaw.morphs.size() == a.objRaw.morphs.size());
        CHECK(sameBytes(b.objRaw.morphs.data(), a.objRaw.morphs.data(), a.objRaw.morphs.size() * sizeof(MorphDelta)));
    }

    REQUIRE(raw.animation.nodes.size() == 2);
    CHECK(sameBytes(raw.animation.nodes.data(), source.animation.nodes.data(), 2 * sizeof(AnimationNode)));
    REQUIRE(raw.animation.clips.size() == 1);
    CHECK(raw.animation.clips[0].info.name == "Wave");
    CHECK(raw.animation.clips[0].info.duration == 2.0f);
    REQUIRE(raw.animation.clips[0].samplers.size() == 2);
    CHECK(raw.animation.clips[0].samplers[1].interpolation == AnimationInterpolation::CUBICSPLINE);
    CHECK(raw.animation.clips[0].samplers[1].values == source.animation.clips[0].samplers[1].values);
    CHECK(raw.animation.clips[0].channels.size() == 2);
    CHECK(raw.animation.clips[0].channels[1].path == AnimationPath::WEIGHTS);
    CHECK(raw.animation.joints[1].inverseBind == glm::mat4(3.0f));
    CHECK(raw.animation.morphWeights == std::vector<float>{0.25f});
    CHECK(raw.animation.morphTargetNames == std::vector<std::string>{"smile"});
    CHECK(raw.animation.nodeNames == std::vector<std::string>{"hips", "hand"});

    REQUIRE(model.materials.size() == 1);
    const Material &material = model.materials[0].material;
    CHECK(material.alphaMode == AlphaMode::MASK);
    CHECK(material.alphaCutoff == 0.3f);
    CHECK(material.doubleSided);
    CHECK(material.params[static_cast<uint32_t>(PbrParam::ROUGHNESS)] == 0.7f);
    CHECK(material.texCoords[static_cast<uint32_t>(PbrSlot::NORMAL)] == 1);
    CHECK(material.textureTransforms[static_cast<uint32_t>(PbrSlot::ALBEDO)].rotation == 0.25f);
    CHECK(model.materials[0].textures[static_cast<uint32_t>(PbrSlot::NORMAL)] == 1);
    CHECK(model.materials[0].textures[static_cast<uint32_t>(PbrSlot::EMISSIVE)] == -1);
    REQUIRE(model.textures.size() == 2);
    CHECK(model.textures[0].name == "albedo.png");
    CHECK(model.textures[0].sampler == SamplerType::NEAREST_CLAMP);
    CHECK(model.textures[1].slot == KtxSlot::NORMAL);
    REQUIRE(model.blobs.size() == 2);
    CHECK(model.blobs[1].size == 17);
    CHECK(sameBytes(model.bytes.data() + model.blobs[1].offset, sourceModel.bytes.data() + 3, 17));
    CHECK(model.blobs[0].offset % 16 == 0);
    CHECK(model.contentHash == sourceModel.contentHash);
    CHECK(model.flags == COOKED_FLAG_BLOCK_TEXTURES);
}

TEST_CASE("the same model writes the same bytes")
{
    CHECK(writeTestModel() == writeTestModel());
}

TEST_CASE("a cooked mesh of another format, layout or size is refused with the reason")
{
    const std::vector<unsigned char> good = writeTestModel();
    GLTFRaw raw;
    CookedModel model;
    std::string error;

    std::vector<unsigned char> bytes = good;
    bytes[0] = 'X';
    CHECK(!readBytes(bytes, raw, model, error));
    CHECK(error.find("not a cooked mesh") != std::string::npos);

    bytes = good;
    CookedHeader header = getHeader(bytes);
    header.major = COOKED_MESH_MAJOR + 1;
    setHeader(bytes, header);
    CHECK(!readBytes(bytes, raw, model, error));
    CHECK(error.find("cook it again") != std::string::npos);

    bytes = good;
    header = getHeader(bytes);
    header.layoutKey ^= 1;
    setHeader(bytes, header);
    CHECK(!readBytes(bytes, raw, model, error));
    CHECK(error.find("layout") != std::string::npos);

    bytes = good;
    bytes.resize(bytes.size() - 16);
    CHECK(!readBytes(bytes, raw, model, error));
    CHECK(error.find("cut short") != std::string::npos);

    bytes = good;
    CookedSectionEntry entry = {};
    std::memcpy(&entry, bytes.data() + sizeof(CookedHeader), sizeof(entry));
    entry.size = bytes.size();
    std::memcpy(bytes.data() + sizeof(CookedHeader), &entry, sizeof(entry));
    CHECK(!readBytes(bytes, raw, model, error));
    CHECK(error.find("out of the file") != std::string::npos);
}

TEST_CASE("a cooked mesh whose indices point past its vertices is refused")
{
    GLTFRaw source;
    CookedModel sourceModel;
    makeModel(source, sourceModel);
    source.subGltfRaws[1].objRaw.indices[2] = 3;
    GLTFRaw raw;
    CookedModel model;
    std::string error;
    CHECK(!readBytes(writeCookedMesh(source, sourceModel), raw, model, error));
    CHECK(error.find("out of range") != std::string::npos);

    source = {};
    sourceModel = {};
    makeModel(source, sourceModel);
    source.subGltfRaws[1].objRaw.skin[0].joints[0] = 2;
    CHECK(!readBytes(writeCookedMesh(source, sourceModel), raw, model, error));

    source = {};
    sourceModel = {};
    makeModel(source, sourceModel);
    sourceModel.materials[0].textures[0] = 5;
    CHECK(!readBytes(writeCookedMesh(source, sourceModel), raw, model, error));

    source = {};
    sourceModel = {};
    makeModel(source, sourceModel);
    source.subGltfRaws[0].objRaw.meshletData[0] = 1u << 30;
    CHECK(!readBytes(writeCookedMesh(source, sourceModel), raw, model, error));

    // A skinned sub-mesh needs a sphere per joint, and each meshlet's data follows the one before.
    source = {};
    sourceModel = {};
    makeModel(source, sourceModel);
    source.subGltfRaws[1].jointSpheres.clear();
    CHECK(!readBytes(writeCookedMesh(source, sourceModel), raw, model, error));

    source = {};
    sourceModel = {};
    makeModel(source, sourceModel);
    ObjRaw &grid = source.subGltfRaws[0].objRaw;
    REQUIRE(grid.lodMeshletCounts.size() > 1);
    grid.meshlets[grid.lodMeshletCounts[0]].firstData = 0;
    CHECK(!readBytes(writeCookedMesh(source, sourceModel), raw, model, error));

    // Geometry is shared with an earlier sub-mesh that has its own and no pose.
    for (const int32_t with : {1, 2, 3, -2})
    {
        source = {};
        sourceModel = {};
        makeModel(source, sourceModel);
        source.subGltfRaws[2].sharedWith = with;
        CHECK(!readBytes(writeCookedMesh(source, sourceModel), raw, model, error));
    }
    // And it has nothing of its own, which the load would read.
    source = {};
    sourceModel = {};
    makeModel(source, sourceModel);
    SubGLTFRaw &shared = source.subGltfRaws[2];
    shared.objRaw.lodMeshletCounts = {0xFFFFFFFF};
    CHECK(!readBytes(writeCookedMesh(source, sourceModel), raw, model, error));
    shared.objRaw.lodMeshletCounts.clear();
    shared.objRaw.morphTargetCount = 0x80000000;
    CHECK(!readBytes(writeCookedMesh(source, sourceModel), raw, model, error));
    shared.objRaw.morphTargetCount = 0;
    CHECK(readBytes(writeCookedMesh(source, sourceModel), raw, model, error));
}

TEST_CASE("a section of a newer minor version is skipped")
{
    const std::vector<unsigned char> good = writeTestModel();
    CookedHeader header = getHeader(good);
    const size_t oldTable = sizeof(CookedHeader) + header.sectionCount * sizeof(CookedSectionEntry);
    const size_t oldStart = (oldTable + 15) / 16 * 16;
    const size_t newTable = oldTable + sizeof(CookedSectionEntry);
    const size_t newStart = (newTable + 15) / 16 * 16;

    std::vector<unsigned char> bytes(newStart, 0);
    bytes.insert(bytes.end(), good.begin() + static_cast<std::ptrdiff_t>(oldStart), good.end());
    for (uint32_t i = 0; i < header.sectionCount; ++i)
    {
        CookedSectionEntry entry = {};
        std::memcpy(&entry, good.data() + sizeof(CookedHeader) + i * sizeof(entry), sizeof(entry));
        entry.offset += newStart - oldStart;
        std::memcpy(bytes.data() + sizeof(CookedHeader) + i * sizeof(entry), &entry, sizeof(entry));
    }
    const CookedSectionEntry extra = {.type = 99, .reserved = 0, .offset = bytes.size(), .size = 16};
    std::memcpy(bytes.data() + oldTable, &extra, sizeof(extra));
    bytes.resize(bytes.size() + 16, 0xAB);
    header.minor = COOKED_MESH_MINOR + 1;
    header.sectionCount += 1;
    header.fileSize = bytes.size();
    setHeader(bytes, header);

    GLTFRaw raw;
    CookedModel model;
    std::string error;
    REQUIRE_MESSAGE(readBytes(bytes, raw, model, error), error);
    CHECK(raw.subGltfRaws.size() == 3);
    CHECK(model.textures.size() == 2);
}

TEST_CASE("dropping a cooked mesh's LODs leaves LOD 0 and its meshlets, as a build without LODs makes")
{
    const ObjRaw grid = makeGrid(false);
    ObjRaw cooked = grid;
    buildMeshlets(cooked);
    ObjRaw plain = grid;
    plain.lods.clear();
    buildMeshlets(plain);

    dropCookedLods(cooked);
    CHECK(cooked.lods.empty());
    CHECK(cooked.lodMeshletCounts == plain.lodMeshletCounts);
    REQUIRE(cooked.meshlets.size() == plain.meshlets.size());
    CHECK(sameBytes(cooked.meshlets.data(), plain.meshlets.data(), plain.meshlets.size() * sizeof(Meshlet)));
    CHECK(cooked.meshletData == plain.meshletData);
    CHECK(cooked.indices == plain.indices);
}

TEST_CASE("a damaged cooked mesh is refused or read, never read out of range")
{
    const std::vector<unsigned char> good = writeTestModel();
    uint32_t state = 12345;
    for (uint32_t i = 0; i < 400; ++i)
    {
        std::vector<unsigned char> bytes = good;
        // Damage past the header, or cut the file and make the header agree, so the sections are what is read.
        if (i % 4 == 3)
        {
            bytes.resize(sizeof(CookedHeader) + (static_cast<size_t>(i) * 97) % (good.size() - sizeof(CookedHeader)));
            CookedHeader header = getHeader(bytes);
            header.fileSize = bytes.size();
            setHeader(bytes, header);
        }
        else
        {
            for (uint32_t flip = 0; flip < 1 + i % 3; ++flip)
            {
                state = state * 1664525u + 1013904223u;
                const size_t at = sizeof(CookedHeader) + (state >> 8) % (bytes.size() - sizeof(CookedHeader));
                bytes[at] = static_cast<unsigned char>(bytes[at] ^ (1u << (state & 7)));
            }
        }
        GLTFRaw raw;
        CookedModel model;
        std::string error;
        if (!readBytes(bytes, raw, model, error))
            CHECK(!error.empty());
    }
}
