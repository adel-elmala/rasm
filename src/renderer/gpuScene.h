// clang-format off
#pragma once

#include "renderer/labelPlacement.h"
#include "rasm/handle.h"
#include "rasm/scene.h"
#include "rasm/types.h"
#include "rasm/material.h"
#include "core/rangeAllocator.h"
#include "renderer/blendSort.h"
#include "renderer/gpuTable.h"
#include "renderer/uberMaterialTypes.h"
#include "renderer/weightedBlend.h"

#include <cstdint>
#include <string>
#include <vector>

namespace rasm
{

    // A view's scene data starts at a multiple of 256 bytes in its buffer: D3D12 reads it as a constant buffer (P39).
    constexpr uint64_t                  SCENE_DATA_STRIDE                                                   = (sizeof(gfx::SceneData) + 255) / 256 * 256;

    // The words of the cull stats buffer. Must match the STATS_* constants in shaders/passes/cull.slang,
    // shaders/passes/lightClusters.slang and shaders/passes/glyphCull.slang.
    constexpr uint32_t                  CULL_STATS_DRAWS                                                    = 0;
    constexpr uint32_t                  CULL_STATS_TRIANGLES                                                = 1;    // low, high
    constexpr uint32_t                  CULL_STATS_LOD0_TRIANGLES                                           = 3;    // low, high
    constexpr uint32_t                  CULL_STATS_LOD_DRAWS                                                = 5;    // one per LOD
    constexpr uint32_t                  CULL_STATS_LIGHTS_VISIBLE                                           = CULL_STATS_LOD_DRAWS + MAX_MESH_LODS; // lightClusters.slang
    constexpr uint32_t                  CULL_STATS_LIGHTS_DROPPED                                           = CULL_STATS_LIGHTS_VISIBLE + 1;
    constexpr uint32_t                  CULL_STATS_MESHLETS                                                 = CULL_STATS_LIGHTS_DROPPED + 1;
    constexpr uint32_t                  CULL_STATS_MESHLETS_CULLED                                          = CULL_STATS_MESHLETS + 1;
    constexpr uint32_t                  CULL_STATS_MESHLETS_WHOLE                                           = CULL_STATS_MESHLETS + 2;  // draws past a run's budget, drawn whole
    constexpr uint32_t                  CULL_STATS_LOD_TRIANGLES                                            = CULL_STATS_MESHLETS_WHOLE + 1;    // low, high: before meshlet culling
    constexpr uint32_t                  CULL_STATS_GLYPHS                                                   = CULL_STATS_LOD_TRIANGLES + 2;
    constexpr uint32_t                  CULL_STATS_GLYPHS_VISIBLE                                           = CULL_STATS_GLYPHS + 1;
    constexpr uint32_t                  CULL_STATS_DECALS_VISIBLE                                           = CULL_STATS_GLYPHS_VISIBLE + 1;    // lightClusters.slang
    constexpr uint32_t                  CULL_STATS_DECALS_DROPPED                                           = CULL_STATS_DECALS_VISIBLE + 1;
    constexpr uint32_t                  CULL_STATS_WORDS                                                    = CULL_STATS_DECALS_DROPPED + 1;
    // The counter buffer of a frame slot (GpuScene::cullStats): the cull stats, then what the Hi-Z hides in each view (its
    // draws, their triangles, and the draws it does not hide), then each view's weighted range, two words.
    constexpr uint32_t                  COUNTER_HIDDEN                                                      = CULL_STATS_WORDS;
    constexpr uint32_t                  HIDDEN_WORDS                                                        = 3;
    constexpr uint32_t                  COUNTER_WEIGHTED_RANGES                                             = COUNTER_HIDDEN + HIDDEN_WORDS * MAX_SCENE_VIEWS;
    constexpr uint32_t                  COUNTER_WORDS                                                       = COUNTER_WEIGHTED_RANGES + 2 * MAX_SCENE_VIEWS;

    constexpr uint8_t                   POINT_RUN_NONE                                                      = 0;
    constexpr uint8_t                   POINT_RUN_POINTS                                                    = 1;
    constexpr uint8_t                   POINT_RUN_GLYPHS                                                    = 2;
    constexpr uint8_t                   POINT_RUN_GLYPHS_TWO_SIDED                                          = 3;

