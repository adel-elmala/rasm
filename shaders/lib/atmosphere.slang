// clang-format off
#pragma once

#include "gpuPtr.slang"

// The air of a planet like the Earth, after Hillaire, "A Scalable and Production Ready Sky and Atmosphere Rendering
// Technique" (2020). Lengths are in km. A height is above the ground, and every distance is found from it and never from
// the radius squared, whose float is 2 km wide. src/scene/sky.cpp has the same numbers for getSunColor.
static const float  ATMOSPHERE_PI       = 3.14159265359;
static const float  GROUND_RADIUS       = 6360.0;
static const float  AIR_HEIGHT          = 100.0;
static const float  MIN_HEIGHT          = 0.001;
static const float  SUN_RADIUS          = 0.004675;                     // radians: half of the sun's 0.54 degrees
static const float  MIE_G               = 0.8;                          // how far dust scatters forward

static const uint2  TRANSMITTANCE_SIZE  = uint2(256, 64);
static const uint2  SCATTERING_SIZE     = uint2(32, 33);                // 32 heights, then a row of the sky's light on the ground
static const uint2  SKY_VIEW_SIZE       = uint2(192, 128);

// Must match gfx::SkyParams in src/renderer/uberMaterialTypes.h; validateRasmStructs checks it by name.
struct SkyParams
{
    float3      sunDirection;       // to the sun, +Y up
    float       sunIntensity;
    float3      groundColor;
    float       height;             // of the viewer
    float       haze;
    uint        transmittance;      // bindless: what is left of light after its way out of the air
    uint        scattering;         // bindless: the light that was scattered more than once
    uint        skyView;            // bindless: the sky around the viewer
};

struct Medium
{
    float3      rayleigh;           // scattered by the air's molecules, per km
    float       mie;                // scattered by dust and water
    float3      extinction;         // all that leaves the ray
};

Medium getMedium(float height, float haze)
{
    float molecules     = exp(-height / 8.0);
    float dust          = haze * exp(-height / 1.2);
    float ozone         = max(1.0 - abs(height - 25.0) / 15.0, 0.0);
    Medium medium;
    medium.rayleigh     = float3(5.802e-3, 13.558e-3, 33.1e-3) * molecules;
    medium.mie          = 3.996e-3 * dust;
    medium.extinction   = medium.rayleigh + 4.44e-3 * dust + float3(0.650e-3, 1.881e-3, 0.085e-3) * ozone;
    return medium;
}

// The height after going t km from height along a ray whose cosine to the up axis is up.
float getHeightAlong(float height, float up, float t)
{
    float squared = height * (2.0 * GROUND_RADIUS + height) + t * (t + 2.0 * (GROUND_RADIUS + height) * up);
    return max(squared / (sqrt(squared + GROUND_RADIUS * GROUND_RADIUS) + GROUND_RADIUS), 0.0);
}

// The cosine to the up axis at which a ray from height just touches the ground.
float getHorizonCosine(float height)
{
    return -sqrt(height * (2.0 * GROUND_RADIUS + height)) / (GROUND_RADIUS + height);
}

// The distance along the ray to the sphere at sphereHeight: the near hit or the far one, negative without one.
float getSphereDistance(float height, float up, float sphereHeight, bool nearHit)
{
    float b = (GROUND_RADIUS + height) * up;
    float c = (height - sphereHeight) * (2.0 * GROUND_RADIUS + height + sphereHeight);
    float d = b * b - c;
    if (d < 0.0)
        return -1.0;
    // The two roots without the difference of two near numbers.
    float q = b >= 0.0 ? -b - sqrt(d) : -b + sqrt(d);
    float other = q == 0.0 ? 0.0 : c / q;
    return nearHit ? min(q, other) : max(q, other);
}

// A table's texel centers hold its ends, so 0 and 1 are at the centers of the first and the last texel.
float toTexelRange(float u, float size) { return (u * (size - 1.0) + 0.5) / size; }

