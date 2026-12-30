// clang-format off
#include "core.slang"
#include "meshletTask.slang"
#include "terrain.slang"

// The depth-only scene passes of a depth-only target (a shadow map): the draws of rasm.slang without shading.
// Opaque draws use vertMain and the empty fragMain; MASK and BLEND draws use vertMask and fragMask. With mesh shaders,
// meshMain and meshMask draw the visible meshlets (lib/meshletTask.slang's taskMain) the same way.

struct VSInput
{
    uint vertexID : SV_VertexID;
#if defined(RASM_DRAW_SLOTS)
    uint instanceId : SV_InstanceID;   // tier B: the draw's place at drawInfoPtr (getSceneDrawIndex)
#endif
};

struct CasterVertex
{
    GpuPtr<VertexFull> vert;
    float3             position;    // in object space
    float4             clipPosition;
};

// Loads the position alone, from the pool's own stream of them: the rest of the vertex is read only by who needs it, as a
// terrain does (P60). A skinned vertex has no such stream.
CasterVertex getCasterVertex(GpuPtr<InstanceData> instance, int vertexOffset, uint vertexID)
{
    int skinned                = getSkinnedVertex(pc.scene, instance);
    CasterVertex output;
    output.vert                = (*pc.scene).vertsPtr + (vertexID + vertexOffset);
    if (skinned >= 0)
        output.vert            = (*pc.scene).skinnedVertsPtr + (uint(skinned) + vertexID);
    output.position            = skinned >= 0 ? (*output.vert).pos : (*pc.scene).positionsPtr[vertexID + vertexOffset];
    float4x4 world             = getWorldMatrix(pc.scene, instance);
    GpuPtr<MaterialData> model = (*pc.scene).materialsPtr + (*instance).materialIndex;
    if ((*model).materialId == MaterialId.TERRAIN)
        output.position        = getTerrainVertex((*model).terrain, world, *output.vert).position;
    output.clipPosition        = mul((*pc.scene).projection, mul((*pc.scene).view, mul(world, float4(output.position, 1.0))));
    return output;
}

[shader("vertex")]
float4 vertMain(VSInput input) : SV_POSITION
{
    GpuPtr<DrawInfo> draw         = (*pc.scene).drawInfoPtr + getSceneDrawIndex(input.instanceId);
    GpuPtr<InstanceData> instance = (*pc.scene).instancesPtr + (*draw).firstInstance;
    // SV_VertexID is the raw index-buffer value, as in rasm.slang.
    return getCasterVertex(instance, (*draw).vertexOffset, getIndexValue(input.vertexID, (*draw).vertexOffset)).clipPosition;
}

// unused is never written, so SPIR-V has no such output: it is there for DXIL, since Slang 2026.2 leaves "out vertices"
// off a mesh shader's output of a struct with one field, which DXC then refuses.
struct DepthVertex
{
    float4 clipPosition     : SV_POSITION;
    nointerpolation uint unused : UNUSED;
};

#if !defined(RASM_WGSL)
[shader("mesh")]
[outputtopology("triangle")]
[numthreads(MESHLET_CHUNK_SIZE, 1, 1)]
void meshMain(uint3 groupId : SV_GroupID, uint3 threadId : SV_GroupThreadID, in payload MeshletPayload meshletPayload,
              OutputIndices<uint3, MESHLET_MAX_TRIANGLES> triangles, OutputVertices<DepthVertex, MESHLET_MAX_VERTICES> vertices)
{
    MeshletDraw meshlet     = getMeshletDraw(pc.scene, meshletPayload.chunk, meshletPayload.lanes[groupId.x]);
    SetMeshOutputCounts(meshlet.vertexCount, meshlet.triangleCount);
#if defined(RASM_METAL)
    // Metal writes a mesh's vertex whole (D84); SPIR-V and DXIL keep the one field, so unused stays unwritten there.
    if (threadId.x < meshlet.vertexCount)
    {
        DepthVertex vertex;
        vertex.clipPosition = getCasterVertex(meshlet.instance, meshlet.draw.vertexOffset, getMeshletVertex(pc.scene, meshlet, threadId.x)).clipPosition;
        vertex.unused       = 0;
        vertices[threadId.x] = vertex;
    }
#else
    if (threadId.x < meshlet.vertexCount)
        vertices[threadId.x].clipPosition = getCasterVertex(meshlet.instance, meshlet.draw.vertexOffset, getMeshletVertex(pc.scene, meshlet, threadId.x)).clipPosition;
#endif
    for (uint t = threadId.x; t < meshlet.triangleCount; t += MESHLET_CHUNK_SIZE)
        triangles[t] = getMeshletTriangle(pc.scene, meshlet, t);
}
#endif

[shader("fragment")]
void fragMain()
{
}

struct MaskOutput
{
    float4 clipPosition     : SV_POSITION;
    float  vertexAlpha      : COLOR;
    float2 uv0              : TEXCOORD0;
#if !defined(RASM_PLAIN)
    float3 objectPosition   : POSITION;     // the hashed alpha test's noise lives on the object, so it does not crawl
    float2 uv1              : TEXCOORD1;
    float2 uv2              : TEXCOORD2;
#endif
    nointerpolation uint materialIndex : MATERIAL;
};

