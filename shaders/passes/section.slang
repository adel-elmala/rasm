// clang-format off
// The filled cuts of a camera's clip planes (src/renderer/sectionFill.cpp), in two passes.
//
// Section draws every face of the closed meshes that a plane crosses, with no depth test, and counts them: a back face
// adds 1 and a front face takes 1 away. Each pixel's ray enters the kept region at one point, where it crosses the last
// plane that faces it. From a point inside a closed mesh a ray leaves the mesh once more than it enters it, so the faces
// behind that point add up to 1 inside a mesh and to 0 outside, for meshes in meshes too. Only those faces count.
// The color goes the same way, in whole steps, and the hatch as sixteenths of the count: both cancel exactly in 16-bit
// floats.
//
// Section Fill then draws the cut where the count is above 0: one triangle over the view's target, with the depth of the
// point where the ray enters, so what stands before the cut hides it.

#include "core.slang"
#include "clipPlanes.slang"

static const float COLOR_STEPS   = 63.0;    // of a color's square root
static const float HATCH_STEPS   = 16.0;    // up to 4 parts in one place keep their count, with a hatch of 0 to 3 each
static const int   HATCH_BORROW  = 3;       // a mesh turned inside out takes its hatch away: the sum may be this far below its count
// A face this near the plane, as a share of its distance to the camera, lies on it: float positions are no better. It is
// taken as cut away, so a part that ends at the plane is filled or not as a whole.
static const float PLANE_MARGIN  = 1e-6;

struct CountVertex
{
    float4 clipPosition             : SV_POSITION;
    float3 position                 : POSITION;     // render space
    nointerpolation float4 count    : COUNT;        // of a back face; rgb: the color, a: 1 and the hatch
};

[shader("vertex")]
CountVertex countVert(uint vertexID : SV_VertexID
#if defined(RASM_DRAW_SLOTS)
    , uint instanceId : SV_InstanceID   // tier B: the draw's place at drawInfoPtr (getSceneDrawIndex)
#endif
    )
{
    GpuPtr<SceneData> scene       = pc.scene;
    GpuPtr<DrawInfo> draw         = (*scene).drawInfoPtr + getSceneDrawIndex(instanceId);
    GpuPtr<InstanceData> instance = (*scene).instancesPtr + (*draw).firstInstance;
    uint index                    = getIndexValue(vertexID, (*draw).vertexOffset);
    int skinned                   = getSkinnedVertex(scene, instance);
    float3 position               = skinned >= 0 ? (*((*scene).skinnedVertsPtr + (uint(skinned) + index))).pos : (*scene).positionsPtr[index + (*draw).vertexOffset];
    float4x4 world                = getWorldMatrix(scene, instance);

    CountVertex output;
    output.position               = mul(world, float4(position, 1.0)).xyz;
    output.clipPosition           = mul((*scene).projection, mul((*scene).view, float4(output.position, 1.0)));
    // Every face counts, also past the far plane: no plane but the camera's own cuts a triangle.
    output.clipPosition.z         = 0.5 * output.clipPosition.w;

    float4 color                  = (*((*scene).materialsPtr + (*instance).materialIndex)).material.metallicRoughness.baseColorFactor;
    uint hatch                    = ((*instance).flags >> INSTANCE_HATCH_SHIFT) & 3;
    float side                    = determinant((float3x3)world) < 0.0 ? -1.0 : 1.0;
    output.count                  = side * float4(round(sqrt(saturate(color.rgb)) * COLOR_STEPS), 1.0 + float(hatch) / HATCH_STEPS);
    return output;
}

// The view's rays go along this, at a distance of 1 from the camera's plane.
float3 getRayDirection(GpuPtr<SceneData> scene, float3 position)
{
    bool perspective = (*scene).projection[3][3] == 0.0;
    return perspective ? position : mul(transpose((float3x3)(*scene).view), float3(0.0, 0.0, -1.0));
}

[shader("fragment")]
float4 countFrag(CountVertex input, bool isFrontFace : SV_IsFrontFace) : SV_TARGET
{
    GpuPtr<SceneData> scene = pc.scene;
    float3 direction        = getRayDirection(scene, input.position);
    float margin            = PLANE_MARGIN * length(input.position);
    uint planes             = min((*scene).clipPlaneCount, MAX_CLIP_PLANES);
    for (uint i = 0; i < planes; ++i)
    {
        float4 plane = loadArrayField(scene, clipPlanes, SCENE_CLIP_PLANES_OFFSET, i, float4);
        // Only the planes the ray enters by: a face past one that it leaves by still closes its mesh.
        if (dot(plane.xyz, direction) > 0.0 && dot(plane.xyz, input.position) + plane.w <= margin)
            discard;
    }
    return isFrontFace ? -input.count : input.count;
}

struct FillVertex
{
    float4 pos : SV_POSITION;
    float2 ndc : TEXCOORD0;
};

struct FillOutput
{
    float4 color  : SV_TARGET0;
#if defined(RASM_MOTION_VECTORS)
    float4 motion : SV_TARGET1;
#endif
    float depth   : SV_Depth;
};

[shader("vertex")]
FillVertex fillVert(uint vertexID : SV_VertexID)
{
    float2 uv       = float2((vertexID << 1) & 2, vertexID & 2);
    FillVertex output;
    // Clip space is Y-up, so the top of the target is y = 1.
    output.ndc      = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    output.pos      = float4(output.ndc, 0.0, 1.0);
    return output;
}

