// Example 37: attachments, pose queries and root motion.
//
//   swords     three foxes run in a circle, each with a sword in its right front paw (attachEntity to b_RightHand_08): the
//              Animate pass places the sword on the GPU, every frame, after it posed the fox
//   sparks     every 0.1 s a spark is left where the first fox's sword tip is, from getAnimationNodeTransform (the
//              keyframes sampled on the CPU): the trail starts at the tip the GPU drew
//   detach     every 6 s the third fox drops its sword for 2 s (detachEntity keeps it where it was) and takes it back
//   walkers    a box figure whose Walk clip moves its root: with root motion (setRootMotion) the walker turns slowly and
//              moves by takeRootMotion each frame, cross-fading to Idle and back, so it slows down and speeds up; beside
//              it the same clip without root motion walks forward and jumps back each loop
//   circle     a walker whose Turn clip walks a quarter of a circle per loop: setRootMotion with turn gives its turn to
//              the entity too, so it walks round and round
//   at rest    a walker that plays nothing, with a lantern in its hand: a parent that plays nothing is posed at rest
//
// Options:
//   --aa taa             the scene target gets a motion color and the frames blend (addTaaPass)
//   --msaa N             N samples per pixel (2, 4 or 8)
//   --crowd N            N more foxes in a grid, each running with a sword
//   --no-swords          the crowd runs without swords (the cost of N attachments is the difference)
//   --closeup            the camera runs beside the first fox, 2.3 m from it
//   --bench              the GPU time per pass, and the CPU time of getAnimationNodeTransform per call (one per crowd fox)
#include "glm/glm.hpp"
#include "glm/gtc/matrix_transform.hpp"
#include "glm/gtc/quaternion.hpp"

#include "rasm/rasm.h"

#include "exampleArgs.h"
#include "exampleBench.h"

#if defined(RASM_IMGUI)
#include "imgui.h"
#endif

