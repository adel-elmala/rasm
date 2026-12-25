#include "glm/glm.hpp"
#include "glm/gtc/matrix_transform.hpp"
#include "glm/gtc/quaternion.hpp"

#include "rasm/rasm.h"

#include "exampleArgs.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

// Scene files. A first engine builds a small level in code: models and a texture from files, a ground mesh made in code
// (saveMeshFile writes it as a .rmesh beside the level, and SceneSaveOptions::meshFiles names it), an application
// material, three lights, a camera with a controller and a grid, the environment, a clip that plays with root motion, a
// helmet attached to the fox's head and morph weights.
// saveScene writes it to assets/generated/35_scene_file/level.rscene. A second engine starts fresh, loadScene makes the
// level again from the file, and the two frames are compared pixel by pixel; the second engine saves the level again
// and the two files are compared byte by byte. Every asset is named by its source path, so with --cooked <dir> the
// second engine loads the package rasm-cook made, from the same file. It prints the times and the file's size, returns
// 1 when the frames or the files differ, and then shows the loaded level.

namespace
{
    constexpr const char *SCENE_PATH = "generated/35_scene_file/level.rscene";
    constexpr const char *GROUND_PATH = "generated/35_scene_file/ground.rmesh";
    constexpr uint32_t COMPARE_FRAMES = 40;
    constexpr double ANIMATION_TIME = 1.25;

    struct Level
    {
        rasm::SceneHandle scene;
        rasm::CameraHandle camera;
    };

    struct Difference
    {
        uint64_t pixels = 0;
        uint32_t maxChannel = 0;
    };

    rasm::EngineConfig makeConfig(const ExampleArgs &args, const char *name)
    {
        rasm::EngineConfig config = {
            .appName = name,
            .windowWidth = 1280,
            .windowHeight = 720,
            .enableValidation = true,
            .assetRoot = RASM_EXAMPLE_ASSET_ROOT,
            .shaderDir = RASM_EXAMPLE_SHADER_DIR};
        applyExampleArgs(args, config);
        return config;
    }

    rasm::Transform makeTransform(const glm::vec3 &position, float scale, float yaw = 0.0f)
    {
        return rasm::Transform{position, glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(scale)};
    }

    // A 6 m square of gentle waves.
    rasm::MeshBuild makeGround()
    {
        constexpr uint32_t CELLS = 64;
        constexpr float SIZE = 6.0f;
        std::vector<rasm::Vertex> vertices;
        std::vector<uint32_t> indices;
        for (uint32_t z = 0; z <= CELLS; ++z)
        {
            for (uint32_t x = 0; x <= CELLS; ++x)
            {
                const float u = static_cast<float>(x) / CELLS;
                const float v = static_cast<float>(z) / CELLS;
                const float px = (u - 0.5f) * SIZE;
                const float pz = (v - 0.5f) * SIZE;
                const float height = 0.04f * std::sin(px * 2.0f) * std::cos(pz * 1.5f);
                const glm::vec3 normal = glm::normalize(glm::vec3(-0.08f * std::cos(px * 2.0f) * std::cos(pz * 1.5f), 1.0f, 0.06f * std::sin(px * 2.0f) * std::sin(pz * 1.5f)));
                rasm::Vertex vertex = {};
                vertex.pos = glm::vec3(px, height, pz);
                vertex.normal = normal;
                vertex.uv[0] = glm::vec2(u, v) * 4.0f;
                vertices.push_back(vertex);
            }
        }
        for (uint32_t z = 0; z < CELLS; ++z)
        {
            for (uint32_t x = 0; x < CELLS; ++x)
            {
                const uint32_t corner = z * (CELLS + 1) + x;
                indices.insert(indices.end(), {corner, corner + CELLS + 1, corner + 1, corner + 1, corner + CELLS + 1, corner + CELLS + 2});
            }
        }
        return rasm::buildMesh(std::move(vertices), std::move(indices));
    }

