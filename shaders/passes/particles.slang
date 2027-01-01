// clang-format off
#define RASM_OWN_PUSH_CONSTANTS 1
#include "core.slang"
#include "particleTypes.slang"
#include "random.slang"
#include "weightedBlend.slang"
#if defined(RASM_FOG)
#include "fog.slang"
#endif

// GPU particles (src/renderer/particles.cpp). Each emitter owns a ring of slots in one pool, a whole number of groups
// of PARTICLE_GROUP_SIZE; a spawn takes slot (spawn index mod ring), and its random numbers come from a hash of the
// emitter's seed and its spawn index, so the same clock gives the same particles on every run, with no free list and
// no atomics. The pool has a copy per frame slot: the step reads the frame before's and writes its own.
//
//   simulateMain   once per frame, a group per pool group (the Animate pass): spawns, moves, collides, ages each
//                  particle and reduces the group's bounds
//   depthMain      per view, in its Label Depth pass: the view's depth as a linear view depth per pixel, one sample
//   countMain      per view (its first cull pass): each group's live particles, 0 where its bounds are out of view
//   scanMain       one group: each group's place in its emitter's list (ADDITIVE, WEIGHTED, SORTED), the draws' counts
//   writeMain      each live particle's entry, group << 8 | thread, in the order of the slots
//   sort*Main      the SORTED list back to front (the blend sort's network, shaders/passes/sort.slang)
//   vertMain, fragMain  a camera-facing quad per entry, in the view's Transparent pass

[[vk::push_constant]]
ConstantBuffer<ParticlePushConstants> pc;

static const float  PARTICLE_DEAD       = 3.0e38;   // the age of a slot with no particle
static const uint   DEPTH_GROUP_SIZE    = 8;        // Must match PARTICLE_DEPTH_GROUP_SIZE in particles.cpp.
static const uint   SORT_BLOCK          = 1024;     // Must match BLEND_SORT_BLOCK and BLEND_SORT_GROUP_SIZE (blendSort.h).
static const uint   SORT_GROUP_SIZE     = 256;
static const uint2  SORT_PADDING        = uint2(0xFFFFFFFF, 0xFFFFFFFF);

groupshared uint    scanValues[PARTICLE_GROUP_SIZE];
groupshared GroupAtomic boundsBits[6];
groupshared uint2   blockKeys[SORT_BLOCK];
#if defined(RASM_WGSL)
groupshared uint    uniformWord;        // GROUP_UNIFORM's: a count every thread reads alike, before a barrier
#endif

// ---- Shared rules ---------------------------------------------------------------------------------------------------

uint getShape(GpuPtr<ParticleEmitterData> emitter)     { return (*emitter).flags & PARTICLE_SHAPE_MASK; }
uint getBlend(GpuPtr<ParticleEmitterData> emitter)     { return ((*emitter).flags >> PARTICLE_BLEND_SHIFT) & 3; }
uint getCollision(GpuPtr<ParticleEmitterData> emitter) { return ((*emitter).flags >> PARTICLE_COLLISION_SHIFT) & 3; }
uint getSceneIndex(GpuPtr<ParticleEmitterData> emitter){ return ((*emitter).flags >> PARTICLE_SCENE_SHIFT) & 0xFF; }

// The random streams of a particle: each property draws its own number from (seed, spawn index, stream).
static const uint   STREAM_LIFETIME     = 0;
static const uint   STREAM_SIZE         = 1;
static const uint   STREAM_SPEED        = 2;
static const uint   STREAM_ROTATION     = 3;
static const uint   STREAM_SPIN         = 4;
static const uint   STREAM_FLIPBOOK     = 5;
static const uint   STREAM_SHAPE        = 8;        // up to 8 numbers

float getLifetime(GpuPtr<ParticleEmitterData> emitter, uint index)
{
    return lerp((*emitter).lifetime.x, (*emitter).lifetime.y, getRandom((*emitter).seed, index, STREAM_LIFETIME));
}

bool isAlive(GpuPtr<ParticleEmitterData> emitter, ParticleData particle)
{
    return particle.age < getLifetime(emitter, particle.index);
}

// A curve's value at life t in [0, 1], linear between its samples.
float4 getCurveColor(GpuPtr<ParticleEmitterData> emitter, float t)
{
    float x     = saturate(t) * float(PARTICLE_CURVE_SAMPLES - 1);
    uint i      = min(uint(x), PARTICLE_CURVE_SAMPLES - 2);
    float4 a    = loadArrayField(emitter, colors, PARTICLE_EMITTER_COLORS_OFFSET, i, float4);
    float4 b    = loadArrayField(emitter, colors, PARTICLE_EMITTER_COLORS_OFFSET, i + 1, float4);
    return lerp(a, b, x - float(i));
}

float getCurveSize(GpuPtr<ParticleEmitterData> emitter, float t)
{
    float x     = saturate(t) * float(PARTICLE_CURVE_SAMPLES - 1);
    uint i      = min(uint(x), PARTICLE_CURVE_SAMPLES - 2);
    float a     = loadArrayField(emitter, sizes, PARTICLE_EMITTER_SIZES_OFFSET, i, float);
    float b     = loadArrayField(emitter, sizes, PARTICLE_EMITTER_SIZES_OFFSET, i + 1, float);
    return lerp(a, b, x - float(i));
}

// The quad's width at its age.
float getParticleSize(GpuPtr<ParticleEmitterData> emitter, ParticleData particle)
{
    float t     = particle.age / getLifetime(emitter, particle.index);
    return lerp((*emitter).size.x, (*emitter).size.y, getRandom((*emitter).seed, particle.index, STREAM_SIZE)) * getCurveSize(emitter, t);
}

