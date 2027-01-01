#include "game.h"

#include "glm/gtc/constants.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace
{
    constexpr float MAX_STEP_SECONDS = 1.0f / 60.0f;
    constexpr float GRAVITY = 15.0f;
    constexpr float JUMP_SPEED = 5.6f;          // 1.05 m high
    constexpr float LATE_JUMP_SECONDS = 0.1f;   // a jump still works this long after the fox ran off an edge
    constexpr float EARLY_JUMP_SECONDS = 0.12f; // and when the key came this long before it landed
    constexpr float LIGHT_DISTANCE = 1.6f;
    constexpr float FLAME_SECONDS = 1.2f;
    constexpr float GATE_SECONDS = 4.0f;
    constexpr float CAUGHT_SECONDS = 1.2f; // the fox lies still, then it wakes at its last lantern

    struct Waypoint
    {
        glm::vec2 position;
        float jumpAt = 0.0f; // above 0: jump on the way to it, once it is this near
    };

    const Waypoint DEMO_WAY[] = {
        {{4.0f, 14.0f}}, {{0.0f, 11.5f}}, {{0.0f, 7.5f}}, {{-7.0f, -1.0f}}, {{-18.2f, -1.0f}}, {{-7.0f, -1.0f}}, {{2.0f, 2.8f}}, {{7.0f, 4.0f}}, {{10.8f, 4.0f}, 2.3f}, {{13.8f, 3.8f}, 2.3f}, {{16.8f, 3.4f}, 2.3f}, {{19.6f, 0.4f}, 3.1f}, {{19.5f, -3.4f}, 2.9f}, {{19.3f, -4.8f}}, {{15.5f, -4.8f}}, {{13.0f, -9.0f}}, {{17.0f, -13.0f}}, {{17.0f, -21.0f}}, {{11.0f, -21.0f}}, {{11.0f, -18.5f}}, {{12.4f, -17.3f}}, {{9.0f, -17.0f}}, {{3.0f, -21.0f}}, {{-9.0f, -20.5f}}, {{-12.5f, -18.8f}}, {{-9.0f, -20.5f}}, {{-1.0f, -20.5f}}, {{0.0f, -21.5f}}, {{0.0f, -28.0f}}, {{0.0f, -33.0f}}};
}

namespace
{
    // The fox can climb the outer walls and look over them, but not get down on the other side. Only the open gate leads
    // into the garden.
    void keepInside(glm::vec3 &position, glm::vec3 &velocity, bool gateOpen)
    {
        const bool garden = gateOpen && position.z < -COURT_HALF && std::abs(position.x) < GARDEN_HALF + 1.0f;
        const float side = garden ? GARDEN_HALF : COURT_HALF;
        const glm::vec2 inside(std::clamp(position.x, -side, side), std::clamp(position.z, garden ? GARDEN_END : -COURT_HALF, COURT_HALF));
        applyPush(position, velocity, inside - glm::vec2(position.x, position.z));
    }

    // The highest thing under the fox that it can stand on.
    float getFloor(const Level &level, const glm::vec3 &position)
    {
        float floor = 0.0f;
        for (const Box &box : level.boxes)
        {
            if (box.max.y <= position.y + STEP_HEIGHT && glm::length(getOffset(box, position)) < 0.6f * FOX_RADIUS)
                floor = std::max(floor, box.max.y);
        }
        return floor;
    }

    void stepFox(Fox &fox, const Level &level, const GameInput &input, bool gateOpen, float seconds)
    {
        // The fox takes a moment to reach its speed, and turns to where it goes.
        const glm::vec2 wanted = input.move * (input.walk ? FOX_WALK_SPEED : FOX_RUN_SPEED);
        const float grip = fox.sinceGround > 0.0f ? 4.0f : 12.0f;
        const float toWanted = 1.0f - std::exp(-grip * seconds);
        fox.velocity.x += (wanted.x - fox.velocity.x) * toWanted;
        fox.velocity.z += (wanted.y - fox.velocity.z) * toWanted;
        if (glm::length(input.move) > 0.1f)
        {
            const float turn = std::remainder(std::atan2(input.move.x, input.move.y) - fox.yaw, glm::two_pi<float>());
            fox.yaw += turn * (1.0f - std::exp(-10.0f * seconds));
        }

        fox.sinceJump = input.jump ? 0.0f : fox.sinceJump + seconds;
        if (fox.sinceJump < EARLY_JUMP_SECONDS && fox.sinceGround < LATE_JUMP_SECONDS && !fox.jumping)
        {
            fox.velocity.y = JUMP_SPEED;
            fox.jumping = true;
        }

        const glm::vec3 before = fox.position;
        fox.position += glm::vec3(fox.velocity.x, 0.0f, fox.velocity.z) * seconds;
        pushOutOfWalls(level, fox.position, fox.velocity, FOX_RADIUS, FOX_HEIGHT);
        keepInside(fox.position, fox.velocity, gateOpen);

        const float floor = getFloor(level, fox.position);
        const bool stays = !fox.jumping && fox.sinceGround == 0.0f && fox.position.y - floor <= STEP_HEIGHT;
        fox.velocity.y -= GRAVITY * seconds;
        fox.position.y += fox.velocity.y * seconds;
        for (const Box &box : level.boxes)
        {
            const bool above = box.min.y >= before.y + FOX_HEIGHT - 0.01f && box.min.y < fox.position.y + FOX_HEIGHT;
            if (above && glm::length(getOffset(box, fox.position)) < FOX_RADIUS)
            {
                fox.position.y = box.min.y - FOX_HEIGHT;
                fox.velocity.y = std::min(fox.velocity.y, 0.0f);
            }
        }
        if (stays || (fox.velocity.y <= 0.0f && fox.position.y <= floor))
        {
            fox.position.y = floor;
            fox.velocity.y = 0.0f;
            fox.sinceGround = 0.0f;
            fox.jumping = false;
        }
        else
        {
            fox.sinceGround += seconds;
        }
    }

