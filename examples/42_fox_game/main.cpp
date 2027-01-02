// Example 42: a small game. A fox wakes in walled ruins before dawn. Each lantern it lights lets the sun rise a little,
// and all five open the gate to the morning. Shades walk the ruins. They chase the fox when they see it, and a touch takes
// it back to its last lantern; the light of a lantern dissolves them.
//
//   W A S D       run (hold Shift to walk), where the camera looks
//   Space         jump
//   mouse         turn the camera; Tab lets go of the mouse and takes it again
//   R             start over
//   M             sound off and on
//   Escape        quit
//
// Options:
//   --demo        the game plays itself, which it always does under --headless
//   --skip S      start S seconds into the demo
//   --wav FILE    write the sound to a WAV file instead of playing it; without it a --headless run is silent
//   --plain       without the effects: no ambient occlusion, environment shadows, soft shadows, fog, bloom or TAA
//
// Each part has one job: level.cpp is the place, game.cpp the rules and shades.cpp the enemies (no engine in these:
// tests/foxGameTests.cpp plays the game on the CPU), followCamera.cpp the camera, scenery.cpp what the place looks like,
// effects.cpp smoke, sparks, dust and paw prints, synth.cpp makes the sounds and gameSounds.cpp plays them, through
// miniaudio, a library that only this example uses. This file joins them.
#include "effects.h"
#include "followCamera.h"
#include "game.h"
#include "gameSounds.h"
#include "level.h"
#include "scenery.h"

#include "glm/glm.hpp"
#include "glm/gtc/constants.hpp"
#include "glm/gtc/quaternion.hpp"

#include "rasm/rasm.h"

#include "exampleArgs.h"

#if defined(RASM_IMGUI)
#include "imgui.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>

namespace
{
    constexpr float FOX_SCALE = 0.01f;
    // What the clips' feet do on the ground at speed 1, in meters per second at this scale.
    constexpr float WALK_CLIP_SPEED = 1.2f;
    constexpr float RUN_CLIP_SPEED = 3.6f;
    constexpr float MOUSE_RADIANS = 0.0025f; // per point the mouse moves
    constexpr float SUN_SIZE = 0.02f;        // radians: twice the real one, for shadows that are soft at a wall's height
    constexpr uint32_t LANTERN_SHADOWS = 2;  // the nearest lit lanterns cast shadows
    constexpr float NIGHT_SUN = -1.9f;       // degrees over the horizon: at the start,
    constexpr float LANTERN_SUN = 0.9f;      // for each lantern,
    constexpr float MORNING_SUN = 8.0f;      // and at the end

    struct FoxModel
    {
        rasm::MeshHandle mesh;
        rasm::EntityHandle entity;
        uint32_t survey = 0;
        uint32_t walk = 0;
        uint32_t run = 0;
        float walkLength = 0.0f;
        float runLength = 0.0f;
        float height = 0.0f; // drawn: it follows the fox's own softly, so stairs do not shake it
    };

    struct Keys
    {
        bool forward = false;
        bool back = false;
        bool left = false;
        bool right = false;
        bool walk = false;
    };

    // What the player did in a frame.
    struct PlayerInput
    {
        bool jump = false;
        bool restart = false;
        bool toggleMouse = false;
        bool toggleSound = false;
        glm::vec2 mouse = glm::vec2(0.0f);
    };
}

