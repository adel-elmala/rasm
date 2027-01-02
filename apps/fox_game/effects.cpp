#include "effects.h"

#include "glm/gtc/constants.hpp"
#include "glm/gtc/quaternion.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <vector>

namespace
{
    constexpr uint32_t MASK_SIZE = 256;
    constexpr float PRINT_OPACITY = 0.75f;
    constexpr uint32_t FADING_PRINTS = 32;
    const glm::vec3 CALM_EYES = glm::vec3(0.45f, 0.75f, 1.0f);
    const glm::vec3 ANGRY_EYES = glm::vec3(1.0f, 0.10f, 0.06f);
    const char *const PAW_NODES[] = {"b_RightHand_08", "b_LeftHand_011", "b_LeftFoot02_018", "b_RightFoot02_022"};
    // When each paw is down, in seconds of the clip: the lowest place of its node.
    constexpr float WALK_CONTACTS[] = {0.60f, 0.285f, 0.65f, 0.295f};
    constexpr float RUN_CONTACTS[] = {0.56f, 0.71f, 0.06f, 0.21f};
}

namespace
{
    // White, with a shape in alpha. p goes from -1 to 1, y up in the image.
    rasm::TextureHandle createMask(rasm::Engine &engine, const char *name, float (*getAlpha)(const glm::vec2 &p))
    {
        std::vector<uint32_t> pixels(static_cast<size_t>(MASK_SIZE) * MASK_SIZE);
        for (uint32_t y = 0; y < MASK_SIZE; ++y)
        {
            for (uint32_t x = 0; x < MASK_SIZE; ++x)
            {
                const glm::vec2 p = (glm::vec2(x, y) + 0.5f) / static_cast<float>(MASK_SIZE) * 2.0f - 1.0f;
                const auto alpha = static_cast<uint32_t>(std::clamp(getAlpha(glm::vec2(p.x, -p.y)), 0.0f, 1.0f) * 255.0f + 0.5f);
                pixels[static_cast<size_t>(y) * MASK_SIZE + x] = 0x00FFFFFFu | (alpha << 24);
            }
        }
        const rasm::TextureHandle texture = engine.createTexture({.name = name, .width = MASK_SIZE, .height = MASK_SIZE, .format = rasm::Format::R8G8B8A8_SRGB});
        if (texture.isValid())
            engine.getRenderContext().fillTexture(texture, pixels.data());
        return texture;
    }

    // 1 inside an ellipse, 0 outside, with a soft edge.
    float getEllipse(const glm::vec2 &p, const glm::vec2 &center, const glm::vec2 &radius)
    {
        return 1.0f - glm::smoothstep(0.8f, 1.1f, glm::length((p - center) / radius));
    }

    // A pad and four toes.
    float getPaw(const glm::vec2 &p)
    {
        float paw = getEllipse(p, glm::vec2(0.0f, -0.35f), glm::vec2(0.42f, 0.34f));
        for (const glm::vec2 &toe : {glm::vec2(-0.58f, 0.10f), glm::vec2(-0.22f, 0.48f), glm::vec2(0.22f, 0.48f), glm::vec2(0.58f, 0.10f)})
            paw = std::max(paw, getEllipse(p, toe, glm::vec2(0.17f, 0.27f)));
        return paw;
    }

    // A sun: two rings and sixteen rays between them, worn in places.
    float getSun(const glm::vec2 &p)
    {
        const float radius = glm::length(p);
        const auto getRing = [&](float at, float width)
        { return 1.0f - glm::smoothstep(0.7f * width, width, std::abs(radius - at)); };
        const float turn = std::atan2(p.y, p.x) * 16.0f / glm::two_pi<float>();
        const float toRay = std::abs(turn - std::round(turn)) * 2.0f;
        const float ray = (1.0f - glm::smoothstep(0.35f, 0.5f, toRay + 0.9f * (radius - 0.55f))) * glm::smoothstep(0.55f, 0.57f, radius) * (1.0f - glm::smoothstep(0.83f, 0.85f, radius));
        const float worn = 0.85f + 0.15f * std::sin(p.x * 9.0f + 2.0f * std::sin(p.y * 7.0f)) * std::sin(p.y * 11.0f);
        return std::max({getRing(0.94f, 0.045f), getRing(0.48f, 0.035f), ray}) * worn;
    }