// What a particle's quad can reach from its centre: half its diagonal, and its stretch along its velocity.
float getParticleReach(GpuPtr<ParticleEmitterData> emitter, ParticleData particle)
{
    return 0.7072 * abs(getParticleSize(emitter, particle)) + length(particle.velocity) * (*emitter).stretch;
}

float3 rotateByQuaternion(float4 q, float3 v)
{
    float3 t    = 2.0 * cross(q.xyz, v);
    return v + q.w * t + cross(q.xyz, t);
}

// The shorter way between two rotations, normalized: close to a slerp over one frame's turn.
float4 blendQuaternions(float4 a, float4 b, float t)
{
    if (dot(a, b) < 0.0)
        b = -b;
    float4 q    = lerp(a, b, t);
    float len   = length(q);
    return len > 0.0 ? q / len : float4(0.0, 0.0, 0.0, 1.0);
}

// ---- Collision ------------------------------------------------------------------------------------------------------

// The render-space point (of the collision view) on the ray through pixel at view depth depth.
float3 getDepthPoint(GpuPtr<ParticleEmitterFrame> step, float2 pixel, float depth)
{
    float2 ndc      = float2(pixel.x / float((*step).depthWidth) * 2.0 - 1.0, 1.0 - pixel.y / float((*step).depthHeight) * 2.0);
    float4 nearH    = mul((*step).depthInverse, float4(ndc, 1.0, 1.0));
    float4 midH     = mul((*step).depthInverse, float4(ndc, 0.5, 1.0));
    float3 near     = nearH.xyz / nearH.w;
    float3 ray      = midH.xyz / midH.w - near;
    float nearDepth = -dot((*step).depthViewRow, float4(near, 1.0));
    float rayDepth  = -dot((*step).depthViewRow.xyz, ray);
    return near + ray * ((depth - nearDepth) / rayDepth);
}

float loadCollisionDepth(GpuPtr<ParticleEmitterFrame> step, int2 pixel)
{
    pixel = clamp(pixel, int2(0), int2((*step).depthWidth, (*step).depthHeight) - 1);
    return (*step).depth[pixel.y * (*step).depthWidth + pixel.x];
}

// Against the depth the collision view saw two frames before (its own matrices, so the scene stays put while the
// camera moves): a particle behind the surface there, but by less than it moved this step plus a margin, crossed it.
// The normal comes from the neighbouring pixels on the flatter side, facing the camera.
void collide(GpuPtr<ParticleEmitterData> emitter, GpuPtr<ParticleEmitterFrame> step, inout ParticleData particle, float dt)
{
    uint mode = getCollision(emitter);
    if (mode == PARTICLE_COLLISION_NONE || isNull((*step).depth))
        return;
    float3 point    = (*step).depthAnchor + particle.position;
    float4 clip     = mul((*step).depthViewProjection, float4(point, 1.0));
    if (clip.w <= 0.0)
        return;
    float2 ndc      = clip.xy / clip.w;
    if (any(abs(ndc) >= 1.0))
        return;
    float2 pixel    = float2((ndc.x * 0.5 + 0.5) * float((*step).depthWidth), (0.5 - ndc.y * 0.5) * float((*step).depthHeight));
    int2 center     = int2(pixel);
    float surface   = loadCollisionDepth(step, center);
    float depth     = -dot((*step).depthViewRow, float4(point, 1.0));
    float margin    = max(0.1, length(particle.velocity) * dt * 2.0 + 0.05);
    if (!(depth > surface) || depth > surface + margin)
        return;
    if (mode == PARTICLE_COLLISION_DIE)
    {
        particle.age = PARTICLE_DEAD;
        return;
    }
    float2 at       = float2(center) + 0.5;
    float3 here     = getDepthPoint(step, at, surface);
    float3 left     = getDepthPoint(step, at - float2(1.0, 0.0), loadCollisionDepth(step, center - int2(1, 0)));
    float3 right    = getDepthPoint(step, at + float2(1.0, 0.0), loadCollisionDepth(step, center + int2(1, 0)));
    float3 up       = getDepthPoint(step, at - float2(0.0, 1.0), loadCollisionDepth(step, center - int2(0, 1)));
    float3 down     = getDepthPoint(step, at + float2(0.0, 1.0), loadCollisionDepth(step, center + int2(0, 1)));
    float3 dx       = length(right - here) < length(here - left) ? right - here : here - left;
    float3 dy       = length(down - here) < length(here - up) ? down - here : here - up;
    float3 normal   = cross(dx, dy);
    if (dot(normal, normal) < 1e-20)
        return;
    normal          = normalize(normal);
    float3 toCamera = -(*step).depthViewRow.xyz;
    if (dot(normal, toCamera) < 0.0)
        normal = -normal;
    float3 onRay    = getDepthPoint(step, pixel, surface);
    particle.position = onRay - (*step).depthAnchor + normal * 0.01;
    float along     = dot(particle.velocity, normal);
    if (along < 0.0)
        particle.velocity -= (1.0 + (*emitter).bounce) * along * normal;
}

// ---- Simulation -----------------------------------------------------------------------------------------------------

static const float  MAX_SUBSTEP         = 1.0 / 30.0;   // a longer step (a hitch, a particle born long ago) is cut in up to
static const uint   MAX_SUBSTEPS        = 16;           // this many, so a fall keeps its curve

