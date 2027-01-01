// clang-format off
#include "core.slang"
#include "ambientOcclusion.slang"

// Ambient occlusion (src/renderer/ambientOcclusion.cpp): how much of the light from all around reaches each surface,
// found from the view's depth alone, at half its size. occlusionMain is GTAO (Jimenez et al., "Practical Real-Time
// Strategies for Accurate Indirect Occlusion", 2016): through each pixel it cuts the scene with a few planes that hold
// the view direction, walks along each cut both ways to find how high the scene rises (the horizons), and integrates
// the cosine-weighted light between them, and its mean direction (the bent normal). The cuts turn and the steps shift from
// pixel to pixel in a 4x4 pattern, and blurMain averages that pattern away without mixing surfaces.
// pc.firstDraw is the occlusion a pass reads, pc.argument the storage slot of its target.

static const uint   SLICES              = 2;
static const uint   STEPS               = 4;        // on each side of a slice
static const float  MAX_RADIUS_PIXELS   = 96.0;     // of the half-size image: a surface near the camera searches less far
static const float  MIN_RADIUS_PIXELS   = 1.5;      // below it the texels are as large as the radius: nothing to find
static const float  FADE_START          = 0.4;      // the share of the radius from where an occluder counts less and less
static const float  PLANE_SHARPNESS     = 16.0;     // an occluder counts whole from 1/16 above the surface's plane (3.6 degrees)
static const float  HALF_PI             = 1.57079632679;

// The view-space point of a texel of the depth, from the projection's inverse: x right, y up, -z ahead.
struct ViewSpace
{
    float4x4    projection;
    float2      size;           // of the depth texture

    float getDepth(float depth)
    {
        return (depth * projection[3][3] - projection[2][3]) / (depth * projection[3][2] - projection[2][2]);
    }

    float3 getPoint(float2 pixel, float viewDepth)
    {
        float z     = -viewDepth;
        float w     = projection[3][2] * z + projection[3][3];
        float2 ndc  = float2(pixel.x / size.x * 2.0 - 1.0, 1.0 - pixel.y / size.y * 2.0);
        return float3((ndc.x * w - projection[0][2] * z - projection[0][3]) / projection[0][0],
                      (ndc.y * w - projection[1][2] * z - projection[1][3]) / projection[1][1], z);
    }

    // Toward the camera.
    float3 getViewDirection(float3 position)
    {
        return projection[3][3] != 0.0 ? float3(0.0, 0.0, 1.0) : normalize(-position);
    }
};

float3 loadPoint(ViewSpace space, BindlessTexture depth, int2 texel, int2 last)
{
    int2 at = clamp(texel, int2(0), last);
    float d = depth.Load(int3(at, 0)).r;
    return space.getPoint(float2(at) + 0.5, d > 0.0 ? space.getDepth(d) : OCCLUSION_FAR);
}

// The surface's normal from the points around it. On each axis the nearer neighbour in depth is on the same surface.
float3 getNormal(ViewSpace space, BindlessTexture depth, int2 texel, int2 last, float3 center)
{
    float3 left     = center - loadPoint(space, depth, texel - int2(1, 0), last);
    float3 right    = loadPoint(space, depth, texel + int2(1, 0), last) - center;
    float3 above    = loadPoint(space, depth, texel - int2(0, 1), last) - center;
    float3 below    = center - loadPoint(space, depth, texel + int2(0, 1), last);
    // At the image's edge a neighbour is the point itself.
    float3 dx       = texel.x == 0 || (texel.x < last.x && abs(right.z) < abs(left.z)) ? right : left;
    float3 dy       = texel.y == 0 ? below : (texel.y == last.y || abs(above.z) < abs(below.z) ? above : below);
    float3 n        = cross(dx, dy);
    return n * rsqrt(max(dot(n, n), 1e-20));
}

// The cosine-weighted light between the normal's own horizon and the scene's, on one side of a slice (the paper's
// equation 7): h is the horizon's angle and n the normal's, both from the view direction.
float integrateArc(float h, float n, float cosN)
{
    return 0.25 * (cosN + 2.0 * h * sin(n) - cos(2.0 * h - n));
}

