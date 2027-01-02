#include "glm/glm.hpp"
#include "glm/gtc/quaternion.hpp"
#include "glm/gtc/matrix_transform.hpp"

#include "rasm/rasm.h"

#include "allocationCounter.h"
#include "backendTests.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

// Golden-image tests: each test renders a scene headless at 512 x 288, reads the frame back and compares it with
// tests/golden/lavapipe/<name>.png. A pixel differs when one of its channels differs by more than the test's threshold;
// the test fails when more than its fraction of the pixels differ. A failed test writes actual.png, expected.png and
// diff.png to <out-dir>/<name>/. The goldens are lavapipe's (Mesa's CPU driver), so tools/image_tests.py runs this
// on lavapipe; on another driver every test is expected to differ.
//   --golden-dir <dir>   the goldens (default tests/golden/lavapipe)
//   --out-dir <dir>      where failures go (default image-tests in the build folder)
//   --scenes a,b         only these tests
//   --update             write the rendered images as the new goldens instead of comparing
//   --sponza <file>      Sponza.gltf, which tools/image_tests.py fetches (it is not in the repository)
//   --backend <name>     vulkan (the default), d3d12, metal or webgpu: EngineConfig::preferredBackend. D3D12 runs every
//                        test, with its own tolerances where it needs them; WebGPU and Metal every test but those they
//                        cannot draw, each listed with its reason (webgpuSkip, metalSkip), which are counted as skipped.
//   --shader-pack <file> rasm-cook's shader pack of the backend's code (EngineConfig::shaderPack): its shaders are read,
//                        not compiled, and the others compiled as without it. tools/image_tests.py --backend d3d12 passes
//                        the DXIL pack of tools/dxil_check.py, as DXC is slow on the CI's few threads
//   --cache-dir <dir>    the shader and pipeline caches' folder (EngineConfig::cacheDir; default none, so every shader
//                        is compiled): tools/image_tests.py --backend webgpu passes one, so Dawn's blob cache keeps what Tint
//                        and the backend's compiler made for the next test and the next run (P46)
//   --list               print the tests, each with the group it runs in one process with, and quit
//   --stats <file.json>  with --scenes naming one backend_* test: render it at 1920 x 1080, no validation, for --frames
//                        frames (1000), and write the frame times after --stats-warmup (200) for tools/perf_compare.py
//                        --backend, instead of comparing an image
// After its frame is read, a test renders STEADY_FRAMES more and fails if the main thread allocates on the heap in them
// (Windows only, allocationCounter.cpp). The backend_* tests render with a RenderContext alone (backendTests.cpp).

namespace
{
    constexpr uint32_t WIDTH = 512;
    constexpr uint32_t HEIGHT = 288;
    constexpr float ENVIRONMENT_ROTATION = 1.15f;
    constexpr uint32_t GRID_LIGHTS = 32; // per side: 1024 point lights
    constexpr uint32_t STRESS_TARGETS = 8;
    // After the frame is read: frames that let the readback settle, then frames that must not allocate (P27).
    constexpr uint32_t SETTLE_FRAMES = 2;
    constexpr uint32_t STEADY_FRAMES = 4;
    constexpr glm::dvec3 FAR_ORIGIN(4197000.0, 168000.0, 4786000.0);

    struct Options
    {
        std::string goldenDir = RASM_IMAGE_TESTS_GOLDEN_DIR;
        std::string outDir = RASM_IMAGE_TESTS_OUT_DIR;
        std::string sponza = RASM_IMAGE_TESTS_SPONZA;
        std::string shaderPack;
        std::string cacheDir;
        std::vector<std::string> scenes;
        rasm::Backend backend = rasm::Backend::VULKAN;
        bool update = false;
        bool list = false;
        std::string stats;
        uint32_t frames = 1000;
        uint32_t statsWarmup = 200;
    };

    // A tile of the tile_streaming test: its record, and the box its content is.
    struct TileBox
    {
        rasm::TileHandle tile;
        rasm::Transform transform;
        glm::vec3 color = glm::vec3(1.0f);
    };

    // A pick check of a picking test: a point of the content (moved with it), and what a pick at the pixel it projects to
    // must answer. A plane through the point gives the exact position (where the pixel's ray meets it), else the hit
    // must be within some pixels of the point.
    struct PickProbe
    {
        const char *name = "";
        glm::dvec3 point = glm::dvec3(0.0);
        rasm::EntityHandle entity;
        uint32_t feature = 0;
        uint32_t flags = 0;                 // PICK_HIT_* the hit has
        glm::dvec3 plane = glm::dvec3(0.0); // the plane's normal; zero: no plane
        double pixels = 3.0;
        double metres = 0.0; // added to the tolerance without a plane
        uint32_t skip = 0;
        float minAlpha = 0.5f;
        uint32_t size = 1; // above 1: a size x size rect, which must hold such a hit anywhere
    };

    // What a test's scene holds besides its entities: the lights that cast shadows, and where the camera looks from.
    struct Content
    {
        rasm::SceneHandle scene;
        rasm::LightHandle sun;
        float sunDistance = 20.0f;
        float sunSize = 0.0f; // ShadowDesc::lightSize of the sun's shadow, and of local's
        float localSizes[2] = {};
        rasm::LightHandle local[2];
        uint32_t localCount = 0;
        glm::vec3 eye = glm::vec3(0.0f, 0.0f, 5.0f);
        glm::vec3 center = glm::vec3(0.0f);
        float fovY = 40.0f;
        // A test of Engine::render(views, count): a side camera, a top-down map and a security camera, whose view
        // texture a screen in the scene shows.
        rasm::CameraHandle side;
        rasm::CameraHandle map;
        rasm::CameraHandle security;
        rasm::RenderTargetHandle viewTexture;
        rasm::WindowHandle window; // a second, offscreen window, which the security camera's view also draws
        // What moveContent moves: the entities and lights that addEntity, addModel, addGround and addLight made.
        std::vector<rasm::EntityHandle> entities;
        std::vector<rasm::LightHandle> lights;
        glm::dvec3 origin = glm::dvec3(0.0); // where the content's origin is in the world
        // A test of TileStreamer: each frame updates it with the cut, and gives the tiles it hands out their boxes.
        std::shared_ptr<rasm::TileStreamer> tiles;
        std::vector<TileBox> tileBoxes;
        std::vector<rasm::TileHandle> cut;
        // Another scene of the streamer's, whose cut is the first of tileBoxes, the root.
        rasm::SceneHandle coarseScene;
        std::vector<PickProbe> probes;
        rasm::Grid grid;       // the camera's, its origin moved with the content
        rasm::ClipPlanes clip; // the camera's, moved with the content
        rasm::SectionFill sectionFill;
        // What moveContent moves of a particles test: each emitter jumps with the content; then trail moves to trailEnd,
        // so its first step spawns along the way.
        std::vector<rasm::ParticleEmitterHandle> emitters;
        std::vector<rasm::DecalHandle> decals;
        // What a test edits after its first frames: this material becomes these values.
        rasm::MaterialHandle edited;
        rasm::Material edit;
        rasm::EnvironmentHandle sky; // or this sky becomes skyLater, as the time of day changes
        rasm::SkyDesc skyLater;
        bool growPool = false; // a big mesh is made after the first frames: the geometry pool's buffers grow under the scene
        rasm::ParticleEmitterHandle trail;
        glm::dvec3 trailStart = glm::dvec3(0.0);
        glm::dvec3 trailEnd = glm::dvec3(0.0);
        rasm::SceneFog fog;       // the scene's, its base moved with the content
        float orthoHeight = 0.0f; // above 0: an orthographic camera whose box is this high, from the eye
    };

    // What every scene may use, loaded once.
    struct Assets
    {
        rasm::EnvironmentHandle sunset;
        rasm::MeshHandle cube;
        std::string sponza;
    };

    using BuildContent = bool (*)(rasm::Engine &, const Assets &, Content &);
    // A graph of the test's own in place of the scene passes, tone map and the rest (buildGraph).
    using BuildPasses = bool (*)(rasm::Engine &, const Content &, rasm::CameraHandle, rasm::RenderGraph &);

    // A terrain tile and the samples of its heights, which vectors drape on.
    struct DrapeTile
    {
        rasm::TerrainTileDesc desc;
        std::vector<uint16_t> samples;
    };

    struct ImageTest
    {
        const char *name;
        BuildContent build;   // tests with the same build share one scene
        uint32_t samples = 1; // MSAA
        bool taa = false;
        bool bloom = false;
        bool occlusion = false; // ambient occlusion
        bool environmentShadows = false;
        bool autoExposure = false;
        rasm::DebugView view = rasm::DebugView::NONE;
        uint32_t frames = 4;                 // rendered before the frame that is read
        double time = 0.0;                   // the animation clock of every frame, in seconds
        glm::dvec3 origin = glm::dvec3(0.0); // the scene, its lights and the camera moved here by a translation
        rasm::MeshletPath meshlets = rasm::MeshletPath::OFF;
        bool computePoints = true;               // small points by the compute rasterizer
        uint32_t threshold = 3;                  // a channel differs when it is off by more than this (0-255)
        double fraction = 0.001;                 // the test fails when more of the pixels than this differ
        bool views = false;                      // drawn by Engine::render with the content's views instead of a graph
        bool secondWindow = false;               // a views test that reads the content's second window instead of the main one
        bool viewShadows = false;                // a views test whose perspective views draw the sun's shadow, each fitted to its camera
        const char *sameAs = nullptr;            // compare with this test's image of the same run instead of a golden
        bool pointer = false;                    // also moves the camera with the mouse, and checks what is under the pointer
        bool picks = false;                      // also checks the content's pick probes, and picks under the centre in the steady frames
        uint32_t exportTile = 0;                 // drawn by Engine::exportView (4 samples, no bloom) in tiles of this size instead of a frame
        BackendScene scene = BackendScene::NONE; // drawn by a RenderContext alone (backendTests.cpp), on every backend
        BuildPasses passes = nullptr;            // the graph of an example, in place of buildGraph's
        uint32_t d3d12Threshold = 0;             // on D3D12, against the same golden: 0 keeps threshold and fraction
        double d3d12Fraction = 0.0;
        const char *webgpuSkip = nullptr; // why WebGPU cannot draw it (development plan, phase 6, PR 12a); null: it runs
        uint32_t webgpuThreshold = 0;     // on WebGPU, against the same golden: 0 keeps threshold and fraction
        double webgpuFraction = 0.0;
        const char *metalSkip = nullptr; // why Metal cannot draw it yet (development plan, phase 6); null: it runs
        uint32_t metalThreshold = 0;     // on Metal, against the same golden: 0 keeps D3D12's, or threshold and fraction
        double metalFraction = 0.0;
        bool window = false;                                     // a backend test that presents through a hidden window's swapchain (Windows; macOS: a layer in no window)
        rasm::PresentMode presentMode = rasm::PresentMode::FIFO; // the window test's
    };

    struct Comparison
    {
        uint64_t differing = 0;
        uint32_t maxDiff = 0;
        bool sizeMatches = false;
    };

    struct BuiltContent
    {
        BuildContent build = nullptr;
        glm::dvec3 origin = glm::dvec3(0.0);
        Content content;
        bool ok = false;
    };

    struct Rendered
    {
        std::string name;
        rasm::ReadbackImage image;
    };
}

namespace
{
    rasm::Transform makeTransform(const glm::vec3 &position, float scale, float yaw = 0.0f)
    {
        return rasm::Transform{position, glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(scale)};
    }