// dt seconds of the particle's life, ending at time: gravity, curl noise, drag (exact for a constant step), the move and
// the collision, in steps of at most MAX_SUBSTEP.
void advance(GpuPtr<ParticleEmitterData> emitter, GpuPtr<ParticleEmitterFrame> step, inout ParticleData particle, float dt, float time)
{
    if (dt <= 0.0)
        return;
    uint count      = clamp(uint(ceil(dt / MAX_SUBSTEP)), 1u, MAX_SUBSTEPS);
    float h         = dt / float(count);
    for (uint i = 0; i < count && particle.age < PARTICLE_DEAD; ++i)
    {
        float3 velocity = particle.velocity + (*emitter).gravity * h;
        if ((*emitter).noiseStrength != 0.0)
        {
            float at    = time - dt + h * float(i + 1);
            float3 p    = particle.position * (*emitter).noiseScale + float3(0.0, 0.0, at * (*emitter).noiseSpeed);
            velocity   += getCurlNoise(p, (*emitter).seed) * ((*emitter).noiseStrength * h);
        }
        velocity       *= exp(-(*emitter).drag * h);
        particle.position += velocity * h;
        particle.velocity = velocity;
        particle.age   += h;
        collide(emitter, step, particle, h);
    }
}

// Where in the emitter's shape a new particle starts, and the way it goes, in the emitter's space.
void sampleShape(GpuPtr<ParticleEmitterData> emitter, uint index, out float3 position, out float3 direction)
{
    uint seed       = (*emitter).seed;
    float3 size     = (*emitter).shapeSize;
    position        = float3(0.0);
    direction       = getRandomDirection(seed, index, STREAM_SHAPE);
    uint shape      = getShape(emitter);
    if (shape == PARTICLE_SHAPE_SPHERE)
        position = direction * size.x * pow(getRandom(seed, index, STREAM_SHAPE + 2), 1.0 / 3.0);
    else if (shape == PARTICLE_SHAPE_BOX)
        position = (float3(getRandom(seed, index, STREAM_SHAPE + 2), getRandom(seed, index, STREAM_SHAPE + 3), getRandom(seed, index, STREAM_SHAPE + 4)) * 2.0 - 1.0) * size;
    else if (shape == PARTICLE_SHAPE_CONE)
    {
        float radius    = size.x * sqrt(getRandom(seed, index, STREAM_SHAPE + 2));
        float around    = getRandom(seed, index, STREAM_SHAPE + 3) * 6.28318531;
        position        = float3(cos(around) * radius, 0.0, sin(around) * radius);
        float cosAngle  = lerp(1.0, cos((*emitter).coneAngle), getRandom(seed, index, STREAM_SHAPE + 4));
        float sinAngle  = sqrt(max(0.0, 1.0 - cosAngle * cosAngle));
        float turn      = getRandom(seed, index, STREAM_SHAPE + 5) * 6.28318531;
        direction       = float3(cos(turn) * sinAngle, cosAngle, sin(turn) * sinAngle);
    }
    else if (shape == PARTICLE_SHAPE_MESH && (*emitter).triangleCount > 0)
    {
        uint column     = min(uint(getRandom(seed, index, STREAM_SHAPE + 2) * float((*emitter).triangleCount)), (*emitter).triangleCount - 1);
        GpuPtr<ParticleTriangle> triangle = (*emitter).triangles + column;
        if (getRandom(seed, index, STREAM_SHAPE + 3) >= (*triangle).probability)
            triangle = (*emitter).triangles + (*triangle).alias;
        float r1        = sqrt(getRandom(seed, index, STREAM_SHAPE + 4));
        float r2        = getRandom(seed, index, STREAM_SHAPE + 5);
        float3 a        = (*triangle).corners[0];
        float3 b        = (*triangle).corners[1];
        float3 c        = (*triangle).corners[2];
        position        = (1.0 - r1) * a + r1 * (1.0 - r2) * b + r1 * r2 * c;
        float3 normal   = cross(b - a, c - a);
        direction       = dot(normal, normal) > 0.0 ? normalize(normal) : direction;
    }
}

// A particle spawned offset into this step: born at its own time inside the step, where the emitter was then (its
// transform between the step's two), and advanced by what is left of the step, so a moving emitter leaves an even
// trail instead of clumps at the step's end.
ParticleData spawnParticle(GpuPtr<ParticleEmitterData> emitter, GpuPtr<ParticleEmitterFrame> step, uint offset)
{
    uint index      = (*step).spawnFirst + offset;
    float age       = 0.0;
    if (offset < (*step).rateCount)
        age = (*step).rateAge - float(offset) * (*step).rateSpacing;
    else
    {
        uint burst  = offset - (*step).rateCount;
        age         = (*step).burstAges[PARTICLE_BURST_EVENTS - 1];
        for (uint e = 0; e < PARTICLE_BURST_EVENTS; ++e)
        {
            if (burst < loadArrayField(step, burstCounts, PARTICLE_FRAME_BURST_COUNTS_OFFSET, e, uint))
            {
                age = loadArrayField(step, burstAges, PARTICLE_FRAME_BURST_AGES_OFFSET, e, float);
                break;
            }
            burst -= loadArrayField(step, burstCounts, PARTICLE_FRAME_BURST_COUNTS_OFFSET, e, uint);
        }
    }
    age             = clamp(age, 0.0, (*step).dt);
    float through   = (*step).dt > 0.0 ? 1.0 - age / (*step).dt : 1.0;
    float3 origin   = lerp((*step).previousPosition, (*step).position, through);
    float4 rotation = blendQuaternions((*step).previousOrientation, (*step).orientation, through);

    float3 local;
    float3 direction;
    sampleShape(emitter, index, local, direction);
    float speed     = lerp((*emitter).speed.x, (*emitter).speed.y, getRandom((*emitter).seed, index, STREAM_SPEED));
    ParticleData particle;
    particle.position = origin + rotateByQuaternion(rotation, local * (*step).scale);
    particle.velocity = rotateByQuaternion(rotation, direction) * speed + (*step).velocity;
    particle.index    = index;
    particle.age      = 0.0;
    advance(emitter, step, particle, age, (*step).time - age);
    return particle;
}

