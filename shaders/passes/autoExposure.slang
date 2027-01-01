// clang-format off
// Auto exposure's light meter (src/renderer/autoExposure.cpp): each thread writes the mean log2 luminance of one tile of
// the HDR image. The CPU reads the tiles two frames later, leaves out the darkest and the brightest, and moves the
// camera's exposure toward what brings the rest to middle gray.

#include "gpuPtr.slang"

// Must match METER_COLUMNS and METER_ROWS in src/renderer/autoExposure.h.
static const uint   COLUMNS         = 64;
static const uint   ROWS            = 36;
static const uint   SAMPLES         = 6;        // along each side of a tile; each is a bilinear lookup, so the mean of up to 4 pixels
static const float  MIN_LUMINANCE   = 1e-4;     // about 11 stops under middle gray; black has no logarithm
static const float  MAX_LUMINANCE   = 65504.0;  // a half float's largest

// Must match gfx::MeterPushConstants in src/renderer/uberMaterialTypes.h; validateRasmStructs checks it by name.
struct MeterPushConstants
{
    GpuPtr<float>   tiles;      // COLUMNS x ROWS, in rows from the top
    uint32_t        source;     // bindless index of the HDR color
    uint32_t        padding;
};

[[vk::push_constant]]
ConstantBuffer<MeterPushConstants> pc;

[shader("compute")]
[numthreads(8, 8, 1)]
void meterMain(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= COLUMNS || id.y >= ROWS)
        return;
    BindlessTexture source = getTexture(pc.source);
    float sum = 0.0;
    for (uint y = 0; y < SAMPLES; ++y)
    {
        for (uint x = 0; x < SAMPLES; ++x)
        {
            float2 uv       = (float2(id.xy) + (float2(x, y) + 0.5) / float(SAMPLES)) / float2(COLUMNS, ROWS);
            float luminance = dot(source.SampleLevel(uv, 0.0).rgb, float3(0.2126, 0.7152, 0.0722));
            sum             += log2(luminance > MIN_LUMINANCE ? min(luminance, MAX_LUMINANCE) : MIN_LUMINANCE); // a NaN counts as black
        }
    }
    GpuPtr<float> tiles = pc.tiles;
    tiles[id.y * COLUMNS + id.x] = sum / float(SAMPLES * SAMPLES);
}

// clang-format on
