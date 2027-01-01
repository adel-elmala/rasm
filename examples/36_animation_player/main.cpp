// Example 36: the animation player. Six foxes show what an entity's tracks and layers do:
//
//   cross-fade   Survey, Walk, Run in turn, each fading into the next over 0.4 s
//   blend        Walk and Run side by side (crossFade = false), their weights following a speed that goes up and down;
//                their speeds make both cycles last as long, so the feet stay in step
//   masked       Walk on layer 0, Survey on layer 1 masked at the neck: the head looks around while the body walks
//   additive     Run on layer 0, Survey added on layer 1 at weight 0.7: the run leans with the survey's change
//   one-shot     Walk, and every 3 s a Survey that plays ONCE on layer 1 and fades in and out over 0.3 s
//   ping-pong    Run forwards and back (AnimationLoop::PING_PONG) at 0.6 times its speed
//
// Walk and Run have two footstep events per cycle (setAnimationEvents). After each setAnimationTime the example reads
// the events the clock passed (getAnimationEvents) and drops a marker under the fox whose track's weight is above 0.5;
// the markers fade in a second. The UI lists each fox's layers (getAnimationState).
//
// The clock is the application's: with --fixed-step each frame advances 1/60 s, so a frame looks the same every run.
//
// Options:
//   --aa taa             the scene target gets a motion color and the frames blend (addTaaPass)
//   --msaa N             N samples per pixel (2, 4 or 8)
//   --crowd N            N more foxes in a grid, cross-fading between Walk and Run every 2 s over 1 s
//   --crowd-layers       the crowd also plays a masked Survey on layer 1 and an additive Survey on layer 2 (4 tracks)
//   --debug-view <name>  a debug view (culling shows each fox's posed bounds)
//   --bench              the GPU time per pass and the time of setAnimationTime (exampleBench.h), at 1920 x 1080
#include "glm/glm.hpp"
#include "glm/gtc/quaternion.hpp"

#include "rasm/rasm.h"

#include "exampleArgs.h"
#include "exampleBench.h"

#if defined(RASM_IMGUI)
#include "imgui.h"
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

namespace
{
    constexpr double FIXED_STEP_SECONDS = 1.0 / 60.0;
    constexpr float FOX_SCALE = 0.012f;
    constexpr uint32_t FOX_COUNT = 6;
    constexpr uint32_t MARKER_COUNT = 48;
    constexpr float MARKER_SECONDS = 1.0f;
    constexpr uint32_t LEFT_STEP = 1;
    constexpr uint32_t RIGHT_STEP = 2;
    const glm::vec3 SUN_DIRECTION = glm::vec3(-0.4f, -1.0f, -0.6f);
    const char *const FOX_NAMES[FOX_COUNT] = {"cross-fade", "blend", "masked", "additive", "one-shot", "ping-pong"};

    struct Clips
    {
        uint32_t survey = 0;
        uint32_t walk = 0;
        uint32_t run = 0;
        float surveyLength = 0.0f;
        float walkLength = 0.0f;
        float runLength = 0.0f;
    };

    struct Marker
    {
        rasm::EntityHandle entity;
        glm::dvec3 position = glm::dvec3(0.0);
        double born = -1e9;
    };

