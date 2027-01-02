// clang-format off
#pragma once

#include "glm/glm.hpp"

#include "rasm/clipPlanes.h"
#include "rasm/light.h"
#include "rasm/mesh.h"
#include "rasm/particles.h"
#include "rasm/scene.h"

#include <cstddef>
#include <cstdint>

namespace rasm::gfx
{

    // A draw list has a run per alpha mode and cull mode, one run of point cloud chunks and one blend run, neither
    // culled by face. Must match shaders/lib/core.slang.
    constexpr uint32_t      MAX_DRAW_RUNS       = 10;
    // The texture slots with a KHR_texture_transform each. Must match shaders/lib/core.slang.
    constexpr uint32_t      TEXTURE_TRANSFORMS  = 5;
    enum class TextureTransformSlot : uint32_t { BASE_COLOR, METALLIC_ROUGHNESS, NORMAL, OCCLUSION, EMISSIVE };
    // MaterialData::flags. Must match shaders/lib/core.slang.
    constexpr uint32_t      MATERIAL_DOUBLE_SIDED       = 1u << 0;
    constexpr uint32_t      MATERIAL_TEXTURE_TRANSFORM  = 1u << 1;  // a texture has a KHR_texture_transform that is not the identity
    constexpr uint32_t      MATERIAL_NORMAL_XY          = 1u << 2;  // the normal map has x and y only (BC5, EAC RG11): z is rebuilt
    constexpr uint32_t      MATERIAL_WEIGHTED           = 1u << 3;  // BLEND, drawn by weighted blended transparency (BlendMethod::WEIGHTED, every GLYPHS material)
    constexpr uint32_t      MATERIAL_ADDITIVE           = 1u << 4;  // BLEND, its light added (BlendMethod::ADDITIVE)
    constexpr uint32_t      MATERIAL_UNCLIPPED          = 1u << 5;  // the camera's clip planes do not cut it (Material::clipped)

    // Selects how the uber shader's fragMain shades a model. Must match shaders/lib/core.slang.
    enum class MaterialId : uint32_t { PBR, UNLIT, TERRAIN, VECTOR, POINTS, GLYPHS };

    // PointData::flags. Must match shaders/lib/points.slang.
    constexpr uint32_t      POINT_METRES                = 1u << 0;  // size in metres, else pixels
    constexpr uint32_t      POINT_ROUND                 = 1u << 1;
    constexpr uint32_t      POINT_SPHERE                = 1u << 2;  // round, and the depth of a sphere
    constexpr uint32_t      POINT_SCALAR                = 1u << 3;  // the scalar through the colormap, else the point's color
    constexpr uint32_t      POINT_LOG                   = 1u << 4;  // rangeMin and rangeMax are logarithms
    constexpr uint32_t      POINT_CLAMP                 = 1u << 5;  // a scalar outside the range takes its end, else it is not drawn
    constexpr uint32_t      POINT_ADAPTIVE              = 1u << 6;  // the size grows with the chunk's spacing on screen, up to its largest
    constexpr uint32_t      POINT_SCALAR_INDEX_SHIFT    = 7;        // two bits: which of the point's scalars
    constexpr uint32_t      POINT_MAX_SIZE_SHIFT        = 16;       // flags' high 16 bits: POINT_ADAPTIVE's largest diameter, in 1/16 pixels

    // A point cloud chunk in the point pool, in 32-bit words: this header, then two words per point (x | y << 16,
    // z | scalar << 16, each a 16-bit step of the box), then a word per point of RGBA8 colors at colorOffset. A chunk with
    // more scalars ends with their minimum and step, two floats for the second and two for the third, and a word per point
    // (second | third << 16). The pool is read in 8 B units, so each part starts at an even word. Must match
    // shaders/lib/points.slang.
    constexpr uint32_t      POINT_CHUNK_COLORS          = 1u << 0;
    constexpr uint32_t      POINT_CHUNK_SCALARS         = 1u << 1;  // and the next two bits for the second and the third
    constexpr uint32_t      POINT_CHUNK_HEADER_WORDS    = 12;
    constexpr uint32_t      POINT_INDICES               = 3;        // a triangle a point, around its square

    // The compute point rasterizer's batches (shaders/passes/pointRaster.slang). Must match shaders/lib/points.slang.
    constexpr uint32_t      POINT_BATCH_POINTS          = 1024;     // points of a batch: a group of the raster dispatch
    constexpr uint32_t      POINT_BATCHES_PER_CHUNK     = 64;       // MAX_POINT_CHUNK_POINTS / POINT_BATCH_POINTS
    constexpr uint32_t      POINT_MAX_BATCHES           = 65535;    // a view's batches a frame: the raster dispatch's groups (maxComputeWorkGroupCount)

    // A glyph chunk in the point pool (rasm/glyphs.h), in 8 B units: a GlyphChunkHeader, then per glyph its position
    // (a float3) and its value (RGBA8 or a float scalar), then with GLYPH_CHUNK_ORIENTED a quaternion of four snorm16 per
    // glyph, then with GLYPH_CHUNK_SCALED three half floats and a spare one per glyph. Must match shaders/lib/glyphs.slang.
    constexpr uint32_t      GLYPH_CHUNK_COLORS          = 1u << 0;
    constexpr uint32_t      GLYPH_CHUNK_SCALARS         = 1u << 1;
    constexpr uint32_t      GLYPH_CHUNK_ORIENTED        = 1u << 2;
    constexpr uint32_t      GLYPH_CHUNK_SCALED          = 1u << 3;
    constexpr uint32_t      GLYPH_CHUNK_HEADER_UNITS    = 4;
    // The glyph cull (shaders/passes/glyphCull.slang). Must match shaders/lib/glyphs.slang.
    constexpr uint32_t      GLYPH_BATCH_GLYPHS          = 256;      // glyphs of a batch: a group of its dispatches
    constexpr uint32_t      GLYPH_BATCHES_PER_CHUNK     = 256;      // MAX_GLYPH_CHUNK_GLYPHS / GLYPH_BATCH_GLYPHS
    constexpr uint32_t      GLYPH_MAX_BATCHES           = 65535;    // a view's batches a frame: the dispatches' groups
    constexpr uint32_t      GLYPH_MAX_CHUNKS            = 65536;    // a visible glyph keeps its chunk's slot in 16 bits

    // VectorData::flags. Must match shaders/lib/vector.slang.
    constexpr uint32_t      VECTOR_METRES               = 1u << 0;  // width and dashes in metres, else pixels
    constexpr uint32_t      VECTOR_GROUND               = 1u << 1;  // spread in the ground's plane, else across the screen
    constexpr uint32_t      VECTOR_OVERLAY              = 1u << 2;  // over everything: no depth test, no occlusion culling
    constexpr uint32_t      VECTOR_ICON                 = 1u << 3;  // points read their icon from the albedo texture
    constexpr uint32_t      VECTOR_TEXT                 = 1u << 4;  // labels: glyphs from the font's atlas
    // A blended draw's order in the Transparent pass: VECTOR_ORDER_SCENE + VectorData::drawOrder, the scene's see-through
    // draws at VECTOR_ORDER_SCENE. Must match shaders/lib/vector.slang.
    constexpr int32_t       VECTOR_ORDER_SCENE          = 128;
    // SceneData::viewFlags. Must match shaders/lib/core.slang.
    constexpr uint32_t      VIEW_DEPTH_ONLY             = 1u << 0;  // a shadow map's view: it draws no VECTOR material
    constexpr uint32_t      VIEW_SECTION                = 1u << 1;  // a section's view: it draws the closed meshes that a clip plane crosses
    // InstanceData::flags. Must match shaders/lib/core.slang.
    constexpr uint32_t      INSTANCE_NO_DECALS          = 1u << 0;  // its surfaces take no decal (Entity::receivesDecals)
    constexpr uint32_t      INSTANCE_CLOSED             = 1u << 1;  // its triangles close a volume (MeshGeometry::closed)
    constexpr uint32_t      INSTANCE_HATCH_SHIFT        = 2;        // 0 to 3: the lines that fill its sections (passes/section.slang)
    // Decal::flags. Must match shaders/lib/core.slang.
    constexpr uint32_t      DECAL_NORMAL_XY             = 1u << 0;  // the normal map has x and y only (BC5, EAC RG11): z is rebuilt

    // TerrainData::heightKind. Must match shaders/lib/terrain.slang.
    constexpr uint32_t      TERRAIN_HEIGHTS_UNORM16     = 0;        // a sample is its integer, 0 to 65535
    constexpr uint32_t      TERRAIN_HEIGHTS_FLOAT       = 1;

    // Must match rasm::Vertex (static asserted in scene.cpp) and shaders/lib/core.slang.
    struct VertexFull       { glm::vec3 pos; glm::vec3 normal; glm::vec2 uv[MAX_VERTEX_UV_SETS]; glm::vec4 tangent; };

    // Each shadowed light of a view has up to MAX_SHADOW_CASCADES maps. Must match shaders/lib/core.slang.
    constexpr uint32_t      MAX_SHADOW_MAPS     = MAX_VIEW_SHADOWS * MAX_SHADOW_CASCADES;

    enum class LightType : uint32_t { DIRECTIONAL, POINT, SPOT };

    // A row of the light table, at the light's handle index.
    struct Light
    {
        glm::vec3   position;       // point and spot lights
        float       intensity;
        glm::vec3   color;
        float       range;          // point and spot lights; 0: unbounded, a global light
        glm::vec3   direction;      // directional and spot lights
        LightType   type;
        float       spotScale;      // the cone's falloff: saturate(dot(direction, -l) * spotScale + spotOffset)
        float       spotOffset;
        glm::vec3   positionLow;    // position is the high part: the light is at position + positionLow (splitPosition)
    };

    // A light of the view that has a shadow, and its maps in SceneData::shadowMaps.
    struct ShadowedLight
    {
        uint32_t    light;          // its row in the light table
        uint32_t    firstMap;
        uint32_t    mapCount;       // its cascades, or 1 for a spot or a point light (a cube)
    };

