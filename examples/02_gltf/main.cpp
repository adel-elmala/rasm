#include "glm/glm.hpp"
#include "glm/gtc/quaternion.hpp"

#include "rasm/rasm.h"

#include "exampleArgs.h"

#include <cstring>

// --aa msaa2|msaa4|msaa8 draws the scene with several samples per pixel (EngineConfig::antiAliasing): the palm leaves
// are cut-outs (glTF MASK), whose edges alpha-to-coverage smooths then. --aa taa blends jittered frames instead, which
// the turning models show with their motion.
int main(int argc, char **argv)
{
    ExampleArgs args = parseExampleArgs(argc, argv);
    // Create engine instance
    rasm::EngineConfig config = {
        .appName = "example_2",
        .windowWidth = 720,
        .windowHeight = 480,
        .enableValidation = true,
        .preferredBackend = rasm::Backend::VULKAN,
        .assetRoot = RASM_EXAMPLE_ASSET_ROOT,
        .shaderDir = RASM_EXAMPLE_SHADER_DIR,
        .ui = true};

    for (int i = 1; i + 1 < argc; ++i)
    {
        if (std::strcmp(argv[i], "--aa") != 0)
            continue;
        if (std::strcmp(argv[i + 1], "msaa2") == 0)
            config.antiAliasing = rasm::AntiAliasing::MSAA_2X;
        if (std::strcmp(argv[i + 1], "msaa4") == 0)
            config.antiAliasing = rasm::AntiAliasing::MSAA_4X;
        if (std::strcmp(argv[i + 1], "msaa8") == 0)
            config.antiAliasing = rasm::AntiAliasing::MSAA_8X;
        if (std::strcmp(argv[i + 1], "taa") == 0)
            config.antiAliasing = rasm::AntiAliasing::TAA;
    }

    applyExampleArgs(args, config);
    rasm::Engine engine(config);
    if (!engine.running())
        return 1;

    // Create a scene
    rasm::SceneHandle scene = engine.createScene();

    // Load resources
    rasm::MeshHandle potteryGLTF = engine.loadGLTF("models/gltf/ancient_egyptian_pottery/scene.gltf");
#if defined(RASM_EXAMPLE_PORTABLE)
    const char *characterFile = "models/gltf/CesiumMan/CesiumMan.glb"; // a package holds only models whose license is known
#else
    const char *characterFile = "models/gltf/cartoon-character/source/model.glb";
#endif
    rasm::MeshHandle characterGLTF = engine.loadGLTF(characterFile);
    rasm::MeshHandle roomGLTF = engine.loadGLTF("models/gltf/coffee-room/scene.gltf");

    if (!potteryGLTF.isValid() || !characterGLTF.isValid() || !roomGLTF.isValid())
    {
        return 1;
    }

    // Create entities in the scene
    rasm::EntityHandle pottery = engine.createEntity("pottery", potteryGLTF, {}, rasm::Transform{
                                                                                     glm::vec3(0.0f, 0.0f, -10.0f),     // position
                                                                                     glm::quat(1.0f, 0.0f, 0.0f, 0.0f), // rotation
                                                                                     glm::vec3(0.002f)                  // scale
                                                                                 });

    rasm::EntityHandle character = engine.createEntity("character", characterGLTF, {}, rasm::Transform{
                                                                                           glm::vec3(3.0f, 0.0f, -10.0f),                                           // position
                                                                                           glm::angleAxis(glm::radians(90.0f * 3.0f), glm::vec3(0.0f, 1.0f, 0.0f)), // rotation
                                                                                           glm::vec3(2.0f)                                                          // scale
                                                                                       });

    rasm::EntityHandle room = engine.createEntity("room", roomGLTF, {}, rasm::Transform{
                                                                            glm::vec3(-5.0f, 0.0f, -10.0f),    // position
                                                                            glm::quat(1.0f, 0.0f, 0.0f, 0.0f), // rotation
                                                                            glm::vec3(2.0f)                    // scale
                                                                        });

    // Create a camera
    rasm::CameraHandle camera = engine.createCamera(rasm::CameraProjection{.type = rasm::CameraProjection::Type::PERSPECTIVE,
                                                                           .perspective{.fovY = 45.0f,
                                                                                        .aspect = static_cast<float>(config.windowWidth) / static_cast<float>(config.windowHeight),
                                                                                        .nearZ = 0.1f}},
                                                    rasm::Transform{
                                                        glm::vec3(0.0f, 0.0f, 4.0f),       // position
                                                        glm::quat(1.0f, 0.0f, 0.0f, 0.0f), // rotation
                                                        glm::vec3(1.0f)                    // scale
                                                    });

    // Orbit the trackball around the scene.
    const glm::vec3 orbitCenter(0.0f, 0.0f, -10.0f);
    engine.setCameraController(camera, rasm::CameraController{
                                           .type = rasm::CameraController::Type::TRACK_BALL,
                                           .trackBall = {.radius = glm::length(orbitCenter - glm::vec3(engine.getCameraTransform(camera).position)),
                                                         .center = orbitCenter,
                                                         .orbitSensitivity = 1.0f},
                                           .easingSpeed = 6.0f});

    // Warm key and cool fill expose surface shape and specular response from the camera.
    rasm::LightHandle light = engine.createLight(rasm::LightType::DIRECTIONAL,
                                                 glm::vec3(1.0f, 0.92f, 0.82f),
                                                 glm::vec3(0.0f),
                                                 glm::normalize(glm::vec3(-0.5f, -0.8f, -1.0f)),
                                                 3.0f, 0.0f);
    rasm::LightHandle fillLight = engine.createLight(rasm::LightType::DIRECTIONAL,
                                                     glm::vec3(0.65f, 0.8f, 1.0f),
                                                     glm::vec3(0.0f),
                                                     glm::normalize(glm::vec3(0.8f, -0.2f, -0.4f)),
                                                     1.0f, 0.0f);
    rasm::LightHandle pointLight = engine.createLight(rasm::LightType::POINT,
                                                      glm::vec3(1.0f, 0.85f, 0.65f),
                                                      glm::vec3(0.0f, 3.0f, -7.0f),
                                                      glm::vec3(0.0f),
                                                      40.0f, 18.0f);

    engine.addEntityToScene(scene, pottery);
    engine.addEntityToScene(scene, room);
    engine.addEntityToScene(scene, character);
    engine.addCameraToScene(scene, camera);
    engine.addLightToScene(scene, light);
    engine.addLightToScene(scene, fillLight);
    engine.addLightToScene(scene, pointLight);

    if (args.waitForLoads)
        engine.waitForLoads();

    // Main loop
    while (exampleRunning(engine, args))
    {
        // Update transforms, animations, etc.
        engine.updateTransform(pottery, engine.getTransform(pottery).rotate(glm::vec3(0.0f, 1.0f, 0.0f), glm::radians(0.01f)));
        engine.updateTransform(character, engine.getTransform(character).rotate(glm::vec3(0.0f, 1.0f, 0.0f), glm::radians(0.01f)));
        engine.updateTransform(room, engine.getTransform(room).rotate(glm::vec3(0.0f, 1.0f, 0.0f), glm::radians(0.01f)));

        // Render the scene
        engine.render(scene, camera);
    }

    return exampleExit(args);
}
