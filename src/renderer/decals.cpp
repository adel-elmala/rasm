#include "renderer/decals.h"
#include "rasm/renderer.h"
#include "renderer/gpuScene.h"
#include "renderer/lightClusters.h"
#include "renderer/renderSpace.h"

#include "spdlog/spdlog.h"
#include "tracy/Tracy.hpp"

#include <algorithm>
#include <cmath>

namespace rasm
{
    namespace
    {
        constexpr uint32_t FIRST_DECAL_ROWS = 16;

        bool isFinite(const glm::dvec3 &v)
        {
            return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
        }

        bool isFinite(const glm::vec4 &v)
        {
            return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && std::isfinite(v.w);
        }
    }

    // The scene has decals in this frame slot's list.
    bool hasSceneDecals(const GpuDecals &decals, SceneHandle scene, uint32_t frame)
    {
        if (scene.index >= MAX_SCENES || decals.table.capacity() == 0)
            return false;
        const SceneDecalList &list = decals.lists[scene.index];
        return (list.staleSlots & (1u << frame)) == 0 && !list.rows.empty();
    }

    const char *checkDecalDesc(const DecalDesc &desc)
    {
        const glm::vec4 rotation(desc.rotation.x, desc.rotation.y, desc.rotation.z, desc.rotation.w);
        if (!isFinite(desc.position) || !isFinite(rotation) || glm::dot(rotation, rotation) < 1e-12f)
            return "the position and the rotation must be finite, and the rotation not zero";
        if (!(desc.halfExtents.x > 0.0f && desc.halfExtents.y > 0.0f && desc.halfExtents.z > 0.0f) || !std::isfinite(desc.halfExtents.x) ||
            !std::isfinite(desc.halfExtents.y) || !std::isfinite(desc.halfExtents.z))
            return "halfExtents must be finite and above 0";
        if (!isFinite(desc.tint) || !(desc.opacity >= 0.0f) || !std::isfinite(desc.opacity) || !std::isfinite(desc.normalStrength) || !std::isfinite(desc.ormStrength))
            return "the tint, opacity, normalStrength and ormStrength must be finite, and opacity at least 0";
        if (!(desc.angleFadeStart >= 0.0f) || !(desc.angleFadeStart <= desc.angleFadeEnd) || !(desc.angleFadeEnd <= 1.5707964f))
            return "the angle fade needs 0 <= angleFadeStart <= angleFadeEnd <= pi / 2";
        if (!(desc.fadeStart >= 0.0f) || !std::isfinite(desc.fadeStart) || !std::isfinite(desc.fadeEnd) || (desc.fadeEnd != 0.0f && !(desc.fadeEnd > desc.fadeStart)))
            return "the distance fade needs 0 <= fadeStart < fadeEnd, or fadeEnd 0 for none";
        return nullptr;
    }

    // The topmost decal first: the higher priority, then the later one. Each cluster's list keeps this order, so a full
    // cluster drops the decals at the bottom.
    void sortDecalRows(DecalOrder *decals, uint32_t count, std::vector<uint32_t> &rows)
    {
        std::sort(decals, decals + count, [](const DecalOrder &a, const DecalOrder &b)
                  { return a.priority != b.priority ? a.priority > b.priority : a.serial > b.serial; });
        rows.resize(count);
        for (uint32_t i = 0; i < count; ++i)
            rows[i] = decals[i].row;
    }

    // The box's axes over their half extents take a point to -1..1 inside it; the fades are lines clamped to 0..1.
    gfx::Decal makeDecalRow(const DecalDesc &desc, uint32_t albedo, uint32_t normal, uint32_t orm, uint32_t flags)
    {
        const SplitPosition center = splitPosition(desc.position);
        const glm::mat3 axes = glm::mat3_cast(glm::normalize(desc.rotation));
        gfx::Decal row{.centerHigh = center.high,
                       .albedo = albedo,
                       .centerLow = center.low,
                       .normal = normal,
                       .rows = {axes[0] / desc.halfExtents.x, axes[1] / desc.halfExtents.y, axes[2] / desc.halfExtents.z},
                       .orm = orm,
                       .tint = glm::clamp(desc.tint, glm::vec4(0.0f), glm::vec4(1.0f)),
                       .opacity = std::clamp(desc.opacity, 0.0f, 1.0f),
                       .normalStrength = desc.normalStrength,
                       .ormStrength = std::clamp(desc.ormStrength, 0.0f, 1.0f),
                       .angleScale = 0.0f,
                       .angleOffset = 1.0f,
                       .fadeScale = 0.0f,
                       .fadeOffset = 1.0f,
                       .flags = flags};
        const float cosStart = std::cos(desc.angleFadeStart);
        const float cosEnd = std::cos(desc.angleFadeEnd);
        // Full from the start angle on, whatever the width: an end at the start is a cut 1e-3 wide.
        row.angleScale = 1.0f / std::max(cosStart - cosEnd, 1e-3f);
        row.angleOffset = 1.0f - cosStart * row.angleScale;
        if (desc.fadeEnd > 0.0f)
        {
            const float range = desc.fadeEnd - desc.fadeStart;
            row.fadeScale = -1.0f / range;
            row.fadeOffset = desc.fadeEnd / range;
        }
        return row;
    }