// The same light's mean direction in the slice's plane, not normalized: x along the slice, y along the view direction.
float2 integrateDirection(float h0, float h1, float n)
{
    return float2(6.0 * (sin(h0 - n) + sin(h1 - n)) - sin(3.0 * h0 - n) - sin(3.0 * h1 - n) + 16.0 * sin(n) - 3.0 * (sin(h0 + n) + sin(h1 + n)),
                  8.0 * cos(n) - cos(3.0 * h0 - n) - cos(3.0 * h1 - n) - 3.0 * (cos(h0 + n) + cos(h1 + n))) / 12.0;
}

// x: the share of the light that arrives. yz: how its mean direction leans away from the normal (getLeanFrame).
float3 getOcclusion(ViewSpace space, BindlessTexture depth, int2 texel, int2 last, float3 position, float3 normal)
{
    float3 v            = space.getViewDirection(position);
    float w             = space.projection[3][2] * position.z + space.projection[3][3];
    float pixelsPerUnit = (*pc.scene).occlusionPixelsPerUnit / w;
    float pixels        = min((*pc.scene).occlusionRadius * pixelsPerUnit, MAX_RADIUS_PIXELS);
    if (pixels < MIN_RADIUS_PIXELS)
        return float3(1.0, 0.0, 0.0);
    float radius        = pixels / pixelsPerUnit;
    float fadeScale     = 1.0 / (radius * (1.0 - FADE_START));

    // The 4x4 pattern: 16 directions, and 4 shifts of the steps along them.
    float turn          = float((((texel.x + texel.y) & 3) << 2) + (texel.x & 3)) / 16.0;
    float shift         = float((texel.y - texel.x) & 3) * 0.25 + 0.125;

    float visibility    = 0.0;
    float3 open         = float3(0.0);
    for (uint slice = 0; slice < SLICES; ++slice)
    {
        float angle         = (float(slice) + turn) * (2.0 * HALF_PI / float(SLICES));
        float2 direction    = float2(cos(angle), sin(angle));
        // The slice's plane holds v and the direction on the screen; the normal is projected into it.
        float3 along        = float3(direction, 0.0);
        along               = normalize(along - v * dot(along, v));
        float3 axis         = normalize(cross(along, v));
        float3 projected    = normal - axis * dot(normal, axis);
        float length2       = dot(projected, projected);
        if (length2 < 1e-8)
            continue;
        float projectedLength = sqrt(length2);
        float cosN          = saturate(dot(projected, v) / projectedLength);
        float n             = (dot(along, projected) < 0.0 ? -1.0 : 1.0) * acos(cosN);

        // The horizons start where the surface itself ends the view: a right angle from the normal.
        float2 low          = float2(cos(n - HALF_PI), cos(n + HALF_PI));
        float2 horizon      = low;
        for (uint step = 0; step < STEPS; ++step)
        {
            // The steps are closer together near the point, where a small thing hides the most.
            float s         = (float(step) + shift) / float(STEPS);
            float2 offset   = direction * max(s * s * pixels, 1.0 + float(step));
            int2 move       = int2(round(float2(offset.x, -offset.y)));
            for (uint side = 0; side < 2; ++side)
            {
                int2 at         = side == 0 ? texel - move : texel + move;
                if (any(at < int2(0)) || any(at > last))
                    continue;
                float3 delta    = loadPoint(space, depth, at, last) - position;
                float distance  = length(delta);
                float weight    = saturate((radius - distance) * fadeScale);
                // What lies in the surface's own plane hides nothing, but a texel beside the slice can seem to rise over it.
                weight          *= saturate(dot(delta, normal) / max(distance, 1e-6) * PLANE_SHARPNESS);
                float height    = dot(delta, v) / max(distance, 1e-6);
                if (side == 0)
                    horizon.x   = max(horizon.x, lerp(low.x, height, weight));
                else
                    horizon.y   = max(horizon.y, lerp(low.y, height, weight));
            }
        }
        float h0            = -acos(clamp(horizon.x, -1.0, 1.0));
        float h1            = acos(clamp(horizon.y, -1.0, 1.0));
        visibility          += projectedLength * (integrateArc(h0, n, cosN) + integrateArc(h1, n, cosN));
        float2 mean         = integrateDirection(h0, h1, n);
        open                += projectedLength * (along * mean.x + v * mean.y);
    }
    float strength      = (*pc.scene).occlusionStrength;
    open                = normalize(open + normal * 1e-4);
    float3 x, y;
    getLeanFrame(normal, x, y);
    return float3(lerp(1.0, saturate(visibility / float(SLICES)), strength), float2(dot(open, x), dot(open, y)) * strength);
}

