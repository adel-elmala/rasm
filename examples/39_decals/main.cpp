// Example 39: decals.
//
//   road       yellow arrows painted down a lane of the ground (albedo with alpha), near and far, and a grid decal seen
//              at a grazing angle: the mips come from the surface's own change of position, so far away they neither
//              shimmer nor alias
//   wall       a steel plate (albedo, normal and ORM: metal, smooth, with rivets) and a red splat on a wall
//   impacts    burnt craters (albedo, normal, ORM) on the wall and on a crate's corner (the side faces fade by their angle)
//   splats     on the helmet's top, across its UV seams, and wrapped over a sphere, across its UV seam
//   fox        a fox runs through a decal box: an animated mesh takes no decal (DecalReceive::AUTO)
//
// Options:
//   --aa taa             the scene target gets a motion color and the frames blend (addTaaPass)
//   --msaa N             N samples per pixel (2, 4 or 8)
//   --far                everything 6000 km from the origin
//   --orbit              the camera moves: it circles the scene, or with --view 1 drives down the lane
//   --view N             0: the whole scene, 1: the road at a grazing angle, 2: the helmet, the crate and the plate from above, 3: the
//                        wall up close
//   --stress N           N more impacts scattered over the ground and the wall
//   --no-decals          the scene without decals (the cost of the decals is the difference)
//   --offscreen          every decal 1 km below the ground: the scene has decals but none on screen, so each pixel pays
//                        only its cluster's count
//   --unclustered        RendererConfig::clusteredLighting off: every pixel tests every decal
//   --scene-check        saves the scene to assets/generated/39_decals/check.rscene, loads it again and checks its decals
//   --bench              the GPU time per pass
#include "glm/glm.hpp"
#include "glm/gtc/matrix_transform.hpp"
#include "glm/gtc/quaternion.hpp"

#include "rasm/rasm.h"

#include "exampleArgs.h"
#include "exampleBench.h"

#if defined(RASM_IMGUI)
#include "imgui.h"
#endif

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

namespace
{
    constexpr double FIXED_STEP_SECONDS = 1.0 / 60.0;
    constexpr float FOX_SCALE = 0.012f;
    const glm::dvec3 FAR_ORIGIN = glm::dvec3(6.0e6, 0.0, 0.0);
    const glm::vec3 SUN_DIRECTION = glm::vec3(-0.5f, -1.0f, -0.4f);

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

    rasm::MeshHandle createBox(rasm::Engine &engine)
    {
        std::vector<rasm::Vertex> vertices;
        std::vector<uint32_t> indices;
        addBox(vertices, indices, glm::vec3(-0.5f), glm::vec3(0.5f));
        return engine.createMesh(std::move(vertices), std::move(indices));
    }

    // A UV sphere: its seam (u = 0 and 1) runs down the side that faces +Z.
    rasm::MeshHandle createSphere(rasm::Engine &engine, uint32_t rings, uint32_t sides)
    {
        std::vector<rasm::Vertex> vertices;
        std::vector<uint32_t> indices;
        for (uint32_t r = 0; r <= rings; ++r)
        {
            const float theta = 3.14159265f * static_cast<float>(r) / static_cast<float>(rings);
            for (uint32_t s = 0; s <= sides; ++s)
            {
                const float u = static_cast<float>(s) / static_cast<float>(sides);
                const float phi = 6.2831853f * u;
                const glm::vec3 n(std::sin(theta) * std::sin(phi), std::cos(theta), std::sin(theta) * std::cos(phi));
                vertices.push_back({.pos = n * 0.5f, .normal = n, .uv = {glm::vec2(u, static_cast<float>(r) / static_cast<float>(rings)), glm::vec2(0.0f), glm::vec2(0.0f)}, .tangent = glm::vec4(0.0f)});
            }
        }
        for (uint32_t r = 0; r < rings; ++r)
        {
            for (uint32_t s = 0; s < sides; ++s)
            {
                const uint32_t a = r * (sides + 1) + s;
                const uint32_t b = a + sides + 1;
                for (uint32_t index : {a, b, a + 1, a + 1, b, b + 1})
                    indices.push_back(index);
            }
        }
        return engine.createMesh(std::move(vertices), std::move(indices));
    }