    // A world point in the box's frame: -1..1 inside, as shaders/lib/decals.slang finds it.
    glm::dvec3 getDecalLocal(const gfx::Decal &decal, const glm::dvec3 &point)
    {
        const glm::dvec3 offset = point - (glm::dvec3(decal.centerHigh) + glm::dvec3(decal.centerLow));
        return {glm::dot(glm::dvec3(decal.rows[0]), offset), glm::dot(glm::dvec3(decal.rows[1]), offset), glm::dot(glm::dvec3(decal.rows[2]), offset)};
    }

    // How much of the decal a surface takes: by the angle of its normal to the box's Z, and by its distance to the camera.
    float getDecalFade(const gfx::Decal &decal, float cosAngle, float distance)
    {
        const float angle = std::clamp(cosAngle * decal.angleScale + decal.angleOffset, 0.0f, 1.0f);
        return angle * std::clamp(distance * decal.fadeScale + decal.fadeOffset, 0.0f, 1.0f);
    }

    bool Renderer::createGpuDecals()
    {
        gpuDecals = std::make_unique<GpuDecals>();
        return true;
    }

    bool Renderer::isLive(const DecalHandle &decal) const
    {
        return gpuDecals && gpuDecals->handles.isAlive(decal.index, decal.generation) && decal.index < gpuDecals->decals.size();
    }

    DecalHandle Renderer::createDecal(SceneHandle scene, const DecalDesc &desc)
    {
        if (!isLive(scene))
        {
            spdlog::error("createDecal: scene handle {{{}, {}}} is invalid or was destroyed.", scene.index, scene.generation);
            return {};
        }
        if (scene.index >= MAX_SCENES)
        {
            spdlog::error("createDecal: only the first {} scenes can have decals.", MAX_SCENES);
            return {};
        }
        if (const char *reason = checkDecalDesc(desc))
        {
            spdlog::error("createDecal: {}.", reason);
            return {};
        }
        for (const TextureHandle texture : {desc.albedo, desc.normal, desc.orm})
        {
            if (texture.isValid() && !ctx.isAlive(texture))
            {
                spdlog::error("createDecal: texture handle {{{}, {}}} is invalid or was destroyed.", texture.index, texture.generation);
                return {};
            }
        }
        GpuDecals &decals = *gpuDecals;
        if (decals.table.capacity() == 0 && !decals.table.create(ctx, "Decal Table", sizeof(gfx::Decal), FIRST_DECAL_ROWS))
        {
            spdlog::error("createDecal: failed to create the decal table.");
            return {};
        }
        const HandleSlot slot = decals.handles.allocate();
        if (slot.generation == 0)
        {
            spdlog::error("createDecal: too many decals.");
            return {};
        }
        const auto row = static_cast<uint32_t>(slot.index);
        if (row >= decals.table.capacity() && !decals.table.grow(ctx, std::max(row + 1, 2 * decals.table.capacity())))
        {
            decals.handles.release(slot.index, slot.generation);
            spdlog::error("createDecal: the decal table could not grow.");
            return {};
        }
        if (row >= decals.decals.size())
            decals.decals.resize(row + 1);
        DecalState &state = decals.decals[row];
        state = {.desc = desc, .scene = scene, .generation = slot.generation, .serial = ++decals.serial, .alive = true};
        writeDecalRow(row);
        return {.index = slot.index, .generation = slot.generation};
    }

    bool Renderer::updateDecal(DecalHandle decal, const DecalDesc &desc)
    {
        if (!isLive(decal))
        {
            spdlog::error("updateDecal: decal handle {{{}, {}}} is invalid or was destroyed.", decal.index, decal.generation);
            return false;
        }
        if (const char *reason = checkDecalDesc(desc))
        {
            spdlog::error("updateDecal: {}.", reason);
            return false;
        }
        for (const TextureHandle texture : {desc.albedo, desc.normal, desc.orm})
        {
            if (texture.isValid() && !ctx.isAlive(texture))
            {
                spdlog::error("updateDecal: texture handle {{{}, {}}} is invalid or was destroyed.", texture.index, texture.generation);
                return false;
            }
        }
        DecalState &state = gpuDecals->decals[decal.index];
        state.desc = desc;
        state.albedoLost = false;
        writeDecalRow(static_cast<uint32_t>(decal.index));
        return true;
    }

