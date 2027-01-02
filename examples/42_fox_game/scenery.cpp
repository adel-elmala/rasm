#include "scenery.h"

#include "glm/gtc/constants.hpp"
#include "glm/gtc/quaternion.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace
{
    constexpr uint32_t TEXTURE_SIZE = 1024;
    constexpr float TEXTURE_METERS = 4.0f; // one repeat on a wall
    constexpr float GROUND_SIZE = 320.0f;
    constexpr uint32_t GROUND_CELLS = 160;
    constexpr float GRASS_PATCH = 4.6f;
    constexpr int GRASS_COLUMNS = 10;     // patches from the west wall to the east one
    constexpr int GRASS_ROWS = 14;        // and from behind the gate to the south wall
    constexpr uint32_t GRASS_TUFTS = 700; // in a patch
    constexpr float FLAME_HEIGHT = 0.42f; // above a lantern's foot
    const glm::vec3 FLAME_COLOR = glm::vec3(1.0f, 0.46f, 0.12f);

    struct MeshData
    {
        std::vector<rasm::Vertex> vertices;
        std::vector<uint32_t> indices;
        std::vector<uint32_t> colors;
    };
}

namespace
{
    float hash(int x, int y)
    {
        uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return static_cast<float>((h ^ (h >> 16)) & 0xFFFFFFu) / static_cast<float>(0xFFFFFF);
    }

    // Smooth noise, 0 to 1. It repeats every period cells where a texture needs that; 0 does not repeat.
    float noise(const glm::vec2 &p, int period = 0)
    {
        const glm::vec2 cell = glm::floor(p);
        const glm::vec2 f = p - cell;
        const glm::vec2 u = f * f * (3.0f - 2.0f * f);
        const auto at = [&](int dx, int dy)
        {
            const int x = static_cast<int>(cell.x) + dx;
            const int y = static_cast<int>(cell.y) + dy;
            return period > 0 ? hash(x % period, y % period) : hash(x, y);
        };
        return glm::mix(glm::mix(at(0, 0), at(1, 0), u.x), glm::mix(at(0, 1), at(1, 1), u.x), u.y);
    }

    uint32_t packColor(const glm::vec3 &color)
    {
        const glm::uvec3 bytes = glm::uvec3(glm::clamp(color, 0.0f, 1.0f) * 255.0f + 0.5f);
        return bytes.r | (bytes.g << 8) | (bytes.b << 16) | 0xFF000000u;
    }

    rasm::TextureHandle createFilledTexture(rasm::Engine &engine, const char *name, rasm::Format format, const std::vector<uint32_t> &pixels)
    {
        const rasm::TextureHandle texture = engine.createTexture({.name = name, .width = TEXTURE_SIZE, .height = TEXTURE_SIZE, .format = format});
        if (texture.isValid())
            engine.getRenderContext().fillTexture(texture, pixels.data());
        return texture;
    }

    // An image of a surface from its color and its height at each pixel: the slopes of the heights are the normal map.
    rasm::MaterialHandle createSurface(rasm::Engine &engine, const char *name, const std::vector<uint32_t> &colors, const std::vector<float> &heights, float depth, float roughness)
    {
        std::vector<uint32_t> normals(colors.size());
        for (uint32_t y = 0; y < TEXTURE_SIZE; ++y)
        {
            for (uint32_t x = 0; x < TEXTURE_SIZE; ++x)
            {
                const auto at = [&](uint32_t px, uint32_t py)
                { return heights[(py % TEXTURE_SIZE) * TEXTURE_SIZE + px % TEXTURE_SIZE]; };
                const float dx = at(x + TEXTURE_SIZE - 1, y) - at(x + 1, y);
                // Up in the image, as glTF's normal maps have it.
                const float dy = at(x, y + 1) - at(x, y + TEXTURE_SIZE - 1);
                normals[y * TEXTURE_SIZE + x] = packColor(glm::normalize(glm::vec3(dx * depth, dy * depth, 1.0f)) * 0.5f + 0.5f);
            }
        }
        const rasm::TextureHandle color = createFilledTexture(engine, name, rasm::Format::R8G8B8A8_SRGB, colors);
        const rasm::TextureHandle normal = createFilledTexture(engine, name, rasm::Format::R8G8B8A8_UNORM, normals);
        const rasm::MaterialHandle material = engine.createMaterial(rasm::MaterialType::PBR, {color, {}, {}, normal});
        rasm::Material values = engine.getMaterial(material);
        values.params[static_cast<uint32_t>(rasm::PbrParam::ROUGHNESS)] = roughness;
        values.params[static_cast<uint32_t>(rasm::PbrParam::METALLIC)] = 0.0f;
        engine.updateMaterial(material, values);
        return material;
    }

