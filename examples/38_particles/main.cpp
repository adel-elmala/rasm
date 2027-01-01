// Example 38: GPU particles.
//
//   campfire   fire (ADDITIVE, a flipbook of smoke puffs, color and size over life), smoke above it (SORTED back to front,
//              curl noise, drag) and sparks (ADDITIVE, stretched along their speed, gravity, bouncing off the ground and
//              the crates by the depth of two frames before)
//   sword      a fox runs in a circle with a sword in its paw (attachEntity); an emitter on the paw's node at the blade's
//              tip (ParticleEmitterDesc::parent, node) spawns sparks, each at its own time in the frame where the tip
//              was then, so the trail stays even at any speed
//   mist       a WEIGHTED violet mist in a box, through the crates: soft where it meets them and the ground
//   ring       motes on the surface of a torus (ParticleShape::MESH, by area)
//
// Options:
//   --aa taa             the scene target gets a motion color and the frames blend (addTaaPass)
//   --msaa N             N samples per pixel (2, 4 or 8)
//   --far                everything 6000 km from the origin
//   --stress N           one more emitter of N particles (ADDITIVE, or --stress-blend weighted|sorted)
//   --hard               softness 0 on every emitter (the cost of soft particles is the difference)
//   --no-particles       the scene without emitters (the cost of the particles is the difference)
//   --closeup            the camera runs beside the fox, so its sword's trail fills the picture
//   --scene-check        saves the scene to assets/generated/38_particles/check.rscene, loads it again and checks its emitters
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