    // The cull phases of cull.slang.
    constexpr uint32_t                  CULL_EARLY                                                          = 0;
    constexpr uint32_t                  CULL_LATE                                                           = 1;
    constexpr uint32_t                  CULL_UNCOUNTED                                                      = 2;        // or'ed to a task draw's phase: its meshlets were counted in another pass

    // What the scene views of one shadow share (addShadowPasses): one pass culls them all, its dispatches side by side, and
    // one pass draws a directional light's cascades.
    struct ShadowPasses
    {
        uint32_t                        cull                                                                = UINT32_MAX;   // in the graph, once the first view is added
        uint32_t                        draw                                                                = UINT32_MAX;
        std::vector<uint32_t>           views                                                               = {};
    };

    // The targets of a shaded view's ambient occlusion, of half its size (src/renderer/ambientOcclusion.cpp); invalid
    // without it.
    struct OcclusionTargets
    {
        RenderTargetHandle              depth                                                               = {};
        RenderTargetHandle              occlusion                                                           = {};
        RenderTargetHandle              blurred                                                             = {};   // what the view's shaders read (gfx::SceneData::occlusionTexture)
    };

    struct EntityDrawState
    {
        uint32_t                        firstInstance                                                       = 0;
        uint32_t                        instanceCount                                                       = 0;
        uint16_t                        scenes                                                              = 0;
        bool                            waitingForTextures                                                  = false;
        uint32_t                        movedSync                                                           = UINT32_MAX;   // GpuScene::syncCount when its rows last changed
        Transform                       syncedTransform                                                     = {};   // the entity transform the last synced frame drew
        uint32_t                        listStamp                                                           = 0;    // the draw list rebuild that last met it, so it is drawn once
        int32_t                         firstLabel                                                          = -1;   // its first label slot (GpuScene::labelSlots), -1 without labels
        uint32_t                        labelCount                                                          = 0;
        uint32_t                        hatch                                                               = 0;    // the lines of its filled sections: its place in the first scene it was added to (INSTANCE_HATCH_SHIFT)
        int32_t                         pointLod                                                            = -1;   // a point chunk's PointChunkLod, as points.slang reads it; -1: never set
    };

    struct DrawRun
    {
        AlphaMode                       alphaMode                                                           = AlphaMode::NONE;
        CullMode                        cullMode                                                            = CullMode::NONE;
        bool                            points                                                              = false;    // point cloud chunks, drawn by the point pipeline
        BlendMethod                     blendMethod                                                         = BlendMethod::SORTED;  // of a BLEND run: weighted, additive or sorted
        uint32_t                        first                                                               = 0;
        uint32_t                        count                                                               = 0;
        uint32_t                        meshletDraws                                                        = 0;    // draws whose geometry has meshlets
        uint32_t                        meshlets                                                            = 0;    // their meshlets at the LOD with the most
        uint32_t                        chunks                                                              = 0;    // their chunks of 64 at that LOD
        uint32_t                        firstSlot                                                           = 0;    // tier B: its draw slots (SceneDrawList::slots)
        uint32_t                        slotCount                                                           = 0;
        bool                            plain                                                               = true;     // every material is plain (isPlain): drawn by plainPipeline, plainMeshPipeline
    };

    // Tier B (no draw count): the draws of a run with one geometry and one material, one after another in the list. Its
    // records are one indirect draw each, instanced: a LOD of the slot's visible draws (cull.slang's slotMain).
    struct DrawSlot
    {
        uint32_t                        firstDraw                                                           = 0;
        uint32_t                        drawCount                                                           = 0;
        uint32_t                        firstRecord                                                         = 0;
        uint32_t                        recordCount                                                         = 0;    // min(drawCount, the geometry's LOD count)
    };

    struct DrawTotals
    {
        uint32_t                        draws                                                               = 0;
        uint64_t                        triangles                                                           = 0;
        uint32_t                        unculledDraws                                                       = 0;
        uint64_t                        unculledTriangles                                                   = 0;
    };