    // A unit cube, one quad per face so each face has its own normal, or none: 0, which is drawn flat.
    rasm::MeshHandle createCube(rasm::Engine &engine, bool withNormals = true)
    {
        const glm::vec3 normals[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
        const glm::vec2 uvs[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
        std::vector<rasm::Vertex> vertices;
        std::vector<uint32_t> indices;
        for (const glm::vec3 &n : normals)
        {
            const glm::vec3 u = std::abs(n.y) > 0.5f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0);
            const glm::vec3 v = glm::cross(n, u);
            const glm::vec3 corners[4] = {n - u - v, n + u - v, n + u + v, n - u + v};
            const auto first = static_cast<uint32_t>(vertices.size());
            for (int i = 0; i < 4; ++i)
                vertices.push_back({.pos = corners[i] * 0.5f, .normal = withNormals ? n : glm::vec3(0.0f), .uv = {uvs[i], uvs[i], uvs[i]}, .tangent = glm::vec4(0.0f)});
            for (uint32_t index : {0u, 1u, 2u, 0u, 2u, 3u})
                indices.push_back(first + index);
        }
        return engine.createMesh(std::move(vertices), std::move(indices));
    }

    rasm::MaterialHandle createColorMaterial(rasm::Engine &engine, const glm::vec3 &color, float roughness, float metallic = 0.0f)
    {
        const rasm::MaterialHandle material = engine.createMaterial(rasm::MaterialType::PBR);
        rasm::Material values = engine.getMaterial(material);
        for (uint32_t i = 0; i < 3; ++i)
            values.params[static_cast<uint32_t>(rasm::PbrParam::ALBEDO) + i] = color[i];
        values.params[static_cast<uint32_t>(rasm::PbrParam::METALLIC)] = metallic;
        values.params[static_cast<uint32_t>(rasm::PbrParam::ROUGHNESS)] = roughness;
        engine.updateMaterial(material, values);
        return material;
    }

    rasm::EntityHandle addEntity(rasm::Engine &engine, Content &content, const char *name, rasm::MeshHandle mesh, rasm::MaterialHandle material, const rasm::Transform &transform)
    {
        const rasm::EntityHandle entity = engine.createEntity(name, mesh, material, transform);
        engine.addEntityToScene(content.scene, entity);
        content.entities.push_back(entity);
        return entity;
    }

    rasm::LightHandle addLight(rasm::Engine &engine, Content &content, rasm::LightHandle light)
    {
        engine.addLightToScene(content.scene, light);
        content.lights.push_back(light);
        return light;
    }

    void addGround(rasm::Engine &engine, const Assets &assets, Content &content, float halfSize, const glm::vec3 &color)
    {
        addEntity(engine, content, "ground", assets.cube, createColorMaterial(engine, color, 0.85f),
                  rasm::Transform{glm::vec3(0.0f, -0.05f, 0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(2.0f * halfSize, 0.1f, 2.0f * halfSize)});
    }

    rasm::MaterialHandle createUnlitMaterial(rasm::Engine &engine, float brightness)
    {
        const rasm::MaterialHandle material = engine.createMaterial(rasm::MaterialType::UNLIT);
        rasm::Material values = engine.getMaterial(material);
        for (uint32_t i = 0; i < 3; ++i)
            values.params[static_cast<uint32_t>(rasm::PbrParam::ALBEDO) + i] = brightness;
        engine.updateMaterial(material, values);
        return material;
    }

    rasm::EntityHandle addModel(rasm::Engine &engine, Content &content, const char *name, rasm::MeshHandle mesh, const rasm::Transform &transform)
    {
        return addEntity(engine, content, name, mesh, {}, transform);
    }

    // The content moved by a translation, far from the world's origin. Each view draws in its camera's render space, so
    // it looks the same as at the origin.
    void moveContent(rasm::Engine &engine, Content &content, const glm::dvec3 &origin)
    {
        content.origin = origin;
        for (rasm::EntityHandle entity : content.entities)
        {
            rasm::Transform transform = engine.getTransform(entity);
            transform.position += origin;
            engine.updateTransform(entity, transform);
        }
        for (rasm::LightHandle light : content.lights)
        {
            rasm::Light values = engine.getLight(light);
            values.position += origin;
            engine.updateLight(light, values);
        }
        for (rasm::ParticleEmitterHandle emitter : content.emitters)
        {
            rasm::ParticleEmitterDesc desc;
            engine.getParticleEmitter(emitter, desc);
            desc.transform.position = (emitter == content.trail ? content.trailStart : desc.transform.position) + origin;
            engine.updateParticleEmitter(emitter, desc);
        }
        if (content.trail.isValid())
            engine.setParticleEmitterTransform(content.trail, rasm::Transform{content.trailEnd + origin, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f)});
        for (rasm::DecalHandle decal : content.decals)
        {
            rasm::DecalDesc desc;
            engine.getDecal(decal, desc);
            desc.position += origin;
            engine.updateDecal(decal, desc);
        }
        if (content.fog.enabled)
        {
            content.fog.baseHeight += origin.y;
            engine.setSceneFog(content.scene, content.fog);
        }
    }

    // The venice sunset photo around the scene, and a sun higher than its own, so the shadows are short enough to see.
    bool addSunsetLight(rasm::Engine &engine, const Assets &assets, Content &content, float intensity, const glm::vec3 &sunDirection, float sunIntensity)
    {
        engine.setSceneEnvironment(content.scene, rasm::SceneEnvironment{.environment = assets.sunset, .intensity = intensity, .rotation = ENVIRONMENT_ROTATION});
        content.sun = addLight(engine, content, engine.createLight(rasm::LightType::DIRECTIONAL, glm::vec3(1.0f, 0.85f, 0.7f), glm::vec3(0.0f), glm::normalize(sunDirection), sunIntensity, 0.0f));
        return content.sun.isValid();
    }

    glm::vec3 getHue(uint32_t i, uint32_t count)
    {
        const float hue = static_cast<float>(i) / static_cast<float>(count);
        return glm::clamp(glm::abs(glm::mod(hue * 6.0f + glm::vec3(0.0f, 4.0f, 2.0f), 6.0f) - 3.0f) - 1.0f, 0.0f, 1.0f);
    }

    bool buildHelmet(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        const rasm::MeshHandle helmet = engine.loadGLTF("models/gltf/DamagedHelmet/DamagedHelmet.gltf");
        addGround(engine, assets, content, 30.0f, glm::vec3(0.5f));
        addModel(engine, content, "helmet", helmet, rasm::Transform{glm::vec3(0.0f, 1.0f, 0.0f), glm::angleAxis(glm::radians(-25.0f), glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(1.0f)});
        content.eye = glm::vec3(0.0f, 1.4f, 3.6f);
        content.center = glm::vec3(0.0f, 1.0f, 0.0f);
        return helmet.isValid() && addSunsetLight(engine, assets, content, 1.0f, glm::vec3(0.6f, -1.0f, -0.35f), 3.0f);
    }

    // An evening sky behind the helmet, which lights it with the sun's color at this hour.
    bool addEvening(rasm::Engine &engine, const Assets &assets, Content &content, const rasm::SkyDesc &first)
    {
        const rasm::SkyDesc evening{.sunDirection = glm::vec3(-0.35f, 0.11f, -1.0f), .haze = 2.0f};
        const rasm::MeshHandle helmet = engine.loadGLTF("models/gltf/DamagedHelmet/DamagedHelmet.gltf");
        addGround(engine, assets, content, 30.0f, glm::vec3(0.5f));
        addModel(engine, content, "helmet", helmet, rasm::Transform{glm::vec3(0.5f, 1.0f, 0.0f), glm::angleAxis(glm::radians(-25.0f), glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(1.0f)});
        content.eye = glm::vec3(0.0f, 1.0f, 4.6f);
        content.center = glm::vec3(0.0f, 1.3f, 0.0f);
        content.sky = engine.createSky(first);
        content.skyLater = evening;
        engine.setSceneEnvironment(content.scene, {.environment = content.sky});
        content.sun = addLight(engine, content, engine.createLight(rasm::LightType::DIRECTIONAL, rasm::getSunColor(evening), glm::vec3(0.0f), -glm::normalize(evening.sunDirection), evening.sunIntensity, 0.0f));
        return helmet.isValid() && content.sky.isValid() && content.sun.isValid();
    }

    bool buildSky(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        return addEvening(engine, assets, content, {.sunDirection = glm::vec3(-0.35f, 0.11f, -1.0f), .haze = 2.0f});
    }

    // The same evening, after a noon that was baked and drawn.
    bool buildSkyLater(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        return addEvening(engine, assets, content, {.sunDirection = glm::vec3(0.1f, 1.0f, 0.0f)});
    }

    // The helmet again. The mesh that nothing draws is made after the first frames, and the pool's buffers move to larger
    // ones with the helmet in them.
    bool buildHelmetPoolGrows(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        content.growPool = true;
        return buildHelmet(engine, assets, content);
    }

    // The helmet through an orthographic box.
    bool buildHelmetOrtho(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        content.orthoHeight = 3.0f;
        return buildHelmet(engine, assets, content);
    }

    // The helmet of helmet_ibl, loaded from the .rmesh rasm-cook made at build time (BC7, BC5 and BC4 textures).
    bool buildCookedHelmet(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        const rasm::MeshHandle helmet = engine.loadGLTF(RASM_IMAGE_TESTS_COOKED_DIR "/models/gltf/DamagedHelmet/DamagedHelmet.rmesh");
        addGround(engine, assets, content, 30.0f, glm::vec3(0.5f));
        addModel(engine, content, "cooked helmet", helmet, rasm::Transform{glm::vec3(0.0f, 1.0f, 0.0f), glm::angleAxis(glm::radians(-25.0f), glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(1.0f)});
        content.eye = glm::vec3(0.0f, 1.4f, 3.6f);
        content.center = glm::vec3(0.0f, 1.0f, 0.0f);
        return helmet.isValid() && addSunsetLight(engine, assets, content, 1.0f, glm::vec3(0.6f, -1.0f, -0.35f), 3.0f);
    }

    bool buildSponza(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        if (!std::filesystem::exists(assets.sponza))
        {
            std::printf("  Sponza is not at %s: tools/image_tests.py fetches it.\n", assets.sponza.c_str());
            return false;
        }
        const rasm::MeshHandle sponza = engine.loadGLTF(assets.sponza);
        addModel(engine, content, "sponza", sponza, makeTransform(glm::vec3(0.0f), 1.0f));
        content.sunDistance = 40.0f;
        content.eye = glm::vec3(6.0f, 1.5f, -0.6f);
        content.center = glm::vec3(-6.0f, 3.4f, 1.6f);
        content.fovY = 60.0f;
        return sponza.isValid() && addSunsetLight(engine, assets, content, 1.0f, glm::vec3(0.25f, -1.0f, 0.3f), 6.0f);
    }

    bool buildAlphaModes(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        const rasm::MeshHandle alphaModes = engine.loadGLTF("models/gltf/AlphaBlendModeTest/AlphaBlendModeTest.glb");
        addGround(engine, assets, content, 20.0f, glm::vec3(0.5f));
        addModel(engine, content, "alpha modes", alphaModes, makeTransform(glm::vec3(0.0f, 0.48f, 0.0f), 1.0f));
        content.eye = glm::vec3(0.0f, 2.2f, 7.0f);
        content.center = glm::vec3(0.0f, 1.1f, 0.0f);
        return alphaModes.isValid() && addSunsetLight(engine, assets, content, 1.0f, glm::vec3(0.45f, -0.75f, -0.5f), 3.0f);
    }

    bool buildEmissive(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        const rasm::MeshHandle emissive = engine.loadGLTF("models/gltf/EmissiveStrengthTest/EmissiveStrengthTest.glb");
        addGround(engine, assets, content, 20.0f, glm::vec3(0.3f));
        addModel(engine, content, "emissive strength", emissive, makeTransform(glm::vec3(0.0f, 1.2f, 0.0f), 0.3f));
        content.eye = glm::vec3(0.0f, 1.6f, 6.0f);
        content.center = glm::vec3(0.0f, 1.2f, 0.0f);
        return emissive.isValid() && addSunsetLight(engine, assets, content, 0.15f, glm::vec3(0.45f, -0.75f, -0.5f), 0.3f);
    }

    // A dark wall and one pixel of 1000 on it, a firefly: a cube smaller than a pixel (0.01 here), around a pixel's centre.
    // The bloom leaves it a pixel (B70).
    bool buildFirefly(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        addEntity(engine, content, "wall", assets.cube, createUnlitMaterial(engine, 0.05f), rasm::Transform{glm::vec3(0.0f, 0.0f, -1.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(10.0f, 10.0f, 1.0f)});
        addEntity(engine, content, "firefly", assets.cube, createUnlitMaterial(engine, 1000.0f), makeTransform(glm::vec3(0.005f, 0.005f, 0.0f), 0.008f));
        content.orthoHeight = 0.01f * static_cast<float>(HEIGHT);
        return assets.cube.isValid();
    }

    // CesiumMan and two foxes, each held at its clip's pose at the test's time.
    bool buildSkinning(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        const rasm::MeshHandle man = engine.loadGLTF("models/gltf/CesiumMan/CesiumMan.glb");
        const rasm::MeshHandle fox = engine.loadGLTF("models/gltf/Fox/Fox.glb");
        // The clips' names are known once the meshes are loaded.
        engine.waitForLoads();
        const int32_t walk = engine.findAnimation(fox, "Walk");
        const int32_t run = engine.findAnimation(fox, "Run");
        if (!engine.isLoaded(man) || !engine.isLoaded(fox) || walk < 0 || run < 0)
            return false;
        addGround(engine, assets, content, 20.0f, glm::vec3(0.55f));
        engine.playAnimation(addModel(engine, content, "CesiumMan", man, makeTransform(glm::vec3(-0.9f, 0.0f, 0.3f), 1.0f, 0.5f)), rasm::AnimationPlay{.clip = 0});
        engine.playAnimation(addModel(engine, content, "Fox walk", fox, makeTransform(glm::vec3(0.4f, 0.0f, 0.6f), 0.012f, 0.9f)), rasm::AnimationPlay{.clip = static_cast<uint32_t>(walk)});
        engine.playAnimation(addModel(engine, content, "Fox run", fox, makeTransform(glm::vec3(0.9f, 0.0f, -0.8f), 0.012f, -0.6f)), rasm::AnimationPlay{.clip = static_cast<uint32_t>(run)});
        content.eye = glm::vec3(0.0f, 1.3f, 4.2f);
        content.center = glm::vec3(0.0f, 0.6f, 0.0f);
        return addSunsetLight(engine, assets, content, 0.6f, glm::vec3(0.4f, -0.8f, -0.45f), 3.0f);
    }

    // Four foxes at clock 1.25: Walk half faded into Run (the fade runs from 1.0 to 1.5), Walk with Survey on a layer
    // masked at the neck, Run with Survey added at 0.7, and Run played forwards and back, past its first turn.
    bool buildAnimationBlend(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        const rasm::MeshHandle fox = engine.loadGLTF("models/gltf/Fox/Fox.glb");
        engine.waitForLoads();
        const int32_t survey = engine.findAnimation(fox, "Survey");
        const int32_t walk = engine.findAnimation(fox, "Walk");
        const int32_t run = engine.findAnimation(fox, "Run");
        const int32_t neck = engine.findAnimationNode(fox, "b_Neck_04");
        if (!engine.isLoaded(fox) || survey < 0 || walk < 0 || run < 0 || neck < 0)
            return false;
        addGround(engine, assets, content, 20.0f, glm::vec3(0.55f));
        // A fade starts at the clock of the play or at its start time, whichever is later: the tests before this one moved
        // the clock.
        engine.setAnimationTime(0.0);
        const rasm::EntityHandle fading = addModel(engine, content, "Fox fading", fox, makeTransform(glm::vec3(-1.2f, 0.0f, 0.6f), 0.012f, 0.9f));
        engine.playAnimation(fading, {.clip = static_cast<uint32_t>(walk)});
        engine.playAnimation(fading, {.clip = static_cast<uint32_t>(run), .startTime = 1.0, .fadeTime = 0.5f});
        const rasm::EntityHandle masked = addModel(engine, content, "Fox masked", fox, makeTransform(glm::vec3(0.4f, 0.0f, 0.8f), 0.012f, 0.9f));
        engine.playAnimation(masked, {.clip = static_cast<uint32_t>(walk)});
        engine.setAnimationLayer(masked, 1, {.maskNode = neck});
        engine.playAnimation(masked, {.clip = static_cast<uint32_t>(survey), .clipTime = 1.0f, .layer = 1});
        const rasm::EntityHandle added = addModel(engine, content, "Fox additive", fox, makeTransform(glm::vec3(-0.8f, 0.0f, -1.0f), 0.012f, -0.6f));
        engine.playAnimation(added, {.clip = static_cast<uint32_t>(run)});
        engine.setAnimationLayer(added, 1, {.weight = 0.7f, .blend = rasm::AnimationBlend::ADDITIVE});
        engine.playAnimation(added, {.clip = static_cast<uint32_t>(survey), .clipTime = 1.5f, .layer = 1});
        const rasm::EntityHandle pingPong = addModel(engine, content, "Fox ping-pong", fox, makeTransform(glm::vec3(0.9f, 0.0f, -0.9f), 0.012f, -0.6f));
        engine.playAnimation(pingPong, {.clip = static_cast<uint32_t>(run), .speed = 0.8f, .loop = rasm::AnimationLoop::PING_PONG});
        content.eye = glm::vec3(0.0f, 1.6f, 4.6f);
        content.center = glm::vec3(0.0f, 0.4f, 0.0f);
        return addSunsetLight(engine, assets, content, 0.6f, glm::vec3(0.4f, -0.8f, -0.45f), 3.0f);
    }

    // A cube attached to a node, 15 cm over it in world space at the clock now: the local transform comes from the CPU
    // sampler (getAnimationNodeTransform), and a pick probe at the cube's centre checks that the GPU placed it there.
    // The cubes are not in content.entities: moveContent moves the parents, and the cubes follow them.
    void attachCube(rasm::Engine &engine, Content &content, rasm::MeshHandle cube, rasm::MaterialHandle material, rasm::EntityHandle parent, int32_t node, const char *name)
    {
        glm::dmat4 world(1.0);
        engine.getAnimationNodeTransform(parent, node, world);
        const glm::dvec3 point = glm::dvec3(world[3]) + glm::dvec3(0.0, 0.15, 0.0);
        const glm::dmat4 local = glm::inverse(world) * glm::translate(glm::dmat4(1.0), point) * glm::scale(glm::dmat4(1.0), glm::dvec3(0.04));
        const glm::dvec3 scale(glm::length(glm::dvec3(local[0])), glm::length(glm::dvec3(local[1])), glm::length(glm::dvec3(local[2])));
        const glm::dmat3 rotation(glm::dvec3(local[0]) / scale.x, glm::dvec3(local[1]) / scale.y, glm::dvec3(local[2]) / scale.z);
        const rasm::EntityHandle child = engine.createEntity(name, cube, material, rasm::Transform{glm::dvec3(local[3]), glm::quat(glm::quat_cast(rotation)), glm::vec3(scale)});
        engine.addEntityToScene(content.scene, child);
        engine.attachEntity(child, parent, node);
        content.probes.push_back({.name = name, .point = point, .entity = child, .metres = 0.04});
    }

    // Entities attached to animated nodes at clock 0.6: on the paw of a running fox, on the head of a fox that
    // cross-fades Walk into Run under a masked Survey, on the hand of a walker whose root motion the pose leaves out, and
    // of one that plays nothing (posed at rest).
    bool buildAttachments(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        const rasm::MeshHandle fox = engine.loadGLTF("models/gltf/Fox/Fox.glb");
        const rasm::MeshHandle walker = engine.loadGLTF("models/gltf/RootMotionWalker/RootMotionWalker.gltf");
        engine.waitForLoads();
        const int32_t survey = engine.findAnimation(fox, "Survey");
        const int32_t walk = engine.findAnimation(fox, "Walk");
        const int32_t run = engine.findAnimation(fox, "Run");
        const int32_t neck = engine.findAnimationNode(fox, "b_Neck_04");
        const int32_t paw = engine.findAnimationNode(fox, "b_RightHand_08");
        const int32_t head = engine.findAnimationNode(fox, "b_Head_05");
        const int32_t walkerWalk = engine.findAnimation(walker, "Walk");
        const int32_t root = engine.findAnimationNode(walker, "root");
        const int32_t hand = engine.findAnimationNode(walker, "hand_R");
        if (!engine.isLoaded(fox) || !engine.isLoaded(walker) || survey < 0 || walk < 0 || run < 0 || neck < 0 || paw < 0 || head < 0 || walkerWalk < 0 || root < 0 ||
            hand < 0)
            return false;
        addGround(engine, assets, content, 20.0f, glm::vec3(0.55f));
        engine.setAnimationTime(0.0);
        const rasm::EntityHandle runner = addModel(engine, content, "Fox run", fox, makeTransform(glm::vec3(-1.0f, 0.0f, 0.5f), 0.012f, 0.9f));
        engine.playAnimation(runner, {.clip = static_cast<uint32_t>(run)});
        const rasm::EntityHandle blended = addModel(engine, content, "Fox blended", fox, makeTransform(glm::vec3(0.6f, 0.0f, 0.7f), 0.012f, -0.4f));
        engine.playAnimation(blended, {.clip = static_cast<uint32_t>(walk)});
        engine.playAnimation(blended, {.clip = static_cast<uint32_t>(run), .startTime = 0.4, .fadeTime = 0.5f});
        engine.setAnimationLayer(blended, 1, {.maskNode = neck});
        engine.playAnimation(blended, {.clip = static_cast<uint32_t>(survey), .clipTime = 1.0f, .layer = 1});
        const rasm::EntityHandle moving = addModel(engine, content, "Walker", walker, makeTransform(glm::vec3(-0.6f, 0.0f, -1.0f), 1.0f, 0.5f));
        engine.setRootMotion(moving, root);
        engine.playAnimation(moving, {.clip = static_cast<uint32_t>(walkerWalk)});
        const rasm::EntityHandle still = addModel(engine, content, "Walker at rest", walker, makeTransform(glm::vec3(1.0f, 0.0f, -1.2f), 1.0f, -0.5f));
        engine.setAnimationTime(0.6);
        const rasm::MaterialHandle red = createColorMaterial(engine, glm::vec3(0.9f, 0.1f, 0.1f), 0.5f);
        const rasm::MaterialHandle yellow = createColorMaterial(engine, glm::vec3(0.95f, 0.8f, 0.1f), 0.5f);
        attachCube(engine, content, assets.cube, red, runner, paw, "running paw");
        attachCube(engine, content, assets.cube, yellow, blended, head, "blended head");
        attachCube(engine, content, assets.cube, red, moving, hand, "root motion hand");
        attachCube(engine, content, assets.cube, yellow, still, hand, "resting hand");
        content.eye = glm::vec3(0.0f, 1.5f, 4.0f);
        content.center = glm::vec3(0.0f, 0.4f, 0.0f);
        return addSunsetLight(engine, assets, content, 0.6f, glm::vec3(0.4f, -0.8f, -0.45f), 3.0f);
    }

    // A walker in the middle of its Turn clip, a quarter of a circle: with its root in the pose, or standing where root
    // motion moved and turned it, at a height and a heading of its own. Both are the same picture.
    bool buildTurning(rasm::Engine &engine, const Assets &assets, Content &content, bool rootMotion)
    {
        const rasm::MeshHandle walker = engine.loadGLTF("models/gltf/RootMotionWalker/RootMotionWalker.gltf");
        engine.waitForLoads();
        const int32_t turn = engine.findAnimation(walker, "Turn");
        const int32_t root = engine.findAnimationNode(walker, "root");
        if (!engine.isLoaded(walker) || turn < 0 || root < 0)
            return false;
        addGround(engine, assets, content, 20.0f, glm::vec3(0.55f));
        engine.setAnimationTime(0.0);
        rasm::Transform transform = makeTransform(glm::vec3(-0.5f, 0.1f, -0.4f), 1.3f, 0.7f);
        const rasm::EntityHandle entity = addModel(engine, content, "Turning walker", walker, transform);
        if (rootMotion)
            engine.setRootMotion(entity, root, true);
        engine.playAnimation(entity, {.clip = static_cast<uint32_t>(turn)});
        for (const double time : {0.25, 0.5, 0.7})
        {
            engine.setAnimationTime(time);
            const rasm::RootMotion motion = engine.takeRootMotion(entity);
            transform.position += motion.translation;
            transform.rotation = glm::normalize(motion.turn * transform.rotation);
            engine.updateTransform(entity, transform);
        }
        content.eye = glm::vec3(0.0f, 1.6f, 3.6f);
        content.center = glm::vec3(0.0f, 0.6f, 0.0f);
        return addSunsetLight(engine, assets, content, 0.6f, glm::vec3(0.4f, -0.8f, -0.45f), 3.0f);
    }

    bool buildTurningInPose(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        return buildTurning(engine, assets, content, false);
    }

    bool buildTurningByRoot(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        return buildTurning(engine, assets, content, true);
    }

    rasm::ParticleEmitterHandle addEmitter(rasm::Engine &engine, Content &content, rasm::ParticleEmitterDesc desc, const glm::vec3 &position)
    {
        desc.transform.position = glm::dvec3(position);
        const rasm::ParticleEmitterHandle emitter = engine.createParticleEmitter(content.scene, desc);
        content.emitters.push_back(emitter);
        return emitter;
    }

    // Particles at clock 2.0, all spawned by the first frame's step from 0, each at its own time and advanced by its own
    // age: an additive fire, sorted smoke through a crate, a weighted mist around another one, stretched sparks from a
    // burst, motes on a quad (MESH) and a trail: an emitter made at the left and moved to the right before the first
    // frame, whose still particles lie evenly along the way.
    bool buildParticles(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        addGround(engine, assets, content, 20.0f, glm::vec3(0.45f));
        const rasm::MaterialHandle wood = createColorMaterial(engine, glm::vec3(0.55f, 0.38f, 0.22f), 0.7f);
        addEntity(engine, content, "crate", assets.cube, wood, makeTransform(glm::vec3(-0.9f, 0.3f, -0.4f), 0.6f, 0.3f));
        addEntity(engine, content, "crate", assets.cube, wood, makeTransform(glm::vec3(1.1f, 0.25f, 0.1f), 0.5f, -0.4f));
        engine.setAnimationTime(0.0);

        rasm::ParticleEmitterDesc fire;
        fire.capacity = 512;
        fire.seed = 11;
        fire.rate = 120.0f;
        fire.shape = rasm::ParticleShape::CONE;
        fire.shapeSize = glm::vec3(0.2f);
        fire.coneAngle = 0.25f;
        fire.speed = glm::vec2(0.6f, 1.0f);
        fire.lifetime = glm::vec2(0.6f, 0.9f);
        fire.size = glm::vec2(0.25f, 0.4f);
        fire.gravity = glm::vec3(0.0f, 0.6f, 0.0f);
        fire.drag = 1.0f;
        fire.noiseStrength = 1.0f;
        fire.noiseScale = 2.0f;
        fire.colors[0] = {.time = 0.0f, .color = glm::vec4(1.0f, 0.6f, 0.2f, 0.0f)};
        fire.colors[1] = {.time = 0.15f, .color = glm::vec4(1.0f, 0.45f, 0.1f, 0.8f)};
        fire.colors[2] = {.time = 1.0f, .color = glm::vec4(0.5f, 0.08f, 0.02f, 0.0f)};
        fire.colorCount = 3;
        fire.sizes[0] = {.time = 0.0f, .size = 0.6f};
        fire.sizes[1] = {.time = 1.0f, .size = 0.3f};
        fire.sizeCount = 2;
        fire.intensity = 3.0f;
        fire.softness = 0.2f;
        addEmitter(engine, content, fire, glm::vec3(-0.2f, 0.0f, 0.6f));

        rasm::ParticleEmitterDesc smoke = fire;
        smoke.blend = rasm::ParticleBlend::SORTED;
        smoke.seed = 12;
        smoke.rate = 25.0f;
        smoke.speed = glm::vec2(0.3f, 0.5f);
        smoke.lifetime = glm::vec2(3.0f, 4.0f);
        smoke.size = glm::vec2(0.4f, 0.6f);
        smoke.gravity = glm::vec3(-0.1f, 0.1f, -0.1f);
        smoke.noiseStrength = 0.4f;
        smoke.colors[0] = {.time = 0.0f, .color = glm::vec4(0.2f, 0.2f, 0.2f, 0.0f)};
        smoke.colors[1] = {.time = 0.2f, .color = glm::vec4(0.25f, 0.24f, 0.23f, 0.6f)};
        smoke.colors[2] = {.time = 1.0f, .color = glm::vec4(0.5f, 0.5f, 0.5f, 0.0f)};
        smoke.sizes[1] = {.time = 1.0f, .size = 2.5f};
        smoke.intensity = 1.0f;
        smoke.softness = 0.4f;
        addEmitter(engine, content, smoke, glm::vec3(-0.2f, 0.4f, 0.6f));

        rasm::ParticleEmitterDesc mist;
        mist.capacity = 256;
        mist.seed = 13;
        mist.rate = 60.0f;
        mist.shape = rasm::ParticleShape::BOX;
        mist.shapeSize = glm::vec3(0.6f, 0.15f, 0.6f);
        mist.speed = glm::vec2(0.02f, 0.08f);
        mist.lifetime = glm::vec2(3.0f, 4.0f);
        mist.size = glm::vec2(0.5f, 0.8f);
        mist.blend = rasm::ParticleBlend::WEIGHTED;
        mist.colors[0] = {.time = 0.0f, .color = glm::vec4(0.5f, 0.35f, 0.9f, 0.0f)};
        mist.colors[1] = {.time = 0.3f, .color = glm::vec4(0.6f, 0.4f, 1.0f, 0.4f)};
        mist.colors[2] = {.time = 1.0f, .color = glm::vec4(0.4f, 0.3f, 0.9f, 0.0f)};
        mist.colorCount = 3;
        mist.softness = 0.3f;
        addEmitter(engine, content, mist, glm::vec3(1.1f, 0.15f, 0.1f));

        rasm::ParticleEmitterDesc sparks;
        sparks.capacity = 256;
        sparks.seed = 14;
        sparks.rate = 10.0f;
        sparks.bursts[0] = {.time = 1.6f, .count = 40};
        sparks.burstCount = 1;
        sparks.shape = rasm::ParticleShape::CONE;
        sparks.shapeSize = glm::vec3(0.1f);
        sparks.coneAngle = 0.5f;
        sparks.speed = glm::vec2(2.0f, 3.0f);
        sparks.lifetime = glm::vec2(1.0f, 1.5f);
        sparks.size = glm::vec2(0.02f, 0.03f);
        sparks.gravity = glm::vec3(0.0f, -5.0f, 0.0f);
        sparks.colors[0] = {.time = 0.0f, .color = glm::vec4(1.0f, 0.8f, 0.4f, 1.0f)};
        sparks.colors[1] = {.time = 1.0f, .color = glm::vec4(1.0f, 0.3f, 0.05f, 0.0f)};
        sparks.colorCount = 2;
        sparks.intensity = 6.0f;
        sparks.stretch = 0.03f;
        sparks.softness = 0.0f;
        addEmitter(engine, content, sparks, glm::vec3(-0.2f, 0.05f, 0.6f));

        // Two triangles of a vertical quad, one three times the other: the motes cover it evenly.
        static const glm::vec3 QUAD[4] = {{-0.5f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {-0.5f, 0.6f, 0.0f}, {1.0f, 0.6f, 0.0f}};
        static const uint32_t QUAD_INDICES[6] = {0, 1, 2, 1, 3, 2};
        rasm::ParticleEmitterDesc motes;
        motes.capacity = 512;
        motes.seed = 15;
        motes.rate = 150.0f;
        motes.shape = rasm::ParticleShape::MESH;
        motes.meshPositions = QUAD;
        motes.meshVertexCount = 4;
        motes.meshIndices = QUAD_INDICES;
        motes.meshIndexCount = 6;
        motes.speed = glm::vec2(0.0f);
        motes.lifetime = glm::vec2(3.0f);
        motes.size = glm::vec2(0.02f);
        motes.colors[0] = {.time = 0.0f, .color = glm::vec4(0.4f, 1.0f, 0.6f, 1.0f)};
        motes.colorCount = 1;
        motes.intensity = 2.0f;
        motes.softness = 0.0f;
        addEmitter(engine, content, motes, glm::vec3(0.2f, 0.9f, -1.2f));

        rasm::ParticleEmitterDesc trail;
        trail.capacity = 256;
        trail.seed = 16;
        trail.rate = 30.0f;
        trail.speed = glm::vec2(0.0f);
        trail.lifetime = glm::vec2(5.0f);
        trail.size = glm::vec2(0.05f);
        trail.colors[0] = {.time = 0.0f, .color = glm::vec4(0.6f, 0.8f, 1.0f, 1.0f)};
        trail.colorCount = 1;
        trail.intensity = 3.0f;
        trail.softness = 0.0f;
        content.trail = addEmitter(engine, content, trail, glm::vec3(-1.6f, 1.6f, -0.6f));
        content.trailStart = glm::dvec3(-1.6, 1.6, -0.6);
        content.trailEnd = glm::dvec3(1.6, 1.6, -0.6);
        engine.setParticleEmitterTransform(content.trail, rasm::Transform{content.trailEnd, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f)});
        for (const rasm::ParticleEmitterHandle emitter : content.emitters)
        {
            if (!emitter.isValid())
                return false;
        }
        content.eye = glm::vec3(0.0f, 1.4f, 4.2f);
        content.center = glm::vec3(0.0f, 0.6f, 0.0f);
        return addSunsetLight(engine, assets, content, 0.3f, glm::vec3(0.4f, -0.8f, -0.45f), 1.0f);
    }

    // A scene of particles alone, with no entity (a menu background, an effects editor): additive, sorted and weighted
    // emitters over the sky, soft against nothing.
    bool buildParticlesAlone(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        engine.setAnimationTime(0.0);
        rasm::ParticleEmitterDesc fire;
        fire.capacity = 512;
        fire.seed = 21;
        fire.rate = 120.0f;
        fire.shape = rasm::ParticleShape::CONE;
        fire.shapeSize = glm::vec3(0.3f);
        fire.speed = glm::vec2(0.8f, 1.2f);
        fire.lifetime = glm::vec2(0.8f, 1.2f);
        fire.size = glm::vec2(0.3f, 0.5f);
        fire.colors[0] = {.time = 0.0f, .color = glm::vec4(1.0f, 0.6f, 0.2f, 0.0f)};
        fire.colors[1] = {.time = 0.2f, .color = glm::vec4(1.0f, 0.45f, 0.1f, 0.8f)};
        fire.colors[2] = {.time = 1.0f, .color = glm::vec4(0.5f, 0.08f, 0.02f, 0.0f)};
        fire.colorCount = 3;
        fire.intensity = 3.0f;
        addEmitter(engine, content, fire, glm::vec3(-0.8f, 0.0f, 0.0f));
        rasm::ParticleEmitterDesc smoke = fire;
        smoke.seed = 22;
        smoke.blend = rasm::ParticleBlend::SORTED;
        smoke.rate = 30.0f;
        smoke.lifetime = glm::vec2(2.0f, 3.0f);
        smoke.size = glm::vec2(0.5f, 0.7f);
        smoke.colors[0] = {.time = 0.0f, .color = glm::vec4(0.2f, 0.2f, 0.2f, 0.0f)};
        smoke.colors[1] = {.time = 0.2f, .color = glm::vec4(0.25f, 0.24f, 0.23f, 0.6f)};
        smoke.colors[2] = {.time = 1.0f, .color = glm::vec4(0.5f, 0.5f, 0.5f, 0.0f)};
        smoke.intensity = 1.0f;
        addEmitter(engine, content, smoke, glm::vec3(0.0f, 0.2f, 0.0f));
        rasm::ParticleEmitterDesc mist = smoke;
        mist.seed = 23;
        mist.blend = rasm::ParticleBlend::WEIGHTED;
        mist.shape = rasm::ParticleShape::BOX;
        mist.shapeSize = glm::vec3(0.4f, 0.2f, 0.4f);
        mist.speed = glm::vec2(0.05f, 0.1f);
        mist.colors[1] = {.time = 0.3f, .color = glm::vec4(0.6f, 0.4f, 1.0f, 0.4f)};
        addEmitter(engine, content, mist, glm::vec3(0.9f, 0.4f, 0.0f));
        for (const rasm::ParticleEmitterHandle emitter : content.emitters)
        {
            if (!emitter.isValid())
                return false;
        }
        content.eye = glm::vec3(0.0f, 1.0f, 4.0f);
        content.center = glm::vec3(0.0f, 0.8f, 0.0f);
        engine.setSceneEnvironment(content.scene, rasm::SceneEnvironment{.environment = assets.sunset, .intensity = 0.3f, .rotation = ENVIRONMENT_ROTATION});
        return true;
    }

    // The same scene made again, with new emitters in other rows and rings of the pool: its frame must be the same bits.
    bool buildParticlesAgain(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        return buildParticles(engine, assets, content);
    }

    // A decal's box whose -Z face lies on a surface of normal +Z of the rotation, its image's up toward up.
    glm::quat decalFacing(const glm::vec3 &normal, const glm::vec3 &up)
    {
        const glm::vec3 z = glm::normalize(normal);
        const glm::vec3 x = glm::normalize(glm::cross(up, z));
        return glm::quat_cast(glm::mat3(x, glm::cross(z, x), z));
    }

    // Decals on the ground, on two crates (one of them across its corner, so its sides fade by their angle) and over a
    // third crate whose entity takes none (DecalReceive::OFF): an arrow, impacts with normal and ORM maps, a steel plate,
    // a splat over a tint-only square by priority, and a grid seen at a grazing angle.
    bool buildDecals(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        const rasm::Format linear = rasm::Format::R8G8B8A8_UNORM;
        const rasm::TextureHandle arrow = engine.loadTexture("decals/arrow_albedo.png");
        const rasm::TextureHandle impact = engine.loadTexture("decals/impact_albedo.png");
        const rasm::TextureHandle impactNormal = engine.loadTexture("decals/impact_normal.png", linear);
        const rasm::TextureHandle impactOrm = engine.loadTexture("decals/impact_orm.png", linear);
        const rasm::TextureHandle plate = engine.loadTexture("decals/plate_albedo.png");
        const rasm::TextureHandle plateNormal = engine.loadTexture("decals/plate_normal.png", linear);
        const rasm::TextureHandle plateOrm = engine.loadTexture("decals/plate_orm.png", linear);
        const rasm::TextureHandle grid = engine.loadTexture("decals/grid_albedo.png");
        const rasm::TextureHandle splat = engine.loadTexture("decals/splat_albedo.png");
        engine.waitForLoads();

        addGround(engine, assets, content, 20.0f, glm::vec3(0.4f));
        const rasm::MaterialHandle wood = createColorMaterial(engine, glm::vec3(0.55f, 0.38f, 0.22f), 0.7f);
        const rasm::MaterialHandle stone = createColorMaterial(engine, glm::vec3(0.7f, 0.68f, 0.62f), 0.8f);
        addEntity(engine, content, "crate", assets.cube, wood, makeTransform(glm::vec3(-1.1f, 0.4f, -0.3f), 0.8f, 0.5f));
        addEntity(engine, content, "block", assets.cube, stone, rasm::Transform{glm::vec3(0.9f, 0.6f, -0.9f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.4f, 1.2f, 0.4f)});
        const rasm::EntityHandle bare = addEntity(engine, content, "bare", assets.cube, wood, makeTransform(glm::vec3(1.5f, 0.2f, 0.9f), 0.4f, 0.2f));
        engine.setReceivesDecals(bare, rasm::DecalReceive::OFF);

        const glm::vec3 up(0.0f, 1.0f, 0.0f);
        const glm::quat onGround = decalFacing(up, glm::vec3(0.0f, 0.0f, -1.0f));
        const glm::quat onBlock = decalFacing(glm::vec3(0.0f, 0.0f, 1.0f), up);
        const glm::quat crateYaw = glm::angleAxis(0.5f, up);
        auto add = [&](const rasm::DecalDesc &desc)
        {
            const rasm::DecalHandle decal = engine.createDecal(content.scene, desc);
            content.decals.push_back(decal);
            return decal.isValid();
        };
        bool ok = add({.position = glm::dvec3(-0.1, 0.0, 1.0), .rotation = onGround, .halfExtents = glm::vec3(0.35f, 0.7f, 0.2f), .albedo = arrow});
        ok = ok && add({.position = glm::dvec3(0.0, 0.0, -6.0), .rotation = onGround, .halfExtents = glm::vec3(1.5f, 5.0f, 0.2f), .albedo = grid});
        ok = ok && add({.position = glm::dvec3(0.6, 0.6, -0.7), .rotation = onBlock, .halfExtents = glm::vec3(0.4f, 0.4f, 0.2f), .albedo = plate, .normal = plateNormal, .orm = plateOrm});
        ok = ok && add({.position = glm::dvec3(1.3, 0.75, -0.7), .rotation = onBlock, .halfExtents = glm::vec3(0.25f, 0.25f, 0.2f), .albedo = impact, .normal = impactNormal, .orm = impactOrm});
        // The tint alone, under a splat of higher priority; the bare crate stands in both boxes and takes neither.
        ok = ok && add({.position = glm::dvec3(1.3, 0.0, 0.8), .rotation = onGround, .halfExtents = glm::vec3(0.5f, 0.3f, 0.6f), .tint = glm::vec4(0.1f, 0.3f, 0.9f, 1.0f), .opacity = 0.8f});
        ok = ok && add({.position = glm::dvec3(1.5, 0.0, 0.9), .rotation = onGround, .halfExtents = glm::vec3(0.45f, 0.45f, 0.6f), .albedo = splat, .priority = 1});
        // Across the crate's front corner, along the bisector of its two front faces.
        const glm::vec3 corner = glm::vec3(-1.1f, 0.55f, -0.3f) + crateYaw * glm::vec3(0.4f, 0.0f, 0.4f);
        ok = ok && add({.position = glm::dvec3(corner), .rotation = decalFacing(crateYaw * glm::vec3(0.5f, 0.0f, 1.0f), up), .halfExtents = glm::vec3(0.3f, 0.3f, 0.3f), .albedo = impact, .normal = impactNormal, .orm = impactOrm});
        content.eye = glm::vec3(0.2f, 1.6f, 3.6f);
        content.center = glm::vec3(0.1f, 0.3f, -0.6f);
        return ok && addSunsetLight(engine, assets, content, 0.4f, glm::vec3(0.4f, -0.8f, -0.45f), 2.5f);
    }

    // MorphStressTest with fixed weights, set by the application: no clip plays.
    bool buildMorph(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        const rasm::MeshHandle stress = engine.loadGLTF("models/gltf/MorphStressTest/MorphStressTest.glb");
        engine.waitForLoads();
        if (!engine.isLoaded(stress) || engine.getMorphTargetNames(stress).size() != STRESS_TARGETS)
            return false;
        addGround(engine, assets, content, 20.0f, glm::vec3(0.55f));
        const rasm::EntityHandle entity = addModel(engine, content, "MorphStressTest", stress, makeTransform(glm::vec3(0.0f, 0.1f, 0.0f), 1.0f));
        const float weights[STRESS_TARGETS] = {1.0f, 0.5f, 0.0f, 0.75f, 0.25f, 1.0f, 0.0f, 0.6f};
        engine.setMorphWeights(entity, weights, STRESS_TARGETS);
        content.eye = glm::vec3(0.0f, 2.2f, 3.4f);
        content.center = glm::vec3(0.0f, 0.4f, 0.0f);
        return addSunsetLight(engine, assets, content, 0.8f, glm::vec3(0.4f, -0.8f, -0.45f), 3.0f);
    }

    bool buildNodeAnimation(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        const rasm::MeshHandle cube = engine.loadGLTF("models/gltf/AnimatedCube/AnimatedCube.gltf");
        addGround(engine, assets, content, 20.0f, glm::vec3(0.55f));
        engine.playAnimation(addModel(engine, content, "AnimatedCube", cube, makeTransform(glm::vec3(0.0f, 1.2f, 0.0f), 0.8f)), rasm::AnimationPlay{.clip = rasm::ALL_ANIMATION_CLIPS});
        content.eye = glm::vec3(0.0f, 2.4f, 4.6f);
        content.center = glm::vec3(0.0f, 1.0f, 0.0f);
        return cube.isValid() && addSunsetLight(engine, assets, content, 0.8f, glm::vec3(0.4f, -0.8f, -0.45f), 3.0f);
    }

    // A grid of colored point lights over a floor with a few boxes, under a dim moon and no sky.
    bool buildManyLights(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        const rasm::MeshHandle cube = assets.cube;
        addGround(engine, assets, content, 20.0f, glm::vec3(0.6f));
        const rasm::MaterialHandle stone = createColorMaterial(engine, glm::vec3(0.7f), 0.6f);
        for (int x = -2; x <= 2; ++x)
            for (int z = -2; z <= 2; ++z)
                engine.addEntityToScene(content.scene, engine.createEntity("box", cube, stone, makeTransform(glm::vec3(3.2f * static_cast<float>(x), 0.5f, 3.2f * static_cast<float>(z)), 1.0f, 0.3f * static_cast<float>(x + z))));
        const float spacing = 0.5f;
        for (uint32_t i = 0; i < GRID_LIGHTS * GRID_LIGHTS; ++i)
        {
            const glm::vec3 position((static_cast<float>(i % GRID_LIGHTS) - 0.5f * (GRID_LIGHTS - 1)) * spacing, 0.35f, (static_cast<float>(i / GRID_LIGHTS) - 0.5f * (GRID_LIGHTS - 1)) * spacing);
            const rasm::LightHandle light = engine.createLight(rasm::LightType::POINT, getHue(i % 7 + i / GRID_LIGHTS % 5, 12), position, glm::vec3(0.0f), 0.6f, 1.2f);
            engine.addLightToScene(content.scene, light);
        }
        content.sun = engine.createLight(rasm::LightType::DIRECTIONAL, glm::vec3(0.5f, 0.6f, 1.0f), glm::vec3(0.0f), glm::normalize(glm::vec3(0.3f, -1.0f, -0.5f)), 0.15f, 0.0f);
        engine.addLightToScene(content.scene, content.sun);
        content.eye = glm::vec3(0.0f, 9.0f, 12.0f);
        content.center = glm::vec3(0.0f, 0.0f, 0.5f);
        content.fovY = 50.0f;
        return cube.isValid();
    }

    // A spot light and a point light with shadow maps (a cube for the point light) on pillars and boxes, at night.
    bool buildLocalShadows(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        const rasm::MeshHandle cube = assets.cube;
        addGround(engine, assets, content, 20.0f, glm::vec3(0.6f));
        const rasm::MaterialHandle stone = createColorMaterial(engine, glm::vec3(0.75f, 0.7f, 0.65f), 0.7f);
        for (int i = 0; i < 4; ++i)
        {
            const float angle = glm::radians(45.0f + 90.0f * static_cast<float>(i));
            addEntity(engine, content, "pillar", cube, stone, rasm::Transform{glm::vec3(2.0f * std::cos(angle), 1.0f, 2.0f * std::sin(angle)), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(0.4f, 2.0f, 0.4f)});
        }
        addEntity(engine, content, "box", cube, stone, makeTransform(glm::vec3(-4.0f, 0.5f, 1.0f), 1.0f, 0.4f));
        addEntity(engine, content, "box", cube, stone, makeTransform(glm::vec3(4.2f, 0.6f, -0.5f), 1.2f, -0.3f));
        const glm::vec3 lampPosition(-5.0f, 6.0f, 4.0f);
        content.local[0] = engine.createLight(rasm::LightType::SPOT, glm::vec3(1.0f, 0.95f, 0.8f), lampPosition, glm::normalize(glm::vec3(-1.0f, 0.0f, 0.0f) - lampPosition), 80.0f, 30.0f,
                                              glm::radians(16.0f), glm::radians(26.0f));
        content.local[1] = engine.createLight(rasm::LightType::POINT, glm::vec3(1.0f, 0.6f, 0.3f), glm::vec3(0.0f, 1.2f, 0.0f), glm::vec3(0.0f), 40.0f, 10.0f);
        content.localCount = 2;
        addLight(engine, content, content.local[0]);
        addLight(engine, content, content.local[1]);
        content.eye = glm::vec3(1.5f, 5.5f, 9.0f);
        content.center = glm::vec3(0.0f, 0.5f, 0.0f);
        content.fovY = 50.0f;
        return cube.isValid() && content.local[0].isValid() && content.local[1].isValid();
    }

    // local_shadows' scene under lights with a size, and a moon with one: a narrow edge where a caster stands, a wide one
    // where its shadow ends.
    bool buildSoftShadows(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        const bool built = buildLocalShadows(engine, assets, content);
        content.sun = engine.createLight(rasm::LightType::DIRECTIONAL, glm::vec3(0.6f, 0.7f, 1.0f), glm::vec3(0.0f), glm::normalize(glm::vec3(-0.6f, -0.7f, -0.4f)), 1.0f);
        addLight(engine, content, content.sun);
        content.sunSize = glm::radians(5.0f);
        content.localSizes[0] = 0.4f;
        content.localSizes[1] = 0.2f;
        return built && content.sun.isValid();
    }

    // local_shadows' scene and a moon with a size that gives no light: the soft shadows' shaders draw the same picture.
    bool buildSoftNowhere(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        const bool built = buildLocalShadows(engine, assets, content);
        content.sun = engine.createLight(rasm::LightType::DIRECTIONAL, glm::vec3(1.0f), glm::vec3(0.0f), glm::normalize(glm::vec3(-0.6f, -0.7f, -0.4f)), 0.0f);
        addLight(engine, content, content.sun);
        content.sunSize = glm::radians(5.0f);
        return built && content.sun.isValid();
    }

    // The sun straight above, so it sees every wall exactly from its edge, and walls whose normal map leans up, so they
    // catch its light: the one under the roof is dark. The one in the open also has a lamp nearly above it and a lantern
    // near the ground. Nothing stands between them, so it is lit down to the ground, and the ground up to it.
    bool buildSoftCorners(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        const rasm::TextureHandle leaning = engine.createTexture({.name = "leaning normal", .width = 1, .height = 1, .format = rasm::Format::R8G8B8A8_UNORM});
        const std::array<uint8_t, 4> texel = {218, 128, 218, 255};
        const bool filled = leaning.isValid() && engine.getRenderContext().fillTexture(leaning, texel.data());
        addGround(engine, assets, content, 20.0f, glm::vec3(0.6f));
        const rasm::MaterialHandle stone = createColorMaterial(engine, glm::vec3(0.75f, 0.7f, 0.65f), 0.7f);
        const rasm::MaterialHandle wall = createColorMaterial(engine, glm::vec3(0.75f, 0.7f, 0.65f), 0.7f);
        rasm::Material values = engine.getMaterial(wall);
        values.textures[static_cast<uint32_t>(rasm::PbrSlot::NORMAL)] = leaning;
        engine.updateMaterial(wall, values);
        const glm::quat straight(1.0f, 0.0f, 0.0f, 0.0f);
        addEntity(engine, content, "open wall", assets.cube, wall, rasm::Transform{glm::vec3(-2.0f, 1.0f, 0.0f), straight, glm::vec3(3.0f, 2.0f, 0.5f)});
        addEntity(engine, content, "covered wall", assets.cube, wall, rasm::Transform{glm::vec3(2.0f, 1.0f, 0.0f), straight, glm::vec3(3.0f, 2.0f, 0.5f)});
        addEntity(engine, content, "roof", assets.cube, stone, rasm::Transform{glm::vec3(2.0f, 2.4f, 0.5f), straight, glm::vec3(3.4f, 0.1f, 2.5f)});
        content.sun = engine.createLight(rasm::LightType::DIRECTIONAL, glm::vec3(1.0f), glm::vec3(0.0f), glm::vec3(0.0f, -1.0f, 0.0f), 1.0f);
        addLight(engine, content, content.sun);
        content.sunSize = glm::radians(1.0f);
        const glm::vec3 lampPosition(-2.0f, 8.0f, 1.5f);
        content.local[0] = engine.createLight(rasm::LightType::SPOT, glm::vec3(0.3f, 0.5f, 1.0f), lampPosition, glm::normalize(glm::vec3(-2.0f, 0.0f, 0.4f) - lampPosition), 150.0f, 30.0f,
                                              glm::radians(9.0f), glm::radians(12.0f));
        content.local[1] = engine.createLight(rasm::LightType::POINT, glm::vec3(1.0f, 0.6f, 0.3f), glm::vec3(-3.2f, 0.3f, 3.2f), glm::vec3(0.0f), 12.0f, 4.2f);
        content.localCount = 2;
        addLight(engine, content, content.local[0]);
        addLight(engine, content, content.local[1]);
        content.localSizes[0] = 0.2f;
        content.localSizes[1] = 0.1f;
        content.eye = glm::vec3(0.0f, 2.6f, 7.0f);
        content.center = glm::vec3(0.0f, 0.9f, 0.0f);
        content.fovY = 50.0f;
        return filled && content.sun.isValid();
    }

    // local_shadows' scene, whose shapes are all flat, without a normal on any vertex: the same image.
    bool buildFlatNormals(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        Assets bare = assets;
        bare.cube = createCube(engine, false);
        return buildLocalShadows(engine, bare, content);
    }

    // Every pair of wrap modes (B29), and a normal map under a texture transform with and without tangents (D26), lit from
    // the upper left.
    bool buildTextureSettings(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        const rasm::MeshHandle quads = engine.loadGLTF("models/gltf/TextureSettings/TextureSettings.gltf");
        addModel(engine, content, "TextureSettings", quads, rasm::Transform{});
        content.eye = glm::vec3(-0.2f, 0.0f, 5.2f);
        content.center = glm::vec3(-0.2f, 0.0f, 0.0f);
        content.fovY = 40.0f;
        return quads.isValid() && addSunsetLight(engine, assets, content, 0.3f, glm::vec3(0.6f, -0.6f, -0.5f), 3.0f);
    }

    // FlightHelmet's textures are KTX2 (Basis), transcoded to the best block format the device samples.
    bool buildKtx2(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        const rasm::MeshHandle helmet = engine.loadGLTF("models/gltf/FlightHelmet/FlightHelmet.gltf");
        addGround(engine, assets, content, 20.0f, glm::vec3(0.5f));
        addModel(engine, content, "FlightHelmet", helmet, makeTransform(glm::vec3(0.0f), 2.0f, glm::radians(20.0f)));
        content.eye = glm::vec3(0.0f, 1.0f, 2.4f);
        content.center = glm::vec3(0.0f, 0.65f, 0.0f);
        return helmet.isValid() && addSunsetLight(engine, assets, content, 1.0f, glm::vec3(0.45f, -0.75f, -0.5f), 3.0f);
    }

    bool buildMaterials(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        const rasm::MeshHandle transforms = engine.loadGLTF("models/gltf/TextureTransformTest/TextureTransformTest.gltf");
        const rasm::MeshHandle colors = engine.loadGLTF("models/gltf/VertexColorTest/VertexColorTest.glb");
        const rasm::MeshHandle lantern = engine.loadGLTF("models/gltf/LanternQuantized/Lantern.gltf");
        addGround(engine, assets, content, 20.0f, glm::vec3(0.5f));
        addModel(engine, content, "texture transforms", transforms, makeTransform(glm::vec3(-2.6f, 1.4f, 0.0f), 1.0f));
        addModel(engine, content, "vertex colors", colors, makeTransform(glm::vec3(0.8f, 1.0f, 0.0f), 0.9f));
        addModel(engine, content, "lantern", lantern, makeTransform(glm::vec3(3.4f, 0.0f, -0.5f), 0.12f, -0.5f));
        content.eye = glm::vec3(0.3f, 2.6f, 9.0f);
        content.center = glm::vec3(0.3f, 1.6f, 0.0f);
        return transforms.isValid() && colors.isValid() && lantern.isValid() && addSunsetLight(engine, assets, content, 1.0f, glm::vec3(0.45f, -0.75f, -0.5f), 3.0f);
    }

    // Split screen, a map over it and a view texture on a screen in the scene (Engine::render): the helmet from the
    // test's camera on the left and from the side on the right, the map in the top-right corner, and a security camera
    // drawn into a view texture first, which the screen behind the helmet glows with.
    bool buildViews(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        const rasm::MeshHandle helmet = engine.loadGLTF("models/gltf/DamagedHelmet/DamagedHelmet.gltf");
        addGround(engine, assets, content, 8.0f, glm::vec3(0.5f));
        addModel(engine, content, "helmet", helmet, makeTransform(glm::vec3(0.0f, 1.0f, 0.0f), 1.0f));
        for (uint32_t i = 0; i < 4; ++i)
        {
            const float angle = glm::radians(45.0f + 90.0f * static_cast<float>(i));
            engine.addEntityToScene(content.scene, engine.createEntity("box", assets.cube, createColorMaterial(engine, getHue(i, 4), 0.5f),
                                                                       makeTransform(glm::vec3(4.0f * std::cos(angle), 0.6f, 4.0f * std::sin(angle)), 1.2f)));
        }
        content.viewTexture = engine.createRenderTarget({.name = "screen", .width = 192, .height = 108, .colorFormats = {rasm::Format::R8G8B8A8_SRGB}});
        if (!content.viewTexture.isValid())
            return false;
        const rasm::MaterialHandle screen = createColorMaterial(engine, glm::vec3(0.02f), 0.3f);
        rasm::Material values = engine.getMaterial(screen);
        values.textures[static_cast<uint32_t>(rasm::PbrSlot::EMISSIVE)] = engine.getRenderContext().getRenderTargetTexture(content.viewTexture);
        for (uint32_t i = 0; i < 3; ++i)
            values.params[static_cast<uint32_t>(rasm::PbrParam::EMISSIVE_FACTOR) + i] = 1.0f;
        values.params[static_cast<uint32_t>(rasm::PbrParam::EMISSIVE_STRENGTH)] = 1.0f;
        engine.updateMaterial(screen, values);
        engine.addEntityToScene(content.scene, engine.createEntity("screen", assets.cube, screen,
                                                                   rasm::Transform{glm::vec3(0.0f, 1.8f, -2.5f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(3.2f, 1.8f, 0.05f)}));
        content.eye = glm::vec3(0.0f, 2.0f, 6.0f);
        content.center = glm::vec3(0.0f, 1.2f, 0.0f);

        const rasm::CameraProjection perspective = {.type = rasm::CameraProjection::Type::PERSPECTIVE, .perspective{.fovY = 45.0f, .aspect = 16.0f / 9.0f, .nearZ = 0.1f}};
        const glm::vec3 target(0.0f, 1.0f, 0.0f);
        const glm::vec3 sideEye(6.0f, 2.5f, 1.5f);
        const glm::vec3 securityEye(4.5f, 3.0f, 4.5f);
        const glm::vec3 up(0.0f, 1.0f, 0.0f);
        content.side = engine.createCamera(perspective, rasm::Transform{sideEye, glm::quatLookAt(glm::normalize(target - sideEye), up), glm::vec3(1.0f)});
        content.security = engine.createCamera(perspective, rasm::Transform{securityEye, glm::quatLookAt(glm::normalize(target - securityEye), up), glm::vec3(1.0f)});
        content.map = engine.createCamera(rasm::CameraProjection{.type = rasm::CameraProjection::Type::ORTHOGRAPHIC,
                                                                 .orthographic{.left = -8.0f, .right = 8.0f, .bottom = -8.0f, .top = 8.0f, .nearZ = 0.1f, .farZ = 40.0f}},
                                          rasm::Transform{glm::vec3(0.0f, 20.0f, 0.0f), glm::angleAxis(glm::radians(-90.0f), glm::vec3(1.0f, 0.0f, 0.0f)), glm::vec3(1.0f)});
        for (const rasm::CameraHandle camera : {content.side, content.security, content.map})
        {
            engine.setCameraController(camera, rasm::CameraController{.type = rasm::CameraController::Type::NONE});
            engine.addCameraToScene(content.scene, camera);
        }
        content.window = engine.addWindow({.width = 256, .height = 144});
        return helmet.isValid() && content.side.isValid() && content.security.isValid() && content.map.isValid() && content.window.isValid() &&
               addSunsetLight(engine, assets, content, 1.0f, glm::vec3(0.6f, -1.0f, -0.35f), 3.0f);
    }

    // A quadtree of boxes drawn by a TileStreamer: the root, its four children, and the first child's four children. The
    // cut wants the grandchildren, two children and a building on the fourth child, whose refinement is ADD, so it stays
    // drawn under the building. Drawn: the four grandchildren, three children and the building; not the root, nor the
    // first child, which its children replace. The boxes are the shared cube with a material of their own each.
    bool buildTiles(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        content.tiles = std::make_shared<rasm::TileStreamer>(engine, content.scene, rasm::TileStreamerConfig{.maxLoadsPerFrame = 64, .maxLoadsInFlight = 64});
        auto add = [&](rasm::TileHandle parent, const glm::vec3 &center, float size, float height, uint32_t level, rasm::TileRefine refine)
        {
            const rasm::TileHandle tile = content.tiles->createTile({.parent = parent,
                                                                     .center = glm::dvec3(center),
                                                                     .radius = 0.75 * size + height,
                                                                     .geometricError = level < 2 ? 0.5 * size : 0.0,
                                                                     .refine = refine});
            content.tileBoxes.push_back({.tile = tile, .transform = rasm::Transform{center, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(0.94f * size, height, 0.94f * size)}, .color = getHue(level, 3)});
            return tile;
        };
        const rasm::TileHandle root = add({}, glm::vec3(0.0f, -0.1f, 0.0f), 8.0f, 0.2f, 0, rasm::TileRefine::REPLACE);
        rasm::TileHandle children[4];
        for (int32_t i = 0; i < 4; ++i)
            children[i] = add(root, glm::vec3(i % 2 == 0 ? -2.0f : 2.0f, -0.1f, i < 2 ? -2.0f : 2.0f), 4.0f, 0.2f, 1, i == 3 ? rasm::TileRefine::ADD : rasm::TileRefine::REPLACE);
        for (int32_t i = 0; i < 4; ++i)
            content.cut.push_back(add(children[0], glm::vec3(i % 2 == 0 ? -3.0f : -1.0f, -0.1f, i < 2 ? -3.0f : -1.0f), 2.0f, 0.2f, 2, rasm::TileRefine::REPLACE));
        content.cut.push_back(children[1]);
        content.cut.push_back(children[2]);
        content.cut.push_back(add(children[3], glm::vec3(2.0f, 1.0f, 2.0f), 1.0f, 2.0f, 2, rasm::TileRefine::REPLACE));
        content.coarseScene = engine.createScene();
        if (!content.tiles->addScene(content.coarseScene))
            return false;
        content.eye = glm::vec3(0.0f, 9.0f, 10.0f);
        content.center = glm::vec3(0.0f, 0.0f, 0.5f);
        content.fovY = 45.0f;
        return assets.cube.isValid() && addSunsetLight(engine, assets, content, 1.0f, glm::vec3(0.45f, -0.75f, -0.5f), 3.0f);
    }

    // A terrain tile of cells x cells over [x0, x0 + size] x [z0, z0 + size]: heights on the world's grid of 1/64 m, so
    // neighbours share bit-equal edges and border samples, and an image of rings whose colour is the tile's level. It
    // returns the tile and its samples, to drape vectors on.
    DrapeTile addTerrainTile(rasm::Engine &engine, Content &content, double x0, double z0, double size, uint32_t cells, const glm::vec3 &tint)
    {
        constexpr double STEP = 1.0 / 64.0;
        const uint32_t width = cells + 3;
        const double cell = size / cells;
        std::vector<int64_t> steps(static_cast<size_t>(width) * width);
        int64_t lowest = INT64_MAX;
        int64_t highest = INT64_MIN;
        for (uint32_t j = 0; j < width; ++j)
        {
            for (uint32_t i = 0; i < width; ++i)
            {
                const double x = x0 + (static_cast<double>(i) - 1.0) * cell;
                const double z = z0 + (static_cast<double>(j) - 1.0) * cell;
                const double height = 1.6 * std::sin(x * 0.45) * std::cos(z * 0.35) + 0.5 * std::sin(x * 1.3 + z * 0.9);
                steps[static_cast<size_t>(j) * width + i] = std::llround(height / STEP);
                lowest = std::min(lowest, steps[static_cast<size_t>(j) * width + i]);
                highest = std::max(highest, steps[static_cast<size_t>(j) * width + i]);
            }
        }
        std::vector<uint16_t> samples(steps.size());
        for (size_t k = 0; k < steps.size(); ++k)
            samples[k] = static_cast<uint16_t>(steps[k] - lowest);
        const rasm::TextureHandle heights = engine.createTexture({.name = "terrain heights", .width = width, .height = width, .format = rasm::Format::R16_UNORM, .usage = rasm::TextureUsage::SAMPLED});
        engine.getRenderContext().fillTexture(heights, samples.data());
        // Rings around the world's origin, so lines that run across tiles show a seam if there is one.
        constexpr uint32_t IMAGE = 64;
        std::vector<uint8_t> pixels(IMAGE * IMAGE * 4);
        for (uint32_t j = 0; j < IMAGE; ++j)
        {
            for (uint32_t i = 0; i < IMAGE; ++i)
            {
                const double x = x0 + size * (i + 0.5) / IMAGE;
                const double z = z0 + size * (j + 0.5) / IMAGE;
                const float ring = 0.65f + 0.35f * static_cast<float>(std::cos(std::sqrt(x * x + z * z) * 2.0));
                const glm::vec3 color = tint * ring;
                for (uint32_t c = 0; c < 3; ++c)
                    pixels[(j * IMAGE + i) * 4 + c] = static_cast<uint8_t>(255.0f * glm::clamp(color[c], 0.0f, 1.0f));
                pixels[(j * IMAGE + i) * 4 + 3] = 255;
            }
        }
        const rasm::TextureHandle imagery = engine.createTexture({.name = "terrain imagery", .width = IMAGE, .height = IMAGE, .format = rasm::Format::R8G8B8A8_SRGB, .usage = rasm::TextureUsage::SAMPLED});
        engine.getRenderContext().fillTexture(imagery, pixels.data());
        DrapeTile drape = {.desc = {.center = glm::dvec3(x0 + 0.5 * size, 0.0, z0 + 0.5 * size),
                                    .size = size,
                                    .terrain = {.heights = heights,
                                                .heightScale = static_cast<float>(STEP),
                                                .heightOffset = static_cast<float>(static_cast<double>(lowest) * STEP),
                                                .minHeight = static_cast<float>(static_cast<double>(lowest) * STEP),
                                                .maxHeight = static_cast<float>(static_cast<double>(highest) * STEP),
                                                .skirt = static_cast<float>(0.1 * size)},
                                    .imagery = imagery},
                           .samples = std::move(samples)};
        const rasm::TerrainTile tile = engine.createTerrainTile(drape.desc);
        engine.addEntityToScene(content.scene, tile.entity);
        content.entities.push_back(tile.entity);
        return drape;
    }

    // Terrain of two levels side by side: three tiles of 8 m with 16 cells, and four of 4 m in the fourth quarter, so the
    // levels meet along two edges (T-junctions the skirts hide). The sun's shadows fall across the tiles.
    bool buildTerrain(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        for (int32_t i = 0; i < 3; ++i)
            addTerrainTile(engine, content, i % 2 == 0 ? -8.0 : 0.0, i < 2 ? -8.0 : 0.0, 8.0, 16, glm::vec3(0.55f, 0.75f, 0.45f));
        for (int32_t i = 0; i < 4; ++i)
            addTerrainTile(engine, content, i % 2 == 0 ? 0.0 : 4.0, i < 2 ? 0.0 : 4.0, 4.0, 16, glm::vec3(0.75f, 0.65f, 0.45f));
        content.eye = glm::vec3(-6.0f, 7.0f, 11.0f);
        content.center = glm::vec3(1.0f, 0.0f, 0.0f);
        content.fovY = 50.0f;
        return addSunsetLight(engine, assets, content, 0.6f, glm::vec3(0.7f, -0.3f, -0.3f), 3.0f);
    }

    rasm::MaterialHandle createVectorMaterial(rasm::Engine &engine, const rasm::VectorMaterial &style)
    {
        const rasm::MaterialHandle material = engine.createMaterial(rasm::MaterialType::VECTOR);
        rasm::Material values = engine.getMaterial(material);
        values.vector = style;
        engine.updateMaterial(material, values);
        return material;
    }

    void addVectorEntity(rasm::Engine &engine, Content &content, rasm::VectorGeometry geometry, rasm::MaterialHandle material)
    {
        addEntity(engine, content, "vectors", engine.createMesh(rasm::buildVectorMesh(std::move(geometry))), material, rasm::Transform{});
    }

    // Vector features on a flat ground: three zigzags with round, miter and bevel joins and round, square and butt caps,
    // outlined; a dashed line, a line 0.3 px wide (it keeps one pixel and fades), a line in metres on the ground's plane, a
    // see-through polygon with a hole under the lines (its draw order is lower), points with a ring, a box with a line
    // behind it (hidden) and an overlay line (over it), and a short line with 120 px round caps just past the left edge,
    // whose anchors are off screen: culling's pad must keep it.
    bool buildVectors(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        addGround(engine, assets, content, 8.0f, glm::vec3(0.75f, 0.74f, 0.7f));
        const glm::dvec3 origin(0.0);
        const rasm::MaterialHandle zigzag = createVectorMaterial(engine, {.color = glm::vec4(1.0f, 0.6f, 0.15f, 1.0f), .width = 14.0f, .outlineColor = glm::vec4(0.3f, 0.15f, 0.05f, 1.0f), .outlineWidth = 3.0f});
        rasm::VectorGeometry zigzags;
        const rasm::LineJoin joins[3] = {rasm::LineJoin::ROUND, rasm::LineJoin::MITER, rasm::LineJoin::BEVEL};
        const rasm::LineCap caps[3] = {rasm::LineCap::ROUND, rasm::LineCap::SQUARE, rasm::LineCap::BUTT};
        for (uint32_t i = 0; i < 3; ++i)
        {
            const double z = -2.2 + 1.1 * i;
            const glm::dvec3 points[4] = {{-3.6, 0.0, z}, {-2.8, 0.0, z + 0.7}, {-2.0, 0.0, z}, {-1.0, 0.0, z + 0.5}};
            const uint32_t size = 4;
            rasm::addVectorLines(zigzags, origin, points, &size, 1, {.join = joins[i], .cap = caps[i]});
        }
        addVectorEntity(engine, content, std::move(zigzags), zigzag);

        rasm::VectorGeometry dashed;
        std::vector<glm::dvec3> wave;
        for (int32_t k = 0; k <= 40; ++k)
            wave.push_back({0.2 + 0.09 * k, 0.0, -2.0 + 0.25 * std::sin(0.4 * k)});
        const auto waveSize = static_cast<uint32_t>(wave.size());
        rasm::addVectorLines(dashed, origin, wave.data(), &waveSize, 1);
        addVectorEntity(engine, content, std::move(dashed), createVectorMaterial(engine, {.color = glm::vec4(0.1f, 0.1f, 0.1f, 1.0f), .width = 4.0f, .dashLength = 12.0f, .gapLength = 8.0f}));

        rasm::VectorGeometry thin;
        const glm::dvec3 thinPoints[2] = {{0.2, 0.0, -1.2}, {3.8, 0.0, -0.9}};
        const uint32_t two = 2;
        rasm::addVectorLines(thin, origin, thinPoints, &two, 1);
        addVectorEntity(engine, content, std::move(thin), createVectorMaterial(engine, {.color = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f), .width = 0.3f}));

        rasm::VectorGeometry metres;
        const glm::dvec3 metrePoints[3] = {{0.2, 0.0, -0.4}, {2.0, 0.0, 0.1}, {3.8, 0.0, -0.4}};
        const uint32_t three = 3;
        rasm::addVectorLines(metres, origin, metrePoints, &three, 1, {.join = rasm::LineJoin::MITER});
        addVectorEntity(engine, content, std::move(metres),
                        createVectorMaterial(engine, {.color = glm::vec4(0.2f, 0.5f, 0.2f, 1.0f), .width = 0.2f, .widthUnit = rasm::VectorUnit::METRES, .facing = rasm::VectorFacing::GROUND}));

        rasm::VectorGeometry polygon;
        const glm::dvec3 rings[8] = {{0.4, 0.0, -2.6}, {2.6, 0.0, -2.6}, {2.6, 0.0, -0.8}, {0.4, 0.0, -0.8}, {1.2, 0.0, -2.0}, {1.8, 0.0, -2.0}, {1.8, 0.0, -1.4}, {1.2, 0.0, -1.4}};
        const uint32_t ringSizes[2] = {4, 4};
        const uint32_t ringCount = 2;
        rasm::addVectorPolygons(polygon, origin, rings, ringSizes, &ringCount, 1);
        addVectorEntity(engine, content, std::move(polygon), createVectorMaterial(engine, {.color = glm::vec4(0.2f, 0.4f, 0.9f, 0.6f), .drawOrder = -5}));

        rasm::VectorGeometry points;
        glm::dvec3 places[5];
        for (int32_t k = 0; k < 5; ++k)
            places[k] = {-3.2 + 1.6 * k, 0.0, 1.6};
        rasm::addVectorPoints(points, origin, places, 5);
        addVectorEntity(engine, content, std::move(points),
                        createVectorMaterial(engine, {.color = glm::vec4(0.85f, 0.1f, 0.2f, 1.0f), .width = 16.0f, .outlineColor = glm::vec4(1.0f), .outlineWidth = 3.0f, .drawOrder = 5}));

        addEntity(engine, content, "box", assets.cube, createColorMaterial(engine, glm::vec3(0.5f, 0.5f, 0.55f), 0.6f),
                  rasm::Transform{glm::vec3(1.2f, 0.35f, 0.9f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(0.7f)});
        rasm::VectorGeometry behind;
        const glm::dvec3 behindPoints[2] = {{0.2, 0.0, 0.5}, {2.4, 0.0, 0.5}};
        rasm::addVectorLines(behind, origin, behindPoints, &two, 1);
        addVectorEntity(engine, content, std::move(behind), createVectorMaterial(engine, {.color = glm::vec4(0.1f, 0.6f, 0.6f, 1.0f), .width = 6.0f}));
        rasm::VectorGeometry over;
        const glm::dvec3 overPoints[2] = {{0.2, 0.0, 0.2}, {2.4, 0.0, 0.2}};
        rasm::addVectorLines(over, origin, overPoints, &two, 1);
        addVectorEntity(engine, content, std::move(over), createVectorMaterial(engine, {.color = glm::vec4(0.7f, 0.1f, 0.8f, 1.0f), .width = 6.0f, .drawOrder = 20, .depth = rasm::VectorDepth::OVERLAY}));

        rasm::VectorGeometry edge;
        const glm::dvec3 edgePoints[2] = {{-5.55, 0.0, 0.0}, {-5.55, 0.0, 0.05}};
        rasm::addVectorLines(edge, origin, edgePoints, &two, 1, {.cap = rasm::LineCap::ROUND});
        addVectorEntity(engine, content, std::move(edge), createVectorMaterial(engine, {.color = glm::vec4(0.1f, 0.3f, 0.9f, 1.0f), .width = 120.0f}));

        content.eye = glm::vec3(0.0f, 4.0f, 5.5f);
        content.center = glm::vec3(0.0f, 0.0f, -0.3f);
        content.fovY = 45.0f;
        return assets.cube.isValid() && addSunsetLight(engine, assets, content, 0.8f, glm::vec3(0.4f, -0.8f, -0.3f), 2.5f);
    }

    // Labels from Roboto's distance atlas: places with a point each and their names beside them (UTF-8 past ASCII), two
    // names over each other where the higher priority wins, two lines, light text with a dark halo, names in metres on
    // the ground that shrink with distance, a name over a box and one behind it that the box hides by depth.
    bool buildLabels(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        addGround(engine, assets, content, 8.0f, glm::vec3(0.75f, 0.74f, 0.7f));
        rasm::FontAtlas atlas;
        if (!engine.loadFont("fonts/Roboto-Medium.ttf", atlas))
            return false;
        const rasm::FontHandle font = engine.createFont(atlas);
        const glm::dvec3 origin(0.0);
        const rasm::MaterialHandle text =
            createVectorMaterial(engine, {.color = glm::vec4(0.12f, 0.1f, 0.08f, 1.0f), .width = 14.0f, .outlineColor = glm::vec4(1.0f), .outlineWidth = 2.0f, .drawOrder = 40, .font = font});

        rasm::VectorGeometry points;
        rasm::VectorGeometry names;
        const char *placeNames[4] = {"Caf\u00E9 Ost", "Stra\u00DFe 2", "\u00C5lesund", "AVA Tower"};
        rasm::LabelDesc labels[4];
        glm::dvec3 places[4];
        for (int32_t k = 0; k < 4; ++k)
        {
            places[k] = {-3.4 + 1.9 * k, 0.0, 1.5};
            labels[k] = {.position = places[k], .text = placeNames[k], .priority = 1.0f, .anchor = rasm::LabelAnchor::LEFT, .offset = glm::vec2(0.2f, 0.0f)};
        }
        rasm::addVectorPoints(points, origin, places, 4);
        rasm::addVectorLabels(names, origin, atlas, labels, 4);
        addVectorEntity(engine, content, std::move(points),
                        createVectorMaterial(engine, {.color = glm::vec4(0.85f, 0.1f, 0.2f, 1.0f), .width = 10.0f, .outlineColor = glm::vec4(1.0f), .outlineWidth = 2.0f, .drawOrder = 5}));
        // Over each other: the higher priority is placed, the other hidden.
        const rasm::LabelDesc overlap[3] = {{.position = {-0.6, 0.0, -0.8}, .text = "Old Town", .priority = 1.0f},
                                            {.position = {-0.4, 0.0, -0.75}, .text = "Harbour", .priority = 5.0f},
                                            {.position = {-3.2, 0.0, -0.6}, .text = "Two lines\nof text", .priority = 2.0f}};
        rasm::addVectorLabels(names, origin, atlas, overlap, 3);
        addVectorEntity(engine, content, std::move(names), text);

        rasm::VectorGeometry night;
        const rasm::LabelDesc nightLabel = {.position = {2.6, 0.0, -0.4}, .text = "Night", .priority = 3.0f};
        rasm::addVectorLabels(night, origin, atlas, &nightLabel, 1);
        addVectorEntity(engine, content, std::move(night),
                        createVectorMaterial(engine, {.color = glm::vec4(1.0f, 0.95f, 0.6f, 1.0f), .width = 20.0f, .outlineColor = glm::vec4(0.05f, 0.05f, 0.15f, 1.0f), .outlineWidth = 3.0f, .drawOrder = 40, .font = font}));

        rasm::VectorGeometry metres;
        const rasm::LabelDesc metreLabels[2] = {{.position = {-1.5, 0.0, -3.5}, .text = "Far"}, {.position = {-1.2, 0.0, 0.5}, .text = "Near"}};
        rasm::addVectorLabels(metres, origin, atlas, metreLabels, 2);
        addVectorEntity(engine, content, std::move(metres),
                        createVectorMaterial(engine, {.color = glm::vec4(0.2f, 0.25f, 0.6f, 1.0f), .width = 0.3f, .widthUnit = rasm::VectorUnit::METRES, .outlineColor = glm::vec4(1.0f), .outlineWidth = 0.03f, .drawOrder = 30, .font = font}));

        addEntity(engine, content, "box", assets.cube, createColorMaterial(engine, glm::vec3(0.5f, 0.5f, 0.55f), 0.6f),
                  rasm::Transform{glm::vec3(1.4f, 0.4f, -1.2f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(0.8f)});
        rasm::VectorGeometry box;
        const rasm::LabelDesc boxLabels[2] = {{.position = {1.4, 0.81, -1.2}, .text = "On top", .anchor = rasm::LabelAnchor::BOTTOM}, {.position = {1.4, 0.0, -2.1}, .text = "Behind the box"}};
        rasm::addVectorLabels(box, origin, atlas, boxLabels, 2);
        addVectorEntity(engine, content, std::move(box), text);

        content.eye = glm::vec3(0.0f, 4.0f, 5.5f);
        content.center = glm::vec3(0.0f, 0.0f, -0.6f);
        content.fovY = 45.0f;
        return assets.cube.isValid() && font.isValid() && addSunsetLight(engine, assets, content, 0.8f, glm::vec3(0.4f, -0.8f, -0.3f), 2.5f);
    }

    // Roads and labels on hills (B35, B36): a road 1.2 m wide on cells of 0.5 m, draped across its whole width
    // (LineShape::drapeWidth), so no hill beside its middle covers its edges; a road 5 px wide on the ground's plane,
    // draped along its middle; names on the slopes, which the hills beside their anchors never cut; a post across a
    // name, which stays whole over it; and a name behind a box, hidden whole.
    bool buildDraped(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        const DrapeTile tile = addTerrainTile(engine, content, -4.0, -4.0, 8.0, 16, glm::vec3(0.55f, 0.75f, 0.45f));
        const rasm::TerrainHeights heights = {.unorm16 = tile.samples.data(), .width = 19};
        const rasm::VectorPlacement drape = {.drapeTile = &tile.desc, .drapeHeights = heights};
        const glm::dvec3 origin(0.0);
        auto ground = [&](double x, double z)
        { return rasm::getTerrainPosition(tile.desc, heights, x / tile.desc.size + 0.5, z / tile.desc.size + 0.5); };

        std::vector<glm::dvec3> road;
        std::vector<glm::dvec3> lane;
        for (int32_t k = 0; k <= 36; ++k)
        {
            road.push_back({-3.6 + 0.2 * k, 0.0, 0.6 + 0.9 * std::sin(0.25 * k)});
            lane.push_back({-3.6 + 0.2 * k, 0.0, -2.4 + 0.4 * std::cos(0.3 * k)});
        }
        const auto count = static_cast<uint32_t>(road.size());
        rasm::VectorGeometry roads;
        rasm::addVectorLines(roads, origin, road.data(), &count, 1, {.drapeWidth = 1.2f}, drape);
        addVectorEntity(engine, content, std::move(roads),
                        createVectorMaterial(engine, {.color = glm::vec4(0.3f, 0.3f, 0.32f, 1.0f), .width = 1.2f, .widthUnit = rasm::VectorUnit::METRES, .facing = rasm::VectorFacing::GROUND, .outlineColor = glm::vec4(0.95f, 0.9f, 0.6f, 1.0f), .outlineWidth = 0.15f}));
        rasm::VectorGeometry lanes;
        rasm::addVectorLines(lanes, origin, lane.data(), &count, 1, {}, drape);
        addVectorEntity(engine, content, std::move(lanes), createVectorMaterial(engine, {.color = glm::vec4(0.75f, 0.2f, 0.15f, 1.0f), .width = 5.0f, .facing = rasm::VectorFacing::GROUND}));

        rasm::FontAtlas atlas;
        if (!engine.loadFont("fonts/Roboto-Medium.ttf", atlas))
            return false;
        const rasm::FontHandle font = engine.createFont(atlas);
        addEntity(engine, content, "post", assets.cube, createColorMaterial(engine, glm::vec3(0.35f, 0.3f, 0.3f), 0.6f),
                  rasm::Transform{ground(1.7, -0.6) + glm::dvec3(0.0, 0.6, 0.0), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(0.08f, 1.2f, 0.08f)});
        addEntity(engine, content, "box", assets.cube, createColorMaterial(engine, glm::vec3(0.5f, 0.5f, 0.55f), 0.6f),
                  rasm::Transform{ground(-1.8, -0.7) + glm::dvec3(0.0, 0.6, 0.0), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(0.9f, 1.6f, 0.9f)});
        const rasm::LabelDesc labels[4] = {{.position = ground(-2.6, 2.6), .text = "West Slope", .priority = 1.0f},
                                           {.position = ground(2.6, 2.4), .text = "Ridge Road", .priority = 1.0f},
                                           {.position = ground(1.4, -1.5), .text = "Across a post", .priority = 1.0f},
                                           {.position = ground(-1.8, -1.4), .text = "Behind the box", .priority = 1.0f}};
        rasm::VectorGeometry names;
        rasm::addVectorLabels(names, origin, atlas, labels, 4);
        addVectorEntity(engine, content, std::move(names),
                        createVectorMaterial(engine, {.color = glm::vec4(0.12f, 0.1f, 0.08f, 1.0f), .width = 16.0f, .outlineColor = glm::vec4(1.0f), .outlineWidth = 2.0f, .drawOrder = 40, .font = font}));

        content.eye = glm::vec3(-1.0f, 5.5f, 7.5f);
        content.center = glm::vec3(0.0f, 0.0f, 0.0f);
        content.fovY = 50.0f;
        return assets.cube.isValid() && font.isValid() && addSunsetLight(engine, assets, content, 0.8f, glm::vec3(0.4f, -0.8f, -0.3f), 2.5f);
    }

    // What the picking tests pick: a ground and a box (planes, so the positions are exact), a terrain tile, CesiumMan
    // (skinned, posed on the GPU), a line, a label, a see-through polygon and an overlay line over the box.
    bool buildPicking(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        addGround(engine, assets, content, 8.0f, glm::vec3(0.75f, 0.74f, 0.7f));
        const rasm::EntityHandle ground = content.entities.back();
        addTerrainTile(engine, content, 2.0, -4.0, 4.0, 16, glm::vec3(0.55f, 0.75f, 0.45f));
        const rasm::EntityHandle terrain = content.entities.back();
        const rasm::EntityHandle box = addEntity(engine, content, "box", assets.cube, createColorMaterial(engine, glm::vec3(0.5f, 0.5f, 0.55f), 0.6f),
                                                 rasm::Transform{glm::vec3(1.2f, 0.35f, 0.9f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(0.7f)});
        const rasm::MeshHandle manMesh = engine.loadGLTF("models/gltf/CesiumMan/CesiumMan.glb");
        rasm::FontAtlas atlas;
        if (!manMesh.isValid() || !engine.loadFont("fonts/Roboto-Medium.ttf", atlas))
            return false;
        const rasm::EntityHandle man = addModel(engine, content, "CesiumMan", manMesh, makeTransform(glm::vec3(-2.6f, 0.0f, 1.0f), 1.0f, 0.4f));
        engine.playAnimation(man, rasm::AnimationPlay{.clip = 0});

        const glm::dvec3 origin(0.0);
        const uint32_t two = 2;
        const uint32_t lineId = 11;
        rasm::VectorGeometry line;
        const glm::dvec3 linePoints[2] = {{-3.0, 0.0, -1.0}, {-0.5, 0.0, -1.0}};
        rasm::addVectorLines(line, origin, linePoints, &two, 1, {}, {}, &lineId);
        addVectorEntity(engine, content, std::move(line), createVectorMaterial(engine, {.color = glm::vec4(0.1f, 0.3f, 0.8f, 1.0f), .width = 8.0f}));
        const rasm::EntityHandle lineEntity = content.entities.back();

        const rasm::FontHandle font = engine.createFont(atlas);
        rasm::VectorGeometry text;
        const rasm::LabelDesc label = {.position = {-1.5, 0.0, 0.6}, .text = "PICK", .priority = 1.0f, .featureId = 21};
        rasm::addVectorLabels(text, origin, atlas, &label, 1);
        addVectorEntity(engine, content, std::move(text),
                        createVectorMaterial(engine, {.color = glm::vec4(0.12f, 0.1f, 0.08f, 1.0f), .width = 22.0f, .outlineColor = glm::vec4(1.0f), .outlineWidth = 3.0f, .drawOrder = 40, .font = font}));
        const rasm::EntityHandle labelEntity = content.entities.back();

        // A small square drawn over the big one by its draw order, though it comes first in the draw list.
        const uint32_t four = 4;
        const uint32_t oneRing = 1;
        rasm::VectorGeometry small;
        const glm::dvec3 smallSquare[4] = {{-3.6, 0.0, -2.9}, {-3.2, 0.0, -2.9}, {-3.2, 0.0, -2.6}, {-3.6, 0.0, -2.6}};
        const uint32_t smallId = 43;
        rasm::addVectorPolygons(small, origin, smallSquare, &four, &oneRing, 1, {}, &smallId);
        addVectorEntity(engine, content, std::move(small), createVectorMaterial(engine, {.color = glm::vec4(0.2f, 0.6f, 0.2f, 0.9f), .drawOrder = 10}));
        const rasm::EntityHandle smallEntity = content.entities.back();

        rasm::VectorGeometry polygon;
        const glm::dvec3 square[4] = {{-3.8, 0.0, -3.0}, {-2.2, 0.0, -3.0}, {-2.2, 0.0, -1.8}, {-3.8, 0.0, -1.8}};
        const uint32_t polygonId = 41;
        rasm::addVectorPolygons(polygon, origin, square, &four, &oneRing, 1, {}, &polygonId);
        addVectorEntity(engine, content, std::move(polygon), createVectorMaterial(engine, {.color = glm::vec4(0.9f, 0.4f, 0.1f, 0.4f), .drawOrder = -5}));
        const rasm::EntityHandle polygonEntity = content.entities.back();

        rasm::VectorGeometry over;
        const glm::dvec3 overPoints[2] = {{0.4, 0.0, 0.9}, {2.0, 0.0, 0.9}};
        const uint32_t overId = 31;
        rasm::addVectorLines(over, origin, overPoints, &two, 1, {}, {}, &overId);
        addVectorEntity(engine, content, std::move(over), createVectorMaterial(engine, {.color = glm::vec4(0.7f, 0.1f, 0.8f, 1.0f), .width = 6.0f, .drawOrder = 20, .depth = rasm::VectorDepth::OVERLAY}));
        const rasm::EntityHandle overlay = content.entities.back();

        const glm::dvec3 up(0.0, 1.0, 0.0);
        const uint32_t onlyBox = rasm::PICK_SKIP_OVERLAYS;
        content.probes = {
            {.name = "ground", .point = {-0.5, 0.0, -2.5}, .entity = ground, .plane = up},
            {.name = "box top", .point = {1.3, 0.7, 0.8}, .entity = box, .plane = up},
            {.name = "box front", .point = {1.1, 0.4, 1.25}, .entity = box, .plane = {0.0, 0.0, 1.0}},
            {.name = "terrain", .point = {3.5, 1.6 * std::sin(0.45 * 3.5) * std::cos(0.35 * -2.0) + 0.5 * std::sin(1.3 * 3.5 + 0.9 * -2.0), -2.0}, .entity = terrain, .flags = rasm::PICK_HIT_TERRAIN, .metres = 0.02},
            {.name = "skinned", .point = {-2.6, 0.9, 1.0}, .entity = man, .pixels = 30.0},
            {.name = "line", .point = {-1.5, 0.0, -1.0}, .entity = lineEntity, .feature = 11, .flags = rasm::PICK_HIT_FEATURE, .pixels = 8.0},
            {.name = "label", .point = {-1.5, 0.0, 0.6}, .entity = labelEntity, .feature = 21, .flags = rasm::PICK_HIT_LABEL, .pixels = 30.0, .size = 9},
            {.name = "overlay", .point = {1.2, 0.0, 0.9}, .entity = overlay, .feature = 31, .flags = rasm::PICK_HIT_OVERLAY, .pixels = 6.0},
            {.name = "under overlay", .point = {1.2, 0.0, 0.9}, .entity = box, .pixels = 60.0, .skip = onlyBox},
            {.name = "polygon at 0.3", .point = {-3.0, 0.0, -2.4}, .entity = polygonEntity, .feature = 41, .flags = rasm::PICK_HIT_FEATURE, .minAlpha = 0.3f},
            {.name = "polygon at 0.5", .point = {-3.0, 0.0, -2.4}, .entity = ground, .plane = up},
            {.name = "order on top", .point = {-3.4, 0.0, -2.75}, .entity = smallEntity, .feature = 43, .flags = rasm::PICK_HIT_FEATURE, .minAlpha = 0.3f},
        };
        content.eye = glm::vec3(0.0f, 4.0f, 5.5f);
        content.center = glm::vec3(0.0f, 0.0f, -0.6f);
        content.fovY = 50.0f;
        return assets.cube.isValid() && font.isValid() && addSunsetLight(engine, assets, content, 0.8f, glm::vec3(0.4f, -0.8f, -0.3f), 2.5f);
    }

    constexpr rasm::Grid FLOOR_GRID = {.enabled = true, .cellSize = 0.01, .fadeDistance = 40.0f};
    constexpr rasm::Grid ORTHO_GRID = {.enabled = true,
                                       .origin = glm::dvec3(0.5, 0.02, 0.0),
                                       .cellSize = 0.1,
                                       .extent = glm::vec2(3.0f, 2.0f),
                                       .minorColor = glm::vec4(0.01f, 0.02f, 0.06f, 0.5f),
                                       .majorColor = glm::vec4(0.01f, 0.02f, 0.06f, 0.9f)};

    // The grid tests' scene: no ground, so the camera's grid is the floor; boxes stand on it, one of them see-through,
    // which blends over the grid.
    bool buildGrid(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        addEntity(engine, content, "box", assets.cube, createColorMaterial(engine, glm::vec3(0.7f, 0.35f, 0.2f), 0.5f),
                  rasm::Transform{glm::vec3(-1.0f, 0.5f, -1.5f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f)});
        addEntity(engine, content, "tall box", assets.cube, createColorMaterial(engine, glm::vec3(0.25f, 0.45f, 0.7f), 0.5f),
                  rasm::Transform{glm::vec3(1.6f, 1.0f, -3.0f), glm::angleAxis(0.5f, glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(0.8f, 2.0f, 0.8f)});
        rasm::MaterialHandle glass = createColorMaterial(engine, glm::vec3(0.6f, 0.85f, 0.6f), 0.2f);
        rasm::Material values = engine.getMaterial(glass);
        values.alphaMode = rasm::AlphaMode::BLEND;
        values.params[static_cast<uint32_t>(rasm::PbrParam::ALBEDO) + 3] = 0.45f;
        engine.updateMaterial(glass, values);
        addEntity(engine, content, "glass", assets.cube, glass, rasm::Transform{glm::vec3(0.6f, 0.4f, 0.6f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(0.8f)});
        content.eye = glm::vec3(-1.5f, 1.6f, 4.5f);
        content.center = glm::vec3(0.3f, 0.0f, -2.0f);
        content.fovY = 55.0f;
        content.grid = FLOOR_GRID;
        return assets.cube.isValid() && addSunsetLight(engine, assets, content, 0.6f, glm::vec3(0.5f, -0.7f, -0.4f), 2.0f);
    }

    // The same scene through an oblique orthographic box.
    bool buildGridOrtho(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        content.orthoHeight = 7.0f;
        return buildGrid(engine, assets, content);
    }

    rasm::MaterialHandle createPointMaterial(rasm::Engine &engine, const rasm::PointMaterial &style)
    {
        const rasm::MaterialHandle material = engine.createMaterial(rasm::MaterialType::POINTS);
        rasm::Material values = engine.getMaterial(material);
        values.points = style;
        engine.updateMaterial(material, values);
        return material;
    }

    // The point cloud tests' scene: a wavy sheet of 64 K points colored by height through viridis (LOD by prefix keeps
    // part of it), a ball of RGB squares, nine spheres a few pixels wide in metres around a box, which they cut into, and
    // a pick probe on a sphere and on the sheet's nearest corner point. The height is the third scalar of a sheet that has
    // colors too, and in buildPointsLarge the second of one without.
    bool buildPoints(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        std::vector<glm::vec3> sheet;
        std::vector<float> heights;
        for (int z = 0; z < 256; ++z)
        {
            for (int x = 0; x < 256; ++x)
            {
                const float px = static_cast<float>(x) / 255.0f * 6.0f - 3.0f;
                const float pz = static_cast<float>(z) / 255.0f * 6.0f - 3.0f;
                sheet.emplace_back(px, 0.25f * std::sin(2.0f * px) * std::cos(1.5f * pz), pz);
                heights.insert(heights.end(), {px, pz, sheet.back().y});
            }
        }
        const std::vector<uint32_t> unused(sheet.size(), rasm::packVertexColor(glm::vec4(1.0f)));
        const rasm::TextureHandle viridis = engine.createColormap(rasm::ColormapPreset::VIRIDIS);
        const rasm::MaterialHandle byHeight = createPointMaterial(engine, {.size = 2.0f, .colorMode = rasm::PointColorMode::SCALAR, .colormap = viridis, .range = {.min = -0.25f, .max = 0.25f}, .scalar = 2});
        const rasm::EntityHandle sheetEntity = addEntity(engine, content, "sheet",
                                                         engine.createMesh(rasm::buildPointCloudChunk({.positions = sheet.data(), .colors = unused.data(), .scalars = heights.data(), .count = static_cast<uint32_t>(sheet.size()), .scalarCount = 3})),
                                                         byHeight, rasm::Transform{glm::vec3(0.0f, 0.0f, -2.0f)});

        std::vector<glm::vec3> ball;
        std::vector<uint32_t> colors;
        for (uint32_t i = 0; i < 4000; ++i)
        {
            const float t = static_cast<float>(i) + 0.5f;
            const float y = 1.0f - 2.0f * t / 4000.0f;
            const float r = std::sqrt(1.0f - y * y);
            const float a = t * 2.39996f;
            ball.emplace_back(0.6f * r * std::cos(a), 0.6f * y, 0.6f * r * std::sin(a));
            colors.push_back(rasm::packVertexColor(glm::vec4(0.5f + 0.5f * std::cos(a), 0.5f + 0.5f * y, 0.8f, 1.0f)));
        }
        addEntity(engine, content, "ball", engine.createMesh(rasm::buildPointCloudChunk({.positions = ball.data(), .colors = colors.data(), .count = 4000})),
                  createPointMaterial(engine, {.size = 3.0f, .shape = rasm::PointShape::SQUARE}), rasm::Transform{glm::vec3(-1.6f, 0.9f, -1.0f)});

        std::vector<glm::vec3> spheres;
        for (int i = 0; i < 9; ++i)
            spheres.emplace_back(static_cast<float>(i % 3) * 0.45f - 0.45f, static_cast<float>(i / 3) * 0.45f, 0.0f);
        const rasm::EntityHandle sphereEntity =
            addEntity(engine, content, "spheres", engine.createMesh(rasm::buildPointCloudChunk({.positions = spheres.data(), .count = 9})),
                      createPointMaterial(engine, {.color = glm::vec4(0.95f, 0.45f, 0.15f, 1.0f), .size = 0.3f, .sizeUnit = rasm::VectorUnit::METRES, .shape = rasm::PointShape::SPHERE}),
                      rasm::Transform{glm::vec3(1.4f, 0.4f, -0.5f)});
        addEntity(engine, content, "box", assets.cube, createColorMaterial(engine, glm::vec3(0.3f, 0.4f, 0.65f), 0.5f),
                  rasm::Transform{glm::vec3(1.4f, 0.6f, -0.65f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(0.9f, 0.3f, 0.3f)});

        content.eye = glm::vec3(0.0f, 2.2f, 4.2f);
        content.center = glm::vec3(0.0f, 0.0f, -1.5f);
        content.fovY = 50.0f;
        // The middle sphere's centre (index 4), and the sheet's point nearest the camera (index 255 * 256): a point is
        // picked at its centre, which the hit's position is.
        content.probes.push_back({.name = "sphere", .point = glm::dvec3(1.4, 0.85, -0.5), .entity = sphereEntity, .feature = 4, .flags = rasm::PICK_HIT_POINT | rasm::PICK_HIT_FEATURE, .metres = 1e-3});
        content.probes.push_back({.name = "sheet corner", .point = glm::dvec3(sheet[255 * 256]) + glm::dvec3(0.0, 0.0, -2.0), .entity = sheetEntity, .feature = 255 * 256, .flags = rasm::PICK_HIT_POINT | rasm::PICK_HIT_FEATURE, .metres = 1e-3});
        return assets.cube.isValid() && viridis.isValid() && addSunsetLight(engine, assets, content, 0.6f, glm::vec3(0.5f, -0.7f, -0.4f), 2.0f);
    }

    // Adaptive points (PointSizeMode::ADAPTIVE): a sparse random sheet near the camera, grown to close, and two finer
    // sheets over two of its quarters, as an octree's children: the right one drawn whole, so the parent's points over it
    // keep their size (PointChunkLod::finer 1), the left one half faded in (drawn 0.5, finer 0.5).
    bool buildPointsAdaptive(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        uint64_t state = 7;
        const auto next = [&state]()
        {
            state = state * 6364136223846793005ull + 1442695040888963407ull;
            return static_cast<float>(state >> 40) / static_cast<float>(1u << 24);
        };
        const auto makeSheet = [&next](uint32_t count, float x0, float x1, float z0, float z1, float y)
        {
            std::vector<glm::vec3> sheet;
            for (uint32_t i = 0; i < count; ++i)
            {
                // One draw a statement: compilers evaluate a call's arguments in different orders.
                const float z = z0 + (z1 - z0) * next();
                const float height = y + 0.02f * next();
                const float x = x0 + (x1 - x0) * next();
                sheet.emplace_back(x, height, z);
            }
            return sheet;
        };
        const rasm::PointMaterial adaptive{.size = 2.0f, .sizeMode = rasm::PointSizeMode::ADAPTIVE, .maxSize = 40.0f};
        rasm::PointMaterial parentStyle = adaptive;
        parentStyle.color = glm::vec4(0.95f, 0.55f, 0.2f, 1.0f);
        rasm::PointMaterial rightStyle = adaptive;
        rightStyle.color = glm::vec4(0.25f, 0.5f, 0.95f, 1.0f);
        rasm::PointMaterial leftStyle = adaptive;
        leftStyle.color = glm::vec4(0.3f, 0.8f, 0.35f, 1.0f);
        const std::vector<glm::vec3> parent = makeSheet(3000, -3.0f, 3.0f, -3.0f, 3.0f, 0.01f);
        const std::vector<glm::vec3> right = makeSheet(6000, 0.0f, 3.0f, 0.0f, 3.0f, 0.03f);
        const std::vector<glm::vec3> left = makeSheet(6000, -3.0f, 0.0f, 0.0f, 3.0f, 0.03f);
        const rasm::Transform at{glm::vec3(0.0f, 0.0f, -1.0f)};
        const rasm::EntityHandle parentEntity = addEntity(engine, content, "parent", engine.createMesh(rasm::buildPointCloudChunk({.positions = parent.data(), .count = 3000})),
                                                          createPointMaterial(engine, parentStyle), at);
        addEntity(engine, content, "right", engine.createMesh(rasm::buildPointCloudChunk({.positions = right.data(), .count = 6000})), createPointMaterial(engine, rightStyle), at);
        const rasm::EntityHandle leftEntity =
            addEntity(engine, content, "left", engine.createMesh(rasm::buildPointCloudChunk({.positions = left.data(), .count = 6000})), createPointMaterial(engine, leftStyle), at);
        // Octants of the parent's space: x >= 0 is 1, y >= 0 is 2, z >= 0 is 4; the sheets lie above y = 0.
        rasm::PointChunkLod parentLod;
        parentLod.finer[1 | 2 | 4] = 1.0f;
        parentLod.finer[2 | 4] = 0.5f;
        engine.setPointChunkLod(parentEntity, parentLod);
        engine.setPointChunkLod(leftEntity, {.drawn = 0.5f});
        content.eye = glm::vec3(0.0f, 2.4f, 3.4f);
        content.center = glm::vec3(0.0f, 0.0f, -1.2f);
        content.fovY = 60.0f;
        return addSunsetLight(engine, assets, content, 0.6f, glm::vec3(0.5f, -0.7f, -0.4f), 2.0f);
    }

    // Points of 3 to 5 pixels, which the compute path cuts to the triangles' shapes: a wavy sheet of round points of 5
    // pixels colored by height, a ball of SPHERE points of 4 (their depth per pixel) cutting into it, and a ring of
    // squares of 3.
    bool buildPointsLarge(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        std::vector<glm::vec3> sheet;
        std::vector<float> heights;
        for (int z = 0; z < 128; ++z)
        {
            for (int x = 0; x < 128; ++x)
            {
                const float px = static_cast<float>(x) / 127.0f * 6.0f - 3.0f;
                const float pz = static_cast<float>(z) / 127.0f * 6.0f - 3.0f;
                sheet.emplace_back(px, 0.25f * std::sin(2.0f * px) * std::cos(1.5f * pz), pz);
                heights.insert(heights.end(), {px, sheet.back().y});
            }
        }
        const rasm::TextureHandle viridis = engine.createColormap(rasm::ColormapPreset::VIRIDIS);
        addEntity(engine, content, "sheet", engine.createMesh(rasm::buildPointCloudChunk({.positions = sheet.data(), .scalars = heights.data(), .count = static_cast<uint32_t>(sheet.size()), .scalarCount = 2})),
                  createPointMaterial(engine, {.size = 5.0f, .colorMode = rasm::PointColorMode::SCALAR, .colormap = viridis, .range = {.min = -0.25f, .max = 0.25f}, .scalar = 1}),
                  rasm::Transform{glm::vec3(0.0f, 0.0f, -2.0f)});

        std::vector<glm::vec3> ball;
        for (uint32_t i = 0; i < 3000; ++i)
        {
            const float t = static_cast<float>(i) + 0.5f;
            const float y = 1.0f - 2.0f * t / 3000.0f;
            const float r = std::sqrt(1.0f - y * y);
            const float a = t * 2.39996f;
            ball.emplace_back(0.7f * r * std::cos(a), 0.7f * y, 0.7f * r * std::sin(a));
        }
        addEntity(engine, content, "ball", engine.createMesh(rasm::buildPointCloudChunk({.positions = ball.data(), .count = 3000})),
                  createPointMaterial(engine, {.color = glm::vec4(0.95f, 0.45f, 0.15f, 1.0f), .size = 4.0f, .shape = rasm::PointShape::SPHERE}), rasm::Transform{glm::vec3(0.6f, 0.2f, -1.2f)});

        std::vector<glm::vec3> ring;
        for (uint32_t i = 0; i < 4000; ++i)
        {
            const float a = static_cast<float>(i) / 4000.0f * 6.2831853f;
            ring.emplace_back(1.1f * std::cos(a), 0.15f * std::sin(5.0f * a), 1.1f * std::sin(a));
        }
        addEntity(engine, content, "ring", engine.createMesh(rasm::buildPointCloudChunk({.positions = ring.data(), .count = 4000})),
                  createPointMaterial(engine, {.color = glm::vec4(0.9f, 0.9f, 0.95f, 1.0f), .size = 3.0f, .shape = rasm::PointShape::SQUARE}), rasm::Transform{glm::vec3(-1.4f, 0.5f, -1.0f)});

        content.eye = glm::vec3(0.0f, 2.2f, 4.2f);
        content.center = glm::vec3(0.0f, 0.0f, -1.5f);
        content.fovY = 50.0f;
        return viridis.isValid() && addSunsetLight(engine, assets, content, 0.6f, glm::vec3(0.5f, -0.7f, -0.4f), 2.0f);
    }

    bool buildPointsOrtho(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        content.orthoHeight = 6.0f;
        return buildPoints(engine, assets, content);
    }

    // The glyph tests' scene: a swirl of 1024 arrows over a ground, sized and colored by their speed through viridis,
    // some of them behind a wall (Hi-Z culls them); a ring of RGB spheres, a second shape in the same draw; streamlines
    // colored by their speed through plasma, and one line with RGB points; pick probes on a sphere's front and a line.
    bool buildGlyphs(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        const rasm::MeshHandle arrow = engine.createMesh(rasm::buildGlyphShape(rasm::GlyphShape::ARROW));
        const rasm::MeshHandle sphere = engine.createMesh(rasm::buildGlyphShape(rasm::GlyphShape::SPHERE));
        const auto swirl = [](const glm::vec3 &p)
        { return glm::vec3(-p.z, 0.35f + 0.25f * std::sin(2.0f * p.x), p.x); };
        std::vector<glm::vec3> positions;
        std::vector<glm::quat> orientations;
        std::vector<glm::vec3> scales;
        std::vector<float> speeds;
        for (int y = 0; y < 4; ++y)
        {
            for (int z = 0; z < 16; ++z)
            {
                for (int x = 0; x < 16; ++x)
                {
                    const glm::vec3 p(static_cast<float>(x) * 0.36f - 2.7f, static_cast<float>(y) * 0.35f + 0.1f, static_cast<float>(z) * 0.36f - 2.7f);
                    const glm::vec3 v = swirl(p);
                    positions.push_back(p);
                    orientations.push_back(rasm::getGlyphOrientation(v));
                    speeds.push_back(glm::length(v));
                    scales.push_back(glm::vec3(0.12f + 0.08f * speeds.back()));
                }
            }
        }
        const rasm::MaterialHandle bySpeed = engine.createMaterial(rasm::MaterialType::GLYPHS);
        rasm::Material values = engine.getMaterial(bySpeed);
        values.glyphs = {.colorMode = rasm::PointColorMode::SCALAR, .colormap = engine.createColormap(rasm::ColormapPreset::VIRIDIS), .range = {.min = 0.3f, .max = 4.0f}};
        values.params[static_cast<uint32_t>(rasm::PbrParam::ROUGHNESS)] = 0.5f;
        engine.updateMaterial(bySpeed, values);
        addEntity(engine, content, "arrows",
                  engine.createMesh(rasm::buildGlyphChunk({.shape = arrow,
                                                           .positions = positions.data(),
                                                           .orientations = orientations.data(),
                                                           .scales = scales.data(),
                                                           .scalars = speeds.data(),
                                                           .count = static_cast<uint32_t>(positions.size())})),
                  bySpeed, rasm::Transform{glm::vec3(0.0f, 0.0f, -2.0f)});

        std::vector<glm::vec3> ring;
        std::vector<uint32_t> colors;
        for (uint32_t i = 0; i < 12; ++i)
        {
            const float a = static_cast<float>(i) / 12.0f * 6.2831853f;
            ring.emplace_back(0.7f * std::cos(a), 0.0f, 0.7f * std::sin(a));
            colors.push_back(rasm::packVertexColor(glm::vec4(0.5f + 0.5f * std::cos(a), 0.5f + 0.5f * std::sin(a), 0.9f - 0.6f * static_cast<float>(i % 2), 1.0f)));
        }
        const glm::vec3 ringScale[12] = {glm::vec3(0.3f), glm::vec3(0.3f), glm::vec3(0.3f), glm::vec3(0.3f), glm::vec3(0.3f), glm::vec3(0.3f),
                                         glm::vec3(0.3f), glm::vec3(0.3f), glm::vec3(0.3f, 0.6f, 0.3f), glm::vec3(0.3f), glm::vec3(0.3f), glm::vec3(0.3f)};
        const rasm::MaterialHandle own = engine.createMaterial(rasm::MaterialType::GLYPHS);
        values = engine.getMaterial(own);
        values.params[static_cast<uint32_t>(rasm::PbrParam::ROUGHNESS)] = 0.35f;
        engine.updateMaterial(own, values);
        const rasm::EntityHandle spheres = addEntity(engine, content, "spheres",
                                                     engine.createMesh(rasm::buildGlyphChunk({.shape = sphere, .positions = ring.data(), .scales = ringScale, .colors = colors.data(), .count = 12})),
                                                     own, rasm::Transform{glm::vec3(1.6f, 1.6f, -0.8f)});

        addGround(engine, assets, content, 4.0f, glm::vec3(0.45f, 0.45f, 0.42f));
        addEntity(engine, content, "wall", assets.cube, createColorMaterial(engine, glm::vec3(0.7f, 0.35f, 0.25f), 0.6f),
                  rasm::Transform{glm::vec3(-1.2f, 0.6f, 0.4f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.6f, 1.2f, 0.1f)});

        // Streamlines of the swirl from a row of seeds, a scalar per point; and a line whose points have their own colors.
        std::vector<glm::dvec3> points;
        std::vector<float> lineSpeeds;
        std::vector<uint32_t> sizes;
        for (int seed = 0; seed < 6; ++seed)
        {
            glm::vec3 p(0.3f + 0.4f * static_cast<float>(seed), 1.55f, 0.0f);
            for (int i = 0; i < 60; ++i)
            {
                points.emplace_back(glm::dvec3(p) + glm::dvec3(0.0, 0.0, -2.0));
                lineSpeeds.push_back(glm::length(swirl(p)));
                const glm::vec3 v = swirl(p);
                p += 0.06f * glm::vec3(v.x, 0.0f, v.z) / glm::length(glm::vec2(v.x, v.z));
            }
            sizes.push_back(60);
        }
        rasm::VectorGeometry geometry;
        rasm::addVectorLines(geometry, glm::dvec3(0.0), points.data(), sizes.data(), static_cast<uint32_t>(sizes.size()), {}, {}, nullptr, nullptr, lineSpeeds.data());
        // A line without values in the same mesh keeps the material's color (white), not the colormap's.
        const glm::dvec3 plain[2] = {{-2.8, 1.55, -0.2}, {-0.8, 1.55, -0.2}};
        const uint32_t plainSize = 2;
        rasm::addVectorLines(geometry, glm::dvec3(0.0), plain, &plainSize, 1);
        const rasm::MaterialHandle lineStyle = engine.createMaterial(rasm::MaterialType::VECTOR);
        values = engine.getMaterial(lineStyle);
        values.vector.width = 3.0f;
        values.vector.colorMode = rasm::PointColorMode::SCALAR;
        values.vector.colormap = engine.createColormap(rasm::ColormapPreset::PLASMA);
        values.vector.range = {.min = 0.3f, .max = 4.0f};
        engine.updateMaterial(lineStyle, values);
        addEntity(engine, content, "streamlines", engine.createMesh(rasm::buildVectorMesh(std::move(geometry))), lineStyle, rasm::Transform{});

        const glm::dvec3 rgbLine[3] = {{-3.0, 0.02, 1.0}, {-1.5, 0.02, 1.6}, {0.0, 0.02, 1.0}};
        const uint32_t rgbColors[3] = {rasm::packVertexColor(glm::vec4(1.0f, 0.1f, 0.1f, 1.0f)), rasm::packVertexColor(glm::vec4(0.1f, 1.0f, 0.1f, 1.0f)),
                                       rasm::packVertexColor(glm::vec4(0.1f, 0.2f, 1.0f, 1.0f))};
        const uint32_t rgbSize = 3;
        const uint32_t rgbId = 7;
        rasm::VectorGeometry rgb;
        rasm::addVectorLines(rgb, glm::dvec3(0.0), rgbLine, &rgbSize, 1, {}, {}, &rgbId, rgbColors);
        const rasm::MaterialHandle rgbStyle = engine.createMaterial(rasm::MaterialType::VECTOR);
        values = engine.getMaterial(rgbStyle);
        values.vector.width = 6.0f;
        engine.updateMaterial(rgbStyle, values);
        const rasm::EntityHandle rgbEntity = addEntity(engine, content, "rgb line", engine.createMesh(rasm::buildVectorMesh(std::move(rgb))), rgbStyle, rasm::Transform{});

        content.eye = glm::vec3(0.5f, 3.2f, 4.6f);
        content.center = glm::vec3(0.0f, 0.4f, -1.6f);
        content.fovY = 50.0f;
        // The front of sphere 3 (a glyph's index in the desc), toward the eye; and the middle of the RGB line.
        const glm::vec3 sphereCentre = glm::vec3(1.6f, 1.6f, -0.8f) + ring[3];
        const glm::vec3 front = sphereCentre + 0.15f * glm::normalize(content.eye - sphereCentre);
        content.probes.push_back({.name = "sphere glyph", .point = glm::dvec3(front), .entity = spheres, .feature = 3, .flags = rasm::PICK_HIT_GLYPH | rasm::PICK_HIT_FEATURE, .metres = 0.01});
        content.probes.push_back({.name = "rgb line", .point = rgbLine[1], .entity = rgbEntity, .feature = rgbId, .flags = rasm::PICK_HIT_FEATURE, .pixels = 6.0});
        return arrow.isValid() && sphere.isValid() && addSunsetLight(engine, assets, content, 0.6f, glm::vec3(0.5f, -0.7f, -0.4f), 2.0f);
    }

    bool buildGlyphsOrtho(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        content.orthoHeight = 6.0f;
        return buildGlyphs(engine, assets, content);
    }

    // A see-through material: its color and alpha, and how its draws go over what is behind them.
    rasm::MaterialHandle createBlendMaterial(rasm::Engine &engine, rasm::MaterialType type, const glm::vec4 &color, rasm::BlendMethod method)
    {
        const rasm::MaterialHandle material = engine.createMaterial(type, {}, true);
        rasm::Material values = engine.getMaterial(material);
        for (uint32_t i = 0; i < 4; ++i)
            values.params[static_cast<uint32_t>(rasm::PbrParam::ALBEDO) + i] = color[static_cast<int>(i)];
        values.params[static_cast<uint32_t>(rasm::PbrParam::ROUGHNESS)] = 0.4f;
        values.alphaMode = rasm::AlphaMode::BLEND;
        values.blendMethod = method;
        engine.updateMaterial(material, values);
        return material;
    }

    // A solid of revolution around +Y from a closed outline of (radius, height) points, counter-clockwise with the radius to
    // the right: a closed mesh, as every corner has the same position in each triangle that meets it.
    rasm::MeshHandle createTurnedPart(rasm::Engine &engine, const std::vector<glm::vec2> &outline)
    {
        constexpr uint32_t steps = 48;
        std::vector<rasm::Vertex> vertices;
        std::vector<uint32_t> indices;
        for (size_t side = 0; side < outline.size(); ++side)
        {
            const glm::vec2 ends[2] = {outline[side], outline[(side + 1) % outline.size()]};
            const glm::vec2 along = ends[1] - ends[0];
            if (ends[0].x == 0.0f && ends[1].x == 0.0f)
                continue;
            const glm::vec2 out = glm::normalize(glm::vec2(along.y, -along.x));
            for (uint32_t i = 0; i < steps; ++i)
            {
                const auto first = static_cast<uint32_t>(vertices.size());
                for (uint32_t corner = 0; corner < 4; ++corner)
                {
                    const float angle = glm::two_pi<float>() * static_cast<float>((i + corner / 2) % steps) / static_cast<float>(steps);
                    const glm::vec2 &point = ends[corner % 2];
                    rasm::Vertex vertex{};
                    vertex.pos = glm::vec3(point.x * std::cos(angle), point.y, -point.x * std::sin(angle));
                    vertex.normal = glm::vec3(out.x * std::cos(angle), out.y, -out.x * std::sin(angle));
                    vertices.push_back(vertex);
                }
                for (uint32_t index : {0u, 2u, 1u, 1u, 2u, 3u})
                    indices.push_back(first + index);
            }
        }
        return engine.createMesh(std::move(vertices), std::move(indices));
    }

    // Sections filled where the clip planes cut a closed mesh: a housing with a bore, a shaft that touches it and a ring
    // with a cavity, a mirrored part, a skinned fox and a part that ends at the plane. The planes keep a slab, so a part
    // goes on past both of its sides. An open shell and a see-through part stay hollow, and an unclipped one is whole.
    bool buildSection(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        const auto noTurn = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        const glm::vec3 one(1.0f);
        const rasm::MaterialHandle steel = createColorMaterial(engine, glm::vec3(0.45f, 0.55f, 0.65f), 0.5f);
        const rasm::MaterialHandle brass = createColorMaterial(engine, glm::vec3(0.85f, 0.6f, 0.2f), 0.4f);
        const rasm::MaterialHandle red = createColorMaterial(engine, glm::vec3(0.7f, 0.2f, 0.15f), 0.6f);
        const rasm::MaterialHandle green = createColorMaterial(engine, glm::vec3(0.2f, 0.55f, 0.3f), 0.6f);
        const rasm::MeshHandle housing = createTurnedPart(engine, {{0.35f, 0.0f}, {1.2f, 0.0f}, {1.2f, 0.25f}, {0.8f, 0.25f}, {0.8f, 1.5f}, {0.35f, 1.5f}});
        const rasm::MeshHandle shaft = createTurnedPart(engine, {{0.0f, -0.3f}, {0.35f, -0.3f}, {0.35f, 1.9f}, {0.0f, 1.9f}});
        const rasm::MeshHandle ring = createTurnedPart(engine, {{0.35f, 1.5f}, {0.7f, 1.5f}, {0.7f, 1.8f}, {0.35f, 1.8f}});
        addEntity(engine, content, "housing", housing, steel, rasm::Transform{glm::vec3(0.0f), noTurn, one});
        addEntity(engine, content, "shaft", shaft, brass, rasm::Transform{glm::vec3(0.0f), noTurn, one});
        addEntity(engine, content, "ring", ring, red, rasm::Transform{glm::vec3(0.0f), noTurn, one});
        addEntity(engine, content, "mirrored", housing, green, rasm::Transform{glm::vec3(2.0f, 0.0f, 0.0f), glm::angleAxis(0.3f, glm::vec3(1.0f, 0.0f, 0.0f)), glm::vec3(-0.6f, 0.6f, 0.6f)});
        // Its face lies on the plane, which covers it.
        addEntity(engine, content, "flush", assets.cube, red, rasm::Transform{glm::vec3(2.0f, 1.5f, -0.25f), noTurn, glm::vec3(0.5f)});
        addEntity(engine, content, "whole", assets.cube, green, rasm::Transform{glm::vec3(-1.9f, 0.25f, 0.0f), noTurn, glm::vec3(0.5f)});
        // A hollow body in two closed skins, as some files have one: the cavity's is turned inside out, so it takes the body
        // away there, and a pin stands in it. The pin's lines are 0 and the cavity's one more than the body's.
        const rasm::MaterialHandle blue = createColorMaterial(engine, glm::vec3(0.2f, 0.3f, 0.7f), 0.6f);
        const auto hollowPlace = rasm::Transform{glm::vec3(3.0f, 1.3f, 0.0f), noTurn, one};
        addEntity(engine, content, "body", createTurnedPart(engine, {{0.0f, 0.0f}, {0.4f, 0.0f}, {0.4f, 0.8f}, {0.0f, 0.8f}}), blue, hollowPlace);
        addEntity(engine, content, "cavity", createTurnedPart(engine, {{0.0f, 0.7f}, {0.3f, 0.7f}, {0.3f, 0.1f}, {0.0f, 0.1f}}), blue, hollowPlace);
        addEntity(engine, content, "pin", createTurnedPart(engine, {{0.0f, 0.2f}, {0.15f, 0.2f}, {0.15f, 0.6f}, {0.0f, 0.6f}}), brass, hollowPlace);
        const rasm::MaterialHandle whole = createColorMaterial(engine, glm::vec3(0.5f, 0.4f, 0.7f), 0.6f);
        rasm::Material values = engine.getMaterial(whole);
        values.clipped = false;
        engine.updateMaterial(whole, values);
        addEntity(engine, content, "unclipped", assets.cube, whole, rasm::Transform{glm::vec3(-2.6f, 0.25f, 0.2f), noTurn, glm::vec3(0.4f)});
        // One wall of a turned part, without its ends.
        const rasm::MaterialHandle shell = createColorMaterial(engine, glm::vec3(0.75f, 0.75f, 0.7f), 0.7f);
        values = engine.getMaterial(shell);
        values.doubleSided = true;
        engine.updateMaterial(shell, values);
        addEntity(engine, content, "open shell", createTurnedPart(engine, {{0.4f, 0.0f}, {0.4f, 0.8f}}), shell, rasm::Transform{glm::vec3(-1.9f, 0.8f, 0.0f), noTurn, one});
        const rasm::MeshHandle fox = engine.loadGLTF("models/gltf/Fox/Fox.glb");
        engine.waitForLoads();
        if (!engine.isLoaded(fox))
            return false;
        engine.playAnimation(addModel(engine, content, "fox", fox, makeTransform(glm::vec3(3.2f, 0.0f, 0.02f), 0.014f, glm::half_pi<float>())), rasm::AnimationPlay{.clip = 0});
        content.clip.count = 3;
        content.clip.planes[0] = {.point = glm::dvec3(0.0), .normal = glm::vec3(0.0f, 0.0f, -1.0f)};
        content.clip.planes[1] = {.point = glm::dvec3(0.0, 0.0, -0.5), .normal = glm::vec3(0.0f, 0.0f, 1.0f)};
        content.clip.planes[2] = {.point = glm::dvec3(0.45, 0.0, 0.0), .normal = glm::vec3(0.35f, 0.0f, -1.0f)};
        content.sectionFill.enabled = true;
        content.eye = glm::vec3(1.0f, 2.4f, 5.2f);
        content.center = glm::vec3(0.4f, 0.7f, 0.0f);
        content.fovY = 45.0f;
        return addSunsetLight(engine, assets, content, 0.8f, glm::vec3(-0.4f, -0.8f, -0.45f), 3.0f);
    }

    // The same from the front, as a drawing shows it, with its lines wider apart.
    bool buildSectionFront(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        if (!buildSection(engine, assets, content))
            return false;
        content.clip.count = 2;
        content.sectionFill.hatchColor = glm::vec4(0.02f, 0.05f, 0.2f, 1.0f);
        content.sectionFill.hatchSpacing = 14.0f;
        content.eye = glm::vec3(0.4f, 0.8f, 6.0f);
        content.center = glm::vec3(0.4f, 0.8f, 0.0f);
        content.orthoHeight = 3.6f;
        return true;
    }

    // The camera's clip planes: a turned box around the point clouds' scene and one more plane, seven in all. They cut the
    // points by their centres, a double-sided box, whose inside then shows, a see-through sphere and a tilted plane's
    // worth of the rest, per pixel; the ground under them is not clipped. A pick through the cut-away corner of the box
    // hits its inside, and one where the ball is cut away the ground behind it.
    bool buildClip(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        if (!buildPoints(engine, assets, content))
            return false;
        content.probes.clear();
        const auto noTurn = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        const rasm::MaterialHandle shell = createColorMaterial(engine, glm::vec3(0.75f, 0.3f, 0.2f), 0.6f);
        rasm::Material values = engine.getMaterial(shell);
        values.doubleSided = true;
        engine.updateMaterial(shell, values);
        const rasm::EntityHandle open = addEntity(engine, content, "open box", assets.cube, shell, rasm::Transform{glm::vec3(0.0f, 0.75f, 0.7f), noTurn, glm::vec3(1.0f)});
        // One layer of glass: lavapipe draws two of them darker than every GPU does (C32).
        const rasm::MaterialHandle glass = createBlendMaterial(engine, rasm::MaterialType::PBR, glm::vec4(0.3f, 0.8f, 0.5f, 0.5f), rasm::BlendMethod::WEIGHTED);
        values = engine.getMaterial(glass);
        values.doubleSided = false;
        engine.updateMaterial(glass, values);
        addEntity(engine, content, "glass", engine.createMesh(rasm::buildGlyphShape(rasm::GlyphShape::SPHERE)), glass, rasm::Transform{glm::vec3(-1.5f, 0.8f, 0.6f), noTurn, glm::vec3(0.9f)});
        const rasm::MaterialHandle floor = createColorMaterial(engine, glm::vec3(0.45f, 0.45f, 0.5f), 0.9f);
        values = engine.getMaterial(floor);
        values.clipped = false;
        engine.updateMaterial(floor, values);
        const rasm::EntityHandle ground = addEntity(engine, content, "ground", assets.cube, floor, rasm::Transform{glm::vec3(0.0f, -0.55f, -1.5f), noTurn, glm::vec3(9.0f, 0.2f, 9.0f)});
        content.clip = rasm::makeClipBox(glm::dvec3(0.0, 0.0, -1.5), glm::dvec3(2.2, 1.1, 2.45), glm::angleAxis(0.12f, glm::vec3(0.0f, 1.0f, 0.0f)));
        content.clip.planes[content.clip.count++] = {.point = glm::dvec3(-1.6, 0.95, -1.0), .normal = glm::vec3(1.0f, -1.0f, 0.0f)};
        const glm::dvec3 up(0.0, 1.0, 0.0);
        content.probes.push_back({.name = "inside", .point = glm::dvec3(0.1, 0.25, 0.6), .entity = open, .plane = up});
        content.probes.push_back({.name = "unclipped ground", .point = glm::dvec3(2.6, -0.45, 0.6), .entity = ground, .plane = up});
        // A road whose middle is kept is whole across its width, in the image and for a pick past the plane.
        const uint32_t two = 2;
        const uint32_t roadId = 51;
        const glm::dvec3 roadPoints[2] = {{0.9, -0.45, 0.65}, {1.8, -0.45, 0.55}};
        rasm::VectorGeometry road;
        rasm::addVectorLines(road, glm::dvec3(0.0), roadPoints, &two, 1, {}, {}, &roadId);
        addVectorEntity(engine, content, std::move(road), createVectorMaterial(engine, {.color = glm::vec4(0.95f, 0.75f, 0.15f, 1.0f), .width = 0.7f, .widthUnit = rasm::VectorUnit::METRES}));
        content.probes.push_back({.name = "road past the plane", .point = glm::dvec3(1.38, -0.45, 0.9), .entity = content.entities.back(), .feature = roadId, .flags = rasm::PICK_HIT_FEATURE, .pixels = 40.0});
        return true;
    }

    // Weighted blended transparency: three nested see-through spheres around a solid cube, six see-through slices in one
    // mesh (alpha and color by vertex), see-through arrows (a glyph chunk with a BLEND material), all weighted; an
    // additive glow; a sorted pane in front of them all, drawn over the weighted ones. Picks through the spheres: the
    // outer one with minAlpha 0, the inner one (alpha 0.55) with 0.5.
    bool buildWeighted(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        const rasm::MeshHandle sphere = engine.createMesh(rasm::buildGlyphShape(rasm::GlyphShape::SPHERE));
        const glm::vec3 centre(-0.9f, 1.2f, 0.0f);
        const float diameters[3] = {2.4f, 1.6f, 0.9f};
        const glm::vec4 colors[3] = {{0.25f, 0.55f, 0.95f, 0.25f}, {0.2f, 0.9f, 0.45f, 0.35f}, {0.98f, 0.55f, 0.15f, 0.55f}};
        rasm::EntityHandle spheres[3];
        for (uint32_t i = 0; i < 3; ++i)
            spheres[i] = addEntity(engine, content, "shell", sphere, createBlendMaterial(engine, rasm::MaterialType::PBR, colors[i], rasm::BlendMethod::WEIGHTED),
                                   rasm::Transform{centre, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(diameters[i])});
        addEntity(engine, content, "core", assets.cube, createColorMaterial(engine, glm::vec3(0.8f, 0.8f, 0.85f), 0.3f),
                  rasm::Transform{centre, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(0.35f)});

        // Slices across x, in one mesh: back to front from one side only, which sorting cannot fix.
        std::vector<rasm::Vertex> vertices;
        std::vector<uint32_t> indices;
        std::vector<uint32_t> sliceColors;
        for (uint32_t i = 0; i < 6; ++i)
        {
            const float x = 0.6f + 0.25f * static_cast<float>(i);
            const auto first = static_cast<uint32_t>(vertices.size());
            for (uint32_t corner = 0; corner < 4; ++corner)
            {
                rasm::Vertex vertex{};
                vertex.pos = glm::vec3(x, 0.2f + 1.6f * static_cast<float>(corner / 2), -0.8f + 1.6f * static_cast<float>(corner % 2));
                vertex.normal = glm::vec3(1.0f, 0.0f, 0.0f);
                vertices.push_back(vertex);
                const float t = static_cast<float>(i) / 5.0f;
                sliceColors.push_back(rasm::packVertexColor(glm::vec4(t, 0.4f + 0.3f * static_cast<float>(corner % 2), 1.0f - t, 0.3f + 0.2f * static_cast<float>(corner / 2))));
            }
            indices.insert(indices.end(), {first, first + 1, first + 3, first, first + 3, first + 2});
        }
        addEntity(engine, content, "slices", engine.createMesh(rasm::buildMesh(std::move(vertices), std::move(indices), std::move(sliceColors))),
                  createBlendMaterial(engine, rasm::MaterialType::UNLIT, glm::vec4(1.0f), rasm::BlendMethod::WEIGHTED), rasm::Transform{});

        // See-through arrows, always weighted.
        const rasm::MeshHandle arrow = engine.createMesh(rasm::buildGlyphShape(rasm::GlyphShape::ARROW));
        std::vector<glm::vec3> positions;
        std::vector<glm::quat> orientations;
        std::vector<float> scalars;
        for (int z = 0; z < 4; ++z)
        {
            for (int x = 0; x < 8; ++x)
            {
                positions.emplace_back(static_cast<float>(x) * 0.3f - 1.0f, 0.15f, static_cast<float>(z) * 0.3f + 1.3f);
                orientations.push_back(rasm::getGlyphOrientation(glm::vec3(1.0f, 0.6f, static_cast<float>(z) - 1.5f)));
                scalars.push_back(static_cast<float>(x) / 7.0f);
            }
        }
        const rasm::MaterialHandle arrows = engine.createMaterial(rasm::MaterialType::GLYPHS);
        rasm::Material values = engine.getMaterial(arrows);
        values.glyphs = {.colorMode = rasm::PointColorMode::SCALAR, .colormap = engine.createColormap(rasm::ColormapPreset::MAGMA), .range = {.min = 0.0f, .max = 1.0f}};
        values.params[static_cast<uint32_t>(rasm::PbrParam::ALBEDO) + 3] = 0.5f;
        values.alphaMode = rasm::AlphaMode::BLEND;
        engine.updateMaterial(arrows, values);
        addEntity(engine, content, "arrows",
                  engine.createMesh(rasm::buildGlyphChunk(
                      {.shape = arrow, .positions = positions.data(), .orientations = orientations.data(), .scalars = scalars.data(), .count = static_cast<uint32_t>(positions.size())})),
                  arrows, rasm::Transform{});

        addEntity(engine, content, "glow", sphere, createBlendMaterial(engine, rasm::MaterialType::UNLIT, glm::vec4(1.0f, 0.55f, 0.2f, 0.6f), rasm::BlendMethod::ADDITIVE),
                  rasm::Transform{glm::vec3(1.2f, 2.3f, 0.2f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(0.7f)});
        addEntity(engine, content, "pane", assets.cube, createBlendMaterial(engine, rasm::MaterialType::PBR, glm::vec4(0.9f, 0.2f, 0.25f, 0.4f), rasm::BlendMethod::SORTED),
                  rasm::Transform{glm::vec3(-0.2f, 0.9f, 2.2f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(0.9f, 0.6f, 0.02f)});
        addGround(engine, assets, content, 3.0f, glm::vec3(0.4f, 0.4f, 0.38f));

        content.eye = glm::vec3(0.6f, 2.4f, 5.2f);
        content.center = glm::vec3(0.0f, 0.9f, 0.0f);
        content.fovY = 45.0f;
        // Through the shells' centre from the eye: the outer shell's front with minAlpha 0, the inner one's with 0.5.
        const glm::vec3 toEye = glm::normalize(content.eye - centre);
        content.probes.push_back({.name = "outer shell", .point = glm::dvec3(centre + 0.5f * diameters[0] * toEye), .entity = spheres[0], .metres = 0.03, .minAlpha = 0.0f});
        content.probes.push_back({.name = "inner shell", .point = glm::dvec3(centre + 0.5f * diameters[2] * toEye), .entity = spheres[2], .metres = 0.03, .minAlpha = 0.5f});
        return addSunsetLight(engine, assets, content, 1.0f, glm::vec3(0.45f, -0.75f, -0.5f), 3.0f);
    }

    bool buildWeightedOrtho(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        content.orthoHeight = 4.5f;
        return buildWeighted(engine, assets, content);
    }

    // The particles in a shallow mist that the sunset lights, before a row of pillars that go into it: opaque ones, a
    // sorted, a weighted and an additive pane between them. Each kind is fogged its own way.
    bool buildFog(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        if (!buildParticles(engine, assets, content))
            return false;
        addGround(engine, assets, content, 120.0f, glm::vec3(0.45f));
        const rasm::MaterialHandle stone = createColorMaterial(engine, glm::vec3(0.35f, 0.16f, 0.1f), 0.8f);
        const rasm::BlendMethod methods[] = {rasm::BlendMethod::SORTED, rasm::BlendMethod::WEIGHTED, rasm::BlendMethod::ADDITIVE};
        for (uint32_t i = 0; i < 5; ++i)
        {
            const float z = -3.0f - 5.0f * static_cast<float>(i);
            for (const float side : {-1.0f, 1.0f})
                addEntity(engine, content, "pillar", assets.cube, stone, rasm::Transform{glm::vec3(side * (2.0f + 0.5f * static_cast<float>(i)), 2.5f, z), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(0.7f, 5.0f, 0.7f)});
            if (i < 3)
                addEntity(engine, content, "pane", assets.cube, createBlendMaterial(engine, rasm::MaterialType::UNLIT, glm::vec4(getHue(i, 3), 0.5f), methods[i]),
                          rasm::Transform{glm::vec3(-1.2f + 1.2f * static_cast<float>(i), 1.3f, z - 1.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f, 1.6f, 0.05f)});
        }
        content.fog = {.enabled = true, .visibility = 15.0f, .scaleHeight = 1.5f};
        engine.setSceneFog(content.scene, content.fog);
        return true;
    }

    // The particles in air so clear that the fog changes nothing: the fog's shaders draw the same picture as the others.
    bool buildClearFog(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        content.fog = {.enabled = true, .visibility = 1e12f, .skyAmount = 0.0f};
        engine.setSceneFog(content.scene, content.fog);
        return buildParticles(engine, assets, content);
    }

    // Sponza's arcade in a brown smoke of its own color, as thick at every height.
    bool buildSmokySponza(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        content.fog = {.enabled = true, .visibility = 30.0f, .scaleHeight = 0.0f, .color = glm::vec3(0.16f, 0.11f, 0.07f), .fromSky = false};
        engine.setSceneFog(content.scene, content.fog);
        return buildSponza(engine, assets, content);
    }

    // The same and a lamp with a size that gives no light: fog and ambient occlusion in the soft shadows' shaders.
    bool buildSmokySponzaSoft(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        const bool built = buildSmokySponza(engine, assets, content);
        content.local[0] = engine.createLight(rasm::LightType::SPOT, glm::vec3(1.0f), glm::vec3(0.0f, 4.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), 0.0f, 10.0f, glm::radians(20.0f), glm::radians(30.0f));
        content.localCount = 1;
        content.localSizes[0] = 0.5f;
        addLight(engine, content, content.local[0]);
        return built && content.local[0].isValid();
    }

    // A scene with no light and no environment (B38): a lit cube on the ground, shaded by the small ambient term only, and
    // an unlit one.
    bool buildNoLight(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        addGround(engine, assets, content, 3.0f, glm::vec3(0.4f, 0.4f, 0.38f));
        addEntity(engine, content, "lit", assets.cube, createColorMaterial(engine, glm::vec3(0.8f, 0.3f, 0.2f), 0.5f),
                  rasm::Transform{glm::vec3(-1.0f, 0.5f, 0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f)});
        const rasm::MaterialHandle unlit = engine.createMaterial(rasm::MaterialType::UNLIT);
        rasm::Material values = engine.getMaterial(unlit);
        values.params[static_cast<uint32_t>(rasm::PbrParam::ALBEDO) + 0] = 0.2f;
        values.params[static_cast<uint32_t>(rasm::PbrParam::ALBEDO) + 1] = 0.7f;
        values.params[static_cast<uint32_t>(rasm::PbrParam::ALBEDO) + 2] = 0.9f;
        engine.updateMaterial(unlit, values);
        addEntity(engine, content, "unlit", assets.cube, unlit, rasm::Transform{glm::vec3(1.0f, 0.5f, 0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f)});
        content.eye = glm::vec3(0.6f, 2.4f, 5.2f);
        content.center = glm::vec3(0.0f, 0.5f, 0.0f);
        content.fovY = 45.0f;
        return assets.cube.isValid();
    }

    // The picking scene through an orthographic box from the same eye, with a bounded grid just over its ground.
    bool buildOrtho(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        content.orthoHeight = 6.5f;
        content.grid = ORTHO_GRID;
        return buildPicking(engine, assets, content);
    }

    // The tile_streaming test's frame: the streamer's update with each scene's cut, and the tiles it hands out get their
    // boxes at once. The test's image is of the first scene: the second one's cut must not show in it.
    void updateTiles(rasm::Engine &engine, const Assets &assets, const Content &content, rasm::CameraHandle camera)
    {
        const rasm::View views[2] = {{.scene = content.scene, .camera = camera}, {.scene = content.coarseScene, .camera = camera}};
        const rasm::TileCut cuts[2] = {{.scene = content.scene, .tiles = content.cut.data(), .tileCount = static_cast<uint32_t>(content.cut.size())},
                                       {.scene = content.coarseScene, .tiles = &content.tileBoxes[0].tile, .tileCount = 1}};
        content.tiles->setViews(views, 2);
        content.tiles->updateCuts(cuts, 2);
        uint32_t count = 0;
        const rasm::TileHandle *toLoad = content.tiles->getTilesToLoad(count);
        for (uint32_t i = 0; i < count; ++i)
        {
            for (const TileBox &box : content.tileBoxes)
            {
                if (!(box.tile == toLoad[i]))
                    continue;
                const rasm::MaterialHandle material = createColorMaterial(engine, box.color, 0.8f);
                const rasm::EntityHandle entity = engine.createEntity("tile", assets.cube, material, box.transform);
                content.tiles->setTileContent(box.tile, {.entities = &entity, .entityCount = 1, .materials = &material, .materialCount = 1});
            }
        }
    }

    // Example 01's scene: its duck, unlit, seen from its camera.
    bool buildRenderGraph(rasm::Engine &engine, const Assets & /*assets*/, Content &content)
    {
        const rasm::MeshHandle duck = engine.loadMesh("models/obj/rubber_duck/rubber_duck.obj");
        const rasm::TextureHandle albedo = engine.loadTexture("models/obj/rubber_duck/rubber_duck.jpg");
        if (!duck.isValid() || !albedo.isValid())
            return false;
        std::vector<rasm::TextureHandle> textures = {albedo};
        addEntity(engine, content, "duck", duck, engine.createMaterial(rasm::MaterialType::UNLIT, textures), makeTransform(glm::vec3(0.0f, 0.0f, -10.0f), 1.25f));
        content.eye = glm::vec3(0.0f, 0.0f, -1.0f);
        content.center = glm::vec3(0.0f, 0.0f, -10.0f);
        content.fovY = 45.0f;
        return true;
    }

    // A duck whose texture is moved, turned and scaled: from its first frame on, or by an edit when it is already drawn, which
    // takes its run from the shader of plain materials to the complete one (P60).
    bool addScrolledDuck(rasm::Engine &engine, const Assets &assets, Content &content, bool later)
    {
        const rasm::MeshHandle duck = engine.loadMesh("models/obj/rubber_duck/rubber_duck.obj");
        const rasm::TextureHandle albedo = engine.loadTexture("models/obj/rubber_duck/rubber_duck.jpg");
        if (!duck.isValid() || !albedo.isValid())
            return false;
        std::vector<rasm::TextureHandle> textures = {albedo};
        const rasm::MaterialHandle material = engine.createMaterial(rasm::MaterialType::PBR, textures);
        rasm::Material values = engine.getMaterial(material);
        values.textureTransforms[static_cast<uint32_t>(rasm::PbrSlot::ALBEDO)] = {.offset = glm::vec2(0.3f, 0.2f), .rotation = 0.6f, .scale = glm::vec2(1.5f)};
        if (later)
        {
            content.edited = material;
            content.edit = values;
        }
        else
        {
            engine.updateMaterial(material, values);
        }
        addEntity(engine, content, "duck", duck, material, makeTransform(glm::vec3(0.0f, 0.0f, -10.0f), 1.25f));
        content.eye = glm::vec3(0.0f, 0.0f, -1.0f);
        content.center = glm::vec3(0.0f, 0.0f, -10.0f);
        content.fovY = 45.0f;
        return addSunsetLight(engine, assets, content, 1.0f, glm::vec3(0.45f, -0.75f, -0.5f), 3.0f);
    }

    bool buildScrolledDuck(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        return addScrolledDuck(engine, assets, content, false);
    }

    bool buildDuckScrolledLater(rasm::Engine &engine, const Assets &assets, Content &content)
    {
        return addScrolledDuck(engine, assets, content, true);
    }

    // Example 04 draws no scene.
    bool buildNothing(rasm::Engine & /*engine*/, const Assets & /*assets*/, Content & /*content*/)
    {
        return true;
    }

    // What the example graphs' passes keep between frames: made once for the run's engine.
    struct ExampleGraphState
    {
        rasm::RenderTargetHandle scene;
        rasm::RenderTargetHandle trail;
        rasm::RenderTargetHandle composite;
        rasm::PipelineHandle present;
        rasm::PipelineHandle trailPipeline;
        rasm::PipelineHandle background;
        rasm::BufferHandle particles;
        rasm::PipelineHandle animate;
        rasm::PipelineHandle draw;
    };

    ExampleGraphState exampleGraph;

    // Records one full-screen triangle that samples two bindless textures, as example 01 does.
    void drawFullScreen(rasm::RenderContext &ctx, rasm::PipelineHandle pipeline, uint32_t first, uint32_t second)
    {
        const rasm::CommandBufferHandle commandBuffer = ctx.getCommandBuffer();
        const uint32_t indices[2] = {first, second};
        ctx.bindPipeline(commandBuffer, pipeline);
        ctx.bindTextures(commandBuffer, pipeline);
        ctx.pushConstants(commandBuffer, pipeline, indices, sizeof(indices), 0);
        ctx.draw(commandBuffer, 3);
    }

    // Two graphs of one scene, camera and target share its scene view. Only the first has TAA: its jitter must not reach
    // the second (D27), whose image is then one without TAA.
    bool buildSharedViewPasses(rasm::Engine &engine, const Content &content, rasm::CameraHandle camera, rasm::RenderGraph &graph)
    {
        const rasm::RenderTargetHandle target = engine.createRenderTarget({
            .name = "shared_hdr",
            .swapchainScale = 1.0f,
            .colorFormats = {rasm::SCENE_COLOR_FORMAT, rasm::MOTION_FORMAT},
            .depthFormat = rasm::Format::D32_SFLOAT,
        });
        rasm::RenderGraph jittered = engine.createRenderGraph();
        if (!target.isValid() || !engine.addScenePasses(jittered, content.scene, camera, target) || !engine.addScenePasses(graph, content.scene, camera, target))
            return false;
        const rasm::RenderTargetHandle resolved = engine.addTaaPass(jittered, target, camera);
        if (!resolved.isValid() || !engine.addToneMapPass(jittered, resolved, camera))
            return false;
        engine.waitForLoads();
        for (int i = 0; i < 3; ++i)
            jittered.execute(camera);
        const rasm::RenderTargetHandle bloom = engine.addBloomPasses(graph, target, camera);
        return bloom.isValid() && engine.addToneMapPass(graph, target, camera, bloom);
    }

    // examples/01_render_graph's graph: the scene passes into an HDR target, a history target that keeps a fading trail,
    // a pass with two color attachments, and the present pass that samples both. Its shaders are the example's.
    bool buildRenderGraphPasses(rasm::Engine &engine, const Content &content, rasm::CameraHandle camera, rasm::RenderGraph &graph)
    {
        const rasm::Format colorFormat = engine.getRenderContext().getSwapchainImageFormat();
        exampleGraph.scene = graph.createRenderTarget({.name = "offscreen_rt", .swapchainScale = 1.0f, .colorFormats = {rasm::SCENE_COLOR_FORMAT}, .depthFormat = rasm::Format::D32_SFLOAT});
        if (!engine.addScenePasses(graph, content.scene, camera, exampleGraph.scene))
            return false;
        const std::string fullScreenTriangle = R"(
            struct VSOutput
            {
                float4 Pos : SV_POSITION;
                float2 UV : TEXCOORD0;
            };

            [shader("vertex")]
            VSOutput vertMain(uint vertexID : SV_VertexID)
            {
                VSOutput output;
                output.UV = float2((vertexID << 1) & 2, vertexID & 2);
                output.Pos = float4(output.UV.x * 2.0 - 1.0, 1.0 - output.UV.y * 2.0, 0.0, 1.0);
                return output;
            }

            #include "gpuPtr.slang"

            struct PushConstants
            {
                uint2 indices;
            };

            [[vk::push_constant]]
            ConstantBuffer<PushConstants> pc;
        )";
        exampleGraph.present = engine.createPipeline("present", fullScreenTriangle + R"(
            [shader("fragment")]
            float4 fragMain(VSOutput input) : SV_TARGET
            {
                float4 color = getTexture(pc.indices[0]).Sample(input.UV);
                float mask = getTexture(pc.indices[1]).Sample(input.UV).r;
                if (mask < 0.5)
                    return float4(0.0, 1.0, 0.0, 1.0);
                return float4(color.rgb, 1.0);
            }
        )");
        graph.addPass(
            "Trail",
            [colorFormat](rasm::PassBuilder &builder)
            {
                exampleGraph.trail = builder.createRenderTarget({.name = "trail_rt", .swapchainScale = 1.0f, .colorFormats = {colorFormat}, .depthFormat = rasm::Format::D32_SFLOAT, .history = true});
                builder.read(exampleGraph.scene);
                builder.readPrevious(exampleGraph.trail);
                builder.write(exampleGraph.trail);
            },
            [](rasm::RenderContext &ctx)
            {
                drawFullScreen(ctx, exampleGraph.trailPipeline, ctx.getBindlessTextureIndex(ctx.getRenderTargetTexture(exampleGraph.scene)),
                               ctx.getBindlessTextureIndex(ctx.getPreviousRenderTargetTexture(exampleGraph.trail)));
            });
        exampleGraph.trailPipeline = engine.createPipeline("trail", fullScreenTriangle + R"(
            [shader("fragment")]
            float4 fragMain(VSOutput input) : SV_TARGET
            {
                float4 current = getTexture(pc.indices[0]).Sample(input.UV);
                float4 previous = getTexture(pc.indices[1]).Sample(input.UV);
                return max(current, previous * 0.85);
            }
        )",
                                                           exampleGraph.trail);
        graph.addPass(
            "Background",
            [colorFormat](rasm::PassBuilder &builder)
            {
                exampleGraph.composite = builder.createRenderTarget({.name = "composite_rt", .swapchainScale = 1.0f, .colorFormats = {colorFormat, rasm::Format::R8G8B8A8_UNORM}, .depthFormat = rasm::Format::D32_SFLOAT});
                builder.read(exampleGraph.trail);
                builder.write(exampleGraph.composite);
            },
            [](rasm::RenderContext &ctx)
            { drawFullScreen(ctx, exampleGraph.background, ctx.getBindlessTextureIndex(ctx.getRenderTargetTexture(exampleGraph.trail)), 0); });
        exampleGraph.background = engine.createPipeline("background", fullScreenTriangle + R"(
            struct Targets
            {
                float4 color : SV_TARGET0;
                float4 mask : SV_TARGET1;
            };

            [shader("fragment")]
            Targets fragMain(VSOutput input)
            {
                Targets targets;
                targets.color = getTexture(pc.indices[0]).Sample(input.UV);
                targets.mask = float4(targets.color.a < 0.5 ? 0.0 : 1.0);
                return targets;
            }
        )",
                                                        exampleGraph.composite);
        graph.addPass(
            "Present",
            [](rasm::PassBuilder &builder)
            {
                builder.read(exampleGraph.composite);
                builder.writeSwapchain();
            },
            [](rasm::RenderContext &ctx)
            {
                drawFullScreen(ctx, exampleGraph.present, ctx.getBindlessTextureIndex(ctx.getRenderTargetTexture(exampleGraph.composite, 0)),
                               ctx.getBindlessTextureIndex(ctx.getRenderTargetTexture(exampleGraph.composite, 1)));
            });
        return exampleGraph.present.isValid() && exampleGraph.trailPipeline.isValid() && exampleGraph.background.isValid();
    }

    struct ComputePushConstants
    {
        uint64_t positions;
        uint32_t count;
        float time;
    };

    struct ComputeDrawPushConstants
    {
        uint64_t positions;
        float aspect;
        uint32_t count;
    };

    // examples/04_compute's graph: a compute pass writes a storage buffer of positions, at the time of the example's
    // frame 10, and a draw pass pulls its triangles' corners from it. Its shaders are the example's.
    bool buildComputePasses(rasm::Engine &engine, const Content & /*content*/, rasm::CameraHandle /*camera*/, rasm::RenderGraph &graph)
    {
        constexpr uint32_t PARTICLE_COUNT = 4096;
        constexpr float TIME = 10.0f / 60.0f;
        if (!exampleGraph.particles.isValid())
        {
            exampleGraph.particles = engine.createBuffer({.name = "Particle Positions", .usage = rasm::BufferUsage::STORAGE, .size = uint64_t{PARTICLE_COUNT} * 2 * sizeof(float)});
            exampleGraph.animate = engine.createComputePipeline("animate", R"(
                #include "gpuPtr.slang"

                struct PushConstants
                {
                    GpuPtr<float2> positions;
                    uint count;
                    float time;
                };

                [[vk::push_constant]]
                ConstantBuffer<PushConstants> pc;

                [shader("compute")]
                [numthreads(64, 1, 1)]
                void compMain(uint3 id : SV_DispatchThreadID)
                {
                    uint i = id.x;
                    if (i >= pc.count)
                        return;
                    float radius = sqrt((i + 0.5) / pc.count) * (0.85 + 0.1 * sin(pc.time * 2.0 - i * 0.004));
                    float angle = i * 2.39996 + pc.time * 0.3;
                    pc.positions[i] = float2(cos(angle), sin(angle)) * radius;
                }
            )");
            exampleGraph.draw = engine.createPipeline("particles", R"(
                #include "gpuPtr.slang"

                struct PushConstants
                {
                    GpuPtr<float2> positions;
                    float aspect;
                    uint count;
                };

                [[vk::push_constant]]
                ConstantBuffer<PushConstants> pc;

                struct VSOutput
                {
                    float4 pos : SV_POSITION;
                    float3 color : COLOR0;
                };

                [shader("vertex")]
                VSOutput vertMain(uint vertexID : SV_VertexID)
                {
                    uint particle = vertexID / 3;
                    uint corner = vertexID % 3;
                    float angle = corner * 2.0943951;
                    float2 offset = float2(cos(angle), sin(angle)) * 0.008;
                    float2 center = pc.positions[particle];
                    VSOutput output;
                    output.pos = float4((center.x + offset.x) / pc.aspect, center.y + offset.y, 0.0, 1.0);
                    float t = float(particle) / pc.count;
                    output.color = 0.5 + 0.5 * cos(6.2831853 * (t + float3(0.0, 0.33, 0.67)));
                    return output;
                }

                [shader("fragment")]
                float4 fragMain(VSOutput input) : SV_TARGET
                {
                    return float4(input.color, 1.0);
                }
            )");
        }
        if (!exampleGraph.particles.isValid() || !exampleGraph.animate.isValid() || !exampleGraph.draw.isValid())
            return false;
        const uint64_t positions = engine.getRenderContext().getGpuReference(exampleGraph.particles);
        graph.addComputePass(
            "Animate",
            [](rasm::PassBuilder &builder)
            { builder.write(exampleGraph.particles); },
            [positions](rasm::RenderContext &ctx)
            {
                const rasm::CommandBufferHandle commandBuffer = ctx.getCommandBuffer();
                const ComputePushConstants pushConstants = {.positions = positions, .count = PARTICLE_COUNT, .time = TIME};
                ctx.bindPipeline(commandBuffer, exampleGraph.animate);
                ctx.pushConstants(commandBuffer, exampleGraph.animate, &pushConstants, sizeof(pushConstants));
                ctx.dispatch(commandBuffer, PARTICLE_COUNT / 64);
            });
        graph.addPass(
            "Draw",
            [](rasm::PassBuilder &builder)
            {
                builder.read(exampleGraph.particles);
                builder.writeSwapchain();
            },
            [positions](rasm::RenderContext &ctx)
            {
                const rasm::CommandBufferHandle commandBuffer = ctx.getCommandBuffer();
                const ComputeDrawPushConstants pushConstants = {.positions = positions, .aspect = static_cast<float>(WIDTH) / static_cast<float>(HEIGHT), .count = PARTICLE_COUNT};
                ctx.bindPipeline(commandBuffer, exampleGraph.draw);
                ctx.pushConstants(commandBuffer, exampleGraph.draw, &pushConstants, sizeof(pushConstants));
                ctx.draw(commandBuffer, PARTICLE_COUNT * 3);
            });
        return true;
    }

    // clang-format off
    const ImageTest TESTS[] = {
        // Every backend's first tests (phase 6): a clear and a full-screen pass, with no renderer, and the pass again
        // through a hidden window's swapchain, compared with the pass drawn offscreen by the same backend. The clear's sRGB
        // encoding may round a channel the other way on another driver. The pass's blend rounds differently per driver:
        // the RTX 3060 (Vulkan and D3D12 alike) lands one pixel 3 off lavapipe, in the dark blue rings, and WARP 1 off.
        // The window's test comes after the headless ones: a device with a window after a headless one in the same
        // process crashed on Vulkan (B41).
        {.name = "backend_clear",       .build = nullptr, .threshold = 1, .fraction = 0.0,   .scene = BackendScene::CLEAR},
        {.name = "backend_fullscreen",  .build = nullptr, .threshold = 3, .fraction = 0.0,   .scene = BackendScene::FULLSCREEN},
        {.name = "backend_present",     .build = nullptr, .threshold = 0, .fraction = 0.0,   .sameAs = "backend_fullscreen", .scene = BackendScene::FULLSCREEN, .window = true},
        {.name = "backend_present_mailbox", .build = nullptr, .threshold = 0, .fraction = 0.0, .sameAs = "backend_fullscreen", .scene = BackendScene::FULLSCREEN, .window = true, .presentMode = rasm::PresentMode::MAILBOX},
        {.name = "backend_present_immediate", .build = nullptr, .threshold = 0, .fraction = 0.0, .sameAs = "backend_fullscreen", .scene = BackendScene::FULLSCREEN, .window = true, .presentMode = rasm::PresentMode::IMMEDIATE},
        {.name = "backend_texture",     .build = nullptr, .threshold = 3, .fraction = 0.0,   .scene = BackendScene::TEXTURE},
        {.name = "backend_storage",     .build = nullptr, .threshold = 3, .fraction = 0.0,   .scene = BackendScene::STORAGE},
        // The graphs of examples 01 and 04, with their shaders: the scene passes of an unlit duck, a history target and
        // two color attachments sampled by later passes; a compute pass that writes a storage buffer a draw then reads.
        // Each GPU filters the duck's minified texture anisotropically its own way: against lavapipe, 0.25 % of the
        // pixels are more than 16 off on WARP, 0.31 % with D3D12 and 0.24 % with Vulkan on an RTX 3060, whose two APIs
        // match pixel for pixel with anisotropy off. The particles are triangles of 1 to 2 pixels whose corners come from
        // sin and cos, which each compiler rounds its own way, so whole pixels flip: 0.22 % on WARP, 0.40 % and 0.33 %
        // with D3D12 and Vulkan on the RTX 3060.
        // WebGPU (phase 6 PR 10) draws the same duck: 0.40 % of the pixels more than 16 off with Dawn on D3D12 on the RTX
        // 3060, 0.30 % with Dawn on Vulkan there (the same anisotropic filtering as D3D12 and Vulkan), 0.09 % with Dawn on
        // lavapipe, whose Tint-made code rounds the minified texture's mip a little apart from Slang's. These shares were
        // measured with the model before the duck, whose texture had more detail.
        {.name = "render_graph",  .build = buildRenderGraph,   .threshold = 16, .fraction = 0.004, .passes = buildRenderGraphPasses, .webgpuThreshold = 16,
         .webgpuFraction = 0.005},
        {.name = "compute",       .build = buildNothing,       .threshold = 3, .fraction = 0.005, .passes = buildComputePasses},
        // D3D12 (phase 6 PR 7) runs the scenes of examples 02 (a glTF model, image-based light, the sun's cascades), 09 (its
        // materials), 11 (clustered lights) and the shadows of local lights. Each rasterizer filters a texture seen at a
        // slant anisotropically its own way, so against lavapipe some textured pixels land more than 16 off; the
        // tolerance is the larger of WARP's and the RTX 3060's share, plus a tenth. With anisotropy off, D3D12 and Vulkan
        // on the RTX 3060 match in every one of these scenes to 1 level. More than 16 off, on WARP and on the RTX 3060:
        // helmet_ibl 0.94 % and 1.28 % (the helmet's detail, the ground's grain at a slant), many_lights 0.50 % and
        // 0.50 %, local_shadows 0.26 % and 0.23 %, materials 0.57 % and 0.71 %.
        // Phase 6 PR 8a adds the scenes of the GPU features (meshlets and mesh shaders, the compute points, glyphs and
        // weighted transparency), of animation, particles and decals, and Sponza, the same way: the share of the pixels more
        // than 16 off on WARP 1.0.22 or the RTX 3060, whichever is larger, plus a tenth of a percent. Sponza's leaves and the
        // glyphs' thin shapes flip whole pixels between rasterizers: 2.2 %, and 2.5 to 5.3 % for the glyph tests, where the
        // RTX 3060's own Vulkan is 9 to 12 % off lavapipe at 3 levels. A test compared with another test of the same run
        // (sameAs) keeps its tolerance, but mesh_sponza on WARP, whose mesh shaders round a few positions of the alpha-tested
        // leaves and the chains differently from its vertex shaders (0.29 % or 0.43 % past 3 levels; the RTX 3060: none).
        // WARP draws one of two images, the same one for a whole run, by the machine it runs on (C25), so the tolerance of
        // such a test holds both: mesh_taa has 0.008 % or 0.010 %. WebGPU and Metal keep a tolerance of their own there.
        // Phase 6 PR 8b runs every other test on D3D12 the same way: T 16, and the larger of WARP's and the RTX 3060's share
        // of the pixels past it, plus a tenth of a percent. With anisotropy off, D3D12 renders each of them on the RTX 3060
        // as Vulkan does there, to 1 level, but three kinds. MSAA's alpha-to-coverage: NVIDIA's D3D12 driver spreads a
        // coverage over the 4 samples its own way (msaa4 0.28 %, sponza_msaa4 1.35 %, points_msaa4 0.26 % of the pixels
        // more than 3 off its Vulkan, at the cut-outs' edges), and so does WARP (msaa4 0.41 % past 16 against lavapipe,
        // the RTX 3060 0.85 %). The labels and draped lines under TAA (labels_taa, draped_taa: 0.2 %, up to 43 levels,
        // on the glyphs' and lines' edges, the same before TAA's history kept the sampler; no row is offset). And
        // mesh_msaa4 on WARP, whose mesh shaders round a few leaf positions differently from its vertex shaders (0.36 %
        // or 0.47 % past 3 levels; the RTX 3060: none).
        // WebGPU (phase 6 PR 11) culls the scene into draw slots and binds each material's textures: it runs the scenes of
        // examples 02, 09 and 11, as D3D12 does. Dawn on lavapipe draws each like Vulkan on lavapipe, inside the default
        // tolerance. On the RTX 3060 the tolerance is the larger share of the pixels more than 16 off with Dawn's D3D12
        // and Vulkan backends, plus a tenth of a percent: the same anisotropic filtering as D3D12 and Vulkan there
        // (helmet_ibl 1.27 % and 1.29 %, alpha_modes 1.02 % and 0.76 %, taa 0.54 % and 0.46 %, bloom 0.28 % and 0.28 %,
        // many_lights 0.50 % and 0.50 %, ktx2 0.57 % and 0.57 %, cooked_helmet 1.29 % and 1.31 %, debug_normals 0.81 %
        // and 0.84 %, materials 0.71 % and 0.65 %, sponza 2.17 % and 2.39 %). MSAA waits for phase 6 PR 12: its frames
        // allocate on the heap (B49).
        {.name = "helmet_ibl",    .build = buildHelmet, .d3d12Threshold = 16, .d3d12Fraction = 0.014, .webgpuThreshold = 16, .webgpuFraction = 0.014},
        {.name = "sponza",        .build = buildSponza, .d3d12Threshold = 16, .d3d12Fraction = 0.0228, .webgpuThreshold = 16, .webgpuFraction = 0.0249, .metalThreshold = 16,
         .metalFraction = 0.031},
        {.name = "alpha_modes",   .build = buildAlphaModes, .d3d12Threshold = 16, .d3d12Fraction = 0.0113, .webgpuThreshold = 16, .webgpuFraction = 0.0113},
        {.name = "msaa4",         .build = buildAlphaModes,    .samples = 4, .d3d12Threshold = 16, .d3d12Fraction = 0.0095},
        {.name = "sponza_msaa4",  .build = buildSponza,        .samples = 4, .d3d12Threshold = 16, .d3d12Fraction = 0.0192, .metalThreshold = 16, .metalFraction = 0.0259},
        {.name = "taa",           .build = buildHelmet,        .taa = true, .frames = 16, .d3d12Threshold = 16, .d3d12Fraction = 0.0065, .webgpuThreshold = 16,
         .webgpuFraction = 0.0065},
        {.name = "bloom",         .build = buildEmissive,      .bloom = true, .d3d12Threshold = 16, .d3d12Fraction = 0.0038, .webgpuThreshold = 16,
         .webgpuFraction = 0.0038},
        {.name = "bloom_firefly", .build = buildFirefly,       .bloom = true},
        // Occlusion from the depth of cut-outs and far walls, from parallel rays, and from a mesh shader's depth.
        {.name = "occlusion",     .build = buildSponza,        .occlusion = true, .d3d12Threshold = 16, .d3d12Fraction = 0.0228, .webgpuThreshold = 16, .webgpuFraction = 0.0249, .metalThreshold = 16,
         .metalFraction = 0.031},
        {.name = "occlusion_ortho", .build = buildHelmetOrtho, .occlusion = true, .d3d12Threshold = 16, .d3d12Fraction = 0.014, .webgpuThreshold = 16, .webgpuFraction = 0.014},
        // The arcade's vaults see little of the sky. 66 frames ask every direction once; far away, the cells are the same.
        {.name = "environment_shadows", .build = buildSponza,  .environmentShadows = true, .frames = 66, .d3d12Threshold = 16, .d3d12Fraction = 0.0228, .webgpuThreshold = 16, .webgpuFraction = 0.0249,
         .metalThreshold = 16, .metalFraction = 0.031},
        {.name = "environment_shadows_far", .build = buildSponza, .environmentShadows = true, .frames = 66, .origin = FAR_ORIGIN, .threshold = 8, .fraction = 0.004, .sameAs = "environment_shadows"},
        // The arcade is dark: its exposure goes up, by what its tiles measure. The brighter image shows more of sponza's
        // filtering differences: 2.64 % of the pixels past 16 levels on WARP, 3.3 % on an Apple M4.
        {.name = "auto_exposure", .build = buildSponza,        .autoExposure = true, .d3d12Threshold = 16, .d3d12Fraction = 0.0274, .webgpuThreshold = 16, .webgpuFraction = 0.034, .metalThreshold = 16,
         .metalFraction = 0.034},
        {.name = "sky",           .build = buildSky,           .frames = 8, .d3d12Threshold = 16, .d3d12Fraction = 0.0035, .webgpuThreshold = 16, .webgpuFraction = 0.0035},
        {.name = "sky_later",     .build = buildSkyLater,      .frames = 8, .threshold = 0, .fraction = 0.0, .sameAs = "sky"},
        {.name = "many_lights",   .build = buildManyLights, .d3d12Threshold = 16, .d3d12Fraction = 0.0055, .webgpuThreshold = 16, .webgpuFraction = 0.006},
        {.name = "local_shadows", .build = buildLocalShadows, .d3d12Threshold = 16, .d3d12Fraction = 0.0029},
        {.name = "flat_normals",  .build = buildFlatNormals,   .sameAs = "local_shadows"},
        {.name = "soft_shadows",  .build = buildSoftShadows,   .d3d12Threshold = 16, .d3d12Fraction = 0.0057, .webgpuThreshold = 16, .webgpuFraction = 0.0057, .metalThreshold = 16, .metalFraction = 0.0057},
        {.name = "soft_shadows_far", .build = buildSoftShadows, .origin = FAR_ORIGIN, .threshold = 8, .fraction = 0.002, .sameAs = "soft_shadows"},
        {.name = "soft_corners",  .build = buildSoftCorners,   .d3d12Threshold = 16, .d3d12Fraction = 0.0041, .webgpuThreshold = 16, .webgpuFraction = 0.0041, .metalThreshold = 16, .metalFraction = 0.0041},
        {.name = "soft_nowhere",  .build = buildSoftNowhere,   .threshold = 1, .fraction = 0.0, .sameAs = "local_shadows"},
        // Hard texel edges everywhere, which lavapipe softens (C26): 3.2 % of the pixels past 16 levels on an Apple M4, but
        // 0.13 % past 48, where one quad with a wrong wrap mode or a wrongly lit dome is 0.7 % or more.
        {.name = "texture_settings", .build = buildTextureSettings, .d3d12Threshold = 48, .d3d12Fraction = 0.003},
        {.name = "ktx2",          .build = buildKtx2, .d3d12Threshold = 16, .d3d12Fraction = 0.0067, .webgpuThreshold = 16, .webgpuFraction = 0.0067, .metalThreshold = 16,
         .metalFraction = 0.0104},
        {.name = "cooked_helmet", .build = buildCookedHelmet, .d3d12Threshold = 16, .d3d12Fraction = 0.014, .webgpuThreshold = 16, .webgpuFraction = 0.0141},
        {.name = "debug_normals", .build = buildHelmet,        .view = rasm::DebugView::NORMALS, .d3d12Threshold = 16, .d3d12Fraction = 0.0091,
         .webgpuThreshold = 16, .webgpuFraction = 0.0094},
        {.name = "determinism",   .build = buildHelmet,        .threshold = 0, .fraction = 0.0, .sameAs = "helmet_ibl"},
        // A second scene of the helmet differs from the first by up to 4 levels, also without the growth.
        {.name = "pool_growth",   .build = buildHelmetPoolGrows, .threshold = 4, .fraction = 0.0, .sameAs = "helmet_ibl"},
        {.name = "skinning",      .build = buildSkinning,      .time = 1.25, .d3d12Threshold = 16, .d3d12Fraction = 0.0052},
        {.name = "animation_blend", .build = buildAnimationBlend, .time = 1.25, .d3d12Threshold = 16, .d3d12Fraction = 0.0066},
        // Attachments placed by the Animate pass, each checked by a pick probe against the CPU sampler.
        {.name = "attachments",   .build = buildAttachments,   .time = 0.6, .picks = true, .d3d12Threshold = 16, .d3d12Fraction = 0.0064},
        {.name = "turning",       .build = buildTurningInPose, .time = 0.7, .d3d12Threshold = 16, .d3d12Fraction = 0.0064, .webgpuThreshold = 16, .webgpuFraction = 0.0025, .metalThreshold = 16, .metalFraction = 0.0025},
        {.name = "turning_root",  .build = buildTurningByRoot, .time = 0.7, .threshold = 2, .fraction = 0.0005, .sameAs = "turning"},
        {.name = "attachments_taa", .build = buildAttachments, .taa = true, .frames = 16, .time = 0.6, .picks = true, .d3d12Threshold = 16, .d3d12Fraction = 0.0033},
        // Particles spawned by one step at their own times, sorted, weighted, soft against the crates; then made again.
        {.name = "particles",     .build = buildParticles,     .time = 2.0, .d3d12Threshold = 16, .d3d12Fraction = 0.0038},
        {.name = "fog",           .build = buildFog,           .time = 2.0, .d3d12Threshold = 16, .d3d12Fraction = 0.004},
        {.name = "fog_far",       .build = buildFog,           .time = 2.0, .origin = FAR_ORIGIN, .threshold = 8, .fraction = 0.002, .sameAs = "fog"},
        {.name = "fog_clear",     .build = buildClearFog,      .time = 2.0, .threshold = 1, .fraction = 0.0, .sameAs = "particles"},
        {.name = "export_fog",    .build = buildFog,           .time = 2.0, .exportTile = 128},
        {.name = "export_fog_single", .build = buildFog,       .time = 2.0, .sameAs = "export_fog", .exportTile = 4096},
        {.name = "particles_taa", .build = buildParticles,     .taa = true, .frames = 16, .time = 2.0, .d3d12Threshold = 16, .d3d12Fraction = 0.0014},
        {.name = "particles_determinism", .build = buildParticlesAgain, .time = 2.0, .threshold = 0, .fraction = 0.0, .sameAs = "particles"},
        {.name = "particles_alone", .build = buildParticlesAlone, .time = 2.0, .d3d12Threshold = 16, .d3d12Fraction = 0.0011},
        // With ambient occlusion and TAA: the variant with all of them. Not between the particle tests, which share a scene: its time of 0 would
        // turn their clock back.
        {.name = "fog_occlusion", .build = buildSmokySponza,   .taa = true, .occlusion = true, .frames = 16, .d3d12Threshold = 16, .d3d12Fraction = 0.0228, .webgpuThreshold = 16, .webgpuFraction = 0.0249,
         .metalThreshold = 16, .metalFraction = 0.031},
        {.name = "fog_occlusion_soft", .build = buildSmokySponzaSoft, .taa = true, .occlusion = true, .frames = 16, .threshold = 2, .fraction = 0.0005, .sameAs = "fog_occlusion"},
        // Decals projected from oriented boxes: albedo, normal and ORM maps, priority, the angle fade, an entity that
        // takes none, mips from the surface's own derivatives at a grazing angle.
        {.name = "decals",        .build = buildDecals, .d3d12Threshold = 16, .d3d12Fraction = 0.0022},
        {.name = "decals_taa",    .build = buildDecals,        .taa = true, .frames = 16, .d3d12Threshold = 16, .d3d12Fraction = 0.0018},
        {.name = "decals_msaa4",  .build = buildDecals,        .samples = 4, .d3d12Threshold = 16, .d3d12Fraction = 0.0019},
        {.name = "morph",         .build = buildMorph, .d3d12Threshold = 16, .d3d12Fraction = 0.0081},
        {.name = "node_anim",     .build = buildNodeAnimation, .time = 0.3, .d3d12Threshold = 16, .d3d12Fraction = 0.002},
        {.name = "materials",     .build = buildMaterials, .d3d12Threshold = 16, .d3d12Fraction = 0.0078, .webgpuThreshold = 16, .webgpuFraction = 0.0081},
        {.name = "material_scroll", .build = buildScrolledDuck, .threshold = 16, .fraction = 0.004},
        {.name = "material_edit", .build = buildDuckScrolledLater, .threshold = 0, .fraction = 0.0, .sameAs = "material_scroll"},
        {.name = "views",         .build = buildViews,         .views = true, .d3d12Threshold = 16, .d3d12Fraction = 0.0137},
        {.name = "views_window2", .build = buildViews,         .views = true, .secondWindow = true, .d3d12Threshold = 16, .d3d12Fraction = 0.0147},
        {.name = "views_shadows", .build = buildViews,         .views = true, .viewShadows = true, .d3d12Threshold = 16, .d3d12Fraction = 0.0135},
        {.name = "tile_streaming", .build = buildTiles, .d3d12Threshold = 16, .d3d12Fraction = 0.0053},
        {.name = "terrain",       .build = buildTerrain, .d3d12Threshold = 16, .d3d12Fraction = 0.0012},
        {.name = "vectors",       .build = buildVectors, .d3d12Threshold = 16, .d3d12Fraction = 0.0035},
        {.name = "vectors_msaa4", .build = buildVectors,       .samples = 4, .d3d12Threshold = 16, .d3d12Fraction = 0.0033},
        {.name = "vectors_taa",   .build = buildVectors,       .taa = true, .frames = 16, .d3d12Threshold = 16, .d3d12Fraction = 0.0024},
        {.name = "labels",        .build = buildLabels, .d3d12Threshold = 16, .d3d12Fraction = 0.0068},
        {.name = "labels_msaa4",  .build = buildLabels,        .samples = 4, .d3d12Threshold = 16, .d3d12Fraction = 0.0066},
        {.name = "labels_taa",    .build = buildLabels,        .taa = true, .frames = 16, .d3d12Threshold = 16, .d3d12Fraction = 0.0065},
        {.name = "draped",        .build = buildDraped, .d3d12Threshold = 16, .d3d12Fraction = 0.005},
        {.name = "draped_msaa4",  .build = buildDraped,        .samples = 4, .d3d12Threshold = 16, .d3d12Fraction = 0.0047},
        {.name = "draped_taa",    .build = buildDraped,        .taa = true, .frames = 16, .d3d12Threshold = 16, .d3d12Fraction = 0.0042},
        // Picks of the scene as drawn: with MSAA and TAA the answer is the pixel's centre without jitter, the same.
        {.name = "picking",       .build = buildPicking,       .time = 0.5, .pointer = true, .picks = true, .d3d12Threshold = 16, .d3d12Fraction = 0.004},
        {.name = "picking_msaa4", .build = buildPicking,       .samples = 4, .time = 0.5, .picks = true, .d3d12Threshold = 16, .d3d12Fraction = 0.0033},
        {.name = "picking_taa",   .build = buildPicking,       .taa = true, .frames = 16, .time = 0.5, .picks = true, .d3d12Threshold = 16, .d3d12Fraction = 0.0033},
        // Orthographic views: the picking scene from the same eye (shadows, Hi-Z, terrain, skinning, vectors and labels in
        // pixels, picks), with a bounded grid just over its ground. The grid tests: levels from 1 cm cells to the horizon,
        // under perspective, an oblique orthographic box, MSAA and TAA.
        {.name = "ortho",         .build = buildOrtho,         .time = 0.5, .picks = true, .d3d12Threshold = 16, .d3d12Fraction = 0.0026},
        {.name = "ortho_taa",     .build = buildOrtho,         .taa = true, .frames = 16, .time = 0.5, .picks = true, .d3d12Threshold = 16, .d3d12Fraction = 0.002},
        {.name = "grid",          .build = buildGrid, .d3d12Threshold = 16, .d3d12Fraction = 0.0029},
        {.name = "grid_ortho",    .build = buildGridOrtho, .d3d12Threshold = 16, .d3d12Fraction = 0.0079},
        {.name = "grid_msaa4",    .build = buildGrid,          .samples = 4, .d3d12Threshold = 16, .d3d12Fraction = 0.0026},
        {.name = "grid_taa",      .build = buildGrid,          .taa = true, .frames = 16, .d3d12Threshold = 16, .d3d12Fraction = 0.0021},
        // Point clouds: a triangle a point, cut to its shape, or the compute path for the small ones; LOD by prefix;
        // colormaps; picks of single points.
        {.name = "points",        .build = buildPoints,        .picks = true, .d3d12Threshold = 16, .d3d12Fraction = 0.0035},
        {.name = "points_msaa4",  .build = buildPoints,        .samples = 4, .picks = true, .d3d12Threshold = 16, .d3d12Fraction = 0.0037,
         .webgpuThreshold = 16, .webgpuFraction = 0.0078}, // WebGPU draws points by triangles: D3D12's triangles take 0.68 % (points_msaa4_triangles), Dawn on D3D12 0.42 %
        {.name = "points_taa",    .build = buildPoints,        .taa = true, .frames = 16, .picks = true, .d3d12Threshold = 16, .d3d12Fraction = 0.0024},
        {.name = "points_ortho",  .build = buildPointsOrtho,   .picks = true, .d3d12Threshold = 16, .d3d12Fraction = 0.0034},
        // Instanced glyphs: each glyph culled and given its shape's LOD by a compute pass, drawn by one indirect draw; a
        // second shape in the same draw; data lines colored per point and through a colormap; picks of a glyph.
        {.name = "glyphs",        .build = buildGlyphs,        .picks = true, .d3d12Threshold = 16, .d3d12Fraction = 0.0261},
        {.name = "glyphs_msaa4",  .build = buildGlyphs,        .samples = 4, .picks = true, .d3d12Threshold = 16, .d3d12Fraction = 0.0105},
        {.name = "glyphs_taa",    .build = buildGlyphs,        .taa = true, .frames = 16, .picks = true, .d3d12Threshold = 16, .d3d12Fraction = 0.0036},
        {.name = "glyphs_ortho",  .build = buildGlyphsOrtho,   .picks = true, .d3d12Threshold = 16, .d3d12Fraction = 0.0286},
        // Weighted blended transparency: nested shells, slices in one mesh and see-through arrows in any order, an
        // additive glow, a sorted pane over them; picks through the shells by minAlpha.
        {.name = "weighted",      .build = buildWeighted,      .picks = true, .d3d12Threshold = 16, .d3d12Fraction = 0.0543},
        {.name = "weighted_msaa4", .build = buildWeighted,     .samples = 4, .picks = true, .d3d12Threshold = 16, .d3d12Fraction = 0.0532},
        {.name = "weighted_taa",  .build = buildWeighted,      .taa = true, .frames = 16, .picks = true, .d3d12Threshold = 16, .d3d12Fraction = 0.0528},
        {.name = "weighted_ortho", .build = buildWeightedOrtho, .picks = true, .d3d12Threshold = 16, .d3d12Fraction = 0.0281},
        // No light and no environment: the light loops run for no light (B38).
        {.name = "no_light",      .build = buildNoLight, .d3d12Threshold = 16, .d3d12Fraction = 0.0026},
        {.name = "shared_view",   .build = buildNoLight, .threshold = 1, .fraction = 0.0, .sameAs = "no_light", .passes = buildSharedViewPasses},
        // A camera's clip planes, with MSAA, TAA, points by triangles, mesh shaders and a debug view.
        {.name = "clip",          .build = buildClip,          .picks = true, .d3d12Threshold = 16, .d3d12Fraction = 0.004},
        {.name = "clip_msaa4",    .build = buildClip,          .samples = 4, .picks = true, .d3d12Threshold = 16, .d3d12Fraction = 0.0078}, // on WebGPU points by triangles, as points_msaa4
        {.name = "clip_taa",      .build = buildClip,          .taa = true, .frames = 16, .d3d12Threshold = 16, .d3d12Fraction = 0.004},
        {.name = "clip_triangles", .build = buildClip,         .computePoints = false, .sameAs = "clip", .picks = true},
        {.name = "clip_meshlets", .build = buildClip,          .meshlets = rasm::MeshletPath::MESH_SHADERS, .threshold = 3, .fraction = 0.0001, .sameAs = "clip"},
        // Their cuts filled and hatched.
        {.name = "section",       .build = buildSection,       .time = 0.3, .d3d12Threshold = 16, .d3d12Fraction = 0.004},
        {.name = "section_msaa4", .build = buildSection,       .samples = 4, .time = 0.3, .d3d12Threshold = 16, .d3d12Fraction = 0.004, .webgpuThreshold = 16, .webgpuFraction = 0.001},
        {.name = "section_taa",   .build = buildSection,       .taa = true, .frames = 16, .time = 0.3, .d3d12Threshold = 16, .d3d12Fraction = 0.004},
        {.name = "section_ortho", .build = buildSectionFront,  .time = 0.3, .d3d12Threshold = 16, .d3d12Fraction = 0.0084},
        {.name = "clip_normals",  .build = buildClip,          .view = rasm::DebugView::NORMALS, .d3d12Threshold = 24, .d3d12Fraction = 0.002},
        // Adaptive points grown to close a sparse sheet, and an octree's parent and children (PointChunkLod).
        {.name = "points_adaptive", .build = buildPointsAdaptive, .d3d12Threshold = 16, .d3d12Fraction = 0.0037, .metalThreshold = 16, .metalFraction = 0.0037},
        // Points of 3 to 5 pixels in each shape, by the compute path and by triangles only: the same pixels.
        {.name = "points_large",  .build = buildPointsLarge, .d3d12Threshold = 16, .d3d12Fraction = 0.0048},
        {.name = "points_large_triangles", .build = buildPointsLarge, .computePoints = false, .sameAs = "points_large"},
        // The same points by triangles only: both paths take the same pixels, so the image matches the one the compute path drew. Under MSAA a view without the compute path keeps
        // the points' triangles as they are, which leave out the samples of a pixel's edge past the square's left,
        // bottom and diagonal sides (0.7% of the pixels here), where the compute path covers them all.
        {.name = "points_triangles", .build = buildPoints,     .computePoints = false, .sameAs = "points", .picks = true},
        {.name = "points_msaa4_triangles", .build = buildPoints, .samples = 4, .computePoints = false, .fraction = 0.01, .sameAs = "points_msaa4", .picks = true},
        {.name = "points_taa_triangles", .build = buildPoints, .taa = true, .frames = 16, .computePoints = false, .sameAs = "points_taa", .picks = true},
        // The same images drawn by meshlets: the same triangles, so the same pixels. The mesh_ tests take the mesh shaders
        // where the device has them (lavapipe and the desktop GPUs do), else vertex pulling. lavapipe's mesh shaders round a
        // few positions differently from its vertex shaders: up to 3 levels on 0.2% of the pixels after TAA, and a few edge
        // pixels (3 of Sponza's 147456) that a triangle's neighbour covers. So they allow 3 levels, and 0.01% beyond them.
        {.name = "meshlets",      .build = buildHelmet,        .meshlets = rasm::MeshletPath::VERTEX_PULLING, .threshold = 0, .fraction = 0.0, .sameAs = "helmet_ibl"},
        // An Apple GPU shades neighbouring triangles in one 2 x 2 quad in some frames and not in others, so texture reads at
        // their edges take another mip (0.36% of the pixels by more than 3 levels) in either of the two images (C24).
        {.name = "meshlet_sponza", .build = buildSponza,       .meshlets = rasm::MeshletPath::VERTEX_PULLING, .threshold = 0, .fraction = 0.0, .sameAs = "sponza", .metalThreshold = 3, .metalFraction = 0.004},
        // An Apple GPU makes a surface's 2 x 2 pixel quads a little differently for a mesh shader, so a few texture reads take
        // another mip (0.0203% here); positions and interpolated values are the same, and with MSAA the whole image.
        {.name = "mesh_helmet",   .build = buildHelmet,        .meshlets = rasm::MeshletPath::MESH_SHADERS, .threshold = 3, .fraction = 0.0001, .sameAs = "helmet_ibl", .metalThreshold = 3, .metalFraction = 0.0003},
        {.name = "mesh_sponza",   .build = buildSponza,        .meshlets = rasm::MeshletPath::MESH_SHADERS, .threshold = 3, .fraction = 0.0001, .sameAs = "sponza", .d3d12Threshold = 3, .d3d12Fraction = 0.0045, .webgpuThreshold = 3, .webgpuFraction = 0.004, .metalThreshold = 3, .metalFraction = 0.004},
        {.name = "mesh_occlusion", .build = buildSponza,       .occlusion = true, .meshlets = rasm::MeshletPath::MESH_SHADERS, .threshold = 3, .fraction = 0.0001, .sameAs = "occlusion", .d3d12Threshold = 3, .d3d12Fraction = 0.0045, .webgpuThreshold = 3, .webgpuFraction = 0.004, .metalThreshold = 3, .metalFraction = 0.004},
        {.name = "mesh_msaa4",    .build = buildSponza,        .samples = 4, .meshlets = rasm::MeshletPath::MESH_SHADERS, .threshold = 3, .fraction = 0.0001, .sameAs = "sponza_msaa4", .d3d12Threshold = 3, .d3d12Fraction = 0.0047},
        {.name = "mesh_taa",      .build = buildHelmet,        .taa = true, .frames = 16, .meshlets = rasm::MeshletPath::MESH_SHADERS, .threshold = 3, .fraction = 0.0001, .sameAs = "taa", .d3d12Threshold = 3, .d3d12Fraction = 0.0002, .webgpuThreshold = 3, .webgpuFraction = 0.0001, .metalThreshold = 3, .metalFraction = 0.0001},
        {.name = "mesh_normals",  .build = buildHelmet,        .view = rasm::DebugView::NORMALS, .meshlets = rasm::MeshletPath::MESH_SHADERS, .threshold = 3, .fraction = 0.0001, .sameAs = "debug_normals"},
        // The same scenes moved 6370 km from the world's origin (Earth-centred coordinates of Paris): each view draws in
        // its camera's render space, so they look the same. Only the shadow maps' texel grids, which stay the world's,
        // move by part of a texel, so a few shadow edge pixels differ.
        {.name = "far_shadows",   .build = buildLocalShadows,  .origin = FAR_ORIGIN, .threshold = 8, .fraction = 0.001, .sameAs = "local_shadows"},
        {.name = "far_skinning",  .build = buildSkinning,      .time = 1.25, .origin = FAR_ORIGIN, .threshold = 8, .fraction = 0.001, .sameAs = "skinning"},
        {.name = "particles_far", .build = buildParticles,     .time = 2.0, .origin = FAR_ORIGIN, .threshold = 8, .fraction = 0.002, .sameAs = "particles"},
        {.name = "decals_far",    .build = buildDecals,        .origin = FAR_ORIGIN, .threshold = 8, .fraction = 0.001, .sameAs = "decals"},
        {.name = "far_attachments", .build = buildAttachments, .time = 0.6, .origin = FAR_ORIGIN, .threshold = 8, .fraction = 0.001, .sameAs = "attachments", .picks = true},
        {.name = "far_taa",       .build = buildHelmet,        .taa = true, .frames = 16, .origin = FAR_ORIGIN, .threshold = 8, .fraction = 0.001, .sameAs = "taa"},
        {.name = "far_terrain",   .build = buildTerrain,       .origin = FAR_ORIGIN, .threshold = 8, .fraction = 0.001, .sameAs = "terrain"},
        {.name = "far_labels",    .build = buildLabels,        .origin = FAR_ORIGIN, .threshold = 8, .fraction = 0.001, .sameAs = "labels"},
        {.name = "far_picking",   .build = buildPicking,       .time = 0.5, .origin = FAR_ORIGIN, .threshold = 8, .fraction = 0.001, .sameAs = "picking", .pointer = true, .picks = true},
        {.name = "far_grid",      .build = buildGrid,          .origin = FAR_ORIGIN, .threshold = 8, .fraction = 0.001, .sameAs = "grid"},
        {.name = "far_clip",      .build = buildClip,          .origin = FAR_ORIGIN, .threshold = 8, .fraction = 0.001, .sameAs = "clip", .picks = true},
        {.name = "far_section",   .build = buildSection,       .time = 0.3, .origin = FAR_ORIGIN, .threshold = 8, .fraction = 0.001, .sameAs = "section"},
        {.name = "far_points",    .build = buildPoints,        .origin = FAR_ORIGIN, .threshold = 8, .fraction = 0.001, .sameAs = "points", .picks = true},
        {.name = "far_glyphs",    .build = buildGlyphs,        .origin = FAR_ORIGIN, .threshold = 8, .fraction = 0.001, .sameAs = "glyphs", .picks = true},
        // The see-through shells' hashed shadows are noise per shadow texel, so the texel grid's move shifts more of them.
        {.name = "far_weighted",  .build = buildWeighted,      .origin = FAR_ORIGIN, .threshold = 8, .fraction = 0.003, .sameAs = "weighted", .picks = true},
        // An export in tiles of 128 pixels, each drawn in a rect of 256 with its guard, and the same export in one tile.
        {.name = "export_labels", .build = buildLabels,        .exportTile = 128},
        {.name = "export_labels_single", .build = buildLabels, .sameAs = "export_labels", .exportTile = 4096},
        {.name = "export_weighted", .build = buildWeighted,    .exportTile = 128},
        {.name = "export_weighted_single", .build = buildWeighted, .sameAs = "export_weighted", .exportTile = 4096},
        // B39's test, in this order: export_weighted leaves its sphere in instance row 0 and its glyph chunk first in
        // the point pool, which the point resolve's empty pixels read as a point chunk before the fix. Run alone it
        // passed on the old shader too.
        {.name = "export_points", .build = buildPoints,        .exportTile = 128},
        {.name = "export_points_single", .build = buildPoints, .sameAs = "export_points", .exportTile = 4096},
        {.name = "export_section", .build = buildSectionFront, .time = 0.3, .exportTile = 128},
        {.name = "export_section_single", .build = buildSectionFront, .time = 0.3, .sameAs = "export_section", .exportTile = 4096},
        {.name = "export_grid",   .build = buildGrid,          .exportTile = 128},
        {.name = "export_grid_single", .build = buildGrid,     .sameAs = "export_grid", .exportTile = 4096},
        {.name = "export_shadows", .build = buildSoftShadows,  .viewShadows = true, .exportTile = 128},
        {.name = "export_shadows_single", .build = buildSoftShadows, .viewShadows = true, .sameAs = "export_shadows", .exportTile = 4096},
        {.name = "export_far_labels", .build = buildLabels,    .origin = FAR_ORIGIN, .threshold = 8, .fraction = 0.001, .sameAs = "export_labels", .exportTile = 128},
    };
    // clang-format on

    bool parseOptions(int argc, char **argv, Options &options)
    {
        for (int i = 1; i < argc; ++i)
        {
            const bool hasValue = i + 1 < argc;
            const bool takesValue = std::strcmp(argv[i], "--golden-dir") == 0 || std::strcmp(argv[i], "--out-dir") == 0 ||
                                    std::strcmp(argv[i], "--sponza") == 0 || std::strcmp(argv[i], "--scenes") == 0 || std::strcmp(argv[i], "--backend") == 0 ||
                                    std::strcmp(argv[i], "--stats") == 0 || std::strcmp(argv[i], "--frames") == 0 || std::strcmp(argv[i], "--stats-warmup") == 0 ||
                                    std::strcmp(argv[i], "--shader-pack") == 0 || std::strcmp(argv[i], "--cache-dir") == 0;
            if (takesValue && !hasValue)
            {
                std::printf("%s needs a value.\n", argv[i]);
                return false;
            }
            if (std::strcmp(argv[i], "--update") == 0)
                options.update = true;
            else if (std::strcmp(argv[i], "--list") == 0)
                options.list = true;
            else if (std::strcmp(argv[i], "--golden-dir") == 0 && hasValue)
                options.goldenDir = argv[++i];
            else if (std::strcmp(argv[i], "--out-dir") == 0 && hasValue)
                options.outDir = argv[++i];
            else if (std::strcmp(argv[i], "--sponza") == 0 && hasValue)
                options.sponza = argv[++i];
            else if (std::strcmp(argv[i], "--stats") == 0 && hasValue)
                options.stats = argv[++i];
            else if (std::strcmp(argv[i], "--shader-pack") == 0 && hasValue)
                options.shaderPack = argv[++i];
            else if (std::strcmp(argv[i], "--cache-dir") == 0 && hasValue)
                options.cacheDir = argv[++i];
            else if (std::strcmp(argv[i], "--frames") == 0 && hasValue)
                options.frames = static_cast<uint32_t>(std::max(1, std::atoi(argv[++i])));
            else if (std::strcmp(argv[i], "--stats-warmup") == 0 && hasValue)
                options.statsWarmup = static_cast<uint32_t>(std::max(0, std::atoi(argv[++i])));
            else if (std::strcmp(argv[i], "--backend") == 0 && hasValue)
            {
                const char *names[] = {"vulkan", "d3d12", "metal", "webgpu"}; // rasm::Backend's order
                const char *name = argv[++i];
                const auto found = std::find_if(std::begin(names), std::end(names), [name](const char *known)
                                                { return std::strcmp(name, known) == 0; });
                if (found == std::end(names))
                {
                    std::printf("--backend %s: the backends are vulkan, d3d12, metal and webgpu.\n", name);
                    return false;
                }
                options.backend = static_cast<rasm::Backend>(found - std::begin(names));
            }
            else if (std::strcmp(argv[i], "--scenes") == 0 && hasValue)
            {
                const std::string list = argv[++i];
                for (size_t start = 0; start <= list.size();)
                {
                    const size_t end = std::min(list.find(',', start), list.size());
                    if (end > start)
                        options.scenes.push_back(list.substr(start, end - start));
                    start = end + 1;
                }
            }
            else
            {
                std::printf("Unknown option '%s'.\n", argv[i]);
                return false;
            }
        }
        for (const std::string &name : options.scenes)
            if (std::none_of(std::begin(TESTS), std::end(TESTS), [&](const ImageTest &test)
                             { return name == test.name; }))
            {
                std::printf("No test is called '%s' (--list shows them).\n", name.c_str());
                return false;
            }
        if (!options.stats.empty() && (options.scenes.size() != 1 || options.scenes[0].rfind("backend_", 0) != 0 || options.statsWarmup >= options.frames))
        {
            std::printf("--stats takes --scenes with one backend_* test, and --frames past --stats-warmup.\n");
            return false;
        }
        return true;
    }

    bool isSelected(const Options &options, const char *name)
    {
        return options.scenes.empty() || std::find(options.scenes.begin(), options.scenes.end(), name) != options.scenes.end();
    }

    // --update writes no golden for a test that compares with another test's image.
    bool isRun(const Options &options, const ImageTest &test)
    {
        return isSelected(options, test.name) && !(options.update && test.sameAs);
    }

    const ImageTest *findTest(const char *name)
    {
        for (const ImageTest &test : TESTS)
            if (std::strcmp(test.name, name) == 0)
                return &test;
        return nullptr;
    }

    // What a test must share one process with, which tools/image_tests.py --jobs keeps together: the test it is compared
    // with (sameAs), followed to its end; the exports are one group, as export_points must follow export_weighted (B39).
    const char *getProcessGroup(const ImageTest &test)
    {
        const ImageTest *root = &test;
        while (root->sameAs && findTest(root->sameAs))
            root = findTest(root->sameAs);
        return root->exportTile > 0 ? "export" : root->name;
    }

    Comparison compareImages(const rasm::ReadbackImage &actual, const rasm::ReadbackImage &expected, uint32_t threshold, rasm::ReadbackImage &diff)
    {
        Comparison result;
        result.sizeMatches = actual.width == expected.width && actual.height == expected.height && actual.pixels.size() == expected.pixels.size();
        if (!result.sizeMatches)
            return result;
        // Gray where the pixel is the same, orange where it is off by no more than the threshold, red where it differs.
        diff = actual;
        const size_t count = static_cast<size_t>(actual.width) * actual.height;
        for (size_t i = 0; i < count; ++i)
        {
            const uint8_t *a = actual.pixels.data() + i * 4;
            const uint8_t *e = expected.pixels.data() + i * 4;
            uint32_t pixelDiff = 0;
            for (int c = 0; c < 4; ++c)
                pixelDiff = std::max(pixelDiff, static_cast<uint32_t>(std::abs(static_cast<int>(a[c]) - static_cast<int>(e[c]))));
            result.maxDiff = std::max(result.maxDiff, pixelDiff);
            uint8_t *d = diff.pixels.data() + i * 4;
            const auto gray = static_cast<uint8_t>((e[0] + e[1] + e[2]) / 9);
            result.differing += pixelDiff > threshold ? 1 : 0;
            const uint8_t shown[3][4] = {{gray, gray, gray, 255}, {255, 160, 0, 255}, {255, 0, 0, 255}};
            std::memcpy(d, shown[pixelDiff > threshold ? 2 : (pixelDiff > 0 ? 1 : 0)], 4);
        }
        return result;
    }

    const Content *getContent(rasm::Engine &engine, const Assets &assets, rasm::CameraHandle camera, const ImageTest &test, std::vector<BuiltContent> &built)
    {
        for (const BuiltContent &entry : built)
            if (entry.build == test.build && entry.origin == test.origin)
                return entry.ok ? &entry.content : nullptr;
        BuiltContent entry{.build = test.build, .origin = test.origin};
        entry.content.scene = engine.createScene();
        engine.addCameraToScene(entry.content.scene, camera);
        entry.ok = entry.content.scene.isValid() && test.build(engine, assets, entry.content);
        if (entry.ok && test.origin != glm::dvec3(0.0))
            moveContent(engine, entry.content, test.origin);
        built.push_back(entry);
        return entry.ok ? &built.back().content : nullptr;
    }

    // Shadow passes, the scene passes, MSAA resolve or TAA, bloom, tone map: the graph an application would build.
    bool buildGraph(rasm::Engine &engine, const ImageTest &test, const Content &content, rasm::CameraHandle camera, rasm::RenderGraph &graph, rasm::RenderTargetHandle &sceneTarget)
    {
        sceneTarget = graph.createRenderTarget({
            .name = "scene_hdr",
            .swapchainScale = 1.0f,
            .colorFormats = {rasm::SCENE_COLOR_FORMAT, test.taa ? rasm::MOTION_FORMAT : rasm::Format::UNKNOWN},
            .depthFormat = rasm::Format::D32_SFLOAT,
            .samples = test.samples,
        });
        rasm::SceneShadow shadows[3];
        uint32_t shadowCount = 0;
        if (content.sun.isValid())
            shadows[shadowCount++] = engine.addShadowPasses(graph, content.scene, camera, rasm::ShadowDesc{.light = content.sun, .cascadeCount = 4, .size = 1024, .distance = content.sunDistance, .lightSize = content.sunSize});
        for (uint32_t i = 0; i < content.localCount; ++i)
            shadows[shadowCount++] = engine.addShadowPasses(graph, content.scene, camera, rasm::ShadowDesc{.light = content.local[i], .size = 1024, .distance = 30.0f, .lightSize = content.localSizes[i]});
        for (uint32_t i = 0; i < shadowCount; ++i)
            if (!shadows[i].map.isValid())
                return false;
        if (!engine.addScenePasses(graph, content.scene, camera, sceneTarget, shadows, shadowCount, nullptr, 0, test.occlusion, test.environmentShadows))
            return false;
        rasm::RenderTargetHandle resolved = sceneTarget;
        if (test.samples > 1)
            resolved = engine.addMsaaResolvePass(graph, sceneTarget, camera);
        if (test.taa)
            resolved = engine.addTaaPass(graph, sceneTarget, camera);
        if (!resolved.isValid())
            return false;
        const rasm::RenderTargetHandle bloom = test.bloom ? engine.addBloomPasses(graph, resolved, camera) : rasm::RenderTargetHandle{};
        return (!test.bloom || bloom.isValid()) && engine.addToneMapPass(graph, resolved, camera, bloom);
    }

    // The pixel a world point projects to in the test's frame, which the scene target fills.
    bool projectToPixel(rasm::Engine &engine, rasm::CameraHandle camera, const glm::dvec3 &world, uint32_t &x, uint32_t &y, glm::dmat4 &viewProjection)
    {
        viewProjection = glm::dmat4(engine.getProjectionMatrix(camera, static_cast<float>(WIDTH) / static_cast<float>(HEIGHT))) * engine.getViewMatrix(camera);
        const glm::dvec4 clip = viewProjection * glm::dvec4(world, 1.0);
        const double px = (clip.x / clip.w * 0.5 + 0.5) * WIDTH;
        const double py = (0.5 - clip.y / clip.w * 0.5) * HEIGHT;
        if (clip.w <= 0.0 || px < 0.0 || py < 0.0 || px >= WIDTH || py >= HEIGHT)
            return false;
        x = static_cast<uint32_t>(px);
        y = static_cast<uint32_t>(py);
        return true;
    }

    // Whether a probe's answer is right; prints a line when it is not.
    bool checkProbe(rasm::Engine &engine, const Content &content, rasm::CameraHandle camera, const ImageTest &test, const PickProbe &probe, const rasm::PickHit *hits, uint32_t count)
    {
        constexpr uint32_t CAPACITY = 64;
        const rasm::PickHit *hit = nullptr;
        for (uint32_t i = 0; i < std::min(count, CAPACITY) && hit == nullptr; ++i)
        {
            const bool same = hits[i].entity == probe.entity && (probe.feature == 0 || hits[i].feature == probe.feature) && (hits[i].flags & probe.flags) == probe.flags;
            if (same || probe.size == 1)
                hit = &hits[i];
        }
        const glm::dvec3 point = content.origin + probe.point;
        uint32_t x = 0;
        uint32_t y = 0;
        glm::dmat4 viewProjection(1.0);
        projectToPixel(engine, camera, point, x, y, viewProjection);
        if (hit == nullptr || hit->entity != probe.entity || (probe.feature != 0 && hit->feature != probe.feature) || (hit->flags & probe.flags) != probe.flags)
        {
            std::printf("  %s: pick %s: %s\n", test.name, probe.name, hit == nullptr ? "no hit" : "the wrong hit");
            return false;
        }
        double error = 0.0;
        double tolerance = 0.0;
        if (probe.plane != glm::dvec3(0.0))
        {
            // Where the ray through the hit pixel's centre meets the plane.
            const glm::dmat4 inverse = glm::inverse(viewProjection);
            const glm::dvec2 ndc((hit->x + 0.5) / WIDTH * 2.0 - 1.0, 1.0 - (hit->y + 0.5) / HEIGHT * 2.0);
            const glm::dvec4 a = inverse * glm::dvec4(ndc, 1.0, 1.0);
            const glm::dvec4 b = inverse * glm::dvec4(ndc, 0.5, 1.0);
            const glm::dvec3 from = glm::dvec3(a) / a.w;
            const glm::dvec3 direction = glm::dvec3(b) / b.w - from;
            const glm::dvec3 expected = from + glm::dot(point - from, probe.plane) / glm::dot(direction, probe.plane) * direction;
            error = glm::length(hit->position - expected);
            tolerance = 1e-4 * glm::length(expected - engine.getCameraTransform(camera).position) + 1e-5;
        }
        else
        {
            const double distance = glm::length(point - engine.getCameraTransform(camera).position);
            const double pixel = content.orthoHeight > 0.0f ? static_cast<double>(content.orthoHeight) / HEIGHT : 2.0 * distance * std::tan(glm::radians(static_cast<double>(content.fovY)) * 0.5) / HEIGHT;
            error = glm::length(hit->position - point);
            tolerance = probe.pixels * pixel + probe.metres;
        }
        if (error > tolerance)
        {
            std::printf("  %s: pick %s: off by %.6f m, more than %.6f\n", test.name, probe.name, error, tolerance);
            return false;
        }
        return true;
    }

    // Where a world point is in a view of the window, in window points.
    glm::dvec2 getPointInWindow(const rasm::Transform &eye, float fovY, const glm::dvec3 &point, const rasm::ViewRect &rect)
    {
        const glm::dvec2 size(rect.width * WIDTH, rect.height * HEIGHT);
        const glm::dvec3 seen = glm::conjugate(glm::dquat(eye.rotation)) * (point - eye.position);
        const double perPoint = 0.5 * size.y / (std::tan(glm::radians(0.5 * fovY)) * -seen.z);
        return {rect.x * WIDTH + 0.5 * size.x + seen.x * perPoint, rect.y * HEIGHT + 0.5 * size.y - seen.y * perPoint};
    }

    // The mouse moves a trackball camera whose center is far nearer than what it looks at: a drag moves the point under
    // the pointer as far as the pointer, and the wheel comes nearer to it with the point in its place. In turn the
    // engine's own controller in the test's graph, in a view over half of the window, and an application's rig there.
    // Returns how many checks failed.
    uint32_t checkPointer(rasm::Engine &engine, const Content &content, rasm::CameraHandle camera, const ImageTest &test, rasm::RenderGraph &graph)
    {
        constexpr double RADIUS = 0.25;
        constexpr float STEPS = 4.0f;
        const glm::dvec2 motion(50.0, -30.0);
        const char *names[3] = {"graph", "view", "rig"};
        const glm::dvec3 point = content.origin + content.probes[0].point;
        const glm::quat rotation = glm::quatLookAt(glm::normalize(content.center - content.eye), glm::vec3(0.0f, 1.0f, 0.0f));
        const rasm::Transform start{content.origin + glm::dvec3(content.eye), rotation, glm::vec3(1.0f)};
        const rasm::CameraController controller = {.type = rasm::CameraController::Type::TRACK_BALL,
                                                   .trackBall = {.radius = static_cast<float>(RADIUS), .center = start.position + RADIUS * glm::dvec3(rotation * glm::vec3(0.0f, 0.0f, -1.0f)), .orbitSensitivity = 1.0f},
                                                   .easingSpeed = 0.0f};
        const rasm::View half = {.scene = content.scene, .camera = camera, .output = {.rect = {.x = 0.5f, .y = 0.0f, .width = 0.5f, .height = 1.0f}}, .bloom = rasm::ViewToggle::OFF, .antiAliasing = rasm::AntiAliasing::NONE};
        uint32_t failures = 0;
        for (int mode = 0; mode < 3; ++mode)
        {
            const rasm::ViewRect rect = mode == 0 ? rasm::ViewRect{} : half.output.rect;
            engine.setCameraTransform(camera, start);
            engine.setCameraController(camera, mode == 2 ? rasm::CameraController{.type = rasm::CameraController::Type::NONE} : controller);
            rasm::CameraRig rig = rasm::createCameraRig(controller, start);
            rasm::CameraInputState state;
            auto frame = [&]()
            {
                if (mode == 0)
                {
                    graph.execute(camera);
                    return;
                }
                if (mode == 2)
                {
                    engine.pollEvents();
                    uint32_t count = 0;
                    const rasm::InputEvent *events = engine.getInputEvents(count);
                    for (uint32_t i = 0; i < count; ++i)
                        rasm::addCameraInputEvent(state, events[i], rasm::getInputArea(engine.getMainWindow(), rect), {});
                    rasm::updateCameraRig(rig, engine.takeCameraInput(state, rig, half));
                    engine.setCameraTransform(camera, rig.transform);
                }
                engine.render(&half, 1);
            };
            // The view draws first: a pick needs one that does. The aspect is the view's from its first frame on.
            for (int i = 0; i < 3; ++i)
                frame();
            const glm::dvec2 from = getPointInWindow(engine.getCameraTransform(camera), content.fovY, point, rect);
            const glm::dvec2 to = from + motion;
            rasm::InputEvent mouse = {.type = rasm::InputEventType::MOUSE_BUTTON, .down = true, .button = rasm::MouseButton::LEFT, .x = static_cast<float>(from.x), .y = static_cast<float>(from.y)};
            // A click right before: its answer comes while the drag is held, and must not take the drag's place.
            engine.addInputEvent(mouse);
            mouse.down = false;
            engine.addInputEvent(mouse);
            frame();
            mouse.down = true;
            engine.addInputEvent(mouse);
            // Pressed, moved and released in two frames, before a pick can answer: the motion waits, and is not lost.
            engine.addInputEvent({.type = rasm::InputEventType::MOUSE_MOVE, .x = static_cast<float>(0.5 * (from.x + to.x)), .y = static_cast<float>(0.5 * (from.y + to.y))});
            frame();
            engine.addInputEvent({.type = rasm::InputEventType::MOUSE_MOVE, .x = static_cast<float>(to.x), .y = static_cast<float>(to.y)});
            // Held, the picture follows without waiting for the release. The engine's camera in the view is let go at once.
            for (int i = 0; i < (mode == 1 ? 0 : 8); ++i)
                frame();
            const double heldError = mode == 1 ? 0.0 : glm::length(getPointInWindow(engine.getCameraTransform(camera), content.fovY, point, rect) - to);
            mouse.down = false;
            mouse.x = static_cast<float>(to.x);
            mouse.y = static_cast<float>(to.y);
            engine.addInputEvent(mouse);
            for (int i = 0; i < 8; ++i)
                frame();
            const rasm::Transform moved = engine.getCameraTransform(camera);
            const double dragError = glm::length(getPointInWindow(moved, content.fovY, point, rect) - to);
            for (int i = 0; i < static_cast<int>(STEPS); ++i)
            {
                engine.addInputEvent({.type = rasm::InputEventType::MOUSE_WHEEL, .y = 1.0f});
                frame();
            }
            // An application may write the pose back each frame: no other pose, so the steps still wait.
            for (int i = 0; i < 12; ++i)
            {
                if (mode != 2)
                    engine.setCameraTransform(camera, engine.getCameraTransform(camera));
                frame();
            }
            const rasm::Transform zoomed = engine.getCameraTransform(camera);
            const double zoomError = glm::length(getPointInWindow(zoomed, content.fovY, point, rect) - to);
            const double part = glm::length(point - zoomed.position) / glm::length(point - moved.position);
            if (heldError > 0.5 || dragError > 0.5 || zoomError > 0.5 || std::abs(part - std::pow(0.9, STEPS)) > 0.01)
            {
                std::printf("  %s: pointer, %s: the drag is off by %.3f pixels held and %.3f released, the zoom by %.3f; the distance is %.4f of what it was, not %.4f\n", test.name, names[mode], heldError, dragError, zoomError, part,
                            std::pow(0.9, STEPS));
                ++failures;
            }
        }
        engine.setCameraController(camera, {.type = rasm::CameraController::Type::NONE});
        return failures;
    }

    // The streamer's two scenes side by side: at the top of the building one draws the building, and the other the root
    // tile behind it. Returns how many checks failed.
    uint32_t checkTileScenes(rasm::Engine &engine, const Assets &assets, const Content &content, rasm::CameraHandle camera, const ImageTest &test)
    {
        // Two views of a window need a camera each.
        const rasm::CameraHandle second = engine.createCamera(engine.getCameraProjection(camera), engine.getCameraTransform(camera));
        engine.setCameraController(second, rasm::CameraController{.type = rasm::CameraController::Type::NONE});
        const rasm::View views[2] = {
            {.scene = content.scene, .camera = camera, .output = {.rect = {.width = 0.5f}}, .bloom = rasm::ViewToggle::OFF},
            {.scene = content.coarseScene, .camera = second, .output = {.rect = {.x = 0.5f, .width = 0.5f}}, .bloom = rasm::ViewToggle::OFF},
        };
        const double tops[2] = {2.0, 0.0};
        rasm::PickHandle picks[2];
        for (int frame = 0; frame < 12; ++frame)
        {
            updateTiles(engine, assets, content, camera);
            for (int i = 0; frame == 3 && i < 2; ++i)
            {
                const glm::dvec2 at = getPointInWindow(engine.getCameraTransform(camera), content.fovY, content.origin + glm::dvec3(2.0, 2.0, 2.0), views[i].output.rect);
                picks[i] = engine.pick(views[i], {.rect = {.x = static_cast<uint32_t>(at.x - views[i].output.rect.x * WIDTH), .y = static_cast<uint32_t>(at.y), .width = 1, .height = 1}});
            }
            engine.render(views, 2);
        }
        uint32_t failures = 0;
        for (int i = 0; i < 2; ++i)
        {
            rasm::PickHit hit;
            uint32_t count = 0;
            const bool taken = engine.takePick(picks[i], &hit, 1, count) && count == 1;
            const rasm::SceneHandle scene = views[i].scene;
            const uint32_t drawn = static_cast<uint32_t>(std::count_if(content.tileBoxes.begin(), content.tileBoxes.end(), [&](const TileBox &box)
                                                                       { return content.tiles->isTileDrawn(scene, box.tile); }));
            const uint32_t expected = i == 0 ? 8 : 1;
            if (!taken || std::abs(hit.position.y - tops[i]) > 0.02 || drawn != expected)
            {
                std::printf("  %s: scene %d: %s at height %.3f, not %.3f; %u tiles drawn, not %u\n", test.name, i, taken ? "a hit" : "no hit", taken ? hit.position.y : 0.0, tops[i], drawn, expected);
                ++failures;
            }
        }
        engine.destroyCamera(second);
        return failures;
    }

    // The environment's shadows through Engine::render: frames in which nothing reads the grid (a debug view, clip planes),
    // and a scene and a camera that can be destroyed afterwards. Returns how many checks failed.
    uint32_t checkEnvironmentShadowViews(rasm::Engine &engine, const Assets &assets, rasm::CameraHandle camera, const ImageTest &test)
    {
        const rasm::SceneHandle scene = engine.createScene();
        const rasm::EntityHandle cube = engine.createEntity("cube", assets.cube);
        engine.addEntityToScene(scene, cube);
        const rasm::CameraHandle viewer = engine.createCamera(engine.getCameraProjection(camera), rasm::Transform{.position = glm::dvec3(0.0, 0.0, 5.0)});
        const rasm::View view = {.scene = scene, .camera = viewer, .environmentShadows = rasm::ViewToggle::ON};
        rasm::ClipPlanes clip = {.count = 1};
        for (int frame = 0; frame < 12; ++frame)
        {
            engine.setDebugView(frame / 3 == 1 ? rasm::DebugView::NORMALS : rasm::DebugView::NONE);
            clip.count = frame / 3 == 2 ? 1 : 0;
            engine.setCameraClipPlanes(viewer, clip);
            engine.render(&view, 1);
        }
        engine.destroyCamera(viewer);
        engine.destroyScene(scene);
        engine.destroyEntity(cube);
        // A destroyed object's index goes to the next one.
        const rasm::SceneHandle nextScene = engine.createScene();
        const rasm::CameraHandle nextCamera = engine.createCamera(engine.getCameraProjection(camera), {});
        const bool destroyed = nextScene.index == scene.index && nextCamera.index == viewer.index;
        engine.destroyCamera(nextCamera);
        engine.destroyScene(nextScene);
        if (!destroyed)
            std::printf("  %s: the scene or the camera of a view with environment shadows was not destroyed\n", test.name);
        return destroyed ? 0 : 1;
    }

    bool renderTest(rasm::Engine &engine, const Assets &assets, rasm::CameraHandle camera, const ImageTest &test, std::vector<BuiltContent> &built, rasm::ReadbackImage &image,
                    AllocationCount &steady, uint32_t &pickFailures)
    {
        const Content *content = getContent(engine, assets, camera, test, built);
        if (!content)
            return false;
        const float aspect = static_cast<float>(WIDTH) / static_cast<float>(HEIGHT);
        const float halfHeight = 0.5f * content->orthoHeight;
        if (content->orthoHeight > 0.0f)
            engine.setCameraProjection(camera, rasm::CameraProjection{.type = rasm::CameraProjection::Type::ORTHOGRAPHIC,
                                                                      .orthographic{.left = -halfHeight * aspect, .right = halfHeight * aspect, .bottom = -halfHeight, .top = halfHeight, .nearZ = 0.1f, .farZ = 200.0f}});
        else
            engine.setCameraProjection(camera, rasm::CameraProjection{.type = rasm::CameraProjection::Type::PERSPECTIVE, .perspective{.fovY = content->fovY, .aspect = aspect, .nearZ = 0.1f}});
        rasm::ClipPlanes clip = content->clip;
        for (uint32_t plane = 0; plane < clip.count; ++plane)
            clip.planes[plane].point += test.origin;
        engine.setCameraClipPlanes(camera, clip);
        engine.setCameraSectionFill(camera, content->sectionFill);
        rasm::Grid grid = content->grid;
        grid.origin += content->origin;
        engine.setCameraGrid(camera, grid);
        engine.setCameraTransform(camera, rasm::Transform{content->origin + glm::dvec3(content->eye), glm::quatLookAt(glm::normalize(content->center - content->eye), glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(1.0f)});
        engine.setCameraBloomStrength(camera, test.bloom ? 0.15f : 0.0f);
        // No time constants: the image must not depend on how long a frame took.
        engine.setCameraAutoExposure(camera, rasm::AutoExposure{.enabled = test.autoExposure, .brightenSeconds = 0.0f, .darkenSeconds = 0.0f});
        engine.resetCameraHistory(camera);
        engine.setDebugView(test.view);
        // With no draw count only mesh shaders draw meshlets (Metal), and asking for another path warns (D80): the test
        // then draws them whole, the same pixels.
        const bool meshletsDraw = engine.getRenderContext().hasIndirectDrawCount() || (test.meshlets == rasm::MeshletPath::MESH_SHADERS && engine.getRenderContext().hasMeshShaders());
        engine.setMeshletPath(meshletsDraw ? test.meshlets : rasm::MeshletPath::OFF);
        engine.setComputePoints(test.computePoints);

        // A views test draws through Engine::render: the view texture first, then the split screen, the map, and the
        // security camera in the second window. With viewShadows the perspective views draw the sun's shadow: the split
        // screen's views share one set of maps, and the security camera's two views have a set each.
        const rasm::ShadowDesc sunShadow = {.light = content->sun, .cascadeCount = 4, .size = 1024, .distance = 20.0f};
        const uint32_t shadowCount = test.viewShadows ? 1 : 0;
        const rasm::View views[] = {
            {.scene = content->scene, .camera = content->security, .output = {.target = content->viewTexture}, .shadows = {sunShadow}, .shadowCount = shadowCount},
            {.scene = content->scene, .camera = camera, .output = {.rect = {.x = 0.0f, .y = 0.0f, .width = 0.5f, .height = 1.0f}}, .shadows = {sunShadow}, .shadowCount = shadowCount},
            {.scene = content->scene, .camera = content->side, .output = {.rect = {.x = 0.5f, .y = 0.0f, .width = 0.5f, .height = 1.0f}}, .shadows = {sunShadow}, .shadowCount = shadowCount},
            {.scene = content->scene, .camera = content->map, .output = {.rect = {.x = 0.75f, .y = 0.0f, .width = 0.25f, .height = 0.44f}}, .bloom = rasm::ViewToggle::OFF},
            {.scene = content->scene, .camera = content->security, .output = {.window = content->window}, .shadows = {sunShadow}, .shadowCount = shadowCount},
        };
        // An export test draws the camera's view alone through Engine::render, with no anti-aliasing of its own. With
        // viewShadows it has the shadows of the sun and of the local lights.
        rasm::View exported{.scene = content->scene, .camera = camera, .bloom = rasm::ViewToggle::OFF, .antiAliasing = rasm::AntiAliasing::NONE};
        if (test.viewShadows)
        {
            exported.shadows[exported.shadowCount++] = {.light = content->sun, .cascadeCount = 4, .size = 1024, .distance = content->sunDistance, .lightSize = content->sunSize};
            for (uint32_t i = 0; i < content->localCount; ++i)
                exported.shadows[exported.shadowCount++] = {.light = content->local[i], .size = 1024, .distance = 30.0f, .lightSize = content->localSizes[i]};
        }
        rasm::RenderGraph graph = engine.createRenderGraph();
        rasm::RenderTargetHandle sceneTarget;
        // A picking test picks a 5 x 5 rect under the centre every frame, so the steady frames count its allocations too.
        rasm::PickHandle hover;
        auto frame = [&]()
        {
            engine.setAnimationTime(test.time);
            if (content->tiles)
                updateTiles(engine, assets, *content, camera);
            if (test.picks && hover.isValid() && engine.isPickReady(hover))
            {
                rasm::PickHit hits[4];
                uint32_t count = 0;
                engine.takePick(hover, hits, 4, count);
                hover = {};
            }
            if (test.picks && !hover.isValid())
                hover = engine.pick(content->scene, camera, sceneTarget, {.rect = {.x = WIDTH / 2 - 2, .y = HEIGHT / 2 - 2, .width = 5, .height = 5}});
            if (test.exportTile > 0)
                engine.render(&exported, 1);
            else if (test.views)
                engine.render(views, 5);
            else
                graph.execute(camera);
        };
        if (!test.views && test.exportTile == 0 && !(test.passes != nullptr ? test.passes(engine, *content, camera, graph) : buildGraph(engine, test, *content, camera, graph, sceneTarget)))
        {
            engine.setDebugView(rasm::DebugView::NONE);
            engine.setMeshletPath(rasm::MeshletPath::OFF);
            return false;
        }
        // Every load is in place before the first frame, so frame N looks the same on every run.
        engine.waitForLoads();
        for (uint32_t i = 0; i < test.frames; ++i)
        {
            if (i == 2 && content->edited.isValid())
                engine.updateMaterial(content->edited, content->edit);
            if (i == 2 && content->sky.isValid())
                engine.updateSky(content->sky, content->skyLater);
            if (i == 2 && content->growPool)
            {
                constexpr uint32_t SIDE = 500;
                std::vector<rasm::Vertex> vertices;
                std::vector<uint32_t> indices;
                for (uint32_t v = 0; v < SIDE * SIDE; ++v)
                {
                    vertices.push_back({.pos = glm::vec3(static_cast<float>(v % SIDE), 0.0f, static_cast<float>(v / SIDE)), .normal = glm::vec3(0.0f, 1.0f, 0.0f)});
                    if (v % SIDE + 1 < SIDE && v / SIDE + 1 < SIDE)
                        indices.insert(indices.end(), {v, v + SIDE, v + 1, v + 1, v + SIDE, v + SIDE + 1});
                }
                if (!engine.createMesh(std::move(vertices), std::move(indices)).isValid())
                    return false;
            }
            frame();
        }
        bool taken = false;
        if (test.exportTile > 0)
        {
            const rasm::ExportHandle still = engine.exportView(exported, {.width = WIDTH, .height = HEIGHT, .samples = 4, .tileSize = test.exportTile});
            for (uint32_t extra = 0; extra < 2000 && engine.getExportProgress(still).state == rasm::ExportState::RUNNING; ++extra)
                frame();
            taken = engine.takeExport(still, image);
        }
        else
        {
            const rasm::ReadbackHandle copy = test.secondWindow ? engine.readFrame(content->window, rasm::ReadbackFormat::RGBA8_SRGB) : engine.readFrame(rasm::ReadbackFormat::RGBA8_SRGB);
            // The frame that copies keeps the same clock; the readback is ready once the GPU has finished it.
            for (uint32_t extra = 0; extra < 8 && copy.isValid() && !engine.isReadbackReady(copy); ++extra)
                frame();
            taken = copy.isValid() && engine.takeReadback(copy, image);
        }
        // Each probe's pick at the pixel its point projects to, all in one frame, read when the GPU is done with it.
        pickFailures = 0;
        if (test.picks && taken)
        {
            std::vector<rasm::PickHandle> picks;
            for (const PickProbe &probe : content->probes)
            {
                uint32_t x = 0;
                uint32_t y = 0;
                glm::dmat4 viewProjection(1.0);
                if (!projectToPixel(engine, camera, content->origin + probe.point, x, y, viewProjection))
                    std::printf("  %s: pick %s: its point is outside the frame\n", test.name, probe.name);
                const uint32_t half = probe.size / 2;
                picks.push_back(engine.pick(content->scene, camera, sceneTarget,
                                            {.rect = {.x = x - std::min(x, half), .y = y - std::min(y, half), .width = probe.size, .height = probe.size}, .minAlpha = probe.minAlpha, .skip = probe.skip}));
            }
            for (uint32_t extra = 0; extra < 8; ++extra)
                frame();
            for (size_t i = 0; i < picks.size(); ++i)
            {
                rasm::PickHit hits[64];
                uint32_t count = 0;
                const bool ok = engine.takePick(picks[i], hits, 64, count) && checkProbe(engine, *content, camera, test, content->probes[i], hits, count);
                pickFailures += ok ? 0 : 1;
            }
        }
        // A steady frame makes no heap allocation on the main thread.
        for (uint32_t i = 0; taken && i < SETTLE_FRAMES + STEADY_FRAMES; ++i)
        {
            if (i == SETTLE_FRAMES)
                startCountingAllocations();
            frame();
        }
        steady = taken ? stopCountingAllocations() : AllocationCount{};
        if (test.pointer && taken)
            pickFailures += checkPointer(engine, *content, camera, test, graph);
        if (content->tiles && taken)
            pickFailures += checkTileScenes(engine, assets, *content, camera, test);
        if (test.environmentShadows && test.sameAs == nullptr && taken)
            pickFailures += checkEnvironmentShadowViews(engine, assets, camera, test);
        engine.setDebugView(rasm::DebugView::NONE);
        engine.setMeshletPath(rasm::MeshletPath::OFF);
        return taken;
    }

    std::string joinPath(const std::string &dir, const std::string &file)
    {
        return (std::filesystem::path(dir) / file).string();
    }

    bool writeFailure(const Options &options, const ImageTest &test, const rasm::ReadbackImage &actual, const rasm::ReadbackImage *expected, const rasm::ReadbackImage *diff)
    {
        const std::string dir = joinPath(options.outDir, test.name);
        std::error_code error;
        std::filesystem::create_directories(dir, error);
        bool ok = rasm::writePng(joinPath(dir, "actual.png"), actual);
        if (expected)
            ok = rasm::writePng(joinPath(dir, "expected.png"), *expected) && ok;
        if (diff)
            ok = rasm::writePng(joinPath(dir, "diff.png"), *diff) && ok;
        return ok;
    }

    // Writes the image as the test's golden (--update), or compares it with expected (another test's image of this run,
    // when the test has sameAs) or with its golden, printing its line. Returns whether it passed.
    bool judgeImage(const Options &options, const ImageTest &test, rasm::ReadbackImage actual, rasm::ReadbackImage expected, double seconds, std::vector<Rendered> &rendered)
    {
        if (options.update)
        {
            std::error_code error;
            std::filesystem::create_directories(options.goldenDir, error);
            const bool written = rasm::writePng(joinPath(options.goldenDir, std::string(test.name) + ".png"), actual);
            std::printf("%-14s %-6s %10s %8s %8.1f\n", test.name, written ? "update" : "FAIL", "-", "-", seconds);
            rendered.push_back({test.name, std::move(actual)});
            return written;
        }
        if (!test.sameAs)
        {
            const std::string golden = joinPath(options.goldenDir, std::string(test.name) + ".png");
            if (std::filesystem::exists(golden) && !rasm::readPng(golden, expected))
            {
                std::printf("%-14s %-6s %10s %8s %8.1f  (the golden does not decode: %s)\n", test.name, "FAIL", "-", "-", seconds, golden.c_str());
                writeFailure(options, test, actual, nullptr, nullptr);
                return false;
            }
        }
        if (expected.pixels.empty())
        {
            std::printf("%-14s %-6s %10s %8s %8.1f  (no golden: --update writes one)\n", test.name, "FAIL", "-", "-", seconds);
            writeFailure(options, test, actual, nullptr, nullptr);
            rendered.push_back({test.name, std::move(actual)});
            return false;
        }

        rasm::ReadbackImage diff;
        uint32_t threshold = test.threshold;
        double fraction = test.fraction;
        if (options.backend == rasm::Backend::DX12 && test.d3d12Threshold > 0)
        {
            threshold = test.d3d12Threshold;
            fraction = test.d3d12Fraction;
        }
        // WebGPU draws on the GPU as D3D12 does there (the same filtering, the same coverage), so it takes D3D12's
        // tolerance where a test has none of its own. Metal's GPU filters and covers as the other GPUs do, apart from
        // lavapipe: D3D12's tolerance fits it too, but for the few tests with their own. On a Mac WebGPU draws through
        // Metal and its images are Metal's (12 tests compared: at most 4 levels apart), so it takes Metal's tolerances.
#if defined(__APPLE__)
        const bool onMetal = options.backend == rasm::Backend::METAL || options.backend == rasm::Backend::WEBGPU;
#else
        const bool onMetal = options.backend == rasm::Backend::METAL;
#endif
        if (!onMetal && options.backend == rasm::Backend::WEBGPU && (test.webgpuThreshold > 0 || test.d3d12Threshold > 0))
        {
            threshold = test.webgpuThreshold > 0 ? test.webgpuThreshold : test.d3d12Threshold;
            fraction = test.webgpuThreshold > 0 ? test.webgpuFraction : test.d3d12Fraction;
        }
        if (onMetal && (test.metalThreshold > 0 || test.d3d12Threshold > 0))
        {
            threshold = test.metalThreshold > 0 ? test.metalThreshold : test.d3d12Threshold;
            fraction = test.metalThreshold > 0 ? test.metalFraction : test.d3d12Fraction;
        }
        const Comparison comparison = compareImages(actual, expected, threshold, diff);
        const double total = static_cast<double>(actual.width) * actual.height;
        const double share = comparison.sizeMatches ? static_cast<double>(comparison.differing) / total : 1.0;
        const bool pass = comparison.sizeMatches && share <= fraction;
        char differing[32];
        std::snprintf(differing, sizeof(differing), "%.4f%%", share * 100.0);
        std::printf("%-14s %-6s %10s %8u %8.1f%s\n", test.name, pass ? "pass" : "FAIL", differing, comparison.maxDiff, seconds, comparison.sizeMatches ? "" : "  (the sizes differ)");
        if (!pass)
            writeFailure(options, test, actual, &expected, comparison.sizeMatches ? &diff : nullptr);
        rendered.push_back({test.name, std::move(actual)});
        return pass;
    }

    // Renders one test and compares it, printing its line. Returns whether it passed.
    bool runTest(rasm::Engine &engine, const Assets &assets, rasm::CameraHandle camera, const Options &options, const ImageTest &test, std::vector<BuiltContent> &built,
                 std::vector<Rendered> &rendered)
    {
        const auto start = std::chrono::steady_clock::now();
        rasm::ReadbackImage actual;
        AllocationCount steady;
        uint32_t pickFailures = 0;
        const bool renderedOk = renderTest(engine, assets, camera, test, built, actual, steady, pickFailures);
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        if (!renderedOk)
        {
            std::printf("%-14s %-6s %10s %8s %8.1f  (it did not render)\n", test.name, "FAIL", "-", "-", seconds);
            return false;
        }
        // A test whose pick checks failed fails (each printed its line), but its image is still written or compared.
        if (pickFailures > 0)
            std::printf("%-14s %-6s %10s %8s %8.1f  (%u pick checks failed)\n", test.name, "FAIL", "-", "-", seconds, pickFailures);
        // A test whose steady frames allocate fails, but its image is still written or compared.
        const bool allocated = steady.count > 0;
        if (allocated)
            std::printf("%-14s %-6s %10s %8s %8.1f  (%llu heap allocations, %llu bytes, in %u steady frames; the first of %llu bytes)\n", test.name, "FAIL", "-", "-", seconds,
                        static_cast<unsigned long long>(steady.count), static_cast<unsigned long long>(steady.bytes), STEADY_FRAMES,
                        static_cast<unsigned long long>(steady.firstSize));
        // A test that compares with another test's image of this run renders that one first when it was not selected.
        rasm::ReadbackImage expected;
        uint32_t ignoredPicks = 0;
        if (test.sameAs && !options.update)
        {
            auto found = std::find_if(rendered.begin(), rendered.end(), [&](const Rendered &r)
                                      { return r.name == test.sameAs; });
            if (found != rendered.end())
                expected = found->image;
            else if (AllocationCount ignored; renderTest(engine, assets, camera, *findTest(test.sameAs), built, expected, ignored, ignoredPicks))
                rendered.push_back({test.sameAs, expected});
        }
        return judgeImage(options, test, std::move(actual), std::move(expected), seconds, rendered) && !allocated && pickFailures == 0;
    }

    // A backend test renders with a RenderContext of its own, and a sameAs one compares with a backend test of this run.
    bool runBackendTest(const Options &options, const ImageTest &test, std::vector<Rendered> &rendered)
    {
        if (test.window && !backendWindowsWork())
        {
            std::printf("%-14s %-6s  (no hidden windows on this platform)\n", test.name, "skip");
            return true;
        }
        const auto start = std::chrono::steady_clock::now();
        const BackendRun run = {.backend = options.backend,
                                .scene = test.scene,
                                .window = test.window,
                                .presentMode = test.presentMode,
                                .width = WIDTH,
                                .height = HEIGHT,
                                .frames = test.frames,
                                .shaderDir = RASM_IMAGE_TESTS_SHADER_DIR};
        rasm::ReadbackImage actual;
        const bool renderedOk = renderBackendTest(run, actual, nullptr);
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        if (!renderedOk)
        {
            std::printf("%-14s %-6s %10s %8s %8.1f  (it did not render)\n", test.name, "FAIL", "-", "-", seconds);
            return false;
        }
        rasm::ReadbackImage expected;
        if (test.sameAs && !options.update)
        {
            auto found = std::find_if(rendered.begin(), rendered.end(), [&](const Rendered &r)
                                      { return r.name == test.sameAs; });
            const ImageTest *other = findTest(test.sameAs);
            BackendRun otherRun = run;
            otherRun.scene = other->scene;
            otherRun.window = other->window;
            otherRun.presentMode = other->presentMode;
            if (found != rendered.end())
                expected = found->image;
            else if (renderBackendTest(otherRun, expected, nullptr))
                rendered.push_back({test.sameAs, expected});
        }
        return judgeImage(options, test, std::move(actual), std::move(expected), seconds, rendered);
    }

    void writeStatsList(std::ofstream &file, const char *name, const std::vector<float> &values, const char *end)
    {
        file << "\"" << name << "\": [";
        for (size_t i = 0; i < values.size(); ++i)
            file << (i > 0 ? ", " : "") << values[i];
        file << "]" << end << "\n";
    }

    // --stats: one backend test's frame times, as an example's --stats writes them (examples/exampleArgs.h).
    bool writeBackendStats(const Options &options, const ImageTest &test)
    {
        BackendStats stats = {.warmup = options.statsWarmup};
        const BackendRun run = {.backend = options.backend,
                                .scene = test.scene,
                                .window = test.window,
                                .presentMode = test.presentMode,
                                .validation = false,
                                .width = 1920,
                                .height = 1080,
                                .frames = options.frames,
                                .shaderDir = RASM_IMAGE_TESTS_SHADER_DIR};
        rasm::ReadbackImage image;
        if (!renderBackendTest(run, image, &stats))
            return false;
        std::ofstream file(options.stats);
        file << "{\n";
        writeStatsList(file, "gpuFrameMs", stats.gpuFrameMs, ",");
        writeStatsList(file, "cpuWorkMs", stats.cpuWorkMs, ",");
        writeStatsList(file, "cpuThreadMs", stats.cpuThreadMs, "");
        file << "}\n";
        return static_cast<bool>(file);
    }

    bool isEngineTest(const ImageTest &test)
    {
        return test.scene == BackendScene::NONE;
    }

    // Vulkan and D3D12 run every test; WebGPU and Metal every test but those they cannot draw (webgpuSkip, metalSkip).
    bool runsOnBackend(const ImageTest &test, rasm::Backend backend)
    {
        return !isEngineTest(test) || backend == rasm::Backend::VULKAN || backend == rasm::Backend::DX12 || (backend == rasm::Backend::WEBGPU && test.webgpuSkip == nullptr) ||
               (backend == rasm::Backend::METAL && test.metalSkip == nullptr);
    }

    // One engine for every test, so the pipelines are compiled once, from source: no disk caches, so every run takes the
    // same path. The backend tests come first, each with a render context of its own. Counts the tests that ran and failed.
    bool runTests(const Options &options, uint32_t &run, uint32_t &failed)
    {
        std::vector<Rendered> rendered;
        bool engineTests = false;
        uint32_t skipped = 0;
        for (const ImageTest &test : TESTS)
        {
            if (!isRun(options, test))
                continue;
            if (!runsOnBackend(test, options.backend))
            {
                ++skipped;
                const char *reason = options.backend == rasm::Backend::WEBGPU ? test.webgpuSkip : options.backend == rasm::Backend::METAL ? test.metalSkip
                                                                                                                                          : nullptr;
                if (reason != nullptr)
                    std::printf("%-14s %-6s %s\n", test.name, "skip", reason);
                continue;
            }
            if (isEngineTest(test))
            {
                engineTests = true;
                continue;
            }
            ++run;
            failed += runBackendTest(options, test, rendered) ? 0 : 1;
            std::fflush(stdout);
        }
        if (skipped > 0)
            std::printf("skipped: %u tests that need parts of the renderer this backend does not have (development plan, phase 6).\n", skipped);
        if (!engineTests)
            return true;

        const rasm::EngineConfig config = {
            .appName = "rasm_image_tests",
            .platform = rasm::PlatformType::HEADLESS,
            .windowWidth = WIDTH,
            .windowHeight = HEIGHT,
            .enableValidation = true,
            .preferredBackend = options.backend,
            .assetRoot = RASM_IMAGE_TESTS_ASSET_ROOT,
            .shaderDir = RASM_IMAGE_TESTS_SHADER_DIR,
            .cacheDir = options.cacheDir,
            .shaderPack = options.shaderPack,
            .occlusionMinDraws = 0}; // the tests' scenes are small, and occlusion culling is one of the things they test
        rasm::Engine engine(config);
        if (!engine.running())
            return false;
        const rasm::CameraHandle camera = engine.createCamera(rasm::CameraProjection{.type = rasm::CameraProjection::Type::PERSPECTIVE,
                                                                                     .perspective{.fovY = 40.0f, .aspect = static_cast<float>(WIDTH) / static_cast<float>(HEIGHT), .nearZ = 0.1f}},
                                                              rasm::Transform{glm::vec3(0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f)});
        const Assets assets = {.sunset = engine.loadEnvironment("environments/venice_sunset_2k.hdr"), .cube = createCube(engine), .sponza = options.sponza};
        if (!camera.isValid() || !assets.sunset.isValid() || !assets.cube.isValid())
            return false;

        std::vector<BuiltContent> built;
        for (size_t i = 0; i < std::size(TESTS); ++i)
        {
            const ImageTest &test = TESTS[i];
            if (!isRun(options, test) || !isEngineTest(test) || !runsOnBackend(test, options.backend))
                continue;
            ++run;
            failed += runTest(engine, assets, camera, options, test, built, rendered) ? 0 : 1;
            std::fflush(stdout);
            // A scene no later test draws goes, so the tests stay under MAX_SCENES; its content (a tile streamer's
            // tiles too) goes before it.
            const bool needed = std::any_of(std::begin(TESTS) + static_cast<std::ptrdiff_t>(i) + 1, std::end(TESTS), [&](const ImageTest &later)
                                            { return isRun(options, later) && later.build == test.build && later.origin == test.origin; });
            for (auto entry = built.begin(); !needed && entry != built.end(); ++entry)
            {
                if (entry->build != test.build || entry->origin != test.origin)
                    continue;
                const rasm::SceneHandle scene = entry->content.scene;
                built.erase(entry);
                engine.destroyScene(scene);
                break;
            }
        }
        return true;
    }
}

int main(int argc, char **argv)
{
    // Unbuffered: the log of a run that is stopped (tools/image_tests.py --timeout) has every finished test's line.
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    Options options;
    if (!parseOptions(argc, argv, options))
        return 2;
    if (options.list)
    {
        for (const ImageTest &test : TESTS)
            std::printf("%s %s\n", test.name, getProcessGroup(test));
        std::fflush(stdout); // not left to the process's exit: CI saw this list come out empty (C27)
        return 0;
    }

    if (!options.stats.empty())
        return writeBackendStats(options, *findTest(options.scenes[0].c_str())) ? 0 : 1;

    uint32_t run = 0;
    uint32_t failed = 0;
    if (!allocationCountingWorks())
        std::printf("The steady frames' allocations are not counted on this platform or build.\n");
    std::printf("%-14s %-6s %10s %8s %8s\n", "test", "result", "differing", "max diff", "seconds");
    const bool any = std::any_of(std::begin(TESTS), std::end(TESTS), [&](const ImageTest &test)
                                 { return isRun(options, test); });
    if (any && !runTests(options, run, failed))
        return 2;
    std::printf("%u of %u tests passed.%s\n", run - failed, run, failed > 0 ? (" Failures are in " + options.outDir + ".").c_str() : "");
    return failed > 0 ? 1 : 0;
}
