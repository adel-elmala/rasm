// clang-format off
#include "core.slang"
#include "pbr.slang"
#include "unlit.slang"
#include "shadow.slang"
#include "meshletTask.slang"
#include "terrain.slang"
#include "vector.slang"
#include "clipPlanes.slang"
#if defined(RASM_FOG)
#include "fog.slang"
#endif
#if defined(RASM_PICK)
#include "pick.slang"
#endif
#if defined(RASM_DEBUG_VIEW)
#include "debugViews.slang"
#endif
#if defined(RASM_GLYPHS)
#include "glyphs.slang"
#endif
#if defined(RASM_WEIGHTED)
#include "weightedBlend.slang"
#endif

struct VSInput
{
    // Slang exposes the raw index here; vertMain restores the indirect draw baseVertex.
    uint vertexID : SV_VertexID;
};

struct VSOutput
{
    float4 clipPosition  : SV_POSITION;
    float3 worldPosition : POSITION;
    float3 worldNormal   : NORMAL;
    float4 worldTangent  : TANGENT;     // w = bitangent sign, 0 when the mesh has no tangents
    float4 color         : COLOR;       // COLOR_0, linear, interpolated in linear space as glTF asks; white without one
    // glTF materials pick a UV set per texture (TEXCOORD_0..2); carry them all and let the
    // fragment shader select using the material's per-texture texCoord.
    float2 uv0            : TEXCOORD0;
    float2 uv1            : TEXCOORD1;
    float2 uv2            : TEXCOORD2;
    nointerpolation uint materialIndex : MATERIAL;
    nointerpolation float handedness : HANDEDNESS;   // -1 when the model matrix mirrors the mesh; twice that when its surface takes no decal
#if defined(RASM_MOTION_VECTORS)
    float4 currentClip   : TEXCOORD4;   // without jitter
    float4 previousClip  : TEXCOORD5;   // where the frame before drew the same point
#endif
#if defined(RASM_DEBUG_VIEW)
    nointerpolation uint lod : LOD;           // the LOD the draw draws, for DEBUG_VIEW_LODS
    nointerpolation uint meshlet : MESHLET;       // the draw's key, for DEBUG_VIEW_MESHLETS
#endif
#if defined(RASM_PICK)
    nointerpolation uint pickRow : PICK_ROW;       // the instance row
    nointerpolation uint pickFeature : PICK_FEATURE;   // a vector feature's id
    nointerpolation uint pickFlags : PICK_FLAGS;     // PICK_HIT_*
    float3 clipPoint : CLIP_POINT;                   // what the clip planes test in fragMain, which a feature's worldPosition here is not
#endif
};

#if defined(RASM_PICK)
// Whether a pick leaves out what the vertex belongs to: then its triangle collapses and draws nothing.
bool isPickSkipped(uint flags, bool vector)
{
    uint skip = getPickSkip();
    if (vector)
    {
        if ((flags & PICK_HIT_OVERLAY) != 0 && (skip & PICK_SKIP_OVERLAYS) != 0)
            return true;
        return (skip & ((flags & PICK_HIT_LABEL) != 0 ? PICK_SKIP_LABELS : PICK_SKIP_VECTORS)) != 0;
    }
    if ((flags & PICK_HIT_TERRAIN) != 0)
        return (skip & PICK_SKIP_TERRAIN) != 0;
    if ((flags & PICK_HIT_GLYPH) != 0)
        return (skip & PICK_SKIP_GLYPHS) != 0;
#if defined(RASM_ALPHA_BLEND)
    return (skip & PICK_SKIP_BLEND) != 0;
#else
    return (skip & PICK_SKIP_MESHES) != 0;
#endif
}
#endif

// A vector feature's color from its vertices: a data line's interpolated scalar (w -1, getVertexScalar) through the
// material's colormap, which the row's PointData holds; a scalar outside its range without clamp draws nothing.
float4 getVectorColor(GpuPtr<MaterialData> model, float4 color)
{
    if (color.w >= 0.0)
        return color;
    PointData style = (*model).points;
    float t = getColormapPosition(style, color.x);
    if (t == POINT_OUT_OF_RANGE)
        return float4(0.0);
    return style.colormap != INVALID_TEXTURE_INDEX ? getTexture(style.colormap).SampleLevel(getColormapCoordinate(t), 0.0) : float4(1.0);
}

#if defined(RASM_GLYPHS)
// The glyph vertMain draws: its place in its chunk's space and its color, for getVertexOutput.
struct GlyphInstance
{
    float4x4        matrix;
    float3x3        normalMatrix;
    float4          color;
    uint            index;
};
static GlyphInstance gGlyph;
#endif