    struct SceneDrawList
    {
        std::vector<gfx::DrawInfo>      draws;
        std::vector<DrawRun>            runs;
        uint64_t                        triangleCount                                                       = 0;
        BufferHandle                    buffers[MAX_FRAMES_IN_FLIGHT]                                       = {};
        uint32_t                        bufferCapacity[MAX_FRAMES_IN_FLIGHT]                                = {};
        uint8_t                         staleSlots                                                          = 0;
        bool                            rebuild                                                             = false;
        std::vector<EntityHandle>       labelEntities;                                                              // drawn entities with labels, for each view's placement
        std::vector<TextureHandle>      passTextures;                                                               // tier B (RenderContext::bindsPassTextures): the textures of the sorted see-through draws
        std::vector<uint32_t>           drawSlots;                                                                  // tier B: per draw, its draw slot
        std::vector<DrawSlot>           slots;                                                                      // tier B
        std::vector<uint32_t>           slotMaterials;                                                              // tier B: per draw slot, the index of the material whose textures its draws bind (group 2)
        uint32_t                        recordCount                                                         = 0;    // tier B: the slots' records
        uint32_t                        glyphChunks                                                         = 0;
        uint32_t                        glyphBatches                                                        = 0;
        CullMode                        glyphCullMode                                                       = CullMode::BACK;
        uint32_t                        weightedGlyphChunks                                                 = 0;    // glyph chunks with a BLEND material, drawn weighted
    };

