#include <doctest/doctest.h>

#include "followCamera.h"
#include "game.h"
#include "level.h"

#include "glm/glm.hpp"

#include <algorithm>
#include <cmath>
#include <random>

// The rules of examples/42_fox_game, which need no GPU.

namespace
{
    constexpr float FRAME = 1.0f / 60.0f;

    // The fox is in no box that it could not stand on.
    bool isOutside(const Game &game)
    {
        const glm::vec3 p = game.fox.position;
        return std::none_of(game.level.boxes.begin(), game.level.boxes.end(), [&](const Box &box)
                            { return p.x > box.min.x && p.x < box.max.x && p.z > box.min.z && p.z < box.max.z && p.y > box.min.y && p.y < box.max.y - 0.36f; });
    }

    // A long time of the same input.
    void run(Game &game, const GameInput &input, float seconds, float frame)
    {
        for (float time = 0.0f; time < seconds; time += frame)
            updateGame(game, input, frame);
    }

    Game startInField()
    {
        Game game = startGame();
        game.level.boxes.resize(1);
        game.level.boxes[0] = {.min = glm::vec3(-1.0f, 0.0f, 3.0f), .max = glm::vec3(1.0f, 1.0f, 5.0f)};
        game.level.gate = 0;
        game.fox.position = glm::vec3(0.0f);
        return game;
    }
}

TEST_CASE("fox game: the demo lights every lantern, passes the gate and wins")
{
    Game game = startGame();
    Demo demo;
    FollowCamera camera = startFollowCamera(game);
    bool outside = true;
    bool cameraFree = true;
    for (int i = 0; i < 60 * 60 && !game.won; ++i)
    {
        updateGame(game, getDemoInput(demo, game), FRAME);
        updateFollowCamera(camera, game, glm::vec2(0.0f), FRAME);
        outside = outside && isOutside(game);
        const glm::vec3 eye = camera.getPosition();
        cameraFree = cameraFree && std::none_of(game.level.boxes.begin(), game.level.boxes.end(), [&](const Box &box)
                                                { return glm::all(glm::greaterThan(eye, box.min)) && glm::all(glm::lessThan(eye, box.max)); });
    }
    CHECK(game.won);
    CHECK(countLit(game) == LANTERN_COUNT);
    CHECK(game.gateOpen == 1.0f);
    CHECK(outside);
    CHECK(cameraFree);
}

TEST_CASE("fox game: the gate stays shut until the last lantern is lit")
{
    Game game = startGame();
    game.fox.position = glm::vec3(0.0f, 0.0f, -21.0f);
    for (uint32_t i = 0; i + 1 < LANTERN_COUNT; ++i)
        game.lanterns[i].lit = true;
    run(game, {.move = glm::vec2(0.0f, -1.0f)}, 6.0f, FRAME);
    CHECK(game.gateOpen == 0.0f);
    CHECK(game.fox.position.z > -23.8f);
    CHECK_FALSE(game.won);
    game.lanterns[LANTERN_COUNT - 1].lit = true;
    run(game, {.move = glm::vec2(0.0f, -1.0f)}, 8.0f, FRAME);
    CHECK(game.won);
}

TEST_CASE("fox game: a long frame goes through no wall, and ends where short ones do")
{
    for (float frame : {1.0f / 240.0f, FRAME, 0.1f, 0.5f})
    {
        CAPTURE(frame);
        Game game = startInField();
        run(game, {.move = glm::vec2(0.0f, 1.0f)}, 4.0f, frame);
        CHECK(game.fox.position.z == doctest::Approx(3.0f - FOX_RADIUS).epsilon(0.01));
    }
}

TEST_CASE("fox game: a jump reaches one meter, and a late or an early key still jumps")
{
    Game game = startInField();
    float highest = 0.0f;
    GameInput jump = {.jump = true};
    for (int i = 0; i < 90; ++i)
    {
        updateGame(game, jump, FRAME);
        jump.jump = false;
        highest = std::max(highest, game.fox.position.y);
    }
    CHECK(highest == doctest::Approx(1.0f).epsilon(0.05));
    CHECK(game.fox.position.y == 0.0f);

    // Off an edge, a moment ago.
    game.fox.position.y = 1.0f;
    game.fox.sinceGround = 0.05f;
    updateGame(game, {.jump = true}, FRAME);
    CHECK(game.fox.jumping);
    CHECK(game.fox.velocity.y > 0.0f);

    // And too long ago.
    game = startInField();
    game.fox.position.y = 1.0f;
    game.fox.sinceGround = 0.3f;
    updateGame(game, {.jump = true}, FRAME);
    CHECK_FALSE(game.fox.jumping);

    // The key a moment before the fox lands: it jumps once it does.
    game = startInField();
    game.fox.position.y = 0.05f;
    game.fox.sinceGround = 0.5f;
    game.fox.velocity.y = -1.0f;
    updateGame(game, {.jump = true}, FRAME);
    run(game, {}, 0.1f, FRAME);
    CHECK(game.fox.jumping);
}