// One vertex of a draw, for vertMain and meshMain alike: vertexID is the sub-mesh's own (the raw index-buffer value),
// lod and meshletKey only feed the debug views.
VSOutput getVertexOutput(GpuPtr<InstanceData> instance, uint row, int vertexOffset, uint vertexID, uint lod, uint meshletKey)
{
    float4x4 modelMat          = getWorldMatrix(pc.scene, instance);
    float4x4 viewMat           = (*pc.scene).view;
    float4x4 projectionMat     = (*pc.scene).projection;
    float3x3 normalMat         = getNormalMatrix(pc.scene, instance);
    VertexFull vert            = getVertex(pc.scene, instance, vertexOffset, vertexID);
#if defined(RASM_GLYPHS)
    // A glyph's shape, placed in its chunk's entity: the entity's render-space matrix times the glyph's.
    modelMat                   = mul(modelMat, gGlyph.matrix);
    normalMat                  = mul(normalMat, gGlyph.normalMatrix);
#endif
    GpuPtr<MaterialData> model = (*pc.scene).materialsPtr + (*instance).materialIndex;
    if ((*model).materialId == MaterialId.TERRAIN)
    {
        TerrainVertex terrain   = getTerrainVertex((*model).terrain, modelMat, vert);
        vert.pos                = terrain.position;
        vert.normal             = terrain.normal;
    }

    VSOutput output = {};
    if ((*model).materialId == MaterialId.VECTOR)
    {
        // A line, polygon or point spread by its style (lib/vector.slang). The varyings carry what fragMain needs:
        // uv0 the offset to the edge, uv1 an icon's coordinates, uv2 the metric and the fade, worldTangent x the dash,
        // y the kind and z a band's width.
        VectorVertex feature        = getVectorVertex(pc.scene, (*model).vector, modelMat, vert, (*instance).meshletVisibility);
        output.clipPosition         = feature.clipPosition;
        output.worldPosition        = feature.anchor;
        output.worldNormal          = float3(0.0, 1.0, 0.0);
        output.worldTangent         = float4(feature.dash, feature.kind, feature.width, 0.0);
        output.color                = ((*model).points.flags & POINT_SCALAR) != 0 ? getVertexScalar(pc.scene, (*instance).geometryIndex, vertexID) : getVertexColor(pc.scene, (*instance).geometryIndex, vertexID);
        output.uv0                  = feature.edge;
        output.uv1                  = vert.uv[1];
        output.uv2                  = float2(feature.metric, feature.fade);
        output.materialIndex        = (*instance).materialIndex;
        output.handedness           = 1.0;
#if defined(RASM_MOTION_VECTORS)
        // The anchor's motion: the spread follows the camera, the feature does not move.
        output.currentClip          = removeJitter(pc.scene, mul(projectionMat, mul(viewMat, float4(feature.anchor, 1.0))));
        output.previousClip         = mul((*pc.scene).previousViewProjection, float4(getPreviousWorldPosition(pc.scene, instance, vert.pos), 1.0));
#endif
#if defined(RASM_DEBUG_VIEW)
        output.lod                  = lod;
        output.meshlet              = meshletKey;
#endif
#if defined(RASM_PICK)
        output.clipPoint            = feature.anchor;
        // The feature's own point under the pixel, not its biased or overlay depth, and the ground's up.
        output.worldPosition        = feature.depthPoint;
        output.worldNormal          = feature.up;
        output.pickRow              = row;
        output.pickFeature          = asuint(vert.tangent.w);
        output.pickFlags            = PICK_HIT_FEATURE | (uint(feature.kind + 0.5) == VECTOR_KIND_GLYPH ? PICK_HIT_LABEL : 0) |
                                      (((*model).vector.flags & VECTOR_OVERLAY) != 0 ? PICK_HIT_OVERLAY : 0);
        if (isPickSkipped(output.pickFlags, true))
            output.clipPosition     = float4(0.0, 0.0, -1.0, 1.0);
#endif
        return output;
    }
    output.clipPosition         = mul(projectionMat, mul(viewMat, mul(modelMat, float4(vert.pos, 1.0))));
    output.worldPosition        = mul(modelMat, float4(vert.pos, 1.0)).xyz;
    output.worldNormal          = mul(normalMat, vert.normal);
    // A mesh without normals has 0 here, which the fragment shaders replace (getSurfaceNormal).
    float normalLength2         = dot(output.worldNormal, output.worldNormal);
    output.worldNormal          = normalLength2 < 1e-12 ? float3(0.0) : output.worldNormal * rsqrt(normalLength2);
    // Tangents lie in the surface, so they transform with the model matrix, not the normal matrix. A mirroring
    // transform (negative determinant, e.g. a negative glTF node scale) reverses cross(N, T), so fold its sign into w.
    float3x3 modelMat3          = (float3x3)modelMat;
    float handedness            = determinant(modelMat3) < 0.0 ? -1.0 : 1.0;
    output.worldTangent         = float4(mul(modelMat3, vert.tangent.xyz), vert.tangent.w * handedness);
    // An orthographic zoom makes a pixel small and leaves the camera where it is, so next to the camera's distance a step
    // on the surface is lost in a float's rounding. The object's own depth leaves its position here, which keeps the plane.
    if (normalLength2 < 1e-12 && isOrthographic(pc.scene))
    {
        float3 origin           = mul(modelMat, float4(0.0, 0.0, 0.0, 1.0)).xyz;
        float3 backward         = viewMat[2].xyz;
        // The brackets matter: the vertex's own small offset is added to a small sum.
        output.worldTangent     = float4(mul(modelMat3, vert.pos) + (origin - backward * dot(backward, origin)), FLAT_POSITION);
    }
#if defined(RASM_GLYPHS)
    output.color                = gGlyph.color;
#else
    output.color                = getVertexColor(pc.scene, (*instance).geometryIndex, vertexID);
#endif
    output.uv0                  = vert.uv[0];
    output.uv1                  = vert.uv[1];
    output.uv2                  = vert.uv[2];
    output.materialIndex        = (*instance).materialIndex;
    output.handedness           = handedness;
#if defined(RASM_DECALS)
    // An entity whose surfaces take no decal says so through the handedness's size, which costs no varying.
    if (((*instance).flags & INSTANCE_NO_DECALS) != 0)
        output.handedness       = 2.0 * handedness;
#endif
#if defined(RASM_MOTION_VECTORS)
    // The point where the frame before drew it: its last position, world matrix and view.
#if defined(RASM_GLYPHS)
    float3 previousPosition     = mul(gGlyph.matrix, float4(vert.pos, 1.0)).xyz;
#else
    float3 previousPosition     = getPreviousObjectPosition(pc.scene, instance, vertexID, vert.pos);
#endif
    float3 previousWorld        = getPreviousWorldPosition(pc.scene, instance, previousPosition);
    output.currentClip          = removeJitter(pc.scene, output.clipPosition);
    output.previousClip         = mul((*pc.scene).previousViewProjection, float4(previousWorld, 1.0));
#endif
#if defined(RASM_DEBUG_VIEW)
    output.lod                  = lod;
    output.meshlet              = meshletKey;
#endif
#if defined(RASM_PICK)
    output.clipPoint            = output.worldPosition;
    output.pickRow              = row;
    output.pickFeature          = 0;
    output.pickFlags            = (*model).materialId == MaterialId.TERRAIN ? PICK_HIT_TERRAIN : 0;
#if defined(RASM_GLYPHS)
    output.pickFeature          = gGlyph.index;
    output.pickFlags            = PICK_HIT_FEATURE | PICK_HIT_GLYPH;
#endif
    if (isPickSkipped(output.pickFlags, false))
        output.clipPosition     = float4(0.0, 0.0, -1.0, 1.0);
#endif
    return output;
}

