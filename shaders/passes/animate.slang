// clang-format off
#include "animationTypes.slang"
#include "renderSpace.slang"

// The Animate pass's two dispatches. animateMain: one group per row of the animated entity table. It samples the
// entity's one clip into each node's local matrix and each morph weight, walks up the parents to each node's world
// matrix, writes each skin joint's matrix, and writes the matrices of the entity's animated sub-meshes, and a posed
// one's bounds. An entity that blends has the clip BLENDED_CLIP, which it skips as a stopped one. blendMain: one group
// per row of the blend table, those entities: it samples their tracks and blends them, layer over layer, into the
// local matrices and weights (the rules of src/renderer/animationPlayback.cpp), then poses from them as animateMain
// does. The two write different entities' ranges, so they need no barrier between them. The threads go over the
// nodes, weights, joints and sub-meshes in strides, so a mesh may have any number of them.

static const uint ANIMATE_GROUP_SIZE = 64;
static const float4 IDENTITY_ROTATION = float4(0.0, 0.0, 0.0, 1.0);

[[vk::push_constant]]
ConstantBuffer<AnimatePushConstants> pc;

// Each track's clip time and weight, and each layer's weight, at the frame's time.
groupshared float trackTimes[MAX_ANIMATION_TRACKS];
groupshared float trackWeights[MAX_ANIMATION_TRACKS];
groupshared int trackClips[MAX_ANIMATION_TRACKS];
groupshared uint trackLayers[MAX_ANIMATION_TRACKS];
groupshared float layerWeights[MAX_ANIMATION_LAYERS];
groupshared uint layerBlends[MAX_ANIMATION_LAYERS];
groupshared int layerMasks[MAX_ANIMATION_LAYERS];
#if defined(RASM_WGSL)
// GROUP_UNIFORM's words: WGSL allows the barriers only after returns that every thread takes alike, which it sees only
// in values read through workgroupUniformLoad.
groupshared uint uniformCount;
groupshared uint uniformRow;
groupshared int uniformClip;
#endif

// A node's local pose, or an additive layer's change of it.
struct NodePose
{
    float3 translation;
    float4 rotation;
    float3 scale;
};

// The weighted sum of a layer's tracks at a node.
struct LayerSum
{
    float3 translation;
    float4 rotation;
    float3 scale;
    float weight;
};

float getFade(float from, float to, float start, float end, float clock)
{
    if (clock >= end)
        return to;
    if (clock <= start)
        return from;
    return from + (to - from) * ((clock - start) / (end - start));
}

// A repeating clip wraps, a ping-pong goes forwards then back, the others hold their ends.
float getTrackTime(AnimationTrackData track, float clock)
{
    float time = track.phase + clock * track.speed;
    float duration = track.duration;
    if (duration <= 0.0)
        return 0.0;
    if (track.loop == LOOP_REPEAT)
        return time - floor(time / duration) * duration;
    if (track.loop == LOOP_PING_PONG)
    {
        float position = time - floor(time / (2.0 * duration)) * (2.0 * duration);
        return position <= duration ? position : 2.0 * duration - position;
    }
    return clamp(time, 0.0, duration);
}

// Its fade, and for a ONCE track the fade out that reaches 0 at its end.
float getTrackWeight(AnimationTrackData track, float clock)
{
    float weight = getFade(track.weightFrom, track.weightTo, track.fadeStart, track.fadeEnd, clock);
    if (track.endFade < 0.0)
        return weight;
    if (track.endFade > 0.0)
        return weight * saturate((track.endClock - clock) / track.endFade);
    return clock < track.endClock ? weight : 0.0;
}

// The one clip's time: AnimatedEntity::loop 1 wraps it, 0 holds its ends (a ping-pong blends).
float getClipTime(AnimatedEntity entity, float clock)
{
    float time = entity.phase + clock * entity.speed;
    if (entity.duration <= 0.0)
        return 0.0;
    if (entity.loop != 0)
        return time - floor(time / entity.duration) * entity.duration;
    return clamp(time, 0.0, entity.duration);
}

float4 loadValue(GpuPtr<AnimationMeshData> mesh, AnimationSamplerData sampler, uint value)
{
    GpuPtr<float> v = (*mesh).keys + sampler.firstValue + value * 4;
    return float4(v[0], v[1], v[2], v[3]);
}

// The shortest way between two unit quaternions.
float4 slerp(float4 a, float4 b, float t)
{
    float cosAngle = dot(a, b);
    if (cosAngle < 0.0)
    {
        b = -b;
        cosAngle = -cosAngle;
    }
    if (cosAngle > 0.9995)
        return normalize(lerp(a, b, t));
    float angle = acos(cosAngle);
    return (sin((1.0 - t) * angle) * a + sin(t * angle) * b) / sin(angle);
}

