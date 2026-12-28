// clang-format off
// Every view's cull and point raster run this one pipeline, an export's too: it reads the view's pixel scale.
#define RASM_PIXEL_SCALE 1
#include "core.slang"
#include "points.slang"
#include "clipPlanes.slang"

// The compute path for small points (Schuetz, Kerbl and Wimmer 2021, "Rendering Point Clouds with Compute Shaders"). The
// cull pass sends each chunk whose points are small enough (isRasterChunk: POINT_RASTER_MAX_SIZE at the chunk's centre
// and POINT_RASTER_MAX_NEAR at its nearest point in a perspective view, POINT_RASTER_MAX_ORTHO in an orthographic one,
// POINT_PIXELS_MAX_SIZE under MSAA) here instead of to the point run's triangles (appendPointBatches): a batch of up
// to POINT_BATCH_POINTS of its points for each group of rasterMain. A thread projects a point as the triangle path's
// vertex stage does and writes the pixels whose centre its shape holds with a 64-bit atomic max of (depth << 32 |
// instance row << 16 | point): in reversed-Z the nearest point wins, and on a tie the later one, as the triangles'
// GREATER_OR_EQUAL test. resolveFrag then writes each
// pixel's point into the scene's color, motion and depth, once per pixel, into all of its samples.
//
// Per frame and view (gpuScene.cpp, pointRaster.cpp): resetMain before the first cull, the culls add batches, then
// after the last cull clearMain and rasterMain (indirect: no group without a batch), and the resolve at the end of the
// last draw pass, before the sky, over the rect of the pixels those chunks reach (none without a batch).

static const uint   POINT_RASTER_GROUP_SIZE = 256;

// A pixel's word: depth << 32 | instance row << 16 | point. On a GPU without 64-bit atomics (RASM_POINT_WORDS: WebGPU, an
// M1 or an M2) it is two words, x the point's and y the depth's, and the raster runs twice: the first dispatch keeps each
// pixel's nearest depth, the second the last of the points at that depth, which is what the 64-bit max keeps. They are
// written in a buffer of atomics, at pointRasterPtr after the header, whose words WGSL reaches only with atomics and only
// from a compute shader. So copyMain leaves the pixels where the resolve reads them, at pointPixelsPtr after two words of
// the rect: its min and its max.
#if defined(RASM_POINT_WORDS)
#define STORE_RASTER_FIELD(header, field, offset, value)        { uint seen = 0; atomicExchange(getWords(header), (offset) / 4, value, seen); }

typealias PointWord = uint2;

static const PointWord  NO_POINT                = PointWord(0);
static const uint       POINT_RASTER_RECT_WORDS = 2;    // Must match POINT_RASTER_RECT_WORDS in pointRaster.cpp.

uint getWordDepth(PointWord word)                       { return word.y; }
uint getWordPoint(PointWord word)                       { return word.x; }
PointWord getNearest(PointWord a, PointWord b)          { return a.y > b.y || (a.y == b.y && a.x > b.x) ? a : b; }

// The first of a pixel's two words in the buffer of atomics, its depth's; its point's follows.
uint getAtomicPixel(uint pixel)                         { return sizeof(PointRasterHeader) / 4 + 2 * pixel; }

PointWord loadPixel(GpuPtr<SceneData> scene, uint pixel) { return getWordPairs((*scene).pointPixelsPtr)[POINT_RASTER_RECT_WORDS + pixel]; }
#else
#define STORE_RASTER_FIELD(header, field, offset, value)        storeField(header, field, offset, value)

typealias PointWord = uint64_t;

static const PointWord  NO_POINT                = 0;

uint getWordDepth(PointWord word)                       { return uint(word >> 32); }
uint getWordPoint(PointWord word)                       { return uint(word); }
PointWord getNearest(PointWord a, PointWord b)          { return max(a, b); }
PointWord loadPixel(GpuPtr<SceneData> scene, uint pixel) { return (*scene).pointPixelsPtr[pixel]; }
#endif

