// clang-format off
#pragma once

#include "level.h"
#include "shades.h"

#include "glm/glm.hpp"

#include <cstdint>

// The rules, with no engine in them: what the fox does with the player's input, the lanterns, the gate and the end.
// tests/foxGameTests.cpp plays the whole game with them on the CPU.

constexpr float             FOX_RADIUS      = 0.55f;
constexpr float             FOX_HEIGHT      = 0.9f;
constexpr float             FOX_WALK_SPEED  = 1.4f;                 // m/s
constexpr float             FOX_RUN_SPEED   = 5.0f;

struct GameInput
{
    glm::vec2               move            = glm::vec2(0.0f);      // in the world, x and z, at most 1 long
    bool                    walk            = false;
    bool                    jump            = false;                // pressed since the last step
};

struct Fox
{
    glm::vec3               position        = glm::vec3(0.0f);      // between its feet
    glm::vec3               velocity        = glm::vec3(0.0f);
    float                   yaw             = 0.0f;                 // radians; 0 looks along +Z
    float                   sinceGround     = 0.0f;                 // seconds in the air
    float                   sinceJump       = 1.0f;                 // seconds since the jump key
    bool                    jumping         = false;
};

struct Lantern
{
    bool                    lit             = false;
    float                   flame           = 0.0f;                 // 0 to 1, grows once lit
};

struct Game
{
    Level                   level;
    Fox                     fox;
    Lantern                 lanterns[LANTERN_COUNT];
    Shade                   shades[SHADE_COUNT];
    glm::vec3               wakePlace       = glm::vec3(0.0f);      // in the light of the last lantern the fox was at
    float                   caught          = 0.0f;                 // seconds since a shade touched the fox; 0: none did
    uint32_t                caughtCount     = 0;
    float                   gateOpen        = 0.0f;                 // 0 to 1
    bool                    won             = false;
    double                  seconds         = 0.0;                  // until it was won
};

// The player of the demo: it knows the way.
struct Demo
{
    uint32_t                next            = 0;                    // the next point of its way
};

Game                        startGame();
// How many equal steps a frame is cut into, each short enough for the collisions.
int                         getStepCount(float seconds);
// seconds may be long: it is cut into getStepCount steps.
void                        updateGame(Game& game, const GameInput& input, float seconds);
uint32_t                    countLit(const Game& game);
GameInput                   getDemoInput(Demo& demo, const Game& game);
// clang-format on