// glTF's sampling rules: before the first key the first value, after the last the last; STEP holds a key's value,
// LINEAR mixes two keys (slerp for a rotation), CUBICSPLINE is a Hermite curve with the keys' tangents.
float4 sampleChannel(GpuPtr<AnimationMeshData> mesh, int samplerIndex, float time, bool rotation)
{
    AnimationSamplerData sampler = (*mesh).samplers[samplerIndex];
    GpuPtr<float> times = (*mesh).keys + sampler.firstTime;
    bool cubic = sampler.interpolation == INTERPOLATION_CUBICSPLINE;
    uint last = sampler.keyCount - 1;
    if (last == 0 || time <= times[0])
        return loadValue(mesh, sampler, cubic ? 1 : 0);
    if (time >= times[last])
        return loadValue(mesh, sampler, cubic ? last * 3 + 1 : last);

    // times[low] <= time < times[high]
    uint low = 0;
    uint high = last;
    while (high - low > 1)
    {
        uint middle = (low + high) / 2;
        if (times[middle] <= time)
            low = middle;
        else
            high = middle;
    }
    float span = times[high] - times[low];
    float t = span > 0.0 ? (time - times[low]) / span : 0.0;

    if (sampler.interpolation == INTERPOLATION_STEP)
        return loadValue(mesh, sampler, low);
    if (!cubic)
    {
        float4 a = loadValue(mesh, sampler, low);
        float4 b = loadValue(mesh, sampler, high);
        return rotation ? slerp(a, b, t) : lerp(a, b, t);
    }

    float t2 = t * t;
    float t3 = t2 * t;
    float4 value0 = loadValue(mesh, sampler, low * 3 + 1);
    float4 out0 = loadValue(mesh, sampler, low * 3 + 2);
    float4 in1 = loadValue(mesh, sampler, high * 3);
    float4 value1 = loadValue(mesh, sampler, high * 3 + 1);
    float4 value = (2.0 * t3 - 3.0 * t2 + 1.0) * value0 + (t3 - 2.0 * t2 + t) * span * out0 + (-2.0 * t3 + 3.0 * t2) * value1 + (t3 - t2) * span * in1;
    return rotation ? normalize(value) : value;
}

// q or -q, whichever is nearer `to`: both turn the same way, and a blend never goes the long way round.
float4 alignRotation(float4 rotation, float4 to)
{
    return dot(rotation, to) < 0.0 ? -rotation : rotation;
}

// The quaternion a * b: b's turn, then a's.
float4 multiplyRotation(float4 a, float4 b)
{
    return float4(a.w * b.xyz + b.w * a.xyz + cross(a.xyz, b.xyz), a.w * b.w - dot(a.xyz, b.xyz));
}

// The rotation without its turn about the axis since the clip's first key. animationPose.cpp's removeTurn.
float4 removeTurn(float4 rotation, float4 first, float3 axis)
{
    float4 change = multiplyRotation(rotation, float4(-first.xyz, first.w));
    float4 turn = float4(axis * dot(change.xyz, axis), change.w);
    float size = dot(turn, turn);
    // Upside down, every turn is as good as any other.
    if (size < 1e-12)
        return rotation;
    return multiplyRotation(float4(-turn.xyz, turn.w) * rsqrt(size), rotation);
}

// What an additive clip adds: its pose's change from its first key.
NodePose getAdditiveDelta(NodePose pose, NodePose reference)
{
    float4 inverse = float4(-reference.rotation.xyz, reference.rotation.w) / max(dot(reference.rotation, reference.rotation), 1e-30);
    NodePose delta;
    delta.translation = pose.translation - reference.translation;
    delta.rotation = multiplyRotation(pose.rotation, inverse);
    DXIL_UNROLL
    for (uint i = 0; i < 3; ++i)
        delta.scale[i] = abs(reference.scale[i]) > 1e-12 ? pose.scale[i] / reference.scale[i] : 1.0;
    return delta;
}

// The first track's rotation is turned to the pose below it (an additive one to no turn), the next ones to the sum.
void addToLayer(inout LayerSum sum, NodePose pose, float weight, float4 reference)
{
    float4 rotation = alignRotation(pose.rotation, sum.weight > 0.0 ? sum.rotation : reference);
    sum.translation += weight * pose.translation;
    sum.rotation += weight * rotation;
    sum.scale += weight * pose.scale;
    sum.weight += weight;
}

// The layer's tracks blend by their weights; the layer covers the pose below by min(their sum, 1) times its weight
// (cover > 0). With one track of weight 1 the pose is the track's sample, to the bit.
void applyLayer(inout NodePose pose, LayerSum sum, float cover, bool additive)
{
    float3 translation = sum.translation / sum.weight;
    float4 rotation = sum.rotation / sum.weight;
    float3 scale = sum.scale / sum.weight;
    if (additive)
    {
        float4 turn = normalize(lerp(IDENTITY_ROTATION, alignRotation(rotation, IDENTITY_ROTATION), cover));
        pose.translation += cover * translation;
        pose.rotation = normalize(multiplyRotation(turn, pose.rotation));
        pose.scale *= lerp(float3(1.0), scale, cover);
        return;
    }
    if (cover >= 1.0)
    {
        pose.translation = translation;
        pose.rotation = rotation;
        pose.scale = scale;
        return;
    }
    float4 below = normalize(pose.rotation);
    pose.translation = lerp(pose.translation, translation, cover);
    pose.rotation = normalize(lerp(below, alignRotation(normalize(rotation), below), cover));
    pose.scale = lerp(pose.scale, scale, cover);
}