// The newest spawn of this step in ring slot slot, as an offset into the step. Mirrors getSpawnedInSlot
// (src/renderer/particleRules.cpp).
bool getSpawnOffset(uint slot, uint ring, uint firstSlot, uint count, out uint offset)
{
    uint distance   = (slot + ring - firstSlot) % ring;
    offset          = 0;
    if (distance >= count)
        return false;
    offset          = distance + ring * ((count - 1 - distance) / ring);
    return true;
}

// Bounds as words whose unsigned order is the float order, so groupshared min and max give them in any order.
uint toOrderedBits(float value)
{
    uint bits = asuint(value);
    return (bits & 0x80000000) != 0 ? ~bits : bits | 0x80000000;
}

float fromOrderedBits(uint bits)
{
    return asfloat((bits & 0x80000000) != 0 ? bits & 0x7FFFFFFF : ~bits);
}

[shader("compute")]
[numthreads(PARTICLE_GROUP_SIZE, 1, 1)]
void simulateMain(uint3 groupId : SV_GroupID, uint3 threadId : SV_GroupThreadID)
{
    GpuPtr<ParticleFrame> frame    = (*pc.view).frame;
    uint thread             = threadId.x;
    if (thread < 3)
        groupAtomicStore(boundsBits[thread], 0xFFFFFFFF);
    else if (thread < 6)
        groupAtomicStore(boundsBits[thread], 0);
    GroupMemoryBarrierWithGroupSync();

    ParticleGroup group     = (*frame).groups[groupId.x];
    GpuPtr<ParticleEmitterData> emitter = (*frame).emitters + group.emitter;
    GpuPtr<ParticleEmitterFrame> step = (*frame).emitterFrames + group.emitter;
    uint slot               = group.first + thread;
    uint ringSlot           = slot - (*emitter).first;
    uint spawned            = (*step).rateCount;
    DXIL_UNROLL
    for (uint e = 0; e < PARTICLE_BURST_EVENTS; ++e)
        spawned += (*step).burstCounts[e];

    ParticleData particle;
    uint offset;
    if (getSpawnOffset(ringSlot, (*emitter).capacity, (*step).spawnSlot, spawned, offset))
        particle = spawnParticle(emitter, step, offset);
    else if (ringSlot < (*step).written)
    {
        particle = (*frame).previousParticles[slot];
        particle.position += (*step).shift;
        if (isAlive(emitter, particle))
            advance(emitter, step, particle, (*step).dt, (*step).time);
    }
    else
    {
        particle.position = float3(0.0);
        particle.velocity = float3(0.0);
        particle.index = 0;
        particle.age = PARTICLE_DEAD;
    }
    (*frame).particles[slot] = particle;

    if (particle.age < PARTICLE_DEAD && isAlive(emitter, particle))
    {
        float reach = getParticleReach(emitter, particle);
        DXIL_UNROLL
        for (uint axis = 0; axis < 3; ++axis)
        {
            groupAtomicMin(boundsBits[axis], toOrderedBits(particle.position[axis] - reach));
            groupAtomicMax(boundsBits[3 + axis], toOrderedBits(particle.position[axis] + reach));
        }
    }
    GroupMemoryBarrierWithGroupSync();
    if (thread == 0)
    {
        ParticleBounds bounds;
        bounds.min = float3(fromOrderedBits(groupAtomicLoad(boundsBits[0])), fromOrderedBits(groupAtomicLoad(boundsBits[1])), fromOrderedBits(groupAtomicLoad(boundsBits[2])));
        bounds.max = float3(fromOrderedBits(groupAtomicLoad(boundsBits[3])), fromOrderedBits(groupAtomicLoad(boundsBits[4])), fromOrderedBits(groupAtomicLoad(boundsBits[5])));
        if (groupAtomicLoad(boundsBits[0]) == 0xFFFFFFFF)
        {
            bounds.min = float3(1.0);
            bounds.max = float3(-1.0);
        }
        (*frame).bounds[groupId.x] = bounds;
    }
}

// ---- Per view -------------------------------------------------------------------------------------------------------

// The farthest depth (reversed-Z: the smallest) of a pixel's samples, as Label Depth reads it: a particle drawn over a
// pixel half covered by a nearer thing shows on the samples of the thing behind, and fades against that.
float loadSceneDepth(GpuPtr<SceneData> scene, int2 pixel)
{
    if ((*scene).depthSamples <= 1)
        return getTexture((*scene).depthTexture).Load(int3(pixel, 0)).r;
    var depth = getMsDepthTexture((*scene).depthTexture);
    float farthest = 1.0;
    for (uint sample = 0; sample < (*scene).depthSamples; ++sample)
        farthest = min(farthest, depth.Load(pixel, int(sample)));
    return farthest;
}

// A depth buffer value as the view depth it was drawn at: the projection's z and w rows solved for view z. 0 (the
// far plane of a reversed infinite projection) is infinitely far.
float getLinearDepth(GpuPtr<SceneData> scene, float ndc)
{
    float4x4 p      = (*scene).projection;
    float under     = ndc * p[3][2] - p[2][2];
    if (abs(under) < 1e-30)
        return 3.0e38;
    return -(p[2][3] - ndc * p[3][3]) / under;
}