#include <algorithm>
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
    constexpr double CIRCLE_RADIUS = 1.6;
    constexpr double CIRCLE_SPEED = 0.9; // radians per second
    constexpr float SWORD_LENGTH = 0.8f;
    constexpr uint32_t ATLAS_FRAME = 64;
    constexpr uint32_t ATLAS_SIDE = 4;
    const glm::dvec3 FAR_ORIGIN = glm::dvec3(6.0e6, 0.0, 0.0);
    const glm::vec3 SUN_DIRECTION = glm::vec3(-0.4f, -1.0f, -0.6f);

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

    rasm::MeshHandle createBox(rasm::Engine &engine, const glm::vec3 &min, const glm::vec3 &max)
    {
        std::vector<rasm::Vertex> vertices;
        std::vector<uint32_t> indices;
        addBox(vertices, indices, min, max);
        return engine.createMesh(std::move(vertices), std::move(indices));
    }

    rasm::MeshHandle createSword(rasm::Engine &engine)
    {
        std::vector<rasm::Vertex> vertices;
        std::vector<uint32_t> indices;
        addBox(vertices, indices, glm::vec3(-0.012f, -0.1f, -0.012f), glm::vec3(0.012f, 0.0f, 0.012f));
        addBox(vertices, indices, glm::vec3(-0.07f, 0.0f, -0.015f), glm::vec3(0.07f, 0.02f, 0.015f));
        addBox(vertices, indices, glm::vec3(-0.022f, 0.02f, -0.005f), glm::vec3(0.022f, SWORD_LENGTH, 0.005f));
        return engine.createMesh(std::move(vertices), std::move(indices));
    }

    // A torus around +Y: its positions and indices, for the mesh and for the MESH emitter.
    void buildTorus(float radius, float tube, uint32_t rings, uint32_t sides, std::vector<rasm::Vertex> &vertices, std::vector<uint32_t> &indices)
    {
        for (uint32_t r = 0; r <= rings; ++r)
        {
            const float u = 6.2831853f * static_cast<float>(r) / static_cast<float>(rings);
            for (uint32_t s = 0; s <= sides; ++s)
            {
                const float v = 6.2831853f * static_cast<float>(s) / static_cast<float>(sides);
                const glm::vec3 center(std::cos(u) * radius, 0.0f, std::sin(u) * radius);
                const glm::vec3 normal(std::cos(u) * std::cos(v), std::sin(v), std::sin(u) * std::cos(v));
                vertices.push_back({.pos = center + normal * tube, .normal = normal, .uv = {glm::vec2(0.0f), glm::vec2(0.0f), glm::vec2(0.0f)}, .tangent = glm::vec4(0.0f)});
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

    float hashNoise(int x, int y, int seed)
    {
        uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u + static_cast<uint32_t>(seed) * 2147483647u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return static_cast<float>((h ^ (h >> 16)) & 0xFFFF) / 65535.0f;
    }

    float valueNoise(float x, float y, int seed)
    {
        const int ix = static_cast<int>(std::floor(x));
        const int iy = static_cast<int>(std::floor(y));
        const float fx = x - static_cast<float>(ix);
        const float fy = y - static_cast<float>(iy);
        const float sx = fx * fx * (3.0f - 2.0f * fx);
        const float sy = fy * fy * (3.0f - 2.0f * fy);
        const float a = hashNoise(ix, iy, seed);
        const float b = hashNoise(ix + 1, iy, seed);
        const float c = hashNoise(ix, iy + 1, seed);
        const float d = hashNoise(ix + 1, iy + 1, seed);
        return a + (b - a) * sx + (c - a) * sy + (a - b - c + d) * sx * sy;
    }

    // A 4 x 4 flipbook of a smoke puff that grows and thins out: white, its shape in alpha.
    rasm::TextureHandle createPuffAtlas(rasm::Engine &engine)
    {
        const uint32_t size = ATLAS_FRAME * ATLAS_SIDE;
        std::vector<uint8_t> pixels(static_cast<size_t>(size) * size * 4, 255);
        for (uint32_t frame = 0; frame < ATLAS_SIDE * ATLAS_SIDE; ++frame)
        {
            const float t = static_cast<float>(frame) / static_cast<float>(ATLAS_SIDE * ATLAS_SIDE - 1);
            for (uint32_t y = 0; y < ATLAS_FRAME; ++y)
            {
                for (uint32_t x = 0; x < ATLAS_FRAME; ++x)
                {
                    const float px = (static_cast<float>(x) + 0.5f) / ATLAS_FRAME * 2.0f - 1.0f;
                    const float py = (static_cast<float>(y) + 0.5f) / ATLAS_FRAME * 2.0f - 1.0f;
                    const float radius = std::sqrt(px * px + py * py);
                    float noise = 0.0f;
                    float amplitude = 0.5f;
                    float frequency = 3.0f;
                    for (int octave = 0; octave < 4; ++octave)
                    {
                        noise += amplitude * valueNoise(px * frequency + t * 1.5f, py * frequency - t * 2.0f, octave);
                        amplitude *= 0.5f;
                        frequency *= 2.0f;
                    }
                    const float edge = 0.55f + 0.35f * t;
                    float alpha = std::clamp((edge - radius) / edge * 1.6f, 0.0f, 1.0f);
                    alpha *= std::clamp(noise * 1.6f - 0.25f - 0.35f * t, 0.0f, 1.0f);
                    const uint32_t ax = (frame % ATLAS_SIDE) * ATLAS_FRAME + x;
                    const uint32_t ay = (frame / ATLAS_SIDE) * ATLAS_FRAME + y;
                    pixels[(static_cast<size_t>(ay) * size + ax) * 4 + 3] = static_cast<uint8_t>(alpha * 255.0f + 0.5f);
                }
            }
        }
        const rasm::TextureHandle texture = engine.createTexture({.name = "puff atlas", .width = size, .height = size, .format = rasm::Format::R8G8B8A8_SRGB});
        if (!texture.isValid() || !engine.getRenderContext().fillTexture(texture, pixels.data()))
            return {};
        return texture;
    }

    rasm::Transform makeTransform(const glm::dvec3 &position, float scale, float yaw)
    {
        return rasm::Transform{position, glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(scale)};
    }

    rasm::Transform getRunnerTransform(const glm::dvec3 &origin, double seconds)
    {
        const double angle = CIRCLE_SPEED * seconds;
        const glm::dvec3 position = origin + glm::dvec3(1.2 + CIRCLE_RADIUS * std::cos(angle), 0.0, -0.6 + CIRCLE_RADIUS * std::sin(angle));
        return makeTransform(position, FOX_SCALE, static_cast<float>(-angle));
    }

    // The sword's matrix in the hand node's space: at the rest pose its grip is at the node and its blade points along the
    // fox's forward axis, tilted up (as example 37).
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

    void setColors(rasm::ParticleEmitterDesc &desc, std::initializer_list<rasm::ParticleColorKey> keys)
    {
        desc.colorCount = 0;
        for (const rasm::ParticleColorKey &key : keys)
            desc.colors[desc.colorCount++] = key;
    }

    void setSizes(rasm::ParticleEmitterDesc &desc, std::initializer_list<rasm::ParticleSizeKey> keys)
    {
        desc.sizeCount = 0;
        for (const rasm::ParticleSizeKey &key : keys)
            desc.sizes[desc.sizeCount++] = key;
    }
}

int main(int argc, char **argv)
{
    ExampleArgs args = parseExampleArgs(argc, argv);
    bool taa = false;
    uint32_t samples = 1;
    bool far = false;
    uint32_t stress = 0;
    rasm::ParticleBlend stressBlend = rasm::ParticleBlend::ADDITIVE;
    bool hard = false;
    bool particlesOn = true;
    bool closeup = false;
    bool sceneCheck = false;
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--aa") == 0 && i + 1 < argc)
            taa = std::strcmp(argv[++i], "taa") == 0;
        else if (std::strcmp(argv[i], "--msaa") == 0 && i + 1 < argc)
            samples = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        else if (std::strcmp(argv[i], "--far") == 0)
            far = true;
        else if (std::strcmp(argv[i], "--stress") == 0 && i + 1 < argc)
            stress = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        else if (std::strcmp(argv[i], "--stress-blend") == 0 && i + 1 < argc)
        {
            ++i;
            stressBlend = std::strcmp(argv[i], "sorted") == 0 ? rasm::ParticleBlend::SORTED : (std::strcmp(argv[i], "weighted") == 0 ? rasm::ParticleBlend::WEIGHTED : rasm::ParticleBlend::ADDITIVE);
        }
        else if (std::strcmp(argv[i], "--hard") == 0)
            hard = true;
        else if (std::strcmp(argv[i], "--no-particles") == 0)
            particlesOn = false;
        else if (std::strcmp(argv[i], "--closeup") == 0)
            closeup = true;
        else if (std::strcmp(argv[i], "--scene-check") == 0)
            sceneCheck = true;
    }

    rasm::EngineConfig config = {.appName = "example_38",
                                 .windowWidth = 1280,
                                 .windowHeight = 720,
                                 .enableValidation = true,
                                 .preferredBackend = rasm::Backend::VULKAN,
                                 .assetRoot = RASM_EXAMPLE_ASSET_ROOT,
                                 .shaderDir = RASM_EXAMPLE_SHADER_DIR,
                                 .ui = true};
    if (stress > config.maxParticles / 2)
        config.maxParticles = stress * 2;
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
    const rasm::MeshHandle cubeMesh = createBox(engine, glm::vec3(-0.5f), glm::vec3(0.5f));
    const rasm::MeshHandle swordMesh = createSword(engine);
    std::vector<rasm::Vertex> torusVertices;
    std::vector<uint32_t> torusIndices;
    buildTorus(0.7f, 0.08f, 48, 12, torusVertices, torusIndices);
    std::vector<glm::vec3> torusPositions;
    for (const rasm::Vertex &vertex : torusVertices)
        torusPositions.push_back(vertex.pos);
    const std::vector<uint32_t> torusTriangles = torusIndices;
    const rasm::MeshHandle torusMesh = engine.createMesh(std::move(torusVertices), std::move(torusIndices));
    const rasm::TextureHandle puff = createPuffAtlas(engine);
    if (!foxMesh.isValid() || !cubeMesh.isValid() || !swordMesh.isValid() || !torusMesh.isValid() || !puff.isValid())
        return 1;
    engine.waitForLoads();
    const int32_t run = engine.findAnimation(foxMesh, "Run");
    const int32_t hand = engine.findAnimationNode(foxMesh, "b_RightHand_08");
    if (!engine.isLoaded(foxMesh) || run < 0 || hand < 0)
        return 1;

    // The ground, two crates the mist and the sparks meet, logs under the fire, the ring.
    const rasm::MaterialHandle groundMaterial = createColorMaterial(engine, glm::vec3(0.42f, 0.4f, 0.36f), 0.9f, 0.0f, 0.0f);
    const rasm::MaterialHandle crateMaterial = createColorMaterial(engine, glm::vec3(0.55f, 0.38f, 0.22f), 0.7f, 0.0f, 0.0f);
    const rasm::MaterialHandle logMaterial = createColorMaterial(engine, glm::vec3(0.25f, 0.16f, 0.1f), 0.8f, 0.0f, 0.0f);
    const rasm::MaterialHandle steel = createColorMaterial(engine, glm::vec3(0.85f, 0.87f, 0.9f), 0.25f, 1.0f, 0.0f);
    const rasm::MaterialHandle ringMaterial = createColorMaterial(engine, glm::vec3(0.3f, 0.6f, 1.0f), 0.3f, 0.0f, 1.5f);
    auto place = [&](const char *name, rasm::MeshHandle mesh, rasm::MaterialHandle material, const glm::dvec3 &position, const glm::quat &rotation, const glm::vec3 &scale)
    {
        const rasm::EntityHandle entity = engine.createEntity(name, mesh, material, rasm::Transform{origin + position, rotation, scale});
        engine.addEntityToScene(scene, entity);
        return entity;
    };
    const glm::quat identity(1.0f, 0.0f, 0.0f, 0.0f);
    place("ground", cubeMesh, groundMaterial, glm::dvec3(0.0, -0.05, -2.0), identity, glm::vec3(30.0f, 0.1f, 30.0f));
    place("crate", cubeMesh, crateMaterial, glm::dvec3(2.6, 0.4, 1.4), glm::angleAxis(0.3f, glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(0.8f));
    place("crate", cubeMesh, crateMaterial, glm::dvec3(3.5, 0.3, 0.6), glm::angleAxis(-0.2f, glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(0.6f));
    place("log", cubeMesh, logMaterial, glm::dvec3(-2.0, 0.07, 0.4), glm::angleAxis(0.6f, glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(0.9f, 0.14f, 0.14f));
    place("log", cubeMesh, logMaterial, glm::dvec3(-2.0, 0.07, 0.4), glm::angleAxis(-0.6f, glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(0.9f, 0.14f, 0.14f));
    place("ring", torusMesh, ringMaterial, glm::dvec3(0.2, 1.6, -2.6), glm::angleAxis(1.2f, glm::vec3(1.0f, 0.0f, 0.0f)), glm::vec3(1.0f));

    // The fox and its sword (attachEntity), its sparks from the blade's tip.
    const rasm::EntityHandle fox = engine.createEntity("fox", foxMesh, {}, getRunnerTransform(origin, 0.0));
    engine.addEntityToScene(scene, fox);
    const rasm::Transform swordLocal = getSwordLocal(engine, fox, hand);
    engine.playAnimation(fox, {.clip = static_cast<uint32_t>(run)});
    const rasm::EntityHandle sword = engine.createEntity("sword", swordMesh, steel, swordLocal);
    engine.addEntityToScene(scene, sword);
    engine.attachEntity(sword, fox, hand);

    std::vector<rasm::ParticleEmitterHandle> emitters;
    std::vector<rasm::ParticleEmitterDesc> descs;
    auto addEmitter = [&](rasm::ParticleEmitterDesc desc)
    {
        if (hard)
            desc.softness = 0.0f;
        const rasm::ParticleEmitterHandle emitter = engine.createParticleEmitter(scene, desc);
        if (emitter.isValid())
        {
            emitters.push_back(emitter);
            descs.push_back(desc);
        }
        return emitter;
    };
    const glm::dvec3 fire = origin + glm::dvec3(-2.0, 0.12, 0.4);
    if (particlesOn)
    {
        rasm::ParticleEmitterDesc flames;
        flames.transform = rasm::Transform{fire, identity, glm::vec3(1.0f)};
        flames.capacity = 1024;
        flames.seed = 1;
        flames.rate = 140.0f;
        flames.shape = rasm::ParticleShape::CONE;
        flames.shapeSize = glm::vec3(0.22f);
        flames.coneAngle = 0.25f;
        flames.speed = glm::vec2(0.5f, 1.0f);
        flames.lifetime = glm::vec2(0.5f, 0.9f);
        flames.size = glm::vec2(0.35f, 0.55f);
        flames.spin = glm::vec2(-1.5f, 1.5f);
        flames.gravity = glm::vec3(0.0f, 0.8f, 0.0f);
        flames.drag = 1.0f;
        flames.noiseStrength = 1.2f;
        flames.noiseScale = 2.0f;
        flames.texture = puff;
        flames.flipbookColumns = ATLAS_SIDE;
        flames.flipbookRows = ATLAS_SIDE;
        setColors(flames, {{0.0f, glm::vec4(1.0f, 0.6f, 0.2f, 0.0f)}, {0.12f, glm::vec4(1.0f, 0.42f, 0.1f, 0.9f)}, {0.6f, glm::vec4(0.8f, 0.14f, 0.02f, 0.45f)}, {1.0f, glm::vec4(0.3f, 0.03f, 0.01f, 0.0f)}});
        setSizes(flames, {{0.0f, 0.6f}, {0.4f, 1.0f}, {1.0f, 0.4f}});
        flames.intensity = 4.0f;
        flames.softness = 0.25f;
        addEmitter(flames);

        rasm::ParticleEmitterDesc smoke = flames;
        smoke.transform.position = fire + glm::dvec3(0.0, 0.7, 0.0);
        smoke.blend = rasm::ParticleBlend::SORTED;
        smoke.capacity = 512;
        smoke.seed = 2;
        smoke.rate = 30.0f;
        smoke.shapeSize = glm::vec3(0.25f);
        smoke.speed = glm::vec2(0.3f, 0.6f);
        smoke.lifetime = glm::vec2(4.0f, 6.0f);
        smoke.size = glm::vec2(0.6f, 0.9f);
        smoke.spin = glm::vec2(-0.4f, 0.4f);
        smoke.gravity = glm::vec3(0.15f, 0.25f, 0.0f);
        smoke.drag = 0.4f;
        smoke.noiseStrength = 0.6f;
        smoke.noiseScale = 0.8f;
        setColors(smoke, {{0.0f, glm::vec4(0.12f, 0.11f, 0.1f, 0.0f)}, {0.15f, glm::vec4(0.16f, 0.15f, 0.14f, 0.7f)}, {0.6f, glm::vec4(0.3f, 0.3f, 0.3f, 0.35f)}, {1.0f, glm::vec4(0.45f, 0.45f, 0.45f, 0.0f)}});
        setSizes(smoke, {{0.0f, 0.5f}, {1.0f, 3.0f}});
        smoke.intensity = 1.0f;
        smoke.softness = 0.5f;
        addEmitter(smoke);

        rasm::ParticleEmitterDesc sparks;
        sparks.transform = rasm::Transform{fire + glm::dvec3(0.0, 0.1, 0.0), identity, glm::vec3(1.0f)};
        sparks.capacity = 512;
        sparks.seed = 3;
        sparks.rate = 25.0f;
        sparks.bursts[0] = {.time = 0.5f, .count = 40, .cycles = 0, .interval = 2.5f};
        sparks.burstCount = 1;
        sparks.shape = rasm::ParticleShape::CONE;
        sparks.shapeSize = glm::vec3(0.15f);
        sparks.coneAngle = 0.6f;
        sparks.speed = glm::vec2(2.0f, 4.5f);
        sparks.lifetime = glm::vec2(1.0f, 2.2f);
        sparks.size = glm::vec2(0.025f, 0.04f);
        sparks.gravity = glm::vec3(0.0f, -6.0f, 0.0f);
        sparks.drag = 0.3f;
        sparks.noiseStrength = 2.0f;
        sparks.noiseScale = 1.5f;
        sparks.collision = rasm::ParticleCollision::BOUNCE;
        sparks.bounce = 0.4f;
        setColors(sparks, {{0.0f, glm::vec4(1.0f, 0.8f, 0.4f, 1.0f)}, {0.7f, glm::vec4(1.0f, 0.4f, 0.1f, 1.0f)}, {1.0f, glm::vec4(0.6f, 0.1f, 0.0f, 0.0f)}});
        sparks.intensity = 8.0f;
        sparks.stretch = 0.03f;
        sparks.softness = 0.0f;
        addEmitter(sparks);

        // On the fox's paw node, at the blade's tip: the node's world matrix times this local one, each frame.
        rasm::ParticleEmitterDesc swordSparks = sparks;
        swordSparks.parent = fox;
        swordSparks.node = hand;
        swordSparks.transform = rasm::Transform{glm::dvec3(swordLocal.toMatrix() * glm::dvec4(0.0, SWORD_LENGTH, 0.0, 1.0)), swordLocal.rotation, glm::vec3(1.0f)};
        swordSparks.capacity = 1024;
        swordSparks.seed = 4;
        swordSparks.rate = 300.0f;
        swordSparks.burstCount = 0;
        swordSparks.shape = rasm::ParticleShape::POINT;
        swordSparks.speed = glm::vec2(0.2f, 0.8f);
        swordSparks.lifetime = glm::vec2(0.4f, 0.8f);
        swordSparks.size = glm::vec2(0.012f, 0.02f);
        swordSparks.gravity = glm::vec3(0.0f, -3.0f, 0.0f);
        swordSparks.inheritVelocity = 0.15f;
        swordSparks.noiseStrength = 0.0f;
        swordSparks.collision = rasm::ParticleCollision::DIE;
        setColors(swordSparks, {{0.0f, glm::vec4(0.7f, 0.85f, 1.0f, 1.0f)}, {1.0f, glm::vec4(0.2f, 0.4f, 1.0f, 0.0f)}});
        swordSparks.intensity = 6.0f;
        swordSparks.stretch = 0.04f;
        addEmitter(swordSparks);

        rasm::ParticleEmitterDesc mist;
        mist.transform = rasm::Transform{origin + glm::dvec3(3.0, 0.3, 1.0), identity, glm::vec3(1.0f)};
        mist.capacity = 768;
        mist.seed = 5;
        mist.rate = 90.0f;
        mist.shape = rasm::ParticleShape::BOX;
        mist.shapeSize = glm::vec3(1.4f, 0.2f, 1.2f);
        mist.speed = glm::vec2(0.02f, 0.1f);
        mist.lifetime = glm::vec2(5.0f, 7.0f);
        mist.size = glm::vec2(0.8f, 1.3f);
        mist.spin = glm::vec2(-0.2f, 0.2f);
        mist.noiseStrength = 0.15f;
        mist.noiseScale = 0.7f;
        mist.blend = rasm::ParticleBlend::WEIGHTED;
        mist.texture = puff;
        mist.flipbookColumns = ATLAS_SIDE;
        mist.flipbookRows = ATLAS_SIDE;
        setColors(mist, {{0.0f, glm::vec4(0.55f, 0.35f, 0.9f, 0.0f)}, {0.3f, glm::vec4(0.6f, 0.4f, 1.0f, 0.35f)}, {1.0f, glm::vec4(0.4f, 0.3f, 0.9f, 0.0f)}});
        mist.intensity = 1.2f;
        mist.softness = 0.4f;
        addEmitter(mist);

        rasm::ParticleEmitterDesc motes;
        motes.transform = rasm::Transform{origin + glm::dvec3(0.2, 1.6, -2.6), glm::angleAxis(1.2f, glm::vec3(1.0f, 0.0f, 0.0f)), glm::vec3(1.0f)};
        motes.capacity = 512;
        motes.seed = 6;
        motes.rate = 160.0f;
        motes.shape = rasm::ParticleShape::MESH;
        motes.meshPositions = torusPositions.data();
        motes.meshVertexCount = static_cast<uint32_t>(torusPositions.size());
        motes.meshIndices = torusTriangles.data();
        motes.meshIndexCount = static_cast<uint32_t>(torusTriangles.size());
        motes.speed = glm::vec2(0.05f, 0.25f);
        motes.lifetime = glm::vec2(1.0f, 2.0f);
        motes.size = glm::vec2(0.04f, 0.07f);
        motes.noiseStrength = 0.3f;
        setColors(motes, {{0.0f, glm::vec4(0.4f, 0.8f, 1.0f, 0.0f)}, {0.2f, glm::vec4(0.5f, 0.9f, 1.0f, 1.0f)}, {1.0f, glm::vec4(0.2f, 0.5f, 1.0f, 0.0f)}});
        motes.intensity = 3.0f;
        addEmitter(motes);

        if (stress > 0)
        {
            rasm::ParticleEmitterDesc many;
            many.transform = rasm::Transform{origin + glm::dvec3(0.0, 2.0, -1.0), identity, glm::vec3(1.0f)};
            many.capacity = stress;
            many.seed = 7;
            many.rate = static_cast<float>(stress) / 3.0f;
            many.shape = rasm::ParticleShape::SPHERE;
            many.shapeSize = glm::vec3(1.5f);
            many.speed = glm::vec2(0.1f, 0.5f);
            many.lifetime = glm::vec2(2.5f, 3.0f);
            many.size = glm::vec2(0.03f, 0.05f);
            many.noiseStrength = 0.5f;
            many.blend = stressBlend;
            setColors(many, {{0.0f, glm::vec4(1.0f, 1.0f, 1.0f, 0.0f)}, {0.2f, glm::vec4(1.0f, 0.9f, 0.7f, 0.6f)}, {1.0f, glm::vec4(1.0f, 0.5f, 0.3f, 0.0f)}});
            many.intensity = 1.5f;
            addEmitter(many);
        }
    }

    const glm::dvec3 eye = origin + glm::dvec3(0.4, 2.6, 6.8);
    const glm::dvec3 target = origin + glm::dvec3(0.3, 0.7, -0.4);
    const rasm::CameraHandle camera = engine.createCamera(
        rasm::CameraProjection{.type = rasm::CameraProjection::Type::PERSPECTIVE,
                               .perspective{.fovY = 45.0f, .aspect = static_cast<float>(config.windowWidth) / static_cast<float>(config.windowHeight), .nearZ = 0.1f}},
        rasm::Transform{eye, glm::quatLookAt(glm::normalize(glm::vec3(target - eye)), glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(1.0f)});
    engine.setCameraController(camera, rasm::CameraController{.type = rasm::CameraController::Type::TRACK_BALL,
                                                              .trackBall = {.radius = static_cast<float>(glm::length(target - eye)), .center = glm::vec3(target - origin), .orbitSensitivity = 1.0f},
                                                              .easingSpeed = 6.0f});
    if (far || closeup)
        engine.setCameraController(camera, rasm::CameraController{.type = rasm::CameraController::Type::NONE});
    engine.addCameraToScene(scene, camera);
    const rasm::LightHandle sun = engine.createLight(rasm::LightType::DIRECTIONAL, glm::vec3(1.0f, 0.85f, 0.7f), glm::vec3(0.0f), glm::normalize(SUN_DIRECTION), 0.35f, 0.0f);
    const rasm::LightHandle fireLight = engine.createLight(rasm::LightType::POINT, glm::vec3(1.0f, 0.55f, 0.2f), fire + glm::dvec3(0.0, 0.5, 0.0), glm::vec3(0.0f, -1.0f, 0.0f), 6.0f, 6.0f);
    engine.addLightToScene(scene, sun);
    engine.addLightToScene(scene, fireLight);
    engine.setSceneEnvironment(scene, rasm::SceneEnvironment{.environment = engine.loadEnvironment("environments/venice_sunset_2k.hdr"), .intensity = 0.12f});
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
    rasm::RenderTargetHandle resolved = sceneTarget;
    if (taa)
        resolved = engine.addTaaPass(graph, sceneTarget, camera);
    else if (samples > 1)
        resolved = engine.addMsaaResolvePass(graph, sceneTarget, camera);
    if (!resolved.isValid() || !engine.addToneMapPass(graph, resolved, camera))
        return 1;
    engine.addUiPass(graph);

    // Particles alive at once in steady state: rate times mean lifetime, at most the ring, per emitter.
    double steady = 0.0;
    for (const rasm::ParticleEmitterDesc &desc : descs)
        steady += std::min(static_cast<double>(desc.rate) * 0.5 * (desc.lifetime.x + desc.lifetime.y), static_cast<double>(desc.capacity));
#if defined(RASM_IMGUI)
    engine.setUiCallback(
        [&]()
        {
            const float scale = ImGui::GetStyle().FontScaleDpi;
            ImGui::SetNextWindowPos(ImVec2(10.0f * scale, static_cast<float>(engine.getMainWindow().height) - 10.0f * scale), ImGuiCond_Always, ImVec2(0.0f, 1.0f));
            ImGui::Begin("Particles", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
            ImGui::Text("%zu emitters, about %.0f particles alive", emitters.size(), steady);
            ImGui::End();
        });
#endif

    // Emitters go into a scene file by their desc (the atlas made in code has no file, so it is left out) and come back.
    if (sceneCheck)
    {
        const char *path = "generated/38_particles/check.rscene";
        rasm::LoadedScene loaded;
        if (!rasm::saveScene(engine, scene, path, rasm::SceneSaveOptions{.skipUnsaved = true}) || !rasm::loadScene(engine, path, loaded) || loaded.emitters.size() != emitters.size())
        {
            std::printf("scene check: %zu emitters saved, %zu loaded\n", emitters.size(), loaded.emitters.size());
            return 1;
        }
        rasm::ParticleEmitterDesc back;
        const bool same = engine.getParticleEmitter(loaded.emitters.back(), back) && back.capacity == descs.back().capacity && back.shape == descs.back().shape &&
                          back.meshIndexCount == descs.back().meshIndexCount;
        std::printf("scene check: %zu emitters saved and loaded, the last %s\n", loaded.emitters.size(), same ? "the same" : "different");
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
        if (closeup)
        {
            const rasm::Transform runner = getRunnerTransform(origin, seconds);
            const glm::dvec3 aim = runner.position + glm::dvec3(0.0, 0.45, 0.0);
            const glm::dvec3 from = aim + glm::dvec3(runner.rotation * glm::vec3(-1.4f, 0.4f, 1.6f));
            engine.setCameraTransform(camera, rasm::Transform{from, glm::quatLookAt(glm::normalize(glm::vec3(aim - from)), glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(1.0f)});
        }
        graph.execute(camera);
        addBenchFrame(bench, engine.getFrameStats());
    }
    printBench(bench, config, engine.getRenderContext().hasMeshShaders());
    if (bench.on)
        std::printf("particles: %zu emitters, about %.0f alive\n", emitters.size(), steady);
    return exampleExit(args);
}
