// clang-format off
#pragma once

#include "animationTypes.slang"
#include "gpuPtr.slang"
#include "renderSpace.slang"

// Constants
static const uint   INVALID_TEXTURE_INDEX = 0xFFFFFFFF;
// A run per alpha mode and cull mode, the point run, and three blend runs. Must match rasm::gfx::MAX_DRAW_RUNS.
static const uint   MAX_DRAW_RUNS       = 10;

// Selects how fragMain shades a model. Must match rasm::gfx::MaterialId.
enum class MaterialId : uint32_t { PBR, UNLIT, TERRAIN, VECTOR, POINTS, GLYPHS };

// Must match rasm::AlphaMode.
enum class AlphaMode : uint32_t { NONE, MASK, BLEND };

// The textures with a KHR_texture_transform each, in Material::textureTransforms. Must match rasm::gfx::TextureTransformSlot.
static const uint   TEXTURE_TRANSFORMS              = 5;
static const uint   TRANSFORM_BASE_COLOR            = 0;
static const uint   TRANSFORM_METALLIC_ROUGHNESS    = 1;
static const uint   TRANSFORM_NORMAL                = 2;
static const uint   TRANSFORM_OCCLUSION             = 3;
static const uint   TRANSFORM_EMISSIVE              = 4;

// MaterialData::flags. Must match rasm::gfx::MATERIAL_*.
static const uint   MATERIAL_DOUBLE_SIDED           = 1 << 0;
static const uint   MATERIAL_TEXTURE_TRANSFORM      = 1 << 1;   // a texture has a KHR_texture_transform that is not the identity
static const uint   MATERIAL_NORMAL_XY              = 1 << 2;   // the normal map has x and y only (BC5, EAC RG11): z is rebuilt
static const uint   MATERIAL_WEIGHTED               = 1 << 3;   // BLEND, drawn by weighted blended transparency (BlendMethod::WEIGHTED, every GLYPHS material)
static const uint   MATERIAL_ADDITIVE               = 1 << 4;   // BLEND, its light added (BlendMethod::ADDITIVE)
static const uint   MATERIAL_UNCLIPPED              = 1 << 5;   // the camera's clip planes do not cut it (Material::clipped)

// SceneData::viewFlags. Must match rasm::gfx::VIEW_*.
static const uint   VIEW_DEPTH_ONLY                 = 1 << 0;   // a shadow map's view: it draws no VECTOR material
static const uint   VIEW_SECTION                    = 1 << 1;   // a section's view: it draws the closed meshes that a clip plane crosses
// InstanceData::flags. Must match rasm::gfx::INSTANCE_*.
static const uint   INSTANCE_NO_DECALS              = 1 << 0;   // its surfaces take no decal (Entity::receivesDecals)
static const uint   INSTANCE_CLOSED                 = 1 << 1;   // its triangles close a volume (MeshGeometry::closed)
static const uint   INSTANCE_HATCH_SHIFT            = 2;        // 0 to 3: the lines that fill its sections (passes/section.slang)
// Decal::flags. Must match rasm::gfx::DECAL_*.
static const uint   DECAL_NORMAL_XY                 = 1 << 0;   // the normal map has x and y only (BC5, EAC RG11): z is rebuilt

// Must match rasm::MAX_SHADOW_CASCADES.
static const uint MAX_SHADOW_CASCADES = 4;
// Must match rasm::MAX_VIEW_SHADOWS.
static const uint MAX_VIEW_SHADOWS = 4;
// Must match rasm::MAX_CLIP_PLANES.
static const uint MAX_CLIP_PLANES = 8;
// Must match rasm::gfx::MAX_SHADOW_MAPS: MAX_VIEW_SHADOWS lights of up to MAX_SHADOW_CASCADES maps.
static const uint MAX_SHADOW_MAPS = 16;

struct DrawInfo
{
    uint32_t        indexCount;
    uint32_t        instanceCount;
    uint32_t        firstIndex;
    int32_t         vertexOffset;
    uint32_t        firstInstance;
};

enum class LightType : uint32_t { DIRECTIONAL, POINT, SPOT };

// Must match rasm::gfx::Light (scalar layout): a row of the light table, at the light's handle index.
struct Light
{
    float3      position;       // point and spot lights
    float       intensity;
    float3      color;
    float       range;          // point and spot lights; 0: unbounded, a global light
    float3      direction;      // directional and spot lights
    LightType   type;
    float       spotScale;      // the cone's falloff: saturate(dot(direction, -l) * spotScale + spotOffset)
    float       spotOffset;
    float3      positionLow;    // position is the high part; getLight gives the light with its position in render space
};

// Must match rasm::gfx::ShadowedLight: a light of the view that has a shadow, and its maps.
struct ShadowedLight
{
    uint32_t    light;          // its row in the light table
    uint32_t    firstMap;       // in SceneData::shadowMaps
    uint32_t    mapCount;       // its cascades, or 1 for a spot or a point light (a cube)
};

// Must match rasm::gfx::Decal (scalar layout): a row of the decal table, at the decal's handle index.
struct Decal
{
    float3      centerHigh;     // the box's center is centerHigh + centerLow; getDecalCenter gives it in render space
    uint32_t    albedo;         // bindless; INVALID_TEXTURE_INDEX: the tint alone
    float3      centerLow;
    uint32_t    normal;         // bindless; INVALID_TEXTURE_INDEX: the surface's normal
    float3      rows[3];        // dot(rows[i], p - center) is in -1..1 inside the box: its axes over their half extents
    uint32_t    orm;            // bindless; INVALID_TEXTURE_INDEX: the surface's occlusion, roughness and metallic
    float4      tint;           // linear color times the albedo; a: how much of it covers the surface
    float       opacity;
    float       normalStrength;
    float       ormStrength;
    float       angleScale;     // the angle fade: saturate(dot(normal, Z) * angleScale + angleOffset)
    float       angleOffset;
    float       fadeScale;      // the distance fade: saturate(distance * fadeScale + fadeOffset); 0 and 1 without one
    float       fadeOffset;
    uint32_t    flags;          // DECAL_*
};

// A matrix of SceneData, and of the structs in it. On WGSL and MSL (*scene) reads it with bit_cast, which takes a
// float4x4's words in rows, and the buffer has them in columns: a float4x4 there would be read transposed. So it is its
// columns, and a float4x4 where it is used. mul with a vector, m[row] and (float3x3) work on it as it is; for anything
// else put it in a float4x4 first.
#if defined(RASM_WGSL) || defined(RASM_METAL)
struct SceneMatrix
{
    float4      x;
    float4      y;
    float4      z;
    float4      w;