#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace
{
    constexpr double FIXED_STEP_SECONDS = 1.0 / 60.0;
    constexpr float FOX_SCALE = 0.012f;
    constexpr uint32_t FOX_COUNT = 3;
    constexpr double CIRCLE_RADIUS = 2.2;
    constexpr double CIRCLE_SPEED = 0.55; // radians per second
    constexpr uint32_t SPARK_COUNT = 40;
    constexpr double SPARK_SECONDS = 0.1;
    constexpr float SWORD_LENGTH = 0.8f;
    const glm::vec3 SUN_DIRECTION = glm::vec3(-0.4f, -1.0f, -0.6f);

    // A box from min to max, its faces' normals outwards.
    void addBox(std::vector<rasm::Vertex> &vertices, std::vector<uint32_t> &indices, const glm::vec3 &min, const glm::vec3 &max)
    {
        const glm::vec3 normals[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
        const glm::vec3 center = 0.5f * (min + max);
        const glm::vec3 half = 0.5f * (max - min);
        for (const glm::vec3 &n : normals)
        {
            const glm::vec3 u = std::abs(n.y) > 0.5f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0);
            const glm::vec3 v = glm::cross(n, u);
            const glm::vec3 corners[4] = {n - u - v, n + u - v, n + u + v, n - u + v};
            const auto first = static_cast<uint32_t>(vertices.size());
            for (const glm::vec3 &corner : corners)
                vertices.push_back({.pos = center + corner * half, .normal = n, .uv = {glm::vec2(0.0f), glm::vec2(0.0f), glm::vec2(0.0f)}, .tangent = glm::vec4(0.0f)});
            for (uint32_t index : {0u, 1u, 2u, 0u, 2u, 3u})
                indices.push_back(first + index);
        }
    }

    rasm::MeshHandle createCube(rasm::Engine &engine)
    {
        std::vector<rasm::Vertex> vertices;
        std::vector<uint32_t> indices;
        addBox(vertices, indices, glm::vec3(-0.5f), glm::vec3(0.5f));
        return engine.createMesh(std::move(vertices), std::move(indices));
    }

    // A sword along +Y from its grip at the origin: grip, guard, then a blade of SWORD_LENGTH.
    rasm::MeshHandle createSword(rasm::Engine &engine)
    {
        std::vector<rasm::Vertex> vertices;
        std::vector<uint32_t> indices;
        addBox(vertices, indices, glm::vec3(-0.012f, -0.1f, -0.012f), glm::vec3(0.012f, 0.0f, 0.012f));
        addBox(vertices, indices, glm::vec3(-0.07f, 0.0f, -0.015f), glm::vec3(0.07f, 0.02f, 0.015f));
        addBox(vertices, indices, glm::vec3(-0.022f, 0.02f, -0.005f), glm::vec3(0.022f, SWORD_LENGTH, 0.005f));
        return engine.createMesh(std::move(vertices), std::move(indices));
    }

    rasm::MaterialHandle createColorMaterial(rasm::Engine &engine, const glm::vec3 &color, float roughness, float metallic, float emissive)
    {
        auto material = engine.createMaterial(rasm::MaterialType::PBR);
        auto values = engine.getMaterial(material);
        for (uint32_t i = 0; i < 3; ++i)
        {
            values.params[static_cast<uint32_t>(rasm::PbrParam::ALBEDO) + i] = color[i];
            values.params[static_cast<uint32_t>(rasm::PbrParam::EMISSIVE_FACTOR) + i] = color[i] * emissive;
        }
        values.params[static_cast<uint32_t>(rasm::PbrParam::ROUGHNESS)] = roughness;
        values.params[static_cast<uint32_t>(rasm::PbrParam::METALLIC)] = metallic;
        engine.updateMaterial(material, values);
        return material;
    }

    rasm::Transform makeTransform(const glm::dvec3 &position, float scale, float yaw)
    {
        return rasm::Transform{position, glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(scale)};
    }

    // A fox's place on its circle: it faces along the circle.
    rasm::Transform getRunnerTransform(uint32_t index, double seconds)
    {
        const double angle = CIRCLE_SPEED * seconds + 2.0 * 3.14159265358979 * index / FOX_COUNT;
        const glm::dvec3 position(CIRCLE_RADIUS * std::cos(angle), 0.0, CIRCLE_RADIUS * std::sin(angle) - 1.0);
        return makeTransform(position, FOX_SCALE, static_cast<float>(-angle));
    }

    // The matrix that holds the sword in the node's space so that, at the rest pose, its grip is at the node and its blade
    // points along the fox's forward axis, tilted up: the node's world matrix at rest, inverted, times where the sword goes.
    rasm::Transform getSwordLocal(rasm::Engine &engine, rasm::EntityHandle fox, int32_t hand)
    {
        glm::dmat4 node(1.0);
        engine.getAnimationNodeTransform(fox, hand, node);
        const rasm::Transform foxTransform = engine.getTransform(fox);
        const glm::quat blade = foxTransform.rotation * glm::angleAxis(0.5f, glm::vec3(1.0f, 0.0f, 0.0f));
        const glm::dmat4 placed = glm::translate(glm::dmat4(1.0), glm::dvec3(node[3])) * glm::dmat4(glm::mat4_cast(blade));
        const glm::dmat4 local = glm::inverse(node) * placed;
        const glm::dvec3 scale(glm::length(glm::dvec3(local[0])), glm::length(glm::dvec3(local[1])), glm::length(glm::dvec3(local[2])));
        const glm::dmat3 rotation(glm::dvec3(local[0]) / scale.x, glm::dvec3(local[1]) / scale.y, glm::dvec3(local[2]) / scale.z);
        return rasm::Transform{glm::dvec3(local[3]), glm::quat(glm::quat_cast(rotation)), glm::vec3(scale)};
    }
}