// A track's pose of a node: its clip's paths, the node's rest values for the others.
NodePose sampleNode(GpuPtr<AnimationMeshData> mesh, AnimationNodeData node, int translation, int rotation, int scale, float time)
{
    NodePose pose;
    pose.translation = node.translation;
    pose.rotation = node.rotation;
    pose.scale = node.scale;
    // One sampleChannel in a loop over the three paths, not three: with blendMain's other calls, nine copies of the key
    // search inlined into its loops were more than WARP's shader compiler took once GPU-based validation had patched
    // them (B45). The same samples, in the same order.
    [loop]
    for (uint path = 0; path < 3; ++path)
    {
        int sampler = path == 0 ? translation : (path == 1 ? rotation : scale);
        if (sampler < 0)
            continue;
        float4 value = sampleChannel(mesh, sampler, time, path == 1);
        if (path == 0)
            pose.translation = value.xyz;
        else if (path == 1)
            pose.rotation = value;
        else
            pose.scale = value.xyz;
    }
    return pose;
}

// The bits of the layers whose mask holds the node: its mask node is the node or one above it. Layers without a mask
// hold every node.
uint getNodeLayers(GpuPtr<AnimationMeshData> mesh, uint node, uint maskedLayers)
{
    if (maskedLayers == 0)
        return 0xF;
    uint inside = 0;
    int current = int(node);
    while (current >= 0)
    {
        for (uint l = 0; l < MAX_ANIMATION_LAYERS; ++l)
        {
            if (layerMasks[l] == current)
                inside |= 1u << l;
        }
        current = (*mesh).nodes[current].parent;
    }
    return ~maskedLayers | inside;
}

// The rows of translate * rotate * scale.
float3x4 composeTrs(float3 t, float4 q, float3 s)
{
    float3x4 m;
    m[0] = float4((1.0 - 2.0 * (q.y * q.y + q.z * q.z)) * s.x, 2.0 * (q.x * q.y - q.z * q.w) * s.y, 2.0 * (q.x * q.z + q.y * q.w) * s.z, t.x);
    m[1] = float4(2.0 * (q.x * q.y + q.z * q.w) * s.x, (1.0 - 2.0 * (q.x * q.x + q.z * q.z)) * s.y, 2.0 * (q.y * q.z - q.x * q.w) * s.z, t.y);
    m[2] = float4(2.0 * (q.x * q.z - q.y * q.w) * s.x, 2.0 * (q.y * q.z + q.x * q.w) * s.y, (1.0 - 2.0 * (q.x * q.x + q.y * q.y)) * s.z, t.z);
    return m;
}

// a * b for affine matrices given by their three rows.
float3x4 mulAffine(float3x4 a, float3x4 b)
{
    float3x4 m;
    DXIL_UNROLL
    for (uint i = 0; i < 3; ++i)
    {
        float4 row = a[i].x * b[0] + a[i].y * b[1] + a[i].z * b[2];
        m[i] = float4(row.xyz, row.w + a[i].w);
    }
    return m;
}

// Threads of the dispatch wrote the rows (storeRows) before a barrier, which every load sees (gpuPtr.slang).
float3x4 loadRows(GpuPtr<float4> rows)
{
    float3x4 m;
    m[0] = rows[0];
    m[1] = rows[1];
    m[2] = rows[2];
    return m;
}

void storeRows(GpuPtr<float4> rows, float3x4 m)
{
    rows[0] = m[0];
    rows[1] = m[1];
    rows[2] = m[2];
}

// The matrix's largest stretch, bounded from above as getWorldSphere does (frustumCulling.slang).
float getStretch(float3x4 m)
{
    float3 c0 = float3(m[0].x, m[1].x, m[2].x);
    float3 c1 = float3(m[0].y, m[1].y, m[2].y);
    float3 c2 = float3(m[0].z, m[1].z, m[2].z);
    float d01 = abs(dot(c0, c1));
    float d02 = abs(dot(c0, c2));
    float d12 = abs(dot(c1, c2));
    return sqrt(max(max(dot(c0, c0) + d01 + d02, dot(c1, c1) + d01 + d12), dot(c2, c2) + d02 + d12));
}

// How far the sub-mesh's morph targets can move a vertex: target t moves it by at most |w_t| times its longest
// position change, and the moves add up.
float getMorphGrowth(GpuPtr<AnimationFrame> frame, GpuPtr<AnimationMeshData> mesh, AnimatedEntity entity, AnimationSubMeshData subMesh)
{
    GeometryData morphed = (*frame).geometry[subMesh.geometryIndex];
    if (morphed.morphOffset < 0)
        return 0.0;
    float growth = 0.0;
    for (uint t = 0; t < morphed.morphTargetCount; ++t)
        growth += abs((*frame).weights[entity.firstWeight + subMesh.firstWeight + t]) * (*mesh).morphRadii[subMesh.firstMorphRadius + t];
    return growth;
}