    __subscript(int row) -> float4  { [ForceInline] get { return float4(x[row], y[row], z[row], w[row]); } }
};

extension float4x4
{
    __implicit_conversion(100)
    [ForceInline] __init(SceneMatrix m) { this = transpose(float4x4(m.x, m.y, m.z, m.w)); }
}
extension float3x3
{
    [ForceInline] __init(SceneMatrix m) { this = transpose(float3x3(m.x.xyz, m.y.xyz, m.z.xyz)); }
}

[ForceInline] float4 mul(SceneMatrix m, float4 v)           { return mul(float4x4(m), v); }
[ForceInline] float4x4 mul(SceneMatrix a, SceneMatrix b)    { return mul(float4x4(a), float4x4(b)); }
#else
typealias SceneMatrix = float4x4;
#endif

// Must match rasm::gfx::ShadowMap.
struct ShadowMap
{
    SceneMatrix matrix;         // render space to clip: a cascade's or a spot's projection * view; a point light's face projection
    uint32_t    texture;        // bindless index of the depth; a point light's is a cube (gCubeTextures)
    float       split;          // a cascade's: the view depth where it ends
};

// Must match rasm::gfx::GridData: the camera's reference grid in the view's render space (passes/grid.slang).
struct GridData
{
    float3      axisX;          // the plane's X axis
    float       height;         // the view origin's height above the plane, along normal
    float3      axisZ;
    float       cellSize;       // the finest level's cells
    float3      normal;
    float       subdivisions;
    uint32_t    residueX;       // floor(the origin's X on the plane / cellSize) modulo period
    uint32_t    residueZ;
    float       fractionX;      // the rest, in cells
    float       fractionZ;
    float2      originCells;    // the origin on the plane in cells, rounded: the axes and the extent
    float2      extent;         // half sizes in cells; 0: endless
    float4      minorColor;
    float4      majorColor;
    float4      xAxisColor;     // the line along axisX, alpha 0 without axes
    float4      zAxisColor;
    float       lineWidth;      // pixels
    float       majorLineWidth;
    float       fadeDistance;   // 0: no fade
    uint32_t    levelCount;     // the levels above the finest; 0: no grid
    uint32_t    period;         // subdivisions^levelCount
    uint32_t    zero;           // keeps the size a multiple of 8
};

struct MetallicRoughnessMaterial
{
    float4      baseColorFactor;
    uint32_t    baseColorTextureIndex;
    uint32_t    baseColorTextureCoordinate; // TEXCOORD_0 / TEXCOORD_1 ,...
    uint32_t    metallicRoughnessTextureIndex;
    uint32_t    metallicRoughnessTextureCoordinate; // TEXCOORD_0 / TEXCOORD_1 ,...
    float       metallicFactor;
    float       roughnessFactor;
};

struct NormalMaterial
{
    uint32_t    normalTextureIndex;
    uint32_t    normalTextureCoordinate; // TEXCOORD_0 / TEXCOORD_1 ,...
    float       scale;
};

struct OcclusionMaterial
{
    uint32_t    occlusionTextureIndex;
    uint32_t    occlusionTextureCoordinate; // TEXCOORD_0 / TEXCOORD_1 ,...
    float       strength;
};

struct EmissiveMaterial
{
    uint32_t    emissiveTextureIndex;
    uint32_t    emissiveTextureCoordinate; // TEXCOORD_0 / TEXCOORD_1 ,...
    float3      emissiveFactor;
};

// KHR_texture_transform: uv' = (dot(matrix.xy, uv), dot(matrix.zw, uv)) + offset. Identity without the extension.
struct TextureTransform
{
    float4      matrix;
    float2      offset;
};

struct Material
{
    MetallicRoughnessMaterial   metallicRoughness;
    NormalMaterial              normal;
    OcclusionMaterial           occlusion;
    EmissiveMaterial            emissive;           // emissiveFactor holds KHR_materials_emissive_strength too
};

// A TERRAIN material's heights (lib/terrain.slang); zero for the others. Must match rasm::gfx::TerrainData.
struct TerrainData
{
    uint32_t            heights;            // bindless index
    uint32_t            heightKind;         // TERRAIN_HEIGHTS_*
    float               heightScale;        // metres = heightOffset + heightScale * sample
    float               heightOffset;
    float               minHeight;
    float               skirt;
    float               sphereRadius;       // 0: flat
};

// A VECTOR material's style (lib/vector.slang); zero for the others. Must match rasm::gfx::VectorData.
struct VectorData
{
    float4              color;              // linear, straight alpha
    float4              outlineColor;
    float               width;              // in pixels or metres (VECTOR_METRES)
    float               outlineWidth;
    float               dashLength;
    float               gapLength;
    uint32_t            flags;              // VECTOR_*
    int32_t             drawOrder;
    uint32_t            font;               // the font atlas's bindless index, INVALID_TEXTURE_INDEX without a font
    float               distanceRange;      // the atlas's: a texel holds 0.5 + distance / distanceRange
};

// The head of a view's point raster buffer (passes/pointRaster.slang): the raster and clear dispatches' group counts,
// indirect, the pixels the compute path's chunks can reach, and what the next frame's choice of path needs of every chunk
// of small points (isRasterDense in points.slang). Must match rasm::gfx::PointRasterHeader.
struct PointRasterHeader
{
    uint32_t            rasterGroups;
    uint32_t            rasterY;
    uint32_t            rasterZ;
    uint32_t            clearGroups;
    uint32_t            clearY;
    uint32_t            clearZ;
    uint32_t            rectMinX;
    uint32_t            rectMinY;
    uint32_t            rectMaxX;
    uint32_t            rectMaxY;
    uint32_t            smallPoints;
    uint32_t            smallMinX;
    uint32_t            smallMinY;
    uint32_t            smallMaxX;
    uint32_t            smallMaxY;
    uint32_t            dense;
};