namespace
{
    bool createFox(rasm::Engine &engine, rasm::SceneHandle scene, FoxModel &fox)
    {
        const rasm::MeshHandle mesh = engine.loadGLTF("models/gltf/Fox/Fox.glb");
        // Its clips are known once it is loaded.
        engine.waitForLoads();
        const int32_t survey = engine.findAnimation(mesh, "Survey");
        const int32_t walk = engine.findAnimation(mesh, "Walk");
        const int32_t run = engine.findAnimation(mesh, "Run");
        if (!engine.isLoaded(mesh) || survey < 0 || walk < 0 || run < 0)
            return false;
        fox.survey = static_cast<uint32_t>(survey);
        fox.walk = static_cast<uint32_t>(walk);
        fox.run = static_cast<uint32_t>(run);
        const std::vector<rasm::AnimationClip> clips = engine.getAnimations(mesh);
        fox.walkLength = clips[fox.walk].duration;
        fox.runLength = clips[fox.run].duration;
        fox.mesh = mesh;
        fox.entity = engine.createEntity("fox", mesh);
        engine.addEntityToScene(scene, fox.entity);
        // All three play all the time. Their weights say which one shows.
        engine.playAnimation(fox.entity, {.clip = fox.survey, .weight = 1.0f, .crossFade = false});
        engine.setAnimationLayer(fox.entity, 1, {.weight = 0.0f});
        engine.playAnimation(fox.entity, {.clip = fox.walk, .layer = 1, .weight = 1.0f, .crossFade = false});
        engine.playAnimation(fox.entity, {.clip = fox.run, .layer = 1, .weight = 0.0f, .crossFade = false});
        return true;
    }

    PlayerInput readInput(rasm::Engine &engine, Keys &keys)
    {
        PlayerInput input;
        uint32_t count = 0;
        const rasm::InputEvent *events = engine.getInputEvents(count);
        for (uint32_t i = 0; i < count; ++i)
        {
            const rasm::InputEvent &event = events[i];
            if (event.type == rasm::InputEventType::MOUSE_MOVE)
                input.mouse += glm::vec2(event.dx, event.dy);
            if (event.type == rasm::InputEventType::FOCUS && !event.down)
                keys = {};
            if (event.type != rasm::InputEventType::KEY)
                continue;
            // By place, not by letter: the same four keys on every keyboard.
            switch (event.physicalKey == rasm::Key::NONE ? event.key : event.physicalKey)
            {
            case rasm::Key::W:
            case rasm::Key::UP:
                keys.forward = event.down;
                break;
            case rasm::Key::S:
            case rasm::Key::DOWN:
                keys.back = event.down;
                break;
            case rasm::Key::A:
            case rasm::Key::LEFT:
                keys.left = event.down;
                break;
            case rasm::Key::D:
            case rasm::Key::RIGHT:
                keys.right = event.down;
                break;
            case rasm::Key::LEFT_SHIFT:
            case rasm::Key::RIGHT_SHIFT:
                keys.walk = event.down;
                break;
            case rasm::Key::SPACE:
                input.jump = input.jump || (event.down && !event.repeat);
                break;
            case rasm::Key::R:
                input.restart = input.restart || (event.down && !event.repeat);
                break;
            case rasm::Key::TAB:
                input.toggleMouse = input.toggleMouse || (event.down && !event.repeat);
                break;
            case rasm::Key::M:
                input.toggleSound = input.toggleSound || (event.down && !event.repeat);
                break;
            default:
                break;
            }
        }
        return input;
    }

    // The keys say where to go as the camera sees it.
    GameInput getGameInput(const Keys &keys, const PlayerInput &player, float cameraYaw)
    {
        const glm::vec2 forward(std::sin(cameraYaw), std::cos(cameraYaw));
        const glm::vec2 right(-forward.y, forward.x);
        glm::vec2 move = forward * static_cast<float>(keys.forward - keys.back) + right * static_cast<float>(keys.right - keys.left);
        if (glm::length(move) > 0.0f)
            move = glm::normalize(move);
        return {.move = move, .walk = keys.walk, .jump = player.jump};
    }

