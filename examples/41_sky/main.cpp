#include "glm/glm.hpp"
#include "glm/gtc/constants.hpp"
#include "glm/gtc/quaternion.hpp"

#include "rasm/rasm.h"

#include "exampleArgs.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>

#if defined(RASM_IMGUI)
#include "imgui.h"
#endif

// A day in a valley under a sky made from the sun's direction (rasm/sky.h). The sky lights the valley from all around,
// and getSunColor gives the sun's light the color the air leaves it: white at noon, red in the evening.
//
// Options:
//   --hour H       the time of day, 0 to 24 (16)
//   --speed S      hours of the day per second (0.25; 0 under --headless)
//   --haze H       dust and water in the air (1: a clear day, 10: a hazy one)
//   --fog V        fog in the valley, which hides what is V meters away (0: none)
//   --altitude A   the camera and the sky's viewer A meters up (0), to see the sky darken and the horizon sink

namespace
{
    constexpr uint32_t GRID = 320;
    constexpr float GRID_SIZE = 6000.0f;

    struct Options
    {
        float hour = 16.0f;
        float speed = 0.25f;
        float haze = 1.0f;
        float fog = 0.0f;
        float altitude = 0.0f;
    };
}

namespace
{
    Options parseOptions(int argc, char **argv)
    {
        Options options;
        const std::pair<const char *, float *> values[] = {{"--hour", &options.hour}, {"--speed", &options.speed}, {"--haze", &options.haze}, {"--fog", &options.fog}, {"--altitude", &options.altitude}};
        for (int i = 1; i < argc; ++i)
        {
            if (std::strcmp(argv[i], "--headless") == 0)
                options.speed = 0.0f;
        }
        for (int i = 1; i + 1 < argc; ++i)
        {
            for (const auto &[name, value] : values)
            {
                if (std::strcmp(argv[i], name) == 0)
                    *value = static_cast<float>(std::atof(argv[i + 1]));
            }
        }
        return options;
    }

    float hash(int x, int y)
    {
        uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return static_cast<float>((h ^ (h >> 16)) & 0xFFFFFFu) / static_cast<float>(0xFFFFFF);
    }

    float noise(glm::vec2 p)
    {
        const glm::vec2 cell = glm::floor(p);
        const glm::vec2 f = p - cell;
        const glm::vec2 u = f * f * (3.0f - 2.0f * f);
        const int x = static_cast<int>(cell.x);
        const int y = static_cast<int>(cell.y);
        return glm::mix(glm::mix(hash(x, y), hash(x + 1, y), u.x), glm::mix(hash(x, y + 1), hash(x + 1, y + 1), u.x), u.y);
    }

    // Mountains around a flat valley that opens to the west (-X), where the sun sets.
    float getGroundHeight(glm::vec2 p)
    {
        float ridges = 0.0f;
        float size = 0.5f;
        glm::vec2 q = p / 900.0f + 7.3f;
        for (int octave = 0; octave < 6; ++octave)
        {
            const float ridge = 1.0f - std::abs(noise(q) * 2.0f - 1.0f);
            ridges += size * ridge * ridge;
            size *= 0.5f;
            q = glm::vec2(1.6f * q.x + 1.2f * q.y, -1.2f * q.x + 1.6f * q.y);
        }
        const float away = glm::length(p * glm::vec2(p.x < 0.0f ? 0.45f : 1.0f, 1.0f));
        const float mountains = glm::smoothstep(250.0f, 2200.0f, away);
        return ridges * 1100.0f * mountains + 2.0f * noise(p / 40.0f) - 1.0f;
    }

    rasm::MeshHandle createGround(rasm::Engine &engine)
    {
        std::vector<rasm::Vertex> vertices;
        std::vector<uint32_t> indices;
        std::vector<uint32_t> colors;
        const float step = GRID_SIZE / static_cast<float>(GRID);
        for (uint32_t z = 0; z <= GRID; ++z)
        {
            for (uint32_t x = 0; x <= GRID; ++x)
            {
                const glm::vec2 p = glm::vec2(x, z) * step - 0.5f * GRID_SIZE;
                const float height = getGroundHeight(p);
                const glm::vec3 normal = glm::normalize(glm::vec3(getGroundHeight(p - glm::vec2(step, 0.0f)) - getGroundHeight(p + glm::vec2(step, 0.0f)), 2.0f * step,
                                                                  getGroundHeight(p - glm::vec2(0.0f, step)) - getGroundHeight(p + glm::vec2(0.0f, step))));
                const glm::vec2 uv = p / 10.0f;
                vertices.push_back({.pos = glm::vec3(p.x, height, p.y), .normal = normal, .uv = {uv, uv, uv}, .tangent = glm::vec4(0.0f)});
                // Grass, rock where it is steep, snow high up. In sRGB, as vertex colors are.
                const float steep = 1.0f - glm::smoothstep(0.70f, 0.86f, normal.y);
                const float snow = glm::smoothstep(430.0f, 560.0f, height + 90.0f * noise(p / 60.0f)) * glm::smoothstep(0.55f, 0.75f, normal.y);
                glm::vec3 color = glm::mix(glm::vec3(0.36f, 0.43f, 0.22f), glm::vec3(0.47f, 0.52f, 0.28f), noise(p / 90.0f));
                color = glm::mix(color, glm::vec3(0.46f, 0.43f, 0.40f), steep);
                color = glm::mix(color, glm::vec3(0.93f, 0.95f, 0.97f), snow);
                const glm::uvec3 bytes = glm::uvec3(color * 255.0f + 0.5f);
                colors.push_back(bytes.r | (bytes.g << 8) | (bytes.b << 16) | 0xFF000000u);
            }
        }
        for (uint32_t z = 0; z < GRID; ++z)
        {
            for (uint32_t x = 0; x < GRID; ++x)
            {
                const uint32_t a = z * (GRID + 1) + x;
                for (uint32_t index : {a, a + GRID + 1, a + 1, a + 1, a + GRID + 1, a + GRID + 2})
                    indices.push_back(index);
            }
        }
        return engine.createMesh(std::move(vertices), std::move(indices), std::move(colors));
    }