// The byte offsets of PointRasterHeader's fields, for gpuPtr.slang's field forms on DXIL. tests/gpuPtrTests.cpp checks
// them against the C++ struct.
static const uint POINT_RASTER_GROUPS_OFFSET        = 0;
static const uint POINT_RASTER_Y_OFFSET             = 4;
static const uint POINT_RASTER_Z_OFFSET             = 8;
static const uint POINT_RASTER_CLEAR_GROUPS_OFFSET  = 12;
static const uint POINT_RASTER_CLEAR_Y_OFFSET       = 16;
static const uint POINT_RASTER_CLEAR_Z_OFFSET       = 20;
static const uint POINT_RASTER_RECT_MIN_X_OFFSET    = 24;
static const uint POINT_RASTER_RECT_MIN_Y_OFFSET    = 28;
static const uint POINT_RASTER_RECT_MAX_X_OFFSET    = 32;
static const uint POINT_RASTER_RECT_MAX_Y_OFFSET    = 36;
static const uint POINT_RASTER_SMALL_POINTS_OFFSET  = 40;
static const uint POINT_RASTER_SMALL_MIN_X_OFFSET   = 44;
static const uint POINT_RASTER_SMALL_MIN_Y_OFFSET   = 48;
static const uint POINT_RASTER_SMALL_MAX_X_OFFSET   = 52;
static const uint POINT_RASTER_SMALL_MAX_Y_OFFSET   = 56;
static const uint POINT_RASTER_DENSE_OFFSET         = 60;

// The head of a view's glyph buffer (passes/glyphCull.slang): the cull's group count, indirect, the chunks it kept and
// the glyph draw's command count. Must match rasm::gfx::GlyphCullHeader.
struct GlyphCullHeader
{
    uint32_t            groups;
    uint32_t            groupsY;
    uint32_t            groupsZ;
    uint32_t            chunkCount;
    uint32_t            commandCount;
    uint32_t            weightedCommandCount;   // the commands of the chunks with a BLEND material, after the others' capacity
    uint32_t            padding[2];
};

// The byte offsets of GlyphCullHeader's fields, for gpuPtr.slang's field forms on DXIL (tests/gpuPtrTests.cpp).
static const uint GLYPH_CULL_GROUPS_OFFSET                  = 0;
static const uint GLYPH_CULL_GROUPS_Y_OFFSET                = 4;
static const uint GLYPH_CULL_GROUPS_Z_OFFSET                = 8;
static const uint GLYPH_CULL_CHUNK_COUNT_OFFSET             = 12;
static const uint GLYPH_CULL_COMMAND_COUNT_OFFSET           = 16;
static const uint GLYPH_CULL_WEIGHTED_COMMAND_COUNT_OFFSET  = 20;

// A glyph chunk the view's cull kept (lib/glyphs.slang). Must match rasm::gfx::GlyphChunkSlot.
struct GlyphChunkSlot
{
    uint32_t            row;
    uint32_t            firstBatch;         // its glyphs' slots and list entries start at firstBatch * GLYPH_BATCH_GLYPHS
    uint32_t            firstCommand;       // its shape's LODs' draws in glyphCommandsPtr
    uint32_t            lodCount;
    uint32_t            counts[MAX_MESH_LODS];  // its visible glyphs per LOD
};

// The byte offsets of GlyphChunkSlot's fields, for gpuPtr.slang's field forms on DXIL (tests/gpuPtrTests.cpp).
static const uint GLYPH_CHUNK_ROW_OFFSET            = 0;
static const uint GLYPH_CHUNK_FIRST_BATCH_OFFSET    = 4;
static const uint GLYPH_CHUNK_FIRST_COMMAND_OFFSET  = 8;
static const uint GLYPH_CHUNK_LOD_COUNT_OFFSET      = 12;
static const uint GLYPH_CHUNK_COUNTS_OFFSET         = 16;

// A POINTS material's style (lib/points.slang); zero for the others. Must match rasm::gfx::PointData.
struct PointData
{
    float4              color;              // linear, straight alpha
    float               size;               // diameter in pixels or metres (POINT_METRES)
    uint32_t            flags;              // POINT_*
    uint32_t            colormap;           // bindless index, INVALID_TEXTURE_INDEX without one
    float               rangeMin;           // the scalars the colormap spans (their logarithms with POINT_LOG)
    float               rangeMax;
    float               density;            // points drawn per point-size square of the chunk on screen; 0: all
};

// The texture transforms come after the rest, so a shader copies Material without them and reads them only for a
// material whose flags have MATERIAL_TEXTURE_TRANSFORM.
struct MaterialData
{
    Material            material;
    MaterialId          materialId;
    AlphaMode           alphaMode;
    float               alphaCutoff;
    uint32_t            flags;
    TextureTransform    textureTransforms[TEXTURE_TRANSFORMS];
    TerrainData         terrain;
    VectorData          vector;
    PointData           points;
};

// The byte offset of MaterialData::textureTransforms, for gpuPtr.slang's loadArrayField on DXIL (tests/gpuPtrTests.cpp).
static const uint MATERIAL_TEXTURE_TRANSFORMS_OFFSET = 100;

struct InstanceData
{
    float4          world[3];           // the rows of the affine world matrix; w: the translation's high part
    float3          translationLow;     // the translation is w + translationLow; getWorldMatrix gives it in render space
    float3x3        normalMatrix;
    uint32_t        geometryIndex;
    uint32_t        materialIndex;
    float4          previousWorld[3];   // the rows the frame before drew, for motion; w: its translation minus this one
    int32_t         animationRow;       // its InstanceTransform in SceneData::animatedTransformsPtr, -1: the matrices above
    int32_t         meshletVisibility;  // its first word in each view's meshlet visibility bits, -1: none; a VECTOR mesh with labels (no meshlets): its first label slot; a point chunk: its PointChunkLod (lib/points.slang)
    uint32_t        flags;              // INSTANCE_*
};

// The grid of cells around a camera that holds the shadows in the environment's light (lib/environmentShadow.slang), as
// one frame fills and reads it. Must match gfx::EnvironmentGrid.
struct EnvironmentGrid
{
    float4                     mapX;                              // render space to the map's texel: dot(mapX, float4(p, 1))
    float4                     mapY;
    float4                     mapDepth;                          // and to its depth, reversed-Z
    float3                     corner;                            // render space: the grid's corner with the smallest coordinates
    float                      cellSize;                          // world units
    int3                       firstCell;                         // the world cell at the corner
    uint32_t                   map;                               // bindless: the scene's depth from this frame's direction
    int3                       previousFirstCell;                 // the corner's in the last frame that filled the grid
    uint32_t                   direction;                         // this frame's, an index into directions
    GpuPtr<uint4>              answers;                           // per cell: a bit per direction that is open (xy) and that was asked (zw)
    GpuPtr<uint32_t>           cells;                             // per cell: its openness (packOpenness)
    GpuPtr<float4>             directions;                        // to the surroundings, in the world
    float                      strength;                          // 0 to 1: the share of the shadows that counts
    uint32_t                   padding;
};

