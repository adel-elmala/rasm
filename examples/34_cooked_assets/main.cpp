#include "glm/glm.hpp"
#include "glm/gtc/quaternion.hpp"

#include "rasm/rasm.h"

#include "exampleArgs.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>

// Cooked assets. This example's build cooks its models and textures once: rasm_cook_assets in examples/CMakeLists.txt
// runs rasm-cook, which writes each model as a .rmesh (its geometry in the GPU pool's layout with its LODs and meshlets
// built, its materials, its animation and its textures as BC7, BC5 and BC4 KTX2 files) and the lone texture as a .ktx2,
// into build/<preset>/examples/cooked with the manifest rasm-cook.json. The code loads the source paths as any example
// does: EngineConfig::cookedRoot maps each to its cooked file, and cookedOnly makes a path the package lacks fail, as in
// a shipped game that has no sources. So a load reads one file and inflates its textures, with no PNG or JPEG decode,
// no mip building and no meshoptimizer work.
//
// Its build cooks the shader packs too (rasm_cook_shaders), one per backend of the build: shaders.spirv.rpak, .dxil
// and .wgsl. EngineConfig::shaderPack names shaders.{target}.rpak, so the renderer reads every shader's code from
// the pack of the backend that runs and compiles none, even on a first start with an empty shader cache. A RASM built
// without Slang (-DRASM_SLANG=OFF) draws only from such a pack. Metal's shaders compile from source: its pack (--target msl) would
// be 300 MB.
//
// --source loads the sources instead (no cookedRoot), to compare the frames and the times; --no-pack compiles the shaders
// (or reads them from the disk cache). --measure prints the time the engine took to start and to its first frame, the
// time until every model is in, the frames it took and the longest of them, and the most decoded memory at once, then
// quits.

namespace
{
    constexpr double MIB = 1024.0 * 1024.0;

    rasm::Transform makeTransform(const glm::vec3 &position, float scale, float yaw = 0.0f)
    {
        return rasm::Transform{position, glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(scale)};
    }
}