// A joint's sphere, grown by the morph targets' moves, then moved by its joint matrix. A sphere with radius < 0 has no
// vertex.
float4 getPosedSphere(GpuPtr<AnimationFrame> frame, GpuPtr<AnimationMeshData> mesh, AnimatedEntity entity, AnimationSubMeshData subMesh, uint joint, float growth)
{
    float4 sphere = (*mesh).jointSpheres[subMesh.firstSphere + joint];
    if (sphere.w < 0.0)
        return sphere;
    float3x4 matrix = loadRows((*frame).joints + (entity.firstJoint + subMesh.firstJoint + joint) * 3);
    return float4(mul(matrix, float4(sphere.xyz, 1.0)), (sphere.w + growth) * getStretch(matrix));
}

// A skinned vertex is a weighted mix of its joints' matrices applied to it, and each of them puts it inside that
// joint's posed sphere. A sphere around all the posed spheres is convex, so it holds every mix: the center of their
// box, the radius to the farthest edge.
float4 getSkinnedBounds(GpuPtr<AnimationFrame> frame, GpuPtr<AnimationMeshData> mesh, AnimatedEntity entity, AnimationSubMeshData subMesh, float growth)
{
    float3 low = float3(1e30);
    float3 high = float3(-1e30);
    for (uint j = 0; j < subMesh.jointCount; ++j)
    {
        float4 sphere = getPosedSphere(frame, mesh, entity, subMesh, j, growth);
        if (sphere.w < 0.0)
            continue;
        low = min(low, sphere.xyz - sphere.w);
        high = max(high, sphere.xyz + sphere.w);
    }
    if (low.x > high.x)
        return float4(0.0);
    float3 center = (low + high) * 0.5;
    float radius = 0.0;
    for (uint j = 0; j < subMesh.jointCount; ++j)
    {
        float4 sphere = getPosedSphere(frame, mesh, entity, subMesh, j, growth);
        if (sphere.w >= 0.0)
            radius = max(radius, length(sphere.xyz - center) + sphere.w);
    }
    return float4(center, radius);
}

// transpose(inverse(m)): the cofactors over the determinant.
float3x3 getNormalMatrix(float3x3 m)
{
    float3 c0 = cross(m[1], m[2]);
    float3 c1 = cross(m[2], m[0]);
    float3 c2 = cross(m[0], m[1]);
    float determinant = dot(m[0], c0);
    float scale = abs(determinant) > 1e-30 ? 1.0 / determinant : 1.0;
    return float3x3(c0 * scale, c1 * scale, c2 * scale);
}