    // A row of the decal table, at the decal's handle index. Must match shaders/lib/core.slang.
    struct Decal
    {
        glm::vec3   centerHigh;     // the box's center is centerHigh + centerLow (splitPosition)
        uint32_t    albedo;         // bindless; INVALID_TEXTURE_INDEX: the tint alone
        glm::vec3   centerLow;
        uint32_t    normal;         // bindless; INVALID_TEXTURE_INDEX: the surface's normal
        glm::vec3   rows[3];        // dot(rows[i], p - center) is in -1..1 inside the box: its axes over their half extents
        uint32_t    orm;            // bindless; INVALID_TEXTURE_INDEX: the surface's occlusion, roughness and metallic
        glm::vec4   tint;           // linear color times the albedo; a: how much of it covers the surface
        float       opacity;
        float       normalStrength;
        float       ormStrength;
        float       angleScale;     // the angle fade: saturate(dot(normal, Z) * angleScale + angleOffset)
        float       angleOffset;
        float       fadeScale;      // the distance fade: saturate(distance * fadeScale + fadeOffset); 0 and 1 without one
        float       fadeOffset;
        uint32_t    flags;          // DECAL_*
    };

    struct ShadowMap
    {
        glm::mat4   matrix;         // render space to clip: a cascade's or a spot's projection * view; a point light's face projection
        uint32_t    texture;        // bindless index of the depth; a point light's is a cube
        float       split;          // a cascade's: the view depth where it ends
    };

    // The camera's reference grid in the view's render space (src/renderer/grid.cpp, shaders/passes/grid.slang). The
    // view origin's place on the plane is split into whole cells, kept modulo period, and the rest, so every level's
    // line positions stay exact however far the origin is from the grid's.
    struct GridData
    {
        glm::vec3        axisX;                     // the plane's X axis in the world, which render space shares
        float            height;                    // the view origin's height above the plane, along normal
        glm::vec3        axisZ;
        float            cellSize;                  // the finest level's cells
        glm::vec3        normal;
        float            subdivisions;
        uint32_t         residueX;                  // floor(the origin's X on the plane / cellSize) modulo period
        uint32_t         residueZ;
        float            fractionX;                 // the rest, in cells: 0 to 1
        float            fractionZ;
        glm::vec2        originCells;               // the origin's X and Z on the plane in cells, rounded: the axes and the extent
        glm::vec2        extent;                    // half sizes in cells; 0: endless
        glm::vec4        minorColor;
        glm::vec4        majorColor;
        glm::vec4        xAxisColor;                // the line along axisX, alpha 0 without axes
        glm::vec4        zAxisColor;
        float            lineWidth;                 // pixels
        float            majorLineWidth;
        float            fadeDistance;              // 0: no fade
        uint32_t         levelCount;                // the levels above the finest; 0: no grid
        uint32_t         period;                    // subdivisions^levelCount
        uint32_t         zero;                      // keeps the size a multiple of 8
    };


    struct DrawInfo
    {
        uint32_t        indexCount;
        uint32_t        instanceCount;
        uint32_t        firstIndex;
        int32_t         vertexOffset;
        uint32_t        firstInstance;
    };

    struct MetallicRoughnessMaterial
    {
        glm::vec4       baseColorFactor;
        uint32_t        baseColorTextureIndex;
        uint32_t        baseColorTextureCoordinate; // TEXCOORD_0 / TEXCOORD_1 ,...
        uint32_t        metallicRoughnessTextureIndex;
        uint32_t        metallicRoughnessTextureCoordinate; // TEXCOORD_0 / TEXCOORD_1 ,...
        float           metallicFactor;
        float           roughnessFactor;
    };

    struct NormalMaterial
    {
        uint32_t        normalTextureIndex;
        uint32_t        normalTextureCoordinate; // TEXCOORD_0 / TEXCOORD_1 ,...
        float           scale;
    };

    struct OcclusionMaterial
    {
        uint32_t        occlusionTextureIndex;
        uint32_t        occlusionTextureCoordinate; // TEXCOORD_0 / TEXCOORD_1 ,...
        float           strength;
    };

    struct EmissiveMaterial
    {
        uint32_t        emissiveTextureIndex;
        uint32_t        emissiveTextureCoordinate; // TEXCOORD_0 / TEXCOORD_1 ,...
        glm::vec3       emissiveFactor;
    };

    // uv' = (dot(matrix.xy, uv), dot(matrix.zw, uv)) + offset
    struct TextureTransform
    {
        glm::vec4       matrix;
        glm::vec2       offset;
    };

    struct Material
    {
        MetallicRoughnessMaterial   pbr;
        NormalMaterial              normal;
        OcclusionMaterial           occlusion;
        EmissiveMaterial            emissive;           // emissiveFactor holds KHR_materials_emissive_strength too
    };

    // A TERRAIN material's heights (rasm::TerrainMaterial); zero for the others.
    struct TerrainData
    {
        uint32_t            heights;                                // bindless index
        uint32_t            heightKind;                             // TERRAIN_HEIGHTS_*
        float               heightScale;
        float               heightOffset;
        float               minHeight;
        float               skirt;
        float               sphereRadius;                           // 0: flat
    };

    // A VECTOR material's style (rasm::VectorMaterial); zero for the others.
    struct VectorData
    {
        glm::vec4           color;                                  // linear, straight alpha
        glm::vec4           outlineColor;
        float               width;                                  // in pixels or metres (VECTOR_METRES)
        float               outlineWidth;
        float               dashLength;
        float               gapLength;
        uint32_t            flags;                                  // VECTOR_*
        int32_t             drawOrder;
        uint32_t            font;                                   // the font atlas's bindless index, INVALID_TEXTURE_INDEX without a font
        float               distanceRange;                          // the atlas's (FontAtlas::distanceRange)
    };

    // A POINTS material's style (rasm::PointMaterial); zero for the others.
    struct PointData
    {
        glm::vec4           color;                                  // linear, straight alpha
        float               size;                                   // diameter in pixels or metres (POINT_METRES)
        uint32_t            flags;                                  // POINT_*
        uint32_t            colormap;                               // bindless index, INVALID_TEXTURE_INDEX without one
        float               rangeMin;                               // the scalars the colormap spans (their logarithms with POINT_LOG)
        float               rangeMax;
        float               density;                                // points drawn per point-size square of the chunk on screen; 0: all
    };

    struct PointChunkHeader
    {
        glm::vec3           boxMin;                                 // a point is boxMin + boxStep * its 16-bit steps
        uint32_t            pointCount;
        glm::vec3           boxStep;
        uint32_t            flags;                                  // POINT_CHUNK_*
        float               scalarMin;                              // a scalar is scalarMin + scalarStep * its 16-bit step
        float               scalarStep;
        uint32_t            colorOffset;                            // words from the header to the colors
        float               spacing;                                // the distance between neighbouring points, in its entity's units
    };

    // A view's point raster buffer starts with it: the raster and clear dispatches' group counts, indirect, and the
    // pixels the compute path's chunks can reach, which the clear and the resolve cover, so a frame with no chunk on
    // the compute path runs no group and draws no pixel. The batches follow, a uint2 each (instance row, first point |
    // count << 16), then a 64-bit word per pixel.
    struct PointRasterHeader
    {
        uint32_t            rasterGroups;                           // a group a batch
        uint32_t            rasterY;
        uint32_t            rasterZ;
        uint32_t            clearGroups;                            // 0 until a chunk takes the compute path
        uint32_t            clearY;
        uint32_t            clearZ;
        uint32_t            rectMinX;                               // inclusive pixels; min past max: none
        uint32_t            rectMinY;
        uint32_t            rectMaxX;
        uint32_t            rectMaxY;
        uint32_t            smallPoints;                            // every chunk of small points, on either path: the points of 2 pixels they make up
        uint32_t            smallMinX;                              // and the pixels they reach
        uint32_t            smallMinY;
        uint32_t            smallMaxX;
        uint32_t            smallMaxY;
        uint32_t            dense;                                  // 1: the slot's last frame had enough of them for all to take the compute path
    };

    struct MaterialData
    {
        Material            material;
        MaterialId          materialId;
        AlphaMode           alphaMode;
        float               alphaCutoff;
        uint32_t            flags;
        TextureTransform    textureTransforms[TEXTURE_TRANSFORMS];  // read only with MATERIAL_TEXTURE_TRANSFORM
        TerrainData         terrain;
        VectorData          vector;
        PointData           points;
    };

    struct InstanceData
    {
        glm::vec4       world[3];                   // the rows of the affine world matrix; w: the translation's high part
        glm::vec3       translationLow;             // the translation is w + translationLow (splitPosition)
        glm::mat3       normalMatrix;
        uint32_t        geometryIndex;
        uint32_t        materialIndex;
        glm::vec4       previousWorld[3];           // the rows the frame before drew, for motion; w: its translation minus this one
        int32_t         animationRow;               // its InstanceTransform in SceneData::animatedTransformsPtr, -1: the matrices above
        int32_t         meshletVisibility;          // its first word in each view's meshlet visibility bits, -1: none; a VECTOR mesh with labels (no meshlets): its first label slot; a point chunk: its PointChunkLod (lib/points.slang)
        uint32_t        flags;                      // INSTANCE_*
    };

    struct InstanceTransform
    {
        glm::vec4       world[3];
        glm::vec3       translationLow;
        glm::mat3       normalMatrix;
        glm::vec4       previousWorld[3];
        glm::vec3       boundsCenter;               // a skinned sub-mesh's sphere around its posed vertices, object space
        float           boundsRadius;               // < 0: the geometry's bounds
        int32_t         skinnedVertex;              // its first vertex in SceneData::skinnedVertsPtr, -1: the geometry pool's
        uint32_t        skinnedMotion;              // 1: SceneData::previousSkinnedVertsPtr holds the frame before's
    };

    struct GlyphChunkHeader
    {
        uint32_t            glyphCount;
        uint32_t            flags;                                  // GLYPH_CHUNK_*
        float               maxScale;                               // the largest scale of a glyph along any axis
        uint32_t            padding;
        glm::vec3           boundsCenter;                           // the sphere around the glyphs' positions
        float               boundsRadius;
    };