    bool Renderer::getDecal(DecalHandle decal, DecalDesc &desc) const
    {
        if (!isLive(decal))
            return false;
        desc = gpuDecals->decals[decal.index].desc;
        return true;
    }

    void Renderer::destroyDecal(DecalHandle decal)
    {
        if (!isLive(decal))
        {
            spdlog::error("destroyDecal: decal handle {{{}, {}}} is invalid or was destroyed.", decal.index, decal.generation);
            return;
        }
        GpuDecals &decals = *gpuDecals;
        DecalState &state = decals.decals[decal.index];
        if (state.ready)
            decals.lists[state.scene.index].rebuild = true;
        std::erase(decals.waiting, static_cast<uint32_t>(decal.index));
        state = {};
        decals.handles.release(decal.index, decal.generation);
    }

    void Renderer::destroySceneDecals(SceneHandle scene)
    {
        if (!gpuDecals)
            return;
        for (uint32_t i = 0; i < gpuDecals->decals.size(); ++i)
        {
            const DecalState &state = gpuDecals->decals[i];
            if (state.alive && state.scene == scene)
                destroyDecal({.index = i, .generation = state.generation});
        }
    }

    // A decal joins its scene's list once each of its textures is loaded, so it never shows without one; one that lost its
    // albedo (destroyTexture) stays out until updateDecal gives it one. A texture without a bindless slot gets the slot a
    // material would give it, so the sampler never depends on which of them came first.
    void Renderer::writeDecalRow(uint32_t row)
    {
        GpuDecals &decals = *gpuDecals;
        DecalState &state = decals.decals[row];
        const TextureHandle textures[3] = {state.desc.albedo, state.desc.normal, state.desc.orm};
        uint32_t slots[3] = {INVALID_TEXTURE_INDEX, INVALID_TEXTURE_INDEX, INVALID_TEXTURE_INDEX};
        bool loaded = true;
        for (uint32_t i = 0; i < 3; ++i)
        {
            if (!textures[i].isValid())
                continue;
            if (!isLoaded(textures[i]))
            {
                loaded = false;
                continue;
            }
            slots[i] = getBindlessTextureIndex(textures[i]);
            if (slots[i] == INVALID_TEXTURE_INDEX)
                slots[i] = addBindlessTexture(bindlessDescriptorSet, textures[i]);
        }
        const bool wasReady = state.ready;
        state.ready = loaded && !state.albedoLost;
        if (!loaded)
        {
            if (std::find(decals.waiting.begin(), decals.waiting.end(), row) == decals.waiting.end())
                decals.waiting.push_back(row);
        }
        else if (state.ready)
        {
            uint32_t flags = 0;
            if (state.desc.normal.isValid())
            {
                const Format format = ctx.getTextureDesc(state.desc.normal).format;
                if (format == Format::BC5_UNORM || format == Format::EAC_R11G11_UNORM)
                    flags |= gfx::DECAL_NORMAL_XY;
            }
            const gfx::Decal data = makeDecalRow(state.desc, slots[0], slots[1], slots[2], flags);
            decals.table.setRow(row, &data);
        }
        // A new priority, or a decal that joins or leaves, reorders the list.
        if (state.ready || wasReady)
            decals.lists[state.scene.index].rebuild = true;
    }

    // Each decal that samples the texture loses it, as a material does (detachTexture).
    void Renderer::detachDecalTexture(const TextureHandle &texture)
    {
        if (!gpuDecals || !texture.isValid())
            return;
        for (uint32_t i = 0; i < gpuDecals->decals.size(); ++i)
        {
            DecalState &state = gpuDecals->decals[i];
            if (!state.alive)
                continue;
            bool used = false;
            for (TextureHandle *slot : {&state.desc.albedo, &state.desc.normal, &state.desc.orm})
            {
                if (*slot == texture)
                {
                    // Without its albedo a decal would paint its whole box in its tint.
                    state.albedoLost = state.albedoLost || slot == &state.desc.albedo;
                    *slot = {};
                    used = true;
                }
            }
            if (used)
                writeDecalRow(i);
        }
    }

    void Renderer::setReceivesDecals(EntityHandle entity, DecalReceive receive)
    {
        if (!isLive(entity))
        {
            spdlog::error("setReceivesDecals: entity handle {{{}, {}}} is invalid or was destroyed.", entity.index, entity.generation);
            return;
        }
        if (receive != DecalReceive::AUTO && receive != DecalReceive::ON && receive != DecalReceive::OFF)
        {
            spdlog::error("setReceivesDecals: {} is not a DecalReceive.", static_cast<uint32_t>(receive));
            return;
        }
        Entity &entityRef = registry.entities[entity.index];
        if (entityRef.receivesDecals == receive)
            return;
        entityRef.receivesDecals = receive;
        writeInstanceRows(entity, false);
    }