    void animateFox(rasm::Engine &engine, FoxModel &model, const Fox &fox, float seconds)
    {
        const float speed = glm::length(glm::vec2(fox.velocity.x, fox.velocity.z));
        const float moving = glm::smoothstep(0.1f, 0.8f, speed);
        const float running = fox.jumping ? 1.0f : glm::smoothstep(FOX_WALK_SPEED, 0.6f * FOX_RUN_SPEED, speed);
        engine.setAnimationLayer(model.entity, 1, {.weight = fox.jumping ? 1.0f : moving});
        engine.setAnimationWeight(model.entity, 1, model.walk, 1.0f - running, 0.0f);
        engine.setAnimationWeight(model.entity, 1, model.run, running, 0.0f);
        // The feet keep up with the ground. In the air the legs nearly stand still.
        const float clipSpeed = glm::mix(WALK_CLIP_SPEED, RUN_CLIP_SPEED, running);
        engine.setAnimationSpeed(model.entity, 1, fox.jumping ? 0.35f : std::clamp(speed / clipSpeed, 0.4f, 1.8f));

        const float difference = fox.position.y - model.height;
        model.height = fox.sinceGround > 0.0f || std::abs(difference) > 0.5f ? fox.position.y : model.height + difference * (1.0f - std::exp(-16.0f * seconds));
        engine.updateTransform(model.entity, {.position = glm::dvec3(fox.position.x, model.height, fox.position.z), .rotation = glm::angleAxis(fox.yaw, glm::vec3(0.0f, 1.0f, 0.0f)), .scale = glm::vec3(FOX_SCALE)});
    }

    // The sun, in the north, a little to the right of the gate.
    glm::vec3 getSunDirection(float degrees)
    {
        const float up = glm::radians(degrees);
        const float turn = glm::radians(14.0f);
        return {std::sin(turn) * std::cos(up), std::sin(up), -std::cos(turn) * std::cos(up)};
    }

    void setShadows(rasm::View &view, const Game &game, const Scenery &scenery, rasm::LightHandle sun, bool soft)
    {
        view.shadows[0] = {.light = sun, .distance = 60.0f, .lightSize = soft ? SUN_SIZE : 0.0f};
        view.shadowCount = 1;
        uint32_t order[LANTERN_COUNT];
        for (uint32_t i = 0; i < LANTERN_COUNT; ++i)
            order[i] = i;
        // The lit ones first, then the nearest.
        std::sort(order, order + LANTERN_COUNT, [&](uint32_t a, uint32_t b)
                  { return game.lanterns[a].lit != game.lanterns[b].lit ? game.lanterns[a].lit : glm::distance(game.level.lanterns[a], game.fox.position) < glm::distance(game.level.lanterns[b], game.fox.position); });
        // In the lanterns' own order, so the list changes only when another lantern comes near.
        std::sort(order, order + LANTERN_SHADOWS);
        for (uint32_t i = 0; i < LANTERN_SHADOWS; ++i)
        {
            if (game.lanterns[order[i]].lit)
                view.shadows[view.shadowCount++] = {.light = scenery.flameLights[order[i]], .size = 512, .distance = 12.0f, .lightSize = soft ? 0.12f : 0.0f};
        }
    }

#if defined(RASM_IMGUI)
    // One line of text at the bottom and the lanterns at the top.
    void drawUi(rasm::Engine &engine, const Game &game, bool demo, float darkness)
    {
        const float scale = ImGui::GetStyle().FontScaleDpi;
        const rasm::Window &window = engine.getMainWindow();
        const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings;
        ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0.0f, 0.0f), ImVec2(static_cast<float>(window.width), static_cast<float>(window.height)), IM_COL32(0, 0, 0, static_cast<int>(darkness * 255.0f)));
        ImGui::SetNextWindowBgAlpha(0.35f);
        ImGui::SetNextWindowPos(ImVec2(static_cast<float>(window.width) * 0.5f, static_cast<float>(window.height) - 18.0f * scale), ImGuiCond_Always, ImVec2(0.5f, 1.0f));
        ImGui::Begin("Fox", nullptr, flags);
        const uint32_t lit = countLit(game);
        if (game.won)
            ImGui::Text("Good morning. All lanterns lit after %.0f seconds.%s", game.seconds, demo ? "" : "  R: once more");
        else if (darkness > 0.0f)
            ImGui::TextUnformatted("A shade. Light keeps them away.");
        else if (lit == LANTERN_COUNT)
            ImGui::TextUnformatted("The gate in the north is open.");
        else if (lit > 0 || demo)
            ImGui::Text("Lanterns %u of %u", lit, LANTERN_COUNT);
        else
            ImGui::TextUnformatted("Light the five lanterns.   WASD run   Shift walk   Space jump   Mouse look   M sound");
        ImGui::End();
    }