    // A view's glyph buffer starts with it: the glyph cull's group count, indirect (a group a batch), the chunks it
    // kept and the glyph draw's command count, which drawIndexedIndirectCount reads.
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

    // A glyph chunk the view's cull kept: its instance row, its first batch (its glyphs' slots and list entries start at
    // firstBatch * GLYPH_BATCH_GLYPHS), its first draw command (one per LOD of its shape) and its visible glyphs per LOD.
    struct GlyphChunkSlot
    {
        uint32_t            row;
        uint32_t            firstBatch;
        uint32_t            firstCommand;
        uint32_t            lodCount;
        uint32_t            counts[MAX_MESH_LODS];
    };

    // Must match rasm::SkinVertex.
    struct SkinVertex
    {
        uint16_t        joints[4];
        uint16_t        weights[4];
    };

    // Must match rasm::MorphDelta.
    struct MorphDelta
    {
        glm::vec3       position;
        uint32_t        normalTangent[3];           // half floats: normal x y, normal z tangent x, tangent y z
    };

    struct AnimationNodeData
    {
        glm::vec4       rest[3];                    // the rows of the local matrix at rest
        glm::vec3       translation;
        int32_t         parent;                     // an earlier node, -1 for a root
        glm::vec4       rotation;                   // quaternion x, y, z, w
        glm::vec3       scale;
        uint32_t        padding;
    };

    struct AnimationSamplerData
    {
        uint32_t        firstTime;                  // in AnimationMeshData::keys
        uint32_t        firstValue;                 // in keys, 4 floats per value
        uint32_t        keyCount;
        uint32_t        interpolation;              // rasm::AnimationInterpolation
    };

    // An animated sub-mesh: a rigid one follows a node, a skinned one (jointCount > 0) is moved by joints. A skinned or
    // morphed one is posed by the Skin pass.
    struct AnimationSubMeshData
    {
        uint32_t        node;                       // the node a rigid one follows
        uint32_t        jointCount;                 // 0: rigid
        uint32_t        firstJoint;                 // in AnimationMeshData::joints
        uint32_t        firstSphere;                // in AnimationMeshData::jointSpheres, jointCount of them
        uint32_t        geometryIndex;
        uint32_t        vertexCount;                // 0: not posed by the Skin pass
        uint32_t        firstSkinnedVertex;         // among the entity's skinned vertices, a multiple of 64
        uint32_t        firstWeight;                // among the entity's morph weights
        uint32_t        firstMorphRadius;           // in AnimationMeshData::morphRadii, one per morph target
    };

    struct AnimationJointData
    {
        glm::vec4       inverseBind[3];             // the rows of the inverse bind matrix
        uint32_t        node;
    };

    struct AnimationMeshData
    {
        uint64_t        nodes;                      // AnimationNodeData[nodeCount]
        uint64_t        samplers;                   // AnimationSamplerData[]
        uint64_t        channels;                   // int32_t per clip: per node the sampler of translation, rotation, scale, then per weight its sampler; -1: rest
        uint64_t        subMeshes;                  // AnimationSubMeshData[subMeshCount], per animated sub-mesh
        uint64_t        keys;                       // float
        uint64_t        joints;                     // AnimationJointData[jointCount]
        uint64_t        jointSpheres;               // glm::vec4: center and radius, object space; radius < 0: the joint moves no vertex
        uint64_t        weights;                    // float[weightCount]: the morph weights at rest
        uint64_t        morphRadii;                 // float per morph target of each sub-mesh: its largest position change
        uint32_t        nodeCount;
        uint32_t        subMeshCount;
        uint32_t        jointCount;
        uint32_t        skinnedVertexCount;         // per entity
        uint32_t        weightCount;                // per entity
        uint32_t        padding;
    };

    // A clip that plays on an animated entity. Times are on the animation clock since its base.
    struct AnimationTrackData
    {
        int32_t         clip;                       // its channel row in AnimationMeshData::channels
        uint32_t        loop;                       // 1: the one clip repeats, 0: it holds its ends
        uint32_t        layer;                      // the tracks come sorted by layer
        float           phase;                      // the clip's time at the clock's base
        float           speed;
        float           duration;
        float           weightFrom;                 // the weight goes from weightFrom at fadeStart to weightTo at fadeEnd
        float           weightTo;
        float           fadeStart;
        float           fadeEnd;
        float           endClock;                   // ONCE: the weight reaches 0 here, fading over endFade
        float           endFade;                    // < 0: no end
    };

    struct AnimationLayerData
    {
        float           weightFrom;
        float           weightTo;
        float           fadeStart;
        float           fadeEnd;
        int32_t         maskNode;                   // -1: every node
        uint32_t        blend;                      // rasm::AnimationBlend
    };

    struct AnimatedEntity
    {
        glm::vec4       entity[3];                  // the rows of the entity's matrix; w: the translation's high part
        glm::vec3       translationLow;
        uint32_t        rowPadding;
        uint64_t        mesh;                       // AnimationMeshData in the animation pool
        float           phase;                      // one track: the clip's time at the clock's base
        float           speed;
        float           duration;
        int32_t         clip;                       // its channel row; -1: the passes skip the row; -2: blendMain poses it
        uint32_t        loop;                       // 1: the one clip repeats, 0: it holds its ends
        uint32_t        firstTransform;             // its first row in AnimationFrame::transforms
        uint32_t        firstNode;                  // its first node in AnimationFrame::pose
        uint32_t        resetSync;                  // the sync whose frame has no motion from the frame before
        uint32_t        firstJoint;                 // its first joint matrix in AnimationFrame::joints
        uint32_t        firstSkinnedVertex;         // its first vertex in AnimationFrame::skinnedVertices
        uint32_t        firstWeight;                // its first weight in AnimationFrame::weights and weightOverrides
        uint32_t        padding;
    };

    // The tracks and layers of an entity that blends, which the Blend pass poses.
    struct AnimationBlendData
    {
        uint32_t        entityRow;                  // in AnimationFrame::entities, UINT32_MAX: a free row
        uint32_t        trackCount;
        int32_t         rootNode;                   // its translation stays at each track's first key (root motion), -1: none
        glm::vec3       rootUp;                     // the axis in its parent's space its turn is left out about, zero: none
        AnimationLayerData  layers[MAX_ANIMATION_LAYERS];
        AnimationTrackData  tracks[MAX_ANIMATION_TRACKS];
    };

    struct AnimationFrame
    {
        uint64_t        entities;                   // AnimatedEntity[entityCount], this slot's table
        uint64_t        transforms;                 // InstanceTransform, this slot's
        uint64_t        previousTransforms;         // the other slot's, written by the frame before
        uint64_t        pose;                       // glm::vec4, 3 per local matrix, then 3 per world matrix of each node
        float           clock;                      // seconds since the clock's base
        uint32_t        sync;
        uint32_t        entityCount;
        uint32_t        previousSync;               // the sync of the last frame that ran the pass
        uint64_t        joints;                     // glm::vec4, 3 rows per joint matrix, this slot's
        uint64_t        vertices;                   // VertexFull: the geometry pool
        uint64_t        skins;                      // SkinVertex: the geometry pool's skin stream
        uint64_t        geometry;                   // GeometryData: the geometry table
        uint64_t        skinnedVertices;            // VertexFull, this slot's: what the Skin pass writes
        uint64_t        weights;                    // float, this slot's: the morph weights the Animate pass writes
        uint64_t        weightOverrides;            // float, this slot's: setMorphWeights's, NaN where the clip's count
        uint64_t        morphs;                     // MorphDelta: the geometry pool's morph stream
        uint64_t        blends;                     // AnimationBlendData[blendCount], this slot's table
        uint32_t        blendCount;
        uint32_t        attachmentCount;
        uint64_t        attachments;                // AnimationAttachmentData[attachmentCount], this slot's table
    };

    // A sub-mesh of an entity attached to a node of an animated one: its transform is the parent entity's matrix, times
    // the node's world matrix, times local.
    struct AnimationAttachmentData
    {
        glm::vec4       local[3];                   // the rows of the child's transform times its sub-mesh's, in the node's space
        uint32_t        parentRow;                  // in AnimationFrame::entities, UINT32_MAX: a free row
        uint32_t        node;                       // the parent's node
        uint32_t        transformRow;               // in AnimationFrame::transforms
        uint32_t        resetSync;                  // the sync whose frame has no motion from the frame before
    };

    struct AnimatePushConstants
    {
        uint64_t        frame;                      // AnimationFrame
        uint32_t        zero;                       // always 0: the shaders' render-space sums keep their order (renderSpace.slang)
        uint32_t        padding;
    };

    // The particles (src/renderer/particles.cpp). Each must match its struct in shaders/lib/particleTypes.slang.
    constexpr uint32_t      PARTICLE_LISTS              = 3;        // a view's entries by rasm::ParticleBlend: ADDITIVE, WEIGHTED, SORTED
    constexpr uint32_t      PARTICLE_BURST_EVENTS       = 4;        // burst firings one step spawns at their own times; more join the last
    // ParticleEmitterData::flags. Must match shaders/lib/particleTypes.slang.
    constexpr uint32_t      PARTICLE_SHAPE_MASK         = 0xFu;     // rasm::ParticleShape
    constexpr uint32_t      PARTICLE_BLEND_SHIFT        = 4;        // rasm::ParticleBlend, 2 bits
    constexpr uint32_t      PARTICLE_COLLISION_SHIFT    = 6;        // rasm::ParticleCollision, 2 bits
    constexpr uint32_t      PARTICLE_RANDOM_ROTATION    = 1u << 8;
    constexpr uint32_t      PARTICLE_SCENE_SHIFT        = 16;       // the emitter's scene index, 8 bits

    // A slot of the pool: a particle, in its emitter's ring.
    struct ParticleData
    {
        glm::vec3       position;                   // from its emitter's anchor
        uint32_t        index;                      // its spawn index: with the emitter's seed, the seed of its random numbers
        glm::vec3       velocity;                   // m/s, world
        float           age;                        // seconds; dead at its lifetime or past it
    };