// The rect of pixels the frame's batches can reach, its min and its max: an empty one, its min past its max, with none.
uint4 loadRasterRect(GpuPtr<SceneData> scene)
{
    return uint4(LOAD_RASTER_FIELD(scene, rectMinX, POINT_RASTER_RECT_MIN_X_OFFSET), LOAD_RASTER_FIELD(scene, rectMinY, POINT_RASTER_RECT_MIN_Y_OFFSET),
                 LOAD_RASTER_FIELD(scene, rectMaxX, POINT_RASTER_RECT_MAX_X_OFFSET), LOAD_RASTER_FIELD(scene, rectMaxY, POINT_RASTER_RECT_MAX_Y_OFFSET));
}

[shader("compute")]
[numthreads(1, 1, 1)]
void resetMain()
{
    GpuPtr<SceneData> scene    = pc.scene;
    GpuPtr<PointRasterHeader> header = (*scene).pointRasterPtr;
    // The slot's last frame, when there was one (pc.argument): whether its chunks of small points were dense together.
    uint2 low           = uint2(LOAD_RASTER_FIELD(scene, smallMinX, POINT_RASTER_SMALL_MIN_X_OFFSET), LOAD_RASTER_FIELD(scene, smallMinY, POINT_RASTER_SMALL_MIN_Y_OFFSET));
    uint2 high          = uint2(LOAD_RASTER_FIELD(scene, smallMaxX, POINT_RASTER_SMALL_MAX_X_OFFSET), LOAD_RASTER_FIELD(scene, smallMaxY, POINT_RASTER_SMALL_MAX_Y_OFFSET));
    bool dense          = pc.argument != 0 && all(low <= high) &&
                          float(LOAD_RASTER_FIELD(scene, smallPoints, POINT_RASTER_SMALL_POINTS_OFFSET)) >= POINT_RASTER_MIN_DENSITY * float(high.x - low.x + 1) * float(high.y - low.y + 1);
    STORE_RASTER_FIELD(header, rasterGroups, POINT_RASTER_GROUPS_OFFSET, 0);
    STORE_RASTER_FIELD(header, rasterY, POINT_RASTER_Y_OFFSET, 1);
    STORE_RASTER_FIELD(header, rasterZ, POINT_RASTER_Z_OFFSET, 1);
    STORE_RASTER_FIELD(header, clearGroups, POINT_RASTER_CLEAR_GROUPS_OFFSET, 0);
    STORE_RASTER_FIELD(header, clearY, POINT_RASTER_CLEAR_Y_OFFSET, 1);
    STORE_RASTER_FIELD(header, clearZ, POINT_RASTER_CLEAR_Z_OFFSET, 1);
    STORE_RASTER_FIELD(header, rectMinX, POINT_RASTER_RECT_MIN_X_OFFSET, 0xFFFFFFFF);
    STORE_RASTER_FIELD(header, rectMinY, POINT_RASTER_RECT_MIN_Y_OFFSET, 0xFFFFFFFF);
    STORE_RASTER_FIELD(header, rectMaxX, POINT_RASTER_RECT_MAX_X_OFFSET, 0);
    STORE_RASTER_FIELD(header, rectMaxY, POINT_RASTER_RECT_MAX_Y_OFFSET, 0);
    STORE_RASTER_FIELD(header, smallPoints, POINT_RASTER_SMALL_POINTS_OFFSET, 0);
    STORE_RASTER_FIELD(header, smallMinX, POINT_RASTER_SMALL_MIN_X_OFFSET, 0xFFFFFFFF);
    STORE_RASTER_FIELD(header, smallMinY, POINT_RASTER_SMALL_MIN_Y_OFFSET, 0xFFFFFFFF);
    STORE_RASTER_FIELD(header, smallMaxX, POINT_RASTER_SMALL_MAX_X_OFFSET, 0);
    STORE_RASTER_FIELD(header, smallMaxY, POINT_RASTER_SMALL_MAX_Y_OFFSET, 0);
    STORE_RASTER_FIELD(header, dense, POINT_RASTER_DENSE_OFFSET, dense ? 1 : 0);
#if defined(RASM_POINT_WORDS)
    // Empty until copyMain runs, which it does not in a frame with no batch.
    getWordPairs((*scene).pointPixelsPtr)[0] = uint2(0xFFFFFFFF);
    getWordPairs((*scene).pointPixelsPtr)[1] = uint2(0);
#endif
}

// The pixels of the rect in rows: its count, and the pixel of an index of them.
uint getRectPixels(uint4 rect)                                  { return (rect.z - rect.x + 1) * (rect.w - rect.y + 1); }