    rasm::MaterialHandle createColorMaterial(rasm::Engine &engine, const glm::vec3 &color, float roughness, float metallic)
    {
        auto material = engine.createMaterial(rasm::MaterialType::PBR);
        auto values = engine.getMaterial(material);
        for (uint32_t i = 0; i < 3; ++i)
            values.params[static_cast<uint32_t>(rasm::PbrParam::ALBEDO) + i] = color[i];
        values.params[static_cast<uint32_t>(rasm::PbrParam::ROUGHNESS)] = roughness;
        values.params[static_cast<uint32_t>(rasm::PbrParam::METALLIC)] = metallic;
        engine.updateMaterial(material, values);
        return material;
    }

    // A box whose -Z face lies on the surface at position with normal +Z of the rotation: depth reaches in front of and
    // behind it, so a surface that is not quite flat stays inside.
    glm::quat facing(const glm::vec3 &normal, const glm::vec3 &up)
    {
        const glm::vec3 z = glm::normalize(normal);
        const glm::vec3 x = glm::normalize(glm::cross(up, z));
        const glm::vec3 y = glm::cross(z, x);
        return glm::quat_cast(glm::mat3(x, y, z));
    }

    rasm::Transform getRunnerTransform(const glm::dvec3 &origin, double seconds)
    {
        // Back and forth along x through the splat at (2, 0, 1.5), turning at the ends, clear of the lane.
        const double x = 1.2 + 1.8 * std::sin(seconds * 0.8);
        const float yaw = std::cos(seconds * 0.8) >= 0.0 ? 1.5707964f : -1.5707964f;
        return rasm::Transform{origin + glm::dvec3(x, 0.0, 1.5), glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(FOX_SCALE)};
    }

    float hash(uint32_t i, uint32_t seed)
    {
        uint32_t h = i * 374761393u + seed * 668265263u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return static_cast<float>((h ^ (h >> 16)) & 0xFFFFu) / 65535.0f;
    }
}