    // The particles of a group of PARTICLE_GROUP_SIZE slots, from the emitter's anchor; min > max: none alive.
    struct ParticleBounds
    {
        glm::vec3       min;
        glm::vec3       max;
    };

    // A triangle of a MESH emitter, in the emitter's space, with its column of the area alias table (Vose).
    struct ParticleTriangle
    {
        glm::vec3       corners[3];
        float           probability;                // keep this triangle below it, else take alias
        uint32_t        alias;
        uint32_t        padding;
    };

    // What an emitter keeps until updateParticleEmitter: its ring, its rules and its curves.
    struct ParticleEmitterData
    {
        uint32_t        first;                      // its ring's first slot in the pool
        uint32_t        capacity;                   // a whole number of groups
        uint32_t        seed;
        uint32_t        flags;                      // PARTICLE_*
        glm::vec3       shapeSize;
        float           coneAngle;
        glm::vec2       speed;                      // min, max
        glm::vec2       lifetime;
        glm::vec2       size;
        glm::vec2       spin;
        glm::vec3       gravity;
        float           drag;
        float           noiseStrength;
        float           noiseScale;
        float           noiseSpeed;
        float           bounce;
        float           inheritVelocity;
        float           stretch;
        float           softness;
        float           intensity;
        uint32_t        texture;                    // bindless, INVALID_TEXTURE_INDEX: a soft round dot
        uint32_t        flipbook;                   // columns | rows << 8 | frames << 16
        float           flipbookFps;                // 0: over life
        uint32_t        triangleCount;
        uint64_t        triangles;                  // ParticleTriangle[triangleCount] of a MESH emitter
        glm::vec4       colors[PARTICLE_CURVE_SAMPLES];
        float           sizes[PARTICLE_CURVE_SAMPLES];
    };

    // An emitter's step, written every frame: where it was and is, what it spawns and what it collides with.
    struct ParticleEmitterFrame
    {
        glm::vec3       anchorHigh;                 // the world point the positions are from (splitPosition)
        glm::vec3       anchorLow;
        glm::vec3       shift;                      // added to every live position this step: the anchor moved
        glm::vec3       previousPosition;           // the emitter at the step's start, from the anchor
        glm::vec3       position;                   // and at its end
        glm::vec4       previousOrientation;        // quaternion x, y, z, w
        glm::vec4       orientation;
        glm::vec3       scale;
        glm::vec3       velocity;                   // the emitter's, m/s, times inheritVelocity
        uint32_t        spawnFirst;                 // the step's first spawn index
        uint32_t        spawnSlot;                  // its slot in the ring
        uint32_t        written;                    // slots spawned into since the start, at most the capacity
        uint32_t        rateCount;                  // spawned by the rate, the first ones
        float           rateAge;                    // the first one's age at the step's end
        float           rateSpacing;                // seconds between two
        float           dt;                         // the step
        float           time;                       // the emitter's clock at the step's end
        uint32_t        burstCounts[PARTICLE_BURST_EVENTS];
        float           burstAges[PARTICLE_BURST_EVENTS];
        glm::mat4       depthViewProjection;        // the collision view's, in its render space; depth: what it saw
        glm::mat4       depthInverse;
        glm::vec4       depthViewRow;               // -dot(row, p): a render-space point's view depth
        glm::vec3       depthAnchor;                // the anchor in that view's render space
        uint32_t        depthWidth;
        uint32_t        depthHeight;
        uint64_t        depth;                      // its linear depth, a float per pixel; 0: no collision
    };

    struct ParticleGroup
    {
        uint32_t        emitter;                    // its row
        uint32_t        first;                      // its first slot in the pool
    };

    // A frame slot's particles: the tables, the pool the step reads and the one it writes.
    struct ParticleFrame
    {
        uint64_t        emitters;                   // ParticleEmitterData, this slot's table
        uint64_t        emitterFrames;              // ParticleEmitterFrame by emitter row
        uint64_t        groups;                     // ParticleGroup[groupCount]
        uint64_t        particles;                  // this slot's pool
        uint64_t        previousParticles;          // what the step before left: the other slot's, or this one's after a step that could not run
        uint64_t        bounds;                     // ParticleBounds per group, this slot's
        uint32_t        groupCount;
        uint32_t        zero;                       // always 0 (renderSpace.slang)
    };

    // The draws of a view's particles, at the start of its particle buffer: an instanced quad per list. The shaders see
    // ParticleView::draws as a DrawInfo pointer (lavapipe loses a store into an array field through a pointer).
    struct ParticleDraws
    {
        DrawInfo        draws[PARTICLE_LISTS];
        uint32_t        padding;
    };

    // What a view's particle kernels and draws read; the simulation's has no scene.
    struct ParticleView
    {
        uint64_t        scene;                      // SceneData
        uint64_t        frame;                      // ParticleFrame
        uint64_t        draws;                      // ParticleDraws, DrawInfo[PARTICLE_LISTS] to the shaders
        uint64_t        groupCounts;                // per group: its live particles in view
        uint64_t        groupPlaces;                // per group: its first entry in its list
        uint64_t        entries;                    // group << 8 | thread, list after list
        uint64_t        sortKeys;                   // uint2 per entry of the SORTED list
        uint64_t        depth;                      // this view's linear depth, a float per pixel; 0: hard particles
        uint32_t        listFirst[PARTICLE_LISTS];
        uint32_t        sortCapacity;               // a power of two, at least BLEND_SORT_BLOCK; 0: nothing to sort
        uint32_t        depthWidth;
        uint32_t        depthHeight;
        uint32_t        groupCount;
        uint32_t        sceneIndex;                 // the scene whose emitters it draws
    };

    struct ParticlePushConstants
    {
        uint64_t        view;                       // ParticleView
        uint32_t        argument;
        uint32_t        zero;                       // always 0
    };

    struct GeometryLod
    {
        uint32_t        firstIndex;
        uint32_t        indexCount;
        float           error;
        uint32_t        firstMeshlet;               // in the meshlet pool
        uint32_t        meshletCount;               // 0: the LOD is culled and drawn whole
    };

    // A meshlet in the geometry pool's meshlet stream: a range of its LOD's indices and its bounds, in object space.
    struct GeometryMeshlet
    {
        glm::vec3       center;
        float           radius;
        glm::vec3       coneAxis;                   // every triangle faces away when the camera is inside the cone behind it
        float           coneCutoff;
        uint32_t        firstIndex;                 // in the index pool
        uint32_t        indexCount;
        uint32_t        firstData;                  // in the meshlet data pool: vertexCount vertices, then a word per triangle
        uint32_t        vertexCount;
    };

    struct GeometryData
    {
        int32_t         vertexOffset;
        glm::vec3       boundsCenter;
        float           boundsRadius;
        uint32_t        lodCount;
        GeometryLod     lods[MAX_MESH_LODS];
        int32_t         colorOffset;        // the sub-mesh's first vertex color in the color pool, -1 without colors
        int32_t         skinOffset;         // the sub-mesh's first SkinVertex in the skin stream, -1 when not skinned
        int32_t         morphOffset;        // the sub-mesh's first MorphDelta in the morph stream, -1 without morph targets
        uint32_t        morphTargetCount;
    };

    // The grid of cells around a camera that holds the shadows in the environment's light, as one frame fills and reads it
    // (shaders/lib/environmentShadow.slang). Must match core.slang.
    struct EnvironmentGrid
    {
        glm::vec4        mapX;                      // render space to the map's texel: dot(mapX, vec4(p, 1))
        glm::vec4        mapY;
        glm::vec4        mapDepth;                  // and to its depth, reversed-Z
        glm::vec3        corner;                    // render space: the grid's corner with the smallest coordinates
        float            cellSize;                  // world units
        glm::ivec3       firstCell;                 // the world cell at the corner
        uint32_t         map;                       // bindless: the scene's depth from this frame's direction
        glm::ivec3       previousFirstCell;         // the corner's in the last frame that filled the grid
        uint32_t         direction;                 // this frame's, an index into directions
        uint64_t         answers;                   // per cell, a uvec4: a bit per direction that is open (xy) and that was asked (zw)
        uint64_t         cells;                     // per cell, a uint32_t: its openness (packOpenness)
        uint64_t         directions;                // vec4s, to the surroundings, in the world
        float            strength;                  // 0 to 1: the share of the shadows that counts
        uint32_t         padding;
    };