    struct SceneView
    {
        glm::dmat4                      previousViewProjection                                              = glm::dmat4(1.0);  // the frame before's, world space, without jitter
        glm::dmat4                      frozenViewProjection                                                = glm::dmat4(1.0);  // world space
        glm::dvec3                      frozenOrigin                                                        = glm::dvec3(0.0);  // the render space of frozenPlanes, frozenLodDepthPlane and frozenViewPoint
        SceneHandle                     scene;
        CameraHandle                    camera;
        RenderTargetHandle              renderTarget;
        uint32_t                        face                                                                = 0;    // of a cube target
        SceneShadow                     shadows[MAX_VIEW_SHADOWS]                                           = {};   // a depth-only view's own shadow is shadows[0]
        uint32_t                        shadowCount                                                         = 0;
        bool                            depthOnly                                                           = false;
        bool                            mirrored                                                            = false;    // its view matrix mirrors the world (a cube face), so front faces turn clockwise
        BufferHandle                    visibleDraws[MAX_FRAMES_IN_FLIGHT]                                  = {};   // the draws, the meshlet draws, then culling's scratch (VisibleDrawLayout)
        uint32_t                        visibleCapacity[MAX_FRAMES_IN_FLIGHT]                               = {};
        uint32_t                        meshletCapacity[MAX_FRAMES_IN_FLIGHT]                               = {};   // meshlet draws
        uint32_t                        chunkCapacity[MAX_FRAMES_IN_FLIGHT]                                 = {};
        BufferHandle                    meshletVisibility                                                   = {};   // a bit per meshlet of an instance, kept across frames like visibility
        uint32_t                        meshletRuns                                                         = 0;    // this frame's runs drawn by meshlets
        bool                            meshShaders                                                         = false;    // this frame's meshlets: task and mesh shaders, not indirect draws
        uint32_t                        runMeshletFirst[gfx::MAX_DRAW_RUNS]                                 = {};
        uint32_t                        runMeshletSize[gfx::MAX_DRAW_RUNS]                                  = {};
        BufferHandle                    hiz[MAX_FRAMES_IN_FLIGHT]                                           = {};
        uint32_t                        hizCapacity[MAX_FRAMES_IN_FLIGHT]                                   = {};
        BufferHandle                    visibility                                                          = {};
        BufferHandle                    sortBuffers[MAX_FRAMES_IN_FLIGHT]                                   = {};   // a shaded view's: the blend sort's keys, then its copy of the draws
        uint32_t                        sortCapacity[MAX_FRAMES_IN_FLIGHT]                                  = {};
        BufferHandle                    pointRaster[MAX_FRAMES_IN_FLIGHT]                                   = {};   // a shaded view's compute path for small points (getPointRasterLayout), grown under the same handle
        uint64_t                        pointRasterBytes[MAX_FRAMES_IN_FLIGHT]                              = {};
        uint32_t                        pointBatchCapacity[MAX_FRAMES_IN_FLIGHT]                            = {};
        BufferHandle                    pointAtomics[MAX_FRAMES_IN_FLIGHT]                                  = {};   // with no 64-bit buffer atomics: the header and two words a pixel (gpuAtomics)
        uint64_t                        pointAtomicBytes                                                    = 0;    // each slot's; 0: none, as one of them could not be made
        uint32_t                        pointAtomicsWait                                                    = 0;    // frames until they are asked for again, doubled with each failure in a row
        uint32_t                        pointAtomicsDelay                                                   = 0;
        bool                            pointRasterStarted[MAX_FRAMES_IN_FLIGHT]                            = {};   // the slot's header holds a frame's chunks of small points, for recordPointReset
        bool                            rasterPoints                                                        = false;    // this frame's culls send small points to the compute path
        BufferHandle                    glyphCull[MAX_FRAMES_IN_FLIGHT]                                     = {};
        uint64_t                        glyphCullBytes[MAX_FRAMES_IN_FLIGHT]                                = {};
        uint32_t                        glyphChunkCapacity[MAX_FRAMES_IN_FLIGHT]                            = {};
        uint32_t                        glyphBatchCapacity[MAX_FRAMES_IN_FLIGHT]                            = {};
        BufferHandle                    glyphAtomics[MAX_FRAMES_IN_FLIGHT]                                  = {};   // tier B: the glyph cull's header and counts per chunk and LOD (gpuAtomics)
        uint64_t                        glyphAtomicBytes[MAX_FRAMES_IN_FLIGHT]                              = {};
        bool                            drawGlyphs                                                          = false;
        BufferHandle                    particleDraws[MAX_FRAMES_IN_FLIGHT]                                 = {};   // a shaded view's particle draws, counts, lists and sort keys (getParticleViewLayout)
        uint64_t                        particleDrawBytes[MAX_FRAMES_IN_FLIGHT]                             = {};
        BufferHandle                    particleDepth[MAX_FRAMES_IN_FLIGHT]                                 = {};   // its linear depth per pixel, from its Label Depth pass
        uint64_t                        particleDepthBytes[MAX_FRAMES_IN_FLIGHT]                            = {};
        uint64_t                        particleDepthAddress[MAX_FRAMES_IN_FLIGHT]                          = {};   // the copy a collision may read; 0: none
        bool                            drawParticles                                                       = false;    // this frame culls and draws particles
        bool                            particlesOnly                                                       = false;    // a scene with no draws but particles: only its particle work runs
        bool                            particleLists[gfx::PARTICLE_LISTS]                                  = {};   // by ParticleBlend: drawn this frame
        bool                            particleDepthCopy                                                   = false;
        uint32_t                        particleSortCapacity                                                = 0;
        uint32_t                        graphs                                                              = 0;    // graphs that hold it; 0 is a free slot
        bool                            ready                                                               = false;
        bool                            culled                                                              = false;
        BufferHandle                    slotCounts[MAX_FRAMES_IN_FLIGHT]                                    = {};   // tier B: MAX_MESH_LODS counts per draw slot (gpuAtomics), zero between culls
        uint32_t                        slotCountCapacity[MAX_FRAMES_IN_FLIGHT]                             = {};   // draw slots
        bool                            sky                                                                 = false;    // this frame's SceneData names a sky to draw
        bool                            grid                                                                = false;    // and a grid (its camera's)
        bool                            drawMask                                                            = false;    // this frame's pipelines for the MASK runs, or the depth-only MASK and BLEND runs, exist
        bool                            decals                                                              = false;    // its scene has decals this frame, and its opaque and MASK runs draw them (RASM_DECALS)
        bool                            drawBlend                                                           = false;    // a shaded view's Transparent pass has a run and a pipeline
        bool                            sortBlend                                                           = false;    // the cull pass sorts the blend run
        uint32_t                        blendRun                                                            = gfx::MAX_DRAW_RUNS;
        uint32_t                        weightedRun                                                         = gfx::MAX_DRAW_RUNS;   // a shaded view's BlendMethod::WEIGHTED run
        uint32_t                        additiveRun                                                         = gfx::MAX_DRAW_RUNS;   // its BlendMethod::ADDITIVE run, which a depth-only view leaves out
        bool                            drawWeighted                                                        = false;    // this frame draws weighted surfaces (its run, its glyphs) and composites them
        bool                            drawWeightedGlyphs                                                  = false;
        bool                            drawAdditive                                                        = false;
        RenderTargetHandle              weightedTarget                                                      = {};   // the weighted sums, coverage and motion (getWeightedTargetDesc), made at the first weighted frame
        bool                            weightedRangeStarted[MAX_FRAMES_IN_FLIGHT]                          = {};   // the slot's weighted range words (COUNTER_WEIGHTED_RANGES) are this view's, read back two frames later
        WeightedRange                   weightedDepths                                                      = {};   // the span of the weights over frames
        uint32_t                        groupCount                                                          = 0;
        uint32_t                        hizLevelCount                                                       = 0;
        bool                            late                                                                = false;
        DebugView                       debugView                                                           = DebugView::NONE;
        bool                            frozen                                                              = false;
        bool                            hiddenCounted[MAX_FRAMES_IN_FLIGHT]                                 = {};       // the slot's frame counted what the Hi-Z hid (COUNTER_HIDDEN)
        uint32_t                        occlusionPause                                                      = 0;        // frames left without occlusion culling, since it hid too little
        bool                            occlusionCulled                                                     = false;    // the last frame that was not frozen had a late pass, which left the visibility
        glm::vec4                       frozenPlanes[6]                                                     = {};
        float                           frozenLodPixelsPerUnit                                              = 0.0f;
        glm::vec4                       frozenLodDepthPlane                                                 = glm::vec4(0.0f);
        glm::vec4                       frozenViewPoint                                                     = glm::vec4(0.0f);
        uint32_t                        width                                                               = 0;
        uint32_t                        height                                                              = 0;
        bool                            jitter                                                              = false;    // the graph that runs has a TAA pass: the projection takes a sub-pixel offset per frame
        bool                            exported                                                            = false;    // an export's view: its pipelines are the RASM_EXPORT_VIEW variants
        bool                            clipped                                                             = false;    // its camera has clip planes: rasm.slang's pipelines are the RASM_CLIP variants
        uint32_t                        jitterFrame                                                         = 0;        // counts the jittered frames, for getTaaJitter
        bool                            hasPrevious                                                         = false;
        LabelPlacement                  labels;                                                                     // a shaded view's labels over frames
        std::vector<LabelCandidate>     labelCandidates;                                                            // scratch, keeps its capacity
        BufferHandle                    labelBuffers[MAX_FRAMES_IN_FLIGHT]                                  = {};   // each label slot's alpha, which the vertex stage reads; grows under the same handle
        BufferHandle                    labelProbes[MAX_FRAMES_IN_FLIGHT]                                   = {};   // each label slot's depth test (gfx::SceneData::labelProbesPtr)
        BufferHandle                    labelFades                                                          = {};   // each label slot's fade by depth, kept across frames like visibility
        uint32_t                        labelCapacity[MAX_FRAMES_IN_FLIGHT]                                 = {};
        uint32_t                        labelFadeCapacity                                                   = 0;
        uint32_t                        labelDepthFirst                                                     = 0;    // this frame's first slot for the Label Depth pass
        uint32_t                        labelDepthSlots                                                     = 0;    // and its end; 0: it does nothing
        std::vector<glm::vec4>          labelProbeData;                                                             // scratch, keeps its capacity
        gfx::SceneData                  sceneData                                                           = {};   // this frame's, as the GPU reads it: a pick starts from it
        glm::mat4                       projection                                                          = glm::mat4(1.0f);  // this frame's, without jitter
        glm::dvec3                      origin                                                              = glm::dvec3(0.0);  // this frame's render space
        OcclusionTargets                occlusionTargets                                                    = {};   // of the graph that runs
        bool                            occluded                                                            = false;    // drawn with the RASM_OCCLUSION variants, and its depth first: its graph has the occlusion passes, and nothing turns them off this frame
        bool                            fogged                                                              = false;    // its scene has fog: rasm.slang's, the sky's and the particles' pipelines are the RASM_FOG variants
        bool                            softShadows                                                         = false;    // one of its shadows has a lightSize: drawn with the RASM_SOFT_SHADOWS variants
        bool                            ambientOcclusion                                                    = false;    // this frame finds its occlusion and shades with it
        uint32_t                        environmentGrid                                                     = UINT32_MAX;   // EnvironmentShadowGrids::grids: a shaded view reads it, and a depth-only one draws its map; UINT32_MAX: none
        bool                            environmentShadowed                                                 = false;    // a shaded view that reads its grid this frame, with the RASM_OCCLUSION variants
        PipelineHandle                  sectionFillPipeline                                                 = {};       // a section's view: its shaded view's, of this frame
        uint32_t                        sectionOf                                                           = UINT32_MAX;   // a section's view: its shaded view; its renderTarget is the one of the graph that runs
        uint32_t                        preparedSync                                                        = UINT32_MAX;   // GpuScene::syncCount of the frame prepareSceneView last ran in
    };