// From the local matrices and weights on: each node's world matrix, the joint matrices, and the animated sub-meshes'
// transforms and bounds, with the frame before's from the other slot. The same as animateMain's second half, which stays
// written out as it is so the one-clip path compiles to what it did before blending: change both together.
void poseFromLocals(GpuPtr<AnimationFrame> frame, AnimatedEntity entity, GpuPtr<AnimationMeshData> mesh, GpuPtr<float4> locals, uint thread)
{
    uint nodeCount = (*mesh).nodeCount;
    GpuPtr<float4> worlds = locals + nodeCount * 3;
    AllMemoryBarrierWithGroupSync();

    // Each node walks up its own parents, so no node waits for another's world matrix.
    for (uint n = thread; n < nodeCount; n += ANIMATE_GROUP_SIZE)
    {
        float3x4 world = loadRows(locals + n * 3);
        int parent = (*mesh).nodes[n].parent;
        while (parent >= 0)
        {
            world = mulAffine(loadRows(locals + uint(parent) * 3), world);
            parent = (*mesh).nodes[parent].parent;
        }
        storeRows(worlds + n * 3, world);
    }
    AllMemoryBarrierWithGroupSync();

    // A joint's matrix moves a bind-pose vertex with the joint: the node's world matrix now, times the inverse of the
    // one it had in the bind pose.
    for (uint j = thread; j < (*mesh).jointCount; j += ANIMATE_GROUP_SIZE)
    {
        AnimationJointData joint = (*mesh).joints[j];
        float3x4 inverseBind;
        inverseBind[0] = joint.inverseBind[0];
        inverseBind[1] = joint.inverseBind[1];
        inverseBind[2] = joint.inverseBind[2];
        storeRows((*frame).joints + (entity.firstJoint + j) * 3, mulAffine(loadRows(worlds + joint.node * 3), inverseBind));
    }
    AllMemoryBarrierWithGroupSync();

    // The other slot holds the frame before only when that frame ran this pass, and this entity's pose then.
    bool reset = (*frame).previousSync + 1 != (*frame).sync || entity.resetSync > (*frame).previousSync;
    for (uint k = thread; k < (*mesh).subMeshCount; k += ANIMATE_GROUP_SIZE)
    {
        AnimationSubMeshData subMesh = (*mesh).subMeshes[k];
        uint row = entity.firstTransform + k;

        // A skinned sub-mesh ignores its node (glTF): its joints place its vertices, and the entity places them all. A
        // morphed one that is not skinned follows its node, with the vertices the Skin pass morphs.
        // The entity's translation stays split in a high and a low part: the node's offset, turned and scaled by the
        // entity, is small and goes to the low part. Every view subtracts its own origin from them (toRenderSpace).
        InstanceTransform transform;
        float4x4 world = float4x4(float4(entity.entity[0].xyz, 0.0), float4(entity.entity[1].xyz, 0.0), float4(entity.entity[2].xyz, 0.0), float4(0.0, 0.0, 0.0, 1.0));
        transform.boundsCenter = float3(0.0);
        transform.boundsRadius = -1.0;
        transform.skinnedVertex = -1;
        transform.skinnedMotion = 0;
        float growth = getMorphGrowth(frame, mesh, entity, subMesh);
        if (subMesh.jointCount == 0)
        {
            float3x4 node = loadRows(worlds + subMesh.node * 3);
            world = mul(world, float4x4(node[0], node[1], node[2], float4(0.0, 0.0, 0.0, 1.0)));
            if (subMesh.vertexCount > 0)
            {
                GeometryData base = (*frame).geometry[subMesh.geometryIndex];
                transform.boundsCenter = base.boundsCenter;
                transform.boundsRadius = base.boundsRadius + growth;
            }
        }
        else
        {
            float4 bounds = getSkinnedBounds(frame, mesh, entity, subMesh, growth);
            transform.boundsCenter = bounds.xyz;
            transform.boundsRadius = bounds.w;
        }
        if (subMesh.vertexCount > 0)
        {
            transform.skinnedVertex = int(entity.firstSkinnedVertex + subMesh.firstSkinnedVertex);
            transform.skinnedMotion = reset ? 0 : 1;
        }
        DXIL_UNROLL
        for (uint i = 0; i < 3; ++i)
            transform.world[i] = float4(world[i].xyz, entity.entity[i].w);
        transform.translationLow = entity.translationLow + float3(world[0].w, world[1].w, world[2].w);
        transform.normalMatrix = getNormalMatrix((float3x3)world);
        // The frame before's rows, with its translation minus this one's (renderSpace.slang).
        InstanceTransform previous = reset ? transform : (*frame).previousTransforms[row];
        float3 moved = subtractSplit(float3(previous.world[0].w, previous.world[1].w, previous.world[2].w), previous.translationLow,
                                     float3(transform.world[0].w, transform.world[1].w, transform.world[2].w), transform.translationLow, pc.zero);
        DXIL_UNROLL
        for (uint i = 0; i < 3; ++i)
            transform.previousWorld[i] = float4(previous.world[i].xyz, moved[i]);
        (*frame).transforms[row] = transform;
    }
}