    struct SceneData
    {
        glm::mat4        projection;
        glm::mat4        view;
        glm::vec3        originHigh;                // the view's origin in the world, its camera: render space = world - origin
        uint32_t         shadowedLightCount;
        uint64_t         vertsPtr;
        uint64_t         drawInfoPtr;
        uint64_t         instancesPtr;
        uint64_t         materialsPtr;
        uint64_t         geometryPtr;
        uint64_t         allDrawsPtr;
        uint64_t         drawCountsPtr;
        uint64_t         cullSlotsPtr;
        uint64_t         groupCountsPtr;
        uint64_t         cullStatsPtr;
        uint64_t         visibilityPtr;
        uint64_t         hizPtr;
        uint64_t         colorsPtr;
        uint64_t         sortKeysPtr;
        uint64_t         sortDrawsPtr;
        uint64_t         lightsPtr;                 // the light table
        uint64_t         sceneLightsPtr;            // the scene's light rows: the global lights, then the local ones
        uint64_t         clustersPtr;               // the view's light clusters; 0: every pixel shades every local light
        glm::vec4        frustumPlanes[6];
        uint32_t         drawCount;
        uint32_t         runCount;
        uint32_t         runFirst[MAX_DRAW_RUNS];
        uint32_t         blendRun;                  // the run drawn by the Transparent pass, MAX_DRAW_RUNS without one
        uint32_t         pointRun;                  // the run of point cloud chunks, MAX_DRAW_RUNS without one
        uint32_t         sortCapacity;
        uint32_t         hizLevelCount;
        uint32_t         depthTexture;
        uint32_t         viewportWidth;
        uint32_t         viewportHeight;
        float            lodErrorPixels;
        int32_t          forcedLod;
        ShadowMap        shadowMaps[MAX_SHADOW_MAPS];
        float            lodPixelsPerUnit;
        glm::vec4        lodDepthPlane;
        uint32_t         environmentSpecular;       // bindless cube; INVALID_TEXTURE_INDEX: no environment, a constant ambient
        uint32_t         environmentSpecularMips;
        uint32_t         environmentIrradiance;     // bindless cube
        uint32_t         environmentSky;            // bindless cube drawn behind the scene; INVALID_TEXTURE_INDEX: no sky
        uint32_t         brdfLut;                   // bindless 2D
        float            environmentIntensity;
        glm::vec2        environmentRotation;       // cos and sin of the environment's turn around +Y
        ShadowedLight    shadowedLights[MAX_VIEW_SHADOWS];
        uint32_t         globalLightCount;          // directional lights and lights without a range, at every pixel
        uint32_t         localLightCount;           // lights with a range, sorted into clusters
        float            nearZ;                     // the camera's near plane, where the clusters start
        uint32_t         depthSamples;              // samples per pixel of depthTexture; the Hi-Z build reads each one
        glm::mat4        previousViewProjection;    // the frame before's, without jitter, for motion
        glm::vec2        jitter;                    // NDC offset added to clip x and y (times w): TAA's sub-pixel jitter
        float            textureLodBias;            // added to the material textures' mip level: -1 while jittered, sharper
        uint32_t         debugView;                 // rasm::DebugView: what a RASM_DEBUG_VIEW pipeline shows; also keeps animatedTransformsPtr 8-byte aligned
        uint64_t         animatedTransformsPtr;     // this slot's InstanceTransform rows, written by the Animate pass
        uint64_t         skinnedVertsPtr;           // this slot's skinned vertices, written by the Skin pass
        uint64_t         previousSkinnedVertsPtr;   // the other slot's, the frame before's
        uint64_t         meshletsPtr;               // GeometryMeshlet: the geometry pool's meshlet stream
        uint64_t         meshletDrawsPtr;           // DrawInfo: the view's visible meshlet draws, each run's at runMeshletFirst; 0: no meshlets
        uint64_t         meshletChunksPtr;          // uint4 per chunk of up to 64 meshlets of a draw: draw, lod and flags, first meshlet, count
        uint64_t         chunkMasksPtr;             // uint2 per chunk: its visible meshlets
        uint64_t         chunkSumsPtr;              // uint per 64 chunks: their visible meshlets
        uint64_t         meshletArgsPtr;            // uint4 per run: the meshlet dispatches' group counts, then the run's chunk count
        uint64_t         meshletDrawCountsPtr;      // uint per run: its visible meshlet draws
        uint64_t         groupMeshletsPtr;          // uint2 per cull group: its chunks and its meshlets
        uint64_t         meshletVisibilityPtr;      // the view's bits: 1 where a meshlet passed its last occlusion test
        glm::vec4        cullViewPoint;             // meshlet cone test: the camera's position (w = 1), or an orthographic view's direction (w = 0)
        uint32_t         runChunkFirst[MAX_DRAW_RUNS];
        uint32_t         runMeshletFirst[MAX_DRAW_RUNS];
        uint32_t         runMeshletBudget[MAX_DRAW_RUNS];
        uint32_t         meshletRuns;               // a bit per run whose big draws are drawn by meshlets
        uint32_t         coneRuns;                  // a bit per run culled by face, where the cone test holds
        uint32_t         viewFlags;                 // VIEW_*
        uint32_t         hiddenStats;               // the word at cullStatsPtr of the view's hidden draws (COUNTER_HIDDEN); 0: they are not counted
        uint64_t         meshletDataPtr;            // the meshlets' vertices and triangles, for the mesh shaders; 0 without them
        glm::vec3        originLow;                 // the origin is originHigh + originLow (splitPosition)
        uint32_t         zero;                      // always 0: the shaders' render-space sums keep their order (renderSpace.slang)
        glm::vec4        environmentOrientation;    // quaternion (x, y, z, w): SceneEnvironment::orientation
        uint64_t         labelsPtr;                 // a shaded view's label slots' alpha (placeViewLabels); 0: every label shown
        GridData         grid;                      // the camera's grid, levelCount 0 without one
        uint64_t         labelProbesPtr;            // vec4 per label slot: its anchor's pixel, the depth it must be in front of, its test (LABEL_PROBE_*)
        uint64_t         labelFadesPtr;             // the view's label slots' fade by depth, kept across frames (Label Depth pass)
        float            labelFadeStep;             // the fade's change this frame
        uint32_t         labelSlotCount;            // slots the Label Depth pass tests: 0 to this
        uint64_t         pointsPtr;                 // the point pool, in 8 B units (GeometryData::vertexOffset of a chunk)
        uint64_t         pointRasterPtr;            // PointRasterHeader of the view's point raster buffer; 0: every point by triangles
        uint64_t         pointBatchesPtr;           // uint2 per batch, POINT_BATCH_POINTS points of a chunk each
        uint64_t         pointPixelsPtr;            // a 64-bit word per pixel: depth << 32 | instance row << 16 | point
        uint32_t         pointBatchCapacity;        // batches the buffer holds
        uint32_t         decalCount;                // rows at sceneDecalsPtr; 0: no pixel looks for a decal
        uint64_t         glyphCullPtr;              // GlyphCullHeader of the view's glyph buffer; 0: no glyph is drawn
        uint64_t         glyphChunksPtr;            // GlyphChunkSlot per glyph chunk the cull kept
        uint64_t         glyphBatchesPtr;           // per batch: chunk slot << 8 | its batch in the chunk
        uint64_t         glyphCommandsPtr;          // DrawInfo per kept chunk and LOD of its shape: the glyph draw's commands
        uint64_t         glyphSlotsPtr;             // per glyph of a kept chunk: its place among its chunk's visible glyphs of its LOD | lod << 24, or GLYPH_CULLED
        uint64_t         glyphListPtr;              // the visible glyphs, chunk slot << 16 | glyph, each chunk's by LOD
        uint32_t         glyphChunkCapacity;
        uint32_t         glyphBatchCapacity;
        uint32_t         weightedRun;               // the run of BlendMethod::WEIGHTED draws, MAX_DRAW_RUNS without one (or in a depth-only view)
        uint32_t         additiveRun;               // the run of BlendMethod::ADDITIVE draws, MAX_DRAW_RUNS without one
        uint64_t         weightedRangePtr;          // two words the cull writes: the nearest and farthest view depth of the weighted draws (getDepthBits); 0: none
        glm::vec2        weightedDepths;            // the view depths the weights span (near, far); far <= near: this frame's words at weightedRangePtr
        uint32_t         weightedAccum;             // bindless: the weighted sums (color times weight, alpha times weight)
        uint32_t         weightedCoverage;          // bindless: the coverage, 1 - the product of (1 - alpha), in r; with motion in a, after the motion sums
        uint32_t         weightedSamples;           // samples per pixel of the two
        float            pixelScale;                // output pixels per pixel of a size given in pixels (widths, text, points, the grid's lines) and of the LOD error: 1, or an export's ExportDesc::pixelScale
        uint64_t         decalsPtr;                 // the decal table
        uint64_t         sceneDecalsPtr;            // the scene's decal rows, the topmost first
        uint64_t         decalClustersPtr;          // the view's decal clusters (lightClusters.slang); 0: every pixel tests every decal
        uint64_t         positionsPtr;              // the geometry pool's positions alone, one per vertex of vertsPtr: what a depth-only draw reads
        uint64_t         drawSlotsPtr;              // tier B (no draw count): per draw of the list, its draw slot (cull.slang); 0 elsewhere
        uint64_t         slotRangesPtr;             // tier B: per draw slot: its first draw, draw count, first record and record count
        uint64_t         slotRecordsPtr;            // tier B: the view's indirect records, each draw slot's from its first record
        uint64_t         slotCountsPtr;             // tier B: per draw slot, MAX_MESH_LODS visible counts (the atomic pool), 0 between culls
        uint32_t         slotCount;                 // tier B: draw slots at slotRangesPtr
        uint32_t         clipPlaneCount;            // planes in clipPlanes: the camera's, or a cascade's around its casters; 0: nothing is cut
        uint32_t         pickRect[2];               // a pick's own copy only: what getPickPosition (pick.slang) stretches over the viewport, in the view's pixels, x | y << 16 and width | height << 16
        glm::vec4        clipPlanes[MAX_CLIP_PLANES]; // render space, kept where dot(xyz, p) + w >= 0 (lib/clipPlanes.slang)
        uint32_t         occlusionTexture;          // bindless: the view's ambient occlusion at half its size (lib/ambientOcclusion.slang); INVALID_TEXTURE_INDEX: none
        float            occlusionRadius;           // how far a surface looks for what hides the light, in world units
        float            occlusionStrength;         // 0 to 1: the share of the occlusion that counts
        float            occlusionPixelsPerUnit;    // pixels of the half-size image per world unit, at clip w 1
        uint32_t         occlusionDepthTexture;     // bindless: the depth it is found from, read by the occlusion passes alone
        uint32_t         skyView;                   // bindless: an atmosphere's table of the sky, drawn instead of environmentSky (lib/atmosphere.slang); INVALID_TEXTURE_INDEX: none
        float            skyHorizonAngle;           // radians from straight up to the horizon
        uint32_t         skyPadding;
        glm::vec3        sunDirection;              // to the sun, in the environment's frame
        glm::vec3        sunDiskColor;              // the sun's disk in the sky; 0: not drawn
        uint32_t         skyPadding2[2];
        glm::vec3        fogColor;                  // its own, or what the environment's light is multiplied by (fogFromSky)
        float            fogDensity;                // per meter at the base height (lib/fog.slang); read by the RASM_FOG variants alone
        glm::vec3        fogUp;                     // render space: the direction it thins out in
        float            fogFalloff;                // 1 / the meters after which it is e times thinner; 0: the same at every height
        float            fogHeight;                 // the camera's height over the base height
        float            fogSky;                    // 0 to 1: how much of it is drawn in front of the sky
        uint32_t         fogFromSky;
        glm::vec3        fogSunDirection;           // render space: to the sun, the scene's brightest directional light
        glm::vec3        fogSunLight;               // what the fog sends on of its light to every side (lib/fog.slang); 0 without fogFromSky
        float            shadowLightSizes[MAX_VIEW_SHADOWS]; // per shadowed light: 0, or its width one unit away (directional), or its diameter
        uint32_t         sectionTexture;            // bindless: what the Section pass counted (passes/section.slang), read by the Section Fill pass alone
        uint64_t         environmentGridPtr;        // the shadows in the environment's light (EnvironmentGrid, src/renderer/environmentShadow.cpp); 0: none
    };

