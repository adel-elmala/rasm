// clang-format off
// The sky's bake (src/renderer/environmentBake.cpp): three small tables, each from the one before, and then the cube that
// passes/environment.slang filters into the light of the scene. Compute only, once for each change of the sky. Each
// thread writes one texel.

#include "atmosphere.slang"
#include "cubeMap.slang"

// Must match gfx::SkyPushConstants in src/renderer/uberMaterialTypes.h; validateRasmStructs checks it by name.
struct SkyPushConstants
{
    GpuPtr<SkyParams>   params;
    uint32_t            target;     // storage slot of the table to write
    uint32_t            size;       // the cube's width
};

[[vk::push_constant]]
ConstantBuffer<SkyPushConstants> pc;

static const uint   SKY_STEPS           = 32;
static const uint   SCATTERING_STEPS    = 20;
static const uint   TRANSMITTANCE_STEPS = 40;
static const uint   SCATTERING_SIDE     = 8;        // directions per side of the sphere's square: 64 in all

static const float  MAX_HALF            = 65504.0;  // the tables' half floats: a brighter value would be infinite, and spread through the filters

struct March
{
    float3      light;              // what comes out of the ray's start, for a sun of 1
    float3      share;              // of light that is 1 everywhere, what the air along the ray scatters towards its start
};

// The sun's light that the air along a ray sends to its start, and the ground's at its end. isotropic: the first
// scattering alone, the same to every side, for the table of the later ones. ground: the ray ends on the ground, which the
// caller says, since right at the horizon the direction's float can't.
March march(SkyParams params, float height, float3 direction, bool ground, float3 sunDirection, uint steps, bool isotropic)
{
    March result    = { float3(0.0), float3(0.0) };
    float up        = direction.y;
    float start     = height > AIR_HEIGHT ? getSphereDistance(height, up, AIR_HEIGHT, true) : 0.0;
    float end       = getSphereDistance(height, up, ground ? 0.0 : AIR_HEIGHT, ground);
    // A ray that the float lets just miss the ground ends where it comes closest.
    if (ground && end < 0.0)
        end         = -(GROUND_RADIUS + height) * up;
    if (start < 0.0 || end <= start)
        return result;

    float cosine    = dot(direction, sunDirection);
    float rayleigh  = 3.0 / (16.0 * ATMOSPHERE_PI) * (1.0 + cosine * cosine);
    // Cornette and Shanks 1992: most of what dust scatters goes on nearly straight, the glow around the sun.
    float g2        = MIE_G * MIE_G;
    float mie       = 3.0 / (8.0 * ATMOSPHERE_PI) * (1.0 - g2) * (1.0 + cosine * cosine) / ((2.0 + g2) * pow(1.0 + g2 - 2.0 * MIE_G * cosine, 1.5));
    if (isotropic)
    {
        rayleigh    = 1.0 / (4.0 * ATMOSPHERE_PI);
        mie         = rayleigh;
    }

    float radius    = GROUND_RADIUS + height;
    float3 through  = float3(1.0);
    for (uint i = 0; i < steps; ++i)
    {
        // Short steps near the viewer, where the air is thick for a viewer on the ground.
        float from      = float(i) / float(steps);
        float to        = float(i + 1) / float(steps);
        float t         = start + (end - start) * 0.5 * (from * from + to * to);
        float stepSize  = (end - start) * (to * to - from * from);
        float there     = getHeightAlong(height, up, t);
        float sunUp     = (sunDirection.y * radius + t * cosine) / (GROUND_RADIUS + there);
        Medium medium   = getMedium(there, params.haze);
        float3 both     = medium.rayleigh + medium.mie;
        float3 source   = getSunLight(getTexture(params.transmittance), there, sunUp) * (medium.rayleigh * rayleigh + medium.mie * mie);
        if (!isotropic)
            source     += both * getTexture(params.scattering).SampleLevel(getScatteringUV(there, sunUp), 0.0).rgb;
        // The step's light, dimmed on its way through the step itself.
        float3 passed   = exp(-medium.extinction * stepSize);
        float3 reached  = through * (1.0 - passed) / max(medium.extinction, 1e-9);
        result.light   += reached * source;
        result.share   += reached * both;
        through        *= passed;
    }
    if (ground)
    {
        float sunUp     = (sunDirection.y * radius + end * cosine) / GROUND_RADIUS;
        float3 light    = getSunLight(getTexture(params.transmittance), 0.0, sunUp) * max(sunUp, 0.0);
        if (!isotropic)
            light      += getTexture(params.scattering).SampleLevel(getGroundLightUV(sunUp), 0.0).rgb;
        result.light   += through * light * params.groundColor / ATMOSPHERE_PI;
    }
    return result;
}