[shader("compute")]
[numthreads(ANIMATE_GROUP_SIZE, 1, 1)]
void blendMain(uint3 groupId : SV_GroupID, uint3 threadId : SV_GroupThreadID)
{
    GpuPtr<AnimationFrame> frame = pc.frame;
    // Uniform over the group, so no thread is left waiting at a barrier.
    GROUP_UNIFORM(uint, blendCount, uniformCount, (*frame).blendCount);
    if (groupId.x >= blendCount)
        return;
    GpuPtr<AnimationBlendData> blend = (*frame).blends + groupId.x;
    GROUP_UNIFORM(uint, entityRow, uniformRow, (*blend).entityRow);
    if (entityRow == NO_BLEND_ROW)
        return;
    AnimatedEntity entity = (*frame).entities[entityRow];
    GROUP_UNIFORM(int, clip, uniformClip, entity.clip);
    if (clip != BLENDED_CLIP)
        return;

    GpuPtr<AnimationMeshData> mesh = entity.mesh;
    uint nodeCount = (*mesh).nodeCount;
    uint weightCount = (*mesh).weightCount;
    uint trackCount = (*blend).trackCount;
    uint channelRow = nodeCount * 3 + weightCount;
    GpuPtr<float4> locals = (*frame).pose + entity.firstNode * 6;
    int rootNode = (*blend).rootNode;
    float3 rootUp = (*blend).rootUp;

    // Each track's time and weight and each layer's weight, once for the group.
    if (threadId.x < trackCount)
    {
        AnimationTrackData track = loadArrayField(blend, tracks, ANIMATION_BLEND_TRACKS_OFFSET, threadId.x, AnimationTrackData);
        trackTimes[threadId.x] = getTrackTime(track, (*frame).clock);
        trackWeights[threadId.x] = getTrackWeight(track, (*frame).clock);
        trackClips[threadId.x] = track.clip;
        trackLayers[threadId.x] = track.layer;
    }
    if (threadId.x < MAX_ANIMATION_LAYERS)
    {
        AnimationLayerData layer = loadArrayField(blend, layers, ANIMATION_BLEND_LAYERS_OFFSET, threadId.x, AnimationLayerData);
        layerWeights[threadId.x] = getFade(layer.weightFrom, layer.weightTo, layer.fadeStart, layer.fadeEnd, (*frame).clock);
        layerBlends[threadId.x] = layer.blend;
        layerMasks[threadId.x] = layer.maskNode;
    }
    GroupMemoryBarrierWithGroupSync();
    uint maskedLayers = 0;
    for (uint l = 0; l < MAX_ANIMATION_LAYERS; ++l)
    {
        if (layerMasks[l] >= 0)
            maskedLayers |= 1u << l;
    }

    // Layer over layer, from the rest pose up. A node that no track moves keeps its rest matrix.
    for (uint n = threadId.x; n < nodeCount; n += ANIMATE_GROUP_SIZE)
    {
        AnimationNodeData node = (*mesh).nodes[n];
        uint nodeLayers = getNodeLayers(mesh, n, maskedLayers);
        NodePose pose;
        pose.translation = node.translation;
        pose.rotation = node.rotation;
        pose.scale = node.scale;
        bool moved = false;
        uint t = 0;
        while (t < trackCount)
        {
            uint layer = trackLayers[t];
            bool additive = layerBlends[layer] == BLEND_ADDITIVE;
            LayerSum sum = {};
            for (; t < trackCount && trackLayers[t] == layer; ++t)
            {
                if (trackWeights[t] <= 0.0 || ((nodeLayers >> layer) & 1) == 0)
                    continue;
                GpuPtr<int> channels = (*mesh).channels + uint(trackClips[t]) * channelRow + n * 3;
                int translation = channels[0];
                int rotation = channels[1];
                int scale = channels[2];
                if (translation < 0 && rotation < 0 && scale < 0)
                    continue;
                NodePose sample = sampleNode(mesh, node, translation, rotation, scale, trackTimes[t]);
                bool isRoot = int(n) == rootNode;
                if (isRoot || additive)
                {
                    // Sampled once for root motion and the additive change: each copy of the key search in this loop
                    // counts on WARP (sampleNode's comment, B68).
                    NodePose first = sampleNode(mesh, node, translation, rotation, scale, 0.0);
                    // Root motion: the root's translation stays at the first key, and the application moves the entity.
                    if (isRoot && translation >= 0)
                        sample.translation = first.translation;
                    if (isRoot && rotation >= 0 && any(rootUp != 0.0))
                        sample.rotation = removeTurn(sample.rotation, first.rotation, rootUp);
                    if (additive)
                        sample = getAdditiveDelta(sample, first);
                }
                addToLayer(sum, sample, trackWeights[t], additive ? IDENTITY_ROTATION : pose.rotation);
            }
            float cover = min(sum.weight, 1.0) * layerWeights[layer];
            if (sum.weight > 0.0 && cover > 0.0)
            {
                // additive, not layerBlends[layer] again: Slang 2026.2's HLSL reads that as layerBlends[trackLayers[t]],
                // with t past the layer by now (B42).
                applyLayer(pose, sum, cover, additive);
                moved = true;
            }
        }
        float3x4 local;
        if (moved)
            local = composeTrs(pose.translation, normalize(pose.rotation), pose.scale);
        else
        {
            local[0] = node.rest[0];
            local[1] = node.rest[1];
            local[2] = node.rest[2];
        }
        storeRows(locals + n * 3, local);
    }
    // A weight is setMorphWeights's, else its tracks' blended as the nodes' are (masks aside), else its rest weight.
    for (uint w = threadId.x; w < weightCount; w += ANIMATE_GROUP_SIZE)
    {
        float weight = (*frame).weightOverrides[entity.firstWeight + w];
        if (asuint(weight) == NO_WEIGHT_OVERRIDE)
        {
            weight = (*mesh).weights[w];
            uint t = 0;
            while (t < trackCount)
            {
                uint layer = trackLayers[t];
                bool additive = layerBlends[layer] == BLEND_ADDITIVE;
                float sum = 0.0;
                float sumWeight = 0.0;
                for (; t < trackCount && trackLayers[t] == layer; ++t)
                {
                    int sampler = (*mesh).channels[uint(trackClips[t]) * channelRow + nodeCount * 3 + w];
                    if (trackWeights[t] <= 0.0 || sampler < 0)
                        continue;
                    float value = sampleChannel(mesh, sampler, trackTimes[t], false).x;
                    if (additive)
                        value -= sampleChannel(mesh, sampler, 0.0, false).x;
                    sum += trackWeights[t] * value;
                    sumWeight += trackWeights[t];
                }
                float cover = min(sumWeight, 1.0) * layerWeights[layer];
                if (sumWeight <= 0.0 || cover <= 0.0)
                    continue;
                float value = sum / sumWeight;
                if (additive)
                    weight += cover * value;
                else
                    weight = cover >= 1.0 ? value : lerp(weight, value, cover);
            }
        }
        (*frame).weights[entity.firstWeight + w] = weight;
    }
    poseFromLocals(frame, entity, mesh, locals, threadId.x);
}