#endif
}

int main(int argc, char **argv)
{
    ExampleArgs args = parseExampleArgs(argc, argv);
    bool demoOn = args.headless;
    bool effects = true;
    float skip = 0.0f;
    const char *wavPath = nullptr;
    for (int i = 1; i < argc; ++i)
    {
        demoOn = demoOn || std::strcmp(argv[i], "--demo") == 0;
        effects = effects && std::strcmp(argv[i], "--plain") != 0;
        if (std::strcmp(argv[i], "--skip") == 0 && i + 1 < argc)
            skip = static_cast<float>(std::atof(argv[i + 1]));
        if (std::strcmp(argv[i], "--wav") == 0 && i + 1 < argc)
            wavPath = argv[i + 1];
    }
    rasm::EngineConfig config = {.appName = "example_42",
                                 .windowWidth = 1280,
                                 .windowHeight = 720,
                                 .enableValidation = true,
                                 .preferredBackend = rasm::Backend::VULKAN,
                                 .assetRoot = RASM_EXAMPLE_ASSET_ROOT,
                                 .shaderDir = RASM_EXAMPLE_SHADER_DIR,
                                 .bloom = effects,
                                 .ambientOcclusion = effects,
                                 .environmentShadows = effects,
                                 .ui = true,
                                 .antiAliasing = effects ? rasm::AntiAliasing::TAA : rasm::AntiAliasing::NONE};
    applyExampleArgs(args, config);
    rasm::Engine engine(config);
    if (!engine.running())
        return 1;

    Game game = startGame();
    Demo demo;
    const rasm::SceneHandle scene = engine.createScene();
    const Scenery scenery = createScenery(engine, scene, game.level);
    FoxModel fox;
    if (!createFox(engine, scene, fox))
        return 1;

    float sunHeight = NIGHT_SUN;
    rasm::SkyDesc skyDesc = {.sunDirection = getSunDirection(sunHeight), .haze = 2.5f, .groundColor = glm::vec3(0.10f, 0.10f, 0.06f)};
    const rasm::EnvironmentHandle sky = engine.createSky(skyDesc);
    const rasm::LightHandle sun = engine.createLight(rasm::LightType::DIRECTIONAL);
    engine.addLightToScene(scene, sun);
    engine.setSceneEnvironment(scene, {.environment = sky});
    engine.setSceneFog(scene, {.enabled = effects, .visibility = 900.0f, .scaleHeight = 12.0f});

    FollowCamera follow = startFollowCamera(game);
    const rasm::CameraHandle camera = engine.createCamera({.type = rasm::CameraProjection::Type::PERSPECTIVE, .perspective = {.fovY = 55.0f, .aspect = 16.0f / 9.0f, .nearZ = 0.05f}}, {.position = follow.getPosition(), .rotation = follow.getRotation()});
    engine.setCameraController(camera, {.type = rasm::CameraController::Type::NONE});
    engine.addCameraToScene(scene, camera);
    if (!sky.isValid() || !sun.isValid() || !camera.isValid())
        return 1;
    // Night stays darker than day: the camera opens up by 3.3 stops and no more.
    engine.setCameraAutoExposure(camera, {.enabled = true, .minimum = 0.5f, .maximum = 10.0f});

    Effects looks = createEffects(engine, scene, game.level, fox.mesh, fox.entity, fox.walk, fox.run);
    float darkness = 0.0f; // 0 to 1: over the picture while the fox is taken back
#if defined(RASM_IMGUI)
    engine.setUiCallback([&]()
                         { drawUi(engine, game, demoOn, darkness); });
#endif

    const auto play = [&](const GameInput &input, const glm::vec2 &turn, float seconds)
    {
        updateGame(game, input, seconds);
        updateFollowCamera(follow, game, turn, seconds);
        // The sun follows the lanterns slowly.
        const float wantedSun = game.won ? MORNING_SUN : NIGHT_SUN + LANTERN_SUN * static_cast<float>(countLit(game));
        sunHeight += std::clamp(wantedSun - sunHeight, -0.8f * seconds, 0.8f * seconds);
    };
    // The demo's player thinks once for each step, and keeps the camera behind the fox.
    const auto playDemo = [&](float frame)
    {
        const int steps = getStepCount(frame);
        const float seconds = frame / static_cast<float>(steps);
        for (int i = 0; i < steps; ++i)
        {
            const float behind = std::remainder(game.fox.yaw - follow.yaw, glm::two_pi<float>());
            play(getDemoInput(demo, game), glm::vec2(behind * (1.0f - std::exp(-1.6f * seconds)), 0.0f), seconds);
        }
    };
    for (float time = 0.0f; demoOn && time < skip; time += 1.0f / 60.0f)
        playDemo(1.0f / 60.0f);

    std::optional<GameSounds> sounds;
    if (!args.headless || wavPath != nullptr)
        sounds.emplace(game, wavPath);

    Keys keys;
    uint32_t caughtShown = 0;
    bool mouseGrabbed = !demoOn;
    bool wonShown = false;
    rasm::View view = {.scene = scene, .camera = camera};
    if (args.waitForLoads)
        engine.waitForLoads();
    while (exampleRunning(engine, args))
    {
        engine.pollEvents();
        const float seconds = args.fixedStep || args.headless ? 1.0f / 60.0f : std::min(engine.getDeltaTime(), 0.1f);
        PlayerInput player = readInput(engine, keys);
        if (player.restart)
        {
            game = startGame();
            demo = {};
            follow = startFollowCamera(game);
            engine.resetCameraHistory(camera);
            sunHeight = NIGHT_SUN;
            wonShown = false;
            caughtShown = 0;
            darkness = 0.0f;
        }
        if (player.toggleMouse)
            mouseGrabbed = !mouseGrabbed;
        engine.setMouseGrab(mouseGrabbed);
        if (player.toggleSound && sounds)
            sounds->toggleMute();

        if (demoOn)
            playDemo(seconds);
        else
            play(getGameInput(keys, player, follow.yaw), mouseGrabbed ? -player.mouse * MOUSE_RADIANS : glm::vec2(0.0f), seconds);
        darkness = std::clamp(darkness + (game.caught > 0.5f ? 2.0f : -2.0f) * seconds, 0.0f, 1.0f);
        if (game.caughtCount != caughtShown)
        {
            caughtShown = game.caughtCount;
            follow = startFollowCamera(game);
            engine.resetCameraHistory(camera);
        }
        if (game.won && !wonShown)
            std::printf("Won after %.1f seconds.\n", game.seconds);
        wonShown = game.won;

        skyDesc.sunDirection = getSunDirection(sunHeight);
        engine.updateSky(sky, skyDesc);
        rasm::Light light = engine.getLight(sun);
        light.direction = -skyDesc.sunDirection;
        light.color = rasm::getSunColor(skyDesc);
        light.intensity = skyDesc.sunIntensity;
        engine.updateLight(sun, light);

        engine.setAnimationTime(engine.getAnimationTime() + static_cast<double>(seconds));
        animateFox(engine, fox, game.fox, seconds);
        for (uint32_t i = 0; i < LANTERN_COUNT; ++i)
            updateFlame(engine, scenery, game.level, i, game.lanterns[i].flame, engine.getAnimationTime());
        // A little deeper than the rules' gate, whose top ends level with the ground.
        engine.updateTransform(scenery.gate, {.position = glm::dvec3(0.0, static_cast<double>(-(GATE_HEIGHT + 0.05f) * game.gateOpen), 0.0)});
        const float day = glm::smoothstep(NIGHT_SUN, MORNING_SUN, sunHeight);
        updateEffects(engine, looks, game, day, seconds);
        if (sounds)
            sounds->update(game, follow, looks.printCount, day, seconds);
        engine.setCameraTransform(camera, {.position = follow.getPosition(), .rotation = follow.getRotation()});
        setShadows(view, game, scenery, sun, effects);
        engine.render(&view, 1);
    }
    const int result = exampleExit(args);
    return wavPath != nullptr && !sounds->isFileWhole() ? 1 : result;
}
