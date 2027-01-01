// clang-format off
#pragma once

#include "glm/glm.hpp"

#include <cstdint>
#include <vector>

// The place the game happens in: boxes, which are both what the fox bumps into and what is drawn. North is -Z.

constexpr uint32_t LANTERN_COUNT    = 5;
constexpr float    GATE_HEIGHT      = 3.5f;
constexpr float    COURT_HALF       = 24.0f;                        // to the middle of the outer walls, where the world ends
constexpr float    GARDEN_HALF      = 10.0f;                        // the same behind the gate,
constexpr float    GARDEN_END       = -41.0f;                       // and its north wall
constexpr float    SIGN_RADIUS      = 1.7f;                         // around each lantern, on the ground
constexpr uint32_t SHADE_COUNT      = 4;
constexpr float    STEP_HEIGHT      = 0.35f;                        // the highest edge that is walked up

struct Box
{
    glm::vec3               min             = glm::vec3(0.0f);
    glm::vec3               max             = glm::vec3(0.0f);
};

// Where a shade (shades.h) walks up and down.
struct ShadePost
{
    glm::vec3               ends[2]         = {};
};

struct Level
{
    std::vector<Box>        boxes;                                  // the ground is the plane y = 0
    uint32_t                gate            = 0;                    // an index of boxes: the one that moves
    glm::vec3               lanterns[LANTERN_COUNT] = {};           // the foot of each, on top of its plinth
    ShadePost               posts[SHADE_COUNT] = {};
    glm::vec3               start           = glm::vec3(0.0f);
    glm::vec3               goal            = glm::vec3(0.0f);      // the middle of the round table behind the gate
};

Level                       makeLevel();
// From the nearest point of the box's floor plan to position, x and z.
glm::vec2                   getOffset(const Box& box, const glm::vec3& position);
// Moves position by push, x and z, and takes the speed it had against it. The push itself gives no speed.
void                        applyPush(glm::vec3& position, glm::vec3& velocity, const glm::vec2& push);
// Moves a circle with its feet at position out of every box that is too high to step on.
void                        pushOutOfWalls(const Level& level, glm::vec3& position, glm::vec3& velocity, float radius, float height);
// The highest thing under a circle that it can stand on, or step on from position.
float                       getFloor(const Level& level, const glm::vec3& position, float radius);
// How far along from -> to (0 to 1) the first box is, each grown by margin; 1 when the way is free.
float                       castRay(const std::vector<Box>& boxes, const glm::vec3& from, const glm::vec3& to, float margin);
// clang-format on
