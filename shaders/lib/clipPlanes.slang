// clang-format off
#pragma once

#include "core.slang"

// The camera's clip planes (Renderer::setCameraClipPlanes), in render space: a point is cut away behind any of them. A
// shaded mesh is cut per pixel in the RASM_CLIP variants of rasm.slang, which only a view with planes draws with, since a
// discard costs the early depth test. Points are kept or dropped by their centre, and culling drops whole draws.
// A cascade's view has planes of its own: its casters lie inside them (getCasterPlanes), and only culling reads them.
// The count is read once, before the loop: read in the loop's condition, it hung the GPU on Metal.
bool isClipped(GpuPtr<SceneData> scene, float3 position)
{
    uint count = min((*scene).clipPlaneCount, MAX_CLIP_PLANES);
    for (uint i = 0; i < count; ++i)
    {
        float4 plane = loadArrayField(scene, clipPlanes, SCENE_CLIP_PLANES_OFFSET, i, float4);
        if (dot(plane.xyz, position) + plane.w < 0.0)
            return true;
    }
    return false;
}

// Whether all of a sphere of the instance's material is cut away. Without planes it reads one word.
bool isSphereClipped(GpuPtr<SceneData> scene, GpuPtr<InstanceData> instance, float3 center, float radius)
{
    uint count = min((*scene).clipPlaneCount, MAX_CLIP_PLANES);
    if (count == 0 || ((*((*scene).materialsPtr + (*instance).materialIndex)).flags & MATERIAL_UNCLIPPED) != 0)
        return false;
    for (uint i = 0; i < count; ++i)
    {
        float4 plane = loadArrayField(scene, clipPlanes, SCENE_CLIP_PLANES_OFFSET, i, float4);
        if (dot(plane.xyz, center) + plane.w < -radius)
            return true;
    }
    return false;
}

// Whether a section of the instance may have an inside to fill: a closed mesh that the planes cut, with a sphere that
// one of them crosses.
bool isSphereCut(GpuPtr<SceneData> scene, GpuPtr<InstanceData> instance, float3 center, float radius)
{
    if (((*instance).flags & INSTANCE_CLOSED) == 0 || ((*((*scene).materialsPtr + (*instance).materialIndex)).flags & MATERIAL_UNCLIPPED) != 0)
        return false;
    uint count = min((*scene).clipPlaneCount, MAX_CLIP_PLANES);
    for (uint i = 0; i < count; ++i)
    {
        float4 plane = loadArrayField(scene, clipPlanes, SCENE_CLIP_PLANES_OFFSET, i, float4);
        if (abs(dot(plane.xyz, center) + plane.w) <= radius)
            return true;
    }
    return false;
}
// clang-format on
