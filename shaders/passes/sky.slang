// clang-format off
// The sky: one triangle over the whole target at the far plane (depth 0 in reversed-Z), drawn after the scene in the
// view's last draw pass. The depth test (GREATER_OR_EQUAL) passes only where nothing was drawn, and there it shows the
// environment's cube in the pixel's view direction, or an atmosphere's table of the sky and the sun's disk.

#include "core.slang"
#include "atmosphere.slang"
#include "environment.slang"
#if defined(RASM_FOG)
#include "fog.slang"
#endif

struct VSOutput
{
    float4 pos : SV_POSITION;
    float2 ndc : TEXCOORD0;
};

[shader("vertex")]
VSOutput vertMain(uint vertexID : SV_VertexID)
{
    float2 uv       = float2((vertexID << 1) & 2, vertexID & 2);
    VSOutput output;
    // Clip space is Y-up, so the top of the target is y = 1.
    output.ndc      = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    output.pos      = float4(output.ndc, 0.0, 1.0);
    return output;
}

#if defined(RASM_MOTION_VECTORS)
// With a motion target, the sky's motion too: it is infinitely far, so only the camera's turn moves it.
struct FragmentOutput
{
    float4 color  : SV_TARGET0;
    float4 motion : SV_TARGET1;
};
#endif

// The sky in a direction, in the environment's frame.
float3 getSkyColor(float3 direction)
{
    if (!hasTexture((*pc.scene).skyView))
        return getCubeTexture((*pc.scene).environmentSky).SampleLevel(direction, 0.0).rgb;
    float3 sun      = (*pc.scene).sunDirection;
    float horizon   = (*pc.scene).skyHorizonAngle;
    float3 color    = getTexture((*pc.scene).skyView).SampleLevel(getSkyViewUV(direction, sun, horizon), 0.0).rgb;
    // The disk, with an edge a pixel wide. Its angle from the chord: an acos near 1 has no precision left.
    float angle     = 2.0 * asin(min(0.5 * length(direction - sun), 1.0));
    float disk      = saturate((SUN_RADIUS - angle) / max(pixelChange(angle), 1e-6) + 0.5);
    return direction.y > cos(horizon) ? color + (*pc.scene).sunDiskColor * disk : color;
}

[shader("fragment")]
#if defined(RASM_MOTION_VECTORS)
FragmentOutput fragMain(VSOutput input)
#else
float4 fragMain(VSOutput input) : SV_TARGET
#endif
{
    float4x4 projection = (*pc.scene).projection;
    // The view-space ray through the pixel. An orthographic camera looks the same way from every pixel. The ray
    // takes out the projection's TAA jitter (jitter), so the sky moves with the scene.
    float3 viewRay      = float3(0.0, 0.0, -1.0);
    float2 ndc          = input.ndc - (*pc.scene).jitter;
#if defined(RASM_EXPORT_VIEW)
    // An export tile's window: the projection's off-center terms (its jitter is in them too, and SceneData::jitter is 0).
    ndc                 = input.ndc + float2(projection[0][2], projection[1][2]);
#endif
    if (projection[3][3] == 0.0)
        viewRay         = float3(ndc.x / projection[0][0], ndc.y / projection[1][1], -1.0);
    // The view matrix's 3x3 is a rotation, so its transpose turns view space back into world space.
    float3 direction    = normalize(mul(transpose((float3x3)(*pc.scene).view), viewRay));
    float3 color        = getSkyColor(toEnvironment(direction, (*pc.scene).environmentRotation, (*pc.scene).environmentOrientation));
    // The sun's disk may be brighter than the target's half floats hold.
    float4 sky          = float4(min(color * (*pc.scene).environmentIntensity, 65504.0), 1.0);
#if defined(RASM_FOG)
    float share         = lerp(1.0, exp(-getSkyFogDepth(pc.scene, direction)), (*pc.scene).fogSky);
    sky.rgb             = lerp(getFogLight(pc.scene, direction), sky.rgb, share);
#endif
#if defined(RASM_MOTION_VECTORS)
    // A direction has w = 0, so the camera's move drops out and only its turn moves the sky. An orthographic camera
    // shows one direction at every pixel, so its sky has no motion.
    FragmentOutput output;
    output.color        = sky;
    output.motion       = float4(0.0);
    if (projection[3][3] == 0.0)
    {
        float4 previousClip = mul((*pc.scene).previousViewProjection, float4(direction, 0.0));
        output.motion   = float4(getMotion(float4(ndc, 0.0, 1.0), previousClip), 0.0, 0.0);
    }
    return output;
#else
    return sky;
#endif
}

// clang-format on