struct SceneData
{
    SceneMatrix                projection;
    SceneMatrix                view;
    float3                     originHigh;                        // the view's origin, its camera: render space = world - origin (toRenderSpace)
    uint32_t                   shadowedLightCount;                // shadowedLights in use
    GpuPtr<VertexFull>         vertsPtr;
    GpuPtr<DrawInfo>           drawInfoPtr;
    GpuPtr<InstanceData>       instancesPtr;
    GpuPtr<MaterialData>       materialsPtr;
    GpuPtr<GeometryData>       geometryPtr;
    GpuPtr<DrawInfo>           allDrawsPtr;                       // the scene's whole draw list; cull.slang packs the visible ones into drawInfoPtr
    GpuPtr<uint32_t>           drawCountsPtr;                     // visible draws per run, written by cull.slang
    GpuPtr<uint32_t>           cullSlotsPtr;                      // cull.slang's scratch: a draw's slot among its group's visible draws, and its LOD
    GpuPtr<uint32_t>           groupCountsPtr;                    // cull.slang's scratch: visible draws per group of 64
    GpuPtr<uint32_t>           cullStatsPtr;                      // the frame's visible draws, triangles and LODs, added up by cull.slang (STATS_* there)
    GpuPtr<uint32_t>           visibilityPtr;                     // per instance row: 1 if the last occlusion test saw it, read by the early cull
    GpuPtr<float>              hizPtr;                            // the call's Hi-Z: farthest depth per texel, levels packed one after another
    GpuPtr<uint32_t>           colorsPtr;                         // the vertex color pool: RGBA8, RGB sRGB-encoded (GeometryData::colorOffset)
    GpuPtr<uint2>              sortKeysPtr;                       // the blend sort's keys: (~view depth, draw), sortCapacity of them (sort.slang)
    GpuPtr<DrawInfo>           sortDrawsPtr;                      // the blend sort's copy of the blend run's visible draws
    GpuPtr<Light>              lightsPtr;                         // the light table
    GpuPtr<uint32_t>           sceneLightsPtr;                    // the scene's light rows: globalLightCount global lights, then the local ones
    GpuPtr<uint32_t>           clustersPtr;                       // the view's light clusters (lightClusters.slang); null: every pixel shades every local light
    float4                     frustumPlanes[6];                  // render space, inside where dot(xyz, p) + w >= 0
    uint32_t                   drawCount;
    uint32_t                   runCount;
    uint32_t                   runFirst[MAX_DRAW_RUNS];
    uint32_t                   blendRun;                          // the run the Transparent pass draws, sorted back to front; MAX_DRAW_RUNS without one
    uint32_t                   pointRun;                          // the run of point cloud chunks (lib/points.slang); MAX_DRAW_RUNS without one
    uint32_t                   sortCapacity;
    uint32_t                   hizLevelCount;                     // 0: no occlusion culling for this call
    uint32_t                   depthTexture;                      // bindless index of the pass's depth texture
    uint32_t                   viewportWidth;                     // the pass's size in pixels
    uint32_t                   viewportHeight;
    float                      lodErrorPixels;                    // culling picks the coarsest LOD whose error stays under this on screen
    int32_t                    forcedLod;                         // >= 0: every draw uses this LOD (or its mesh's coarsest), for debugging
    ShadowMap                  shadowMaps[MAX_SHADOW_MAPS];       // the maps of the shadowed lights, found through ShadowedLight::firstMap
    float                      lodPixelsPerUnit;                  // the LOD camera's pixels per world unit at view depth 1 (lodSelection.slang)
    float4                     lodDepthPlane;                     // dot(lodDepthPlane, float4(p, 1)) is p's view depth from the LOD camera; 0 if orthographic
    uint32_t                   environmentSpecular;               // bindless cube of prefiltered light; INVALID_TEXTURE_INDEX: no environment
    uint32_t                   environmentSpecularMips;
    uint32_t                   environmentIrradiance;             // bindless cube
    uint32_t                   environmentSky;                    // bindless cube drawn behind the scene; INVALID_TEXTURE_INDEX: no sky
    uint32_t                   brdfLut;                           // bindless 2D: the split sum's scale and bias of f0
    float                      environmentIntensity;
    float2                     environmentRotation;               // cos and sin of the environment's turn around +Y
    ShadowedLight              shadowedLights[MAX_VIEW_SHADOWS];
    uint32_t                   globalLightCount;                  // directional lights and lights without a range, shaded at every pixel
    uint32_t                   localLightCount;                   // lights with a range, sorted into clusters
    float                      nearZ;                             // the camera's near plane, where the clusters start
    uint32_t                   depthSamples;                      // samples per pixel of depthTexture; the Hi-Z build reads each one
    SceneMatrix                previousViewProjection;            // the frame before's, without jitter, for motion
    float2                     jitter;                            // NDC offset added to clip x and y (times w): TAA's sub-pixel jitter
    float                      textureLodBias;                    // added to the material textures' mip level: -1 while jittered, sharper
    uint32_t                   debugView;                         // rasm::DebugView: what a RASM_DEBUG_VIEW pipeline shows (debugViews.slang); also keeps animatedTransformsPtr 8-byte aligned
    GpuPtr<InstanceTransform>  animatedTransformsPtr;             // this slot's rows, written by the Animate pass
    GpuPtr<VertexFull>         skinnedVertsPtr;                   // this slot's skinned vertices, written by the Skin pass
    GpuPtr<VertexFull>         previousSkinnedVertsPtr;           // the other slot's: the frame before's
    GpuPtr<GeometryMeshlet>    meshletsPtr;                       // the geometry pool's meshlet stream
    GpuPtr<DrawInfo>           meshletDrawsPtr;                   // the view's visible meshlet draws, each run's at runMeshletFirst; null: no meshlets
    GpuPtr<uint4>              meshletChunksPtr;                  // per chunk of up to 64 meshlets of a draw: draw, lod and flags, first meshlet, count
    GpuPtr<uint2>              chunkMasksPtr;                     // per chunk: its visible meshlets
    GpuPtr<uint32_t>           chunkSumsPtr;                      // per 64 chunks: their visible meshlets
    GpuPtr<uint4>              meshletArgsPtr;                    // per run: the meshlet dispatches' group counts, then the run's chunk count
    GpuPtr<uint32_t>           meshletDrawCountsPtr;              // per run: its visible meshlet draws
    GpuPtr<uint2>              groupMeshletsPtr;                  // per cull group: its chunks and its meshlets
    GpuPtr<uint32_t>           meshletVisibilityPtr;              // the view's bits: 1 where a meshlet passed its last occlusion test
    float4                     cullViewPoint;                     // the camera's position (w = 1), or an orthographic view's direction (w = 0)
    uint32_t                   runChunkFirst[MAX_DRAW_RUNS];
    uint32_t                   runMeshletFirst[MAX_DRAW_RUNS];
    uint32_t                   runMeshletBudget[MAX_DRAW_RUNS];   // a run's meshlet draws past this are drawn whole
    uint32_t                   meshletRuns;                       // a bit per run whose big draws are drawn by meshlets
    uint32_t                   coneRuns;                          // a bit per run culled by face, where the cone test holds
    uint32_t                   viewFlags;                         // VIEW_*
    uint32_t                   hiddenStats;                       // the word at cullStatsPtr of what the Hi-Z hides in this view: draws, triangles, then the draws it does not; 0: not counted
    GpuPtr<uint32_t>           meshletDataPtr;                    // the meshlets' vertices and triangles, for the mesh shaders; null without them
    float3                     originLow;                         // the origin is originHigh + originLow
    uint32_t                   zero;                              // 0, which the shader compiler cannot know (renderSpace.slang)
    float4                     environmentOrientation;            // quaternion (x, y, z, w): the environment's frame in the world (environment.slang)
    GpuPtr<float>              labelsPtr;                         // a shaded view's label slots' alpha (lib/vector.slang); null: every label shown
    GridData                   grid;                              // the camera's grid, levelCount 0 without one
    GpuPtr<float4>             labelProbesPtr;                    // per label slot: its anchor's pixel, the depth it must be in front of, its test (LABEL_PROBE_*)
    GpuPtr<float>              labelFadesPtr;                     // the view's label slots' fade by depth, kept across frames (passes/labelDepth.slang)
    float                      labelFadeStep;                     // the fade's change this frame
    uint32_t                   labelSlotCount;                    // slots the Label Depth pass tests: 0 to this
    GpuPtr<uint2>              pointsPtr;                         // the point pool in 8 B units: each chunk's header, positions and colors (lib/points.slang)
    GpuPtr<PointRasterHeader>  pointRasterPtr;                    // the view's point raster buffer; null: every point by triangles (passes/pointRaster.slang)
    GpuPtr<uint2>              pointBatchesPtr;                   // per batch: the instance row, first point | count << 16
    GpuPtr<uint64_t>           pointPixelsPtr;                    // per pixel: depth << 32 | instance row << 16 | point, 0 where no point
    uint32_t                   pointBatchCapacity;
    uint32_t                   decalCount;                        // rows at sceneDecalsPtr; 0: no pixel looks for a decal
    GpuPtr<GlyphCullHeader>    glyphCullPtr;                      // the view's glyph buffer; null: no glyph is drawn (passes/glyphCull.slang)
    GpuPtr<GlyphChunkSlot>     glyphChunksPtr;                    // per glyph chunk the cull kept
    GpuPtr<uint32_t>           glyphBatchesPtr;                   // per batch: chunk slot << 8 | its batch in the chunk
    GpuPtr<DrawInfo>           glyphCommandsPtr;                  // per kept chunk and LOD of its shape: the glyph draw's commands
    GpuPtr<uint32_t>           glyphSlotsPtr;                     // per glyph of a kept chunk: its place among its chunk's LOD | lod << 24, or GLYPH_CULLED
    GpuPtr<uint32_t>           glyphListPtr;                      // the visible glyphs, chunk slot << 16 | glyph, each chunk's by LOD
    uint32_t                   glyphChunkCapacity;
    uint32_t                   glyphBatchCapacity;
    uint32_t                   weightedRun;                       // the run of BlendMethod::WEIGHTED draws, MAX_DRAW_RUNS without one (or in a depth-only view)
    uint32_t                   additiveRun;                       // the run of BlendMethod::ADDITIVE draws, MAX_DRAW_RUNS without one
    GpuPtr<uint32_t>           weightedRangePtr;                  // two words the cull writes: the nearest and farthest view depth of the weighted draws (getDepthBits); null: none
    float2                     weightedDepths;                    // the view depths the weights span (near, far); far <= near: this frame's words at weightedRangePtr
    uint32_t                   weightedAccum;                     // bindless: the weighted sums (color times weight, alpha times weight)
    uint32_t                   weightedCoverage;                  // bindless: the coverage, 1 - the product of (1 - alpha), in r; with motion in a, after the motion sums
    uint32_t                   weightedSamples;                   // samples per pixel of the two
    float                      pixelScale;                        // output pixels per pixel of a size given in pixels (widths, text, points, the grid's lines) and of the LOD error: 1, or an export's
    GpuPtr<Decal>              decalsPtr;                         // the decal table
    GpuPtr<uint32_t>           sceneDecalsPtr;                    // the scene's decal rows, the topmost first
    GpuPtr<uint32_t>           decalClustersPtr;                  // the view's decal clusters (lib/lightClusters.slang); null: every pixel tests every decal
    GpuPtr<float3>             positionsPtr;                      // the geometry pool's positions alone, one per vertex of vertsPtr: what a depth-only draw reads (passes/shadow.slang)
    GpuPtr<uint32_t>           drawSlotsPtr;                      // tier B (no draw count): per draw of the list, its draw slot (cull.slang); null elsewhere
    GpuPtr<uint4>              slotRangesPtr;                     // tier B: per draw slot: its first draw, draw count, first record and record count
    GpuPtr<DrawInfo>           slotRecordsPtr;                    // tier B: the view's indirect records, each draw slot's from its first record
    GpuPtr<uint32_t>           slotCountsPtr;                     // tier B: per draw slot, MAX_MESH_LODS visible counts (the atomic pool), 0 between culls
    uint32_t                   slotCount;                         // tier B: draw slots at slotRangesPtr
    uint32_t                   clipPlaneCount;                    // planes in clipPlanes: the camera's, or a cascade's around its casters; 0: nothing is cut
    uint32_t                   pickRect[2];                       // a pick's own copy only: what getPickPosition (pick.slang) stretches over the viewport, in the view's pixels, x | y << 16 and width | height << 16
    float4                     clipPlanes[MAX_CLIP_PLANES];       // render space, kept where dot(xyz, p) + w >= 0 (lib/clipPlanes.slang)
    uint32_t                   occlusionTexture;                  // bindless: the view's ambient occlusion at half its size (lib/ambientOcclusion.slang); INVALID_TEXTURE_INDEX: none
    float                      occlusionRadius;                   // how far a surface looks for what hides the light, in world units
    float                      occlusionStrength;                 // 0 to 1: the share of the occlusion that counts
    float                      occlusionPixelsPerUnit;            // pixels of the half-size image per world unit, at clip w 1
    uint32_t                   occlusionDepthTexture;             // bindless: the depth it is found from, read by the occlusion passes alone
    uint32_t                   skyView;                           // bindless: an atmosphere's table of the sky, drawn instead of environmentSky (lib/atmosphere.slang); INVALID_TEXTURE_INDEX: none
    float                      skyHorizonAngle;                   // radians from straight up to the horizon
    uint32_t                   skyPadding;
    float3                     sunDirection;                      // to the sun, in the environment's frame
    float3                     sunDiskColor;                      // the sun's disk in the sky; 0: not drawn
    uint32_t                   skyPadding2[2];
    float3                     fogColor;                          // its own, or what the environment's light is multiplied by (fogFromSky)
    float                      fogDensity;                        // per meter at the base height (lib/fog.slang); read by the RASM_FOG variants alone
    float3                     fogUp;                             // render space: the direction it thins out in
    float                      fogFalloff;                        // 1 / the meters after which it is e times thinner; 0: the same at every height
    float                      fogHeight;                         // the camera's height over the base height
    float                      fogSky;                            // 0 to 1: how much of it is drawn in front of the sky
    uint32_t                   fogFromSky;
    float3                     fogSunDirection;                   // render space: to the sun, the scene's brightest directional light
    float3                     fogSunLight;                       // what the fog sends on of its light to every side (lib/fog.slang); 0 without fogFromSky
    float                      shadowLightSizes[MAX_VIEW_SHADOWS]; // per shadowed light: 0, or its width one unit away (directional), or its diameter (shadow.slang)
    uint32_t                   sectionTexture;                    // bindless: what the Section pass counted (passes/section.slang), read by the Section Fill pass alone
    GpuPtr<EnvironmentGrid>    environmentGridPtr;                // the shadows in the environment's light (lib/environmentShadow.slang); null: none
};