[shader("vertex")]
VSOutput vertMain(VSInput input, uint instanceId : SV_InstanceID)
{
#if defined(RASM_GLYPHS)
    // A visible glyph of the view's list (passes/glyphCull.slang): its chunk's slot and its index in the chunk. The chunk's
    // row names its shape's geometry row, whose vertices the draw's indices pick. A scalar outside its range draws nothing.
    // The draw is one of glyphCommandsPtr's (Renderer::drawGlyphs: the weighted ones from pc.firstDraw).
    uint entry                    = (*pc.scene).glyphListPtr[getIndirectInstanceIndex((*pc.scene).glyphCommandsPtr, instanceId)];
    GpuPtr<GlyphChunkSlot> slot   = (*pc.scene).glyphChunksPtr + (entry >> 16);
    GpuPtr<InstanceData> instance = (*pc.scene).instancesPtr + (*slot).row;
    GpuPtr<GeometryData> shape    = (*pc.scene).geometryPtr + uint((*instance).meshletVisibility);
    GlyphChunk chunk              = loadGlyphChunk(pc.scene, uint((*pc.scene).geometryPtr[(*instance).geometryIndex].vertexOffset));
    Glyph glyph                   = loadGlyph(pc.scene, chunk, entry & 0xFFFF);
    GpuPtr<MaterialData> material = (*pc.scene).materialsPtr + (*instance).materialIndex;
    gGlyph.matrix                 = getGlyphMatrix(glyph);
    gGlyph.normalMatrix           = getGlyphNormalMatrix(glyph);
    gGlyph.color                  = getGlyphColor((*material).points, chunk, glyph);
    gGlyph.index                  = entry & 0xFFFF;
    VSOutput output               = getVertexOutput(instance, (*slot).row, (*shape).vertexOffset, getIndexValue(input.vertexID, (*shape).vertexOffset), 0, 0);
    if (gGlyph.color.a < 0.0)
        output.clipPosition = float4(0.0, 0.0, -1.0, 1.0);
#if defined(RASM_PICK)
    output.clipPosition           = getPickPosition(pc.scene, output.clipPosition);
#endif
    return output;
#else
    // Each draw names its instance row in firstInstance (D6). Slang lowers SV_VertexID to (VertexIndex - BaseVertex)
    // to match D3D semantics, so it is the raw index-buffer value (getIndexValue on WGSL) and the draw's vertexOffset is
    // added back to address the geometry pool.
    GpuPtr<DrawInfo> draw         = (*pc.scene).drawInfoPtr + getSceneDrawIndex(instanceId);
    GpuPtr<InstanceData> instance = (*pc.scene).instancesPtr + (*draw).firstInstance;
    uint lod                      = 0;
    uint meshletKey               = 0;
#if defined(RASM_DEBUG_VIEW)
    lod                           = getDrawLod(pc.scene, instance, (*draw).firstIndex);
    meshletKey                    = getMeshletKey((*draw).firstIndex, (*draw).firstInstance);
#endif
#if defined(RASM_PICK)
    VSOutput output               = getVertexOutput(instance, (*draw).firstInstance, (*draw).vertexOffset, getIndexValue(input.vertexID, (*draw).vertexOffset), lod, meshletKey);
    output.clipPosition           = getPickPosition(pc.scene, output.clipPosition);
    return output;
#else
    return getVertexOutput(instance, (*draw).firstInstance, (*draw).vertexOffset, getIndexValue(input.vertexID, (*draw).vertexOffset), lod, meshletKey);
#endif
#endif
}

