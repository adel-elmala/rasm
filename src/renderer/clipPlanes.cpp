#include "renderer/clipPlanes.h"

#include "spdlog/spdlog.h"

#include <cmath>
#include <cstdint>

namespace rasm
{
    ClipPlanes makeClipBox(const glm::dvec3 &center, const glm::dvec3 &halfSize, const glm::quat &orientation)
    {
        const glm::dquat turn = glm::normalize(glm::dquat(orientation));
        ClipPlanes clip;
        for (uint32_t axis = 0; axis < 3; ++axis)
        {
            glm::dvec3 local(0.0);
            local[static_cast<glm::length_t>(axis)] = 1.0;
            const glm::dvec3 outward = turn * local;
            const glm::dvec3 reach = outward * halfSize[static_cast<glm::length_t>(axis)];
            clip.planes[clip.count++] = {.point = center + reach, .normal = glm::vec3(-outward)};
            clip.planes[clip.count++] = {.point = center - reach, .normal = glm::vec3(outward)};
        }
        return clip;
    }

    // The checks are written so that NaN fails them.
    bool checkClipPlanes(const ClipPlanes &clip)
    {
        if (clip.count > MAX_CLIP_PLANES)
        {
            spdlog::error("A camera has at most {} clip planes, got {}.", MAX_CLIP_PLANES, clip.count);
            return false;
        }
        for (uint32_t i = 0; i < clip.count; ++i)
        {
            const ClipPlane &plane = clip.planes[i];
            const float length = glm::length(plane.normal);
            if (!(std::isfinite(plane.point.x) && std::isfinite(plane.point.y) && std::isfinite(plane.point.z) && std::isfinite(length) && length > 1e-6f))
            {
                spdlog::error("Clip plane {} needs a finite point and a finite normal that is not 0.", i);
                return false;
            }
        }
        return true;
    }

    bool isCutAway(const ClipPlanes &clip, const glm::dvec3 &position)
    {
        for (uint32_t i = 0; i < clip.count; ++i)
        {
            if (glm::dot(glm::dvec3(clip.planes[i].normal), position - clip.planes[i].point) < 0.0)
                return true;
        }
        return false;
    }

    // The distance is taken in doubles, so a plane far from the world's origin cuts as exactly as one near it.
    void writeClipPlanes(const ClipPlanes &clip, const glm::dvec3 &origin, gfx::SceneData &sceneData)
    {
        sceneData.clipPlaneCount = clip.count;
        for (uint32_t i = 0; i < clip.count; ++i)
        {
            const glm::dvec3 normal = glm::normalize(glm::dvec3(clip.planes[i].normal));
            sceneData.clipPlanes[i] = glm::vec4(glm::vec3(normal), static_cast<float>(glm::dot(normal, origin - clip.planes[i].point)));
        }
    }
}
