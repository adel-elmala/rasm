// clang-format off
#pragma once

#include "core.slang"
#include "cubeMap.slang"

// A 3x3 PCF with bilinear weights reads 4x4 texels, as four 2x2 gathers. These are the weights of gather (qx, qy)'s
// texels, in a gather's order: (x, y + 1), (x + 1, y + 1), (x + 1, y), (x, y). f is the lookup's place in its texel.
float4 getPcfWeights(float2 f, int qx, int qy)
{
    // Column (and row) weights of the 4x4 texels: the bilinear weights of 3x3 taps one texel apart, added up.
    float4 wx               = float4(1.0 - f.x, 1.0, 1.0, f.x);
    float4 wy               = float4(1.0 - f.y, 1.0, 1.0, f.y);
    float x0                = wx[2 * qx];
    float x1                = wx[2 * qx + 1];
    float y0                = wy[2 * qy];
    float y1                = wy[2 * qy + 1];
    return float4(x0 * y1, x1 * y1, x1 * y0, x0 * y0) / 9.0;
}

// The reversed-Z depth a cube face's projection gives a point at depth along the face's axis: clip z / clip w at view
// z = -depth.
float getCubeDepth(float4x4 faceProjection, float depth)
{
    return (faceProjection[2][3] - faceProjection[2][2] * depth) / depth;
}

// The lookup leaves the surface by about one texel of the map, in world units, so the surface does not shadow
// itself: along its normal, more where the light grazes it, and toward the light. A texel covers 2 / (row 0's length
// * size) at clip w 1: everywhere for an orthographic map, and at depth 1 from the light for a perspective one.
float3 offsetLookup(float3 worldPosition, float3 normal, float3 toLight, float NoL, float texelWorld)
{
    return worldPosition + normal * texelWorld * (1.0 + 2.0 * (1.0 - NoL)) + toLight * texelWorld;
}

// A cascade's part of the map that holds count of them, scale (xy) and start (zw) in UV: two in a row, and two rows from
// three cascades on, as getCascadeGrid and getCascadeCell (shadowCascades.cpp) lay them out.
float4 getCascadeTile(uint cascade, uint count)
{
    float2 scale            = float2(count > 1 ? 0.5 : 1.0, count > 2 ? 0.5 : 1.0);
    return float4(scale, float2(cascade % 2, cascade / 2) * scale);
}

#if defined(RASM_SOFT_SHADOWS)
// --- Soft shadows: a light with a size. Percentage-closer soft shadows (Fernando 2005): the texels around the lookup
// that are nearer the light are what blocks it. The farther they are from the surface, the wider the filter: the edge
// of a light's width times (surface - blocker) / blocker, or times (surface - blocker) for a directional light's angle.
// Only the RASM_SOFT_SHADOWS variants have it: the code alone costs the others 5 % of a frame.
// The taps lie on a spiral that each pixel turns its own way, so few of them leave fine noise and no bands. The search's
// lie closer together at its middle: it is as wide as the nearest caster could need, and a thin shadow must not fall
// between them.
static const uint  BLOCKER_TAPS         = 16;
static const uint  FILTER_TAPS          = 32;
static const float MIN_FILTER_TEXELS    = 1.5;      // the radius where the caster touches: as wide as the 3x3 filter
static const float MAX_FILTER_SHARE     = 0.04;     // of a tile's width: farther taps would miss what is between them (SOFT_SHADOW_SHARE in gpuScene.cpp)
static const float2x2 GOLDEN_TURN       = float2x2(-0.737369, -0.675490, 0.675490, -0.737369);

// A pixel's own turn of the spiral, with its frame's under TAA, which averages them (interleaved gradient noise).
float2 getSpiralStart(float2 pixel, float2 jitterPixels)
{
    float noise             = frac(52.9829189 * frac(dot(pixel + 37.0 * jitterPixels, float2(0.06711056, 0.00583715))));
    float angle             = 6.2831853 * noise;
    return float2(cos(angle), sin(angle));
}