    // A shaded view's pipelines for one sample count of its target: they must match the attachments they draw into.
    constexpr uint32_t                  SAMPLE_VARIANTS                                                     = 4;        // 1, 2, 4 and 8 samples
    constexpr uint32_t                  MOTION_VARIANT                                                      = SAMPLE_VARIANTS;  // 1 sample and a MOTION_FORMAT color
    constexpr uint32_t                  EXPORT_VARIANTS                                                     = MOTION_VARIANT + 1;   // an export's view, by log2 of its samples: RASM_EXPORT_VIEW
    // What a view's rasm.slang pipelines are compiled for, one define each (getSurfaceDefines).
    enum class SurfaceVariant : uint32_t
    {
        PLAIN                           = 0,
        CLIPPED,
        OCCLUDED,
        FOGGED,
        FOGGED_OCCLUDED,
        SOFT_SHADOWS,                   // with fog and ambient occlusion too, each where the view has it
    };
    constexpr uint32_t                  SURFACE_VARIANTS                                                    = static_cast<uint32_t>(SurfaceVariant::SOFT_SHADOWS) + 1;

    struct DebugPipelines
    {
        PipelineHandle                  pipeline                                                            = {};
        PipelineHandle                  maskPipeline                                                        = {};
        PipelineHandle                  blendPipeline                                                       = {};
        PipelineHandle                  meshPipeline                                                        = {};       // the opaque and MASK runs' meshlets, with mesh shaders
        PipelineHandle                  meshMaskPipeline                                                    = {};
    };