int main(int argc, char **argv)
{
    ExampleArgs args = parseExampleArgs(argc, argv);
    const auto start = std::chrono::steady_clock::now();
    bool source = false;
    bool measure = false;
    bool noPack = false;
    for (int i = 1; i < argc; ++i)
    {
        source = source || std::strcmp(argv[i], "--source") == 0;
        measure = measure || std::strcmp(argv[i], "--measure") == 0;
        noPack = noPack || std::strcmp(argv[i], "--no-pack") == 0;
    }

    rasm::EngineConfig config = {
        .appName = "RASM Cooked Assets",
        .windowWidth = 1280,
        .windowHeight = 720,
        .enableValidation = true,
        .assetRoot = RASM_EXAMPLE_ASSET_ROOT,
        .shaderDir = RASM_EXAMPLE_SHADER_DIR,
        .cookedRoot = source ? "" : RASM_EXAMPLE_COOKED_DIR,
        .cookedOnly = !source,
        .showStats = true,
        .ui = true};
#if defined(RASM_EXAMPLE_SHADER_PACK)
#if defined(__APPLE__)
    const bool metal = args.backend == rasm::Backend::METAL || args.backend == rasm::Backend::DEFAULT;
#else
    const bool metal = false;
#endif
    if (!noPack && !metal) // the build cooks none for Metal: it would take 300 MB
        config.shaderPack = RASM_EXAMPLE_SHADER_PACK;
#endif

    applyExampleArgs(args, config);
    rasm::Engine engine(config);
    if (!engine.running())
        return 1;
    const double startMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    double firstFrameMs = 0.0;

    rasm::SceneHandle scene = engine.createScene();
    // The environment is not cooked: it loads first, so the times below are the models' alone.
    const rasm::EnvironmentHandle sunset = engine.loadEnvironment("environments/venice_sunset_2k.hdr");
    if (!sunset.isValid())
        return 1;
    engine.setSceneEnvironment(scene, rasm::SceneEnvironment{.environment = sunset, .intensity = 1.0f, .rotation = 1.15f});
    engine.waitForLoads();

    const auto loadStart = std::chrono::steady_clock::now();
    const rasm::MeshHandle damagedHelmet = engine.loadGLTF("models/gltf/DamagedHelmet/DamagedHelmet.gltf");
    const rasm::MeshHandle flightHelmet = engine.loadGLTF("models/gltf/FlightHelmet/FlightHelmet.gltf");
    const rasm::MeshHandle fox = engine.loadGLTF("models/gltf/Fox/Fox.glb");
    const rasm::MeshHandle morphCube = engine.loadGLTF("models/gltf/AnimatedMorphCube/AnimatedMorphCube.glb");
    const rasm::MeshHandle duck = engine.loadMesh("models/obj/rubber_duck/rubber_duck.obj");
    const rasm::TextureHandle duckColor = engine.loadTexture("models/obj/rubber_duck/rubber_duck.jpg", rasm::Format::R8G8B8A8_SRGB);
    const rasm::MeshHandle meshes[] = {damagedHelmet, flightHelmet, fox, morphCube, duck};
    for (rasm::MeshHandle mesh : meshes)
    {
        if (!mesh.isValid())
            return 1;
    }
    if (!duckColor.isValid())
        return 1;

    const rasm::EntityHandle foxEntity = engine.createEntity("fox", fox, {}, makeTransform(glm::vec3(1.45f, 0.0f, 0.0f), 0.009f, -0.9f));
    const rasm::EntityHandle cubeEntity = engine.createEntity("morph cube", morphCube, {}, makeTransform(glm::vec3(0.75f, 0.1f, 0.8f), 0.1f, 0.6f));
    engine.addEntityToScene(scene, engine.createEntity("damaged helmet", damagedHelmet, {}, makeTransform(glm::vec3(0.45f, 0.5f, -0.1f), 0.4f)));
    engine.addEntityToScene(scene, engine.createEntity("flight helmet", flightHelmet, {}, makeTransform(glm::vec3(-0.55f, 0.0f, 0.0f), 1.4f, 0.4f)));
    engine.addEntityToScene(scene, foxEntity);
    engine.addEntityToScene(scene, cubeEntity);
    const rasm::MaterialHandle duckMaterial = engine.createMaterial(rasm::MaterialType::PBR, {duckColor});
    engine.addEntityToScene(scene, engine.createEntity("duck", duck, duckMaterial, makeTransform(glm::vec3(0.0f, -0.03f, 0.8f), 0.2f, 0.3f)));

    rasm::CameraHandle camera = engine.createCamera(rasm::CameraProjection{.type = rasm::CameraProjection::Type::PERSPECTIVE,
                                                                           .perspective{.fovY = 40.0f,
                                                                                        .aspect = static_cast<float>(config.windowWidth) / static_cast<float>(config.windowHeight),
                                                                                        .nearZ = 0.05f}},
                                                    rasm::Transform{glm::vec3(0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f)});
    const glm::vec3 eye(-0.15f, 1.0f, 3.4f);
    const glm::vec3 center(-0.15f, 0.4f, 0.2f);
    engine.setCameraTransform(camera, rasm::Transform{eye, glm::quatLookAt(glm::normalize(center - eye), glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(1.0f)});
    engine.setCameraController(camera, rasm::CameraController{
                                           .type = rasm::CameraController::Type::TRACK_BALL,
                                           .trackBall = {.radius = glm::length(eye - center), .center = center, .orbitSensitivity = 1.0f},
                                           .easingSpeed = 6.0f});
    engine.addCameraToScene(scene, camera);
    const rasm::LightHandle sun = engine.createLight(rasm::LightType::DIRECTIONAL, glm::vec3(1.0f, 0.85f, 0.7f), glm::vec3(0.0f), glm::normalize(glm::vec3(0.4f, -0.6f, -0.7f)), 2.0f, 0.0f);
    engine.addLightToScene(scene, sun);
    if (!camera.isValid() || !sun.isValid())
        return 1;

    if (args.waitForLoads)
        engine.waitForLoads();

    double loadMs = 0.0;
    double longestFrameMs = 0.0;
    uint32_t loadFrames = 0;
    bool loaded = false;
    double seconds = 0.0;
    auto lastTime = std::chrono::steady_clock::now();
    while (exampleRunning(engine, args))
    {
        const auto frameStart = std::chrono::steady_clock::now();
        seconds += args.fixedStep ? 1.0 / 60.0 : std::chrono::duration<double>(frameStart - lastTime).count();
        lastTime = frameStart;
        engine.setAnimationTime(seconds);
        engine.render(scene, camera);
        const auto frameEnd = std::chrono::steady_clock::now();
        if (firstFrameMs == 0.0)
            firstFrameMs = std::chrono::duration<double, std::milli>(frameEnd - start).count();
        if (loaded)
            continue;
        longestFrameMs = std::max(longestFrameMs, std::chrono::duration<double, std::milli>(frameEnd - frameStart).count());
        ++loadFrames;
        bool all = engine.isLoaded(duckColor);
        for (rasm::MeshHandle mesh : meshes)
            all = all && engine.isLoaded(mesh);
        if (!all)
        {
            // A model that fails never becomes loaded; the engine logs why.
            if (frameEnd - loadStart > std::chrono::seconds(60))
            {
                std::printf("The models did not load.\n");
                return 1;
            }
            continue;
        }
        loaded = true;
        loadMs = std::chrono::duration<double, std::milli>(frameEnd - loadStart).count();
        // The clips are known once the meshes are in.
        const int32_t run = engine.findAnimation(fox, "Run");
        if (run >= 0)
            engine.playAnimation(foxEntity, rasm::AnimationPlay{.clip = static_cast<uint32_t>(run), .startTime = seconds});
        engine.playAnimation(cubeEntity, rasm::AnimationPlay{.clip = 0, .startTime = seconds});
        const rasm::LoadStats loads = engine.getLoadStats();
        std::printf("%s: started in %.0f ms, first frame at %.0f ms (shaders from %s); loaded in %.0f ms over %u frames, longest frame %.1f ms; %u load workers, at most "
                    "%.1f MiB decoded at once\n",
                    source ? "sources" : "cooked", startMs, firstFrameMs, config.shaderPack.empty() ? "the cache or the compiler" : "the pack", loadMs, loadFrames,
                    longestFrameMs, loads.workers, static_cast<double>(loads.peakDecodedBytes) / MIB);
        std::fflush(stdout);
        if (measure)
            break;
    }

    return exampleExit(args);
}
