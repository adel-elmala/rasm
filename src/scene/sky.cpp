#include "rasm/sky.h"

#include "glm/gtc/constants.hpp"

#include <algorithm>
#include <cmath>

namespace rasm
{
    namespace
    {
        // As shaders/lib/atmosphere.slang: km, and per km.
        constexpr double GROUND_RADIUS = 6360.0;
        constexpr double AIR_HEIGHT = 100.0;
        constexpr double SUN_RADIUS = 0.004675;
        constexpr int STEPS = 64;

        // What a km of air takes away at a height: scattered by its molecules and its dust, or absorbed by dust and ozone.
        glm::dvec3 getExtinction(double height, double haze)
        {
            const double molecules = std::exp(-height / 8.0);
            const double dust = haze * std::exp(-height / 1.2);
            const double ozone = std::max(1.0 - std::abs(height - 25.0) / 15.0, 0.0);
            return glm::dvec3(5.802e-3, 13.558e-3, 33.1e-3) * molecules + glm::dvec3(4.44e-3) * dust + glm::dvec3(0.650e-3, 1.881e-3, 0.085e-3) * ozone;
        }
    }

    glm::vec3 getSunColor(const SkyDesc &desc)
    {
        const glm::dvec3 direction = glm::dvec3(desc.sunDirection);
        const double length = glm::length(direction);
        if (!std::isfinite(length) || length <= 0.0)
            return glm::vec3(0.0f);
        const double up = direction.y / length;
        const double height = std::max(static_cast<double>(desc.altitude), 1.0) * 1e-3;
        // The distance to the ground's sphere and to the top of the air along the ray (height is small, so never as r * r).
        const double r = GROUND_RADIUS + height;
        const double aboveGround = height * (2.0 * GROUND_RADIUS + height);
        const double horizon = -std::sqrt(aboveGround) / r;
        // The share of the sun's disk that is over the horizon.
        const double visible = glm::smoothstep(-SUN_RADIUS, SUN_RADIUS, std::asin(up) - std::asin(horizon));
        const double b = r * up;
        const double top = b * b - (height - AIR_HEIGHT) * (r + GROUND_RADIUS + AIR_HEIGHT);
        if (visible <= 0.0 || top <= 0.0)
            return glm::vec3(static_cast<float>(visible));
        const double end = -b + std::sqrt(top);
        const double start = std::max(-b - std::sqrt(top), 0.0);
        glm::dvec3 depth(0.0);
        for (int i = 0; i < STEPS && end > 0.0; ++i)
        {
            // Short steps near the viewer, where the air is thick.
            const double from = static_cast<double>(i) / STEPS;
            const double to = static_cast<double>(i + 1) / STEPS;
            const double t = start + (end - start) * 0.5 * (from * from + to * to);
            const double squared = aboveGround + t * (t + 2.0 * b);
            const double heightThere = squared / (std::sqrt(squared + GROUND_RADIUS * GROUND_RADIUS) + GROUND_RADIUS);
            depth += getExtinction(std::max(heightThere, 0.0), desc.haze) * ((end - start) * (to * to - from * from));
        }
        return glm::vec3(visible * glm::exp(-depth));
    }
}
