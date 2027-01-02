// clang-format off
#pragma once

#include "game.h"

#include "glm/glm.hpp"
#include "glm/gtc/quaternion.hpp"

// A camera behind the fox. The mouse turns it; without one it comes around behind the fox by itself. What stands between
// the two pulls it in.
struct FollowCamera
{
    glm::vec3               target          = glm::vec3(0.0f);      // what it looks at, which follows the fox softly
    float                   yaw             = 0.0f;                 // radians: where it looks, 0 along +Z, as Fox::yaw
    float                   pitch           = -0.2f;
    float                   distance        = 0.0f;
    float                   sinceMouse      = 10.0f;                // seconds since the mouse last turned it

    glm::vec3               getForward() const;
    glm::vec3               getPosition() const;
    glm::quat               getRotation() const;
};

FollowCamera                startFollowCamera(const Game& game);
// turn: radians the mouse moved it by, yaw and pitch.
void                        updateFollowCamera(FollowCamera& camera, const Game& game, const glm::vec2& turn, float seconds);
// clang-format on