    struct PushConstants
    {
        uint64_t         scene;
        uint32_t         firstDraw;
        uint32_t         argument;
    };

    // The environment bake's push constants (shaders/passes/environment.slang). source is a bindless texture or a
    // storage slot, target a storage slot, size the target mip's width.
    struct EnvironmentPushConstants
    {
        uint32_t         source;
        uint32_t         target;
        float            roughness;
        uint32_t         size;
    };

    // The sky bake's (shaders/passes/skyAtmosphere.slang): what it makes the sky from, a storage slot and the cube's width.
    struct SkyParams
    {
        glm::vec3        sunDirection;
        float            sunIntensity;
        glm::vec3        groundColor;
        float            height;                    // km
        float            haze;
        uint32_t         transmittance;
        uint32_t         scattering;
        uint32_t         skyView;
    };

    struct SkyPushConstants
    {
        uint64_t         params;
        uint32_t         target;
        uint32_t         size;
    };

    // The UI pass's push constants (shaders/passes/ui.slang): the draw's first ImDrawVert, its texture's bindless index
    // and the display's size in points, width | height << 16.
    struct UiPushConstants
    {
        uint64_t         vertices;
        uint32_t         texture;
        uint32_t         displaySize;
    };

    // The tone-map pass's own push constants (shaders/passes/toneMap.slang). bloom is INVALID_TEXTURE_INDEX without one.
    struct ToneMapPushConstants
    {
        uint32_t         source;
        float            exposure;
        uint32_t         bloom;
        float            bloomStrength;
    };

    // The MSAA resolve's push constants (shaders/passes/msaaResolve.slang): source is the multisampled color's bindless
    // index, target the resolved color's storage slot.
    struct ResolvePushConstants
    {
        uint32_t         source;
        uint32_t         target;
        uint32_t         samples;
        float            exposure;
    };

    // The TAA pass's push constants (shaders/passes/taa.slang). The textures it loads texels from go as their 16-bit
    // slots, two per word; depthAndTarget also holds the history target's storage slot in bits 16 to 25, the history's
    // reset in bit 26 and "the view has no sky" in bit 27. The history it samples goes as its whole bindless index, whose
    // high bits name its sampler on D3D12.
    struct TaaPushConstants
    {
        uint32_t         colorAndMotion;
        uint32_t         depthAndTarget;
        uint32_t         history;
        float            exposure;
    };

    // Auto exposure's push constants (shaders/passes/autoExposure.slang).
    struct MeterPushConstants
    {
        uint64_t         tiles;
        uint32_t         source;
        uint32_t         padding;
    };

    // The bloom passes' push constants (shaders/passes/bloom.slang). source and base are bindless textures, target a
    // storage slot; an up pass writes (base + tent(source)) * scale, without source (INVALID_TEXTURE_INDEX) base * scale.
    struct BloomPushConstants
    {
        uint32_t         source;
        uint32_t         target;
        uint32_t         base;
        float            scale;
    };

    // The Inspect pass's modes and flags (shaders/passes/inspect.slang).
    constexpr uint32_t   INSPECT_MODE_COLOR         = 0;
    constexpr uint32_t   INSPECT_MODE_MOTION        = 1;
    constexpr uint32_t   INSPECT_MODE_DEPTH         = 2;
    constexpr uint32_t   INSPECT_MODE_HIZ           = 3;
    constexpr uint32_t   INSPECT_MODE_CLUSTERS      = 4;
    constexpr uint32_t   INSPECT_FLAG_MULTISAMPLED  = 1u << 0;
    constexpr uint32_t   INSPECT_FLAG_CUBE          = 1u << 1;

    // The Inspect pass's parameters, in a host-visible buffer per frame slot: what to read, and how to show it in the
    // capture target's top-left width x height texels.
    struct InspectParams
    {
        uint64_t         scene;             // the view's SceneData for DEPTH, HIZ and CLUSTERS, 0 otherwise
        uint32_t         mode;              // INSPECT_MODE_*
        uint32_t         source;            // bindless index of the texture; a buffer is reached through scene
        uint32_t         target;            // storage slot of the capture target
        uint32_t         flags;             // INSPECT_FLAG_*
        uint32_t         channel;           // 0 all, 1 to 4 one as gray
        uint32_t         face;
        uint32_t         level;             // HIZ: the level; CLUSTERS: the slice, or rasm::INSPECT_TILES
        uint32_t         sample;            // rasm::INSPECT_ALL_SAMPLES: their average
        uint32_t         sourceWidth;       // of the level, in texels
        uint32_t         sourceHeight;
        uint32_t         width;
        uint32_t         height;
        float            exposure;
        float            depthRange;
    };

    struct InspectPushConstants
    {
        uint64_t         params;
        uint32_t         padding[2];
    };

    // The Export pass's flags and output encodings (shaders/passes/export.slang, src/renderer/export.cpp).
    constexpr uint32_t   EXPORT_FLAG_FIRST          = 1u << 0;  // the tile's first sample: the sum starts at it
    constexpr uint32_t   EXPORT_FLAG_LAST           = 1u << 1;  // its last: the sum is written to the output
    constexpr uint32_t   EXPORT_FLAG_TONE_MAP       = 1u << 2;  // AgX; without it the scene's linear HDR color
    constexpr uint32_t   EXPORT_FLAG_TRANSPARENT    = 1u << 3;  // the color's alpha is the coverage; else it is 1
    constexpr uint32_t   EXPORT_OUTPUT_SRGB8        = 0;        // 4 B a pixel: RGBA8, sRGB, straight alpha
    constexpr uint32_t   EXPORT_OUTPUT_SRGB16       = 1;        // 8 B: RGBA16, sRGB, straight alpha
    constexpr uint32_t   EXPORT_OUTPUT_HALF         = 2;        // 8 B: RGBA half, linear, premultiplied
    constexpr uint32_t   EXPORT_OUTPUT_FLOAT        = 3;        // 16 B: RGBA float, linear, premultiplied

    // The Export pass's parameters, in a host-visible buffer per frame slot: one sample of a tile of an export, added
    // to the tile's sum, and on its last sample the sum, encoded, into the output buffer the CPU reads.
    struct ExportParams
    {
        uint64_t         accumPtr;          // float4 per kept pixel, rows of width: the sum of the samples so far times weight
        uint64_t         outputPtr;         // the tile's pixels in the EXPORT_OUTPUT_* encoding, rows of width, tightly packed
        uint32_t         source;            // bindless: the view's resolved HDR color
        uint32_t         bloom;             // bindless: its bloom, INVALID_TEXTURE_INDEX without one
        float            exposure;
        float            bloomStrength;
        uint32_t         offsetX;           // the kept rect's corner in the source
        uint32_t         offsetY;
        uint32_t         width;             // the kept rect's size
        uint32_t         height;
        float            weight;            // 1 / the tile's samples
        uint32_t         flags;             // EXPORT_FLAG_*
        uint32_t         output;            // EXPORT_OUTPUT_*
        uint32_t         padding;
    };

    struct ExportPushConstants
    {
        uint64_t         params;
        uint32_t         padding[2];
    };

