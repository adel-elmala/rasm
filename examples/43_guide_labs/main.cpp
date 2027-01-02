#include "glm/glm.hpp"
#include "glm/gtc/constants.hpp"
#include "glm/gtc/quaternion.hpp"

#include "rasm/rasm.h"

#include "exampleArgs.h"
#include "webPage.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

// The scenes that the docs' guides run inside a page (docs/assets/lab.js, lab.live): a small world for each, with the
// settings its guide explains. The guide's sliders send the settings while it runs; in a window they are flags.
//
//   --scene shadows     a road with trees, for the guide on cascaded shadow maps
//     --cascades N  --size N  --distance M  --lambda L   ShadowDesc's fields (4, 2048, 60, 0.7)
//     --lines 1         a line over the road where each cascade ends
//   --scene lights      a yard with many small lights, for the guide on clustered lighting
//     --lights N        how many (300, at most 1000)
//     --range M         how far each one reaches (3.5)
//     --every 1         every pixel shades every light, as without clusters; read only at the start
//     --heat 1          the number of lights each pixel shades, as a color
//   --scene edges       a fence, wires and a turning wheel, for the guides on anti-aliasing
//     --aa N            0 none, 1 MSAA with 4 samples, 2 TAA (2)
//   --moving 0          stands still
//
// In a page two more settings belong to the page alone: zoom (with zoomX and zoomY, 0 to 1) shows a part of the picture with
// large pixels, and paused stops the program while the guide has scrolled away.

namespace
{
    constexpr uint32_t WIDTH = 1280;
    constexpr uint32_t HEIGHT = 720;
    constexpr float FOV_Y = 45.0f;
    constexpr float NEAR_Z = 0.1f;
    constexpr uint32_t MAX_CASCADES = 4;
    constexpr uint32_t LIGHT_COUNT = 1000;
    constexpr uint32_t COLOR_COUNT = 8;
    constexpr float ROAD_PERIOD = 12.0f; // the road's pieces repeat, so a walk of one piece can start again unseen
    constexpr float YARD_SIZE = 60.0f;

    enum class SceneId
    {
        SHADOWS,
        LIGHTS,
        EDGES,
    };

    struct MovingLight
    {
        rasm::LightHandle light;
        rasm::EntityHandle marker;
        glm::vec3 home;
        float radius;
        float speed; // radians per second
        float phase;
    };

    // What the scenes are made of.
    struct Parts
    {
        rasm::MeshHandle cube;
        rasm::MeshHandle cone;
    };

    // The same scene on every run.
    struct Random
    {
        uint32_t state = 12345u;

        float next()
        {
            state = state * 1664525u + 1013904223u;
            return static_cast<float>(state >> 8) / static_cast<float>(1u << 24);
        }

        float range(float low, float high) { return low + (high - low) * next(); }
    };
}

#if defined(__EMSCRIPTEN__)
// clang-format off: these are JavaScript.
// A setting: the newest one the guide sent, or the one in the page's address, or value.
EM_JS(double, getPageSetting, (const char* name, double value), {
    if (!Module.settings) {
        Module.settings = {};
        for (const [key, text] of new URLSearchParams(location.search)) Module.settings[key] = Number(text);
        addEventListener("message", (event) => {
            const sent = event.source === parent && event.data?.rasmSettings;
            if (!sent) return;
            // The frames of a report all have the same settings, and none is from before a pause.
            if (Object.keys(sent).some((key) => sent[key] !== Module.settings[key])) Module.reportStart = undefined;
            Object.assign(Module.settings, sent);
        });
    }
    return Module.settings[UTF8ToString(name)] ?? value;
});

EM_JS(int, isPageScene, (const char* name), { return new URLSearchParams(location.search).get("scene") === UTF8ToString(name) ? 1 : 0; });

// Shows the part of the canvas around (x, y) with pixels zoom times as large.
EM_JS(void, zoomCanvas, (double zoom, double x, double y), {
    const style = document.getElementById("canvas").style;
    style.transformOrigin = `${100 * x}% ${100 * y}%`;
    style.transform = zoom > 1 ? `scale(${zoom})` : "";
    style.imageRendering = zoom > 1 ? "pixelated" : "";
});