MaskOutput getMaskOutput(GpuPtr<InstanceData> instance, int vertexOffset, uint vertexID)
{
    CasterVertex caster     = getCasterVertex(instance, vertexOffset, vertexID);
    MaskOutput output       = {};
    output.clipPosition     = caster.clipPosition;
    output.vertexAlpha      = getVertexColor(pc.scene, (*instance).geometryIndex, vertexID).a;
    output.uv0              = (*caster.vert).uv[0];
#if !defined(RASM_PLAIN)
    output.objectPosition   = caster.position;
    output.uv1              = (*caster.vert).uv[1];
    output.uv2              = (*caster.vert).uv[2];
#endif
    output.materialIndex    = (*instance).materialIndex;
    return output;
}

[shader("vertex")]
MaskOutput vertMask(VSInput input)
{
    GpuPtr<DrawInfo> draw         = (*pc.scene).drawInfoPtr + getSceneDrawIndex(input.instanceId);
    GpuPtr<InstanceData> instance = (*pc.scene).instancesPtr + (*draw).firstInstance;
    return getMaskOutput(instance, (*draw).vertexOffset, getIndexValue(input.vertexID, (*draw).vertexOffset));
}

#if !defined(RASM_WGSL)
[shader("mesh")]
[outputtopology("triangle")]
[numthreads(MESHLET_CHUNK_SIZE, 1, 1)]
void meshMask(uint3 groupId : SV_GroupID, uint3 threadId : SV_GroupThreadID, in payload MeshletPayload meshletPayload,
              OutputIndices<uint3, MESHLET_MAX_TRIANGLES> triangles, OutputVertices<MaskOutput, MESHLET_MAX_VERTICES> vertices)
{
    MeshletDraw meshlet     = getMeshletDraw(pc.scene, meshletPayload.chunk, meshletPayload.lanes[groupId.x]);
    SetMeshOutputCounts(meshlet.vertexCount, meshlet.triangleCount);
    if (threadId.x < meshlet.vertexCount)
        vertices[threadId.x] = getMaskOutput(meshlet.instance, meshlet.draw.vertexOffset, getMeshletVertex(pc.scene, meshlet, threadId.x));
    for (uint t = threadId.x; t < meshlet.triangleCount; t += MESHLET_CHUNK_SIZE)
        triangles[t] = getMeshletTriangle(pc.scene, meshlet, t);
}
#endif

// A hash of an integer cell: three rounds of PCG (Jarzynski and Olano, "Hash Functions for GPU Rendering", 2020).
uint3 hashCell(int3 cell)
{
    uint3 v = uint3(cell) * 1664525u + 1013904223u;
    v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
    v ^= v >> 16u;
    v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
    return v;
}

float hashToUnit(float3 position)
{
    return float(hashCell(int3(floor(position))).x >> 8) / 16777216.0;
}

// Hashed alpha testing (Wyman and McGuire, 2017): a threshold in (0, 1] that is white noise over the object, at
// about one cell per texel of the map. Cells are fixed on the object, so the noise does not move from frame to frame.
// The two nearest power-of-two cell sizes are blended, and the blend's distribution is turned back into a uniform
// one, so the cells do not pop as the object moves nearer or farther.
float getHashedAlphaThreshold(float3 objectPosition)
{
    float maxDerivative = max(length(ddx(objectPosition)), length(ddy(objectPosition)));
    float pixelScale    = 1.0 / max(maxDerivative, 1e-8);
    float scaleLog      = log2(pixelScale);
    float2 scales       = float2(exp2(floor(scaleLog)), exp2(ceil(scaleLog)));
    float2 hashes       = float2(hashToUnit(scales.x * objectPosition), hashToUnit(scales.y * objectPosition));
    float blend         = frac(scaleLog);
    float x             = lerp(hashes.x, hashes.y, blend);
    float a             = max(min(blend, 1.0 - blend), 1e-6);
    float3 cases        = float3(x * x / (2.0 * a * (1.0 - a)), (x - 0.5 * a) / (1.0 - a), 1.0 - (1.0 - x) * (1.0 - x) / (2.0 * a * (1.0 - a)));
    float threshold     = x < 1.0 - a ? (x < a ? cases.x : cases.y) : cases.z;
    return clamp(threshold, 1e-6, 1.0);
}

// MASK keeps its cutoff in the map. BLEND keeps a share of the texels that follows its alpha, so the shadow filter's
// average gives a shadow as dense as the surface: faint glass casts a faint shadow, a leaf a full one.
[shader("fragment")]
void fragMask(MaskOutput input)
{
    GpuPtr<MaterialData> model = (*pc.scene).materialsPtr + input.materialIndex;
#if defined(RASM_PLAIN)
    // The MASK draws of plain materials (isPlain in gpuScene.cpp), which read one UV set and are never BLEND (P60).
    float alpha                = getBaseAlpha(model, input.uv0, input.uv0, input.uv0, input.vertexAlpha);
    float threshold            = (*model).alphaCutoff;
#else
    float alpha                = getBaseAlpha(model, input.uv0, input.uv1, input.uv2, input.vertexAlpha);
    float threshold            = (*model).alphaMode == AlphaMode.BLEND ? getHashedAlphaThreshold(input.objectPosition) : (*model).alphaCutoff;
#endif
    if (alpha < threshold)
        discard;
}
// clang-format on