    rasm::MeshHandle createCube(rasm::Engine &engine)
    {
        const glm::vec3 normals[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
        const glm::vec2 uvs[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
        std::vector<rasm::Vertex> vertices;
        std::vector<uint32_t> indices;
        for (const auto &n : normals)
        {
            const glm::vec3 u = std::abs(n.y) > 0.5f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0);
            const glm::vec3 v = glm::cross(n, u);
            const glm::vec3 corners[4] = {n - u - v, n + u - v, n + u + v, n - u + v};
            const auto first = static_cast<uint32_t>(vertices.size());
            for (int i = 0; i < 4; ++i)
                vertices.push_back({.pos = corners[i] * 0.5f, .normal = n, .uv = {uvs[i], uvs[i], uvs[i]}, .tangent = glm::vec4(0.0f)});
            for (uint32_t index : {0u, 1u, 2u, 0u, 2u, 3u})
                indices.push_back(first + index);
        }
        return engine.createMesh(std::move(vertices), std::move(indices));
    }

    rasm::MaterialHandle createColorMaterial(rasm::Engine &engine, const glm::vec3 &color, float roughness, float emissive)
    {
        auto material = engine.createMaterial(rasm::MaterialType::PBR);
        auto values = engine.getMaterial(material);
        for (uint32_t i = 0; i < 3; ++i)
        {
            values.params[static_cast<uint32_t>(rasm::PbrParam::ALBEDO) + i] = color[i];
            values.params[static_cast<uint32_t>(rasm::PbrParam::EMISSIVE_FACTOR) + i] = color[i] * emissive;
        }
        values.params[static_cast<uint32_t>(rasm::PbrParam::ROUGHNESS)] = roughness;
        engine.updateMaterial(material, values);
        return material;
    }

    rasm::Transform makeTransform(const glm::dvec3 &position, float scale, float yaw)
    {
        return rasm::Transform{position, glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(scale)};
    }

    rasm::DebugView parseDebugView(const char *name)
    {
        const char *names[] = {"none", "normals", "uvs", "overdraw", "lods", "culling", "light-count", "meshlets"};
        for (uint32_t i = 0; i < std::size(names); ++i)
        {
            if (std::strcmp(name, names[i]) == 0)
                return static_cast<rasm::DebugView>(i);
        }
        std::printf("Unknown debug view '%s'.\n", name);
        return rasm::DebugView::NONE;
    }

    // The fox's six shows, set up once; the script below changes them over time.
    void startFox(rasm::Engine &engine, rasm::EntityHandle fox, uint32_t index, const Clips &clips, int32_t neck)
    {
        switch (index)
        {
        case 0:
            engine.playAnimation(fox, {.clip = clips.survey});
            break;
        case 1:
            // Both cycles last the walk's length, so the feet of the two clips stay in step.
            engine.playAnimation(fox, {.clip = clips.walk, .speed = 1.0f, .weight = 1.0f, .crossFade = false});
            engine.playAnimation(fox, {.clip = clips.run, .speed = clips.runLength / clips.walkLength, .weight = 0.0f, .crossFade = false});
            break;
        case 2:
            engine.playAnimation(fox, {.clip = clips.walk});
            engine.setAnimationLayer(fox, 1, {.maskNode = neck});
            engine.playAnimation(fox, {.clip = clips.survey, .layer = 1});
            break;
        case 3:
            engine.playAnimation(fox, {.clip = clips.run});
            engine.setAnimationLayer(fox, 1, {.weight = 0.7f, .blend = rasm::AnimationBlend::ADDITIVE});
            engine.playAnimation(fox, {.clip = clips.survey, .speed = 0.8f, .layer = 1});
            break;
        case 4:
            engine.playAnimation(fox, {.clip = clips.walk});
            break;
        default:
            engine.playAnimation(fox, {.clip = clips.run, .speed = 0.6f, .loop = rasm::AnimationLoop::PING_PONG});
            break;
        }
    }

    // What changes with time: the cross-fades, the blend's weights, the one-shots.
    void scriptFoxes(rasm::Engine &engine, const rasm::EntityHandle *foxes, const Clips &clips, double previous, double now)
    {
        const uint32_t order[3] = {clips.survey, clips.walk, clips.run};
        const auto stepOf = [](double seconds, double period)
        { return static_cast<int64_t>(std::floor(seconds / period)); };
        if (stepOf(now, 2.0) != stepOf(previous, 2.0))
            engine.playAnimation(foxes[0], {.clip = order[static_cast<uint64_t>(stepOf(now, 2.0)) % 3], .fadeTime = 0.4f});

        const float speed = 0.5f + 0.5f * static_cast<float>(std::sin(now * 0.8));
        engine.setAnimationWeight(foxes[1], 0, clips.walk, 1.0f - speed, 0.0f);
        engine.setAnimationWeight(foxes[1], 0, clips.run, speed, 0.0f);

        if (stepOf(now - 0.5, 3.0) != stepOf(previous - 0.5, 3.0))
            engine.playAnimation(foxes[4], {.clip = clips.survey, .startTime = now, .clipTime = 0.6f, .loop = rasm::AnimationLoop::ONCE, .layer = 1, .fadeTime = 0.3f});
    }

    void addCrowd(rasm::Engine &engine, rasm::SceneHandle scene, rasm::MeshHandle mesh, const Clips &clips, uint32_t count, bool layers, int32_t neck,
                  std::vector<rasm::EntityHandle> &crowd)
    {
        const auto side = static_cast<uint32_t>(std::ceil(std::sqrt(static_cast<double>(count))));
        for (uint32_t i = 0; i < count; ++i)
        {
            const glm::dvec3 position((static_cast<double>(i % side) - 0.5 * static_cast<double>(side - 1)) * 1.6, 0.0, -4.5 - static_cast<double>(i / side) * 1.6);
            const rasm::EntityHandle fox = engine.createEntity("crowd " + std::to_string(i), mesh, {}, makeTransform(position, FOX_SCALE, 0.0f));
            engine.addEntityToScene(scene, fox);
            engine.playAnimation(fox, {.clip = i % 2 == 0 ? clips.walk : clips.run, .clipTime = 0.37f * static_cast<float>(i)});
            if (layers)
            {
                engine.setAnimationLayer(fox, 1, {.maskNode = neck});
                engine.playAnimation(fox, {.clip = clips.survey, .clipTime = 0.21f * static_cast<float>(i), .layer = 1});
                engine.setAnimationLayer(fox, 2, {.weight = 0.5f, .blend = rasm::AnimationBlend::ADDITIVE});
                engine.playAnimation(fox, {.clip = clips.survey, .clipTime = 0.13f * static_cast<float>(i), .layer = 2});
            }
            crowd.push_back(fox);
        }
    }

    // Each crowd fox fades to the other clip every 2 s, at its own offset: about half of them blend two tracks at once.
    void scriptCrowd(rasm::Engine &engine, const std::vector<rasm::EntityHandle> &crowd, const Clips &clips, double previous, double now)
    {
        for (size_t i = 0; i < crowd.size(); ++i)
        {
            const double offset = 0.013 * static_cast<double>(i % 151);
            const auto before = static_cast<int64_t>(std::floor((previous + offset) / 2.0));
            const auto after = static_cast<int64_t>(std::floor((now + offset) / 2.0));
            if (before != after)
                engine.playAnimation(crowd[i], {.clip = (after + static_cast<int64_t>(i)) % 2 == 0 ? clips.walk : clips.run, .fadeTime = 1.0f});
        }
    }
}

int main(int argc, char **argv)
{
    ExampleArgs args = parseExampleArgs(argc, argv);
    bool taa = false;
    uint32_t samples = 1;
    uint32_t crowdCount = 0;
    bool crowdLayers = false;
    const char *debugView = nullptr;
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--aa") == 0 && i + 1 < argc)
            taa = std::strcmp(argv[++i], "taa") == 0;
        else if (std::strcmp(argv[i], "--msaa") == 0 && i + 1 < argc)
            samples = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        else if (std::strcmp(argv[i], "--crowd") == 0 && i + 1 < argc)
            crowdCount = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        else if (std::strcmp(argv[i], "--crowd-layers") == 0)
            crowdLayers = true;
        else if (std::strcmp(argv[i], "--debug-view") == 0 && i + 1 < argc)
            debugView = argv[++i];
    }