// Bilinear weights of a gather's texels, in its order.
float4 getGatherWeights(float2 f)
{
    return float4((1.0 - f.x) * f.y, f.x * f.y, f.x * (1.0 - f.y), (1.0 - f.x) * (1.0 - f.y));
}

// How much the surface's depth in the map changes per texel, so a tap is compared with the surface under it, not with
// the lookup's own point. Only where that is nearer the light: what is farther from it than the lookup hides nothing, as
// the floor in front of a lit wall, which the wall's plane goes under. normal is the surface's.
float2 getDepthSlope(float4x4 shadowMatrix, float3 ndc, float w, float3 normal, float2 size)
{
    float3 t                = normalize(cross(normal, abs(normal.y) < 0.9 ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0)));
    float4 clipT            = mul(shadowMatrix, float4(t, 0.0));
    float4 clipB            = mul(shadowMatrix, float4(cross(normal, t), 0.0));
    float3 dT               = (clipT.xyz - ndc * clipT.w) / w;
    float3 dB               = (clipB.xyz - ndc * clipB.w) / w;
    float det               = dT.x * dB.y - dT.y * dB.x;
    // Seen from its edge by the light, a surface has no slope that a tap could follow. One of the two may point at the
    // light and have no length in the map, never both.
    float least             = 0.05 * max(dot(dT.xy, dT.xy), dot(dB.xy, dB.xy));
    det                     = abs(det) < least ? (det < 0.0 ? -least : least) : det;
    float2 slope            = float2(dT.z * dB.y - dB.z * dT.y, dB.z * dT.x - dT.z * dB.x) / det;
    return slope * float2(2.0, -2.0) / size;
}

// sampleShadowMap for a light with a size: texel and ndc are the lookup's place in its tile.
float sampleSoftShadowMap(BindlessRawTexture shadowMap, float4x4 shadowMatrix, float4 tile, float2 size, float2 texel, float3 ndc, float w, float texelWorld,
                          float3 normal, float lightSize, float2 spiral)
{
    float2 slope            = getDepthSlope(shadowMatrix, ndc, w, normal, size);
    float maxRadius         = MAX_FILTER_SHARE * size.x;
    // A perspective map's depth is b / distance - a; an orthographic one's grows evenly toward the light.
    bool perspective        = any(shadowMatrix[3].xyz != float3(0.0));
    float a                 = -dot(shadowMatrix[2].xyz, shadowMatrix[3].xyz);
    float b                 = shadowMatrix[2].w + a * shadowMatrix[3].w;
    float depthScale        = 1.0 / length(shadowMatrix[2].xyz);
    float texelsPerUnit     = 0.5 * lightSize / texelWorld;

    float radius            = perspective ? maxRadius : min(maxRadius, texelsPerUnit * (1.0 - ndc.z) * depthScale + 1.0);
    float blockers          = 0.0;
    float depthSum          = 0.0;
    float2 direction        = spiral;
    for (uint i = 0; i < BLOCKER_TAPS; ++i)
    {
        float2 offset       = direction * (radius * (float(i) + 0.25) / float(BLOCKER_TAPS));
        float2 corner       = clamp(floor(texel + offset) + 1.0, 1.0, size - 1.0);
        float4 occluder     = shadowMap.Gather(corner / size * tile.xy + tile.zw);
        float4 blocks       = float4(occluder > ndc.z + max(dot(slope, corner - 0.5 - texel), 0.0));
        blockers           += dot(blocks, float4(1.0));
        depthSum           += dot(blocks, occluder);
        direction           = mul(GOLDEN_TURN, direction);
    }
    if (blockers == 0.0)
        return 1.0;
    if (blockers == 4.0 * float(BLOCKER_TAPS))
        return 0.0;

    float blocker           = depthSum / blockers;
    float spread            = perspective ? max(w * (blocker + a) / b - 1.0, 0.0) : max(blocker - ndc.z, 0.0) * depthScale;
    radius                  = clamp(texelsPerUnit * spread, MIN_FILTER_TEXELS, maxRadius);
    float lit               = 0.0;
    for (uint i = 0; i < FILTER_TAPS; ++i)
    {
        float2 offset       = direction * (radius * sqrt((float(i) + 0.5) / float(FILTER_TAPS)));
        float2 base         = floor(texel + offset);
        float2 corner       = clamp(base + 1.0, 1.0, size - 1.0);
        float4 occluder     = shadowMap.Gather(corner / size * tile.xy + tile.zw);
        lit                += dot(float4(ndc.z + max(dot(slope, offset), 0.0) >= occluder), getGatherWeights(texel + offset - base));
        direction           = mul(GOLDEN_TURN, direction);
    }
    return lit / float(FILTER_TAPS);
}