uint getRectPixel(GpuPtr<SceneData> scene, uint4 rect, uint index)
{
    uint width          = rect.z - rect.x + 1;
    return (rect.y + index / width) * (*scene).viewportWidth + rect.x + index % width;
}

// The rect's words to 0: no point, as depth 0 is the far plane at infinity. Each thread a pixel of the rect or more;
// the pixels outside it are left as they are, as nothing reads them.
[shader("compute")]
[numthreads(POINT_CLEAR_GROUP_SIZE, 1, 1)]
void clearMain(uint3 threadId : SV_DispatchThreadID)
{
    GpuPtr<SceneData> scene    = pc.scene;
    uint4 rect          = loadRasterRect(scene);
    uint pixels         = getRectPixels(rect);
    uint stride         = LOAD_RASTER_FIELD(scene, clearGroups, POINT_RASTER_CLEAR_GROUPS_OFFSET) * POINT_CLEAR_GROUP_SIZE;
    for (uint i = threadId.x; i < pixels; i += stride)
    {
#if defined(RASM_POINT_WORDS)
        uint word       = getAtomicPixel(getRectPixel(scene, rect, i));
        uint seen       = 0;
        atomicExchange(getWords((*scene).pointRasterPtr), word, 0, seen);
        atomicExchange(getWords((*scene).pointRasterPtr), word + 1, 0, seen);
#else
        (*scene).pointPixelsPtr[getRectPixel(scene, rect, i)] = 0;
#endif
    }
}

#if defined(RASM_POINT_WORDS)
// After the two raster dispatches: the rect and its pixels for the resolve.
[shader("compute")]
[numthreads(POINT_CLEAR_GROUP_SIZE, 1, 1)]
void copyMain(uint3 threadId : SV_DispatchThreadID)
{
    GpuPtr<SceneData> scene    = pc.scene;
    uint4 rect          = loadRasterRect(scene);
    uint pixels         = getRectPixels(rect);
    uint stride         = LOAD_RASTER_FIELD(scene, clearGroups, POINT_RASTER_CLEAR_GROUPS_OFFSET) * POINT_CLEAR_GROUP_SIZE;
    if (threadId.x == 0)
    {
        getWordPairs((*scene).pointPixelsPtr)[0] = rect.xy;
        getWordPairs((*scene).pointPixelsPtr)[1] = rect.zw;
    }
    for (uint i = threadId.x; i < pixels; i += stride)
    {
        uint pixel      = getRectPixel(scene, rect, i);
        uint word       = getAtomicPixel(pixel);
        uint depthBits  = atomicLoad(getWords((*scene).pointRasterPtr), word);
        getWordPairs((*scene).pointPixelsPtr)[POINT_RASTER_RECT_WORDS + pixel] = PointWord(atomicLoad(getWords((*scene).pointRasterPtr), word + 1), depthBits);
    }
}
#endif