// Called in each frame. Tells the guide twice a second that frames are on the screen, with their mean time and settings.
// The mean: when the GPU is the limit, a browser's frames come in turn short and long.
EM_JS(void, reportToGuide, (double lightsVisible, double lightsDropped), {
    if (parent === window) return;
    const now = performance.now();
    if (Module.reportStart === undefined) {
        Module.reportStart = now;
        Module.reportFrames = 0;
        return;
    }
    ++Module.reportFrames;
    if (now - Module.reportStart < 500) return;
    parent.postMessage({rasmFrame: {frameMs: (now - Module.reportStart) / Module.reportFrames, lightsVisible, lightsDropped, settings: Module.settings}}, "*");
    Module.reportStart = now;
    Module.reportFrames = 0;
});

EM_JS(double, getPageCanvasHeight, (), { return document.getElementById("canvas").clientHeight * devicePixelRatio; });
// clang-format on
#endif

namespace
{
    float getSetting(int argc, char **argv, const char *name, float value)
    {
        for (int i = 1; i + 1 < argc; ++i)
        {
            if (std::strncmp(argv[i], "--", 2) == 0 && std::strcmp(argv[i] + 2, name) == 0)
                value = static_cast<float>(std::atof(argv[i + 1]));
        }
#if defined(__EMSCRIPTEN__)
        value = static_cast<float>(getPageSetting(name, value));
#endif
        return value;
    }

    SceneId getSceneId(int argc, char **argv)
    {
        const std::pair<const char *, SceneId> scenes[] = {{"shadows", SceneId::SHADOWS}, {"lights", SceneId::LIGHTS}, {"edges", SceneId::EDGES}};
        for (const auto &[name, id] : scenes)
        {
#if defined(__EMSCRIPTEN__)
            if (isPageScene(name) != 0)
                return id;
#endif
            for (int i = 1; i + 1 < argc; ++i)
            {
                if (std::strcmp(argv[i], "--scene") == 0 && std::strcmp(argv[i + 1], name) == 0)
                    return id;
            }
        }
        return SceneId::SHADOWS;
    }