    rasm::EngineConfig config = {.appName = "example_36",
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
    if (debugView)
        engine.setDebugView(parseDebugView(debugView));

    const rasm::SceneHandle scene = engine.createScene();
    const rasm::MeshHandle foxMesh = engine.loadGLTF("models/gltf/Fox/Fox.glb");
    const rasm::MeshHandle cubeMesh = createCube(engine);
    if (!foxMesh.isValid() || !cubeMesh.isValid())
        return 1;
    // The clips' and nodes' names are known once the mesh is in.
    engine.waitForLoads();
    const int32_t survey = engine.findAnimation(foxMesh, "Survey");
    const int32_t walk = engine.findAnimation(foxMesh, "Walk");
    const int32_t run = engine.findAnimation(foxMesh, "Run");
    const int32_t neck = engine.findAnimationNode(foxMesh, "b_Neck_04");
    if (!engine.isLoaded(foxMesh) || survey < 0 || walk < 0 || run < 0 || neck < 0)
        return 1;
    const std::vector<rasm::AnimationClip> clipList = engine.getAnimations(foxMesh);
    const Clips clips{.survey = static_cast<uint32_t>(survey),
                      .walk = static_cast<uint32_t>(walk),
                      .run = static_cast<uint32_t>(run),
                      .surveyLength = clipList[static_cast<size_t>(survey)].duration,
                      .walkLength = clipList[static_cast<size_t>(walk)].duration,
                      .runLength = clipList[static_cast<size_t>(run)].duration};
    const rasm::AnimationEvent walkSteps[] = {{.time = 0.0f, .id = LEFT_STEP}, {.time = 0.5f * clips.walkLength, .id = RIGHT_STEP}};
    const rasm::AnimationEvent runSteps[] = {{.time = 0.0f, .id = LEFT_STEP}, {.time = 0.5f * clips.runLength, .id = RIGHT_STEP}};
    engine.setAnimationEvents(foxMesh, clips.walk, walkSteps, 2);
    engine.setAnimationEvents(foxMesh, clips.run, runSteps, 2);

    const rasm::EntityHandle ground = engine.createEntity("ground", cubeMesh, createColorMaterial(engine, glm::vec3(0.55f), 0.8f, 0.0f),
                                                          rasm::Transform{glm::dvec3(0.0, -0.05, -4.0), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(40.0f, 0.1f, 40.0f)});
    engine.addEntityToScene(scene, ground);
    rasm::EntityHandle foxes[FOX_COUNT];
    for (uint32_t i = 0; i < FOX_COUNT; ++i)
    {
        const glm::dvec3 position(-2.4 + 2.4 * static_cast<double>(i % 3), 0.0, i < 3 ? 1.3 : -1.3);
        foxes[i] = engine.createEntity(std::string("fox ") + FOX_NAMES[i], foxMesh, {}, makeTransform(position, FOX_SCALE, 1.15f));
        engine.addEntityToScene(scene, foxes[i]);
        startFox(engine, foxes[i], i, clips, neck);
    }
    std::vector<rasm::EntityHandle> crowd;
    addCrowd(engine, scene, foxMesh, clips, crowdCount, crowdLayers, neck, crowd);

    // Footstep markers, reused oldest first: no entity is made while the example runs.
    const rasm::MaterialHandle markerMaterial = createColorMaterial(engine, glm::vec3(1.0f, 0.55f, 0.15f), 0.5f, 2.0f);
    std::array<Marker, MARKER_COUNT> markers;
    for (Marker &marker : markers)
    {
        marker.entity = engine.createEntity("step", cubeMesh, markerMaterial, makeTransform(glm::dvec3(0.0, -5.0, 0.0), 0.01f, 0.0f));
        engine.addEntityToScene(scene, marker.entity);
    }
    uint32_t nextMarker = 0;
    uint64_t stepCount = 0;

    const rasm::CameraHandle camera = engine.createCamera(
        rasm::CameraProjection{.type = rasm::CameraProjection::Type::PERSPECTIVE,
                               .perspective{.fovY = 40.0f, .aspect = static_cast<float>(config.windowWidth) / static_cast<float>(config.windowHeight), .nearZ = 0.1f}},
        rasm::Transform{glm::dvec3(0.0, 3.4, 8.6), glm::quatLookAt(glm::normalize(glm::vec3(0.0f, -3.1f, -8.6f)), glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(1.0f)});
    const glm::vec3 orbitCenter(0.0f, 0.3f, 0.0f);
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

#if defined(RASM_IMGUI)
    const char *clipNames[3] = {"Survey", "Walk", "Run"};
    const uint32_t clipIndices[3] = {clips.survey, clips.walk, clips.run};
    engine.setUiCallback(
        [&]()
        {
            const float scale = ImGui::GetStyle().FontScaleDpi;
            ImGui::SetNextWindowPos(ImVec2(10.0f * scale, static_cast<float>(engine.getMainWindow().height) - 10.0f * scale), ImGuiCond_Always, ImVec2(0.0f, 1.0f));
            ImGui::Begin("Animation player", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
            for (uint32_t i = 0; i < FOX_COUNT; ++i)
            {
                ImGui::Text("%-10s", FOX_NAMES[i]);
                for (uint32_t layer = 0; layer < 2; ++layer)
                {
                    rasm::AnimationState state;
                    if (!engine.getAnimationState(foxes[i], layer, state))
                        continue;
                    const char *name = "?";
                    for (uint32_t c = 0; c < 3; ++c)
                        name = state.clip == clipIndices[c] ? clipNames[c] : name;
                    ImGui::SameLine();
                    ImGui::Text(" | %u: %-6s %4.2f s w %.2f (%u)", layer, name, static_cast<double>(state.clipTime), static_cast<double>(state.weight), state.trackCount);
                }
            }
            ImGui::Text("footsteps: %llu", static_cast<unsigned long long>(stepCount));
            ImGui::End();
        });
#endif

    if (args.waitForLoads)
        engine.waitForLoads();

    double seconds = 0.0;
    double sweepMs = 0.0;
    uint32_t sweepFrames = 0;
    auto lastTime = std::chrono::steady_clock::now();
    for (uint32_t frame = 0; exampleRunning(engine, args); ++frame)
    {
        const auto now = std::chrono::steady_clock::now();
        const double previous = seconds;
        seconds += args.fixedStep || bench.on ? FIXED_STEP_SECONDS : std::chrono::duration<double>(now - lastTime).count();
        lastTime = now;

        const auto sweepStart = std::chrono::steady_clock::now();
        engine.setAnimationTime(seconds);
        if (bench.on && frame >= bench.warmup)
        {
            sweepMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - sweepStart).count();
            ++sweepFrames;
        }

        // Footsteps: a marker under the fox, from the track that shows most.
        uint32_t hitCount = 0;
        const rasm::AnimationEventHit *hits = engine.getAnimationEvents(hitCount);
        for (uint32_t h = 0; h < hitCount; ++h)
        {
            if (hits[h].weight <= 0.5f || hits[h].layer != 0)
                continue;
            ++stepCount;
            Marker &marker = markers[nextMarker];
            nextMarker = (nextMarker + 1) % MARKER_COUNT;
            const rasm::Transform foxTransform = engine.getTransform(hits[h].entity);
            const glm::vec3 side = foxTransform.rotation * glm::vec3(hits[h].id == LEFT_STEP ? 0.18f : -0.18f, 0.0f, 0.0f);
            marker.position = foxTransform.position + glm::dvec3(side) + glm::dvec3(0.0, 0.005, 0.0);
            marker.born = hits[h].clock;
        }
        // A marker shrinks while it lives, then goes under the ground.
        for (Marker &marker : markers)
        {
            const double age = seconds - marker.born;
            if (age > MARKER_SECONDS + 0.1)
                continue;
            const bool alive = age < MARKER_SECONDS;
            const float size = alive ? 0.14f * (1.0f - static_cast<float>(age) / MARKER_SECONDS) + 0.01f : 0.01f;
            engine.updateTransform(marker.entity, rasm::Transform{alive ? marker.position : glm::dvec3(0.0, -5.0, 0.0), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(size, 0.01f, size)});
        }

        scriptFoxes(engine, foxes, clips, previous, seconds);
        scriptCrowd(engine, crowd, clips, previous, seconds);
        graph.execute(camera);
        addBenchFrame(bench, engine.getFrameStats());
    }
    printBench(bench, config, engine.getRenderContext().hasMeshShaders());
    if (bench.on && sweepFrames > 0)
        std::printf("setAnimationTime    %.4f ms (%zu foxes with footstep events)\n", sweepMs / sweepFrames, crowd.size() + FOX_COUNT);
    return exampleExit(args);
}