// The pixels of a point's shape (getPointShape), as the triangle path's fragment test takes them: those whose centre
// is within half its diameter of the point's centre, edges included, per axis for a square and by distance for a round
// or SPHERE point, whose depth then follows its surface. The centre is snapped to the rasterizer's 1/256 pixel grid,
// where the triangle's corners land, so both paths take the same pixels; a SPHERE point's centre is its front's, as
// its triangle's. A pixel whose centre lies on the shape's edge is taken as the triangle's rasterizer takes it: on the
// left and the right edge, and on the top but not the bottom one (the top-left rule, the triangle's bottom side being
// the square's), so a point of d pixels takes at most ceil(d) + 1 columns and ceil(d) rows.
void rasterPoint(GpuPtr<SceneData> scene, float4 viewPosition, float diameter, float shape, uint id, uint thinned)
{
    float4 clip         = mul((*scene).projection, viewPosition);
    float pixelWorld    = 2.0 * max(abs(clip.w), 1e-6) / (abs((*scene).projection[1][1]) * float((*scene).viewportHeight));
    float radius        = 0.5 * diameter * pixelWorld;
    if (shape == POINT_SHAPE_SPHERE)
        clip            = mul((*scene).projection, viewPosition + float4(0.0, 0.0, radius, 0.0));
    if (clip.w <= 0.0)
        return;
    float depth         = clip.z / clip.w;
    // Past the near plane, or at the far plane's infinity, whose depth 0 is "no point".
    if (!(depth > 0.0 && depth <= 1.0))
        return;
    float2 size         = float2((*scene).viewportWidth, (*scene).viewportHeight);
    float2 ndc          = clip.xy / clip.w;
    float2 center       = round(float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5) * size * 256.0) / 256.0;
    float reach         = 0.5 * diameter;
    float2 low          = max(ceil(center - reach - 0.5), 0.0);
    float2 high         = min(min(floor(center + reach - 0.5), low + float2(ceil(diameter), ceil(diameter) - 1.0)), size - 1.0);
    bool square         = shape == POINT_SHAPE_SQUARE || shape == POINT_SHAPE_PIXELS;
    // The depth's lowest bit says whether the point's chunk was thinned by the LOD, for the resolve's hole fill: a
    // change of one unit in the last place, far below any depth two points can be told apart by.
    uint low32          = (asuint(depth) & ~1u) | thinned;
    for (float y = low.y; y <= high.y; y += 1.0)
    {
        for (float x = low.x; x <= high.x; x += 1.0)
        {
            uint bits       = low32;
            if (!square)
            {
                float2 corner   = (float2(x, y) + 0.5 - center) / reach;
                float distance2 = dot(corner, corner);
                if (distance2 > 1.0)
                    continue;
                if (shape == POINT_SHAPE_SPHERE)
                {
                    // Past a finite far plane the rim's depth is below 0, which as bits would beat every point.
                    float rim   = getSphereDepth((*scene).projection, -viewPosition.z, radius, distance2);
                    if (!(rim > 0.0))
                        continue;
                    bits        = (asuint(rim) & ~1u) | thinned;
                }
            }
            // No read first to skip a losing point's atomic: the atomic returns nothing, so the thread does not wait
            // for it, and a read that it waits on cost more (measured, RTX 3060).
#if defined(RASM_POINT_WORDS)
            // One pipeline for both dispatches (pc.argument), so a point's depth has the same bits in both.
            uint word       = getAtomicPixel(uint(y) * (*scene).viewportWidth + uint(x));
            if (pc.argument == 0)
                atomicMax(getWords((*scene).pointRasterPtr), word, bits);
            else if (atomicLoad(getWords((*scene).pointRasterPtr), word) == bits)
                atomicMax(getWords((*scene).pointRasterPtr), word + 1, id);
#else
            atomicMax((*scene).pointPixelsPtr, uint(y) * (*scene).viewportWidth + uint(x), uint64_t(bits) << 32 | uint64_t(id));
#endif
        }
    }
}

// A group a batch. Its points are one chunk's, in one instance, so the chunk's header, style and matrix are read once;
// each point as points.slang's vertMain places it, to the same clip position.
[shader("compute")]
[numthreads(POINT_RASTER_GROUP_SIZE, 1, 1)]
void rasterMain(uint3 groupId : SV_GroupID, uint3 threadId : SV_GroupThreadID)
{
    GpuPtr<SceneData> scene        = pc.scene;
    uint2 batch             = (*scene).pointBatchesPtr[groupId.x];
    uint row                = batch.x;
    uint first              = batch.y & 0xFFFF;
    uint count              = (batch.y >> 16) & 0x7FFF;
    uint thinned            = (batch.y & POINT_BATCH_THINNED) != 0 ? 1 : 0;
    GpuPtr<InstanceData> instance  = (*scene).instancesPtr + row;
    uint base               = uint((*scene).geometryPtr[(*instance).geometryIndex].vertexOffset);
    PointData style         = (*((*scene).materialsPtr + (*instance).materialIndex)).points;
    PointChunk chunk        = loadPointChunk(scene, base);
    float4x4 world          = getWorldMatrix(scene, instance);
    bool adaptive           = (style.flags & POINT_ADAPTIVE) != 0;
    float spacing           = adaptive ? getWorldSpacing(chunk.spacing, world) : 0.0;
    // Read once: the atomics below keep the compiler from moving loads through the instance out of the loop.
    int lod                 = (*instance).meshletVisibility;
    for (uint i = threadId.x; i < count; i += POINT_RASTER_GROUP_SIZE)
    {
        uint point          = first + i;
        uint2 packed        = (*scene).pointsPtr[base + POINT_CHUNK_HEADER_UNITS + point];
        // A point the triangles would collapse (a clear color, a scalar out of the range, a clear colormap entry)
        // writes nothing, so the point behind it wins, as by triangles. The batch's style is the group's own.
        float colormapAt    = getPointColormapPosition(scene, style, chunk, base, point, packed.y >> 16);
        if (style.color.a <= 0.0 || colormapAt == POINT_OUT_OF_RANGE ||
            (colormapAt >= 0.0 && getTexture(style.colormap).SampleLevel(getColormapCoordinate(colormapAt), 0.0).a <= 0.0))
            continue;
        float3 local        = chunk.boxMin + float3(packed.x & 0xFFFF, packed.x >> 16, packed.y & 0xFFFF) * chunk.boxStep;
        float3 position     = mul(world, float4(local, 1.0)).xyz;
        if (isSphereClipped(scene, instance, position, 0.0))
            continue;
        float4 viewPosition = mul((*scene).view, float4(position, 1.0));
        float w             = mul((*scene).projection, viewPosition).w;
        // The fixed size is its own call, which compiles to the size alone.
        float diameter      = adaptive ? getPointDiameter(scene, style, spacing, getPointFinerShare(lod, local), w) : getPointDiameter(scene, style, 0.0, 0.0, w);
        rasterPoint(scene, viewPosition, diameter, getPointShape(style, diameter), row << 16 | point, thinned);
    }
}

