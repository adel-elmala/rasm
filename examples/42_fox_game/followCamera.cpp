#include "followCamera.h"

#include "glm/gtc/constants.hpp"

#include <algorithm>
#include <cmath>

namespace
{
    constexpr float DISTANCE = 5.2f;
    constexpr float TARGET_HEIGHT = 1.1f;
    constexpr float MARGIN = 0.25f; // from the walls, so the near plane does not cut into them
    constexpr float MIN_PITCH = -1.2f;
    constexpr float MAX_PITCH = 0.35f;
    constexpr float FOLLOW_PITCH = -0.22f;
    constexpr float MOUSE_SECONDS = 1.5f; // how long the mouse keeps the say

    // The share of the way to a goal that is done after seconds, the same at every frame rate.
    float ease(float speed, float seconds)
    {
        return 1.0f - std::exp(-speed * seconds);
    }

    // How far back the camera can go: to the first wall, or to the ground when it looks up.
    float getFreeDistance(const FollowCamera &camera, const Level &level)
    {
        const glm::vec3 back = -camera.getForward() * DISTANCE;
        float share = castRay(level.boxes, camera.target, camera.target + back, MARGIN);
        if (camera.target.y + back.y < MARGIN)
            share = std::min(share, (camera.target.y - MARGIN) / -back.y);
        return DISTANCE * share;
    }
}

glm::vec3 FollowCamera::getForward() const
{
    return {std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)};
}

glm::vec3 FollowCamera::getPosition() const
{
    return target - getForward() * distance;
}

glm::quat FollowCamera::getRotation() const
{
    return glm::quatLookAt(getForward(), glm::vec3(0.0f, 1.0f, 0.0f));
}

FollowCamera startFollowCamera(const Game &game)
{
    FollowCamera camera;
    camera.target = game.fox.position + glm::vec3(0.0f, TARGET_HEIGHT, 0.0f);
    camera.yaw = game.fox.yaw;
    camera.pitch = FOLLOW_PITCH;
    camera.distance = getFreeDistance(camera, game.level);
    return camera;
}

void updateFollowCamera(FollowCamera &camera, const Game &game, const glm::vec2 &turn, float seconds)
{
    const glm::vec3 wanted = game.fox.position + glm::vec3(0.0f, TARGET_HEIGHT, 0.0f);
    // Up and down more slowly, so that stairs and jumps do not shake the picture.
    camera.target.x += (wanted.x - camera.target.x) * ease(14.0f, seconds);
    camera.target.z += (wanted.z - camera.target.z) * ease(14.0f, seconds);
    camera.target.y += (wanted.y - camera.target.y) * ease(6.0f, seconds);

    camera.yaw += turn.x;
    camera.pitch = std::clamp(camera.pitch + turn.y, MIN_PITCH, MAX_PITCH);
    camera.sinceMouse = turn.x != 0.0f || turn.y != 0.0f ? 0.0f : camera.sinceMouse + seconds;
    const float speed = glm::length(glm::vec2(game.fox.velocity.x, game.fox.velocity.z));
    if (camera.sinceMouse > MOUSE_SECONDS && speed > 0.5f)
    {
        const float behind = std::remainder(game.fox.yaw - camera.yaw, glm::two_pi<float>());
        // Not when the fox runs toward the camera: it would turn around with every step back.
        const float weight = 0.5f + 0.5f * std::cos(behind);
        camera.yaw += behind * weight * ease(1.8f, seconds);
        camera.pitch += (FOLLOW_PITCH - camera.pitch) * ease(1.0f, seconds);
    }

    // In at once, as a wall must not hide the fox, and out again slowly.
    const float free = getFreeDistance(camera, game.level);
    camera.distance = free < camera.distance ? free : camera.distance + (free - camera.distance) * ease(2.5f, seconds);
}