    // These structs are read by shaders/passes/rasm.slang through buffer-device-address pointers,
    // compiled with GLSL scalar layout. Any drift here silently corrupts the GPU reads (a wrong
    // vertsPtr/instancesPtr turns into a device lost on the first draw).
    static_assert(sizeof(Light) == 68, "Light must match the shader's scalar layout");
    static_assert(offsetof(Light, type) == 44, "Light must match the shader's scalar layout");
    static_assert(offsetof(Light, spotOffset) == 52, "Light must match the shader's scalar layout");
    static_assert(offsetof(Light, positionLow) == 56, "Light must match the shader's scalar layout");
    static_assert(sizeof(ShadowedLight) == 12, "ShadowedLight must match the shader's scalar layout");
    static_assert(sizeof(ShadowMap) == 72, "ShadowMap must match the shader's scalar layout");
    static_assert(offsetof(ShadowMap, texture) == 64, "ShadowMap must match the shader's scalar layout");
    static_assert(offsetof(ShadowMap, split) == 68, "ShadowMap must match the shader's scalar layout");
    static_assert(sizeof(VertexFull) == 64, "VertexFull must match the shader's scalar layout");
    static_assert(offsetof(VertexFull, tangent) == 48, "VertexFull must match the shader's scalar layout");
    static_assert(sizeof(MetallicRoughnessMaterial) == 40, "MetallicRoughnessMaterial must match the shader's scalar layout");
    static_assert(sizeof(TextureTransform) == 24, "TextureTransform must match the shader's scalar layout");
    static_assert(sizeof(Material) == 84, "Material must match the shader's scalar layout");
    static_assert(sizeof(TerrainData) == 28, "TerrainData must match the shader's scalar layout");
    static_assert(sizeof(VectorData) == 64, "VectorData must match the shader's scalar layout");
    static_assert(sizeof(PointData) == 40, "PointData must match the shader's scalar layout");
    static_assert(sizeof(PointChunkHeader) == POINT_CHUNK_HEADER_WORDS * sizeof(uint32_t), "PointChunkHeader must match shaders/lib/points.slang");
    // loadPointChunk (shaders/lib/points.slang) reads the header as words: these are its offsets.
    static_assert(offsetof(PointChunkHeader, pointCount) == 12, "PointChunkHeader must match loadPointChunk");
    static_assert(offsetof(PointChunkHeader, boxStep) == 16, "PointChunkHeader must match loadPointChunk");
    static_assert(offsetof(PointChunkHeader, flags) == 28, "PointChunkHeader must match loadPointChunk");
    static_assert(offsetof(PointChunkHeader, scalarMin) == 32, "PointChunkHeader must match loadPointChunk");
    static_assert(offsetof(PointChunkHeader, scalarStep) == 36, "PointChunkHeader must match loadPointChunk");
    static_assert(offsetof(PointChunkHeader, colorOffset) == 40, "PointChunkHeader must match loadPointChunk");
    static_assert(offsetof(PointChunkHeader, spacing) == 44, "PointChunkHeader must match loadPointChunk");
    static_assert(offsetof(MaterialData, points) == 312, "MaterialData must match the shader's scalar layout");
    static_assert(sizeof(MaterialData) == 352, "MaterialData must match the shader's scalar layout");
    static_assert(offsetof(MaterialData, vector) == 248, "MaterialData must match the shader's scalar layout");
    static_assert(offsetof(MaterialData, terrain) == 220, "MaterialData must match the shader's scalar layout");
    static_assert(offsetof(MaterialData, materialId) == 84, "MaterialData must match the shader's scalar layout");
    static_assert(offsetof(MaterialData, alphaMode) == 88, "MaterialData must match the shader's scalar layout");
    static_assert(offsetof(MaterialData, flags) == 96, "MaterialData must match the shader's scalar layout");
    static_assert(offsetof(MaterialData, textureTransforms) == 100, "MaterialData must match the shader's scalar layout");
    static_assert(offsetof(InstanceData, translationLow) == 48, "InstanceData must match the shader's scalar layout");
    static_assert(offsetof(InstanceData, normalMatrix) == 60, "InstanceData must match the shader's scalar layout");
    static_assert(offsetof(InstanceData, geometryIndex) == 96, "InstanceData must match the shader's scalar layout");
    static_assert(offsetof(InstanceData, materialIndex) == 100, "InstanceData must match the shader's scalar layout");
    static_assert(sizeof(GeometryLod) == 20, "GeometryLod must match the shader's scalar layout");
    static_assert(offsetof(GeometryLod, error) == 8, "GeometryLod must match the shader's scalar layout");
    static_assert(offsetof(GeometryLod, meshletCount) == 16, "GeometryLod must match the shader's scalar layout");
    static_assert(sizeof(GeometryMeshlet) == 48, "GeometryMeshlet must match the shader's scalar layout");
    static_assert(offsetof(GeometryMeshlet, vertexCount) == 44, "GeometryMeshlet must match the shader's scalar layout");
    static_assert(offsetof(GeometryMeshlet, coneCutoff) == 28, "GeometryMeshlet must match the shader's scalar layout");
    static_assert(offsetof(GeometryMeshlet, indexCount) == 36, "GeometryMeshlet must match the shader's scalar layout");
    static_assert(sizeof(GeometryData) == 40 + 20 * MAX_MESH_LODS, "GeometryData must match the shader's scalar layout");
    static_assert(offsetof(GeometryData, morphOffset) == 32 + 20 * MAX_MESH_LODS, "GeometryData must match the shader's scalar layout");
    static_assert(sizeof(MorphDelta) == 24, "MorphDelta must match the shader's scalar layout");
    static_assert(offsetof(GeometryData, skinOffset) == 28 + 20 * MAX_MESH_LODS, "GeometryData must match the shader's scalar layout");
    static_assert(offsetof(GeometryData, colorOffset) == 24 + 20 * MAX_MESH_LODS, "GeometryData must match the shader's scalar layout");
    static_assert(offsetof(GeometryData, boundsCenter) == 4, "GeometryData must match the shader's scalar layout");
    static_assert(offsetof(GeometryData, boundsRadius) == 16, "GeometryData must match the shader's scalar layout");
    static_assert(offsetof(GeometryData, lodCount) == 20, "GeometryData must match the shader's scalar layout");
    static_assert(offsetof(GeometryData, lods) == 24, "GeometryData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, environmentOrientation) == 2088, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, labelsPtr) == 2104, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, grid) == 2112, "SceneData must match the shader's scalar layout");
    static_assert(sizeof(GridData) == 168, "GridData must match the shader's scalar layout");
    static_assert(offsetof(GridData, residueX) == 48, "GridData must match the shader's scalar layout");
    static_assert(offsetof(GridData, minorColor) == 80, "GridData must match the shader's scalar layout");
    static_assert(offsetof(GridData, lineWidth) == 144, "GridData must match the shader's scalar layout");
    static_assert(offsetof(GridData, zero) == 164, "GridData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, labelProbesPtr) == 2280, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, labelSlotCount) == 2300, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, pointRun) == 436, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, hiddenStats) == 2060, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, pointsPtr) == 2304, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, pointRasterPtr) == 2312, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, pointPixelsPtr) == 2328, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, pointBatchCapacity) == 2336, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, glyphCullPtr) == 2344, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, glyphListPtr) == 2384, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, glyphBatchCapacity) == 2396, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, weightedRun) == 2400, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, weightedRangePtr) == 2408, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, weightedDepths) == 2416, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, weightedSamples) == 2432, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, decalsPtr) == 2440, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, positionsPtr) == 2464, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, drawSlotsPtr) == 2472, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, slotCount) == 2504, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, clipPlaneCount) == 2508, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, clipPlanes) == 2520, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, occlusionTexture) == 2648, "SceneData must match the shader's scalar layout");
    static_assert(sizeof(SceneData) == 2808, "SceneData must match the shader's scalar layout");
    static_assert(sizeof(Decal) == 120, "Decal must match the shader's scalar layout");
    static_assert(offsetof(Decal, rows) == 32 && offsetof(Decal, tint) == 72 && offsetof(Decal, flags) == 116, "Decal must match the shader's scalar layout");
    static_assert(sizeof(GlyphChunkHeader) == sizeof(uint64_t) * GLYPH_CHUNK_HEADER_UNITS, "GlyphChunkHeader must match shaders/lib/glyphs.slang");
    static_assert(sizeof(GlyphCullHeader) == 32, "GlyphCullHeader must match shaders/lib/core.slang");
    static_assert(offsetof(GlyphCullHeader, commandCount) == 16, "GlyphCullHeader must match shaders/lib/core.slang");
    static_assert(sizeof(GlyphChunkSlot) == 48, "GlyphChunkSlot must match shaders/lib/core.slang");
    static_assert(GLYPH_BATCHES_PER_CHUNK * GLYPH_BATCH_GLYPHS == 65536, "a glyph chunk's glyphs (MAX_GLYPH_CHUNK_GLYPHS) must fill its batches");
    static_assert(sizeof(PointRasterHeader) == 64, "PointRasterHeader must match shaders/lib/core.slang");
    static_assert(offsetof(PointRasterHeader, clearGroups) == 12, "PointRasterHeader must match shaders/lib/core.slang");
    static_assert(POINT_BATCHES_PER_CHUNK * POINT_BATCH_POINTS == 65536, "a chunk's points must fill its batches");
    static_assert(offsetof(SceneData, meshletDataPtr) == 2064, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, originLow) == 2072, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, previousSkinnedVertsPtr) == 1832, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, animatedTransformsPtr) == 1816, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, meshletsPtr) == 1840, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, meshletVisibilityPtr) == 1904, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, cullViewPoint) == 1912, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, runChunkFirst) == 1928, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, runMeshletBudget) == 2008, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, coneRuns) == 2052, "SceneData must match the shader's scalar layout");
    static_assert(sizeof(InstanceData) == 164, "InstanceData must match the shader's scalar layout");
    static_assert(offsetof(InstanceData, flags) == 160, "InstanceData must match the shader's scalar layout");
    static_assert(offsetof(InstanceData, previousWorld) == 104, "InstanceData must match the shader's scalar layout");
    static_assert(offsetof(InstanceData, animationRow) == 152, "InstanceData must match the shader's scalar layout");
    static_assert(offsetof(InstanceData, meshletVisibility) == 156, "InstanceData must match the shader's scalar layout");
    static_assert(sizeof(InstanceTransform) == 168, "InstanceTransform must match the shader's scalar layout");
    static_assert(offsetof(InstanceTransform, boundsCenter) == 144, "InstanceTransform must match the shader's scalar layout");
    static_assert(offsetof(InstanceTransform, skinnedMotion) == 164, "InstanceTransform must match the shader's scalar layout");
    static_assert(sizeof(SkinVertex) == 16, "SkinVertex must match the shader's scalar layout");
    static_assert(sizeof(AnimationSubMeshData) == 36, "AnimationSubMeshData must match the shader's scalar layout");
    static_assert(sizeof(AnimationJointData) == 52, "AnimationJointData must match the shader's scalar layout");
    static_assert(offsetof(InstanceTransform, previousWorld) == 96, "InstanceTransform must match the shader's scalar layout");
    static_assert(sizeof(AnimationNodeData) == 96, "AnimationNodeData must match the shader's scalar layout");
    static_assert(offsetof(AnimationNodeData, parent) == 60, "AnimationNodeData must match the shader's scalar layout");
    static_assert(offsetof(AnimationNodeData, scale) == 80, "AnimationNodeData must match the shader's scalar layout");
    static_assert(sizeof(AnimationSamplerData) == 16, "AnimationSamplerData must match the shader's scalar layout");
    static_assert(sizeof(AnimationMeshData) == 96, "AnimationMeshData must match the shader's scalar layout");
    static_assert(offsetof(AnimationMeshData, weightCount) == 88, "AnimationMeshData must match the shader's scalar layout");
    static_assert(offsetof(AnimationMeshData, nodeCount) == 72, "AnimationMeshData must match the shader's scalar layout");
    static_assert(sizeof(AnimationTrackData) == 48, "AnimationTrackData must match the shader's scalar layout");
    static_assert(sizeof(AnimationLayerData) == 24, "AnimationLayerData must match the shader's scalar layout");
    static_assert(sizeof(AnimatedEntity) == 120, "AnimatedEntity must match the shader's scalar layout");
    static_assert(offsetof(AnimatedEntity, firstWeight) == 112, "AnimatedEntity must match the shader's scalar layout");
    static_assert(offsetof(AnimatedEntity, firstSkinnedVertex) == 108, "AnimatedEntity must match the shader's scalar layout");
    static_assert(sizeof(AnimationBlendData) == 504, "AnimationBlendData must match the shader's scalar layout");
    static_assert(offsetof(AnimationBlendData, tracks) == 120, "AnimationBlendData must match the shader's scalar layout");
    static_assert(offsetof(AnimatedEntity, mesh) == 64, "AnimatedEntity must match the shader's scalar layout");
    static_assert(offsetof(AnimatedEntity, translationLow) == 48, "AnimatedEntity must match the shader's scalar layout");
    static_assert(offsetof(InstanceTransform, translationLow) == 48, "InstanceTransform must match the shader's scalar layout");
    static_assert(offsetof(AnimatedEntity, resetSync) == 100, "AnimatedEntity must match the shader's scalar layout");
    static_assert(sizeof(AnimationFrame) == 136, "AnimationFrame must match the shader's scalar layout");
    static_assert(offsetof(AnimationFrame, attachments) == 128, "AnimationFrame must match the shader's scalar layout");
    static_assert(sizeof(AnimationAttachmentData) == 64, "AnimationAttachmentData must match the shader's scalar layout");
    static_assert(offsetof(AnimationAttachmentData, parentRow) == 48, "AnimationAttachmentData must match the shader's scalar layout");
    static_assert(offsetof(AnimationBlendData, rootNode) == 8, "AnimationBlendData must match the shader's scalar layout");
    static_assert(offsetof(AnimationFrame, blendCount) == 120, "AnimationFrame must match the shader's scalar layout");
    static_assert(offsetof(AnimationFrame, morphs) == 104, "AnimationFrame must match the shader's scalar layout");
    static_assert(offsetof(AnimationFrame, joints) == 48, "AnimationFrame must match the shader's scalar layout");
    static_assert(offsetof(AnimationFrame, clock) == 32, "AnimationFrame must match the shader's scalar layout");
    static_assert(sizeof(AnimatePushConstants) == PUSH_CONSTANTS_SIZE, "AnimatePushConstants must fill the push-constant range");
    static_assert(offsetof(SceneData, previousViewProjection) == 1736, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, textureLodBias) == 1808, "SceneData must match the shader's scalar layout");
    static_assert(sizeof(SceneData) % 8 == 0, "views' SceneData sit one after another, so their pointers must stay 8-byte aligned");
    static_assert(sizeof(SceneData) % 16 == 8, "core.slang's SceneDataRows is SceneData's 16-byte rows and a uint2");
    static_assert(offsetof(SceneData, shadowedLightCount) == 140, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, vertsPtr) == 144, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, instancesPtr) == 160, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, geometryPtr) == 176, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, allDrawsPtr) == 184, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, drawCountsPtr) == 192, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, cullSlotsPtr) == 200, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, groupCountsPtr) == 208, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, cullStatsPtr) == 216, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, visibilityPtr) == 224, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, hizPtr) == 232, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, colorsPtr) == 240, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, sortKeysPtr) == 248, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, sortDrawsPtr) == 256, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, lightsPtr) == 264, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, sceneLightsPtr) == 272, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, clustersPtr) == 280, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, frustumPlanes) == 288, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, drawCount) == 384, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, runCount) == 388, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, runFirst) == 392, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, blendRun) == 432, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, hizLevelCount) == 444, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, depthTexture) == 448, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, viewportWidth) == 452, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, viewportHeight) == 456, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, lodErrorPixels) == 460, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, forcedLod) == 464, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, shadowMaps) == 468, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, lodPixelsPerUnit) == 1620, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, lodDepthPlane) == 1624, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, environmentSpecular) == 1640, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, brdfLut) == 1656, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, shadowLightSizes) == 2780, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, environmentGridPtr) == 2800, "SceneData must match the shader's scalar layout");
    static_assert(sizeof(EnvironmentGrid) == 128, "EnvironmentGrid must match the shader's scalar layout");
    static_assert(offsetof(EnvironmentGrid, answers) == 96, "EnvironmentGrid must match the shader's scalar layout");
    static_assert(offsetof(SceneData, shadowedLights) == 1672, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, globalLightCount) == 1720, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, localLightCount) == 1724, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, nearZ) == 1728, "SceneData must match the shader's scalar layout");
    static_assert(offsetof(SceneData, environmentRotation) == 1664, "SceneData must match the shader's scalar layout");
    static_assert(sizeof(PushConstants) == PUSH_CONSTANTS_SIZE, "PushConstants must fill the pipelines' push-constant range");
    static_assert(sizeof(ToneMapPushConstants) == PUSH_CONSTANTS_SIZE, "ToneMapPushConstants must fill the push-constant range");
    static_assert(offsetof(ToneMapPushConstants, bloomStrength) == 12, "ToneMapPushConstants must match the shader's scalar layout");
    static_assert(sizeof(ResolvePushConstants) == PUSH_CONSTANTS_SIZE, "ResolvePushConstants must fill the push-constant range");
    static_assert(offsetof(ResolvePushConstants, exposure) == 12, "ResolvePushConstants must match the shader's scalar layout");
    static_assert(sizeof(TaaPushConstants) == PUSH_CONSTANTS_SIZE, "TaaPushConstants must fill the push-constant range");
    static_assert(offsetof(TaaPushConstants, exposure) == 12, "TaaPushConstants must match the shader's scalar layout");
    static_assert(sizeof(MeterPushConstants) == PUSH_CONSTANTS_SIZE, "MeterPushConstants must fill the push-constant range");
    static_assert(sizeof(BloomPushConstants) == PUSH_CONSTANTS_SIZE, "BloomPushConstants must fill the push-constant range");
    static_assert(offsetof(BloomPushConstants, scale) == 12, "BloomPushConstants must match the shader's scalar layout");
    static_assert(sizeof(EnvironmentPushConstants) == PUSH_CONSTANTS_SIZE, "EnvironmentPushConstants must fill the pipelines' push-constant range");
    static_assert(offsetof(EnvironmentPushConstants, size) == 12, "EnvironmentPushConstants must match the shader's scalar layout");
    static_assert(sizeof(SkyPushConstants) == PUSH_CONSTANTS_SIZE, "SkyPushConstants must fill the push-constant range");
    static_assert(sizeof(SkyParams) == 48, "SkyParams must match the shader's scalar layout");
    static_assert(sizeof(UiPushConstants) == PUSH_CONSTANTS_SIZE, "UiPushConstants must fill the push-constant range");
    static_assert(offsetof(UiPushConstants, displaySize) == 12, "UiPushConstants must match the shader's scalar layout");
    static_assert(offsetof(ToneMapPushConstants, exposure) == 4, "ToneMapPushConstants must match the shader's scalar layout");
    static_assert(sizeof(InspectPushConstants) == PUSH_CONSTANTS_SIZE, "InspectPushConstants must fill the push-constant range");
    static_assert(sizeof(InspectParams) == 64, "InspectParams must match the shader's scalar layout");
    static_assert(offsetof(InspectParams, depthRange) == 60, "InspectParams must match the shader's scalar layout");
    static_assert(sizeof(ExportPushConstants) == PUSH_CONSTANTS_SIZE, "ExportPushConstants must fill the push-constant range");
    static_assert(sizeof(ExportParams) == 64, "ExportParams must match the shader's scalar layout");
    static_assert(offsetof(ExportParams, source) == 16, "ExportParams must match the shader's scalar layout");
    static_assert(offsetof(ExportParams, padding) == 60, "ExportParams must match the shader's scalar layout");
    static_assert(sizeof(ParticleData) == 32, "ParticleData must match shaders/lib/particleTypes.slang");
    static_assert(sizeof(ParticleBounds) == 24, "ParticleBounds must match shaders/lib/particleTypes.slang");
    static_assert(sizeof(ParticleTriangle) == 48, "ParticleTriangle must match shaders/lib/particleTypes.slang");
    static_assert(offsetof(ParticleEmitterData, triangles) == 128, "ParticleEmitterData must match shaders/lib/particleTypes.slang");
    static_assert(offsetof(ParticleEmitterData, sizes) == 1160, "ParticleEmitterData must match shaders/lib/particleTypes.slang");
    static_assert(sizeof(ParticleEmitterData) == 1416, "ParticleEmitterData must match shaders/lib/particleTypes.slang");
    static_assert(offsetof(ParticleEmitterFrame, spawnFirst) == 116, "ParticleEmitterFrame must match shaders/lib/particleTypes.slang");
    static_assert(offsetof(ParticleEmitterFrame, depthViewProjection) == 180, "ParticleEmitterFrame must match shaders/lib/particleTypes.slang");
    static_assert(offsetof(ParticleEmitterFrame, depth) == 344, "ParticleEmitterFrame must match shaders/lib/particleTypes.slang");
    static_assert(sizeof(ParticleEmitterFrame) == 352, "ParticleEmitterFrame must match shaders/lib/particleTypes.slang");
    static_assert(sizeof(ParticleGroup) == 8, "ParticleGroup must match shaders/lib/particleTypes.slang");
    static_assert(sizeof(ParticleFrame) == 56, "ParticleFrame must match shaders/lib/particleTypes.slang");
    static_assert(sizeof(ParticleDraws) == 64, "ParticleDraws must match shaders/lib/particleTypes.slang");
    static_assert(offsetof(ParticleView, listFirst) == 64, "ParticleView must match shaders/lib/particleTypes.slang");
    static_assert(sizeof(ParticleView) == 96, "ParticleView must match shaders/lib/particleTypes.slang");
    static_assert(sizeof(ParticlePushConstants) == PUSH_CONSTANTS_SIZE, "ParticlePushConstants must fill the push-constant range");


} // namespace rasm::gfx
// clang-format on