int main(int argc, char **argv)
{
    ExampleArgs args = parseExampleArgs(argc, argv);
    bool taa = false;
    uint32_t samples = 1;
    bool far = false;
    bool orbit = false;
    uint32_t view = 0;
    uint32_t stress = 0;
    bool decalsOn = true;
    bool offscreen = false;
    bool unclustered = false;
    bool sceneCheck = false;
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--aa") == 0 && i + 1 < argc)
            taa = std::strcmp(argv[++i], "taa") == 0;
        else if (std::strcmp(argv[i], "--msaa") == 0 && i + 1 < argc)
            samples = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        else if (std::strcmp(argv[i], "--far") == 0)
            far = true;
        else if (std::strcmp(argv[i], "--orbit") == 0)
            orbit = true;
        else if (std::strcmp(argv[i], "--view") == 0 && i + 1 < argc)
            view = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        else if (std::strcmp(argv[i], "--stress") == 0 && i + 1 < argc)
            stress = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        else if (std::strcmp(argv[i], "--no-decals") == 0)
            decalsOn = false;
        else if (std::strcmp(argv[i], "--offscreen") == 0)
            offscreen = true;
        else if (std::strcmp(argv[i], "--unclustered") == 0)
            unclustered = true;
        else if (std::strcmp(argv[i], "--scene-check") == 0)
            sceneCheck = true;
    }

    rasm::EngineConfig config = {.appName = "example_39",
                                 .windowWidth = 1280,
                                 .windowHeight = 720,
                                 .enableValidation = true,
                                 .preferredBackend = rasm::Backend::VULKAN,
                                 .assetRoot = RASM_EXAMPLE_ASSET_ROOT,
                                 .shaderDir = RASM_EXAMPLE_SHADER_DIR,
                                 .ui = true};
    config.clusteredLighting = !unclustered;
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

    const glm::dvec3 origin = far ? FAR_ORIGIN : glm::dvec3(0.0);
    const rasm::SceneHandle scene = engine.createScene();
    const rasm::MeshHandle foxMesh = engine.loadGLTF("models/gltf/Fox/Fox.glb");
    const rasm::MeshHandle helmetMesh = engine.loadGLTF("models/gltf/DamagedHelmet/DamagedHelmet.gltf");
    const rasm::MeshHandle cubeMesh = createBox(engine);
    const rasm::MeshHandle sphereMesh = createSphere(engine, 32, 48);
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
    if (!foxMesh.isValid() || !helmetMesh.isValid() || !cubeMesh.isValid() || !sphereMesh.isValid() || !arrow.isValid() || !impact.isValid() || !impactNormal.isValid() ||
        !impactOrm.isValid() || !plate.isValid() || !plateNormal.isValid() || !plateOrm.isValid() || !grid.isValid() || !splat.isValid())
        return 1;
    engine.waitForLoads();
    const int32_t run = engine.findAnimation(foxMesh, "Run");
    if (!engine.isLoaded(foxMesh) || run < 0)
        return 1;

    const rasm::MaterialHandle groundMaterial = createColorMaterial(engine, glm::vec3(0.3f, 0.3f, 0.32f), 0.85f, 0.0f);
    const rasm::MaterialHandle wallMaterial = createColorMaterial(engine, glm::vec3(0.75f, 0.72f, 0.66f), 0.8f, 0.0f);
    const rasm::MaterialHandle crateMaterial = createColorMaterial(engine, glm::vec3(0.55f, 0.38f, 0.22f), 0.7f, 0.0f);
    const rasm::MaterialHandle ballMaterial = createColorMaterial(engine, glm::vec3(0.8f, 0.8f, 0.85f), 0.4f, 0.0f);
    auto place = [&](const char *name, rasm::MeshHandle mesh, rasm::MaterialHandle material, const glm::dvec3 &position, const glm::quat &rotation, const glm::vec3 &scale)
    {
        const rasm::EntityHandle entity = engine.createEntity(name, mesh, material, rasm::Transform{origin + position, rotation, scale});
        engine.addEntityToScene(scene, entity);
        return entity;
    };
    const glm::quat identity(1.0f, 0.0f, 0.0f, 0.0f);
    const glm::vec3 up(0.0f, 1.0f, 0.0f);
    place("ground", cubeMesh, groundMaterial, glm::dvec3(0.0, -0.05, -10.0), identity, glm::vec3(16.0f, 0.1f, 50.0f));
    place("wall", cubeMesh, wallMaterial, glm::dvec3(-1.0, 1.5, -3.0), identity, glm::vec3(6.0f, 3.0f, 0.3f));
    place("crate", cubeMesh, crateMaterial, glm::dvec3(-2.6, 0.5, 0.2), glm::angleAxis(0.5f, up), glm::vec3(1.0f));
    place("ball", sphereMesh, ballMaterial, glm::dvec3(2.6, 0.8, -1.4), glm::angleAxis(-0.5f, up), glm::vec3(1.6f));
    place("helmet", helmetMesh, {}, glm::dvec3(0.3, 1.0, -1.6), glm::angleAxis(1.5707964f, glm::vec3(1.0f, 0.0f, 0.0f)), glm::vec3(0.7f));
    const rasm::EntityHandle fox = engine.createEntity("fox", foxMesh, {}, getRunnerTransform(origin, 0.0));
    engine.addEntityToScene(scene, fox);
    engine.playAnimation(fox, {.clip = static_cast<uint32_t>(run)});

    std::vector<rasm::DecalHandle> decals;
    std::vector<rasm::DecalDesc> descs;
    auto addDecal = [&](rasm::DecalDesc desc)
    {
        if (offscreen)
            desc.position.y -= 1000.0;
        const rasm::DecalHandle decal = engine.createDecal(scene, desc);
        if (decal.isValid())
        {
            decals.push_back(decal);
            descs.push_back(desc);
        }
    };
    if (decalsOn)
    {
        // Road arrows down the ground, pointing away from the camera: the box's +Z up, its +Y (the image's up) to -Z.
        const glm::quat onGround = facing(up, glm::vec3(0.0f, 0.0f, -1.0f));
        for (int i = 0; i < 6; ++i)
            addDecal({.position = origin + glm::dvec3(4.6, 0.0, 2.0 - 6.0 * i), .rotation = onGround, .halfExtents = glm::vec3(0.6f, 1.2f, 0.25f), .albedo = arrow});
        addDecal({.position = origin + glm::dvec3(6.6, 0.0, -14.0), .rotation = onGround, .halfExtents = glm::vec3(1.2f, 14.0f, 0.25f), .albedo = grid, .tint = glm::vec4(0.9f, 0.95f, 1.0f, 0.8f)});

        // The wall: a steel plate, a splat over it (higher priority, so on top), impacts.
        const glm::quat onWall = facing(glm::vec3(0.0f, 0.0f, 1.0f), up);
        addDecal({.position = origin + glm::dvec3(-2.2, 1.5, -2.85), .rotation = onWall, .halfExtents = glm::vec3(0.8f, 0.8f, 0.2f), .albedo = plate, .normal = plateNormal, .orm = plateOrm});
        addDecal({.position = origin + glm::dvec3(-1.6, 1.0, -2.85), .rotation = glm::angleAxis(0.4f, glm::vec3(0.0f, 0.0f, 1.0f)) * onWall, .halfExtents = glm::vec3(0.7f, 0.7f, 0.2f), .albedo = splat, .priority = 1});
        addDecal({.position = origin + glm::dvec3(0.6, 1.9, -2.85), .rotation = onWall, .halfExtents = glm::vec3(0.45f, 0.45f, 0.2f), .albedo = impact, .normal = impactNormal, .orm = impactOrm});
        addDecal({.position = origin + glm::dvec3(1.3, 1.2, -2.85), .rotation = glm::angleAxis(2.0f, glm::vec3(0.0f, 0.0f, 1.0f)) * onWall, .halfExtents = glm::vec3(0.3f, 0.3f, 0.2f), .albedo = impact, .normal = impactNormal, .orm = impactOrm});

        // An impact on the crate's corner, seen from the front: the side faces turn away from its axis and fade.
        const glm::dvec3 corner = glm::dvec3(-2.6, 0.75, 0.2) + glm::dvec3(glm::angleAxis(0.5f, up) * glm::vec3(0.5f, 0.0f, 0.5f));
        addDecal({.position = origin + corner, .rotation = facing(glm::angleAxis(0.5f, up) * glm::vec3(0.6f, 0.0f, 1.0f), up), .halfExtents = glm::vec3(0.4f, 0.4f, 0.4f), .albedo = impact, .normal = impactNormal, .orm = impactOrm});
        // On the helmet, across its UV seams, and a splat over the ball's seam.
        addDecal({.position = origin + glm::dvec3(0.3, 1.45, -1.3), .rotation = facing(glm::vec3(0.0f, 0.8f, 0.6f), glm::vec3(0.0f, 0.0f, -1.0f)), .halfExtents = glm::vec3(0.3f, 0.3f, 0.5f), .albedo = splat, .angleFadeStart = 1.1f, .angleFadeEnd = 1.45f});
        addDecal({.position = origin + glm::dvec3(2.6, 0.8, -1.4), .rotation = facing(glm::vec3(-0.5f, 0.0f, 1.0f), up), .halfExtents = glm::vec3(0.6f, 0.6f, 0.9f), .albedo = splat, .angleFadeStart = 1.2f, .angleFadeEnd = 1.5f});
        // Where the fox runs: it takes none of it.
        addDecal({.position = origin + glm::dvec3(2.0, 0.0, 1.5), .rotation = onGround, .halfExtents = glm::vec3(0.9f, 0.9f, 1.0f), .albedo = splat});

        for (uint32_t i = 0; i < stress; ++i)
        {
            const bool onTheWall = (i % 4) == 0;
            const float size = 0.08f + 0.2f * hash(i, 3);
            const glm::quat spin = glm::angleAxis(6.2831853f * hash(i, 4), glm::vec3(0.0f, 0.0f, 1.0f));
            const glm::dvec3 position = onTheWall ? glm::dvec3(-4.0 + 6.0 * hash(i, 1), 0.2 + 2.6 * hash(i, 2), -2.85) : glm::dvec3(-7.0 + 14.0 * hash(i, 1), 0.0, 2.0 - 30.0 * hash(i, 2));
            addDecal({.position = origin + position, .rotation = (onTheWall ? onWall : onGround) * spin, .halfExtents = glm::vec3(size, size, 0.2f), .albedo = impact, .normal = impactNormal, .orm = impactOrm, .fadeStart = 40.0f, .fadeEnd = 60.0f});
        }
    }

    struct CameraView
    {
        glm::dvec3 eye;
        glm::dvec3 target;
    };
    const CameraView views[4] = {{glm::dvec3(1.0, 3.2, 7.5), glm::dvec3(0.0, 0.8, -2.0)},
                                 {glm::dvec3(4.6, 0.5, 5.0), glm::dvec3(3.2, 0.0, -20.0)},
                                 {glm::dvec3(-0.6, 2.2, 0.6), glm::dvec3(-0.6, 1.0, -1.4)},
                                 {glm::dvec3(-0.8, 1.6, 1.0), glm::dvec3(-0.8, 1.4, -3.0)}};
    const CameraView &chosen = views[view < 4 ? view : 0];
    const glm::dvec3 eye = origin + chosen.eye;
    const glm::dvec3 target = origin + chosen.target;
    const rasm::CameraHandle camera = engine.createCamera(
        rasm::CameraProjection{.type = rasm::CameraProjection::Type::PERSPECTIVE,
                               .perspective{.fovY = 45.0f, .aspect = static_cast<float>(config.windowWidth) / static_cast<float>(config.windowHeight), .nearZ = 0.05f}},
        rasm::Transform{eye, glm::quatLookAt(glm::normalize(glm::vec3(target - eye)), up), glm::vec3(1.0f)});
    engine.setCameraController(camera, rasm::CameraController{.type = rasm::CameraController::Type::TRACK_BALL,
                                                              .trackBall = {.radius = static_cast<float>(glm::length(target - eye)), .center = glm::vec3(target - origin), .orbitSensitivity = 1.0f},
                                                              .easingSpeed = 6.0f});
    if (far || orbit || view != 0)
        engine.setCameraController(camera, rasm::CameraController{.type = rasm::CameraController::Type::NONE});
    engine.addCameraToScene(scene, camera);
    const rasm::LightHandle sun = engine.createLight(rasm::LightType::DIRECTIONAL, glm::vec3(1.0f, 0.95f, 0.85f), glm::vec3(0.0f), glm::normalize(SUN_DIRECTION), 2.0f, 0.0f);
    const rasm::LightHandle lamp = engine.createLight(rasm::LightType::POINT, glm::vec3(1.0f, 0.7f, 0.4f), origin + glm::dvec3(-1.0, 2.6, -2.2), glm::vec3(0.0f, -1.0f, 0.0f), 4.0f, 5.0f);
    engine.addLightToScene(scene, sun);
    engine.addLightToScene(scene, lamp);
    engine.setSceneEnvironment(scene, rasm::SceneEnvironment{.environment = engine.loadEnvironment("environments/venice_sunset_2k.hdr"), .intensity = 0.3f});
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
    const rasm::SceneShadow shadow = engine.addShadowPasses(graph, scene, camera, rasm::ShadowDesc{.light = sun, .cascadeCount = 4, .size = 2048, .distance = 30.0f});
    if (!shadow.map.isValid() || !engine.addScenePasses(graph, scene, camera, sceneTarget, &shadow, 1))
        return 1;
    rasm::RenderTargetHandle resolved = sceneTarget;
    if (taa)
        resolved = engine.addTaaPass(graph, sceneTarget, camera);
    else if (samples > 1)
        resolved = engine.addMsaaResolvePass(graph, sceneTarget, camera);
    if (!resolved.isValid() || !engine.addToneMapPass(graph, resolved, camera))
        return 1;
    engine.addUiPass(graph);

