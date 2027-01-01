#include <doctest/doctest.h>

#include "followCamera.h"
#include "game.h"
#include "level.h"
#include "shades.h"
#include "synth.h"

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
        game.level.boxes.resize(2);
        game.level.boxes[0] = {.min = glm::vec3(-1.0f, 0.0f, 3.0f), .max = glm::vec3(1.0f, 1.0f, 5.0f)};
        // The gate has a height of its own, so it is another box, far away.
        game.level.boxes[1] = {.min = glm::vec3(100.0f, 0.0f, 100.0f), .max = glm::vec3(101.0f, 1.0f, 101.0f)};
        game.level.gate = 1;
        game.fox.position = glm::vec3(0.0f);
        // The shades wait far away, and each test brings the one it needs.
        for (uint32_t i = 0; i < SHADE_COUNT; ++i)
        {
            game.level.posts[i] = {{glm::vec3(200.0f, 0.0f, 0.0f), glm::vec3(210.0f, 0.0f, 0.0f)}};
            game.shades[i].position = game.level.posts[i].ends[0];
        }
        for (glm::vec3 &lantern : game.level.lanterns)
            lantern = glm::vec3(-100.0f, 0.6f, 0.0f);
        return game;
    }

    // A shade that stands at a place and has its post there.
    void placeShade(Game &game, const glm::vec3 &position)
    {
        game.level.posts[0] = {{position, position}};
        game.shades[0] = {.position = position, .strength = 1.0f};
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
    CHECK(game.caughtCount == 0);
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
            CHECK(game.caughtCount == 0);
        }
    }
}