// A visible meshlet (lib/meshletTask.slang): its vertices through getVertexOutput, as vertMain's, and its triangles.
#if !defined(RASM_WGSL)
[shader("mesh")]
[outputtopology("triangle")]
[numthreads(MESHLET_CHUNK_SIZE, 1, 1)]
void meshMain(uint3 groupId : SV_GroupID, uint3 threadId : SV_GroupThreadID, in payload MeshletPayload meshletPayload,
              OutputIndices<uint3, MESHLET_MAX_TRIANGLES> triangles, OutputVertices<VSOutput, MESHLET_MAX_VERTICES> vertices)
{
    MeshletDraw meshlet = getMeshletDraw(pc.scene, meshletPayload.chunk, meshletPayload.lanes[groupId.x]);
    SetMeshOutputCounts(meshlet.vertexCount, meshlet.triangleCount);
    uint lod            = 0;
    uint meshletKey     = 0;
#if defined(RASM_DEBUG_VIEW)
    lod                 = meshlet.lod;
    meshletKey          = getMeshletKey(meshlet.firstIndex, meshlet.draw.firstInstance);
#endif
    if (threadId.x < meshlet.vertexCount)
        vertices[threadId.x] = getVertexOutput(meshlet.instance, meshlet.draw.firstInstance, meshlet.draw.vertexOffset, getMeshletVertex(pc.scene, meshlet, threadId.x), lod, meshletKey);
    for (uint t = threadId.x; t < meshlet.triangleCount; t += MESHLET_CHUNK_SIZE)
        triangles[t] = getMeshletTriangle(pc.scene, meshlet, t);
}
#endif

// Only double-sided draws show back faces (D8). A mirroring transform turns the authored front faces clockwise, so it
// swaps which side the rasterizer calls front.
bool isBackFace(float handedness, bool isFrontFace)
{
    return isFrontFace == (handedness < 0.0);
}