TEST_CASE("fox game: the camera's ray stops at the first box")
{
    const std::vector<Box> boxes = {{.min = glm::vec3(4.0f, -1.0f, -1.0f), .max = glm::vec3(5.0f, 1.0f, 1.0f)}, {.min = glm::vec3(2.0f, -1.0f, -1.0f), .max = glm::vec3(3.0f, 1.0f, 1.0f)}};
    CHECK(castRay(boxes, glm::vec3(0.0f), glm::vec3(10.0f, 0.0f, 0.0f), 0.0f) == doctest::Approx(0.2f));
    CHECK(castRay(boxes, glm::vec3(0.0f), glm::vec3(10.0f, 0.0f, 0.0f), 0.5f) == doctest::Approx(0.15f));
    CHECK(castRay(boxes, glm::vec3(0.0f), glm::vec3(0.0f, 10.0f, 0.0f), 0.5f) == 1.0f);
    CHECK(castRay(boxes, glm::vec3(0.0f), glm::vec3(1.0f, 0.0f, 0.0f), 0.5f) == 1.0f);
}

TEST_CASE("fox game: frames of any length move the fox at its own speed and keep it in the level")
{
    // A frame a hair longer than a step, the longest one main.cpp passes on, and frames that are never the same.
    for (float frame : {std::nextafter(FRAME, 1.0f), 0.1f, 1.0f / 15.0f})
    {
        CAPTURE(frame);
        Game game = startInField();
        run(game, {.move = glm::vec2(1.0f, 0.0f)}, 2.0f, frame);
        CHECK(glm::length(game.fox.velocity) == doctest::Approx(FOX_RUN_SPEED).epsilon(0.01));
    }
    std::mt19937 random(7);
    const auto next = [&]()
    { return static_cast<float>(random() % 10000) / 10000.0f; };
    for (int play = 0; play < 20; ++play)
    {
        Game game = startGame();
        FollowCamera camera = startFollowCamera(game);
        float fastest = 0.0f;
        bool inside = true;
        bool cameraFree = true;
        GameInput input;
        for (int i = 0; i < 60 * 60; ++i)
        {
            if (i % 40 == 0)
            {
                const float turn = next() * 6.2832f;
                input.move = glm::vec2(std::cos(turn), std::sin(turn)) * (next() < 0.9f ? 1.0f : 0.0f);
            }
            input.jump = next() < 0.03f;
            const float seconds = FRAME + (next() - 0.5f) * 0.0004f;
            updateGame(game, input, seconds);
            updateFollowCamera(camera, game, glm::vec2(next() - 0.5f, next() - 0.5f) * 0.1f, seconds);
            fastest = std::max(fastest, glm::length(glm::vec2(game.fox.velocity.x, game.fox.velocity.z)));
            inside = inside && isOutside(game) && std::abs(game.fox.position.x) <= COURT_HALF && std::abs(game.fox.position.z) <= COURT_HALF;
            const glm::vec3 eye = camera.getPosition();
            cameraFree = cameraFree && eye.y > 0.2f && std::none_of(game.level.boxes.begin(), game.level.boxes.end(), [&](const Box &box)
                                                                    { return glm::all(glm::greaterThan(eye, box.min)) && glm::all(glm::lessThan(eye, box.max)); });
        }
        CAPTURE(play);
        CHECK(fastest < FOX_RUN_SPEED + 0.01f);
        CHECK(inside);
        CHECK(cameraFree);
    }
}

TEST_CASE("fox game: the demo wins at any frame rate")
{
    std::mt19937 random(3);
    for (float frame : {1.0f / 144.0f, FRAME, 1.0f / 30.0f, 1.0f / 15.0f, 0.1f})
    {
        for (int play = 0; play < 10; ++play)
        {
            CAPTURE(frame);
            CAPTURE(play);
            Game game = startGame();
            Demo demo;
            for (float time = 0.0f; time < 60.0f && !game.won;)
            {
                const float seconds = play == 0 ? frame : frame * (0.9f + 0.2f * static_cast<float>(random() % 1000) / 1000.0f);
                const int steps = getStepCount(seconds);
                for (int i = 0; i < steps; ++i)
                    updateGame(game, getDemoInput(demo, game), seconds / static_cast<float>(steps));
                time += seconds;
            }
            CHECK(game.won);
        }
    }
}

TEST_CASE("fox game: a box that the fox slowly leaves does not throw it")
{
    Game game = startInField();
    game.fox.position = glm::vec3(0.0f, 1.0f, 3.05f);
    game.fox.velocity.z = -0.4f;
    game.level.gate = 1;
    game.level.boxes.push_back({.min = glm::vec3(100.0f, 0.0f, 100.0f), .max = glm::vec3(101.0f, 1.0f, 101.0f)});
    float fastest = 0.0f;
    for (int i = 0; i < 120; ++i)
    {
        updateGame(game, {.move = glm::vec2(0.0f, game.fox.position.y == 1.0f ? -1.0f : 0.0f), .walk = true}, FRAME);
        fastest = std::max(fastest, glm::length(glm::vec2(game.fox.velocity.x, game.fox.velocity.z)));
    }
    CHECK(game.fox.position.y == 0.0f);
    CHECK(fastest < 1.5f);
}

TEST_CASE("fox game: nobody wins with the gate shut, and no wall can be climbed down on the other side")
{
    Game game = startGame();
    game.fox.position = game.level.goal;
    run(game, {}, 1.0f, FRAME);
    CHECK_FALSE(game.won);

    // On top of the north wall, and north.
    game.fox.position = glm::vec3(15.0f, 5.0f, -24.0f);
    game.fox.velocity = glm::vec3(0.0f);
    run(game, {.move = glm::vec2(0.0f, -1.0f)}, 3.0f, FRAME);
    CHECK(game.fox.position.z == -COURT_HALF);
    CHECK(game.fox.position.y > 3.0f);
}
