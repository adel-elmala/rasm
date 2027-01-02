// clang-format off
#pragma once

#include "level.h"

#include "glm/glm.hpp"

#include <cstdint>

// The enemies: shades, made of smoke. Each walks up and down at its post until it sees the fox, then it chases. It loses
// the fox behind walls and up on pillars. The light of a lit lantern dissolves it.

constexpr float             SHADE_HEIGHT    = 1.3f;
constexpr float             LIGHT_RADIUS    = 4.5f;                 // around a lit lantern: no shade stays in it

enum class ShadeState : uint32_t
{
    PATROL,
    CHASE,
    FADE,                                                           // it dissolves, then stands at its post again or is gone
};

struct Shade
{
    glm::vec3               position        = glm::vec3(0.0f);      // on the floor, or sinking to it
    glm::vec3               velocity        = glm::vec3(0.0f);
    float                   yaw             = 0.0f;                 // as Fox::yaw
    ShadeState              state           = ShadeState::PATROL;
    float                   strength        = 0.0f;                 // 0 to 1: how much of it there is
    float                   noticed         = 0.0f;                 // seconds it has seen the fox for, on patrol
    float                   sinceSeen       = 0.0f;                 // seconds it has not seen the fox for, in a chase
    uint32_t                goal            = 0;                    // the end of its post it walks to
};

// What a shade needs to know of the game.
struct ShadeWorld
{
    const Level&            level;
    glm::vec3               fox             = glm::vec3(0.0f);
    bool                    lit[LANTERN_COUNT] = {};
};

void                        updateShade(Shade& shade, const ShadePost& post, const ShadeWorld& world, float seconds);
bool                        isInLight(const ShadeWorld& world, const glm::vec3& position);
bool                        touchesFox(const Shade& shade, const glm::vec3& fox);
// clang-format on