// sampleShadowCube for a light with a size: face, st and depth are the lookup's place on its face, d the direction to it.
float sampleSoftShadowCube(BindlessCubeTexture shadowCube, float4x4 faceProjection, uint face, float2 st, float3 d, float depth, float size, float texelWorld,
                           float3 normal, float lightSize, float2 spiral)
{
    float a                 = faceProjection[2][2];
    float b                 = faceProjection[2][3];
    float radius            = MAX_FILTER_SHARE * size;
    float plane             = dot(normal, d);
    float blockers          = 0.0;
    float depthSum          = 0.0;
    float lit               = 0.0;
    float2 direction        = spiral;
    for (uint i = 0; i < BLOCKER_TAPS + FILTER_TAPS; ++i)
    {
        bool search         = i < BLOCKER_TAPS;
        if (i == BLOCKER_TAPS)
        {
            if (blockers == 0.0)
                return 1.0;
            if (blockers == 4.0 * float(BLOCKER_TAPS))
                return 0.0;
            float spread    = max(depth * (depthSum / blockers + a) / b - 1.0, 0.0);
            radius          = clamp(0.5 * lightSize / texelWorld * spread, MIN_FILTER_TEXELS, radius);
        }
        float share         = search ? (float(i) + 0.25) / float(BLOCKER_TAPS) : sqrt((float(i - BLOCKER_TAPS) + 0.5) / float(FILTER_TAPS));
        float2 tap          = (st + direction * (radius * share / size)) * 2.0 - 1.0;
        float3 r            = CUBE_FORWARD[face] + CUBE_S[face] * tap.x + CUBE_T[face] * tap.y;
        // The tap may lie on the next face. The surface's plane is at r times along (behind the light: nowhere), and only
        // what is nearer the light than the lookup can hide it, as in getDepthSlope.
        float facing        = dot(normal, r);
        float along         = plane / (abs(facing) < 1e-4 ? -1e-4 : facing);
        r                  *= along > 0.0 ? clamp(along, 0.5 * depth, depth) : depth;
        uint tapFace        = getCubeFace(r);
        float tapDepth      = dot(r, CUBE_FORWARD[tapFace]);
        float tapZ          = getCubeDepth(faceProjection, tapDepth);
        float2 texel        = (float2(dot(r, CUBE_S[tapFace]), dot(r, CUBE_T[tapFace])) / tapDepth * 0.5 + 0.5) * size - 0.5;
        float2 base         = floor(texel);
        float2 corner       = (base + 1.0) / size * 2.0 - 1.0;
        float4 occluder     = shadowCube.Gather(CUBE_FORWARD[tapFace] + CUBE_S[tapFace] * corner.x + CUBE_T[tapFace] * corner.y);
        if (search)
        {
            float4 blocks   = float4(occluder > tapZ);
            blockers       += dot(blocks, float4(1.0));
            depthSum       += dot(blocks, occluder);
        }
        else
            lit            += dot(float4(tapZ >= occluder), getGatherWeights(texel - base));
        direction           = mul(GOLDEN_TURN, direction);
    }
    return lit / float(FILTER_TAPS);
}
#endif