ViewSpace getViewSpace(uint width, uint height)
{
    ViewSpace space;
    space.projection    = (*pc.scene).projection;
    space.size          = float2(float(width), float(height));
    return space;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void occlusionMain(uint3 id : SV_DispatchThreadID)
{
    uint width, height, layers;
    getStorageImage(pc.argument).GetDimensions(width, height, layers);
    if (id.x >= width || id.y >= height)
        return;
    BindlessTexture depth   = getTexture((*pc.scene).occlusionDepthTexture);
    ViewSpace space         = getViewSpace(width, height);
    int2 texel              = int2(id.xy);
    int2 last               = int2(int(width), int(height)) - 1;
    float d                 = depth.Load(int3(texel, 0)).r;
    float4 result           = float4(1.0, OCCLUSION_FAR, 0.0, 0.0);
    if (d > 0.0)
    {
        float viewDepth     = space.getDepth(d);
        float3 position     = space.getPoint(float2(texel) + 0.5, viewDepth);
        float3 normal       = getNormal(space, depth, texel, last, position);
        float3 occlusion    = getOcclusion(space, depth, texel, last, position, normal);
        result              = float4(occlusion.x, min(viewDepth, OCCLUSION_FAR), occlusion.yz);
    }
    getStorageImage(pc.argument)[uint3(id.xy, 0)] = result;
}

// A 5x5 box whose outer texels count half, so each of the pattern's 4x4 phases counts the same. A texel counts by its
// distance from the surface's own plane, so a floor seen at a low angle is blurred, and the wall behind a chair is not.
[shader("compute")]
[numthreads(8, 8, 1)]
void blurMain(uint3 id : SV_DispatchThreadID)
{
    uint width, height, layers;
    getStorageImage(pc.argument).GetDimensions(width, height, layers);
    if (id.x >= width || id.y >= height)
        return;
    BindlessTexture source  = getTexture(pc.firstDraw);
    BindlessTexture depth   = getTexture((*pc.scene).occlusionDepthTexture);
    ViewSpace space         = getViewSpace(width, height);
    int2 texel              = int2(id.xy);
    int2 last               = int2(int(width), int(height)) - 1;
    float4 center           = source.Load(int3(texel, 0));
    if (center.g < OCCLUSION_FAR)
    {
        float3 position     = space.getPoint(float2(texel) + 0.5, center.g);
        float3 normal       = getNormal(space, depth, texel, last, loadPoint(space, depth, texel, last));
        float tolerance     = 1.0 / (0.1 * (*pc.scene).occlusionRadius + 2e-3 * abs(center.g));
        float3 sum          = float3(0.0);
        float weights       = 0.0;
        for (int y = -2; y <= 2; ++y)
        {
            for (int x = -2; x <= 2; ++x)
            {
                int2 at         = clamp(texel + int2(x, y), int2(0), last);
                float4 other    = source.Load(int3(at, 0));
                float off       = abs(dot(normal, space.getPoint(float2(at) + 0.5, other.g) - position));
                float weight    = (abs(x) == 2 ? 0.5 : 1.0) * (abs(y) == 2 ? 0.5 : 1.0) * saturate(1.0 - off * tolerance);
                sum             += other.rba * weight;
                weights         += weight;
            }
        }
        center.rba          = weights > 0.0 ? sum / weights : center.rba;
    }
    getStorageImage(pc.argument)[uint3(id.xy, 0)] = center;
}
// clang-format on