    rasm::MeshHandle createCube(rasm::Engine &engine)
    {
        // One quad per face, so each face has its own normal.
        const glm::vec3 normals[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
        const glm::vec2 uvs[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
        std::vector<rasm::Vertex> vertices;
        std::vector<uint32_t> indices;
        for (const auto &n : normals)
        {
            // Two axes in the face's plane, ordered so the quad is counter-clockwise seen from outside.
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

    // 1 high and 1 wide, its base on the ground.
    rasm::MeshHandle createCone(rasm::Engine &engine)
    {
        constexpr uint32_t SIDES = 20;
        std::vector<rasm::Vertex> vertices;
        std::vector<uint32_t> indices;
        for (uint32_t i = 0; i <= SIDES; ++i)
        {
            const float angle = glm::two_pi<float>() * static_cast<float>(i) / SIDES;
            const glm::vec3 out(std::cos(angle), 0.0f, -std::sin(angle));
            const glm::vec3 normal = glm::normalize(out + glm::vec3(0.0f, 0.5f, 0.0f));
            const glm::vec2 uv(static_cast<float>(i) / SIDES, 0.0f);
            vertices.push_back({.pos = out * 0.5f, .normal = normal, .uv = {uv, uv, uv}, .tangent = glm::vec4(0.0f)});
            vertices.push_back({.pos = glm::vec3(0.0f, 1.0f, 0.0f), .normal = normal, .uv = {uv, uv, uv}, .tangent = glm::vec4(0.0f)});
            vertices.push_back({.pos = out * 0.5f, .normal = glm::vec3(0.0f, -1.0f, 0.0f), .uv = {uv, uv, uv}, .tangent = glm::vec4(0.0f)});
        }
        for (uint32_t i = 0; i < SIDES; ++i)
        {
            const uint32_t a = 3 * i;
            for (uint32_t index : {a, a + 3, a + 1})
                indices.push_back(index);
            if (i > 0 && i + 1 < SIDES)
            {
                for (uint32_t index : {2u, a + 5, a + 2})
                    indices.push_back(index);
            }
        }
        return engine.createMesh(std::move(vertices), std::move(indices));
    }

    rasm::MaterialHandle createColorMaterial(rasm::Engine &engine, const glm::vec3 &color, float roughness, const glm::vec3 &emissive = glm::vec3(0.0f))
    {
        const rasm::MaterialHandle material = engine.createMaterial(rasm::MaterialType::PBR);
        auto values = engine.getMaterial(material);
        for (uint32_t i = 0; i < 3; ++i)
        {
            values.params[static_cast<uint32_t>(rasm::PbrParam::ALBEDO) + i] = color[static_cast<int>(i)];
            values.params[static_cast<uint32_t>(rasm::PbrParam::EMISSIVE_FACTOR) + i] = emissive[static_cast<int>(i)];
        }
        values.params[static_cast<uint32_t>(rasm::PbrParam::ROUGHNESS)] = roughness;
        engine.updateMaterial(material, values);
        return material;
    }

    rasm::Transform makeTransform(const glm::vec3 &position, const glm::vec3 &scale, const glm::quat &rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f))
    {
        return rasm::Transform{position, rotation, scale};
    }

    rasm::Transform lookAt(const glm::vec3 &eye, const glm::vec3 &target)
    {
        return makeTransform(eye, glm::vec3(1.0f), glm::quatLookAt(glm::normalize(target - eye), glm::vec3(0.0f, 1.0f, 0.0f)));
    }

    rasm::EntityHandle addPart(rasm::Engine &engine, rasm::SceneHandle scene, rasm::MeshHandle mesh, rasm::MaterialHandle material, const rasm::Transform &transform)
    {
        const rasm::EntityHandle entity = engine.createEntity("part", mesh, material, transform);
        engine.addEntityToScene(scene, entity);
        return entity;
    }

    // A straight bar between two points.
    rasm::Transform makeBar(const glm::vec3 &a, const glm::vec3 &b, float width)
    {
        const float length = glm::length(b - a);
        const glm::vec3 along = (b.y < a.y ? a - b : b - a) / length;
        // The turn from up to along: half of it lies between the two.
        const glm::vec3 up(0.0f, 1.0f, 0.0f);
        const glm::quat turn = glm::normalize(glm::quat(1.0f + glm::dot(up, along), glm::cross(up, along)));
        return makeTransform((a + b) * 0.5f, glm::vec3(width, length, width), turn);
    }

    // A clear day: the sky lights the scene from all around and its sun from one side. Returns the sun's light.
    rasm::LightHandle addDay(rasm::Engine &engine, rasm::SceneHandle scene, const glm::vec3 &toSun)
    {
        const rasm::SkyDesc sky{.sunDirection = toSun, .groundColor = glm::vec3(0.12f, 0.13f, 0.07f)};
        engine.setSceneEnvironment(scene, rasm::SceneEnvironment{.environment = engine.createSky(sky)});
        const rasm::LightHandle sun = engine.createLight(rasm::LightType::DIRECTIONAL, rasm::getSunColor(sky), glm::dvec3(0.0), glm::normalize(-toSun), sky.sunIntensity, 0.0f);
        engine.addLightToScene(scene, sun);
        return sun;
    }

    glm::vec3 getHue(uint32_t i)
    {
        const glm::vec3 hues[COLOR_COUNT] = {{1.0f, 0.55f, 0.25f}, {0.3f, 0.6f, 1.0f}, {1.0f, 0.3f, 0.45f}, {0.4f, 1.0f, 0.5f}, {1.0f, 0.85f, 0.4f}, {0.7f, 0.4f, 1.0f}, {0.35f, 0.95f, 1.0f}, {1.0f, 1.0f, 0.95f}};
        return hues[i % COLOR_COUNT];
    }

    void buildRoad(rasm::Engine &engine, rasm::SceneHandle scene, const Parts &parts)
    {
        const rasm::MaterialHandle grass = createColorMaterial(engine, glm::vec3(0.16f, 0.22f, 0.07f), 0.95f);
        const rasm::MaterialHandle stone = createColorMaterial(engine, glm::vec3(0.52f, 0.50f, 0.46f), 0.9f);
        const rasm::MaterialHandle wood = createColorMaterial(engine, glm::vec3(0.35f, 0.22f, 0.12f), 0.8f);
        const rasm::MaterialHandle leaves = createColorMaterial(engine, glm::vec3(0.07f, 0.20f, 0.06f), 0.9f);
        const rasm::MaterialHandle metal = createColorMaterial(engine, glm::vec3(0.10f, 0.11f, 0.12f), 0.5f);
        addPart(engine, scene, parts.cube, grass, makeTransform(glm::vec3(0.0f, -0.6f, -140.0f), glm::vec3(400.0f, 1.0f, 400.0f)));
        addPart(engine, scene, parts.cube, stone, makeTransform(glm::vec3(0.0f, -0.5f, -140.0f), glm::vec3(6.0f, 1.0f, 400.0f)));
        for (int piece = -2; piece < 22; ++piece)
        {
            const float z = -ROAD_PERIOD * static_cast<float>(piece);
            // Trees on the sun's side, whose shadows lie across the road.
            for (int i = 0; i < 2; ++i)
            {
                const glm::vec3 foot(i == 0 ? -5.5f : 6.5f, -0.1f, z - (i == 0 ? 2.0f : 8.0f));
                addPart(engine, scene, parts.cube, wood, makeTransform(foot + glm::vec3(0.0f, 0.7f, 0.0f), glm::vec3(0.3f, 1.4f, 0.3f)));
                for (int level = 0; level < 3; ++level)
                {
                    const auto up = static_cast<float>(level);
                    addPart(engine, scene, parts.cone, leaves, makeTransform(foot + glm::vec3(0.0f, 1.0f + 1.1f * up, 0.0f), glm::vec3(2.6f - 0.6f * up, 2.0f, 2.6f - 0.6f * up)));
                }
            }
            // A lamp, and a railing of thin bars: small things, whose shadows need small texels.
            addPart(engine, scene, parts.cube, metal, makeTransform(glm::vec3(-3.4f, 2.0f, z - 8.0f), glm::vec3(0.09f, 4.2f, 0.09f)));
            addPart(engine, scene, parts.cube, metal, makeTransform(glm::vec3(-2.9f, 4.05f, z - 8.0f), glm::vec3(1.1f, 0.07f, 0.07f)));
            addPart(engine, scene, parts.cube, metal, makeTransform(glm::vec3(-2.4f, 3.9f, z - 8.0f), glm::vec3(0.3f, 0.25f, 0.3f)));
            for (float height : {0.15f, 1.0f})
                addPart(engine, scene, parts.cube, metal, makeTransform(glm::vec3(-3.1f, height, z - 0.5f * ROAD_PERIOD), glm::vec3(0.05f, 0.05f, ROAD_PERIOD)));
            for (int bar = 0; bar < 40; ++bar)
                addPart(engine, scene, parts.cube, metal, makeTransform(glm::vec3(-3.1f, 0.5f, z - 0.3f * (static_cast<float>(bar) + 0.5f)), glm::vec3(0.03f, 1.0f, 0.03f)));
        }
    }

    std::vector<MovingLight> buildYard(rasm::Engine &engine, rasm::SceneHandle scene, const Parts &parts)
    {
        const rasm::MaterialHandle ground = createColorMaterial(engine, glm::vec3(0.5f), 0.8f);
        const rasm::MaterialHandle stone = createColorMaterial(engine, glm::vec3(0.75f, 0.72f, 0.68f), 0.6f);
        addPart(engine, scene, parts.cube, ground, makeTransform(glm::vec3(0.0f, -0.25f, 0.0f), glm::vec3(YARD_SIZE + 10.0f, 0.5f, YARD_SIZE + 10.0f)));
        for (int x = 0; x < 10; ++x)
        {
            for (int z = 0; z < 10; ++z)
                addPart(engine, scene, parts.cube, stone, makeTransform(glm::vec3(-27.0f + 6.0f * static_cast<float>(x), 1.5f, -27.0f + 6.0f * static_cast<float>(z)), glm::vec3(0.8f, 3.0f, 0.8f)));
        }
        const rasm::LightHandle moon = engine.createLight(rasm::LightType::DIRECTIONAL, glm::vec3(0.5f, 0.6f, 1.0f), glm::dvec3(0.0), glm::normalize(glm::vec3(0.4f, -1.0f, -0.6f)), 0.12f, 0.0f);
        engine.addLightToScene(scene, moon);

        rasm::MaterialHandle glows[COLOR_COUNT];
        for (uint32_t i = 0; i < COLOR_COUNT; ++i)
            glows[i] = createColorMaterial(engine, glm::vec3(0.0f), 1.0f, getHue(i) * 6.0f);
        Random random;
        std::vector<MovingLight> lights;
        for (uint32_t i = 0; i < LIGHT_COUNT; ++i)
        {
            MovingLight moving{.home = glm::vec3(random.range(-0.5f, 0.5f) * YARD_SIZE, random.range(0.4f, 2.0f), random.range(-0.5f, 0.5f) * YARD_SIZE),
                               .radius = random.range(0.5f, 2.5f),
                               .speed = random.range(0.3f, 1.2f) * (random.next() < 0.5f ? -1.0f : 1.0f),
                               .phase = random.range(0.0f, glm::two_pi<float>())};
            moving.light = engine.createLight(rasm::LightType::POINT, getHue(i), moving.home, glm::vec3(0.0f, -1.0f, 0.0f), 1.0f, 1.0f);
            moving.marker = engine.createEntity("marker", parts.cube, glows[i % COLOR_COUNT], makeTransform(moving.home, glm::vec3(0.1f)));
            lights.push_back(moving);
        }
        return lights;
    }

    // Returns the turning wheel's spokes and rim, in the wheel's own frame. The wires are as thick as a pixel
    // is 10 m away in a picture of this height: the nearest starts at 8 m, so they are thin on a dense screen too.
    std::vector<std::pair<rasm::EntityHandle, rasm::Transform>> buildEdges(rasm::Engine &engine, rasm::SceneHandle scene, const Parts &parts, float height)
    {
        const float wire = 10.0f * 2.0f * std::tan(0.5f * glm::radians(FOV_Y)) / height;
        const rasm::MaterialHandle grass = createColorMaterial(engine, glm::vec3(0.16f, 0.22f, 0.07f), 0.95f);
        const rasm::MaterialHandle dark = createColorMaterial(engine, glm::vec3(0.04f), 0.6f);
        const rasm::MaterialHandle red = createColorMaterial(engine, glm::vec3(0.55f, 0.05f, 0.03f), 0.5f);
        const rasm::MaterialHandle white = createColorMaterial(engine, glm::vec3(0.8f), 0.7f);
        addPart(engine, scene, parts.cube, grass, makeTransform(glm::vec3(0.0f, -0.5f, -140.0f), glm::vec3(400.0f, 1.0f, 400.0f)));
        // A wire fence close by, along the left side.
        const auto fence = [&](float along, float height)
        { return glm::vec3(-3.4f + 0.16f * along, height, -3.2f - along); };
        for (int i = -7; i < 34; ++i)
        {
            const float foot = 0.28f * static_cast<float>(i);
            for (const auto &[from, to] : {std::pair<float, float>{foot, foot + 2.0f}, std::pair<float, float>{foot + 2.0f, foot}})
                addPart(engine, scene, parts.cube, dark, makeBar(fence(from, 0.0f), fence(to, 2.0f), 0.012f));
        }
        for (int i = 0; i < 5; ++i)
            addPart(engine, scene, parts.cube, dark, makeBar(fence(2.0f * static_cast<float>(i), 0.0f), fence(2.0f * static_cast<float>(i), 2.1f), 0.06f));
        // Poles with wires that hang between them, into the distance.
        for (int pole = 0; pole < 7; ++pole)
        {
            const glm::vec3 top(5.0f - 0.9f * static_cast<float>(pole), 6.0f, -8.0f - 14.0f * static_cast<float>(pole));
            addPart(engine, scene, parts.cube, dark, makeTransform(glm::vec3(top.x, 3.1f, top.z), glm::vec3(0.16f, 6.2f, 0.16f)));
            addPart(engine, scene, parts.cube, dark, makeTransform(top, glm::vec3(2.0f, 0.1f, 0.1f)));
            for (float side : {-0.9f, 0.0f, 0.9f})
            {
                const glm::vec3 from = top + glm::vec3(side, 0.1f, 0.0f);
                const glm::vec3 to = from + glm::vec3(-0.9f, 0.0f, -14.0f);
                constexpr int PIECES = 8;
                const auto hang = [&](int i)
                { const float t = static_cast<float>(i) / PIECES; return glm::mix(from, to, t) - glm::vec3(0.0f, 2.4f * t * (1.0f - t), 0.0f); };
                for (int i = 0; i < PIECES; ++i)
                    addPart(engine, scene, parts.cube, dark, makeBar(hang(i), hang(i + 1), wire));
            }
        }
        // A house whose roof and boards are nearly level, which makes long steps.
        addPart(engine, scene, parts.cube, white, makeTransform(glm::vec3(3.2f, 1.2f, -17.0f), glm::vec3(5.0f, 2.4f, 4.0f), glm::angleAxis(0.5f, glm::vec3(0.0f, 1.0f, 0.0f))));
        addPart(engine, scene, parts.cube, red, makeTransform(glm::vec3(3.2f, 2.55f, -17.0f), glm::vec3(5.6f, 0.3f, 4.6f), glm::angleAxis(0.5f, glm::vec3(0.0f, 1.0f, 0.0f))));
        // The wheel.
        addPart(engine, scene, parts.cube, dark, makeBar(glm::vec3(-1.2f, 0.0f, -13.3f), glm::vec3(0.0f, 3.2f, -13.3f), 0.12f));
        addPart(engine, scene, parts.cube, dark, makeBar(glm::vec3(1.2f, 0.0f, -13.3f), glm::vec3(0.0f, 3.2f, -13.3f), 0.12f));
        std::vector<std::pair<rasm::EntityHandle, rasm::Transform>> wheel;
        constexpr int SPOKES = 24;
        const auto rim = [](int i, float radius)
        { const float angle = glm::two_pi<float>() * static_cast<float>(i) / SPOKES; return glm::vec3(std::cos(angle), std::sin(angle), 0.0f) * radius; };
        for (int i = 0; i < SPOKES; ++i)
        {
            for (const rasm::Transform &bar : {makeBar(rim(i, 0.1f), rim(i, 2.6f), 0.025f), makeBar(rim(i, 2.6f), rim(i + 1, 2.6f), 0.06f)})
                wheel.emplace_back(addPart(engine, scene, parts.cube, i % 3 == 0 ? red : dark, bar), bar);
        }
        return wheel;
    }

    // Where each cascade ends, as a view depth: the rule of the engine's getShadowSplits.
    void getSplits(const rasm::ShadowDesc &shadow, float *splits)
    {
        for (uint32_t i = 1; i <= shadow.cascadeCount; ++i)
        {
            const float part = static_cast<float>(i) / static_cast<float>(shadow.cascadeCount);
            splits[i - 1] = shadow.splitLambda * NEAR_Z * std::pow(shadow.distance / NEAR_Z, part) + (1.0f - shadow.splitLambda) * (NEAR_Z + (shadow.distance - NEAR_Z) * part);
        }
    }
}

int main(int argc, char **argv)
{
    ExampleArgs args = parseExampleArgs(argc, argv);
    const auto setting = [&](const char *name, float value)
    { return getSetting(argc, argv, name, value); };
    const SceneId sceneId = getSceneId(argc, argv);
    rasm::EngineConfig config = {
        .appName = "RASM: a guide's lab",
        .windowWidth = WIDTH,
        .windowHeight = HEIGHT,
        .enableValidation = true,
        .preferredBackend = rasm::Backend::VULKAN,
        .assetRoot = RASM_EXAMPLE_ASSET_ROOT,
        .shaderDir = RASM_EXAMPLE_SHADER_DIR,
        .clusteredLighting = setting("every", 0.0f) == 0.0f,
        .antiAliasing = pageAntiAliasing(rasm::AntiAliasing::MSAA_4X)};
    applyExampleArgs(args, config);
    rasm::Engine engine(config);
    if (!engine.running())
        return 1;

    const rasm::SceneHandle scene = engine.createScene();
    const Parts parts{.cube = createCube(engine), .cone = createCone(engine)};
    const rasm::CameraHandle camera = engine.createCamera({.type = rasm::CameraProjection::Type::PERSPECTIVE, .perspective = {.fovY = FOV_Y, .aspect = 16.0f / 9.0f, .nearZ = NEAR_Z}}, rasm::Transform{});
    engine.addCameraToScene(scene, camera);
    if (!parts.cube.isValid() || !parts.cone.isValid() || !camera.isValid())
        return 1;

    rasm::LightHandle sun;
    std::vector<MovingLight> lights;
    std::vector<std::pair<rasm::EntityHandle, rasm::Transform>> wheel;
    rasm::EntityHandle lines[MAX_CASCADES];
    uint32_t lightsShown = 0;
    if (sceneId == SceneId::SHADOWS)
    {
        buildRoad(engine, scene, parts);
        sun = addDay(engine, scene, glm::vec3(-0.75f, 0.62f, -0.35f));
        for (uint32_t i = 0; i < MAX_CASCADES; ++i)
            lines[i] = addPart(engine, scene, parts.cube, createColorMaterial(engine, glm::vec3(0.0f), 1.0f, getHue(i) * 2.0f), rasm::Transform{});
    }
    else if (sceneId == SceneId::LIGHTS)
    {
        lights = buildYard(engine, scene, parts);
        engine.setCameraTransform(camera, lookAt(glm::vec3(0.0f, 15.0f, 34.0f), glm::vec3(0.0f, 0.0f, 6.0f)));
    }
    else
    {
        float height = static_cast<float>(HEIGHT);
#if defined(__EMSCRIPTEN__)
        if (!args.headless)
            height = static_cast<float>(getPageCanvasHeight());
#endif
        wheel = buildEdges(engine, scene, parts, height);
        sun = addDay(engine, scene, glm::vec3(0.4f, 0.6f, 0.5f));
        engine.setCameraTransform(camera, lookAt(glm::vec3(0.0f, 1.7f, 0.0f), glm::vec3(0.0f, 2.6f, -10.0f)));
    }

    args.pageHint = "";
    if (args.waitForLoads)
        engine.waitForLoads();
    float time = 0.0f; // by frame without a window, so frame N is the same on every run
    while (exampleRunning(engine, args))
    {
#if defined(__EMSCRIPTEN__)
        while (getPageSetting("paused", 0.0) != 0.0)
            emscripten_sleep(100);
        zoomCanvas(getPageSetting("zoom", 1.0), getPageSetting("zoomX", 0.5), getPageSetting("zoomY", 0.5));
        const rasm::FrameStats &stats = engine.getFrameStats();
        reportToGuide(stats.lightsVisible, stats.lightsDropped);
#endif
        time += setting("moving", 1.0f) * (args.headless ? 1.0f / 60.0f : std::min(engine.getDeltaTime(), 0.1f));
        engine.pollEvents();

        rasm::View view{.scene = scene, .camera = camera};
        if (sun.isValid())
        {
            view.shadows[0] = rasm::ShadowDesc{.light = sun};
            view.shadowCount = 1;
        }
        if (sceneId == SceneId::SHADOWS)
        {
            rasm::ShadowDesc &shadow = view.shadows[0];
            shadow.cascadeCount = static_cast<uint32_t>(std::clamp(setting("cascades", 4.0f), 1.0f, static_cast<float>(MAX_CASCADES)));
            shadow.size = static_cast<uint32_t>(std::clamp(setting("size", 2048.0f), 256.0f, 4096.0f));
            shadow.distance = std::clamp(setting("distance", 60.0f), 5.0f, 300.0f);
            shadow.splitLambda = std::clamp(setting("lambda", 0.7f), 0.0f, 1.0f);

            constexpr float EYE = 2.2f;
            constexpr float SLOPE = 0.12f; // the view goes down by this much per meter
            const float walked = std::fmod(1.4f * time, ROAD_PERIOD);
            engine.setCameraTransform(camera, lookAt(glm::vec3(0.6f, EYE, -walked), glm::vec3(0.0f, EYE - 10.0f * SLOPE, -walked - 10.0f)));
            float splits[MAX_CASCADES];
            getSplits(shadow, splits);
            for (uint32_t i = 0; i < MAX_CASCADES; ++i)
            {
                // The depth is measured along the view, which looks down: the line is where that depth meets the road.
                const bool shown = setting("lines", 0.0f) != 0.0f && i < shadow.cascadeCount;
                const float ahead = shown ? splits[i] * std::sqrt(1.0f + SLOPE * SLOPE) - EYE * SLOPE : 0.0f;
                engine.updateTransform(lines[i], makeTransform(glm::vec3(0.0f, shown ? 0.01f : -2.0f, -walked - ahead), glm::vec3(6.0f, 0.02f, 0.04f + 0.006f * ahead)));
            }
        }
        else if (sceneId == SceneId::LIGHTS)
        {
            const auto wanted = static_cast<uint32_t>(std::clamp(setting("lights", 300.0f), 0.0f, static_cast<float>(LIGHT_COUNT)));
            const float range = std::clamp(setting("range", 3.5f), 0.5f, 20.0f);
            for (; lightsShown < wanted; ++lightsShown)
            {
                engine.addLightToScene(scene, lights[lightsShown].light);
                engine.addEntityToScene(scene, lights[lightsShown].marker);
            }
            for (; lightsShown > wanted; --lightsShown)
            {
                engine.removeLightFromScene(scene, lights[lightsShown - 1].light);
                engine.removeEntityFromScene(scene, lights[lightsShown - 1].marker);
            }
            for (uint32_t i = 0; i < lightsShown; ++i)
            {
                const MovingLight &moving = lights[i];
                const float angle = moving.phase + moving.speed * time;
                rasm::Light light = engine.getLight(moving.light);
                light.position = glm::dvec3(moving.home + glm::vec3(std::cos(angle), 0.0f, std::sin(angle)) * moving.radius);
                light.range = range;
                light.intensity = 1.47f;
                engine.updateLight(moving.light, light);
                engine.updateTransform(moving.marker, makeTransform(glm::vec3(light.position), glm::vec3(0.1f)));
            }
            engine.setDebugView(setting("heat", 0.0f) != 0.0f ? rasm::DebugView::LIGHT_COUNT : rasm::DebugView::NONE);
        }
        else
        {
            const rasm::AntiAliasing modes[] = {rasm::AntiAliasing::NONE, rasm::AntiAliasing::MSAA_4X, rasm::AntiAliasing::TAA};
            view.antiAliasing = modes[static_cast<int>(std::clamp(setting("aa", 2.0f), 0.0f, 2.0f))];
            const glm::quat turn = glm::angleAxis(0.4f * time, glm::vec3(0.0f, 0.0f, 1.0f));
            for (const auto &[bar, local] : wheel)
                engine.updateTransform(bar, makeTransform(glm::vec3(0.0f, 3.2f, -13.0f) + turn * glm::vec3(local.position), local.scale, turn * local.rotation));
        }
        engine.render(&view, 1);
    }
    return exampleExit(args);
}