    // Two slanted diamonds that look along +Z. They have no back, so nobody sees them through the smoke from behind.
    rasm::MeshHandle createEyes(rasm::Engine &engine)
    {
        std::vector<rasm::Vertex> vertices;
        std::vector<uint32_t> indices;
        for (float side : {-1.0f, 1.0f})
        {
            const glm::vec3 center(side * 0.13f, 0.0f, 0.0f);
            const auto first = static_cast<uint32_t>(vertices.size());
            for (const glm::vec3 &corner : {glm::vec3(0.09f, 0.035f, -0.02f), glm::vec3(0.0f, 0.03f, 0.0f), glm::vec3(-0.08f, -0.035f, 0.0f), glm::vec3(0.0f, -0.03f, 0.0f), glm::vec3(0.0f, 0.0f, 0.04f)})
                vertices.push_back({.pos = center + corner * glm::vec3(side, 1.0f, 1.0f), .normal = glm::vec3(0.0f, 0.0f, 1.0f), .uv = {}, .tangent = glm::vec4(0.0f)});
            for (uint32_t i = 0; i < 4; ++i)
            {
                // The left eye is the right one mirrored, and so is the order of its corners.
                const uint32_t a = first + (side > 0.0f ? i : (i + 1) % 4);
                const uint32_t b = first + (side > 0.0f ? (i + 1) % 4 : i);
                for (uint32_t index : {a, b, first + 4})
                    indices.push_back(index);
            }
        }
        return engine.createMesh(std::move(vertices), std::move(indices));
    }

    void setEyes(rasm::Engine &engine, const ShadeLook &look, const Shade &shade, double time)
    {
        rasm::Material values = engine.getMaterial(look.eyeMaterial);
        const glm::vec3 color = shade.state == ShadeState::CHASE ? ANGRY_EYES : CALM_EYES;
        for (uint32_t i = 0; i < 3; ++i)
            values.params[static_cast<uint32_t>(rasm::PbrParam::EMISSIVE_FACTOR) + i] = color[i];
        values.params[static_cast<uint32_t>(rasm::PbrParam::EMISSIVE_STRENGTH)] = 6.0f * shade.strength;
        engine.updateMaterial(look.eyeMaterial, values);

        const glm::quat rotation = glm::angleAxis(shade.yaw, glm::vec3(0.0f, 1.0f, 0.0f));
        const float sway = 0.04f * std::sin(static_cast<float>(time) * 2.3f + shade.position.x);
        const glm::vec3 position = shade.position + glm::vec3(0.0f, 0.95f + sway, 0.0f) + rotation * glm::vec3(0.0f, 0.0f, 0.2f);
        engine.updateTransform(look.eyes, {.position = position, .rotation = rotation, .scale = glm::vec3(std::max(shade.strength, 0.001f))});
    }

    rasm::ParticleEmitterDesc getSmoke(const glm::vec3 &position, bool smoking)
    {
        return {.transform = {.position = position},
                .capacity = 512,
                .rate = smoking ? 320.0f : 0.0f,
                .shape = rasm::ParticleShape::BOX,
                .shapeSize = glm::vec3(0.18f, 0.5f, 0.18f),
                .speed = glm::vec2(0.0f, 0.15f),
                .lifetime = glm::vec2(0.35f, 0.75f),
                .size = glm::vec2(0.35f, 0.7f),
                .spin = glm::vec2(-1.0f, 1.0f),
                .inheritVelocity = 0.9f,
                .gravity = glm::vec3(0.0f, 0.5f, 0.0f),
                .drag = 0.3f,
                .noiseStrength = 1.4f,
                .noiseScale = 1.3f,
                .blend = rasm::ParticleBlend::SORTED,
                .colors = {{0.0f, glm::vec4(0.0008f, 0.001f, 0.002f, 0.0f)}, {0.15f, glm::vec4(0.0008f, 0.001f, 0.002f, 0.75f)}, {1.0f, glm::vec4(0.0008f, 0.001f, 0.002f, 0.0f)}},
                .colorCount = 3,
                .sizes = {{0.0f, 0.6f}, {1.0f, 1.3f}},
                .sizeCount = 2};
    }

    rasm::ParticleEmitterDesc getSparks(const glm::vec3 &lantern, float flame)
    {
        // Many while the flame grows, then one now and then.
        const float rate = flame == 0.0f ? 0.0f : (flame < 1.0f ? 110.0f : 5.0f);
        return {.transform = {.position = lantern + glm::vec3(0.0f, 0.5f, 0.0f)},
                .capacity = 256,
                .rate = rate,
                .shape = rasm::ParticleShape::SPHERE,
                .shapeSize = glm::vec3(0.08f),
                .speed = glm::vec2(0.3f, 1.1f),
                .lifetime = glm::vec2(0.5f, 1.7f),
                .size = glm::vec2(0.012f, 0.03f),
                .gravity = glm::vec3(0.0f, 1.1f, 0.0f),
                .drag = 0.8f,
                .noiseStrength = 3.0f,
                .noiseScale = 1.8f,
                .colors = {{0.0f, glm::vec4(1.0f, 0.62f, 0.2f, 1.0f)}, {0.6f, glm::vec4(1.0f, 0.3f, 0.06f, 0.8f)}, {1.0f, glm::vec4(0.6f, 0.08f, 0.02f, 0.0f)}},
                .colorCount = 3,
                .intensity = 9.0f,
                .stretch = 0.03f};
    }