// The color the pipeline writes. A BLEND pipeline (RASM_ALPHA_BLEND) premultiplies it by alpha: the target keeps
// (1 - alpha) of what is behind. An alpha-to-coverage pipeline (RASM_ALPHA_TO_COVERAGE) writes the coverage as alpha,
// and the rasterizer keeps that share of the pixel's samples. The others write alpha too, which the target ignores.
float4 toTarget(float4 color, float coverage)
{
#if defined(RASM_ALPHA_BLEND)
    float alpha = saturate(color.a);
    return float4(color.rgb * alpha, alpha);
#elif defined(RASM_ALPHA_TO_COVERAGE)
    return float4(color.rgb, coverage);
#else
    return color;
#endif
}

// A scene with fog (RASM_FOG) shows its surfaces through it: what toTarget gives, at a place in render space.
#if defined(RASM_FOG)
float4 addFog(float4 color, float3 position)
{
#if defined(RASM_SOFT_SHADOWS)
    if ((*pc.scene).fogDensity == 0.0)
        return color;
#endif
#if defined(RASM_ADDITIVE)
    return float4(applyFog(pc.scene, color.rgb, position, 0.0), color.a);
#elif defined(RASM_ALPHA_BLEND)
    return float4(applyFog(pc.scene, color.rgb, position, color.a), color.a);
#else
    return float4(applyFog(pc.scene, color.rgb, position, 1.0), color.a);
#endif
}
#define FOGGED(color) addFog(color, input.worldPosition)
#else
#define FOGGED(color) (color)
#endif

#if defined(RASM_WEIGHTED)
// A weighted pipeline (RASM_WEIGHTED, with RASM_ALPHA_BLEND) draws into the view's weighted target (weightedBlend.cpp):
// the premultiplied color and the alpha, times the fragment's weight, add up in the first color; the alpha blends over
// the second, the coverage (BlendMode::WEIGHTED). With motion the second also adds up the motion times alpha and weight
// in rg, its coverage in a (BlendMode::WEIGHTED_MOTION), so the composite gives the weighted mean motion with two
// targets, not three. The weight's place is the fragment's view depth in the range.
struct FragmentOutput
{
    float4 accum    : SV_TARGET0;
    float4 coverage : SV_TARGET1;
};

FragmentOutput toWeightedOutput(float4 color, float3 position, float2 motion)
{
    float weight = getWeight(getWeightedPlace(pc.scene, -mul((*pc.scene).view, float4(position, 1.0)).z));
    FragmentOutput output;
    output.accum    = color * weight;
#if defined(RASM_MOTION_VECTORS)
    output.coverage = float4(motion * color.a * weight, 0.0, color.a);
#else
    output.coverage = color.aaaa;
#endif
    return output;
}
#if defined(RASM_MOTION_VECTORS)
#define TO_OUTPUT(color) toWeightedOutput(color, input.worldPosition, getMotion(input.currentClip, input.previousClip))
#else
#define TO_OUTPUT(color) toWeightedOutput(color, input.worldPosition, float2(0.0))
#endif
#define VECTOR_OUTPUT(color) TO_OUTPUT(color)
#elif defined(RASM_MOTION_VECTORS)
// A target with motion (RASM_MOTION_VECTORS, a MOTION_FORMAT second color) gets the pixel's screen motion as well. A
// BLEND pipeline writes zero motion with alpha 0, which its premultiplied blend turns into "keep what is behind": a
// see-through surface leaves the motion of the surface behind it.
struct FragmentOutput
{
    float4 color  : SV_TARGET0;
    float4 motion : SV_TARGET1;
};

// It takes the two clip positions, not the varyings (see fragMain), and without motion TO_OUTPUT is the color alone.
FragmentOutput toOutput(float4 color, float4 currentClip, float4 previousClip)
{
    FragmentOutput output;
    output.color = color;
#if defined(RASM_ADDITIVE)
    // An additive pipeline (BlendMode::ADDITIVE_COLOR) adds its light and lays its motion over the motion behind by its
    // alpha, as a vector feature does: TAA then follows a bright additive layer.
    output.color = float4(color.rgb, 0.0);
    output.motion = float4(getMotion(currentClip, previousClip) * color.a, 0.0, color.a);
#elif defined(RASM_ALPHA_BLEND)
    output.motion = float4(0.0);
#else
    output.motion = float4(getMotion(currentClip, previousClip), 0.0, 0.0);
#endif
#if defined(RASM_DEBUG_VIEW)
    // OVERDRAW's pipelines add up what they write, so its fragments leave the motion as it is.
    if ((*pc.scene).debugView == DEBUG_VIEW_OVERDRAW)
        output.motion = float4(0.0);
#endif
    return output;
}
#define TO_OUTPUT(color) toOutput(color, input.currentClip, input.previousClip)

