#include <doctest/doctest.h>

#include "followCamera.h"
#include "game.h"
#include "level.h"

#include "glm/glm.hpp"

#include <algorithm>
#include <cmath>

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