    // Four octaves of noise that repeat with the texture, 0 to 1.
    float getGrain(const glm::vec2 &uv, int cells)
    {
        float sum = 0.0f;
        float size = 0.5f;
        for (int octave = 0; octave < 4; ++octave, cells *= 2, size *= 0.5f)
            sum += size * noise(uv * static_cast<float>(cells), cells);
        return sum / 0.9375f;
    }

    // Rows of cut stone of different lengths, each stone with its own shade, worn edges, and a little moss.
    rasm::MaterialHandle createStone(rasm::Engine &engine)
    {
        constexpr int ROWS = 9;
        constexpr int STONES = 5;
        std::vector<uint32_t> colors(static_cast<size_t>(TEXTURE_SIZE) * TEXTURE_SIZE);
        std::vector<float> heights(colors.size());
        for (uint32_t y = 0; y < TEXTURE_SIZE; ++y)
        {
            for (uint32_t x = 0; x < TEXTURE_SIZE; ++x)
            {
                const glm::vec2 uv = (glm::vec2(x, y) + 0.5f) / static_cast<float>(TEXTURE_SIZE);
                const float fine = getGrain(uv, 48);
                const float coarse = getGrain(uv, 6);
                // The joints are not quite straight, and no two rows have them at the same places.
                const glm::vec2 bent = uv + (glm::vec2(getGrain(uv, 16), getGrain(uv + 0.37f, 16)) - 0.5f) * 0.008f;
                const int row = static_cast<int>(std::floor(bent.y * ROWS)) % ROWS;
                const float along = (bent.x + hash(row, 91)) * STONES;
                const int stone = static_cast<int>(along) % STONES;
                const float start = 0.3f * hash(stone, row + 50);
                const float end = 1.0f + 0.3f * hash((stone + 1) % STONES, row + 50);
                const float in = along - std::floor(along);
                const bool previous = in < start;
                const float up = bent.y * ROWS - std::floor(bent.y * ROWS);
                // Meters to the nearest joint.
                const float side = previous ? start - in : std::min(in - start, end - in);
                const float toJoint = std::min(side * TEXTURE_METERS / STONES, std::min(up, 1.0f - up) * TEXTURE_METERS / ROWS);
                const float face = glm::smoothstep(0.0f, 0.022f + 0.02f * coarse, toJoint);
                const int own = previous ? (stone + STONES - 1) % STONES : stone;
                const float shade = 0.78f + 0.30f * hash(own, row + 17);
                const glm::vec3 tint = glm::mix(glm::vec3(0.60f, 0.56f, 0.49f), glm::vec3(0.56f, 0.56f, 0.54f), hash(own + 9, row + 3));
                glm::vec3 color = tint * (shade * (0.72f + 0.42f * fine));
                const float moss = glm::smoothstep(0.58f, 0.72f, coarse + 0.12f * (1.0f - face)) * glm::smoothstep(0.35f, 0.65f, fine);
                color = glm::mix(color, glm::vec3(0.33f, 0.35f, 0.21f), 0.6f * moss);
                color *= glm::mix(0.72f, 1.0f, face);
                const size_t i = static_cast<size_t>(y) * TEXTURE_SIZE + x;
                colors[i] = packColor(color);
                heights[i] = 0.7f * face + 0.9f * fine;
            }
        }
        return createSurface(engine, "Stone", colors, heights, 2.0f, 0.9f);
    }

    rasm::MaterialHandle createEarth(rasm::Engine &engine)
    {
        std::vector<uint32_t> colors(static_cast<size_t>(TEXTURE_SIZE) * TEXTURE_SIZE);
        std::vector<float> heights(colors.size());
        for (uint32_t y = 0; y < TEXTURE_SIZE; ++y)
        {
            for (uint32_t x = 0; x < TEXTURE_SIZE; ++x)
            {
                const glm::vec2 uv = (glm::vec2(x, y) + 0.5f) / static_cast<float>(TEXTURE_SIZE);
                const float height = getGrain(uv, 32);
                const size_t i = static_cast<size_t>(y) * TEXTURE_SIZE + x;
                colors[i] = packColor(glm::vec3(0.62f + 0.38f * height));
                heights[i] = height;
            }
        }
        return createSurface(engine, "Earth", colors, heights, 3.0f, 0.95f);
    }