// How much of the light reaches worldPosition in a tile of a 2D map (a cascade, or a spot light's whole map): 1 lit, 0
// in shadow, -1 outside the tile. The map was drawn with reversed-Z, so a texel nearer the light holds a larger depth.
// lightSize is SceneData::shadowLightSizes', above 0 for a soft shadow.
float sampleShadowMap(BindlessRawTexture shadowMap, float4x4 shadowMatrix, float4 tile, float3 worldPosition, float3 normal, float3 toLight, float lightSize, float2 spiral)
{
    uint width, height;
    shadowMap.GetDimensions(width, height);

    float NoL               = saturate(dot(normal, toLight));
    float w                 = mul(shadowMatrix, float4(worldPosition, 1.0)).w;
    float2 size             = float2(width, height) * tile.xy;
    float texelWorld        = 2.0 * w / (length(shadowMatrix[0].xyz) * size.x);
    float4 clip             = mul(shadowMatrix, float4(offsetLookup(worldPosition, normal, toLight, NoL, texelWorld), 1.0));
    float3 ndc              = clip.xyz / clip.w;
    if (clip.w <= 0.0 || any(abs(ndc.xy) > 1.0) || ndc.z < 0.0 || ndc.z > 1.0)
        return -1.0;

    // Clip space is Y-up and v = 0 is the map's top row, as in every RASM target.
    float2 texel            = float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5) * size - 0.5;
#if defined(RASM_SOFT_SHADOWS)
    if (lightSize > 0.0)
        return sampleSoftShadowMap(shadowMap, shadowMatrix, tile, size, texel, ndc, clip.w, texelWorld, normal, lightSize, spiral);
#endif

    float2 base             = floor(texel);
    float lit               = 0.0;
    DXIL_UNROLL
    for (int qy = 0; qy < 2; ++qy)
    {
        DXIL_UNROLL
        for (int qx = 0; qx < 2; ++qx)
        {
            // The corner shared by texels base - 1 + 2q and base + 2q: the gather reads those 2x2, clamped to
            // the map's tile.
            float2 corner   = clamp(base + float2(2 * qx, 2 * qy), 1.0, size - 1.0);
            float4 occluder = shadowMap.Gather(corner / size * tile.xy + tile.zw);
            lit            += dot(float4(ndc.z >= occluder), getPcfWeights(texel - base, qx, qy));
        }
    }
    return lit;
}

// How much of a point light at lightPosition reaches worldPosition, from its cube: 1 lit, 0 in shadow. Every face
// has the same 90° projection, whose depth along the face's axis is the lookup's depth. The PCF works on the face of
// the lookup like a 2D map's, and its gathers turn the texels' corners back into directions, so a gather on a face's
// edge reads the next face's texels (Vulkan cube sampling is seamless). Those hold the depth along the next face's
// axis, so each gather compares with the lookup's depth along the axis of the face it reads.
float sampleShadowCube(BindlessCubeTexture shadowCube, float4x4 faceProjection, float3 lightPosition, float3 worldPosition, float3 normal, float lightSize, float2 spiral)
{
    uint width, height;
    shadowCube.GetDimensions(width, height);

    float3 toLight          = normalize(lightPosition - worldPosition);
    float NoL               = saturate(dot(normal, toLight));
    float3 d                = worldPosition - lightPosition;
    float texelWorld        = 2.0 * max(abs(d.x), max(abs(d.y), abs(d.z))) / (faceProjection[0][0] * float(width));
    d                       = offsetLookup(worldPosition, normal, toLight, NoL, texelWorld) - lightPosition;

    uint face               = getCubeFace(d);
    float depth             = dot(d, CUBE_FORWARD[face]);
    float z                 = getCubeDepth(faceProjection, depth);
    if (z < 0.0 || z > 1.0)
        return 1.0;

    float size              = float(width);
    float2 st               = (float2(dot(d, CUBE_S[face]), dot(d, CUBE_T[face])) / depth) * 0.5 + 0.5;
#if defined(RASM_SOFT_SHADOWS)
    if (lightSize > 0.0)
        return sampleSoftShadowCube(shadowCube, faceProjection, face, st, d, depth, size, texelWorld, normal, lightSize, spiral);
#endif

    float2 texel            = st * size - 0.5;
    float2 base             = floor(texel);
    float lit               = 0.0;
    DXIL_UNROLL
    for (int qy = 0; qy < 2; ++qy)
    {
        DXIL_UNROLL
        for (int qx = 0; qx < 2; ++qx)
        {
            float2 corner   = (base + float2(2 * qx, 2 * qy)) / size;
            float3 r        = CUBE_FORWARD[face] + CUBE_S[face] * (corner.x * 2.0 - 1.0) + CUBE_T[face] * (corner.y * 2.0 - 1.0);
            float4 occluder = shadowCube.Gather(r);
            float gatherZ   = getCubeDepth(faceProjection, max(dot(d, CUBE_FORWARD[getCubeFace(r)]), 1e-6));
            lit            += dot(float4(gatherZ >= occluder), getPcfWeights(texel - base, qx, qy));
        }
    }
    return lit;
}

