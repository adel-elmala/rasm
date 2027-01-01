// clang-format off
#pragma once

#include "core.slang"

// What the ambient occlusion passes (passes/ambientOcclusion.slang) leave for the surfaces' shaders: a texture of half
// the view's size, with in r the share of the surroundings a surface sees, in g its view depth, and in ba how the mean
// direction it sees them in leans away from its normal (getLeanFrame).

static const float OCCLUSION_FAR = 60000.0;     // the view depth where nothing was drawn, near a half float's largest

struct ScreenOcclusion
{
    float   visibility;
    float3  lean;           // the part of the open directions' mean that lies in the surface, in view space
};

// Two directions in the surface, in which the lean is stored (Duff et al. 2017). The passes know the normal from the depth
// and the surfaces' shaders their own: as a direction the lean would hold the difference of the two, as if a wall stood there.
void getLeanFrame(float3 normal, out float3 x, out float3 y)
{
    float z = max(normal.z, -0.99);     // below 0 at the sides of a perspective; a surface that is seen never comes near -1
    float a = -1.0 / (1.0 + z);
    float b = normal.x * normal.y * a;
    x = float3(1.0 + normal.x * normal.x * a, b, -normal.x);
    y = float3(b, 1.0 + normal.y * normal.y * a, -normal.y);
}

// The occlusion at a pixel of the view: the mean of the four texels around it, where a texel on another surface counts
// next to nothing. viewDepth is the surface's own, below 0 behind an orthographic camera, and normal is in view space. A
// surface that is not in the texture (a glyph, or a draw that came into view in this frame) matches none of them, and the
// small weight of 1 makes it open.
ScreenOcclusion getScreenOcclusion(GpuPtr<SceneData> scene, float2 pixel, float viewDepth, float3 normal)
{
    ScreenOcclusion result = { 1.0, float3(0.0) };
    float slope = pixelChange(viewDepth);
    uint index = (*scene).occlusionTexture;
    if (!hasTexture(index))
        return result;
    BindlessTexture occlusion = getTexture(index);
    uint width, height;
    occlusion.GetDimensions(width, height);
    // By the texture's own size: a target that was resized since its graph was built is not twice as large.
    int2 last       = int2(int(width), int(height)) - 1;
    float2 position = pixel * float2(float(width), float(height)) / float2(float((*scene).viewportWidth), float((*scene).viewportHeight)) - 0.5;
    int2 corner     = int2(floor(position));
    float2 f        = position - float2(corner);
    float tolerance = 0.02 * (*scene).occlusionRadius + 1e-4 * abs(viewDepth) + slope;
    float3 sum      = float3(1e-3, 0.0, 0.0);
    float weights   = 1e-3;
    DXIL_UNROLL
    for (int i = 0; i < 4; ++i)
    {
        int2 offset     = int2(i & 1, i >> 1);
        float4 texel    = occlusion.Load(int3(clamp(corner + offset, int2(0), last), 0));
        float weight    = (offset.x != 0 ? f.x : 1.0 - f.x) * (offset.y != 0 ? f.y : 1.0 - f.y) + 1e-2;
        float off       = (texel.g - viewDepth) / tolerance;
        weight          /= 1.0 + off * off;
        sum             += texel.rba * weight;
        weights         += weight;
    }
    sum                 /= weights;
    result.visibility   = sum.x;
    float3 x, y;
    getLeanFrame(normal, x, y);
    result.lean         = x * sum.y + y * sum.z;
    return result;
}

// The share of a surface's reflection that arrives, where visibility is the share of its diffuse light that does and
// lean how that light's mean direction leans away from the normal. Two simple surroundings have both numbers, and the lean
// says which is nearer: a pit, open in a cone around the normal (no lean), and a wall, whose edge cuts the sky with a
// plane through the surface (the most lean: about 1 - visibility). The reflection counts by how far it is inside the open
// part, over a width that grows with the roughness; a fully rough surface reflects like a diffuse one. Fitted to the GGX
// lobe: on walls and pits it is 2.5 to 5 times nearer than Lagarde's formula (2014), which knows no direction
// (docs/guides/specular-occlusion.html).
float getSpecularOcclusion(float visibility, float3 lean, float3 reflected, float NoV, float roughness)
{
    // The first 1 % hidden would already be a wall of 11 degrees, and the depth image is not that exact.
    float open      = min(visibility + 0.03, 1.0);
    float width     = 2.0 * (0.1 + 1.2 * roughness * sqrt(roughness));
    float cone      = NoV - sqrt(saturate(1.0 - open));
    float length2   = dot(lean, lean);
    float scale     = rsqrt(max(length2, 1e-8));
    float plane     = dot(lean, reflected) * scale * 2.0 * sqrt(saturate(open * (1.0 - open))) + NoV * (2.0 * open - 1.0);
    float wall      = saturate(length2 * scale / max(1.0 - open, 1e-3));
    // Of the part of the lobe above the surface's own horizon.
    float whole     = saturate(NoV / width + 0.5);
    float inside    = min(saturate(lerp(cone, plane, wall) / width + 0.5) / whole, 1.0);
    // An opening narrower than the lobe lets only a part of it in, and a closed one nothing.
    inside          *= saturate(visibility / (0.02 + 0.8 * roughness * roughness));
    return lerp(inside, visibility, roughness * roughness);
}
// clang-format on