// A vector feature writes its own motion, by its coverage: the blend keeps (1 - alpha) of the motion behind, so TAA
// moves an edge pixel by the share of each surface in it, and a line over the sky does not smear.
FragmentOutput toVectorOutput(float4 color, float4 currentClip, float4 previousClip)
{
    FragmentOutput output;
    output.color = color;
#if defined(RASM_ALPHA_BLEND)
    output.motion = float4(getMotion(currentClip, previousClip) * color.a, 0.0, color.a);
#else
    output.motion = float4(getMotion(currentClip, previousClip), 0.0, 0.0);
#endif
    return output;
}
#define VECTOR_OUTPUT(color) toVectorOutput(color, input.currentClip, input.previousClip)
#elif defined(RASM_ADDITIVE)
// Without motion an additive pipeline adds its light alone.
#define TO_OUTPUT(color) float4((color).rgb, 0.0)
#define VECTOR_OUTPUT(color) TO_OUTPUT(color)
#else
#define TO_OUTPUT(color) (color)
#define VECTOR_OUTPUT(color) (color)
#endif

// A cut-out's alpha made sharp around the cutoff: 0.5 exactly at alphaCutoff, and from 0 to 1 over one pixel's change
// of alpha (fwidth, pixelChange). Alpha-to-coverage then covers samples by where the edge crosses the pixel, at any distance, while
// the edge stays where the cutoff puts it. Where alpha does not change, there is no edge to place, and the cutoff
// decides as discard does: alpha at the cutoff (a cutoff of 1 on opaque texels) is covered.
float getCoverage(float alpha, float cutoff)
{
    float change = pixelChange(alpha);
    if (change < 1e-4)
        return alpha >= cutoff ? 1.0 : 0.0;
    return saturate((alpha - cutoff) / change + 0.5);
}