// The transmittance table by height and by the distance to the top of the air (Bruneton 2008), which gives the horizon's
// long rays their share of it.
float2 getTransmittanceUV(float height, float up)
{
    float farHorizon    = sqrt(AIR_HEIGHT * (2.0 * GROUND_RADIUS + AIR_HEIGHT));
    float toHorizon     = sqrt(height * (2.0 * GROUND_RADIUS + height));
    float distance      = getSphereDistance(height, up, AIR_HEIGHT, false);
    float shortest      = AIR_HEIGHT - height;
    float longest       = toHorizon + farHorizon;
    return float2(toTexelRange(saturate((distance - shortest) / (longest - shortest)), float(TRANSMITTANCE_SIZE.x)),
                  toTexelRange(toHorizon / farHorizon, float(TRANSMITTANCE_SIZE.y)));
}

// The sun's light left at a height, with the part of its disk that is over the horizon.
float3 getSunLight(BindlessTexture transmittance, float height, float sunUp)
{
    height          = clamp(height, MIN_HEIGHT, AIR_HEIGHT);
    float horizon   = getHorizonCosine(height);
    // Near the horizon a cosine changes as the angle does, and elsewhere all of the disk is on one side.
    float visible   = smoothstep(-SUN_RADIUS, SUN_RADIUS, sunUp - horizon);
    return transmittance.SampleLevel(getTransmittanceUV(height, max(sunUp, horizon)), 0.0).rgb * visible;
}

// The table of light scattered more than once, by the sun's height across and the height in the air down.
float2 getScatteringUV(float height, float sunUp)
{
    float row = saturate(height / AIR_HEIGHT) * float(SCATTERING_SIZE.y - 2);
    return float2(toTexelRange(saturate(sunUp * 0.5 + 0.5), float(SCATTERING_SIZE.x)), (row + 0.5) / float(SCATTERING_SIZE.y));
}

float2 getGroundLightUV(float sunUp)
{
    return float2(toTexelRange(saturate(sunUp * 0.5 + 0.5), float(SCATTERING_SIZE.x)), (float(SCATTERING_SIZE.y) - 0.5) / float(SCATTERING_SIZE.y));
}

// The sky table: across, the turn from the sun's side to the far side (the sky is the same on both), and down, the angle
// from straight up. Both are bent so that the texels crowd around the sun and around the horizon, which stays sharp.
float2 getSkyViewUV(float3 direction, float3 sunDirection, float horizonAngle)
{
    float angle     = acos(clamp(direction.y, -1.0, 1.0));
    float v         = angle < horizonAngle ? 0.5 - 0.5 * sqrt(1.0 - angle / horizonAngle)
                                           : 0.5 + 0.5 * sqrt((angle - horizonAngle) / (ATMOSPHERE_PI - horizonAngle));
    // The half above the horizon and the half below never mix.
    float halfRows  = float(SKY_VIEW_SIZE.y) * 0.5;
    v               = v < 0.5 ? toTexelRange(saturate(v * 2.0), halfRows) * 0.5 : 0.5 + toTexelRange(saturate(v * 2.0 - 1.0), halfRows) * 0.5;
    float2 flatView = direction.xz;
    float2 flatSun  = sunDirection.xz;
    float lengths   = length(flatView) * length(flatSun);
    float turn      = lengths > 1e-6 ? clamp(dot(flatView, flatSun) / lengths, -1.0, 1.0) : 1.0;
    return float2(toTexelRange(sqrt(0.5 - 0.5 * turn), float(SKY_VIEW_SIZE.x)), v);
}

// The same, backward: the cosine of the turn from the sun, and the angle from straight up.
float2 getSkyViewAngles(uint2 texel, float horizonAngle)
{
    float u         = float(texel.x) / float(SKY_VIEW_SIZE.x - 1);
    uint halfRows   = SKY_VIEW_SIZE.y / 2;
    bool above      = texel.y < halfRows;
    float v         = float(above ? texel.y : texel.y - halfRows) / float(halfRows - 1);
    float angle     = above ? horizonAngle * (1.0 - (1.0 - v) * (1.0 - v)) : horizonAngle + (ATMOSPHERE_PI - horizonAngle) * v * v;
    return float2(1.0 - 2.0 * u * u, angle);
}

// clang-format on