#if defined(RASM_IMGUI)
    engine.setUiCallback(
        [&]()
        {
            const float scale = ImGui::GetStyle().FontScaleDpi;
            ImGui::SetNextWindowPos(ImVec2(10.0f * scale, static_cast<float>(engine.getMainWindow().height) - 10.0f * scale), ImGuiCond_Always, ImVec2(0.0f, 1.0f));
            ImGui::Begin("Decals", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
            const rasm::FrameStats &stats = engine.getFrameStats();
            ImGui::Text("%zu decals, %u visible", decals.size(), stats.decalsVisible);
            ImGui::Text("fox receives decals: %s", engine.receivesDecals(fox) ? "yes" : "no");
            ImGui::End();
        });
#endif

    // Decals go into a scene file by their desc, their textures by path, and come back (the meshes made in code have no
    // file, so they are left out).
    if (sceneCheck)
    {
        const char *path = "generated/39_decals/check.rscene";
        rasm::LoadedScene loaded;
        if (!rasm::saveScene(engine, scene, path, rasm::SceneSaveOptions{.skipUnsaved = true}) || !rasm::loadScene(engine, path, loaded) || loaded.decals.size() != decals.size())
        {
            std::printf("scene check: %zu decals saved, %zu loaded\n", decals.size(), loaded.decals.size());
            return 1;
        }
        rasm::DecalDesc back;
        const rasm::DecalDesc &last = descs.back();
        const bool same = engine.getDecal(loaded.decals.back(), back) && back.position == last.position && back.halfExtents == last.halfExtents && back.priority == last.priority &&
                          back.albedo.isValid() == last.albedo.isValid() && back.tint == last.tint;
        std::printf("scene check: %zu decals saved and loaded, the last %s\n", loaded.decals.size(), same ? "the same" : "different");
        rasm::destroyLoadedScene(engine, loaded);
        if (!same)
            return 1;
    }

    if (args.waitForLoads)
        engine.waitForLoads();

    double seconds = 0.0;
    auto lastTime = std::chrono::steady_clock::now();
    while (exampleRunning(engine, args))
    {
        const auto now = std::chrono::steady_clock::now();
        const double step = args.fixedStep || bench.on ? FIXED_STEP_SECONDS : std::chrono::duration<double>(now - lastTime).count();
        seconds += step;
        lastTime = now;
        engine.setAnimationTime(seconds);
        engine.updateTransform(fox, getRunnerTransform(origin, seconds));
        if (orbit && view == 1)
        {
            const glm::dvec3 forward = glm::dvec3(0.0, 0.0, -1.5 * seconds);
            engine.setCameraTransform(camera, rasm::Transform{eye + forward, glm::quatLookAt(glm::normalize(glm::vec3(target - eye)), up), glm::vec3(1.0f)});
        }
        else if (orbit)
        {
            const double angle = seconds * 0.4;
            const glm::dvec3 offset = chosen.eye - chosen.target;
            const glm::dvec3 from = target + glm::dvec3(offset.x * std::cos(angle) + offset.z * std::sin(angle), offset.y, -offset.x * std::sin(angle) + offset.z * std::cos(angle));
            engine.setCameraTransform(camera, rasm::Transform{from, glm::quatLookAt(glm::normalize(glm::vec3(target - from)), up), glm::vec3(1.0f)});
        }
        graph.execute(camera);
        addBenchFrame(bench, engine.getFrameStats());
    }
    printBench(bench, config, engine.getRenderContext().hasMeshShaders());
    if (bench.on)
        std::printf("decals: %zu, %u visible\n", decals.size(), engine.getFrameStats().decalsVisible);
    return exampleExit(args);
}