// One entry point for the three alpha modes, compiled once per mode (gpuScene.cpp): the opaque pipeline has no
// discard, so it keeps the early depth test. RASM_ALPHA_MASK (glTF MASK) draws nothing where alpha < alphaCutoff:
// with 1 sample per pixel that is a plain cut-out; with several (RASM_ALPHA_TO_COVERAGE too) it covers the share of
// the samples its sharpened alpha says, instead of discarding, so the edge is smooth. RASM_ALPHA_BLEND (glTF
// BLEND) is drawn back to front by the Transparent pass; its run is not culled by face, so that it stays in one
// sorted order, and a single-sided material drops its back faces here instead. The shading stays in the entry point
// rather than in a function that takes the varyings: such a call reads every varying up front, which costs the opaque
// draws about 5% (05_city).
[shader("fragment")]
#if defined(RASM_MOTION_VECTORS) || defined(RASM_WEIGHTED)
FragmentOutput fragMain(VSOutput input, bool isFrontFace : SV_IsFrontFace)
#else
float4 fragMain(VSOutput input, bool isFrontFace : SV_IsFrontFace) : SV_TARGET
#endif
{
    // A pointer, so the unlit path loads only the fields it reads.
    GpuPtr<MaterialData> model = (*pc.scene).materialsPtr + input.materialIndex;
    float coverage = 1.0;
#if defined(RASM_CLIP)
    if (((*model).flags & MATERIAL_UNCLIPPED) == 0 && isClipped(pc.scene, input.worldPosition))
        discard;
#endif
#if defined(RASM_ALPHA_MASK)
    float alpha = getBaseAlpha(model, input.uv0, input.uv1, input.uv2, input.color.a);
#if defined(RASM_ALPHA_TO_COVERAGE)
    coverage = getCoverage(alpha, (*model).alphaCutoff);
#else
    if (alpha < (*model).alphaCutoff)
        discard;
#endif
#endif
#if defined(RASM_ALPHA_BLEND)
    // handedness covers a mirroring model matrix only. A shaded view's view matrix never mirrors (a camera has no
    // scale); the mirrored views are a point light's cube faces, which are depth-only and draw no face test.
    if (((*model).flags & MATERIAL_DOUBLE_SIDED) == 0 && isBackFace(input.handedness, isFrontFace))
        discard;
#endif
#if defined(RASM_DEBUG_VIEW)
    // A debug view (Engine::setDebugView) shows a value of the fragment instead of its shading; cut-outs still cut.
    return TO_OUTPUT(getDebugColor(pc.scene, model, input.worldPosition, getSurfaceNormal(input.worldNormal, input.worldTangent, input.worldPosition, isBackFace(input.handedness, isFrontFace)),
                                   input.worldTangent, input.uv0, input.uv1, input.uv2, input.clipPosition.xy, isBackFace(input.handedness, isFrontFace), input.lod, input.meshlet));
#else
#if !defined(RASM_PLAIN)
    if ((*model).materialId == MaterialId.VECTOR)
    {
        VectorData style = (*model).vector;
        uint kind = uint(input.worldTangent.y + 0.5);
        if (kind == VECTOR_KIND_BAND)
            style.width = input.worldTangent.z;
        if (kind == VECTOR_KIND_GLYPH)
            return VECTOR_OUTPUT(toTarget(shadeGlyph(getTexture(style.font), style, input.color, input.uv1, input.worldTangent.x, input.uv2.y, input.uv2.x > 0.5), 1.0));
        float4 color = shadeVector(style, getVectorColor(model, input.color), input.uv0, input.uv2.x, input.uv2.y, input.worldTangent.x, kind);
        uint icon = (*model).material.metallicRoughness.baseColorTextureIndex;
        if (kind == VECTOR_KIND_POINT && (style.flags & VECTOR_ICON) != 0 && icon != INVALID_TEXTURE_INDEX)
            color *= sampleMaterial(getTexture(icon), input.uv1);
        return VECTOR_OUTPUT(FOGGED(toTarget(color, 1.0)));
    }
    if ((*model).materialId == MaterialId.UNLIT)
    {
        MetallicRoughnessMaterial metallicRoughness = (*model).material.metallicRoughness;
        float2 uv = getTextureUV(model, TRANSFORM_BASE_COLOR, metallicRoughness.baseColorTextureCoordinate, input.uv0, input.uv1, input.uv2);
        return TO_OUTPUT(FOGGED(toTarget(shadeUnlit(metallicRoughness, uv, input.color), coverage)));
    }
#endif

    Material material = (*model).material;

    PBRInfo info = {};
    info.vPosition              = input.worldPosition;
    info.vNormal                = input.worldNormal;
    info.vTangent               = input.worldTangent;
    info.cameraPosition         = float3(0.0);  // render space: the camera is at the origin
    info.backFace               = isBackFace(input.handedness, isFrontFace);
#if defined(RASM_PLAIN)
    // The opaque draws of plain materials (isPlain in gpuScene.cpp): PBR, one UV set, no texture transform. Without the
    // code for the rest the shader keeps fewer registers, which a test at run time does not gain (P60).
    info.baseColorUV            = input.uv0;
    info.metallicRoughnessUV    = input.uv0;
    info.normalUV               = input.uv0;
    info.occlusionUV            = input.uv0;
    info.emissiveUV             = input.uv0;
#else
    // Each texture samples the UV set the glTF material asked for, through its KHR_texture_transform: one branch for
    // all five, uniform over the draw.
    info.baseColorUV            = selectUV(material.metallicRoughness.baseColorTextureCoordinate, input.uv0, input.uv1, input.uv2);
    info.metallicRoughnessUV    = selectUV(material.metallicRoughness.metallicRoughnessTextureCoordinate, input.uv0, input.uv1, input.uv2);
    info.normalUV               = selectUV(material.normal.normalTextureCoordinate, input.uv0, input.uv1, input.uv2);
    info.occlusionUV            = selectUV(material.occlusion.occlusionTextureCoordinate, input.uv0, input.uv1, input.uv2);
    info.emissiveUV             = selectUV(material.emissive.emissiveTextureCoordinate, input.uv0, input.uv1, input.uv2);
    if (((*model).flags & MATERIAL_TEXTURE_TRANSFORM) != 0)
    {
        info.baseColorUV            = applyTextureTransform((*model).textureTransforms[TRANSFORM_BASE_COLOR], info.baseColorUV);
        info.metallicRoughnessUV    = applyTextureTransform((*model).textureTransforms[TRANSFORM_METALLIC_ROUGHNESS], info.metallicRoughnessUV);
        info.normalUV               = applyTextureTransform((*model).textureTransforms[TRANSFORM_NORMAL], info.normalUV);
        info.vTangent               = transformTangent((*model).textureTransforms[TRANSFORM_NORMAL], input.worldNormal, input.worldTangent);
        info.occlusionUV            = applyTextureTransform((*model).textureTransforms[TRANSFORM_OCCLUSION], info.occlusionUV);
        info.emissiveUV             = applyTextureTransform((*model).textureTransforms[TRANSFORM_EMISSIVE], info.emissiveUV);
    }
#endif
    info.vertexColor            = input.color;
    info.pixel                  = input.clipPosition.xy;
#if defined(RASM_DECALS)
    info.decals                 = abs(input.handedness) < 1.5;
#endif
    info.material               = material;
    info.normalXY               = ((*model).flags & MATERIAL_NORMAL_XY) != 0;
    info.environment.specular       = (*pc.scene).environmentSpecular;
    info.environment.specularMips   = (*pc.scene).environmentSpecularMips;
    info.environment.irradiance     = (*pc.scene).environmentIrradiance;
    info.environment.brdfLut        = (*pc.scene).brdfLut;
    info.environment.intensity      = (*pc.scene).environmentIntensity;
    info.environment.rotation       = (*pc.scene).environmentRotation;
    info.environment.orientation    = (*pc.scene).environmentOrientation;

    return TO_OUTPUT(FOGGED(toTarget(shadePBR(info), coverage)));
#endif
}