    rasm::MeshHandle createSphere(rasm::Engine &engine)
    {
        constexpr uint32_t RINGS = 32;
        constexpr uint32_t SEGMENTS = 64;
        std::vector<rasm::Vertex> vertices;
        std::vector<uint32_t> indices;
        for (uint32_t ring = 0; ring <= RINGS; ++ring)
        {
            for (uint32_t segment = 0; segment <= SEGMENTS; ++segment)
            {
                const glm::vec2 uv(static_cast<float>(segment) / SEGMENTS, static_cast<float>(ring) / RINGS);
                const float theta = glm::pi<float>() * uv.y;
                const float phi = glm::two_pi<float>() * uv.x;
                const glm::vec3 n(std::sin(theta) * std::cos(phi), std::cos(theta), -std::sin(theta) * std::sin(phi));
                vertices.push_back({.pos = n, .normal = n, .uv = {uv, uv, uv}, .tangent = glm::vec4(0.0f)});
            }
        }
        for (uint32_t ring = 0; ring < RINGS; ++ring)
        {
            for (uint32_t segment = 0; segment < SEGMENTS; ++segment)
            {
                const uint32_t a = ring * (SEGMENTS + 1) + segment;
                const uint32_t b = a + SEGMENTS + 1;
                for (uint32_t index : {a, b, a + 1, a + 1, b, b + 1})
                    indices.push_back(index);
            }
        }
        return engine.createMesh(std::move(vertices), std::move(indices));
    }

    rasm::MaterialHandle createColorMaterial(rasm::Engine &engine, const glm::vec3 &color, float roughness, float metallic)
    {
        const rasm::MaterialHandle material = engine.createMaterial(rasm::MaterialType::PBR);
        auto values = engine.getMaterial(material);
        for (uint32_t i = 0; i < 3; ++i)
            values.params[static_cast<uint32_t>(rasm::PbrParam::ALBEDO) + i] = color[i];
        values.params[static_cast<uint32_t>(rasm::PbrParam::ROUGHNESS)] = roughness;
        values.params[static_cast<uint32_t>(rasm::PbrParam::METALLIC)] = metallic;
        engine.updateMaterial(material, values);
        return material;
    }

    // The sun rises at 6 in the east (+X), stands in the south (+Z) at noon, 55 degrees up, and sets at 18 in the west.
    glm::vec3 getSunDirection(float hour)
    {
        const float turn = (hour - 6.0f) / 24.0f * glm::two_pi<float>();
        const float noon = glm::radians(55.0f);
        return {std::cos(turn), std::sin(turn) * std::sin(noon), std::sin(turn) * std::cos(noon)};
    }
}