// A thread per attached sub-mesh, after animateMain and blendMain posed the parents: the parent entity's matrix, times
// its node's world matrix, times the child's local rows, split in a high and a low part as animateMain does.
[shader("compute")]
[numthreads(ANIMATE_GROUP_SIZE, 1, 1)]
void attachMain(uint3 dispatchId : SV_DispatchThreadID)
{
    GpuPtr<AnimationFrame> frame = pc.frame;
    if (dispatchId.x >= (*frame).attachmentCount)
        return;
    AnimationAttachmentData attachment = (*frame).attachments[dispatchId.x];
    if (attachment.parentRow == NO_PARENT_ROW)
        return;
    AnimatedEntity parent = (*frame).entities[attachment.parentRow];
    GpuPtr<AnimationMeshData> mesh = parent.mesh;
    GpuPtr<float4> worlds = (*frame).pose + parent.firstNode * 6 + (*mesh).nodeCount * 3;
    float3x4 local;
    local[0] = attachment.local[0];
    local[1] = attachment.local[1];
    local[2] = attachment.local[2];
    float3x4 offset = mulAffine(loadRows(worlds + attachment.node * 3), local);

    InstanceTransform transform;
    float4x4 world = float4x4(float4(parent.entity[0].xyz, 0.0), float4(parent.entity[1].xyz, 0.0), float4(parent.entity[2].xyz, 0.0), float4(0.0, 0.0, 0.0, 1.0));
    world = mul(world, float4x4(offset[0], offset[1], offset[2], float4(0.0, 0.0, 0.0, 1.0)));
    transform.boundsCenter = float3(0.0);
    transform.boundsRadius = -1.0;
    transform.skinnedVertex = -1;
    transform.skinnedMotion = 0;
    DXIL_UNROLL
    for (uint i = 0; i < 3; ++i)
        transform.world[i] = float4(world[i].xyz, parent.entity[i].w);
    transform.translationLow = parent.translationLow + float3(world[0].w, world[1].w, world[2].w);
    transform.normalMatrix = getNormalMatrix((float3x3)world);
    // The other slot holds the frame before only when that frame ran this pass, with the child and its parent posed.
    uint resetSync = max(attachment.resetSync, parent.resetSync);
    bool reset = (*frame).previousSync + 1 != (*frame).sync || resetSync > (*frame).previousSync;
    InstanceTransform previous = reset ? transform : (*frame).previousTransforms[attachment.transformRow];
    float3 moved = subtractSplit(float3(previous.world[0].w, previous.world[1].w, previous.world[2].w), previous.translationLow,
                                 float3(transform.world[0].w, transform.world[1].w, transform.world[2].w), transform.translationLow, pc.zero);
    DXIL_UNROLL
    for (uint i = 0; i < 3; ++i)
        transform.previousWorld[i] = float4(previous.world[i].xyz, moved[i]);
    (*frame).transforms[attachment.transformRow] = transform;
}