// How much of a shadowed light reaches worldPosition: 1 lit, 0 in shadow. Every index into the textures is a constant
// element of the scene data, the same for every pixel of the draw.
// - A directional light's first cascade whose split is beyond the fragment's view depth holds it. Past the last split
//   it is lit, faded over the last tenth of the distance so the shadow does not end in a line.
// - A spot light has one perspective map; outside it the light is not shadowed.
// - A point light has a cube.
// lightSize and pixel are for soft shadows (sampleSoftShadowMap).
float sampleShadow(GpuPtr<SceneData> scene, Light light, ShadowedLight shadowed, float lightSize, float2 pixel, float3 worldPosition, float3 normal)
{
    uint first              = shadowed.firstMap;
    float2 spiral           = float2(0.0);
#if defined(RASM_SOFT_SHADOWS)
    if (lightSize > 0.0)
        spiral              = getSpiralStart(pixel, (*scene).jitter * float2((*scene).viewportWidth, (*scene).viewportHeight));
#endif

    if (light.type == LightType.POINT)
    {
        ShadowMap map       = loadArrayField(scene, shadowMaps, SCENE_SHADOW_MAPS_OFFSET, first, ShadowMap);
        return sampleShadowCube(getCubeTexture(map.texture), map.matrix, light.position, worldPosition, normal, lightSize, spiral);
    }
    if (light.type == LightType.SPOT)
    {
        ShadowMap map       = loadArrayField(scene, shadowMaps, SCENE_SHADOW_MAPS_OFFSET, first, ShadowMap);
        float lit           = sampleShadowMap(getRawTexture(map.texture), map.matrix, getCascadeTile(0, 1), worldPosition, normal, normalize(light.position - worldPosition), lightSize, spiral);
        return lit < 0.0 ? 1.0 : lit;
    }

    float3 toLight          = normalize(-light.direction);
    float viewDepth         = -mul((*scene).view, float4(worldPosition, 1.0)).z;
    uint count              = shadowed.mapCount;
    float distance          = loadArrayField(scene, shadowMaps, SCENE_SHADOW_MAPS_OFFSET, first + count - 1, ShadowMap).split;
    // One texture holds every cascade, so its index is the first map's, the same for every pixel of the draw.
    BindlessRawTexture cascades = getRawTexture(loadArrayField(scene, shadowMaps, SCENE_SHADOW_MAPS_OFFSET, first, ShadowMap).texture);
    uint cascade            = 0;
    while (cascade < count && viewDepth > loadArrayField(scene, shadowMaps, SCENE_SHADOW_MAPS_OFFSET, first + cascade, ShadowMap).split)
        ++cascade;
    // The offset can push the lookup off a cascade's edge; the next cascade is bigger and holds it.
    for (; cascade < count; ++cascade)
    {
        ShadowMap map       = loadArrayField(scene, shadowMaps, SCENE_SHADOW_MAPS_OFFSET, first + cascade, ShadowMap);
        float lit           = sampleShadowMap(cascades, map.matrix, getCascadeTile(cascade, count), worldPosition, normal, toLight, lightSize, spiral);
        if (lit >= 0.0)
            return lerp(lit, 1.0, saturate((viewDepth - 0.9 * distance) / (0.1 * distance)));
    }
    return 1.0;
}
// clang-format on