int main(int argc, char **argv)
{
    ExampleArgs args = parseExampleArgs(argc, argv);
    Options options = parseOptions(argc, argv);
    rasm::EngineConfig config = {.appName = "example_41",
                                 .windowWidth = 1280,
                                 .windowHeight = 720,
                                 .enableValidation = true,
                                 .preferredBackend = rasm::Backend::VULKAN,
                                 .assetRoot = RASM_EXAMPLE_ASSET_ROOT,
                                 .shaderDir = RASM_EXAMPLE_SHADER_DIR,
                                 .ui = true};
    applyExampleArgs(args, config);
    rasm::Engine engine(config);
    if (!engine.running())
        return 1;

    const rasm::SceneHandle scene = engine.createScene();
    const rasm::MeshHandle ground = createGround(engine);
    const rasm::MeshHandle sphere = createSphere(engine);
    const rasm::MaterialHandle earth = createColorMaterial(engine, glm::vec3(1.0f), 0.95f, 0.0f);
    engine.addEntityToScene(scene, engine.createEntity("ground", ground, earth));
    // Three balls that show the light: chalk, a mirror and red lacquer.
    const std::pair<glm::vec3, glm::vec2> balls[] = {{glm::vec3(0.8f), {0.9f, 0.0f}}, {glm::vec3(0.95f), {0.05f, 1.0f}}, {glm::vec3(0.6f, 0.03f, 0.02f), {0.25f, 0.0f}}};
    for (int i = 0; i < 3; ++i)
    {
        const auto &[color, surface] = balls[i];
        const glm::vec2 p(-14.0f, static_cast<float>(i - 1) * 3.2f);
        engine.addEntityToScene(scene, engine.createEntity("ball", sphere, createColorMaterial(engine, color, surface.x, surface.y),
                                                           rasm::Transform{glm::dvec3(p.x, getGroundHeight(p) + 1.2f, p.y), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.3f)}));
    }

    rasm::SkyDesc skyDesc{.sunDirection = getSunDirection(options.hour), .altitude = options.altitude, .haze = options.haze, .groundColor = glm::vec3(0.12f, 0.13f, 0.07f)};
    const rasm::EnvironmentHandle sky = engine.createSky(skyDesc);
    engine.setSceneEnvironment(scene, rasm::SceneEnvironment{.environment = sky});
    // Fog lies in the valley, and the sky lights it: white by day, red in the evening.
    rasm::SceneFog fog{.enabled = options.fog > 0.0f, .visibility = options.fog > 0.0f ? options.fog : 800.0f, .scaleHeight = 40.0f};
    const rasm::LightHandle sun = engine.createLight(rasm::LightType::DIRECTIONAL);
    engine.addLightToScene(scene, sun);

    const glm::vec3 eye(0.0f, 3.2f + options.altitude, 0.0f);
    const glm::vec3 toward = glm::normalize(glm::vec3(-1.0f, options.altitude > 0.0f ? -0.1f : 0.1f, 0.0f));
    const rasm::CameraHandle camera = engine.createCamera(rasm::CameraProjection{.type = rasm::CameraProjection::Type::PERSPECTIVE, .perspective = {.fovY = 50.0f, .aspect = 16.0f / 9.0f, .nearZ = 0.1f}},
                                                          rasm::Transform{eye, glm::quatLookAt(toward, glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(1.0f)});
    engine.setCameraController(camera, rasm::CameraController{.type = rasm::CameraController::Type::FREE_FLY, .freeFly = {.speed = 20.0f, .lookSensitivity = 1.5f}, .easingSpeed = 6.0f});
    engine.addCameraToScene(scene, camera);
    if (!sky.isValid() || !sun.isValid() || !camera.isValid())
        return 1;
    // Evening and night are far darker than noon.
    engine.setCameraAutoExposure(camera, rasm::AutoExposure{.enabled = true, .minimum = 0.6f, .maximum = 40.0f});

#if defined(RASM_IMGUI)
    engine.setUiCallback(
        [&]()
        {
            const float scale = ImGui::GetStyle().FontScaleDpi;
            ImGui::SetNextWindowPos(ImVec2(10.0f * scale, static_cast<float>(engine.getMainWindow().height) - 10.0f * scale), ImGuiCond_Always, ImVec2(0.0f, 1.0f));
            ImGui::Begin("Sky", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
            ImGui::SliderFloat("Hour", &options.hour, 0.0f, 24.0f, "%.2f");
            ImGui::SliderFloat("Hours per second", &options.speed, 0.0f, 2.0f);
            ImGui::SliderFloat("Haze", &skyDesc.haze, 0.0f, 20.0f);
            ImGui::Checkbox("Fog", &fog.enabled);
            ImGui::SliderFloat("Visibility (m)", &fog.visibility, 50.0f, 5000.0f, "%.0f", ImGuiSliderFlags_Logarithmic);
            ImGui::SliderFloat("Fog height (m)", &fog.scaleHeight, 5.0f, 500.0f, "%.0f", ImGuiSliderFlags_Logarithmic);
            ImGui::End();
        });
#endif

    const rasm::View view{.scene = scene, .camera = camera, .shadows = {rasm::ShadowDesc{.light = sun, .distance = 120.0f}}, .shadowCount = 1};
    if (args.waitForLoads)
        engine.waitForLoads();
    while (exampleRunning(engine, args))
    {
        const float step = args.fixedStep ? 1.0f / 60.0f : engine.getDeltaTime();
        options.hour = std::fmod(options.hour + options.speed * step, 24.0f);
        skyDesc.sunDirection = getSunDirection(options.hour);
        skyDesc.altitude = std::max(static_cast<float>(engine.getCameraTransform(camera).position.y), 0.0f);
        engine.updateSky(sky, skyDesc);
        engine.setSceneFog(scene, fog);
        rasm::Light light = engine.getLight(sun);
        light.direction = -skyDesc.sunDirection;
        light.color = rasm::getSunColor(skyDesc);
        light.intensity = skyDesc.sunIntensity;
        engine.updateLight(sun, light);

        engine.render(&view, 1);
    }
    return exampleExit(args);
}