[shader("compute")]
[numthreads(ANIMATE_GROUP_SIZE, 1, 1)]
void animateMain(uint3 groupId : SV_GroupID, uint3 threadId : SV_GroupThreadID)
{
    GpuPtr<AnimationFrame> frame = pc.frame;
    // Uniform over the group, so no thread is left waiting at a barrier.
    GROUP_UNIFORM(uint, entityCount, uniformCount, (*frame).entityCount);
    if (groupId.x >= entityCount)
        return;
    AnimatedEntity entity = (*frame).entities[groupId.x];
    GROUP_UNIFORM(int, clip, uniformClip, entity.clip);
    if (clip < 0)
        return;

    GpuPtr<AnimationMeshData> mesh = entity.mesh;
    uint nodeCount = (*mesh).nodeCount;
    float time = getClipTime(entity, (*frame).clock);
    uint weightCount = (*mesh).weightCount;
    GpuPtr<int32_t> channels = (*mesh).channels + uint(entity.clip) * (nodeCount * 3 + weightCount);
    GpuPtr<float4> locals = (*frame).pose + entity.firstNode * 6;
    GpuPtr<float4> worlds = locals + nodeCount * 3;

    for (uint n = threadId.x; n < nodeCount; n += ANIMATE_GROUP_SIZE)
    {
        AnimationNodeData node = (*mesh).nodes[n];
        int translation = channels[n * 3];
        int rotation = channels[n * 3 + 1];
        int scale = channels[n * 3 + 2];
        float3x4 local;
        if (translation < 0 && rotation < 0 && scale < 0)
        {
            local[0] = node.rest[0];
            local[1] = node.rest[1];
            local[2] = node.rest[2];
        }
        else
        {
            float3 t = translation >= 0 ? sampleChannel(mesh, translation, time, false).xyz : node.translation;
            float4 q = rotation >= 0 ? sampleChannel(mesh, rotation, time, true) : node.rotation;
            float3 s = scale >= 0 ? sampleChannel(mesh, scale, time, false).xyz : node.scale;
            local = composeTrs(t, normalize(q), s);
        }
        storeRows(locals + n * 3, local);
    }
    // A weight is setMorphWeights's, else its clip's, else its rest weight.
    for (uint w = threadId.x; w < weightCount; w += ANIMATE_GROUP_SIZE)
    {
        float weight = (*frame).weightOverrides[entity.firstWeight + w];
        if (asuint(weight) == NO_WEIGHT_OVERRIDE)
        {
            int sampler = channels[nodeCount * 3 + w];
            weight = sampler >= 0 ? sampleChannel(mesh, sampler, time, false).x : (*mesh).weights[w];
        }
        (*frame).weights[entity.firstWeight + w] = weight;
    }
    AllMemoryBarrierWithGroupSync();

    // Each node walks up its own parents, so no node waits for another's world matrix.
    for (uint n = threadId.x; n < nodeCount; n += ANIMATE_GROUP_SIZE)
    {
        float3x4 world = loadRows(locals + n * 3);
        int parent = (*mesh).nodes[n].parent;
        while (parent >= 0)
        {
            world = mulAffine(loadRows(locals + uint(parent) * 3), world);
            parent = (*mesh).nodes[parent].parent;
        }
        storeRows(worlds + n * 3, world);
    }
    AllMemoryBarrierWithGroupSync();

    // A joint's matrix moves a bind-pose vertex with the joint: the node's world matrix now, times the inverse of the
    // one it had in the bind pose.
    for (uint j = threadId.x; j < (*mesh).jointCount; j += ANIMATE_GROUP_SIZE)
    {
        AnimationJointData joint = (*mesh).joints[j];
        float3x4 inverseBind;
        inverseBind[0] = joint.inverseBind[0];
        inverseBind[1] = joint.inverseBind[1];
        inverseBind[2] = joint.inverseBind[2];
        storeRows((*frame).joints + (entity.firstJoint + j) * 3, mulAffine(loadRows(worlds + joint.node * 3), inverseBind));
    }
    AllMemoryBarrierWithGroupSync();

    // The other slot holds the frame before only when that frame ran this pass, and this entity's pose then.
    bool reset = (*frame).previousSync + 1 != (*frame).sync || entity.resetSync > (*frame).previousSync;
    for (uint k = threadId.x; k < (*mesh).subMeshCount; k += ANIMATE_GROUP_SIZE)
    {
        AnimationSubMeshData subMesh = (*mesh).subMeshes[k];
        uint row = entity.firstTransform + k;

        // A skinned sub-mesh ignores its node (glTF): its joints place its vertices, and the entity places them all. A
        // morphed one that is not skinned follows its node, with the vertices the Skin pass morphs.
        // The entity's translation stays split in a high and a low part: the node's offset, turned and scaled by the
        // entity, is small and goes to the low part. Every view subtracts its own origin from them (toRenderSpace).
        InstanceTransform transform;
        float4x4 world = float4x4(float4(entity.entity[0].xyz, 0.0), float4(entity.entity[1].xyz, 0.0), float4(entity.entity[2].xyz, 0.0), float4(0.0, 0.0, 0.0, 1.0));
        transform.boundsCenter = float3(0.0);
        transform.boundsRadius = -1.0;
        transform.skinnedVertex = -1;
        transform.skinnedMotion = 0;
        float growth = getMorphGrowth(frame, mesh, entity, subMesh);
        if (subMesh.jointCount == 0)
        {
            float3x4 node = loadRows(worlds + subMesh.node * 3);
            world = mul(world, float4x4(node[0], node[1], node[2], float4(0.0, 0.0, 0.0, 1.0)));
            if (subMesh.vertexCount > 0)
            {
                GeometryData base = (*frame).geometry[subMesh.geometryIndex];
                transform.boundsCenter = base.boundsCenter;
                transform.boundsRadius = base.boundsRadius + growth;
            }
        }
        else
        {
            float4 bounds = getSkinnedBounds(frame, mesh, entity, subMesh, growth);
            transform.boundsCenter = bounds.xyz;
            transform.boundsRadius = bounds.w;
        }
        if (subMesh.vertexCount > 0)
        {
            transform.skinnedVertex = int(entity.firstSkinnedVertex + subMesh.firstSkinnedVertex);
            transform.skinnedMotion = reset ? 0 : 1;
        }
        DXIL_UNROLL
        for (uint i = 0; i < 3; ++i)
            transform.world[i] = float4(world[i].xyz, entity.entity[i].w);
        transform.translationLow = entity.translationLow + float3(world[0].w, world[1].w, world[2].w);
        transform.normalMatrix = getNormalMatrix((float3x3)world);
        // The frame before's rows, with its translation minus this one's (renderSpace.slang).
        InstanceTransform previous = reset ? transform : (*frame).previousTransforms[row];
        float3 moved = subtractSplit(float3(previous.world[0].w, previous.world[1].w, previous.world[2].w), previous.translationLow,
                                     float3(transform.world[0].w, transform.world[1].w, transform.world[2].w), transform.translationLow, pc.zero);
        DXIL_UNROLL
        for (uint i = 0; i < 3; ++i)
            transform.previousWorld[i] = float4(previous.world[i].xyz, moved[i]);
        (*frame).transforms[row] = transform;
    }
}
// clang-format on