    // Particles take no light, so the dust is told how bright the day is.
    rasm::ParticleEmitterDesc getDust(const glm::vec3 &position, float rate, float day)
    {
        return {.transform = {.position = position + glm::vec3(0.0f, 0.06f, 0.0f)},
                .capacity = 512,
                .rate = rate,
                .shape = rasm::ParticleShape::BOX,
                .shapeSize = glm::vec3(0.25f, 0.03f, 0.25f),
                .speed = glm::vec2(0.2f, 0.7f),
                .lifetime = glm::vec2(0.5f, 1.1f),
                .size = glm::vec2(0.15f, 0.35f),
                .spin = glm::vec2(-0.8f, 0.8f),
                .drag = 2.5f,
                .noiseStrength = 0.5f,
                .blend = rasm::ParticleBlend::SORTED,
                .colors = {{0.0f, glm::vec4(0.5f, 0.42f, 0.32f, 0.12f)}, {1.0f, glm::vec4(0.5f, 0.42f, 0.32f, 0.0f)}},
                .colorCount = 2,
                .sizes = {{0.0f, 0.5f}, {1.0f, 1.6f}},
                .sizeCount = 2,
                .intensity = glm::mix(0.002f, 0.16f, day)};
    }

    // Flat on the floor: what is up in the image points to where yaw looks.
    glm::quat getFloorRotation(float yaw)
    {
        return glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)) * glm::angleAxis(glm::pi<float>(), glm::vec3(0.0f, 1.0f, 0.0f)) * glm::angleAxis(-glm::half_pi<float>(), glm::vec3(1.0f, 0.0f, 0.0f));
    }

    rasm::DecalDesc getSign(const glm::vec3 &lantern, float flame, rasm::TextureHandle texture)
    {
        return {.position = lantern - glm::vec3(0.0f, 0.6f, 0.0f),
                .rotation = getFloorRotation(0.0f),
                .halfExtents = glm::vec3(SIGN_RADIUS, SIGN_RADIUS, 0.2f),
                .albedo = texture,
                .tint = glm::mix(glm::vec4(0.34f, 0.30f, 0.25f, 1.0f), glm::vec4(1.0f, 0.66f, 0.16f, 1.0f), flame),
                .opacity = 0.9f,
                .priority = 1};
    }

    void addPrint(rasm::Engine &engine, Effects &effects, const glm::vec3 &position, float yaw)
    {
        const auto getPrint = [&](uint32_t age) -> rasm::DecalHandle &
        { return effects.prints[(effects.printCount + PRINT_COUNT - age) % PRINT_COUNT]; };
        rasm::DecalHandle &print = getPrint(0);
        const rasm::DecalDesc desc = {.position = position,
                                      .rotation = getFloorRotation(yaw),
                                      .halfExtents = glm::vec3(0.075f, 0.085f, 0.12f),
                                      .albedo = effects.printTexture,
                                      .tint = glm::vec4(0.035f, 0.028f, 0.022f, 1.0f),
                                      .opacity = PRINT_OPACITY,
                                      .fadeStart = 18.0f,
                                      .fadeEnd = 24.0f};
        if (print.isValid())
            engine.updateDecal(print, desc);
        else
            print = engine.createDecal(effects.scene, desc);
        ++effects.printCount;
        // The next one takes the place of the oldest, which is gone by then.
        for (uint32_t i = 0; i < FADING_PRINTS; ++i)
        {
            rasm::DecalDesc old;
            const rasm::DecalHandle oldPrint = getPrint(PRINT_COUNT - i);
            if (!oldPrint.isValid() || !engine.getDecal(oldPrint, old))
                continue;
            old.opacity = PRINT_OPACITY * static_cast<float>(i) / FADING_PRINTS;
            engine.updateDecal(oldPrint, old);
        }
    }

    // A print for every paw that came down since the last frame.
    void updatePrints(rasm::Engine &engine, Effects &effects, const Fox &fox)
    {
        uint32_t count = 0;
        const rasm::AnimationEventHit *hits = engine.getAnimationEvents(count);
        for (uint32_t i = 0; i < count; ++i)
        {
            glm::dmat4 paw;
            // Both clips play all the time; the one that shows has the weight.
            if (hits[i].entity != effects.fox || hits[i].weight < 0.5f || fox.sinceGround > 0.0f || !engine.getAnimationNodeTransform(effects.fox, effects.paws[hits[i].id], paw))
                continue;
            addPrint(engine, effects, glm::vec3(static_cast<float>(paw[3].x), fox.position.y, static_cast<float>(paw[3].z)), fox.yaw);
        }
    }
}

