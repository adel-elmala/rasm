// clang-format off
#pragma once

#include "core.slang"

// The shadows in the environment's light (src/renderer/environmentShadow.cpp): a grid of cells around the camera, each
// with the share of all directions that reach the surroundings from it and how far their mean leans to one side. The
// environment shadow pass (passes/environmentShadow.slang) fills it, the surfaces' shaders read it here.

static const uint   ENVIRONMENT_GRID_CELLS      = 64;       // on each axis. Must match src/renderer/environmentShadow.h.
static const float  ENVIRONMENT_GRID_FADE       = 8.0;      // cells at the grid's border over which the shadow ends
static const float  ENVIRONMENT_BOUNCE          = 0.5;      // the share of its light that a surface sends on
static const float  ENVIRONMENT_CONE_SHARPNESS  = 3.0;      // how fast a mirror's share falls outside the open cone: to 0 over 1 / 3 of cosine
static const float  ENVIRONMENT_GRID_OFFSET     = 1.0;      // cells the lookup moves off the surface, out of what it belongs to

// A world cell's place in the grid's buffers. The grid wraps, so a cell keeps its place while the camera moves.
uint getEnvironmentCellIndex(int3 cell)
{
    uint3 wrapped = uint3(cell) & (ENVIRONMENT_GRID_CELLS - 1);
    return (wrapped.z * ENVIRONMENT_GRID_CELLS + wrapped.y) * ENVIRONMENT_GRID_CELLS + wrapped.x;
}

// x: the share of open directions. yzw: the sum of them over the number of all directions; half a sphere that is open has
// a length of 0.25 there, the largest possible.
uint packOpenness(float4 openness)
{
    uint4 bytes = uint4(saturate(float4(openness.x, openness.yzw * 2.0 + 0.5)) * 255.0 + 0.5);
    return bytes.x | bytes.y << 8 | bytes.z << 16 | bytes.w << 24;
}

float4 unpackOpenness(uint packed)
{
    float4 value = float4(float(packed & 255), float((packed >> 8) & 255), float((packed >> 16) & 255), float(packed >> 24)) / 255.0;
    return float4(value.x, (value.yzw - 128.0 / 255.0) * 0.5);
}

// The openness at a surface: the mean of the eight cells around a point in front of it. Cells behind the surface count
// next to nothing, as they see the other side of the wall. position is in render space.
float4 getOpenness(GpuPtr<EnvironmentGrid> grid, float3 position, float3 normal)
{
    float3 surface      = (position - (*grid).corner) / (*grid).cellSize;
    float3 lookup       = surface + normal * ENVIRONMENT_GRID_OFFSET - 0.5;
    int3 first          = (*grid).firstCell;
    GpuPtr<uint32_t> cells = (*grid).cells;
    int3 base           = int3(floor(lookup));
    float3 f            = lookup - float3(base);
    float4 sum          = float4(0.0);
    float weights       = 0.0;
    DXIL_UNROLL
    for (int i = 0; i < 8; ++i)
    {
        int3 offset     = int3(i & 1, (i >> 1) & 1, i >> 2);
        int3 cell       = clamp(base + offset, int3(0), int3(ENVIRONMENT_GRID_CELLS - 1));
        float3 share    = lerp(1.0 - f, f, float3(offset));
        float front     = saturate(dot(float3(cell) + 0.5 - surface, normal) + 0.25) + 0.01;
        float weight    = (share.x * share.y * share.z + 1e-4) * front;
        sum             += unpackOpenness(cells[getEnvironmentCellIndex(first + cell)]) * weight;
        weights         += weight;
    }
    float3 border       = min(lookup, float(ENVIRONMENT_GRID_CELLS - 1) - lookup);
    float inside        = saturate(min(border.x, min(border.y, border.z)) / ENVIRONMENT_GRID_FADE);
    return lerp(float4(1.0, 0.0, 0.0, 0.0), sum / weights, inside);
}

// The shares of the environment's diffuse light and of its reflection that arrive at a surface (x, y).
//
// Diffuse: the openness is a smooth function over the directions, its first two bands: a + 3 dot(b, d). Under the cosine
// of a surface its second band has two thirds of that. What hides the light is lit too: with a mean openness a around it
// and half of the light sent on at every bounce, the bounces add up to a / (1 - 0.5 (1 - a)).
//
// A mirror looks at one direction, and a smooth function is too soft for it: it would darken the sky low over an open
// field. So the open part is taken for a cone around b. One with the share a has its edge at the cosine 1 - 2 a, and its b is
// a (1 - a) long. A reflection inside the cone arrives whole, and 20 degrees outside of it nothing does. A shorter b says
// that the openings lie on several sides, for which the smooth function is the better guess. A rough surface reflects as a
// diffuse one.
float2 getEnvironmentShadow(GpuPtr<SceneData> scene, float3 position, float3 surfaceNormal, float3 normal, float3 reflected, float roughness)
{
    GpuPtr<EnvironmentGrid> grid = (*scene).environmentGridPtr;
    if (isNull(grid))
        return float2(1.0);
    float4 openness     = getOpenness(grid, position, surfaceNormal);
    float open          = openness.x;
    float3 lean         = openness.yzw;
    float diffuse       = saturate(open + 2.0 * dot(lean, normal));
    float leanLength    = max(length(lean), 1e-4);
    float oneSide       = saturate(leanLength / max(open * (1.0 - open), 1e-3));
    float cone          = saturate(1.0 + ENVIRONMENT_CONE_SHARPNESS * (dot(lean, reflected) / leanLength - (1.0 - 2.0 * open)));
    float mirror        = lerp(saturate(open + 3.0 * dot(lean, reflected)), cone, oneSide * oneSide);
    float bounced       = ENVIRONMENT_BOUNCE * open / (1.0 - ENVIRONMENT_BOUNCE * (1.0 - open));
    float2 shares       = float2(lerp(bounced, 1.0, diffuse), lerp(mirror, diffuse, roughness * roughness));
    return lerp(float2(1.0), shares, (*grid).strength);
}
// clang-format on