[shader("compute")]
[numthreads(DEPTH_GROUP_SIZE, DEPTH_GROUP_SIZE, 1)]
void depthMain(uint3 dispatchId : SV_DispatchThreadID)
{
    GpuPtr<ParticleView> view  = pc.view;
    if (dispatchId.x >= (*view).depthWidth || dispatchId.y >= (*view).depthHeight)
        return;
    float depth = loadSceneDepth((*view).scene, int2(dispatchId.xy));
    (*view).depth[dispatchId.y * (*view).depthWidth + dispatchId.x] = getLinearDepth((*view).scene, depth);
}

// Whether a box (render space) is inside the view's frustum, its nearest corner to each plane tested.
bool isBoxInView(GpuPtr<SceneData> scene, float3 low, float3 high)
{
    for (uint i = 0; i < 6; ++i)
    {
        float4 plane    = loadArrayField(scene, frustumPlanes, SCENE_FRUSTUM_PLANES_OFFSET, i, float4);
        float3 corner   = float3(plane.x >= 0.0 ? high.x : low.x, plane.y >= 0.0 ? high.y : low.y, plane.z >= 0.0 ? high.z : low.z);
        if (dot(plane.xyz, corner) + plane.w < 0.0)
            return false;
    }
    return true;
}

// A view's group: its emitter, whether the group is in view, and the thread's particle.
struct ViewGroup
{
    GpuPtr<ParticleEmitterData> emitter;
    bool                        visible;
    bool                        alive;
};

ViewGroup getViewGroup(GpuPtr<ParticleView> view, uint groupIndex, uint thread)
{
    GpuPtr<ParticleFrame> frame    = (*view).frame;
    ParticleGroup group     = (*frame).groups[groupIndex];
    ViewGroup result;
    result.emitter          = (*frame).emitters + group.emitter;
    result.visible          = false;
    result.alive            = false;
    if (getSceneIndex(result.emitter) != (*view).sceneIndex)
        return result;
    ParticleBounds bounds   = (*frame).bounds[groupIndex];
    if (any(bounds.min > bounds.max))
        return result;
    GpuPtr<ParticleEmitterFrame> step = (*frame).emitterFrames + group.emitter;
    float3 anchor           = toRenderSpace((*view).scene, (*step).anchorHigh, (*step).anchorLow);
    result.visible          = isBoxInView((*view).scene, anchor + bounds.min, anchor + bounds.max);
    if (result.visible)
        result.alive        = isAlive(result.emitter, (*frame).particles[group.first + thread]);
    return result;
}

// The exclusive sum of value over the group's threads, in thread order, and the total: the same order every run.
uint groupExclusiveSum(uint value, uint thread, out uint total)
{
    scanValues[thread] = value;
    GroupMemoryBarrierWithGroupSync();
    for (uint step = 1; step < PARTICLE_GROUP_SIZE; step <<= 1)
    {
        uint add = thread >= step ? scanValues[thread - step] : 0;
        GroupMemoryBarrierWithGroupSync();
        scanValues[thread] += add;
        GroupMemoryBarrierWithGroupSync();
    }
    total = scanValues[PARTICLE_GROUP_SIZE - 1];
    uint exclusive = scanValues[thread] - value;
    GroupMemoryBarrierWithGroupSync();
    return exclusive;
}

[shader("compute")]
[numthreads(PARTICLE_GROUP_SIZE, 1, 1)]
void countMain(uint3 groupId : SV_GroupID, uint3 threadId : SV_GroupThreadID)
{
    GpuPtr<ParticleView> view  = pc.view;
    ViewGroup group     = getViewGroup(view, groupId.x, threadId.x);
    uint total;
    groupExclusiveSum(group.alive ? 1 : 0, threadId.x, total);
    if (threadId.x != 0)
        return;
    (*view).groupCounts[groupId.x] = total;
    // A weighted emitter's particles take part in the weights' depth span, as the weighted draws do (cull.slang).
    GpuPtr<SceneData> scene    = (*view).scene;
    if (total > 0 && getBlend(group.emitter) == PARTICLE_BLEND_WEIGHTED && notNull((*scene).weightedRangePtr))
    {
        GpuPtr<ParticleFrame> frame    = (*view).frame;
        ParticleGroup row       = (*frame).groups[groupId.x];
        ParticleBounds bounds   = (*frame).bounds[groupId.x];
        GpuPtr<ParticleEmitterFrame> step = (*frame).emitterFrames + row.emitter;
        float3 center           = toRenderSpace(scene, (*step).anchorHigh, (*step).anchorLow) + (bounds.min + bounds.max) * 0.5;
        float radius            = length(bounds.max - bounds.min) * 0.5;
        float depth             = -mul((*scene).view, float4(center, 1.0)).z;
        atomicMin((*scene).weightedRangePtr, 0, getDepthBits(max(depth - radius, (*scene).nearZ)));
        atomicMax((*scene).weightedRangePtr, 1, getDepthBits(depth + radius));
    }
}

