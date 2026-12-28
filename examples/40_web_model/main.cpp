#include "glm/glm.hpp"
#include "glm/gtc/quaternion.hpp"

#include "rasm/rasm.h"

#include "exampleArgs.h"
#include "webPage.h"

#include <cmath>
#include <cstdint>

// A glTF model in a web page, or in a window: the same program. In a page the Engine draws into the page's canvas, and
// the model's files are fetched by URL while the program already draws; then they load from the in-memory file system as
// they would from a disk (webPage.h). tools/web_test.py compares the page's frame with the native program's.
// - The camera circles the model until you drag (pan; right button: orbit) or turn the wheel (zoom).
//
// The model: "Ancient Egyptian Pottery" (https://sketchfab.com/3d-models/ancient-egyptian-pottery-690932f4d1c3450da7af05aa4d801273)
// by stef.bracke, CC-BY-4.0.

namespace
{
    constexpr uint32_t WIDTH = 1280;
    constexpr uint32_t HEIGHT = 720;
    constexpr const char *MODEL = "models/gltf/ancient_egyptian_pottery/scene.gltf"; // under the asset root
    constexpr glm::vec3 CENTER = glm::vec3(0.0f, 0.6f, 0.0f);

    rasm::Transform lookAt(glm::vec3 eye, glm::vec3 target)
    {
        return {eye, glm::quatLookAt(glm::normalize(target - eye), glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(1.0f)};
    }
}

int main(int argc, char **argv)
{
    ExampleArgs args = parseExampleArgs(argc, argv);
    rasm::EngineConfig config = {
        .appName = "RASM: a model",
        .windowWidth = WIDTH,
        .windowHeight = HEIGHT,
        .enableValidation = true,
        .preferredBackend = rasm::Backend::VULKAN,
        .assetRoot = RASM_EXAMPLE_ASSET_ROOT,
        .shaderDir = RASM_EXAMPLE_SHADER_DIR,
        .antiAliasing = pageAntiAliasing(rasm::AntiAliasing::MSAA_4X)};
    applyExampleArgs(args, config);
    rasm::Engine engine(config);
    if (!engine.running())
        return 1;

    const rasm::SceneHandle scene = engine.createScene();
    engine.addLightToScene(scene, engine.createLight(rasm::LightType::DIRECTIONAL, glm::vec3(1.0f, 0.92f, 0.82f), glm::vec3(0.0f), glm::normalize(glm::vec3(-0.5f, -0.8f, -1.0f)), 3.0f, 0.0f));
    engine.addLightToScene(scene, engine.createLight(rasm::LightType::DIRECTIONAL, glm::vec3(0.65f, 0.8f, 1.0f), glm::vec3(0.0f), glm::normalize(glm::vec3(0.8f, -0.2f, 0.4f)), 1.0f, 0.0f));
    const float aspect = static_cast<float>(WIDTH) / static_cast<float>(HEIGHT);
    const rasm::CameraHandle camera = engine.createCamera({.type = rasm::CameraProjection::Type::PERSPECTIVE, .perspective = {.fovY = 45.0f, .aspect = aspect, .nearZ = 0.1f}}, rasm::Transform{});
    engine.setCameraController(camera, rasm::CameraController{.type = rasm::CameraController::Type::NONE});
    engine.addCameraToScene(scene, camera);

    args.pageHint = "Loading the model...";
    if (args.waitForLoads)
        waitForAsset(MODEL);
    rasm::MeshHandle model;
    bool taken = false;
    for (uint32_t frame = 0; exampleRunning(engine, args); ++frame)
    {
        if (!model.isValid() && assetReady(MODEL))
        {
            model = engine.loadGLTF(MODEL);
            if (!model.isValid())
                return 1;
            engine.addEntityToScene(scene, engine.createEntity("model", model, {}, rasm::Transform{glm::vec3(0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(0.002f)}));
            if (args.waitForLoads)
                engine.waitForLoads();
            args.pageHint = "Drag to move, right-drag or two fingers to turn, wheel to zoom.";
            setPageStatus(args.pageHint);
        }
        engine.pollEvents();
        // The camera circles the model, by frame and not by clock, so frame N is the same on every run.
        if (!taken)
        {
            const float angle = 0.6f + 0.005f * static_cast<float>(frame);
            const rasm::Transform pose = lookAt(glm::vec3(4.0f * std::sin(angle), 2.0f, 4.0f * std::cos(angle)), CENTER);
            engine.setCameraTransform(camera, pose);
            taken = cameraTaken(engine);
            if (taken)
                engine.setCameraController(camera, rasm::CameraController{.type = rasm::CameraController::Type::TRACK_BALL,
                                                                          .trackBall = {.radius = static_cast<float>(glm::length(pose.position - glm::dvec3(CENTER))), .center = glm::dvec3(CENTER), .orbitSensitivity = 1.0f}});
        }
        engine.render(scene, camera);
    }
    return exampleExit(args);
}