TEST_CASE("fox game: a box that the fox slowly leaves does not throw it")
{
    Game game = startInField();
    game.fox.position = glm::vec3(0.0f, 1.0f, 3.05f);
    game.fox.velocity.z = -0.4f;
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

TEST_CASE("fox game: a shade that sees the fox catches it, and the fox wakes in the light of its last lantern")
{
    Game game = startInField();
    placeShade(game, glm::vec3(6.0f, 0.0f, 0.0f));
    game.wakePlace = glm::vec3(-20.0f, 0.0f, 0.0f);
    updateGame(game, {}, 0.3f);
    CHECK(game.shades[0].state == ShadeState::PATROL);
    updateGame(game, {}, 0.4f);
    CHECK(game.shades[0].state == ShadeState::CHASE);
    run(game, {}, 2.0f, FRAME);
    CHECK(game.caught > 0.0f);
    // It lies still for a moment, whatever the keys say.
    const glm::vec3 place = game.fox.position;
    updateGame(game, {.move = glm::vec2(1.0f, 0.0f)}, 0.1f);
    CHECK(game.fox.position == place);
    run(game, {}, 1.5f, FRAME);
    CHECK(game.caughtCount == 1);
    CHECK(game.caught == 0.0f);
    CHECK(game.fox.position.x == doctest::Approx(-20.0f));
}

TEST_CASE("fox game: a shade sees through no wall, and gives up a fox it has lost")
{
    Game game = startInField();
    // The box of the field is between them.
    placeShade(game, glm::vec3(0.0f, 0.0f, 6.5f));
    game.level.boxes[0].max.y = 2.0f;
    run(game, {}, 3.0f, FRAME);
    CHECK(game.shades[0].state == ShadeState::PATROL);

    game.shades[0].state = ShadeState::CHASE;
    run(game, {}, 1.3f, FRAME);
    CHECK(game.shades[0].state == ShadeState::CHASE);
    run(game, {}, 0.4f, FRAME);
    CHECK(game.shades[0].state == ShadeState::FADE);
    // It is at its post again, and there is as much of it as before.
    run(game, {}, 3.0f, FRAME);
    CHECK(game.shades[0].state == ShadeState::PATROL);
    CHECK(game.shades[0].strength == 1.0f);
    CHECK(game.caughtCount == 0);
}

TEST_CASE("fox game: no shade comes into a lantern's light, and the last lantern ends them all")
{
    Game game = startInField();
    game.level.lanterns[0] = glm::vec3(0.0f, 0.6f, 1.0f);
    placeShade(game, glm::vec3(7.0f, 0.0f, 0.0f));
    updateGame(game, {}, FRAME);
    CHECK(game.lanterns[0].lit);
    for (int i = 0; i < 60 * 20; ++i)
        updateGame(game, {}, FRAME);
    CHECK(game.caughtCount == 0);
    CHECK(game.wakePlace == glm::vec3(0.0f));

    for (Lantern &lantern : game.lanterns)
        lantern.lit = true;
    run(game, {}, 5.0f, FRAME);
    for (const Shade &shade : game.shades)
        CHECK(shade.strength == 0.0f);
}

TEST_CASE("fox game: nothing catches a fox at the edge of the light, and one touch counts once")
{
    // Nobody presses a key, and a shade can come near from outside the light.
    for (const glm::vec3 &place : {glm::vec3(-19.1f, 0.15f, -5.4f), glm::vec3(-16.5f, 0.0f, -21.0f)})
    {
        Game game = startGame();
        game.lanterns[1].lit = true;
        game.lanterns[3].lit = true;
        game.fox.position = place;
        run(game, {}, 30.0f, FRAME);
        CHECK(game.caughtCount == 0);
    }

    // It is touched one step outside, and wakes one step inside, where the shade still stands.
    Game game = startInField();
    game.level.lanterns[0] = glm::vec3(0.0f, 0.6f, -4.6f);
    game.lanterns[0].lit = true;
    game.fox.position = glm::vec3(0.0f, 0.0f, 0.3f);
    game.wakePlace = glm::vec3(0.0f, 0.0f, -0.3f);
    placeShade(game, glm::vec3(0.0f, 0.0f, 2.0f));
    run(game, {}, 8.0f, FRAME);
    CHECK(game.caughtCount == 1);
}

TEST_CASE("fox game: a fox that is caught in a jump falls")
{
    Game game = startInField();
    placeShade(game, glm::vec3(0.5f, 0.0f, 0.0f));
    updateGame(game, {.jump = true}, FRAME);
    run(game, {}, 0.15f, FRAME);
    REQUIRE(game.caught > 0.0f);
    REQUIRE(game.fox.position.y > 0.1f);
    run(game, {}, 0.9f, FRAME);
    CHECK(game.caught > 0.0f);
    CHECK(game.fox.position.y == 0.0f);
}

TEST_CASE("fox game: a shade walks on the floor and follows the fox up the stairs")
{
    Game game = startGame();
    // At the foot of the tower's stairs, and the fox on the third of its steps.
    placeShade(game, glm::vec3(17.0f, 0.0f, -12.5f));
    game.fox.position = glm::vec3(17.0f, 1.5f, -18.5f);
    float highest = 0.0f;
    for (int i = 0; i < 60 * 4 && game.caughtCount == 0; ++i)
    {
        updateGame(game, {}, FRAME);
        highest = std::max(highest, game.shades[0].position.y);
    }
    CHECK(highest > 0.5f);
    CHECK(game.caughtCount == 1);
}

TEST_CASE("fox game: a pillar is out of a shade's reach")
{
    Game game = startInField();
    game.fox.position = glm::vec3(0.0f, 1.0f, 4.0f);
    placeShade(game, glm::vec3(0.0f, 0.0f, 9.0f));
    run(game, {}, 6.0f, FRAME);
    CHECK(game.shades[0].state == ShadeState::CHASE);
    CHECK(game.caughtCount == 0);
    CHECK(game.fox.position.y == 1.0f);
}

TEST_CASE("fox game: its sounds fit, end in silence or repeat without a click")
{
    for (uint32_t i = 0; i < SOUND_COUNT; ++i)
    {
        CAPTURE(i);
        const std::vector<float> sound = makeSound(static_cast<SoundId>(i));
        REQUIRE(sound.size() > SAMPLE_RATE / 20);
        float highest = 0.0f;
        float step = 0.0f; // the largest from one sample to the next
        for (size_t k = 0; k < sound.size(); ++k)
        {
            highest = std::max(highest, std::abs(sound[k]));
            if (k > 0)
                step = std::max(step, std::abs(sound[k] - sound[k - 1]));
        }
        CHECK(highest == doctest::Approx(0.9f));
        if (isLoop(static_cast<SoundId>(i)))
            CHECK(std::abs(sound.front() - sound.back()) <= step);
        else
            CHECK(sound.back() == 0.0f);
    }
}