    bool Renderer::receivesDecals(EntityHandle entity) const
    {
        if (!isLive(entity))
            return false;
        const Entity &entityRef = registry.entities[entity.index];
        if (entityRef.receivesDecals != DecalReceive::AUTO)
            return entityRef.receivesDecals == DecalReceive::ON;
        if (!isLive(entityRef.mesh))
            return true;
        const Mesh &mesh = registry.meshes[entityRef.mesh.index];
        if (!mesh.animations.empty() || !mesh.morphTargetNames.empty())
            return false;
        for (const SubMesh &subMesh : mesh.subMeshes)
        {
            if (subMesh.geometry.skinCount > 0 || subMesh.geometry.morphTargetCount > 0)
                return false;
        }
        return true;
    }

    // Runs in syncGpuScene, after the slot's fence wait: decals whose textures finished join their lists, the lists
    // that changed are sorted again, and the slot gets its copy of each.
    void Renderer::syncDecals()
    {
        GpuDecals &decals = *gpuDecals;
        const auto frame = static_cast<uint32_t>(frameCount);
        if (decals.table.capacity() == 0)
            return;
        ZoneScoped;
        for (size_t i = 0; i < decals.waiting.size();)
        {
            const uint32_t row = decals.waiting[i];
            writeDecalRow(row);
            if (decals.decals[row].ready || decals.decals[row].albedoLost)
            {
                decals.waiting[i] = decals.waiting.back();
                decals.waiting.pop_back();
            }
            else
                ++i;
        }

        const auto bit = static_cast<uint8_t>(1u << frame);
        std::vector<DecalOrder> order;
        for (uint32_t i = 0; i < MAX_SCENES; ++i)
        {
            SceneDecalList &list = decals.lists[i];
            if (list.rebuild)
            {
                order.clear();
                for (uint32_t row = 0; row < decals.decals.size(); ++row)
                {
                    const DecalState &state = decals.decals[row];
                    if (state.alive && state.ready && state.scene.index == i)
                        order.push_back({.priority = state.desc.priority, .serial = state.serial, .row = row});
                }
                sortDecalRows(order.data(), static_cast<uint32_t>(order.size()), list.rows);
                list.rebuild = false;
                list.staleSlots = static_cast<uint8_t>((1u << MAX_FRAMES_IN_FLIGHT) - 1);
            }
            if ((list.staleSlots & bit) == 0)
                continue;
            if (list.rows.empty())
            {
                list.staleSlots &= static_cast<uint8_t>(~bit);
                continue;
            }
            // Only this slot's last frame used the old buffer, and the fence wait covered it.
            const auto rowCount = static_cast<uint32_t>(list.rows.size());
            BufferHandle &buffer = list.buffers[frame];
            uint32_t &capacity = list.bufferCapacity[frame];
            if (capacity < rowCount)
            {
                if (buffer.isValid())
                    ctx.destroyBuffer(buffer);
                capacity = std::max(rowCount, capacity * 2);
                buffer = ctx.createBuffer({.name = "Scene Decal Buffer", .usage = BufferUsage::STORAGE, .size = static_cast<uint64_t>(capacity) * sizeof(uint32_t)});
                if (!buffer.isValid())
                {
                    spdlog::error("Failed to create a scene decal buffer of {} decals.", capacity);
                    capacity = 0;
                    continue;
                }
            }
            if (ctx.fillBuffer(buffer, list.rows.data(), list.rows.size() * sizeof(uint32_t), 0))
                list.staleSlots &= static_cast<uint8_t>(~bit);
        }
        decals.table.upload(ctx, frame);
    }

    // The scene's decals in the view's SceneData. A list this slot could not upload leaves the view without decals for a
    // frame.
    void Renderer::writeSceneDecals(SceneHandle scene, gfx::SceneData &sceneData)
    {
        const GpuDecals &decals = *gpuDecals;
        const auto frame = static_cast<uint32_t>(frameCount);
        if (!hasSceneDecals(decals, scene, frame))
            return;
        const SceneDecalList &list = decals.lists[scene.index];
        sceneData.decalsPtr = ctx.getBufferDeviceAddress(decals.table.buffer(frame));
        sceneData.sceneDecalsPtr = ctx.getBufferDeviceAddress(list.buffers[frame]);
        sceneData.decalCount = static_cast<uint32_t>(list.rows.size());
    }
}