Effects createEffects(rasm::Engine &engine, rasm::SceneHandle scene, const Level &level, rasm::MeshHandle foxMesh, rasm::EntityHandle fox, uint32_t walk, uint32_t run)
{
    Effects effects = {.scene = scene, .fox = fox};
    const rasm::MeshHandle eyes = createEyes(engine);
    for (uint32_t i = 0; i < SHADE_COUNT; ++i)
    {
        ShadeLook &look = effects.shades[i];
        look.smoke = engine.createParticleEmitter(scene, getSmoke(level.posts[i].ends[0], false));
        look.eyeMaterial = engine.createMaterial(rasm::MaterialType::PBR);
        look.eyes = engine.createEntity("eyes", eyes, look.eyeMaterial);
        engine.addEntityToScene(scene, look.eyes);
    }
    const rasm::TextureHandle sun = createMask(engine, "Sun", getSun);
    for (uint32_t i = 0; i < LANTERN_COUNT; ++i)
    {
        effects.lanterns[i].sparks = engine.createParticleEmitter(scene, getSparks(level.lanterns[i], 0.0f));
        effects.lanterns[i].sign = engine.createDecal(scene, getSign(level.lanterns[i], 0.0f, sun));
    }
    effects.dust = engine.createParticleEmitter(scene, getDust(level.start, 0.0f, 0.0f));

    effects.printTexture = createMask(engine, "Paw", getPaw);
    rasm::AnimationEvent walkEvents[4];
    rasm::AnimationEvent runEvents[4];
    for (uint32_t i = 0; i < 4; ++i)
    {
        effects.paws[i] = engine.findAnimationNode(foxMesh, PAW_NODES[i]);
        walkEvents[i] = {.time = WALK_CONTACTS[i], .id = i};
        runEvents[i] = {.time = RUN_CONTACTS[i], .id = i};
    }
    engine.setAnimationEvents(foxMesh, walk, walkEvents, 4);
    engine.setAnimationEvents(foxMesh, run, runEvents, 4);
    return effects;
}

void updateEffects(rasm::Engine &engine, Effects &effects, const Game &game, float day, float seconds)
{
    for (uint32_t i = 0; i < SHADE_COUNT; ++i)
    {
        ShadeLook &look = effects.shades[i];
        const Shade &shade = game.shades[i];
        const glm::vec3 middle = shade.position + glm::vec3(0.0f, 0.72f, 0.0f);
        const bool smoking = shade.state != ShadeState::FADE;
        // A shade that stands at its post again left no trail on the way.
        if (smoking != look.smoking || glm::distance(middle, look.middle) > 1.0f)
            engine.updateParticleEmitter(look.smoke, getSmoke(middle, smoking));
        else if (smoking)
            engine.setParticleEmitterTransform(look.smoke, {.position = middle});
        look.smoking = smoking;
        look.middle = middle;
        setEyes(engine, look, shade, engine.getAnimationTime());
    }

    for (uint32_t i = 0; i < LANTERN_COUNT; ++i)
    {
        LanternLook &look = effects.lanterns[i];
        const float flame = game.lanterns[i].flame;
        if (flame == look.flame)
            continue;
        look.flame = flame;
        engine.updateParticleEmitter(look.sparks, getSparks(game.level.lanterns[i], flame));
        rasm::DecalDesc sign;
        if (engine.getDecal(look.sign, sign))
            engine.updateDecal(look.sign, getSign(game.level.lanterns[i], flame, sign.albedo));
    }

    const Fox &fox = game.fox;
    effects.sinceLanding = effects.inAir && fox.sinceGround == 0.0f ? 0.0f : effects.sinceLanding + seconds;
    effects.inAir = fox.sinceGround > 0.1f;
    const float speed = glm::length(glm::vec2(fox.velocity.x, fox.velocity.z));
    const float running = fox.sinceGround == 0.0f && speed > 3.0f ? 40.0f : 0.0f;
    engine.updateParticleEmitter(effects.dust, getDust(fox.position, effects.sinceLanding < 0.1f ? 500.0f : running, day));
    updatePrints(engine, effects, fox);
}