#if defined(RASM_PICK)
// The pick pass's two targets (picking.cpp): the instance row + 1 (0: nothing drawn), the feature id, PICK_HIT_* and
// the material row (which nothing reads yet), then the render-space position's bits and the normal.
struct PickOutput
{
    uint4 id       : SV_TARGET0;
    uint4 position : SV_TARGET1;
};

// What the pixel shows, for Renderer::pick: compiled per alpha mode like fragMain. MASK cuts where the image cuts; a
// see-through surface (BLEND, every vector feature) is picked where its alpha, as drawn, is at least the pick's minAlpha.
[shader("fragment")]
PickOutput pickMain(VSOutput input, bool isFrontFace : SV_IsFrontFace)
{
    GpuPtr<MaterialData> model = (*pc.scene).materialsPtr + input.materialIndex;
    bool feature               = (input.pickFlags & PICK_HIT_FEATURE) != 0;
    bool backFace              = !feature && isBackFace(input.handedness, isFrontFace);
    if (((*model).flags & MATERIAL_UNCLIPPED) == 0 && isClipped(pc.scene, input.clipPoint))
        discard;
#if defined(RASM_ALPHA_MASK)
    if (getBaseAlpha(model, input.uv0, input.uv1, input.uv2, input.color.a) < (*model).alphaCutoff)
        discard;
#endif
#if defined(RASM_ALPHA_BLEND)
    if (((*model).flags & MATERIAL_DOUBLE_SIDED) == 0 && backFace)
        discard;
    float alpha = 1.0;
    if ((*model).materialId == MaterialId.VECTOR)
    {
        VectorData style = (*model).vector;
        uint kind = uint(input.worldTangent.y + 0.5);
        if (kind == VECTOR_KIND_BAND)
            style.width = input.worldTangent.z;
        if (kind == VECTOR_KIND_GLYPH)
        {
            alpha = shadeGlyph(getTexture(style.font), style, input.color, input.uv1, input.worldTangent.x, input.uv2.y, input.uv2.x > 0.5).a;
        }
        else
        {
            float4 color = shadeVector(style, getVectorColor(model, input.color), input.uv0, input.uv2.x, input.uv2.y, input.worldTangent.x, kind);
            uint icon = (*model).material.metallicRoughness.baseColorTextureIndex;
            if (kind == VECTOR_KIND_POINT && (style.flags & VECTOR_ICON) != 0 && icon != INVALID_TEXTURE_INDEX)
                color *= sampleMaterial(getTexture(icon), input.uv1);
            alpha = color.a;
        }
    }
    else
    {
        alpha = getBaseAlpha(model, input.uv0, input.uv1, input.uv2, input.color.a);
    }
    if (alpha < getPickMinAlpha())
        discard;
#endif
#if defined(RASM_GLYPHS)
    // A see-through glyph (a BLEND material: weighted) is picked where its alpha is at least the pick's minAlpha.
    if (((*model).flags & MATERIAL_WEIGHTED) != 0 && getBaseAlpha(model, input.uv0, input.uv1, input.uv2, input.color.a) < getPickMinAlpha())
        discard;
#endif
    float3 normal = normalize(getSurfaceNormal(input.worldNormal, input.worldTangent, input.worldPosition, backFace));
    if (backFace)
        normal = -normal;
    PickOutput output;
    output.id       = uint4(input.pickRow + 1, input.pickFeature, input.pickFlags | (backFace ? PICK_HIT_BACK_FACE : 0), input.materialIndex);
    output.position = uint4(asuint(input.worldPosition), packPickNormal(normal));
    return output;
}
#endif

// clang-format on
