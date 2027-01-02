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

struct Box
{
    glm::vec3               min             = glm::vec3(0.0f);
    glm::vec3               max             = glm::vec3(0.0f);
};

struct Level
{
    std::vector<Box>        boxes;                                  // the ground is the plane y = 0
    uint32_t                gate            = 0;                    // an index of boxes: the one that moves
    glm::vec3               lanterns[LANTERN_COUNT] = {};           // the foot of each, on top of its plinth
    glm::vec3               start           = glm::vec3(0.0f);
    glm::vec3               goal            = glm::vec3(0.0f);      // the middle of the round table behind the gate
};

Level                       makeLevel();
// How far along from -> to (0 to 1) the first box is, each grown by margin; 1 when the way is free.
float                       castRay(const std::vector<Box>& boxes, const glm::vec3& from, const glm::vec3& to, float margin);
// clang-format on
