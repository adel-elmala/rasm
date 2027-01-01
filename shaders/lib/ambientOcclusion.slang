// clang-format off
#pragma once

#include "core.slang"

// What the ambient occlusion passes (passes/ambientOcclusion.slang) leave for the surfaces' shaders: a texture of half
// the view's size, with in r the share of the surroundings a surface sees, in g its view depth, and in ba its normal.

static const float OCCLUSION_FAR = 60000.0;     // the view depth where nothing was drawn, near a half float's largest

// The occlusion at a pixel of the view: the mean of the four texels around it, where a texel on another surface counts
// next to nothing. viewDepth is the surface's own, below 0 behind an orthographic camera. A surface that is not in the texture (a glyph, or a draw that came
// into view in this frame) matches none of them, and the small weight of 1 makes it open.
float getScreenOcclusion(GpuPtr<SceneData> scene, float2 pixel, float viewDepth)
{
    float slope = pixelChange(viewDepth);
    uint index = (*scene).occlusionTexture;
    if (!hasTexture(index))
        return 1.0;
    BindlessTexture occlusion = getTexture(index);
    uint width, height;
    occlusion.GetDimensions(width, height);
    // By the texture's own size: a target that was resized since its graph was built is not twice as large.
    int2 last       = int2(int(width), int(height)) - 1;
    float2 position = pixel * float2(float(width), float(height)) / float2(float((*scene).viewportWidth), float((*scene).viewportHeight)) - 0.5;
    int2 corner     = int2(floor(position));
    float2 f        = position - float2(corner);
    float tolerance = 0.02 * (*scene).occlusionRadius + 1e-4 * abs(viewDepth) + slope;
    float sum       = 1e-3;
    float weights   = 1e-3;
    DXIL_UNROLL
    for (int i = 0; i < 4; ++i)
    {
        int2 offset     = int2(i & 1, i >> 1);
        float2 texel    = occlusion.Load(int3(clamp(corner + offset, int2(0), last), 0)).rg;
        float weight    = (offset.x != 0 ? f.x : 1.0 - f.x) * (offset.y != 0 ? f.y : 1.0 - f.y) + 1e-2;
        float off       = (texel.g - viewDepth) / tolerance;
        weight          /= 1.0 + off * off;
        sum             += texel.r * weight;
        weights         += weight;
    }
    return sum / weights;
}
// clang-format on
