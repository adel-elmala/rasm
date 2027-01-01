// clang-format off
#pragma once

#include "core.slang"
#include "environment.slang"

// Fog by distance and height: the share of a surface's light that arrives through the air, and the light the air adds.
// The density is fogDensity * exp(-fogFalloff * height), which has an exact integral along a straight ray, so a pixel
// costs no steps. Only the RASM_FOG variants include it (docs/guides/fog.html).

// The fog between the camera and a place offset meters from it: the integral of its density. With x, how much thinner
// the end of the ray is in powers of e, the mean along it is (start - end) / x.
float getFogDepth(GpuPtr<SceneData> scene, float3 offset)
{
    float camera    = (*scene).fogFalloff * (*scene).fogHeight;
    float x         = (*scene).fogFalloff * dot(offset, (*scene).fogUp);
    // Deep under the base height the exponent would overflow; the air is opaque long before.
    float start     = exp(min(-camera, 80.0));
    float end       = exp(min(-camera - x, 80.0));
    // A level ray divides 0 by 0: there the series of the same mean.
    float mean      = abs(x) < 0.01 ? start * (1.0 - 0.5 * x) : (start - end) / x;
    return (*scene).fogDensity * length(offset) * mean;
}

// The fog between the camera and the sky in a direction: what is left above, or no end to it on a ray that does not rise.
float getSkyFogDepth(GpuPtr<SceneData> scene, float3 direction)
{
    float rise      = (*scene).fogFalloff * dot(direction, (*scene).fogUp);
    float start     = exp(min(-(*scene).fogFalloff * (*scene).fogHeight, 80.0));
    return rise > 0.0 ? (*scene).fogDensity * start / rise : 1e6;
}

// The light the fog sends to the camera in a direction, where it is thick: the environment's, blurred as the light that
// was scattered is, and the sun's. A ray that looks down still sees the sky's light, not the dark half under the horizon.
float3 getFogLight(GpuPtr<SceneData> scene, float3 direction)
{
    if ((*scene).fogFromSky == 0)
        return (*scene).fogColor;
    float3 d        = toEnvironment(direction, (*scene).environmentRotation, (*scene).environmentOrientation);
    d.y             = max(d.y, 0.1);
    float lod       = 0.5 * float((*scene).environmentSpecularMips - 1);
    float3 sky      = getCubeTexture((*scene).environmentSpecular).SampleLevel(d, lod).rgb * (*scene).environmentIntensity;
    // Drops send most of the sun's light nearly straight on (Henyey and Greenstein 1941, g = 0.5), and what was scattered
    // again and again goes to all sides alike: the 1. Toward the sun the fog is 6 times as bright as away from it.
    float cosine    = dot(direction, (*scene).fogSunDirection);
    float phase     = 1.0 + 0.75 / pow(1.25 - cosine, 1.5);
    return (sky + (*scene).fogSunLight * phase) * (*scene).fogColor;
}

// A surface's light seen through the fog. addedLight is how much of the fog's own light goes with it: 1 for an opaque
// surface, its alpha for a premultiplied one (the rest comes with what is behind it), 0 for one that only adds light.
float3 applyFog(GpuPtr<SceneData> scene, float3 color, float3 offset, float addedLight)
{
    float share     = exp(-getFogDepth(scene, offset));
    return color * share + getFogLight(scene, normalize(offset)) * ((1.0 - share) * addedLight);
}

// clang-format on