// The byte offsets of SceneData's arrays that shaders index with a variable, for gpuPtr.slang's loadArrayField on DXIL
// (tests/gpuPtrTests.cpp).
static const uint SCENE_SHADOW_MAPS_OFFSET          = 468;
static const uint SCENE_FRUSTUM_PLANES_OFFSET      = 288;
static const uint SCENE_RUN_FIRST_OFFSET           = 392;
static const uint SCENE_SHADOWED_LIGHTS_OFFSET      = 1672;
static const uint SCENE_RUN_CHUNK_FIRST_OFFSET     = 1928;
static const uint SCENE_RUN_MESHLET_FIRST_OFFSET   = 1968;
static const uint SCENE_RUN_MESHLET_BUDGET_OFFSET  = 2008;
static const uint SCENE_CLIP_PLANES_OFFSET         = 2520;
static const uint SCENE_SHADOW_LIGHT_SIZES_OFFSET  = 2780;

// Output pixels per pixel of a size given in pixels. Only an export's pipelines (RASM_EXPORT_VIEW) and the compute passes
// every view shares (RASM_PIXEL_SCALE) read it; every other view's is 1, which the compiler folds away, so their shaders
// do no work for it.
#if defined(RASM_EXPORT_VIEW) || defined(RASM_PIXEL_SCALE)
float getPixelScale(GpuPtr<SceneData> scene)
{
    return (*scene).pixelScale;
}
#else
float getPixelScale(GpuPtr<SceneData> scene)
{
    return 1.0;
}
#endif