// Each group's place in its list, the groups in order, and each list's count into its draw. One group loops over the
// groups PARTICLE_GROUP_SIZE at a time.
[shader("compute")]
[numthreads(PARTICLE_GROUP_SIZE, 1, 1)]
void scanMain(uint3 threadId : SV_GroupThreadID)
{
    GpuPtr<ParticleView> view  = pc.view;
    GpuPtr<ParticleFrame> frame = (*view).frame;
    uint thread         = threadId.x;
    uint totals[PARTICLE_LISTS] = { 0, 0, 0 };
    GROUP_UNIFORM(uint, groupCount, uniformWord, (*view).groupCount);
    for (uint first = 0; first < groupCount; first += PARTICLE_GROUP_SIZE)
    {
        uint index      = first + thread;
        uint count      = 0;
        uint list       = 0;
        if (index < groupCount)
        {
            count       = (*view).groupCounts[index];
            list        = getBlend((*frame).emitters + (*frame).groups[index].emitter);
        }
        for (uint l = 0; l < PARTICLE_LISTS; ++l)
        {
            uint total;
            uint place  = groupExclusiveSum(list == l ? count : 0, thread, total);
            if (index < groupCount && list == l)
                (*view).groupPlaces[index] = totals[l] + place;
            totals[l]  += total;
        }
    }
    if (thread < PARTICLE_LISTS)
    {
        DrawInfo draw;
        draw.indexCount     = 6;
        draw.instanceCount  = totals[thread];
        draw.firstIndex     = 0;
        draw.vertexOffset   = 0;
        draw.firstInstance  = 0;
        (*view).draws[thread] = draw;
    }
}

[shader("compute")]
[numthreads(PARTICLE_GROUP_SIZE, 1, 1)]
void writeMain(uint3 groupId : SV_GroupID, uint3 threadId : SV_GroupThreadID)
{
    GpuPtr<ParticleView> view  = pc.view;
    GROUP_UNIFORM(uint, groupAlive, uniformWord, (*view).groupCounts[groupId.x]);
    if (groupAlive == 0)
        return;
    ViewGroup group     = getViewGroup(view, groupId.x, threadId.x);
    uint total;
    uint place          = groupExclusiveSum(group.alive ? 1 : 0, threadId.x, total);
    if (group.alive)
        (*view).entries[loadArrayField(view, listFirst, PARTICLE_VIEW_LIST_FIRST_OFFSET, getBlend(group.emitter), uint) + (*view).groupPlaces[groupId.x] + place] = groupId.x << 8 | threadId.x;
}

// ---- The SORTED list, back to front ---------------------------------------------------------------------------------

uint getSortedCount(GpuPtr<ParticleView> view)
{
    return min((*view).draws[PARTICLE_BLEND_SORTED].instanceCount, (*view).sortCapacity);
}

bool isBefore(uint2 a, uint2 b)
{
    return a.x < b.x || (a.x == b.x && a.y < b.y);
}

uint getPairFirst(uint pair, uint j)
{
    return 2 * j * (pair / j) + pair % j;
}

void orderPair(inout uint2 a, inout uint2 b, bool ascending)
{
    if (isBefore(b, a) == ascending)
    {
        uint2 t = a;
        a = b;
        b = t;
    }
}

void mergeBlock(uint blockStart, uint thread, uint k, uint from)
{
    for (uint j = from; j > 0; j >>= 1)
    {
        for (uint p = thread; p < SORT_BLOCK / 2; p += SORT_GROUP_SIZE)
        {
            uint i = getPairFirst(p, j);
            uint2 a = blockKeys[i];
            uint2 b = blockKeys[i + j];
            orderPair(a, b, ((blockStart + i) & k) == 0);
            blockKeys[i] = a;
            blockKeys[i + j] = b;
        }
        GroupMemoryBarrierWithGroupSync();
    }
}

// The render-space centre of an entry's particle.
float3 getEntryCenter(GpuPtr<ParticleView> view, uint entry)
{
    GpuPtr<ParticleFrame> frame    = (*view).frame;
    ParticleGroup group     = (*frame).groups[entry >> 8];
    GpuPtr<ParticleEmitterFrame> step = (*frame).emitterFrames + group.emitter;
    return toRenderSpace((*view).scene, (*step).anchorHigh, (*step).anchorLow) + (*frame).particles[group.first + (entry & 0xFF)].position;
}

// Keys (~view depth, entry): ascending puts the farthest first, and two at one depth keep the order of their slots.
[shader("compute")]
[numthreads(SORT_GROUP_SIZE, 1, 1)]
void sortKeysMain(uint3 groupId : SV_GroupID, uint3 threadId : SV_GroupThreadID)
{
    GpuPtr<ParticleView> view  = pc.view;
    uint count          = getSortedCount(view);
    uint first          = (*view).listFirst[PARTICLE_BLEND_SORTED];
    uint blockStart     = groupId.x * SORT_BLOCK;
    for (uint e = threadId.x; e < SORT_BLOCK; e += SORT_GROUP_SIZE)
    {
        uint i          = blockStart + e;
        uint2 key       = SORT_PADDING;
        if (i < count)
        {
            uint entry  = (*view).entries[first + i];
            float depth = -mul((*(*view).scene).view, float4(getEntryCenter(view, entry), 1.0)).z;
            key         = uint2(~asuint(max(depth, 0.0)), entry);
        }
        blockKeys[e]    = key;
    }
    GroupMemoryBarrierWithGroupSync();
    for (uint k = 2; k <= SORT_BLOCK; k <<= 1)
        mergeBlock(blockStart, threadId.x, k, k >> 1);
    for (uint e = threadId.x; e < SORT_BLOCK; e += SORT_GROUP_SIZE)
        (*view).sortKeys[blockStart + e] = blockKeys[e];
}

[shader("compute")]
[numthreads(SORT_GROUP_SIZE, 1, 1)]
void sortMergeMain(uint3 dispatchId : SV_DispatchThreadID)
{
    GpuPtr<ParticleView> view  = pc.view;
    uint k              = 1u << ((pc.argument >> 8) & 0xFF);
    uint j              = 1u << (pc.argument & 0xFF);
    uint i              = getPairFirst(dispatchId.x, j);
    if (i + j >= (*view).sortCapacity)
        return;
    uint2 a             = (*view).sortKeys[i];
    uint2 b             = (*view).sortKeys[i + j];
    orderPair(a, b, (i & k) == 0);
    (*view).sortKeys[i]       = a;
    (*view).sortKeys[i + j]   = b;
}

