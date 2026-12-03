// clang-format off
#pragma once

#include "core.slang"
#include "lightClusters.slang"

// Decals (src/renderer/decals.cpp): oriented boxes that paint the opaque and MASK surfaces in them. shadePBR applies a
// pixel's decals after it samples the material and before f0, the bottom one first, so the topmost is painted last.

// What a decal changes of a pixel's material.
struct DecalSurface
{
    float3      baseColor;
    float       roughness;
    float       metallic;
    float       ao;
    float3      normal;         // the shading normal, after the material's normal map
};

// The surface's change of position across the pixel, which picks the decal textures' mips: it has no seams where the
// mesh's UVs have them, as it never looks at them.
struct DecalFootprint
{
    float3      position;       // render space
    float3      dx;             // ddx(position)
    float3      dy;
    float3      faceNormal;     // the surface's own normal (no normal map), facing the camera's side
    float       lodScale;       // 2^SceneData::textureLodBias, times the gradients
};

float4 sampleDecal(BindlessTexture texture, float2 uv, float2 dx, float2 dy)
{
    return texture.SampleGrad(uv, dx, dy);
}

// One decal on the surface: nothing outside its box, or where the fades leave nothing.
void applyDecal(GpuPtr<SceneData> scene, uint row, DecalFootprint footprint, inout DecalSurface surface)
{
    GpuPtr<Decal> decal        = (*scene).decalsPtr + row;
    float3 offset       = footprint.position - toRenderSpace(scene, (*decal).centerHigh, (*decal).centerLow);
    float3 rowX         = (*decal).rows[0];
    float3 rowY         = (*decal).rows[1];
    float3 rowZ         = (*decal).rows[2];
    float3 local        = float3(dot(rowX, offset), dot(rowY, offset), dot(rowZ, offset));
    if (any(abs(local) > 1.0))
        return;
    // The angle fade: the surface's normal against the box's Z, the axis it is projected along.
    float3 axisZ        = normalize(rowZ);
    float mask          = (*decal).opacity * saturate(dot(footprint.faceNormal, axisZ) * (*decal).angleScale + (*decal).angleOffset) *
                          saturate(length(footprint.position) * (*decal).fadeScale + (*decal).fadeOffset);
    if (mask <= 0.0)
        return;

    // x and y of the box are the image's: u to the right, v down from its top (+Y).
    float2 uv           = float2(local.x, -local.y) * 0.5 + 0.5;
    float2 uvDx         = float2(dot(rowX, footprint.dx), -dot(rowY, footprint.dx)) * (0.5 * footprint.lodScale);
    float2 uvDy         = float2(dot(rowX, footprint.dy), -dot(rowY, footprint.dy)) * (0.5 * footprint.lodScale);
    float4 color        = (*decal).tint;
    // Neighbouring pixels may be under different decals, so the textures' indices are not uniform (D3D12's GPU-based
    // validation stops on it; Vulkan's NonUniform rule is the same): getTextureNonUniform.
    uint albedo         = (*decal).albedo;
    if (hasTexture(albedo))
    {
        float4 texel    = sampleDecal(getTextureNonUniform(albedo), uv, uvDx, uvDy);
        color.rgb      *= texel.rgb;
        mask           *= texel.a;
    }
    surface.baseColor   = lerp(surface.baseColor, color.rgb, mask * color.a);

    uint orm            = (*decal).orm;
    if (hasTexture(orm))
    {
        float3 texel    = sampleDecal(getTextureNonUniform(orm), uv, uvDx, uvDy).rgb;
        float weight    = saturate(mask * (*decal).ormStrength);
        surface.ao      = lerp(surface.ao, surface.ao * texel.r, weight);
        surface.roughness = clamp(lerp(surface.roughness, texel.g, weight), 0.045, 1.0);
        surface.metallic = saturate(lerp(surface.metallic, texel.b, weight));
    }

    // The normal map in the box's frame: its X and Y, laid on the surface, are the tangent and the bitangent.
    uint normal         = (*decal).normal;
    if (hasTexture(normal))
    {
        float3 tangentNormal = sampleDecal(getTextureNonUniform(normal), uv, uvDx, uvDy).xyz * 2.0 - 1.0;
        if (((*decal).flags & DECAL_NORMAL_XY) != 0)
            tangentNormal.z = sqrt(saturate(1.0 - dot(tangentNormal.xy, tangentNormal.xy)));
        tangentNormal.xy *= (*decal).normalStrength;
        float3 n        = surface.normal;
        float3 t        = rowX - n * dot(n, rowX);
        float3 b        = rowY - n * dot(n, rowY);
        float tLength2  = dot(t, t);
        float bLength2  = dot(b, b);
        if (tLength2 > 1e-12 && bLength2 > 1e-12)
        {
            float3 decalNormal = normalize(t * rsqrt(tLength2) * tangentNormal.x + b * rsqrt(bLength2) * tangentNormal.y + n * tangentNormal.z);
            surface.normal = normalize(lerp(n, decalNormal, mask));
        }
    }
}

// The pixel's decals, the bottom one first: its cluster's list, or without clusters every decal of the scene.
void applyDecals(GpuPtr<SceneData> scene, float2 pixel, DecalFootprint footprint, inout DecalSurface surface)
{
    GpuPtr<uint32_t> decals    = (*scene).decalClustersPtr;
    if (notNull(decals))
    {
        float viewDepth = -mul((*scene).view, float4(footprint.position, 1.0)).z;
        int cluster     = getCluster(scene, pixel, viewDepth);
        if (cluster < 0)
            return;
        uint count      = min(decals[DECAL_COUNTS + cluster], MAX_CLUSTER_DECALS);
        uint list       = DECAL_LISTS + uint(cluster) * MAX_CLUSTER_DECALS;
        for (uint i = count; i > 0; --i)
            applyDecal(scene, decals[list + i - 1], footprint, surface);
    }
    else
    {
        for (uint i = (*scene).decalCount; i > 0; --i)
            applyDecal(scene, (*scene).sceneDecalsPtr[i - 1], footprint, surface);
    }
}
// clang-format on