// The same rect in the resolve's stages.
uint4 loadResolveRect(GpuPtr<SceneData> scene)
{
#if defined(RASM_POINT_WORDS)
    return uint4(getWordPairs((*scene).pointPixelsPtr)[0], getWordPairs((*scene).pointPixelsPtr)[1]);
#else
    return loadRasterRect(scene);
#endif
}

struct ResolveVertex
{
    float4 position     : SV_POSITION;
};

// Two triangles over the rect, or none (all corners at one point) while no chunk took the compute path.
[shader("vertex")]
ResolveVertex resolveVert(uint vertexID : SV_VertexID)
{
    GpuPtr<SceneData> scene    = pc.scene;
    uint4 rect          = loadResolveRect(scene);
    float2 low          = float2(rect.xy);
    float2 high         = float2(rect.zw) + 1.0;
    // The quad's corners 0, 1, 2 and 2, 1, 3, in pixels, then to clip space (y up).
    uint corner         = vertexID < 3 ? vertexID : (vertexID == 3 ? 2 : (vertexID == 4 ? 1 : 3));
    float2 pixel        = float2((corner & 1) != 0 ? high.x : low.x, (corner & 2) != 0 ? high.y : low.y);
    if (rect.x > rect.z)
        pixel           = float2(0.0);
    float2 size         = float2((*scene).viewportWidth, (*scene).viewportHeight);
    ResolveVertex output;
    output.position     = float4(pixel.x / size.x * 2.0 - 1.0, 1.0 - pixel.y / size.y * 2.0, 0.0, 1.0);
    return output;
}

struct ResolveOutput
{
    float4 color        : SV_TARGET0;
#if defined(RASM_MOTION_VECTORS)
    float4 motion       : SV_TARGET1;
#endif
    float depth         : SV_Depth;
};

// A pixel that no point reached, inside a surface of points: the LOD keeps about as many points as the pixels they
// cover, so a few pixels of a surface stay empty and would show what is behind as single dots. It takes the nearest of
// its 8 neighbours' points when at least POINT_FILL_MIN_NEIGHBOURS of them hold one, their depths are within
// POINT_FILL_DEPTH_TOLERANCE of each other (one surface around it), and that point's chunk was thinned by the LOD (the
// depth's lowest bit): a chunk that draws all its points shows the data's own gaps, as the triangles do. A pixel just
// past a silhouette has at most 5 such neighbours (3 along a straight edge), and one between two surfaces fails the
// depth test, so neither grows. Words outside the rect were not cleared this frame and count as empty.
static const uint   POINT_FILL_MIN_NEIGHBOURS   = 6;
static const float  POINT_FILL_DEPTH_TOLERANCE  = 0.05;

