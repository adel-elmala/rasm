#include "glm/glm.hpp"
#include "glm/gtc/quaternion.hpp"

#include "rasm/assetLoader.h"
#include "rasm/renderer.h"

#include "exampleArgs.h"
#include "webPage.h"

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#endif

#include <cmath>
#include <cstdint>

// A glTF model in a web page: a Renderer that draws into the page's canvas and an AssetLoader, no Engine and no SDL. The
// page fetches the model's files by URL while the program already draws, then the AssetLoader loads them from the
// in-memory file system as it loads files from a disk (webPage.h). Built for a desktop it runs like --headless and loads
// the same files from the repo's assets, so tools/web_test.py can compare the two.
//
// The model: "Ancient Egyptian Pottery" (https://sketchfab.com/3d-models/ancient-egyptian-pottery-690932f4d1c3450da7af05aa4d801273)
// by stef.bracke, CC-BY-4.0.

namespace
{
    constexpr uint32_t WIDTH = 1280;
    constexpr uint32_t HEIGHT = 720;
    constexpr const char *MODEL = "models/gltf/ancient_egyptian_pottery/scene.gltf"; // under the asset root

    rasm::Transform lookAt(glm::vec3 eye, glm::vec3 target)
    {
        return {eye, glm::quatLookAt(glm::normalize(target - eye), glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(1.0f)};
    }
}

int main(int argc, char **argv)
{
    ExampleArgs args = parseExampleArgs(argc, argv);
#if defined(__EMSCRIPTEN__)
    args.shaderPack = "/shaders.wgsl.rpak"; // page.html fetched it
    args.shaderPackOnly = true;
    static char canvas[] = "#canvas";
    const rasm::NativeWindow window = {.type = rasm::NativeWindowType::CANVAS, .window = canvas};
    const char *assetRoot = "/assets";
#else
    args.headless = true;
    const rasm::NativeWindow window;
    const char *assetRoot = RASM_EXAMPLE_ASSET_ROOT;
#endif

    rasm::RendererConfig config = {
        .appName = "example_40",
        .windowWidth = WIDTH,
        .windowHeight = HEIGHT,
        .nativeWindow = window,
        .enableValidation = true,
        .preferredBackend = rasm::Backend::VULKAN,
        .shaderDir = RASM_EXAMPLE_SHADER_DIR,
        .antiAliasing = rasm::AntiAliasing::MSAA_4X};
    applyExampleArgs(args, config);
    rasm::Renderer renderer(config);
    if (!renderer.running())
        return 1;
    rasm::AssetLoader loader(renderer, {.assetRoot = assetRoot});

    const rasm::SceneHandle scene = renderer.createScene();
    renderer.addLightToScene(scene, renderer.createLight(rasm::LightType::DIRECTIONAL, glm::vec3(1.0f, 0.92f, 0.82f), glm::vec3(0.0f), glm::normalize(glm::vec3(-0.5f, -0.8f, -1.0f)), 3.0f, 0.0f));
    renderer.addLightToScene(scene, renderer.createLight(rasm::LightType::DIRECTIONAL, glm::vec3(0.65f, 0.8f, 1.0f), glm::vec3(0.0f), glm::normalize(glm::vec3(0.8f, -0.2f, 0.4f)), 1.0f, 0.0f));
    const float aspect = static_cast<float>(WIDTH) / static_cast<float>(HEIGHT);
    const rasm::CameraHandle camera = renderer.createCamera({.type = rasm::CameraProjection::Type::PERSPECTIVE, .perspective = {.fovY = 45.0f, .aspect = aspect, .nearZ = 0.1f}}, rasm::Transform{});
    renderer.addCameraToScene(scene, camera);

    bool fetching = false;
#if defined(__EMSCRIPTEN__)
    const std::string file = loader.resolveAssetPath(MODEL);
    startFetch((std::string("assets/") + MODEL).c_str(), file.c_str());
    setPageStatus("Loading the model...");
    fetching = true;
    while (args.waitForLoads && getFetchState(file.c_str()) == 0)
        emscripten_sleep(10);
#endif

    rasm::MeshHandle model;
    for (uint32_t frame = 0; exampleRunning(renderer, args); ++frame)
    {
#if defined(__EMSCRIPTEN__)
        if (fetching && getFetchState(file.c_str()) != 0)
        {
            if (getFetchState(file.c_str()) < 0)
                return 1;
            fetching = false;
            setPageStatus("");
        }
#endif
        if (!fetching && !model.isValid())
        {
            model = loader.loadGLTF(MODEL);
            if (!model.isValid())
                return 1;
            renderer.addEntityToScene(scene, renderer.createEntity("model", model, {}, rasm::Transform{glm::vec3(0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(0.002f)}));
            if (args.waitForLoads)
                loader.waitForLoads();
        }
        // The camera circles the model, by frame and not by clock, so frame N is the same on every run.
        const float angle = 0.6f + 0.005f * static_cast<float>(frame);
        renderer.setCameraTransform(camera, lookAt(glm::vec3(4.0f * std::sin(angle), 2.0f, 4.0f * std::cos(angle)), glm::vec3(0.0f, 0.6f, 0.0f)));
        renderer.render(scene, camera);
    }
    return exampleExit(args);
}