    void stepShades(Game &game, float seconds)
    {
        ShadeWorld world = {.level = game.level, .fox = game.fox.position};
        for (uint32_t i = 0; i < LANTERN_COUNT; ++i)
            world.lit[i] = game.lanterns[i].lit;
        // A lit lantern is where the fox wakes when a shade has touched it.
        if (game.fox.sinceGround == 0.0f && isInLight(world, game.fox.position))
            game.wakePlace = game.fox.position;
        for (uint32_t i = 0; i < SHADE_COUNT; ++i)
        {
            updateShade(game.shades[i], game.level.posts[i], world, seconds);
            if (game.caught == 0.0f && touchesFox(game.shades[i], game.fox.position))
            {
                game.caught = seconds;
                game.fox.velocity = glm::vec3(0.0f);
            }
        }
    }

    // True while the fox lies still.
    bool stepCaught(Game &game, float seconds)
    {
        if (game.caught == 0.0f)
            return false;
        game.caught += seconds;
        if (game.caught < CAUGHT_SECONDS)
            return true;
        game.caught = 0.0f;
        ++game.caughtCount;
        game.fox = {.position = game.wakePlace, .yaw = game.fox.yaw};
        for (Shade &shade : game.shades)
            shade.state = ShadeState::FADE;
        return false;
    }
}

Game startGame()
{
    Game game;
    game.level = makeLevel();
    game.fox.position = game.level.start;
    game.fox.yaw = glm::pi<float>();
    game.wakePlace = game.fox.position;
    for (uint32_t i = 0; i < SHADE_COUNT; ++i)
        game.shades[i] = {.position = game.level.posts[i].ends[0], .strength = 1.0f, .goal = 1};
    return game;
}

int getStepCount(float seconds)
{
    // Equal ones: what is left over after whole steps could be too short to compute with.
    return std::max(static_cast<int>(std::ceil(seconds / MAX_STEP_SECONDS)), 1);
}

void updateGame(Game &game, const GameInput &input, float seconds)
{
    GameInput step = input;
    if (seconds <= 0.0f)
        return;
    const int steps = getStepCount(seconds);
    const float part = seconds / static_cast<float>(steps);
    for (int index = 0; index < steps; ++index)
    {
        if (!stepCaught(game, part))
            stepFox(game.fox, game.level, step, game.gateOpen == 1.0f, part);
        step.jump = false;
        stepShades(game, part);

        for (uint32_t i = 0; i < LANTERN_COUNT; ++i)
        {
            Lantern &lantern = game.lanterns[i];
            lantern.lit = lantern.lit || glm::distance(game.fox.position, game.level.lanterns[i] - glm::vec3(0.0f, 0.6f, 0.0f)) < LIGHT_DISTANCE;
            if (lantern.lit)
                lantern.flame = std::min(lantern.flame + part / FLAME_SECONDS, 1.0f);
        }
        if (countLit(game) == LANTERN_COUNT)
            game.gateOpen = std::min(game.gateOpen + part / GATE_SECONDS, 1.0f);
        // The gate sinks into the ground.
        Box &gate = game.level.boxes[game.level.gate];
        gate.max.y = GATE_HEIGHT * (1.0f - game.gateOpen);
        gate.min.y = gate.max.y - GATE_HEIGHT;

        game.won = game.won || (game.gateOpen == 1.0f && glm::distance(game.fox.position, game.level.goal) < 2.0f);
        if (!game.won)
            game.seconds += static_cast<double>(part);
    }
}

uint32_t countLit(const Game &game)
{
    return static_cast<uint32_t>(std::count_if(std::begin(game.lanterns), std::end(game.lanterns), [](const Lantern &lantern)
                                               { return lantern.lit; }));
}

GameInput getDemoInput(Demo &demo, const Game &game)
{
    GameInput input;
    const glm::vec2 here(game.fox.position.x, game.fox.position.z);
    while (demo.next < std::size(DEMO_WAY) && glm::distance(here, DEMO_WAY[demo.next].position) < 0.3f)
        ++demo.next;
    if (demo.next == std::size(DEMO_WAY))
        return input;
    const Waypoint &goal = DEMO_WAY[demo.next];
    const glm::vec2 way = goal.position - here;
    input.move = glm::normalize(way);
    input.jump = game.fox.sinceGround == 0.0f && glm::length(way) < goal.jumpAt;
    return input;
}