int main(int argc, char **argv)
{
    ExampleArgs args = parseExampleArgs(argc, argv);
    bool taa = false;
    uint32_t samples = 1;
    uint32_t crowdCount = 0;
    bool crowdSwords = true;
    bool closeup = false;
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--aa") == 0 && i + 1 < argc)
            taa = std::strcmp(argv[++i], "taa") == 0;
        else if (std::strcmp(argv[i], "--msaa") == 0 && i + 1 < argc)
            samples = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        else if (std::strcmp(argv[i], "--crowd") == 0 && i + 1 < argc)
            crowdCount = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        else if (std::strcmp(argv[i], "--no-swords") == 0)
            crowdSwords = false;
        else if (std::strcmp(argv[i], "--closeup") == 0)
            closeup = true;
    }

    rasm::EngineConfig config = {.appName = "example_37",
                                 .windowWidth = 1280,
                                 .windowHeight = 720,
                                 .enableValidation = true,
                                 .preferredBackend = rasm::Backend::VULKAN,
                                 .assetRoot = RASM_EXAMPLE_ASSET_ROOT,
                                 .shaderDir = RASM_EXAMPLE_SHADER_DIR,
                                 .ui = true};
    applyExampleArgs(args, config);
    ExampleBench bench{.on = hasBenchFlag(argc, argv), .warmup = getBenchWarmup(argc, argv)};
    if (bench.on)
    {
        config.enableValidation = false;
        config.ui = false;
        config.showStats = false;
        config.windowWidth = 1920;
        config.windowHeight = 1080;
    }
    rasm::Engine engine(config);
    if (!engine.running())
        return 1;

    const rasm::SceneHandle scene = engine.createScene();
    const rasm::MeshHandle foxMesh = engine.loadGLTF("models/gltf/Fox/Fox.glb");
    const rasm::MeshHandle walkerMesh = engine.loadGLTF("models/gltf/RootMotionWalker/RootMotionWalker.gltf");
    const rasm::MeshHandle cubeMesh = createCube(engine);
    const rasm::MeshHandle swordMesh = createSword(engine);
    if (!foxMesh.isValid() || !walkerMesh.isValid() || !cubeMesh.isValid() || !swordMesh.isValid())
        return 1;
    // The clips' and nodes' names are known once the meshes are in.
    engine.waitForLoads();
    const int32_t run = engine.findAnimation(foxMesh, "Run");
    const int32_t hand = engine.findAnimationNode(foxMesh, "b_RightHand_08");
    const int32_t walk = engine.findAnimation(walkerMesh, "Walk");
    const int32_t idle = engine.findAnimation(walkerMesh, "Idle");
    const int32_t turn = engine.findAnimation(walkerMesh, "Turn");
    const int32_t walkerRoot = engine.findAnimationNode(walkerMesh, "root");
    const int32_t walkerHand = engine.findAnimationNode(walkerMesh, "hand_R");
    if (!engine.isLoaded(foxMesh) || !engine.isLoaded(walkerMesh) || run < 0 || hand < 0 || walk < 0 || idle < 0 || turn < 0 || walkerRoot < 0 || walkerHand < 0)
        return 1;

    const rasm::MaterialHandle steel = createColorMaterial(engine, glm::vec3(0.85f, 0.87f, 0.9f), 0.25f, 1.0f, 0.0f);
    const rasm::MaterialHandle sparkMaterial = createColorMaterial(engine, glm::vec3(1.0f, 0.55f, 0.15f), 0.5f, 0.0f, 4.0f);
    const rasm::MaterialHandle lanternMaterial = createColorMaterial(engine, glm::vec3(1.0f, 0.85f, 0.4f), 0.5f, 0.0f, 3.0f);
    const rasm::EntityHandle ground = engine.createEntity("ground", cubeMesh, createColorMaterial(engine, glm::vec3(0.55f), 0.8f, 0.0f, 0.0f),
                                                          rasm::Transform{glm::dvec3(0.0, -0.05, -4.0), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(40.0f, 0.1f, 40.0f)});
    engine.addEntityToScene(scene, ground);

    // The swords' local transforms come from a fox at rest: getAnimationNodeTransform before it plays.
    rasm::EntityHandle foxes[FOX_COUNT];
    rasm::EntityHandle swords[FOX_COUNT];
    rasm::Transform swordLocal;
    for (uint32_t i = 0; i < FOX_COUNT; ++i)
    {
        foxes[i] = engine.createEntity("fox " + std::to_string(i), foxMesh, {}, getRunnerTransform(i, 0.0));
        engine.addEntityToScene(scene, foxes[i]);
        if (i == 0)
            swordLocal = getSwordLocal(engine, foxes[0], hand);
        engine.playAnimation(foxes[i], {.clip = static_cast<uint32_t>(run), .clipTime = 0.3f * static_cast<float>(i)});
        swords[i] = engine.createEntity("sword " + std::to_string(i), swordMesh, steel, swordLocal);
        engine.addEntityToScene(scene, swords[i]);
        engine.attachEntity(swords[i], foxes[i], hand);
    }

    std::vector<rasm::EntityHandle> crowd;
    const auto side = static_cast<uint32_t>(std::ceil(std::sqrt(static_cast<double>(crowdCount))));
    for (uint32_t i = 0; i < crowdCount; ++i)
    {
        const glm::dvec3 position(-0.5 * side + static_cast<double>(i % side), 0.0, -6.0 - static_cast<double>(i / side));
        const rasm::EntityHandle fox = engine.createEntity("crowd fox", foxMesh, {}, makeTransform(position, FOX_SCALE * 0.7f, 0.0f));
        engine.addEntityToScene(scene, fox);
        engine.playAnimation(fox, {.clip = static_cast<uint32_t>(run), .clipTime = 0.37f * static_cast<float>(i % 7)});
        crowd.push_back(fox);
        if (!crowdSwords)
            continue;
        const rasm::EntityHandle sword = engine.createEntity("crowd sword", swordMesh, steel, swordLocal);
        engine.addEntityToScene(scene, sword);
        engine.attachEntity(sword, fox, hand);
    }

    // Walkers: one with root motion, one without, one that plays nothing and holds a lantern.
    const rasm::EntityHandle walker = engine.createEntity("walker", walkerMesh, {}, makeTransform(glm::dvec3(-3.0, 0.0, 1.8), 1.0f, 0.8f));
    const rasm::EntityHandle inPlace = engine.createEntity("walker in place", walkerMesh, {}, makeTransform(glm::dvec3(4.4, 0.0, 0.6), 1.0f, 0.0f));
    const rasm::EntityHandle circling = engine.createEntity("walker on a circle", walkerMesh, {}, makeTransform(glm::dvec3(2.0, 0.0, 2.2), 1.0f, 0.0f));
    const rasm::EntityHandle still = engine.createEntity("walker at rest", walkerMesh, {}, makeTransform(glm::dvec3(0.0, 0.0, -1.0), 1.0f, 0.4f));
    for (const rasm::EntityHandle entity : {walker, inPlace, circling, still})
        engine.addEntityToScene(scene, entity);
    engine.setRootMotion(walker, walkerRoot);
    engine.playAnimation(walker, {.clip = static_cast<uint32_t>(walk)});
    engine.playAnimation(inPlace, {.clip = static_cast<uint32_t>(walk)});
    engine.setRootMotion(circling, walkerRoot, true);
    engine.playAnimation(circling, {.clip = static_cast<uint32_t>(turn)});
    const rasm::Transform lanternLocal{glm::dvec3(0.0, -0.44, 0.04), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(0.08f)};
    for (const rasm::EntityHandle holder : {walker, still})
    {
        const rasm::EntityHandle lantern = engine.createEntity("lantern", cubeMesh, lanternMaterial, lanternLocal);
        engine.addEntityToScene(scene, lantern);
        engine.attachEntity(lantern, holder, walkerHand);
    }

    // Sparks, reused oldest first: no entity is made while the example runs.
    std::array<rasm::EntityHandle, SPARK_COUNT> sparks;
    for (rasm::EntityHandle &spark : sparks)
    {
        spark = engine.createEntity("spark", cubeMesh, sparkMaterial, makeTransform(glm::dvec3(0.0, -5.0, 0.0), 0.02f, 0.0f));
        engine.addEntityToScene(scene, spark);
    }
    uint32_t nextSpark = 0;
    double nextSparkTime = 0.0;

    const rasm::CameraHandle camera = engine.createCamera(
        rasm::CameraProjection{.type = rasm::CameraProjection::Type::PERSPECTIVE,
                               .perspective{.fovY = 40.0f, .aspect = static_cast<float>(config.windowWidth) / static_cast<float>(config.windowHeight), .nearZ = 0.1f}},
        rasm::Transform{glm::dvec3(0.0, 3.6, 7.4), glm::quatLookAt(glm::normalize(glm::vec3(0.0f, -3.2f, -7.8f)), glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(1.0f)});
    const glm::vec3 orbitCenter(0.0f, 0.4f, -0.4f);
    if (!closeup)
        engine.setCameraController(camera, rasm::CameraController{
                                               .type = rasm::CameraController::Type::TRACK_BALL,
                                               .trackBall = {.radius = glm::length(orbitCenter - glm::vec3(engine.getCameraTransform(camera).position)), .center = orbitCenter, .orbitSensitivity = 1.0f},
                                               .easingSpeed = 6.0f});
    engine.addCameraToScene(scene, camera);
    const rasm::LightHandle sun = engine.createLight(rasm::LightType::DIRECTIONAL, glm::vec3(1.0f, 0.9f, 0.8f), glm::vec3(0.0f), glm::normalize(SUN_DIRECTION), 3.0f, 0.0f);
    engine.addLightToScene(scene, sun);
    engine.setSceneEnvironment(scene, rasm::SceneEnvironment{.environment = engine.loadEnvironment("environments/venice_sunset_2k.hdr"), .intensity = 0.6f});
    if (!camera.isValid() || !sun.isValid())
        return 1;

    rasm::RenderGraph graph = engine.createRenderGraph();
    const rasm::RenderTargetHandle sceneTarget = graph.createRenderTarget({
        .name = "scene_hdr",
        .swapchainScale = 1.0f,
        .colorFormats = {rasm::SCENE_COLOR_FORMAT, taa ? rasm::MOTION_FORMAT : rasm::Format::UNKNOWN},
        .depthFormat = rasm::Format::D32_SFLOAT,
        .samples = samples,
    });
    const rasm::SceneShadow shadow = engine.addShadowPasses(graph, scene, camera, rasm::ShadowDesc{.light = sun, .cascadeCount = 4, .size = 2048, .distance = 20.0f});
    if (!shadow.map.isValid() || !engine.addScenePasses(graph, scene, camera, sceneTarget, &shadow, 1))
        return 1;
    // TAA resolves the samples itself; without it a multisampled target is resolved first.
    rasm::RenderTargetHandle resolved = sceneTarget;
    if (taa)
        resolved = engine.addTaaPass(graph, sceneTarget, camera);
    else if (samples > 1)
        resolved = engine.addMsaaResolvePass(graph, sceneTarget, camera);
    if (!resolved.isValid() || !engine.addToneMapPass(graph, resolved, camera))
        return 1;
    engine.addUiPass(graph);

    double walkerSpeed = 0.0;
#if defined(RASM_IMGUI)
    engine.setUiCallback(
        [&]()
        {
            const float scale = ImGui::GetStyle().FontScaleDpi;
            ImGui::SetNextWindowPos(ImVec2(10.0f * scale, static_cast<float>(engine.getMainWindow().height) - 10.0f * scale), ImGuiCond_Always, ImVec2(0.0f, 1.0f));
            ImGui::Begin("Attachments", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
            rasm::AnimationState state;
            const bool walking = engine.getAnimationState(walker, 0, state) && state.clip == static_cast<uint32_t>(walk);
            ImGui::Text("walker: %s, root motion %.2f m/s", walking ? "Walk" : "Idle", walkerSpeed);
            ImGui::Text("sparks: getAnimationNodeTransform at the first fox's sword tip");
            ImGui::End();
        });
#endif

    if (args.waitForLoads)
        engine.waitForLoads();

    double seconds = 0.0;
    double samplerMs = 0.0;
    uint64_t samplerCalls = 0;
    auto lastTime = std::chrono::steady_clock::now();
    for (uint32_t frame = 0; exampleRunning(engine, args); ++frame)
    {
        const auto now = std::chrono::steady_clock::now();
        const double previous = seconds;
        const double step = args.fixedStep || bench.on ? FIXED_STEP_SECONDS : std::chrono::duration<double>(now - lastTime).count();
        seconds += step;
        lastTime = now;
        engine.setAnimationTime(seconds);

        // The foxes move along their circle; their swords follow on the GPU.
        for (uint32_t i = 0; i < FOX_COUNT; ++i)
            engine.updateTransform(foxes[i], getRunnerTransform(i, seconds));

        // The third fox drops its sword from 4 s to 6 s of every 6, where it is, and takes it back.
        const double phase = std::fmod(seconds, 6.0);
        const double previousPhase = std::fmod(previous, 6.0);
        if (phase >= 4.0 && previousPhase < 4.0)
            engine.detachEntity(swords[2]);
        else if (phase < previousPhase)
        {
            engine.updateTransform(swords[2], swordLocal);
            engine.attachEntity(swords[2], foxes[2], hand);
        }

        // Sparks at the first sword's tip, from the CPU sampler: the node's world matrix times the sword's local one.
        if (seconds >= nextSparkTime)
        {
            nextSparkTime = seconds + SPARK_SECONDS;
            glm::dmat4 node(1.0);
            if (engine.getAnimationNodeTransform(foxes[0], hand, node))
            {
                const glm::dvec3 tip = glm::dvec3(node * swordLocal.toMatrix() * glm::dvec4(0.0, SWORD_LENGTH, 0.0, 1.0));
                engine.updateTransform(sparks[nextSpark], makeTransform(tip, 0.025f, 0.0f));
                nextSpark = (nextSpark + 1) % SPARK_COUNT;
            }
        }

        // The walker walks 3 s, then idles 1.5 s, cross-fading over 0.5 s, and turns slowly; its root's travel moves it.
        const double cycle = std::fmod(seconds, 4.5);
        const double previousCycle = std::fmod(previous, 4.5);
        if (cycle >= 3.0 && previousCycle < 3.0)
            engine.playAnimation(walker, {.clip = static_cast<uint32_t>(idle), .fadeTime = 0.5f});
        else if (cycle < previousCycle)
            engine.playAnimation(walker, {.clip = static_cast<uint32_t>(walk), .fadeTime = 0.5f});
        const glm::dvec3 motion = engine.takeRootMotion(walker).translation;
        rasm::Transform walkerTransform = engine.getTransform(walker);
        walkerTransform.position += motion;
        walkerTransform.rotation = glm::angleAxis(static_cast<float>(0.35 * step), glm::vec3(0.0f, 1.0f, 0.0f)) * walkerTransform.rotation;
        engine.updateTransform(walker, walkerTransform);
        walkerSpeed = step > 0.0 ? glm::length(motion) / step : 0.0;

        // The other walker's clip turns, so its root motion has both parts.
        const rasm::RootMotion round = engine.takeRootMotion(circling);
        rasm::Transform circlingTransform = engine.getTransform(circling);
        circlingTransform.position += round.translation;
        circlingTransform.rotation = glm::normalize(round.turn * circlingTransform.rotation);
        engine.updateTransform(circling, circlingTransform);

        // The CPU sampler's cost: one query per crowd fox.
        if (bench.on && frame >= bench.warmup && !crowd.empty())
        {
            const auto start = std::chrono::steady_clock::now();
            glm::dmat4 node(1.0);
            double sum = 0.0;
            for (const rasm::EntityHandle fox : crowd)
            {
                engine.getAnimationNodeTransform(fox, hand, node);
                sum += node[3][1];
            }
            samplerMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            samplerCalls += crowd.size();
            if (sum == -1.0)
                std::printf(" ");
        }

        // The camera runs beside the first fox, so its sword stays in the picture.
        if (closeup)
        {
            const rasm::Transform fox = getRunnerTransform(0, seconds);
            const glm::dvec3 target = fox.position + glm::dvec3(0.0, 0.4, 0.0);
            const glm::dvec3 eye = target + glm::dvec3(fox.rotation * glm::vec3(-2.2f, 0.5f, 0.4f));
            engine.setCameraTransform(camera, rasm::Transform{eye, glm::quatLookAt(glm::normalize(glm::vec3(target - eye)), glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(1.0f)});
        }
        graph.execute(camera);
        addBenchFrame(bench, engine.getFrameStats());
    }
    printBench(bench, config, engine.getRenderContext().hasMeshShaders());
    if (bench.on && samplerCalls > 0)
        std::printf("getAnimationNodeTransform  %.2f us per call (%zu foxes, %s)\n", 1000.0 * samplerMs / static_cast<double>(samplerCalls), crowd.size(),
                    crowdSwords ? "with swords" : "no swords");
    return exampleExit(args);
}