// Each indirect draw restarts DrawIndex at 0, so firstDraw is added back to find the draw's DrawInfo.
// argument is the cull phase (cull.slang, and the draw passes for the culling debug view) or the Hi-Z level.
struct PushConstants
{
    GpuPtr<SceneData>  scene;
    uint32_t           firstDraw;
    uint32_t           argument;
};

// SceneData's words as rows, which bit_cast and reinterpret turn into its fields. A view's is at a multiple of 256 bytes
// (SCENE_DATA_STRIDE), so a uint4 may read them.
struct SceneDataRows
{
    uint4                      rows[sizeof(SceneData) / 16];
    uint2                      tail;
};

#if defined(RASM_METAL)
// On Metal GpuPtr's Load<T> writes out a load of each of SceneData's words for each (*scene).field, and Apple's
// compiler reads them all: 4 s for the viewer's first frame (P58). bit_cast leaves the field's words, as on WGSL (P54).
[ForceInline] __prefix SceneData operator*(GpuPtr<SceneData> p)
{
    SceneDataRows rows = *(SceneDataRows*)p.bits;
    return bit_cast<SceneData>(rows);
}
#endif

// A pass with push constants of its own (passes/inspect.slang) defines RASM_OWN_PUSH_CONSTANTS before it includes
// this file, and goes without the functions that read pc.
#if !defined(RASM_OWN_PUSH_CONSTANTS)
[[vk::push_constant]]
ConstantBuffer<PushConstants> pc;

#if defined(RASM_DXIL) || defined(RASM_WGSL)
// The view's scene data, the one pc.scene points to, as a constant buffer: every thread of a draw reads the same words,
// which the constant cache serves (D3D12CommandBuffer::pushConstants binds it at b2; P39). WGSL reads it as a uniform
// too: WebGPUCommandBuffer::pushConstants binds the uniform pool's copy of the buffer pc.scene names (P44), one load
// per field where a pool's Load<T> loads the whole struct. Its words are uint4 rows, which a constant buffer lays out
// as the buffer holds them, and reinterpret or bit_cast puts them in SceneData's fields. So on DXIL and WGSL (*p) of any
// GpuPtr<SceneData> reads pc.scene's: a shader that reads another view's scene data uses p[0], or, as particles.slang
// and inspect.slang do, push constants of its own (RASM_OWN_PUSH_CONSTANTS), which leave this out.
#if defined(RASM_DXIL)
ConstantBuffer<SceneDataRows> gSceneData : register(b2);
#else
[[vk::binding(8, 0)]] ConstantBuffer<SceneDataRows> gSceneData;
#endif