// A multisampled target is filled per sample (RASM_PER_SAMPLE, sampleRateShading), or by each pixel's first one.
float4 loadCount(int2 pixel, uint sample)
{
    uint texture    = (*pc.scene).sectionTexture;
#if defined(RASM_PER_SAMPLE)
    return getMsTexture(texture).Load(pixel, int(sample));
#elif defined(RASM_MULTISAMPLED)
    return getMsTexture(texture).Load(pixel, 0);
#else
    return getTexture(texture).Load(int3(pixel, 0));
#endif
}

// The share of the pixel under a hatch line: 45 degrees one way or the other, at the spacing or twice it. The lines are
// in the fields of the reference grid, which a section does not draw (prepareSectionFill), in pixels of the target.
float getHatchCoverage(float2 pixel, bool turned, bool wide)
{
    float spacing   = (*pc.scene).grid.cellSize * (wide ? 2.0 : 1.0);
    if (spacing <= 0.0)
        return 0.0;
    float2 place    = pixel - (*pc.scene).grid.originCells;
    float across    = (turned ? place.x - place.y : place.x + place.y) * sqrt(0.5);
    float distance  = abs(frac(across / spacing + 0.5) - 0.5) * spacing;
    float width     = (*pc.scene).grid.lineWidth;
    return saturate(0.5 * max(width, 1.0) + 0.5 - distance) * min(width, 1.0);
}

[shader("fragment")]
FillOutput fillFrag(FillVertex input
#if defined(RASM_PER_SAMPLE)
    , uint sample : SV_SampleIndex
#endif
    )
{
#if !defined(RASM_PER_SAMPLE)
    uint sample         = 0;
#endif
    GpuPtr<SceneData> scene = pc.scene;
    float4 count        = loadCount(int2(input.pos.xy), sample);
    int total           = int(round(count.a * HATCH_STEPS));
    int parts           = (total + HATCH_BORROW) >> 4;
    if (parts < 1)
        discard;

    // The pixel's ray, as grid.slang finds it: t is the distance from the camera's plane.
    float4x4 projection = (*scene).projection;
    bool perspective    = projection[3][3] == 0.0;
    float3 viewOrigin   = float3(0.0);
    float3 viewRay      = float3(0.0, 0.0, -1.0);
    if (perspective)
    {
        float2 ndc      = input.ndc - (*scene).jitter;
#if defined(RASM_EXPORT_VIEW)
        // An export tile's window: the projection's off-center terms (its jitter is in them too).
        ndc             = input.ndc + float2(projection[0][2], projection[1][2]);
#endif
        viewRay         = float3(ndc.x / projection[0][0], ndc.y / projection[1][1], -1.0);
    }
    else
        viewOrigin      = float3((input.ndc.x - projection[0][3]) / projection[0][0], (input.ndc.y - projection[1][3]) / projection[1][1], 0.0);
    float3x3 toWorld    = transpose((float3x3)(*scene).view);
    float3 origin       = mul(toWorld, viewOrigin);
    float3 direction    = mul(toWorld, viewRay);

    // The ray enters the kept region by the last plane that faces it, and is in it until the first one that does not.
    float enter         = -1e30;
    float leave         = 1e30;
    uint planes         = min((*scene).clipPlaneCount, MAX_CLIP_PLANES);
    for (uint i = 0; i < planes; ++i)
    {
        float4 plane    = loadArrayField(scene, clipPlanes, SCENE_CLIP_PLANES_OFFSET, i, float4);
        float facing    = dot(plane.xyz, direction);
        float height    = dot(plane.xyz, origin) + plane.w;
        if (facing > 0.0)
            enter       = max(enter, -height / facing);
        else if (facing < 0.0)
            leave       = min(leave, -height / facing);
        else if (height < 0.0)
            discard;
    }
    float3 hit          = origin + direction * enter;
    float4 clip         = mul(projection, mul((*scene).view, float4(hit, 1.0)));
    float depth         = clip.z / clip.w;
    if (enter >= leave || !(clip.w > 0.0) || !(depth >= 0.0 && depth <= 1.0))
        discard;

    // Where parts overlap, their mean color.
    uint hatch          = uint(max(total - (parts << 4), 0));
    float3 color        = max(count.rgb, 0.0) / (float(parts) * COLOR_STEPS);
    color              *= color;
    float4 line         = (*scene).grid.minorColor;
    color               = lerp(color, line.rgb, line.a * getHatchCoverage(input.pos.xy, (hatch & 1) != 0, (hatch & 2) != 0));

    FillOutput output;
    output.color        = float4(color, 1.0);
    // A hair nearer than a face that lies on the plane, which the cut covers.
    output.depth        = min(perspective ? depth * (1.0 + 4e-6) : depth + 5e-7, 1.0);
#if defined(RASM_MOTION_VECTORS)
    // The cut stands still in the world: only the camera moves it.
    float4 previousClip = mul((*scene).previousViewProjection, float4(hit, 1.0));
    output.motion       = float4(getMotion(removeJitter(scene, clip), previousClip), 0.0, 1.0);
#endif
    return output;
}

// clang-format on