    bool buildLevel(rasm::Engine &engine, Level &level, rasm::MeshHandle &ground)
    {
        level.scene = engine.createScene();
        const rasm::EnvironmentHandle sunset = engine.loadEnvironment("environments/venice_sunset_2k.hdr");
        const rasm::MeshHandle helmet = engine.loadGLTF("models/gltf/DamagedHelmet/DamagedHelmet.gltf");
        const rasm::MeshHandle fox = engine.loadGLTF("models/gltf/Fox/Fox.glb");
        const rasm::MeshHandle morphCube = engine.loadGLTF("models/gltf/AnimatedMorphCube/AnimatedMorphCube.glb");
        const rasm::MeshHandle duck = engine.loadMesh("models/obj/rubber_duck/rubber_duck.obj");
        const rasm::TextureHandle duckColor = engine.loadTexture("models/obj/rubber_duck/rubber_duck.jpg", rasm::Format::R8G8B8A8_SRGB);
        if (!sunset.isValid() || !helmet.isValid() || !fox.isValid() || !morphCube.isValid() || !duck.isValid() || !duckColor.isValid())
            return false;

        rasm::MeshBuild groundBuild = makeGround();
        if (!rasm::saveMeshFile(engine.resolveAssetPath(GROUND_PATH), groundBuild))
            return false;
        ground = engine.createMesh(std::move(groundBuild));
        const rasm::MaterialHandle groundMaterial = engine.createMaterial(rasm::MaterialType::PBR);
        rasm::Material groundValues = engine.getMaterial(groundMaterial);
        groundValues.params[static_cast<uint32_t>(rasm::PbrParam::ALBEDO)] = 0.2f;
        groundValues.params[static_cast<uint32_t>(rasm::PbrParam::ALBEDO) + 1] = 0.19f;
        groundValues.params[static_cast<uint32_t>(rasm::PbrParam::ALBEDO) + 2] = 0.17f;
        groundValues.params[static_cast<uint32_t>(rasm::PbrParam::ROUGHNESS)] = 0.85f;
        engine.updateMaterial(groundMaterial, groundValues);
        const rasm::MaterialHandle duckMaterial = engine.createMaterial(rasm::MaterialType::PBR, {duckColor});

        engine.setSceneEnvironment(level.scene, rasm::SceneEnvironment{.environment = sunset, .intensity = 0.8f, .rotation = 1.15f});
        engine.addEntityToScene(level.scene, engine.createEntity("ground", ground, groundMaterial, makeTransform(glm::vec3(0.0f, -0.05f, 0.0f), 1.0f)));
        engine.addEntityToScene(level.scene, engine.createEntity("helmet", helmet, {}, makeTransform(glm::vec3(0.45f, 0.5f, -0.1f), 0.4f, 0.3f)));
        const rasm::EntityHandle foxEntity = engine.createEntity("fox", fox, {}, makeTransform(glm::vec3(1.45f, 0.0f, 0.0f), 0.009f, -0.9f));
        engine.addEntityToScene(level.scene, foxEntity);
        const rasm::EntityHandle cubeEntity = engine.createEntity("morph cube", morphCube, {}, makeTransform(glm::vec3(-0.6f, 0.25f, 0.6f), 0.18f, 0.6f));
        engine.addEntityToScene(level.scene, cubeEntity);
        engine.addEntityToScene(level.scene, engine.createEntity("duck", duck, duckMaterial, makeTransform(glm::vec3(0.0f, 0.15f, 0.8f), 0.2f, 0.3f)));

        rasm::CameraHandle camera = engine.createCamera(rasm::CameraProjection{.type = rasm::CameraProjection::Type::PERSPECTIVE,
                                                                               .perspective{.fovY = 40.0f, .aspect = 1280.0f / 720.0f, .nearZ = 0.05f}},
                                                        rasm::Transform{});
        const glm::vec3 eye(-0.4f, 1.3f, 3.6f);
        const glm::vec3 center(0.2f, 0.35f, 0.2f);
        engine.setCameraTransform(camera, rasm::Transform{eye, glm::quatLookAt(glm::normalize(center - eye), glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(1.0f)});
        engine.setCameraController(camera, rasm::CameraController{.type = rasm::CameraController::Type::TRACK_BALL,
                                                                  .trackBall = {.radius = glm::length(eye - center), .center = center, .orbitSensitivity = 1.0f},
                                                                  .easingSpeed = 6.0f});
        engine.setCameraExposure(camera, 1.2f);
        engine.setCameraBloomStrength(camera, 0.06f);
        engine.setCameraGrid(camera, rasm::Grid{.enabled = true, .origin = glm::dvec3(0.0, -0.049, 0.0), .cellSize = 0.5, .extent = glm::vec2(3.0f), .fadeDistance = 12.0f});
        engine.addCameraToScene(level.scene, camera);
        level.camera = camera;

        engine.addLightToScene(level.scene, engine.createLight(rasm::LightType::DIRECTIONAL, glm::vec3(1.0f, 0.85f, 0.7f), glm::dvec3(0.0), glm::normalize(glm::vec3(0.4f, -0.6f, -0.7f)), 2.0f, 0.0f));
        engine.addLightToScene(level.scene, engine.createLight(rasm::LightType::POINT, glm::vec3(1.0f, 0.4f, 0.15f), glm::dvec3(-1.2, 0.6, 0.9), glm::vec3(0.0f, -1.0f, 0.0f), 6.0f, 4.0f));
        engine.addLightToScene(level.scene, engine.createLight(rasm::LightType::SPOT, glm::vec3(0.4f, 0.6f, 1.0f), glm::dvec3(1.4, 2.2, 1.2), glm::normalize(glm::vec3(0.0f, -1.0f, -0.6f)), 25.0f, 8.0f, 0.15f, 0.45f));

        // The clips are known once the meshes are in.
        engine.waitForLoads();
        const int32_t run = engine.findAnimation(fox, "Run");
        const int32_t head = engine.findAnimationNode(fox, "b_Head_05");
        const int32_t root = engine.findAnimationNode(fox, "b_Root_00");
        if (run < 0 || head < 0 || root < 0)
            return false;
        // A small helmet on the fox's head, its transform local to the head (attachEntity): the node's matrix at rest,
        // inverted, times where the helmet goes.
        glm::dmat4 node(1.0);
        engine.getAnimationNodeTransform(foxEntity, head, node);
        const glm::dmat4 local = glm::inverse(node) * glm::translate(glm::dmat4(1.0), glm::dvec3(node[3]) + glm::dvec3(0.0, 0.08, 0.0)) * glm::scale(glm::dmat4(1.0), glm::dvec3(0.09));
        const glm::dvec3 scale(glm::length(glm::dvec3(local[0])), glm::length(glm::dvec3(local[1])), glm::length(glm::dvec3(local[2])));
        const glm::dmat3 rotation(glm::dvec3(local[0]) / scale.x, glm::dvec3(local[1]) / scale.y, glm::dvec3(local[2]) / scale.z);
        const rasm::EntityHandle hat = engine.createEntity("fox helmet", helmet, {}, rasm::Transform{glm::dvec3(local[3]), glm::quat(glm::quat_cast(rotation)), glm::vec3(scale)});
        engine.addEntityToScene(level.scene, hat);
        engine.attachEntity(hat, foxEntity, head);
        engine.setAnimationTime(ANIMATION_TIME);
        // The fox's root node has no clip of its own: root motion only takes the fox through the blend path, which a file
        // keeps too.
        engine.setRootMotion(foxEntity, root);
        engine.playAnimation(foxEntity, rasm::AnimationPlay{.clip = static_cast<uint32_t>(run), .startTime = 0.4, .speed = 0.8f});
        const float weights[] = {0.7f, 0.35f};
        engine.setMorphWeights(cubeEntity, weights, 2);
        return true;
    }

    // Frame frames - 1 is copied: the frames before let the loads, TAA and the camera settle.
    bool renderFrames(rasm::Engine &engine, const Level &level, uint32_t frames, rasm::ReadbackImage &image)
    {
        rasm::ReadbackHandle readback;
        for (uint32_t i = 0; i < frames && engine.running(); ++i)
        {
            if (i + 1 == frames)
                readback = engine.readFrame();
            engine.render(level.scene, level.camera);
        }
        return readback.isValid() && engine.takeReadback(readback, image);
    }

    Difference compare(const rasm::ReadbackImage &a, const rasm::ReadbackImage &b)
    {
        Difference difference;
        if (a.width != b.width || a.height != b.height || a.pixels.size() != b.pixels.size())
            return {.pixels = UINT64_MAX, .maxChannel = 255};
        for (size_t i = 0; i < a.pixels.size(); i += 4)
        {
            uint32_t pixel = 0;
            for (size_t c = 0; c < 4; ++c)
                pixel = std::max(pixel, static_cast<uint32_t>(std::abs(static_cast<int>(a.pixels[i + c]) - static_cast<int>(b.pixels[i + c]))));
            difference.pixels += pixel > 0 ? 1 : 0;
            difference.maxChannel = std::max(difference.maxChannel, pixel);
        }
        return difference;
    }

    std::string readBytes(const std::string &path)
    {
        std::ifstream file(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    }

    double millisecondsSince(std::chrono::steady_clock::time_point start)
    {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    }
}

int main(int argc, char **argv)
{
    ExampleArgs args = parseExampleArgs(argc, argv);

    std::string savedPath;
    rasm::ReadbackImage built;
    {
        rasm::Engine engine(makeConfig(args, "RASM Scene File (built)"));
        if (!engine.running())
            return 1;
        Level level;
        rasm::MeshHandle ground;
        if (!buildLevel(engine, level, ground))
        {
            std::printf("The level could not be built.\n");
            return 1;
        }
        if (!renderFrames(engine, level, COMPARE_FRAMES, built))
            return 1;
        const rasm::SceneMeshFile groundFile = {.mesh = ground, .path = GROUND_PATH};
        const auto start = std::chrono::steady_clock::now();
        if (!rasm::saveScene(engine, level.scene, SCENE_PATH, rasm::SceneSaveOptions{.meshFiles = &groundFile, .meshFileCount = 1}))
            return 1;
        const double saveMs = millisecondsSince(start);
        savedPath = engine.resolveAssetPath(SCENE_PATH);
        std::printf("Saved %s (%zu bytes) in %.2f ms.\n", SCENE_PATH, readBytes(savedPath).size(), saveMs);
    }

    // A fresh engine on the saved clock: its animations go on from the saved pose, and saving again gives the same bytes.
    rasm::Engine engine(makeConfig(args, "RASM Scene File"));
    if (!engine.running())
        return 1;
    engine.setAnimationTime(ANIMATION_TIME);
    rasm::LoadedScene loaded;
    const auto start = std::chrono::steady_clock::now();
    if (!rasm::loadScene(engine, SCENE_PATH, loaded) || loaded.cameras.empty())
        return 1;
    const double loadMs = millisecondsSince(start);
    engine.waitForLoads();
    const double loadedMs = millisecondsSince(start);
    const Level level = {.scene = loaded.scene, .camera = loaded.cameras[0]};
    rasm::ReadbackImage image;
    if (!renderFrames(engine, level, COMPARE_FRAMES, image))
        return 1;
    const Difference difference = compare(built, image);
    std::printf("Loaded %zu entities, %zu lights and %zu cameras in %.2f ms (assets in after %.0f ms). Frames: %llu pixels differ, by at most %u.\n",
                loaded.entities.size(), loaded.lights.size(), loaded.cameras.size(), loadMs, loadedMs, static_cast<unsigned long long>(difference.pixels), difference.maxChannel);

    const std::string resavedPath = savedPath + ".again";
    if (!rasm::saveScene(engine, level.scene, resavedPath))
        return 1;
    const bool sameBytes = readBytes(resavedPath) == readBytes(savedPath);
    std::filesystem::remove(resavedPath);
    std::printf("Saved again: %s.\n", sameBytes ? "the same bytes" : "DIFFERENT bytes");
    std::fflush(stdout);
    if (difference.pixels != 0 || !sameBytes)
        return 1;

    const rasm::EntityHandle fox = rasm::findLoadedEntity(loaded, "fox");
    if (!fox.isValid())
        return 1;
    double seconds = ANIMATION_TIME;
    auto lastTime = std::chrono::steady_clock::now();
    while (exampleRunning(engine, args))
    {
        const auto now = std::chrono::steady_clock::now();
        seconds += args.fixedStep ? 1.0 / 60.0 : std::chrono::duration<double>(now - lastTime).count();
        lastTime = now;
        engine.setAnimationTime(seconds);
        engine.render(level.scene, level.camera);
    }
    return exampleExit(args);
}
