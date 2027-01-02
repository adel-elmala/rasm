#include "renderer/shadowCascades.h"

#include "glm/gtc/matrix_transform.hpp"

#include <algorithm>
#include <cmath>

namespace rasm
{
    glm::uvec2 getCascadeGrid(uint32_t count)
    {
        return {count > 1 ? 2u : 1u, count > 2 ? 2u : 1u};
    }

    glm::uvec2 getCascadeCell(uint32_t count, uint32_t cascade)
    {
        const uint32_t columns = getCascadeGrid(count).x;
        return {cascade % columns, cascade / columns};
    }

    // Each split is where a cascade ends, as a view depth. A logarithmic split gives every cascade the same ratio of
    // far to near, so the texels on screen stay the same size; an even split gives the far cascades more of the
    // near ones' detail. splitLambda mixes the two. The last split is distance. An orthographic camera's near plane
    // can be at or behind it, where only the even split exists.
    void getShadowSplits(float nearZ, float distance, float splitLambda, uint32_t count, float *splits)
    {
        for (uint32_t i = 1; i <= count; ++i)
        {
            const float t = static_cast<float>(i) / static_cast<float>(count);
            const float even = nearZ + (distance - nearZ) * t;
            const float logarithmic = nearZ > 0.0f ? nearZ * std::pow(distance / nearZ, t) : even;
            splits[i - 1] = splitLambda * logarithmic + (1.0f - splitLambda) * even;
        }
        splits[count - 1] = distance;
    }

    ShadowCascade fitShadowBox(const glm::dvec3 &center, float radius, const glm::vec3 &lightDirection, uint32_t mapSize, float casterDistance)
    {
        const glm::dvec3 forward = glm::normalize(glm::dvec3(lightDirection));
        const glm::dvec3 up = std::abs(forward.y) > 0.99 ? glm::dvec3(0.0, 0.0, 1.0) : glm::dvec3(0.0, 1.0, 0.0);
        const glm::dmat4 rotation = glm::lookAt(glm::dvec3(0.0), forward, up);
        const double texel = 2.0 * static_cast<double>(radius) / static_cast<double>(mapSize);
        glm::dvec3 lightCenter = glm::dvec3(rotation * glm::dvec4(center, 1.0));
        lightCenter.x = std::floor(lightCenter.x / texel) * texel;
        lightCenter.y = std::floor(lightCenter.y / texel) * texel;
        const glm::dvec3 snapped = glm::dvec3(glm::transpose(rotation) * glm::dvec4(lightCenter, 1.0));

        const glm::dvec3 eye = snapped - forward * static_cast<double>(radius + casterDistance);
        ShadowCascade cascade;
        cascade.view = glm::lookAt(eye, eye + forward, up);
        // Reversed-Z, like every RASM projection: the near plane is depth 1.
        cascade.projection = glm::ortho(-radius, radius, -radius, radius, 2.0f * radius + casterDistance, 0.0f);
        return cascade;
    }

    // The cascade covers the slice of the camera's view between nearDepth and farDepth with the smallest sphere
    // centred on the view axis. The sphere depends only on the projection and the depths, so turning the camera does
    // not change its size, and the map's texels keep their size in the world. The box is moved in whole texels along
    // the light's axes, so moving the camera does not move the texel grid either: shadow edges do not crawl. Casters up
    // to casterDistance in front of the sphere, toward the light, are in the box too. The grid is the world's, in
    // doubles, so it stays put far from the origin too, whatever render space the views draw in.
    ShadowCascade fitShadowCascade(const glm::mat4 &cameraProjection, const glm::dmat4 &cameraWorld, const glm::vec3 &lightDirection, float nearDepth, float farDepth, uint32_t mapSize, float casterDistance)
    {
        // A perspective slice widens with depth, half its diagonal is depth * halfDiagonal; an orthographic one keeps
        // halfDiagonal.
        const bool perspective = cameraProjection[3][3] == 0.0f;
        const float halfWidth = 1.0f / cameraProjection[0][0];
        const float halfHeight = 1.0f / cameraProjection[1][1];
        const float halfDiagonal = std::sqrt(halfWidth * halfWidth + halfHeight * halfHeight);
        const glm::vec2 axis = perspective ? glm::vec2(0.0f) : glm::vec2(-cameraProjection[3][0] * halfWidth, -cameraProjection[3][1] * halfHeight);
        const float nearRadius = perspective ? nearDepth * halfDiagonal : halfDiagonal;
        const float farRadius = perspective ? farDepth * halfDiagonal : halfDiagonal;

        // The depth on the axis that is as far from the near corners as from the far ones.
        float centerDepth = (farDepth * farDepth + farRadius * farRadius - nearDepth * nearDepth - nearRadius * nearRadius) / (2.0f * (farDepth - nearDepth));
        centerDepth = std::clamp(centerDepth, nearDepth, farDepth);
        const float nearDistance = std::sqrt((centerDepth - nearDepth) * (centerDepth - nearDepth) + nearRadius * nearRadius);
        const float farDistance = std::sqrt((farDepth - centerDepth) * (farDepth - centerDepth) + farRadius * farRadius);
        const float radius = std::max(nearDistance, farDistance);
        const glm::dvec3 center = glm::dvec3(cameraWorld * glm::dvec4(glm::dvec2(axis), -static_cast<double>(centerDepth), 1.0));

        return fitShadowBox(center, radius, lightDirection, mapSize, casterDistance);
    }