// What is left of a ray's light between each height and the top of the air, in each direction that misses the ground.
[shader("compute")]
[numthreads(8, 8, 1)]
void transmittanceMain(uint3 id : SV_DispatchThreadID)
{
    SkyParams params    = *pc.params;
    float2 uv           = float2(id.xy) / float2(TRANSMITTANCE_SIZE - 1);
    // getTransmittanceUV, backward.
    float farHorizon    = sqrt(AIR_HEIGHT * (2.0 * GROUND_RADIUS + AIR_HEIGHT));
    float toHorizon     = farHorizon * uv.y;
    float height        = toHorizon * toHorizon / (sqrt(toHorizon * toHorizon + GROUND_RADIUS * GROUND_RADIUS) + GROUND_RADIUS);
    float shortest      = AIR_HEIGHT - height;
    float distance      = shortest + uv.x * (toHorizon + farHorizon - shortest);
    float up            = distance <= 0.0 ? 1.0 : (farHorizon * farHorizon - toHorizon * toHorizon - distance * distance) / (2.0 * (GROUND_RADIUS + height) * distance);
    up                  = clamp(up, -1.0, 1.0);

    float3 depth        = float3(0.0);
    for (uint i = 0; i < TRANSMITTANCE_STEPS; ++i)
    {
        // Short steps near the start, as in march: the dust is in the lowest 1.2 km.
        float from      = float(i) / float(TRANSMITTANCE_STEPS);
        float to        = float(i + 1) / float(TRANSMITTANCE_STEPS);
        depth          += getMedium(getHeightAlong(height, up, distance * 0.5 * (from * from + to * to)), params.haze).extinction * (distance * (to * to - from * from));
    }
    getStorageImage(pc.target)[uint3(id.xy, 0)] = float4(exp(-depth), 1.0);
}

// The light at a height that was scattered twice or more, for a sun of 1. After two times it comes from everywhere about
// alike, so each next time gives the same share of the one before, and all of them add up to a geometric series. The last
// row has the whole sky's light on the ground instead.
[shader("compute")]
[numthreads(8, 8, 1)]
void scatteringMain(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= SCATTERING_SIZE.x || id.y >= SCATTERING_SIZE.y)
        return;
    SkyParams params    = *pc.params;
    bool groundRow      = id.y == SCATTERING_SIZE.y - 1;
    float sunUp         = float(id.x) / float(SCATTERING_SIZE.x - 1) * 2.0 - 1.0;
    float height        = groundRow ? MIN_HEIGHT : clamp(AIR_HEIGHT * float(id.y) / float(SCATTERING_SIZE.y - 2), MIN_HEIGHT, AIR_HEIGHT - MIN_HEIGHT);
    float3 sunDirection = float3(sqrt(max(1.0 - sunUp * sunUp, 0.0)), sunUp, 0.0);

    float3 light        = float3(0.0);
    float3 share        = float3(0.0);
    float3 onGround     = float3(0.0);
    const float count   = float(SCATTERING_SIDE * SCATTERING_SIDE);
    for (uint i = 0; i < SCATTERING_SIDE * SCATTERING_SIDE; ++i)
    {
        float2 square   = (float2(i % SCATTERING_SIDE, i / SCATTERING_SIDE) + 0.5) / float(SCATTERING_SIDE);
        float cosine    = 1.0 - 2.0 * square.y;
        float sine      = sqrt(1.0 - cosine * cosine);
        float turn      = 2.0 * ATMOSPHERE_PI * square.x;
        March found     = march(params, height, float3(sine * cos(turn), cosine, sine * sin(turn)), cosine < getHorizonCosine(height), sunDirection, SCATTERING_STEPS, true);
        light          += found.light / count;
        share          += found.share / count;
        onGround       += found.light * max(cosine, 0.0) * (4.0 * ATMOSPHERE_PI / count);
    }
    getStorageImage(pc.target)[uint3(id.xy, 0)] = float4((groundRow ? onGround : light) / (1.0 - share), 1.0);
}

// The sky around the viewer, for the sun's intensity.
[shader("compute")]
[numthreads(8, 8, 1)]
void skyViewMain(uint3 id : SV_DispatchThreadID)
{
    SkyParams params    = *pc.params;
    float2 angles       = getSkyViewAngles(id.xy, acos(getHorizonCosine(params.height)));
    float sine          = sin(angles.y);
    float3 direction    = float3(sine * angles.x, cos(angles.y), sine * sqrt(max(1.0 - angles.x * angles.x, 0.0)));
    float3 sun          = float3(length(params.sunDirection.xz), params.sunDirection.y, 0.0);
    // The lower half of the rows looks at the ground, its first row too, which is exactly at the horizon.
    float3 light        = march(params, params.height, direction, id.y >= SKY_VIEW_SIZE.y / 2, sun, SKY_STEPS, false).light * params.sunIntensity;
    getStorageImage(pc.target)[uint3(id.xy, 0)] = float4(min(light, MAX_HALF), 1.0);
}

// The cube the scene's light is filtered from. Without the sun's disk, which a directional light stands for.
[shader("compute")]
[numthreads(8, 8, 1)]
void skyCubeMain(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= pc.size || id.y >= pc.size)
        return;
    SkyParams params    = *pc.params;
    float horizonAngle  = acos(getHorizonCosine(params.height));
    float3 color        = float3(0.0);
    for (uint i = 0; i < 4; ++i)
    {
        float2 st       = (float2(id.xy) + float2(0.25 + 0.5 * float(i & 1), 0.25 + 0.5 * float(i >> 1))) / float(pc.size);
        color          += getTexture(params.skyView).SampleLevel(getSkyViewUV(getCubeDirection(id.z, st), params.sunDirection, horizonAngle), 0.0).rgb;
    }
    getStorageImage(pc.target)[id] = float4(color * 0.25, 1.0);
}

// clang-format on