PointWord getHoleFill(GpuPtr<SceneData> scene, uint4 rect, uint2 pixel)
{
    int2 low                = int2(rect.xy);
    int2 high               = int2(rect.zw);
    PointWord nearest       = NO_POINT;
    float farthest          = 2.0;
    uint filled             = 0;
    for (int dy = -1; dy <= 1; ++dy)
    {
        for (int dx = -1; dx <= 1; ++dx)
        {
            int2 neighbour  = int2(pixel) + int2(dx, dy);
            if ((dx == 0 && dy == 0) || any(neighbour < low) || any(neighbour > high))
                continue;
            PointWord word  = loadPixel(scene, uint(neighbour.y) * (*scene).viewportWidth + uint(neighbour.x));
            uint depthBits  = getWordDepth(word);
            if (depthBits == 0)
                continue;
            ++filled;
            nearest         = getNearest(nearest, word);
            farthest        = min(farthest, asfloat(depthBits));
        }
    }
    float depth             = asfloat(getWordDepth(nearest));
    bool thinned            = (getWordDepth(nearest) & 1) != 0;
    return thinned && filled >= POINT_FILL_MIN_NEIGHBOURS && farthest >= depth * (1.0 - POINT_FILL_DEPTH_TOLERANCE) ? nearest : NO_POINT;
}

// The pixel's point, with its color and the motion of its centre as the triangle path gives them, at the depth the
// raster pass kept (an empty pixel inside a surface takes a neighbour's: getHoleFill). The depth test against the
// opaque draws decides per sample, so a mesh in front still covers it.
[shader("fragment")]
ResolveOutput resolveFrag(ResolveVertex input)
{
    GpuPtr<SceneData> scene        = pc.scene;
    uint4 rect              = loadResolveRect(scene);
    uint2 pixel             = uint2(input.position.xy);
    // A helper lane of a quad on the rect's edge can lie outside it, where the words were not cleared this frame (and
    // past the last row, outside the buffer): it reads no word.
    bool inside             = all(pixel >= rect.xy) && all(pixel <= rect.zw);
    PointWord word          = NO_POINT;
    if (inside)
        word                = loadPixel(scene, pixel.y * (*scene).viewportWidth + pixel.x);
    if (inside && getWordDepth(word) == 0)
        word                = getHoleFill(scene, rect, pixel);
    uint depthBits          = getWordDepth(word);
    // discard demotes the lane to a helper, which runs on: without the return it would read the point of instance row
    // 0 (id 0), which may be no point chunk, and follow its words out of the point buffer (B39).
    if (depthBits == 0)
    {
        discard;
        return (ResolveOutput)0;
    }
    uint id                 = getWordPoint(word);
    GpuPtr<InstanceData> instance  = (*scene).instancesPtr + (id >> 16);
    uint point              = id & 0xFFFF;
    uint base               = uint((*scene).geometryPtr[(*instance).geometryIndex].vertexOffset);
    PointData style         = (*((*scene).materialsPtr + (*instance).materialIndex)).points;
    PointChunk chunk        = loadPointChunk(scene, base);
    uint2 packed            = (*scene).pointsPtr[base + POINT_CHUNK_HEADER_UNITS + point];
    float colormapAt        = getPointColormapPosition(scene, style, chunk, base, point, packed.y >> 16);
    float4 color            = getPointBaseColor(scene, style, chunk, base, point);
    if (colormapAt >= 0.0)
        color *= getTextureNonUniform(style.colormap).SampleLevel(getColormapCoordinate(colormapAt), 0.0);
    if (colormapAt == POINT_OUT_OF_RANGE)
        color = float4(0.0);
    if (color.a <= 0.0)
    {
        discard;
        return (ResolveOutput)0;
    }
    ResolveOutput output;
    output.color            = color;
#if defined(RASM_MOTION_VECTORS)
    float3 local            = chunk.boxMin + float3(packed.x & 0xFFFF, packed.x >> 16, packed.y & 0xFFFF) * chunk.boxStep;
    float3 position         = mul(getWorldMatrix(scene, instance), float4(local, 1.0)).xyz;
    float4 currentClip      = removeJitter(scene, mul((*scene).projection, mul((*scene).view, float4(position, 1.0))));
    float4 previousClip     = mul((*scene).previousViewProjection, float4(getPreviousWorldPosition(scene, instance, local), 1.0));
    output.motion           = float4(getMotion(currentClip, previousClip), 0.0, 0.0);
#endif
    output.depth            = asfloat(depthBits & ~1u);
    return output;
}
// clang-format on