    // The opaque and MASK pipelines with RASM_DECALS, for a view whose scene has decals.
    struct DecalPipelines
    {
        PipelineHandle                  pipeline                                                            = {};
        PipelineHandle                  maskPipeline                                                        = {};
        PipelineHandle                  meshPipeline                                                        = {};
        PipelineHandle                  meshMaskPipeline                                                    = {};
    };

    struct ShadedPipelines
    {
        PipelineHandle                  pipeline                                                            = {};
        PipelineHandle                  plainPipeline                                                       = {};       // the opaque runs of plain materials alone (RASM_PLAIN)
        PipelineHandle                  maskPipeline                                                        = {};       // alpha-to-coverage with more than one sample
        PipelineHandle                  blendPipeline                                                       = {};
        PipelineHandle                  skyPipeline                                                         = {};
        PipelineHandle                  gridPipeline                                                        = {};
        PipelineHandle                  pointPipeline                                                       = {};       // the point run's (passes/points.slang), alpha-to-coverage with more than one sample
        PipelineHandle                  pointResolvePipeline                                                = {};       // the compute path's points into the target (passes/pointRaster.slang)
        PipelineHandle                  glyphPipeline                                                       = {};
        PipelineHandle                  weightedPipeline                                                    = {};       // the weighted run, into the view's weighted target (weightedBlend.cpp)
        PipelineHandle                  weightedGlyphPipeline                                               = {};       // the glyph chunks with a BLEND material, the same way
        PipelineHandle                  compositePipeline                                                   = {};       // the weighted target over the view's target
        PipelineHandle                  additivePipeline                                                    = {};       // the additive run, its light added
        PipelineHandle                  sectionFillPipeline                                                 = {};       // the cuts of the clip planes, filled (sectionFill.cpp)
        PipelineHandle                  particlePipelines[gfx::PARTICLE_LISTS]                              = {};       // by ParticleBlend (particles.cpp)
        PipelineHandle                  meshPipeline                                                        = {};       // the opaque and MASK runs' meshlets, with mesh shaders
        PipelineHandle                  meshMaskPipeline                                                    = {};
        PipelineHandle                  plainMeshPipeline                                                   = {};
        PipelineHandle                  plainMaskPipeline                                                   = {};       // the MASK runs of plain materials alone
        PipelineHandle                  plainMeshMaskPipeline                                               = {};
        DecalPipelines                  decals;
        DebugPipelines                  debug;
        DebugPipelines                  overdraw;
        PipelineHandle                  ghostPipeline                                                       = {};
    };

