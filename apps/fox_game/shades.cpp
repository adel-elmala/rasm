#include "shades.h"

#include "glm/gtc/constants.hpp"

#include <algorithm>
#include <cmath>

namespace
{
    constexpr float SHADE_RADIUS = 0.5f;
    constexpr float PATROL_SPEED = 1.2f; // m/s
    constexpr float CHASE_SPEED = 3.9f;  // less than the fox runs, more than it walks
    constexpr float SINK_SPEED = 3.0f;   // smoke does not fall, it sinks
    constexpr float SIGHT = 7.5f;        // m
    constexpr float NOTICE_SECONDS = 0.5f;
    constexpr float LOSE_SECONDS = 1.5f;
    constexpr float FADE_SECONDS = 0.8f;
    constexpr float FORM_SECONDS = 1.5f;
    constexpr float TOUCH_DISTANCE = 0.9f;
}

namespace
{
    bool seesFox(const Shade &shade, const ShadeWorld &world)
    {
        const glm::vec3 eyes = shade.position + glm::vec3(0.0f, 0.9f * SHADE_HEIGHT, 0.0f);
        const glm::vec3 fox = world.fox + glm::vec3(0.0f, 0.6f, 0.0f);
        return glm::distance(eyes, fox) < SIGHT && castRay(world.level.boxes, eyes, fox, 0.0f) == 1.0f;
    }

    void move(Shade &shade, const ShadeWorld &world, const glm::vec2 &goal, float speed, float seconds)
    {
        const glm::vec2 way = goal - glm::vec2(shade.position.x, shade.position.z);
        const float distance = glm::length(way);
        const glm::vec3 wanted = distance > 0.01f ? glm::vec3(way.x, 0.0f, way.y) * (speed / distance) : glm::vec3(0.0f);
        shade.velocity += (wanted - shade.velocity) * (1.0f - std::exp(-5.0f * seconds));
        shade.position += shade.velocity * seconds;
        pushOutOfWalls(world.level, shade.position, shade.velocity, SHADE_RADIUS, SHADE_HEIGHT);
        shade.position.y = std::max(getFloor(world.level, shade.position, SHADE_RADIUS), shade.position.y - SINK_SPEED * seconds);
        if (glm::length(shade.velocity) > 0.1f)
        {
            const float turn = std::remainder(std::atan2(shade.velocity.x, shade.velocity.z) - shade.yaw, glm::two_pi<float>());
            shade.yaw += turn * (1.0f - std::exp(-8.0f * seconds));
        }
    }
}

void updateShade(Shade &shade, const ShadePost &post, const ShadeWorld &world, float seconds)
{
    const bool sees = seesFox(shade, world);
    if (isInLight(world, shade.position))
        shade.state = ShadeState::FADE;

    switch (shade.state)
    {
    case ShadeState::PATROL:
    {
        const glm::vec3 &end = post.ends[shade.goal];
        move(shade, world, glm::vec2(end.x, end.z), PATROL_SPEED, seconds);
        if (glm::distance(glm::vec2(shade.position.x, shade.position.z), glm::vec2(end.x, end.z)) < 0.4f)
            shade.goal = 1 - shade.goal;
        shade.strength = std::min(shade.strength + seconds / FORM_SECONDS, 1.0f);
        // A glimpse is not enough.
        shade.noticed = sees ? shade.noticed + seconds : 0.0f;
        if (shade.noticed > NOTICE_SECONDS && shade.strength == 1.0f)
        {
            shade.state = ShadeState::CHASE;
            shade.sinceSeen = 0.0f;
        }
        break;
    }
    case ShadeState::CHASE:
        move(shade, world, glm::vec2(world.fox.x, world.fox.z), CHASE_SPEED, seconds);
        shade.sinceSeen = sees ? 0.0f : shade.sinceSeen + seconds;
        if (shade.sinceSeen > LOSE_SECONDS)
            shade.state = ShadeState::FADE;
        break;
    case ShadeState::FADE:
        shade.strength = std::max(shade.strength - seconds / FADE_SECONDS, 0.0f);
        // Smoke needs no way back: it forms again at its post, unless that is lit now.
        if (shade.strength == 0.0f && !isInLight(world, post.ends[0]))
            shade = {.position = post.ends[0], .goal = 1};
        break;
    }
}

bool isInLight(const ShadeWorld &world, const glm::vec3 &position)
{
    // The last lantern brings the morning, and that is light everywhere.
    if (std::all_of(world.lit, world.lit + LANTERN_COUNT, [](bool lit)
                    { return lit; }))
        return true;
    const glm::vec3 middle = position + glm::vec3(0.0f, 0.5f * SHADE_HEIGHT, 0.0f);
    for (uint32_t i = 0; i < LANTERN_COUNT; ++i)
    {
        const glm::vec3 flame = world.level.lanterns[i] + glm::vec3(0.0f, 0.4f, 0.0f);
        if (world.lit[i] && glm::distance(flame, middle) < LIGHT_RADIUS && castRay(world.level.boxes, flame, middle, 0.0f) == 1.0f)
            return true;
    }
    return false;
}

bool touchesFox(const Shade &shade, const glm::vec3 &fox)
{
    const glm::vec3 offset = fox - shade.position;
    return shade.state != ShadeState::FADE && shade.strength > 0.7f && glm::length(glm::vec2(offset.x, offset.z)) < TOUCH_DISTANCE && std::abs(offset.y) < 1.0f;
}
