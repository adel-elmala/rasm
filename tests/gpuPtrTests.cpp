#include "renderer/uberMaterialTypes.h"

#include "doctest/doctest.h"

#include <cstddef>
#include <fstream>
#include <iterator>
#include <map>
#include <regex>
#include <string>
#include <utility>

namespace
{
    // The "static const uint NAME_OFFSET = N;" lines of a shader file.
    std::map<std::string, size_t> readOffsets(const char *path)
    {
        std::ifstream file(path);
        const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        const std::regex line(R"(static const uint (\w+_OFFSET)\s*=\s*(\d+);)");
        std::map<std::string, size_t> offsets;
        for (auto it = std::sregex_iterator(text.begin(), text.end(), line); it != std::sregex_iterator(); ++it)
            offsets[(*it)[1]] = std::stoul((*it)[2]);
        return offsets;
    }
}

// DXIL has no reference to one field, so gpuPtr.slang's storeField, atomic*Field and loadArrayField reach a field by its byte offset
// there, given by these constants. The C++ structs are the shaders' (validateRasmStructs), so they are checked here.
TEST_CASE("core.slang's field offsets, which DXIL stores and atomics use, are the C++ structs'")
{
    using namespace rasm::gfx;
    const std::pair<const char *, size_t> expected[] = {
        {"POINT_RASTER_GROUPS_OFFSET", offsetof(PointRasterHeader, rasterGroups)},
        {"POINT_RASTER_Y_OFFSET", offsetof(PointRasterHeader, rasterY)},
        {"POINT_RASTER_Z_OFFSET", offsetof(PointRasterHeader, rasterZ)},
        {"POINT_RASTER_CLEAR_GROUPS_OFFSET", offsetof(PointRasterHeader, clearGroups)},
        {"POINT_RASTER_CLEAR_Y_OFFSET", offsetof(PointRasterHeader, clearY)},
        {"POINT_RASTER_CLEAR_Z_OFFSET", offsetof(PointRasterHeader, clearZ)},
        {"POINT_RASTER_RECT_MIN_X_OFFSET", offsetof(PointRasterHeader, rectMinX)},
        {"POINT_RASTER_RECT_MIN_Y_OFFSET", offsetof(PointRasterHeader, rectMinY)},
        {"POINT_RASTER_RECT_MAX_X_OFFSET", offsetof(PointRasterHeader, rectMaxX)},
        {"POINT_RASTER_RECT_MAX_Y_OFFSET", offsetof(PointRasterHeader, rectMaxY)},
        {"POINT_RASTER_SMALL_POINTS_OFFSET", offsetof(PointRasterHeader, smallPoints)},
        {"POINT_RASTER_SMALL_MIN_X_OFFSET", offsetof(PointRasterHeader, smallMinX)},
        {"POINT_RASTER_SMALL_MIN_Y_OFFSET", offsetof(PointRasterHeader, smallMinY)},
        {"POINT_RASTER_SMALL_MAX_X_OFFSET", offsetof(PointRasterHeader, smallMaxX)},
        {"POINT_RASTER_SMALL_MAX_Y_OFFSET", offsetof(PointRasterHeader, smallMaxY)},
        {"POINT_RASTER_DENSE_OFFSET", offsetof(PointRasterHeader, dense)},
        {"GLYPH_CULL_GROUPS_OFFSET", offsetof(GlyphCullHeader, groups)},
        {"GLYPH_CULL_GROUPS_Y_OFFSET", offsetof(GlyphCullHeader, groupsY)},
        {"GLYPH_CULL_GROUPS_Z_OFFSET", offsetof(GlyphCullHeader, groupsZ)},
        {"GLYPH_CULL_CHUNK_COUNT_OFFSET", offsetof(GlyphCullHeader, chunkCount)},
        {"GLYPH_CULL_COMMAND_COUNT_OFFSET", offsetof(GlyphCullHeader, commandCount)},
        {"GLYPH_CULL_WEIGHTED_COMMAND_COUNT_OFFSET", offsetof(GlyphCullHeader, weightedCommandCount)},
        {"GLYPH_CHUNK_ROW_OFFSET", offsetof(GlyphChunkSlot, row)},
        {"GLYPH_CHUNK_FIRST_BATCH_OFFSET", offsetof(GlyphChunkSlot, firstBatch)},
        {"GLYPH_CHUNK_FIRST_COMMAND_OFFSET", offsetof(GlyphChunkSlot, firstCommand)},
        {"GLYPH_CHUNK_LOD_COUNT_OFFSET", offsetof(GlyphChunkSlot, lodCount)},
        {"GLYPH_CHUNK_COUNTS_OFFSET", offsetof(GlyphChunkSlot, counts)},
        {"MATERIAL_TEXTURE_TRANSFORMS_OFFSET", offsetof(MaterialData, textureTransforms)},
        {"SCENE_SHADOW_MAPS_OFFSET", offsetof(SceneData, shadowMaps)},
        {"SCENE_FRUSTUM_PLANES_OFFSET", offsetof(SceneData, frustumPlanes)},
        {"SCENE_CLIP_PLANES_OFFSET", offsetof(SceneData, clipPlanes)},
        {"SCENE_RUN_FIRST_OFFSET", offsetof(SceneData, runFirst)},
        {"SCENE_SHADOWED_LIGHTS_OFFSET", offsetof(SceneData, shadowedLights)},
        {"SCENE_SHADOW_LIGHT_SIZES_OFFSET", offsetof(SceneData, shadowLightSizes)},
        {"SCENE_RUN_CHUNK_FIRST_OFFSET", offsetof(SceneData, runChunkFirst)},
        {"SCENE_RUN_MESHLET_FIRST_OFFSET", offsetof(SceneData, runMeshletFirst)},
        {"SCENE_RUN_MESHLET_BUDGET_OFFSET", offsetof(SceneData, runMeshletBudget)},
        {"GEOMETRY_LODS_OFFSET", offsetof(GeometryData, lods)},
        {"PARTICLE_EMITTER_COLORS_OFFSET", offsetof(ParticleEmitterData, colors)},
        {"PARTICLE_EMITTER_SIZES_OFFSET", offsetof(ParticleEmitterData, sizes)},
        {"ANIMATION_BLEND_LAYERS_OFFSET", offsetof(AnimationBlendData, layers)},
        {"ANIMATION_BLEND_TRACKS_OFFSET", offsetof(AnimationBlendData, tracks)},
        {"PARTICLE_VIEW_LIST_FIRST_OFFSET", offsetof(ParticleView, listFirst)},
        {"PARTICLE_FRAME_BURST_COUNTS_OFFSET", offsetof(ParticleEmitterFrame, burstCounts)},
        {"PARTICLE_FRAME_BURST_AGES_OFFSET", offsetof(ParticleEmitterFrame, burstAges)},
    };
    std::map<std::string, size_t> offsets = readOffsets(RASM_TEST_SHADER_DIR "/lib/core.slang");
    offsets.merge(readOffsets(RASM_TEST_SHADER_DIR "/lib/geometryTypes.slang"));
    offsets.merge(readOffsets(RASM_TEST_SHADER_DIR "/lib/particleTypes.slang"));
    offsets.merge(readOffsets(RASM_TEST_SHADER_DIR "/lib/animationTypes.slang"));
    for (const auto &[name, offset] : expected)
    {
        CAPTURE(name);
        const auto found = offsets.find(name);
        REQUIRE(found != offsets.end());
        CHECK(found->second == offset);
    }
    // A new constant gets a line above.
    CHECK(offsets.size() == std::size(expected));
}