    struct GpuScene
    {
        GpuTable                        instances;
        GpuTable                        materials;
        BufferHandle                    sceneData[MAX_FRAMES_IN_FLIGHT]                                     = {};
        ShadedPipelines                 shaded[SURFACE_VARIANTS][2 * SAMPLE_VARIANTS + 1]                   = {};       // by SurfaceVariant, then log2 of the target's samples, then MOTION_VARIANT, then EXPORT_VARIANTS
        PipelineHandle                  depthPipeline                                                       = {};
        PipelineHandle                  depthMaskPipeline                                                   = {};
        PipelineHandle                  depthMeshPipeline                                                   = {};
        PipelineHandle                  depthMeshMaskPipeline                                               = {};
        PipelineHandle                  depthPlainMaskPipeline                                              = {};       // the MASK runs of plain materials alone
        PipelineHandle                  depthPlainMeshMaskPipeline                                          = {};
        PipelineHandle                  sortPipelines[BLEND_SORT_STEPS]                                     = {};
        PipelineHandle                  cullCountPipeline                                                   = {};
        PipelineHandle                  cullWritePipeline                                                   = {};
        PipelineHandle                  cullSlotPipeline                                                    = {};   // tier B: the draw slots' records (slotMain)
        PipelineHandle                  hizPipeline                                                         = {};
        PipelineHandle                  labelDepthPipeline                                                  = {};
        PipelineHandle                  sectionPipelines[SAMPLE_VARIANTS]                                   = {};   // by log2 of the samples: what the clip planes cross, counted (sectionFill.cpp)
        PipelineHandle                  occlusionPipeline                                                   = {};   // ambientOcclusion.slang
        PipelineHandle                  occlusionBlurPipeline                                               = {};
        PipelineHandle                  meshletCountPipeline                                                = {};
        PipelineHandle                  meshletWritePipeline                                                = {};
        PipelineHandle                  pointResetPipeline                                                  = {};
        PipelineHandle                  pointClearPipeline                                                  = {};
        PipelineHandle                  pointRasterPipeline                                                 = {};
        PipelineHandle                  pointCopyPipeline                                                   = {};       // with no 64-bit buffer atomics: the raster's pixels to where the resolve reads them
        PipelineHandle                  glyphResetPipeline                                                  = {};
        PipelineHandle                  glyphCountPipeline                                                  = {};
        PipelineHandle                  glyphWritePipeline                                                  = {};
        BufferHandle                    cullStats[MAX_FRAMES_IN_FLIGHT]                                     = {};   // COUNTER_WORDS the GPU's atomics add to
        BufferHandle                    cullStatsRead[MAX_FRAMES_IN_FLIGHT]                                 = {};   // their copy at the frame's end, in host-cached memory (P42)
        bool                            cullStatsCopied[MAX_FRAMES_IN_FLIGHT]                               = {};
        uint32_t                        counters[COUNTER_WORDS]                                             = {};   // the current slot's copy, read once a frame after its fence (updateFrameStats)
        SceneView                       views[MAX_SCENE_VIEWS];
        DrawTotals                      drawTotals[MAX_FRAMES_IN_FLIGHT]                                    = {};
        std::vector<EntityDrawState>    entities;
        std::vector<CullMode>           instanceCullModes;
        std::vector<AlphaMode>          instanceAlphaModes;
        std::vector<BlendMethod>        instanceBlendMethods;                                                       // per instance row: getBlendMethod of its material
        bool                            blendMethodLogged                                                   = false;
        bool                            sampleShadingLogged                                                 = false;
        std::vector<uint8_t>            instancePlain;                                                              // per instance row: isPlain of its material
        std::vector<uint8_t>            materialPlain;                                                              // per material row: isPlain, which a moving entity's refresh reads every frame
        std::vector<uint8_t>            instancePoints;                                                             // per instance row: POINT_RUN_*
        RangeAllocator                  instanceRows;                                                               // a range per entity, reused at once: each slot has its own copy
        RangeAllocator                  meshletWords;                                                               // each view's meshlet visibility words, a range per instance row of a mesh with meshlets
        std::vector<uint32_t>           instanceMeshlets;                                                           // per instance row: the meshlets of its LOD with the most
        std::vector<uint8_t>            instanceLodCounts;                                                          // per instance row: its geometry's LODs (tier B's draw slots)
        std::vector<uint32_t>           instanceMaterials;                                                          // per instance row: its material's index (tier B's draw slots)
        std::vector<uint32_t>           textureSets;                                                                // tier B: Renderer::getTextureSets's, kept for its memory
        std::vector<uint64_t>           textureSetKeys;                                                             // each set's textures (index, generation), then its first material
        std::vector<int32_t>            instanceMeshletWords;                                                       // per instance row: its first word, -1 for none
        std::vector<uint32_t>           instanceMeshletWordCounts;
        bool                            meshletWordsFullLogged                                              = false;
        RangeAllocator                  labelSlots;                                                                 // MAX_LABELS: a range per entity with labels
        std::vector<uint32_t>           labelStamps;                                                                // per slot: counts its labels, so a view sees a new one start hidden
        bool                            labelSlotsFullLogged                                                = false;
        std::vector<EntityHandle>       entitiesWaitingForMesh;
        std::vector<EntityHandle>       entitiesWaitingForTextures;
        std::vector<EntityHandle>       movedEntities;          // rows written since the last sync: their previousWorld is the last synced matrix
        std::vector<EntityHandle>       settlingEntities;       // moved before the last sync: the next sync writes previousWorld = world
        uint32_t                        syncCount                                                           = 0;
        bool                            texturesFinished                                                    = false;
        uint32_t                        rebuildStamp                                                        = 0;
        SceneDrawList                   drawLists[MAX_SCENES];
    };

    ShadedPipelines&                    getShadedPipelines(GpuScene& gpuScene, RenderContext& ctx, const SceneView& view);
    const char*                         getMotionDefine(RenderContext& ctx, const SceneView& view);
    std::string                         getSurfaceDefines(RenderContext& ctx, const SceneView& view);
    std::string                         getFoggedDefines(RenderContext& ctx, const SceneView& view);
    // The device address of a view's SceneData in a frame slot's buffer; a pick's is at MAX_SCENE_VIEWS + its index.
    uint64_t                            getSceneDataAddress(RenderContext& ctx, const GpuScene& gpuScene, uint32_t frame, uint32_t view);
    // A material that uses only what rasm.slang keeps with RASM_PLAIN: PBR, each texture on the first UV set, no texture
    // transform.
    bool                                isPlain(const Material& material);
    // The six planes of a view-projection's frustum, normalized (an infinite far plane gives (0, 0, 0, nearZ)).
    void                                getFrustumPlanes(const glm::mat4& viewProjection, glm::vec4 planes[6]);

}
// clang-format on