[ForceInline] __prefix SceneData operator*(GpuPtr<SceneData> p)
{
    // On WGSL reinterpret unpacks every field for each one read (P54); with bit_cast each read takes the field's words.
    // It needs the copy in rows: Slang 2026.7 leaves a bit_cast of the uniform itself as it is, which is no WGSL.
    SceneDataRows rows = gSceneData;
#if defined(RASM_DXIL)
    return reinterpret<SceneData>(rows);
#else
    return bit_cast<SceneData>(rows);
#endif
}
#endif

// The draw's index in the scene: its index in the indirect call plus the call's first draw.
uint getDrawIndex()
{
    return getCallDrawIndex() + pc.firstDraw;
}

// The index of a scene draw's DrawInfo at drawInfoPtr. With no draw count (WGSL, MSL) RASM draws a draw slot's visible
// draws as the instances of one record whose first instance is the first of them (cull.slang's slotMain), so there each
// instance's draw is at its instance index.
#if defined(RASM_DRAW_SLOTS)
#define getSceneDrawIndex(instanceId)                   getInstanceIndex(instanceId)
#else
#define getSceneDrawIndex(instanceId)                   getDrawIndex()
#endif

// The instance of an indirect draw whose records are at draws (pc.firstDraw counted from there): its first instance plus
// instanceId. SPIR-V's InstanceIndex has the first instance. ExecuteIndirect writes none where DXIL reads it (D71), so
// there the draw reads it from its own record, which is a DrawInfo on both backends (DeviceFacts::indirectDrawStride).
#if defined(RASM_DXIL)
#define getIndirectInstanceIndex(draws, instanceId)     ((draws)[getDrawIndex()].firstInstance + (instanceId))
#else
#define getIndirectInstanceIndex(draws, instanceId)     getInstanceIndex(instanceId)
#endif
#endif

bool hasTexture(uint textureIndex)
{
    return textureIndex != INVALID_TEXTURE_INDEX;
}

// A clip position without the view's TAA jitter, which SceneData::projection adds to x and y (times w).
float4 removeJitter(GpuPtr<SceneData> scene, float4 clip)
{
    return float4(clip.xy - (*scene).jitter * clip.w, clip.zw);
}

// The screen motion from the frame before to this one, in UV units (v grows down), from the two clip positions of the
// same point: UV now minus UV then, so the point was at uv - motion. Both are without jitter, so a still scene has none.
// A point that was behind the camera (w <= 0) had no place on the screen: its motion puts it off the screen, where
// TAA takes this frame only.
float2 getMotion(float4 currentClip, float4 previousClip)
{
    if (previousClip.w <= 1e-6)
        return float2(2.0);
    float2 delta = currentClip.xy / currentClip.w - previousClip.xy / previousClip.w;
    return delta * float2(0.5, -0.5);
}

// A material texture at the view's mip bias: TAA's jitter blends the frames into a sharper image than one frame, so it
// reads one mip sharper (SceneData::textureLodBias).
#if !defined(RASM_OWN_PUSH_CONSTANTS)
float4 sampleMaterial(BindlessTexture texture, float2 uv)
{
    return texture.SampleBias(uv, (*pc.scene).textureLodBias);
}

// glTF base color: factor * texture * COLOR_0, or without the texture when the material has none.
float4 sampleBaseColor(MetallicRoughnessMaterial material, float2 uv, float4 vertexColor)
{
    float4 color = material.baseColorFactor * vertexColor;
    if (hasTexture(material.baseColorTextureIndex))
        color *= sampleMaterial(getMaterialTexture(material.baseColorTextureIndex, SLOT_ALBEDO), uv);
    return color;
}
#endif

// Pick the interpolated UV set a material texture asked for (glTF TEXCOORD_n). Sets we do not
// carry yet fall back to TEXCOORD_0, mirroring the CPU-side fallback in loadMaterial.
float2 selectUV(uint texCoordSet, float2 uv0, float2 uv1, float2 uv2)
{
    if (texCoordSet == 1) return uv1;
    if (texCoordSet == 2) return uv2;
    return uv0;
}

float2 applyTextureTransform(TextureTransform transform, float2 uv)
{
    return float2(dot(transform.matrix.xy, uv), dot(transform.matrix.zw, uv)) + transform.offset;
}

// A mesh's tangent frame follows its own UVs. A normal map sampled through a transform needs the frame of the transformed
// ones: its x points where the new u grows, its y where the new v falls (cross(N, T) * w, as glTF has it). Interpolation
// shortens the normal, and with it the bitangent, so the tangent is scaled alike; the result's length is free, since
// getNormalFromMap normalizes it. w = 0 (no tangents) stays 0: that frame comes from the sampled UVs.
float4 transformTangent(TextureTransform transform, float3 normal, float4 tangent)
{
    float4 m = transform.matrix;
    float side = m.x * m.w - m.y * m.z < 0.0 ? -1.0 : 1.0;
    float3 bitangent = cross(normal, tangent.xyz) * tangent.w;
    return float4((tangent.xyz * (m.w * length(normal)) + bitangent * m.z) * side, tangent.w * side);
}

// The UV set one texture asked for, through its KHR_texture_transform. The flag is the same for the whole draw, so the
// branch is uniform, and a material without transforms does not load them. A shader that reads several textures
// branches once for all of them instead (fragMain): a branch per texture costs the opaque draws about 6% (05_city).
float2 getTextureUV(GpuPtr<MaterialData> material, uint transform, uint texCoordSet, float2 uv0, float2 uv1, float2 uv2)
{
    float2 uv = selectUV(texCoordSet, uv0, uv1, uv2);
    if (((*material).flags & MATERIAL_TEXTURE_TRANSFORM) == 0)
        return uv;
    return applyTextureTransform(loadArrayField(material, textureTransforms, MATERIAL_TEXTURE_TRANSFORMS_OFFSET, transform, TextureTransform), uv);
}

float decodeSrgb(float encoded)
{
    return encoded <= 0.04045 ? encoded / 12.92 : pow((encoded + 0.055) / 1.055, 2.4);
}

// A world position stored as a high and a low float, in the view's render space: the world moved so that the camera
// is at the origin (renderSpace.slang).
float3 toRenderSpace(GpuPtr<SceneData> scene, float3 high, float3 low)
{
    return subtractSplit(high, low, (*scene).originHigh, (*scene).originLow, (*scene).zero);
}

// A light row with its position in render space.
Light getLight(GpuPtr<SceneData> scene, uint row)
{
    Light light     = (*scene).lightsPtr[row];
    light.position  = toRenderSpace(scene, light.position, light.positionLow);
    return light;
}