[shader("compute")]
[numthreads(SORT_GROUP_SIZE, 1, 1)]
void sortLocalMergeMain(uint3 groupId : SV_GroupID, uint3 threadId : SV_GroupThreadID)
{
    GpuPtr<ParticleView> view  = pc.view;
    uint k              = 1u << ((pc.argument >> 8) & 0xFF);
    uint blockStart     = groupId.x * SORT_BLOCK;
    for (uint e = threadId.x; e < SORT_BLOCK; e += SORT_GROUP_SIZE)
        blockKeys[e]    = (*view).sortKeys[blockStart + e];
    GroupMemoryBarrierWithGroupSync();
    mergeBlock(blockStart, threadId.x, k, SORT_BLOCK >> 1);
    for (uint e = threadId.x; e < SORT_BLOCK; e += SORT_GROUP_SIZE)
        (*view).sortKeys[blockStart + e] = blockKeys[e];
}

[shader("compute")]
[numthreads(SORT_GROUP_SIZE, 1, 1)]
void sortWriteMain(uint3 dispatchId : SV_DispatchThreadID)
{
    GpuPtr<ParticleView> view  = pc.view;
    uint i              = dispatchId.x;
    if (i < getSortedCount(view))
        (*view).entries[(*view).listFirst[PARTICLE_BLEND_SORTED] + i] = (*view).sortKeys[i].y;
}

// ---- Drawing --------------------------------------------------------------------------------------------------------

struct ParticleVertex
{
    float4  clipPosition    : SV_Position;
    float4  color           : COLOR0;       // linear, times intensity, alpha
    float4  uv              : TEXCOORD0;    // this flipbook frame's uv, the next one's
    float3  shape           : TEXCOORD1;    // the corner in [-1, 1], the blend between the two frames
    float   depth           : TEXCOORD2;    // view depth, for soft particles
    nointerpolation uint texture : TEXCOORD3;   // the emitter's, and its softness: per particle, not read per pixel (P39)
    nointerpolation float softness : TEXCOORD6;
#if defined(RASM_FOG)
    float4  fog             : TEXCOORD7;    // the fog's light in front of it, and the share of its own that arrives: per corner, it changes little over a quad
#endif
#if defined(RASM_MOTION_VECTORS)
    float4  currentClip     : TEXCOORD4;
    float4  previousClip    : TEXCOORD5;
#endif
};

// A flipbook frame's corner of the atlas: frames run left to right, then top to bottom.
float2 getFlipbookUv(uint flipbook, uint frame, float2 corner)
{
    uint columns    = max(flipbook & 0xFF, 1u);
    uint rows       = max((flipbook >> 8) & 0xFF, 1u);
    float2 cell     = float2(float(frame % columns), float(frame / columns % rows));
    float2 uv       = float2(corner.x * 0.5 + 0.5, 0.5 - corner.y * 0.5);
    return (cell + uv) / float2(float(columns), float(rows));
}

// The index buffer is 0 1 2 2 1 3: vertex bit 0 is the corner's x, bit 1 its y. pc.argument is the list.
[shader("vertex")]
ParticleVertex vertMain(uint vertexId : SV_VertexID, uint instance : SV_InstanceID)
{
    GpuPtr<ParticleView> view      = pc.view;
    GpuPtr<SceneData> scene        = (*view).scene;
    GpuPtr<ParticleFrame> frame    = (*view).frame;
    uint entry              = (*view).entries[loadArrayField(view, listFirst, PARTICLE_VIEW_LIST_FIRST_OFFSET, pc.argument, uint) + instance];
    ParticleGroup group     = (*frame).groups[entry >> 8];
    GpuPtr<ParticleEmitterData> emitter = (*frame).emitters + group.emitter;
    GpuPtr<ParticleEmitterFrame> step = (*frame).emitterFrames + group.emitter;
    ParticleData particle   = (*frame).particles[group.first + (entry & 0xFF)];
    uint index              = particle.index;
    float lifetime          = getLifetime(emitter, index);
    float life              = saturate(particle.age / lifetime);

    float3 center           = toRenderSpace(scene, (*step).anchorHigh, (*step).anchorLow) + particle.position;
    float size              = getParticleSize(emitter, particle) * 0.5;
    float3 right            = (*scene).view[0].xyz;
    float3 up               = (*scene).view[1].xyz;
    float2 corner           = float2((vertexId & 1) != 0 ? 1.0 : -1.0, (vertexId & 2) != 0 ? 1.0 : -1.0);
    float3 axisX            = right * size;
    float3 axisY            = up * size;
    float3 lag              = particle.velocity - (*scene).view[2].xyz * dot(particle.velocity, (*scene).view[2].xyz);
    float stretch           = length(lag) * (*emitter).stretch;
    if ((*emitter).stretch > 0.0 && stretch > 1e-6)
    {
        // Along its velocity on screen, half the stretch behind it and half ahead.
        float3 along        = normalize(lag);
        axisX               = cross((*scene).view[2].xyz, along) * size;
        axisY               = along * (size + stretch * 0.5);
    }
    else
    {
        float angle         = 0.0;
        if (((*emitter).flags & PARTICLE_RANDOM_ROTATION) != 0)
            angle           = getRandom((*emitter).seed, index, STREAM_ROTATION) * 6.28318531;
        angle              += lerp((*emitter).spin.x, (*emitter).spin.y, getRandom((*emitter).seed, index, STREAM_SPIN)) * particle.age;
        float c             = cos(angle);
        float s             = sin(angle);
        float3 x            = axisX * c + axisY * s;
        axisY               = axisY * c - axisX * s;
        axisX               = x;
    }
    float3 position         = center + axisX * corner.x + axisY * corner.y;

    ParticleVertex output;
    output.clipPosition     = mul((*scene).projection, mul((*scene).view, float4(position, 1.0)));
    output.color            = getCurveColor(emitter, life) * float4(float3((*emitter).intensity), 1.0);
    output.depth            = -mul((*scene).view, float4(position, 1.0)).z;
    output.texture          = (*emitter).texture;
    output.softness         = (*emitter).softness;
#if defined(RASM_FOG)
    float share             = exp(-getFogDepth(scene, position));
    output.fog              = float4(getFogLight(scene, normalize(position)) * (1.0 - share), share);
#endif

    uint frames             = max((*emitter).flipbook >> 16, 1u);
    float frameTime         = (*emitter).flipbookFps > 0.0 ? particle.age * (*emitter).flipbookFps + getRandom((*emitter).seed, index, STREAM_FLIPBOOK) * float(frames) : life * float(frames - 1);
    float whole             = floor(frameTime);
    uint first              = uint(whole) % frames;
    uint next               = (*emitter).flipbookFps > 0.0 ? (first + 1) % frames : min(first + 1, frames - 1);
    output.uv               = float4(getFlipbookUv((*emitter).flipbook, first, corner), getFlipbookUv((*emitter).flipbook, next, corner));
    output.shape            = float3(corner, frameTime - whole);
#if defined(RASM_MOTION_VECTORS)
    // Where the frame before drew it: its step back along its velocity, through the frame before's view.
    output.currentClip      = removeJitter(scene, output.clipPosition);
    output.previousClip     = mul((*scene).previousViewProjection, float4(position - particle.velocity * (*step).dt, 1.0));
#endif
    return output;
}