    // The planes around every caster whose shadow can reach the slice of the camera's view between nearDepth and
    // farDepth: the slice, swept toward the light. A sphere behind one of them throws no shadow into the slice. They are
    // the slice's faces that look away from the light, and a plane along the light through each edge between such a face
    // and one that looks at it, all moved out by margin, in cameraView's space. At most MAX_CLIP_PLANES are written: one
    // left out only keeps more casters.
    uint32_t getCasterPlanes(const glm::mat4 &cameraProjection, const glm::mat4 &cameraView, const glm::vec3 &lightDirection, float nearDepth, float farDepth, float margin, glm::vec4 (&planes)[MAX_CLIP_PLANES])
    {
        // Corner bits: 1 is right, 2 is top, 4 is far.
        const bool perspective = cameraProjection[3][3] == 0.0f;
        const glm::mat4 cameraWorld = glm::inverse(cameraView);
        glm::vec3 corners[8];
        glm::vec3 center(0.0f);
        for (uint32_t i = 0; i < 8; ++i)
        {
            const float depth = (i & 4) != 0 ? farDepth : nearDepth;
            const glm::vec2 ndc((i & 1) != 0 ? 1.0f : -1.0f, (i & 2) != 0 ? 1.0f : -1.0f);
            const glm::vec2 scale(cameraProjection[0][0], cameraProjection[1][1]);
            const glm::vec2 side = perspective ? (ndc + glm::vec2(cameraProjection[2])) / scale * depth : (ndc - glm::vec2(cameraProjection[3])) / scale;
            corners[i] = glm::vec3(cameraWorld * glm::vec4(side, -depth, 1.0f));
            center += corners[i] / 8.0f;
        }

        uint32_t count = 0;
        const glm::vec3 toLight = -glm::normalize(lightDirection);
        const auto addPlane = [&](const glm::vec3 &normal, const glm::vec3 &point)
        {
            if (count < MAX_CLIP_PLANES)
                planes[count++] = glm::vec4(normal, margin - glm::dot(normal, point));
        };

        // Face 2a + s holds the corners whose bit a is s. Each axis has its far, top or right face first.
        bool kept[6] = {};
        glm::vec3 normals[6];
        for (uint32_t axis = 0; axis < 3; ++axis)
        {
            const uint32_t u = 1u << ((axis + 1) % 3);
            const uint32_t v = 1u << ((axis + 2) % 3);
            for (uint32_t side = 0; side < 2; ++side)
            {
                const uint32_t face = 2 * axis + side;
                const uint32_t corner = side << axis;
                // The diagonals: at a near plane close to 0, that face's edges are short, and its diagonals no shorter.
                glm::vec3 normal = glm::normalize(glm::cross(corners[corner | u | v] - corners[corner], corners[corner | u] - corners[corner | v]));
                normals[face] = glm::dot(normal, center - corners[corner]) < 0.0f ? -normal : normal;
                kept[face] = glm::dot(normals[face], toLight) >= 0.0f;
            }
        }
        for (uint32_t axis = 0; axis < 3; ++axis)
        {
            for (uint32_t side = 2; side-- > 0;)
            {
                if (kept[2 * axis + side])
                    addPlane(normals[2 * axis + side], corners[side << axis]);
            }
        }
        // The edge along axis, at the sides a and b of the two other axes, is between those two faces.
        for (uint32_t axis = 0; axis < 3; ++axis)
        {
            const uint32_t aAxis = (axis + 1) % 3;
            const uint32_t bAxis = (axis + 2) % 3;
            for (uint32_t i = 0; i < 4; ++i)
            {
                const uint32_t a = i & 1;
                const uint32_t b = i >> 1;
                if (kept[2 * aAxis + a] == kept[2 * bAxis + b])
                    continue;
                const uint32_t corner = (a << aAxis) | (b << bAxis);
                const glm::vec3 edge = corners[corner | (1u << axis)] - corners[corner];
                const glm::vec3 normal = glm::cross(edge, toLight);
                const float length = glm::length(normal);
                // Along the light, an edge has no such plane: what is left of the cross product is rounding.
                if (!(length > 1e-3f * glm::length(edge)))
                    continue;
                addPlane(glm::dot(normal, center - corners[corner]) < 0.0f ? -normal / length : normal / length, corners[corner]);
            }
        }
        return count;
    }
}