    rasm::MaterialHandle createColorMaterial(rasm::Engine &engine, const glm::vec3 &color, float roughness, float metallic)
    {
        const rasm::MaterialHandle material = engine.createMaterial(rasm::MaterialType::PBR);
        rasm::Material values = engine.getMaterial(material);
        for (uint32_t i = 0; i < 3; ++i)
            values.params[static_cast<uint32_t>(rasm::PbrParam::ALBEDO) + i] = color[i];
        values.params[static_cast<uint32_t>(rasm::PbrParam::ROUGHNESS)] = roughness;
        values.params[static_cast<uint32_t>(rasm::PbrParam::METALLIC)] = metallic;
        engine.updateMaterial(material, values);
        return material;
    }

    // uv follows the place in the world, so the stones of neighbouring boxes are all the same size.
    void addBox(MeshData &mesh, const Box &box)
    {
        for (int axis = 0; axis < 3; ++axis)
        {
            for (float side : {0.0f, 1.0f})
            {
                glm::vec3 normal(0.0f);
                normal[axis] = side * 2.0f - 1.0f;
                const glm::vec3 up = axis == 1 ? glm::vec3(0.0f, 0.0f, -1.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
                const glm::vec3 right = glm::cross(up, normal);
                const glm::vec3 center = (box.min + box.max) * 0.5f;
                const glm::vec3 half = (box.max - box.min) * 0.5f;
                const auto first = static_cast<uint32_t>(mesh.vertices.size());
                for (const glm::vec2 &corner : {glm::vec2(-1.0f, -1.0f), glm::vec2(1.0f, -1.0f), glm::vec2(1.0f, 1.0f), glm::vec2(-1.0f, 1.0f)})
                {
                    const glm::vec3 position = center + (normal + right * corner.x + up * corner.y) * half;
                    const glm::vec2 uv = glm::vec2(glm::dot(position, right), -glm::dot(position, up)) / TEXTURE_METERS;
                    mesh.vertices.push_back({.pos = position, .normal = normal, .uv = {uv, uv, uv}, .tangent = glm::vec4(right, 1.0f)});
                }
                for (uint32_t index : {0u, 1u, 2u, 0u, 2u, 3u})
                    mesh.indices.push_back(first + index);
            }
        }
    }

    void setGlow(rasm::Engine &engine, rasm::MaterialHandle material, float strength)
    {
        rasm::Material values = engine.getMaterial(material);
        for (uint32_t i = 0; i < 3; ++i)
            values.params[static_cast<uint32_t>(rasm::PbrParam::EMISSIVE_FACTOR) + i] = FLAME_COLOR[i];
        values.params[static_cast<uint32_t>(rasm::PbrParam::EMISSIVE_STRENGTH)] = strength;
        engine.updateMaterial(material, values);
    }

    rasm::EntityHandle addEntity(rasm::Engine &engine, rasm::SceneHandle scene, const char *name, rasm::MeshHandle mesh, rasm::MaterialHandle material, const rasm::Transform &transform = {})
    {
        const rasm::EntityHandle entity = engine.createEntity(name, mesh, material, transform);
        engine.addEntityToScene(scene, entity);
        return entity;
    }

    // Flat where the fox runs, and hills all around.
    float getGroundHeight(const glm::vec2 &p)
    {
        const float away = glm::length(p + glm::vec2(0.0f, 6.0f));
        // The hills open to the north, where the sun comes up.
        const float gap = glm::smoothstep(0.75f, 0.97f, -p.y / std::max(away, 1.0f));
        const float hills = glm::smoothstep(44.0f, 130.0f, away) * glm::mix(1.0f, 0.12f, gap);
        return hills * (10.0f + 26.0f * noise(p / 38.0f + 3.7f) + 7.0f * noise(p / 13.0f));
    }

    // Worn earth between the columns and at the doors, grass elsewhere: 0 to 1.
    float getGrass(const glm::vec2 &p)
    {
        const float path = std::abs(p.x + 0.8f * std::sin(p.y * 0.35f));
        return glm::smoothstep(0.9f, 2.6f, path + 1.2f * (noise(p / 1.7f) - 0.5f)) * glm::smoothstep(0.15f, 0.5f, noise(p / 3.1f + 9.0f) + 0.15f);
    }

    rasm::MeshHandle createGround(rasm::Engine &engine)
    {
        MeshData mesh;
        // Cells of a part of a meter in the middle, and of several meters where the hills are.
        const auto place = [](uint32_t i)
        {
            const float t = static_cast<float>(i) / GROUND_CELLS * 2.0f - 1.0f;
            return GROUND_SIZE * (0.25f * t + 0.75f * t * t * t) * 0.5f;
        };
        for (uint32_t z = 0; z <= GROUND_CELLS; ++z)
        {
            for (uint32_t x = 0; x <= GROUND_CELLS; ++x)
            {
                const glm::vec2 p(place(x), place(z));
                const glm::vec3 normal = glm::normalize(glm::vec3(getGroundHeight(p - glm::vec2(1.0f, 0.0f)) - getGroundHeight(p + glm::vec2(1.0f, 0.0f)), 2.0f,
                                                                  getGroundHeight(p - glm::vec2(0.0f, 1.0f)) - getGroundHeight(p + glm::vec2(0.0f, 1.0f))));
                const glm::vec2 uv = p / TEXTURE_METERS;
                mesh.vertices.push_back({.pos = glm::vec3(p.x, getGroundHeight(p), p.y), .normal = normal, .uv = {uv, uv, uv}, .tangent = glm::vec4(0.0f)});
                mesh.colors.push_back(packColor(glm::mix(glm::vec3(0.47f, 0.40f, 0.31f), glm::vec3(0.33f, 0.39f, 0.20f), getGrass(p))));
            }
        }
        for (uint32_t z = 0; z < GROUND_CELLS; ++z)
        {
            for (uint32_t x = 0; x < GROUND_CELLS; ++x)
            {
                const uint32_t a = z * (GROUND_CELLS + 1) + x;
                for (uint32_t index : {a, a + GROUND_CELLS + 1, a + 1, a + 1, a + GROUND_CELLS + 1, a + GROUND_CELLS + 2})
                    mesh.indices.push_back(index);
            }
        }
        return engine.createMesh(std::move(mesh.vertices), std::move(mesh.indices), std::move(mesh.colors));
    }

    bool isFree(const Level &level, const glm::vec2 &p)
    {
        // The signs under the lanterns are kept clean.
        if (std::any_of(level.lanterns, level.lanterns + LANTERN_COUNT, [&](const glm::vec3 &lantern)
                        { return glm::distance(p, glm::vec2(lantern.x, lantern.z)) < SIGN_RADIUS; }))
            return false;
        return std::none_of(level.boxes.begin(), level.boxes.end(), [&](const Box &box)
                            { return p.x > box.min.x - 0.05f && p.x < box.max.x + 0.05f && p.y > box.min.z - 0.05f && p.y < box.max.z + 0.05f; });
    }

    // A tuft is five blades, each one triangle seen from both sides. Their normals point up, so that the grass takes the
    // light as the ground does and does not glitter.
    void addTuft(MeshData &mesh, const glm::vec2 &p, int seed)
    {
        for (int blade = 0; blade < 5; ++blade)
        {
            const float turn = glm::two_pi<float>() * hash(seed, blade);
            const float height = (0.14f + 0.24f * hash(seed, blade + 7)) * (0.5f + 0.5f * getGrass(p));
            const glm::vec3 across = glm::vec3(std::cos(turn), 0.0f, std::sin(turn)) * 0.014f;
            const glm::vec3 foot = glm::vec3(p.x, 0.0f, p.y) + glm::vec3(hash(seed, blade + 13) - 0.5f, 0.0f, hash(seed, blade + 19) - 0.5f) * 0.16f;
            const glm::vec3 tip = foot + glm::vec3(-std::sin(turn), 0.0f, std::cos(turn)) * (0.5f * height) + glm::vec3(0.0f, height, 0.0f);
            const glm::vec3 color = glm::mix(glm::vec3(0.38f, 0.48f, 0.20f), glm::vec3(0.62f, 0.62f, 0.33f), hash(seed, blade + 31));
            const auto first = static_cast<uint32_t>(mesh.vertices.size());
            for (const auto &[position, shade] : {std::pair(foot - across, 0.55f), std::pair(foot + across, 0.55f), std::pair(tip, 1.0f)})
            {
                mesh.vertices.push_back({.pos = position, .normal = glm::vec3(0.0f, 1.0f, 0.0f), .uv = {}, .tangent = glm::vec4(0.0f)});
                mesh.colors.push_back(packColor(color * shade));
            }
            for (uint32_t index : {0u, 1u, 2u, 0u, 2u, 1u})
                mesh.indices.push_back(first + index);
        }
    }

    void addGrass(rasm::Engine &engine, rasm::SceneHandle scene, const Level &level)
    {
        const rasm::MaterialHandle material = createColorMaterial(engine, glm::vec3(1.0f), 0.9f, 0.0f);
        for (int i = 0; i < GRASS_COLUMNS * GRASS_ROWS; ++i)
        {
            const glm::vec2 corner = glm::vec2(i % GRASS_COLUMNS, i / GRASS_COLUMNS) * GRASS_PATCH + glm::vec2(-23.0f, -41.4f);
            MeshData mesh;
            for (int tuft = 0; tuft < static_cast<int>(GRASS_TUFTS); ++tuft)
            {
                const int seed = i * 1000 + tuft;
                const glm::vec2 p = corner + glm::vec2(hash(seed, 41), hash(seed, 43)) * GRASS_PATCH;
                const bool walled = p.y > -24.0f || (std::abs(p.x) < 10.0f && p.y > -41.0f);
                if (walled && hash(seed, 47) < getGrass(p) && isFree(level, p))
                    addTuft(mesh, p, seed);
            }
            // No LODs: a simplified blade is no blade.
            if (!mesh.indices.empty())
            {
                const rasm::EntityHandle grass = addEntity(engine, scene, "grass", engine.createMesh(rasm::buildMesh(std::move(mesh.vertices), std::move(mesh.indices), std::move(mesh.colors), {.lods = false})), material);
                // The fox's prints are on the earth, not on the blades.
                engine.setReceivesDecals(grass, rasm::DecalReceive::OFF);
            }
        }
    }

    rasm::MeshHandle createMesh(rasm::Engine &engine, MeshData &&mesh)
    {
        return engine.createMesh(std::move(mesh.vertices), std::move(mesh.indices));
    }

    // Four bars, a foot and a hat, around a flame.
    MeshData makeLantern()
    {
        MeshData mesh;
        addBox(mesh, {glm::vec3(-0.20f, 0.0f, -0.20f), glm::vec3(0.20f, 0.05f, 0.20f)});
        addBox(mesh, {glm::vec3(-0.22f, 0.68f, -0.22f), glm::vec3(0.22f, 0.73f, 0.22f)});
        addBox(mesh, {glm::vec3(-0.12f, 0.73f, -0.12f), glm::vec3(0.12f, 0.82f, 0.12f)});
        for (float x : {-0.18f, 0.18f})
        {
            for (float z : {-0.18f, 0.18f})
                addBox(mesh, {glm::vec3(x - 0.017f, 0.05f, z - 0.017f), glm::vec3(x + 0.017f, 0.68f, z + 0.017f)});
        }
        return mesh;
    }

    // A drop: round below, pointed above.
    MeshData makeFlame()
    {
        constexpr uint32_t RINGS = 12;
        constexpr uint32_t SEGMENTS = 16;
        MeshData mesh;
        for (uint32_t ring = 0; ring <= RINGS; ++ring)
        {
            for (uint32_t segment = 0; segment <= SEGMENTS; ++segment)
            {
                const float t = static_cast<float>(ring) / RINGS;
                const float turn = glm::two_pi<float>() * static_cast<float>(segment) / SEGMENTS;
                const float radius = 0.085f * std::sin(glm::pi<float>() * std::sqrt(t)) * (1.2f - 0.6f * t);
                const glm::vec3 around(std::cos(turn), 0.0f, -std::sin(turn));
                mesh.vertices.push_back({.pos = around * radius + glm::vec3(0.0f, 0.34f * t - 0.12f, 0.0f), .normal = around, .uv = {}, .tangent = glm::vec4(0.0f)});
            }
        }
        for (uint32_t ring = 0; ring < RINGS; ++ring)
        {
            for (uint32_t segment = 0; segment < SEGMENTS; ++segment)
            {
                const uint32_t a = ring * (SEGMENTS + 1) + segment;
                for (uint32_t index : {a, a + 1, a + SEGMENTS + 1, a + 1, a + SEGMENTS + 2, a + SEGMENTS + 1})
                    mesh.indices.push_back(index);
            }
        }
        return mesh;
    }
}

Scenery createScenery(rasm::Engine &engine, rasm::SceneHandle scene, const Level &level)
{
    Scenery scenery;
    const rasm::MaterialHandle stone = createStone(engine);
    const rasm::MaterialHandle iron = createColorMaterial(engine, glm::vec3(0.10f, 0.095f, 0.09f), 0.45f, 1.0f);
    addEntity(engine, scene, "ground", createGround(engine), createEarth(engine));
    addGrass(engine, scene, level);
    for (uint32_t i = 0; i < level.boxes.size(); ++i)
    {
        const Box &box = level.boxes[i];
        MeshData mesh;
        addBox(mesh, box);
        const rasm::EntityHandle entity = addEntity(engine, scene, i == level.gate ? "gate" : "stone", createMesh(engine, std::move(mesh)), i == level.gate ? iron : stone);
        if (i == level.gate)
            scenery.gate = entity;
    }

    const rasm::MeshHandle lantern = createMesh(engine, makeLantern());
    const rasm::MeshHandle flame = createMesh(engine, makeFlame());
    MeshData markData;
    addBox(markData, {glm::vec3(-0.16f, -0.16f, -0.04f), glm::vec3(0.16f, 0.16f, 0.04f)});
    const rasm::MeshHandle mark = createMesh(engine, std::move(markData));
    for (uint32_t i = 0; i < LANTERN_COUNT; ++i)
    {
        const glm::vec3 foot = level.lanterns[i];
        scenery.flameMaterials[i] = createColorMaterial(engine, glm::vec3(0.05f), 0.6f, 0.0f);
        addEntity(engine, scene, "lantern", lantern, iron, {.position = foot});
        scenery.flames[i] = addEntity(engine, scene, "flame", flame, scenery.flameMaterials[i], {.position = foot + glm::vec3(0.0f, FLAME_HEIGHT, 0.0f)});
        scenery.markMaterials[i] = createColorMaterial(engine, glm::vec3(0.05f), 0.6f, 0.0f);
        addEntity(engine, scene, "mark", mark, scenery.markMaterials[i], {.position = glm::dvec3(static_cast<double>(i) * 0.9 - 1.8, 4.05, -23.3), .rotation = glm::angleAxis(glm::quarter_pi<float>(), glm::vec3(0.0f, 0.0f, 1.0f))});
        scenery.flameLights[i] = engine.createLight(rasm::LightType::POINT, FLAME_COLOR, glm::dvec3(foot) + glm::dvec3(0.0, FLAME_HEIGHT + 0.06, 0.0), glm::vec3(0.0f, -1.0f, 0.0f), 0.0f, 12.0f);
        engine.addLightToScene(scene, scenery.flameLights[i]);
    }
    return scenery;
}

void updateFlame(rasm::Engine &engine, const Scenery &scenery, const Level &level, uint32_t lantern, float flame, double time)
{
    const auto t = static_cast<float>(time) + 10.0f * static_cast<float>(lantern);
    const float flicker = 0.9f + 0.06f * std::sin(t * 11.0f) + 0.04f * std::sin(t * 17.3f + 1.0f);
    // An ember shows an unlit lantern in the dark.
    const float light = std::max(flame, 0.03f) * flicker;

    setGlow(engine, scenery.flameMaterials[lantern], 14.0f * light);
    setGlow(engine, scenery.markMaterials[lantern], 3.0f * flame);

    rasm::Light lamp = engine.getLight(scenery.flameLights[lantern]);
    lamp.intensity = 7.0f * light;
    engine.updateLight(scenery.flameLights[lantern], lamp);

    const glm::vec3 size = glm::vec3(1.0f, 0.85f + 0.3f * flicker, 1.0f) * std::max(flame, 0.3f);
    engine.updateTransform(scenery.flames[lantern], {.position = level.lanterns[lantern] + glm::vec3(0.0f, FLAME_HEIGHT, 0.0f), .scale = size});
}