// The particle's premultiplied color and alpha: its curve's color times its texture (or a soft round dot), faded where
// it nears the scene behind it (the depth copy) and the camera.
float4 shadeParticle(ParticleVertex input)
{
    GpuPtr<ParticleView> view      = pc.view;
    float4 texel;
    if (hasTexture(input.texture))
    {
        BindlessTexture texture   = getTextureNonUniform(input.texture);
        texel               = lerp(texture.Sample(input.uv.xy), texture.Sample(input.uv.zw), input.shape.z);
    }
    else
    {
        float fall          = saturate(1.0 - dot(input.shape.xy, input.shape.xy));
        texel               = float4(1.0, 1.0, 1.0, fall * fall);
    }
    float4 color            = input.color * texel;
    if (input.softness > 0.0)
    {
        if (notNull((*view).depth))
        {
            int2 pixel      = clamp(int2(input.clipPosition.xy), int2(0), int2((*view).depthWidth, (*view).depthHeight) - 1);
            float scene     = (*view).depth[pixel.y * (*view).depthWidth + pixel.x];
            color.a        *= saturate((scene - input.depth) / input.softness);
        }
        color.a            *= saturate((input.depth - (*(*view).scene).nearZ) / input.softness);
    }
#if defined(RASM_FOG) && defined(RASM_PARTICLE_ADDITIVE)
    color.rgb              *= input.fog.a;
#elif defined(RASM_FOG)
    color.rgb               = color.rgb * input.fog.a + input.fog.rgb;
#endif
    return float4(color.rgb * color.a, color.a);
}

#if defined(RASM_PARTICLE_WEIGHTED)
// Into the view's weighted target, as a weighted surface (passes/rasm.slang, RASM_WEIGHTED): the sums by weight, the
// coverage, and with motion the motion sums beside it.
struct FragmentOutput
{
    float4 accum    : SV_TARGET0;
    float4 coverage : SV_TARGET1;
};
#elif defined(RASM_MOTION_VECTORS)
struct FragmentOutput
{
    float4 color    : SV_TARGET0;
    float4 motion   : SV_TARGET1;
};
#else
struct FragmentOutput
{
    float4 color    : SV_TARGET0;
};
#endif

[shader("fragment")]
FragmentOutput fragMain(ParticleVertex input)
{
    float4 color            = shadeParticle(input);
    if (color.a <= 0.0 && all(color.rgb <= 0.0))
        discard;
    float2 motion           = float2(0.0);
#if defined(RASM_MOTION_VECTORS)
    motion                  = getMotion(input.currentClip, input.previousClip);
#endif
    FragmentOutput output;
#if defined(RASM_PARTICLE_WEIGHTED)
    float weight            = getWeight(getWeightedPlace((*pc.view).scene, input.depth));
    output.accum            = color * weight;
#if defined(RASM_MOTION_VECTORS)
    output.coverage         = float4(motion * color.a * weight, 0.0, color.a);
#else
    output.coverage         = color.aaaa;
#endif
#elif defined(RASM_PARTICLE_ADDITIVE)
    // Its light added (BlendMode::ADDITIVE_COLOR); its motion laid over the motion behind by its alpha, so TAA follows
    // a bright additive layer as it does an additive surface.
    output.color            = float4(color.rgb, 0.0);
#if defined(RASM_MOTION_VECTORS)
    output.motion           = float4(motion * color.a, 0.0, color.a);
#endif
#else
    // Premultiplied over what is behind (BlendMode::PREMULTIPLIED_ALPHA), its motion the same way.
    output.color            = color;
#if defined(RASM_MOTION_VECTORS)
    output.motion           = float4(motion * color.a, 0.0, color.a);
#endif
#endif
    return output;
}

// clang-format on