float3 getRowTranslation(float4 rows[3])
{
    return float3(rows[0].w, rows[1].w, rows[2].w);
}

float4x4 getRenderMatrix(GpuPtr<SceneData> scene, float4 rows[3], float3 translationLow)
{
    float3 t = toRenderSpace(scene, getRowTranslation(rows), translationLow);
    return float4x4(float4(rows[0].xyz, t.x), float4(rows[1].xyz, t.y), float4(rows[2].xyz, t.z), float4(0.0, 0.0, 0.0, 1.0));
}

// An animated instance's matrices come from the Animate pass, every other one's from its instance row. The world
// matrix is in render space.
float4x4 getWorldMatrix(GpuPtr<SceneData> scene, GpuPtr<InstanceData> instance)
{
    if ((*instance).animationRow >= 0)
    {
        GpuPtr<InstanceTransform> transform = (*scene).animatedTransformsPtr + (*instance).animationRow;
        return getRenderMatrix(scene, (*transform).world, (*transform).translationLow);
    }
    return getRenderMatrix(scene, (*instance).world, (*instance).translationLow);
}

float3x3 getNormalMatrix(GpuPtr<SceneData> scene, GpuPtr<InstanceData> instance)
{
    if ((*instance).animationRow >= 0)
        return (*scene).animatedTransformsPtr[(*instance).animationRow].normalMatrix;
    return (*instance).normalMatrix;
}

// Where the frame before drew an object-space position, in this frame's render space: the rows' w is the translation
// the frame before drew minus this frame's, small, so it adds to this frame's translation without losing precision.
float3 getPreviousWorldPosition(GpuPtr<SceneData> scene, GpuPtr<InstanceData> instance, float3 position)
{
    float4x4 world      = getWorldMatrix(scene, instance);
    float4 rows[3]      = (*instance).previousWorld;
    if ((*instance).animationRow >= 0)
        rows = (*scene).animatedTransformsPtr[(*instance).animationRow].previousWorld;
    float3 linear       = float3(dot(rows[0].xyz, position), dot(rows[1].xyz, position), dot(rows[2].xyz, position));
    return linear + float3(world[0].w, world[1].w, world[2].w) + getRowTranslation(rows);
}

// The instance's first vertex in this slot's skinned vertices, or -1 when its vertices are the geometry pool's.
int getSkinnedVertex(GpuPtr<SceneData> scene, GpuPtr<InstanceData> instance)
{
    if ((*instance).animationRow >= 0)
        return (*scene).animatedTransformsPtr[(*instance).animationRow].skinnedVertex;
    return -1;
}

// A vertex of the draw: a skinned sub-mesh's from this frame's Skin pass, any other from the geometry pool. vertexID
// is the raw index-buffer value, local to the sub-mesh.
VertexFull getVertex(GpuPtr<SceneData> scene, GpuPtr<InstanceData> instance, int vertexOffset, uint vertexID)
{
    int skinned = getSkinnedVertex(scene, instance);
    if (skinned >= 0)
        return (*scene).skinnedVertsPtr[uint(skinned) + vertexID];
    return (*scene).vertsPtr[vertexID + vertexOffset];
}

// The object-space position the frame before drew for a vertex: a skinned one's from the other slot's skinned
// vertices, when they hold the frame before; any other vertex does not move in object space.
float3 getPreviousObjectPosition(GpuPtr<SceneData> scene, GpuPtr<InstanceData> instance, uint vertexID, float3 position)
{
    int skinned = getSkinnedVertex(scene, instance);
    if (skinned < 0 || (*scene).animatedTransformsPtr[(*instance).animationRow].skinnedMotion == 0)
        return position;
    return (*scene).previousSkinnedVertsPtr[uint(skinned) + vertexID].pos;
}

// A vertex's COLOR_0 as linear RGBA, white for a sub-mesh without colors (the color stream, geometryPool.cpp). The
// stream is indexed like the vertices, by the sub-mesh's own index.
float4 getVertexColor(GpuPtr<SceneData> scene, uint geometryIndex, uint vertexIndex)
{
    int colorOffset = (*scene).geometryPtr[geometryIndex].colorOffset;
    if (colorOffset < 0)
        return float4(1.0);
    uint packed = (*scene).colorsPtr[uint(colorOffset) + vertexIndex];
    float4 color = float4(packed & 0xFF, (packed >> 8) & 0xFF, (packed >> 16) & 0xFF, packed >> 24) / 255.0;
    return float4(decodeSrgb(color.r), decodeSrgb(color.g), decodeSrgb(color.b), color.a);
}

// A data line's vertex (a VECTOR material with a colormap): its scalar, from the color stream's word, as (value, 0, 0, -1)
// for the fragment stage to map (rasm.slang, getVectorColor); white for a mesh without colors and a vertex without a value.
float4 getVertexScalar(GpuPtr<SceneData> scene, uint geometryIndex, uint vertexIndex)
{
    int colorOffset = (*scene).geometryPtr[geometryIndex].colorOffset;
    if (colorOffset < 0)
        return float4(1.0);
    // A feature without values in the same mesh (a label, a polygon, a line added without them) holds white: it keeps
    // the material's color.
    uint word = (*scene).colorsPtr[uint(colorOffset) + vertexIndex];
    return word == 0xFFFFFFFF ? float4(1.0) : float4(asfloat(word), 0.0, 0.0, -1.0);
}

#if !defined(RASM_OWN_PUSH_CONSTANTS)
// The base color's alpha, all the alpha modes test: factor * texture * COLOR_0.
float getBaseAlpha(GpuPtr<MaterialData> material, float2 uv0, float2 uv1, float2 uv2, float vertexAlpha)
{
    float alpha = (*material).material.metallicRoughness.baseColorFactor.a * vertexAlpha;
    uint texture = (*material).material.metallicRoughness.baseColorTextureIndex;
    if (hasTexture(texture))
    {
#if defined(RASM_PLAIN)
        float2 uv = uv0;    // the draws of plain materials (isPlain in gpuScene.cpp): one UV set, no texture transform (P60)
#else
        float2 uv = getTextureUV(material, TRANSFORM_BASE_COLOR, (*material).material.metallicRoughness.baseColorTextureCoordinate, uv0, uv1, uv2);
#endif
        alpha *= sampleMaterial(getMaterialTexture(texture, SLOT_ALBEDO), uv).a;
    }
    return alpha;
}
#endif
// clang-format on