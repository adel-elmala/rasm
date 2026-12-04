#include "renderer/particles.h"

#include "rasm/renderer.h"
#include "renderer/animation.h"
#include "renderer/gpuScene.h"
#include "renderer/pipelineWarmup.h"
#include "renderer/renderSpace.h"
#include "renderer/weightedBlend.h"

#include "spdlog/spdlog.h"
#include "tracy/Tracy.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>

namespace rasm
{
    namespace
    {
        constexpr uint64_t FRAME_HEADER_BYTES = 64;
        constexpr const char *KERNEL_ENTRIES[PARTICLE_KERNELS] = {"simulateMain", "depthMain", "countMain", "scanMain", "writeMain", "sortKeysMain", "sortMergeMain", "sortLocalMergeMain", "sortWriteMain"};
        constexpr const char *KERNEL_NAMES[PARTICLE_KERNELS] = {"particleSimulate", "particleDepth", "particleCount", "particleScan", "particleWrite", "particleSortKeys", "particleSortMerge", "particleSortLocalMerge", "particleSortWrite"};
        constexpr const char *LIST_DEFINES[gfx::PARTICLE_LISTS] = {"#define RASM_PARTICLE_ADDITIVE 1\n", "#define RASM_PARTICLE_WEIGHTED 1\n", "#define RASM_PARTICLE_SORTED 1\n"};
        constexpr const char *LIST_TIMERS[gfx::PARTICLE_LISTS] = {"Particles Add", "Particles OIT", "Particles Sort"};
        const uint32_t QUAD_INDICES[6] = {0, 1, 2, 2, 1, 3};
    }

    namespace
    {
        uint64_t alignUp(uint64_t value, uint64_t alignment)
        {
            return (value + alignment - 1) / alignment * alignment;
        }

        // The pool's bounds part: a ParticleBounds per group, then the particles.
        uint64_t getBoundsBytes(uint32_t groups)
        {
            return alignUp(static_cast<uint64_t>(groups) * sizeof(gfx::ParticleBounds), 16);
        }

        uint32_t getFlipbook(const ParticleEmitterDesc &desc)
        {
            const uint32_t frames = desc.flipbookFrames > 0 ? desc.flipbookFrames : desc.flipbookColumns * desc.flipbookRows;
            return desc.flipbookColumns | desc.flipbookRows << 8 | std::min(frames, 0xFFFFu) << 16;
        }

        glm::vec4 toVec4(const glm::quat &q)
        {
            return glm::vec4(q.x, q.y, q.z, q.w);
        }

        // Without independentBlend a target with motion cannot add one color and blend the other, so every emitter is
        // drawn sorted, as weighted and additive materials are (gpuScene.cpp).
        ParticleBlend getDrawnBlend(const ParticleEmitterDesc &desc, bool independentBlend)
        {
            return independentBlend ? desc.blend : ParticleBlend::SORTED;
        }

        // The row of a render-space view matrix whose dot with a point is its view z.
        glm::vec4 getViewRow(const glm::mat4 &view)
        {
            return glm::vec4(view[0][2], view[1][2], view[2][2], view[3][2]);
        }
    }

    // A ParticleDraws with its draws drawStride bytes apart (RenderContext::getIndirectDrawStride).
    uint64_t getParticleDrawsBytes(uint32_t drawStride)
    {
        return sizeof(gfx::ParticleDraws) + static_cast<uint64_t>(gfx::PARTICLE_LISTS) * (drawStride - sizeof(gfx::DrawInfo));
    }

    ParticleViewLayout getParticleViewLayout(uint32_t groups, uint32_t entries, uint32_t sortCapacity, uint32_t drawStride)
    {
        ParticleViewLayout layout;
        layout.groupCounts = getParticleDrawsBytes(drawStride);
        layout.groupPlaces = layout.groupCounts + static_cast<uint64_t>(groups) * sizeof(uint32_t);
        layout.entries = layout.groupPlaces + static_cast<uint64_t>(groups) * sizeof(uint32_t);
        layout.sortKeys = alignUp(layout.entries + static_cast<uint64_t>(entries) * sizeof(uint32_t), 8);
        layout.size = layout.sortKeys + static_cast<uint64_t>(sortCapacity) * 2 * sizeof(uint32_t);
        return layout;
    }

    uint64_t getParticleStepsOffset()
    {
        return FRAME_HEADER_BYTES + static_cast<uint64_t>(MAX_SCENE_VIEWS + 1) * sizeof(gfx::ParticleView);
    }

    uint64_t getParticleGroupsOffset(uint32_t rows)
    {
        return getParticleStepsOffset() + static_cast<uint64_t>(rows) * sizeof(gfx::ParticleEmitterFrame);
    }

    // The buffers every graph names exist from the start, a few bytes each, so a graph built before the first emitter
    // draws it without being built again; the pools take their size at the first emitter.
    bool Renderer::createGpuParticles()
    {
        gpuParticles = std::make_unique<GpuParticles>();
        GpuParticles &particles = *gpuParticles;
        particles.maxGroups = config.maxParticles / PARTICLE_GROUP_SIZE;
        particles.rings.reset(particles.maxGroups);
        for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i)
        {
            particles.pools[i] = ctx.createBuffer({.name = "Particle Pool " + std::to_string(i), .usage = BufferUsage::STORAGE, .size = 16});
            particles.frameBytes[i] = getParticleGroupsOffset(16) + 64 * sizeof(gfx::ParticleGroup);
            particles.frames[i] = ctx.createBuffer({.name = "Particle Frame " + std::to_string(i), .usage = BufferUsage::STORAGE, .size = particles.frameBytes[i], .hostVisible = true});
            if (!particles.pools[i].isValid() || !particles.frames[i].isValid())
            {
                spdlog::error("Failed to create the particle buffers.");
                return false;
            }
        }
        particles.quadIndices = ctx.createBuffer({.name = "Particle Quad Indices", .usage = BufferUsage::INDEX, .size = sizeof(QUAD_INDICES)});
        if (!particles.quadIndices.isValid() || !ctx.fillBuffer(particles.quadIndices, QUAD_INDICES, sizeof(QUAD_INDICES)))
        {
            spdlog::error("Failed to create the particle buffers.");
            return false;
        }
        return true;
    }

    bool Renderer::isLive(const ParticleEmitterHandle &emitter) const
    {
        return gpuParticles && gpuParticles->handles.isAlive(emitter.index, emitter.generation) && emitter.index < gpuParticles->emitters.size();
    }

    // Where the emitter is now: its transform, or the parent's node (sampled on the CPU by the GPU's rules) times it.
    void Renderer::placeParticleEmitter(const ParticleEmitterDesc &desc, glm::dvec3 &position, glm::quat &orientation, glm::vec3 &scale) const
    {
        if (!isLive(desc.parent))
        {
            position = desc.transform.position;
            orientation = desc.transform.rotation;
            scale = desc.transform.scale;
            return;
        }
        glm::dmat4 parent(1.0);
        if (desc.node < 0 || !getAnimationNodeTransform(desc.parent, desc.node, parent))
            parent = registry.entities[desc.parent.index].transform.toMatrix();
        const glm::dmat4 world = parent * desc.transform.toMatrix();
        position = glm::dvec3(world[3]);
        const glm::dvec3 axes[3] = {glm::dvec3(world[0]), glm::dvec3(world[1]), glm::dvec3(world[2])};
        glm::mat3 rotation(1.0f);
        for (uint32_t i = 0; i < 3; ++i)
        {
            const double length = glm::length(axes[i]);
            scale[i] = static_cast<float>(length);
            if (length > 0.0)
                rotation[i] = glm::vec3(axes[i] / length);
        }
        orientation = glm::normalize(glm::quat_cast(rotation));
    }

    // The table row: the ring, the rules, the curves baked to PARTICLE_CURVE_SAMPLES and the texture's slot.
    void Renderer::writeParticleEmitterRow(uint32_t row)
    {
        GpuParticles &particles = *gpuParticles;
        const ParticleEmitterState &state = particles.emitters[row];
        const ParticleEmitterDesc &desc = state.desc;
        gfx::ParticleEmitterData data = {};
        data.first = state.first;
        data.capacity = state.ring;
        data.seed = desc.seed;
        data.flags = static_cast<uint32_t>(desc.shape) | static_cast<uint32_t>(getDrawnBlend(desc, ctx.hasIndependentBlend())) << gfx::PARTICLE_BLEND_SHIFT | static_cast<uint32_t>(desc.collision) << gfx::PARTICLE_COLLISION_SHIFT |
                     (desc.randomRotation ? gfx::PARTICLE_RANDOM_ROTATION : 0) | static_cast<uint32_t>(state.scene.index) << gfx::PARTICLE_SCENE_SHIFT;
        data.shapeSize = desc.shapeSize;
        data.coneAngle = desc.coneAngle;
        data.speed = desc.speed;
        data.lifetime = desc.lifetime;
        data.size = desc.size;
        data.spin = desc.spin;
        data.gravity = desc.gravity;
        data.drag = desc.drag;
        data.noiseStrength = desc.noiseStrength;
        data.noiseScale = desc.noiseScale;
        data.noiseSpeed = desc.noiseSpeed;
        data.bounce = desc.bounce;
        data.inheritVelocity = desc.inheritVelocity;
        data.stretch = desc.stretch;
        data.softness = desc.softness;
        data.intensity = desc.intensity;
        data.texture = state.textureSlot;
        data.flipbook = getFlipbook(desc);
        data.flipbookFps = desc.flipbookFps;
        data.triangleCount = state.triangleCount;
        data.triangles = state.triangles.isValid() ? ctx.getBufferDeviceAddress(state.triangles) : 0;
        bakeParticleColors(desc.colors, desc.colorCount, data.colors);
        bakeParticleSizes(desc.sizes, desc.sizeCount, data.sizes);
        particles.table.setRow(row, &data);
    }

    // A MESH emitter keeps its own copy of the triangles, and a buffer of them with their alias table.
    // A MESH emitter keeps its own copy of the triangles, and a buffer of them with their alias table. Everything is built
    // from the desc first, which may point at the state's own copy, and the state changes only once it all worked.
    bool Renderer::setParticleEmitterMesh(ParticleEmitterState &state, const ParticleEmitterDesc &desc)
    {
        std::vector<glm::vec3> positions;
        std::vector<uint32_t> indices;
        BufferHandle buffer = {};
        uint32_t triangleCount = 0;
        if (desc.shape == ParticleShape::MESH)
        {
            std::vector<gfx::ParticleTriangle> triangles;
            if (!buildParticleTriangles(desc.meshPositions, desc.meshVertexCount, desc.meshIndices, desc.meshIndexCount, triangles))
            {
                spdlog::error("A MESH particle emitter needs triangles with an area and indices below meshVertexCount.");
                return false;
            }
            const uint64_t bytes = triangles.size() * sizeof(gfx::ParticleTriangle);
            buffer = ctx.createBuffer({.name = "Particle Emitter Triangles", .usage = BufferUsage::STORAGE, .size = bytes});
            if (!buffer.isValid() || !ctx.fillBuffer(buffer, triangles.data(), bytes))
            {
                spdlog::error("Failed to create a particle emitter's triangle buffer of {} bytes.", bytes);
                if (buffer.isValid())
                    ctx.destroyBuffer(buffer);
                return false;
            }
            triangleCount = static_cast<uint32_t>(triangles.size());
            positions.assign(desc.meshPositions, desc.meshPositions + desc.meshVertexCount);
            indices.assign(desc.meshIndices, desc.meshIndices + desc.meshIndexCount);
        }
        if (state.triangles.isValid())
            ctx.destroyBuffer(state.triangles);
        state.triangles = buffer;
        state.triangleCount = triangleCount;
        state.meshPositions = std::move(positions);
        state.meshIndices = std::move(indices);
        return true;
    }

    ParticleEmitterHandle Renderer::createParticleEmitter(SceneHandle scene, const ParticleEmitterDesc &desc)
    {
        if (!isLive(scene))
        {
            spdlog::error("createParticleEmitter: scene handle {{{}, {}}} is invalid or was destroyed.", scene.index, scene.generation);
            return {};
        }
        if (const char *reason = checkParticleEmitterDesc(desc))
        {
            spdlog::error("createParticleEmitter: {}.", reason);
            return {};
        }
        GpuParticles &particles = *gpuParticles;
        const uint32_t ring = getParticleRing(desc.capacity);
        if (ring > config.maxParticles)
        {
            spdlog::error("createParticleEmitter: a ring of {} particles is more than RendererConfig::maxParticles ({}).", ring, config.maxParticles);
            return {};
        }
        // The pools take their size at the first emitter: until then a renderer without particles holds none.
        if (!particles.poolReady)
        {
            const uint64_t bytes = getBoundsBytes(particles.maxGroups) + static_cast<uint64_t>(particles.maxGroups) * PARTICLE_GROUP_SIZE * sizeof(gfx::ParticleData);
            for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i)
            {
                if (!ctx.resizeBuffer(particles.pools[i], bytes))
                {
                    spdlog::error("Failed to make the particle pools of RendererConfig::maxParticles = {} ({} bytes each).", config.maxParticles, bytes);
                    return {};
                }
            }
            if (!particles.table.create(ctx, "Particle Emitter Table", sizeof(gfx::ParticleEmitterData), 16))
            {
                spdlog::error("Failed to create the particle emitter table.");
                return {};
            }
            particles.poolReady = true;
        }
        uint64_t group = 0;
        if (!particles.rings.allocate(ring / PARTICLE_GROUP_SIZE, group))
        {
            spdlog::error("createParticleEmitter: the particle pool has no free ring of {} particles ({} of RendererConfig::maxParticles = {} in use).", ring,
                          particles.rings.used() * PARTICLE_GROUP_SIZE, config.maxParticles);
            return {};
        }
        const HandleSlot slot = particles.handles.allocate();
        if (slot.generation == 0)
        {
            particles.rings.free(group, ring / PARTICLE_GROUP_SIZE);
            spdlog::error("createParticleEmitter: too many emitters.");
            return {};
        }
        const auto row = static_cast<uint32_t>(slot.index);
        if (row >= particles.emitters.size())
            particles.emitters.resize(row + 1);
        if (row >= particles.table.capacity() && !particles.table.grow(ctx, std::max(row + 1, 2 * particles.table.capacity())))
        {
            particles.rings.free(group, ring / PARTICLE_GROUP_SIZE);
            particles.handles.release(slot.index, slot.generation);
            spdlog::error("createParticleEmitter: the emitter table could not grow.");
            return {};
        }
        ParticleEmitterState &state = particles.emitters[row];
        state = {};
        if (!setParticleEmitterMesh(state, desc))
        {
            particles.rings.free(group, ring / PARTICLE_GROUP_SIZE);
            particles.handles.release(slot.index, slot.generation);
            state = {};
            return {};
        }
        state.desc = desc;
        state.desc.meshPositions = state.desc.shape == ParticleShape::MESH ? state.meshPositions.data() : nullptr;
        state.desc.meshIndices = state.desc.shape == ParticleShape::MESH ? state.meshIndices.data() : nullptr;
        state.scene = scene;
        state.generation = slot.generation;
        state.alive = true;
        state.first = static_cast<uint32_t>(group) * PARTICLE_GROUP_SIZE;
        state.ring = ring;
        state.startClock = gpuAnimation->clock;
        placeParticleEmitter(state.desc, state.position, state.orientation, state.scale);
        state.anchor = state.position;
        writeParticleEmitterRow(row);
        ++particles.live;
        particles.order.push_back(row);
        return {.index = slot.index, .generation = slot.generation};
    }

    // A new ring size starts the emitter over; the rest keeps its particles, and the new rules apply to them at once.
    bool Renderer::updateParticleEmitter(ParticleEmitterHandle emitter, const ParticleEmitterDesc &desc)
    {
        if (!isLive(emitter))
        {
            spdlog::error("updateParticleEmitter: emitter handle {{{}, {}}} is invalid or was destroyed.", emitter.index, emitter.generation);
            return false;
        }
        if (const char *reason = checkParticleEmitterDesc(desc))
        {
            spdlog::error("updateParticleEmitter: {}.", reason);
            return false;
        }
        GpuParticles &particles = *gpuParticles;
        const auto row = static_cast<uint32_t>(emitter.index);
        ParticleEmitterState &state = particles.emitters[row];
        // The desc of getParticleEmitter points at the emitter's own copy: that is the same mesh.
        const bool sameMesh = desc.shape == ParticleShape::MESH && state.desc.shape == ParticleShape::MESH && desc.meshPositions == state.meshPositions.data() &&
                              desc.meshIndices == state.meshIndices.data() && desc.meshVertexCount == state.meshPositions.size() && desc.meshIndexCount == state.meshIndices.size();
        if (!sameMesh && !setParticleEmitterMesh(state, desc))
            return false;
        // The desc names the mesh it has now, whatever happens below.
        state.desc.shape = desc.shape;
        state.desc.meshPositions = desc.shape == ParticleShape::MESH ? state.meshPositions.data() : nullptr;
        state.desc.meshVertexCount = static_cast<uint32_t>(state.meshPositions.size());
        state.desc.meshIndices = desc.shape == ParticleShape::MESH ? state.meshIndices.data() : nullptr;
        state.desc.meshIndexCount = static_cast<uint32_t>(state.meshIndices.size());
        const uint32_t ring = getParticleRing(desc.capacity);
        if (ring != state.ring)
        {
            uint64_t group = 0;
            particles.rings.free(state.first / PARTICLE_GROUP_SIZE, state.ring / PARTICLE_GROUP_SIZE);
            if (ring > config.maxParticles || !particles.rings.allocate(ring / PARTICLE_GROUP_SIZE, group))
            {
                particles.rings.allocate(state.ring / PARTICLE_GROUP_SIZE, group);
                state.first = static_cast<uint32_t>(group) * PARTICLE_GROUP_SIZE;
                state.spawns.spawned = 0;
                spdlog::error("updateParticleEmitter: the particle pool has no free ring of {} particles; the emitter keeps its capacity and starts over.", ring);
                writeParticleEmitterRow(row);
                return false;
            }
            // A new ring starts empty; the bursts already fired and the rate's carry stay, so nothing fires again.
            state.first = static_cast<uint32_t>(group) * PARTICLE_GROUP_SIZE;
            state.ring = ring;
            state.spawns.spawned = 0;
        }
        // A new place, or a new parent, is a jump: the next step spawns there, not along the way.
        const Transform &before = state.desc.transform;
        const bool jump = desc.transform.position != before.position || desc.transform.rotation != before.rotation || desc.transform.scale != before.scale ||
                          !(desc.parent == state.desc.parent) || desc.node != state.desc.node;
        state.desc = desc;
        state.desc.meshPositions = desc.shape == ParticleShape::MESH ? state.meshPositions.data() : nullptr;
        state.desc.meshIndices = desc.shape == ParticleShape::MESH ? state.meshIndices.data() : nullptr;
        if (jump)
            placeParticleEmitter(state.desc, state.position, state.orientation, state.scale);
        writeParticleEmitterRow(row);
        return true;
    }

    void Renderer::setParticleEmitterTransform(ParticleEmitterHandle emitter, const Transform &transform)
    {
        if (!isLive(emitter))
        {
            spdlog::error("setParticleEmitterTransform: emitter handle {{{}, {}}} is invalid or was destroyed.", emitter.index, emitter.generation);
            return;
        }
        gpuParticles->emitters[emitter.index].desc.transform = transform;
    }

    bool Renderer::getParticleEmitter(ParticleEmitterHandle emitter, ParticleEmitterDesc &desc) const
    {
        if (!isLive(emitter))
            return false;
        desc = gpuParticles->emitters[emitter.index].desc;
        return true;
    }

    // Its particles go at once; its ring and row are free for the next emitter, which starts with no slot written.
    void Renderer::destroyParticleEmitter(ParticleEmitterHandle emitter)
    {
        if (!isLive(emitter))
        {
            spdlog::error("destroyParticleEmitter: emitter handle {{{}, {}}} is invalid or was destroyed.", emitter.index, emitter.generation);
            return;
        }
        GpuParticles &particles = *gpuParticles;
        ParticleEmitterState &state = particles.emitters[emitter.index];
        particles.rings.free(state.first / PARTICLE_GROUP_SIZE, state.ring / PARTICLE_GROUP_SIZE);
        if (state.triangles.isValid())
            ctx.destroyBuffer(state.triangles);
        state = {};
        particles.handles.release(emitter.index, emitter.generation);
        --particles.live;
        particles.order.erase(std::find(particles.order.begin(), particles.order.end(), static_cast<uint32_t>(emitter.index)));
    }

    void Renderer::destroySceneParticleEmitters(SceneHandle scene)
    {
        if (!gpuParticles)
            return;
        for (uint32_t i = 0; i < gpuParticles->emitters.size(); ++i)
        {
            const ParticleEmitterState &state = gpuParticles->emitters[i];
            if (state.alive && state.scene == scene)
                destroyParticleEmitter({.index = i, .generation = state.generation});
        }
    }

    // Each emitter's step on the animation clock, in doubles: where it is, what it spawns and when, and the depth it
    // collides with (its scene's collision view of this frame slot's last frame, taken two frames ago). Nothing runs
    // while there is no emitter.
    void Renderer::syncParticles()
    {
        GpuParticles &particles = *gpuParticles;
        particles.simulate = false;
        if (particles.live == 0)
            return;
        ZoneScoped;
        const auto frame = static_cast<uint32_t>(frameCount);
        const uint32_t previous = (frame + MAX_FRAMES_IN_FLIGHT - 1) % MAX_FRAMES_IN_FLIGHT;
        const double clock = gpuAnimation->clock;
        const auto rows = static_cast<uint32_t>(particles.emitters.size());
        // Nothing moves unless the step can run: a step the GPU skips would leave spawned slots unwritten.
        if (!particleKernelsReady())
            return;
        uint32_t groupCount = 0;
        for (const uint32_t row : particles.order)
            groupCount += particles.emitters[row].ring / PARTICLE_GROUP_SIZE;
        const uint64_t bytes = getParticleGroupsOffset(rows) + static_cast<uint64_t>(groupCount) * sizeof(gfx::ParticleGroup);
        if (bytes > particles.frameBytes[frame])
        {
            const uint64_t grown = std::max(bytes, 2 * particles.frameBytes[frame]);
            if (!ctx.resizeBuffer(particles.frames[frame], grown))
            {
                spdlog::error("Failed to grow a particle frame buffer to {} bytes; the particles are not drawn.", grown);
                return;
            }
            particles.frameBytes[frame] = grown;
        }
        particles.groups.clear();
        particles.steps.assign(rows, gfx::ParticleEmitterFrame{});
        for (auto &scene : particles.sceneRings)
            std::fill(std::begin(scene), std::end(scene), 0u);

        // In the order the emitters were made, so the lists hold the same particles in the same order (an additive sum
        // the same bits) whatever rows their handles reuse.
        for (const uint32_t row : particles.order)
        {
            ParticleEmitterState &state = particles.emitters[row];
            glm::dvec3 position;
            glm::quat orientation;
            glm::vec3 scale;
            placeParticleEmitter(state.desc, position, orientation, scale);
            const glm::dvec3 before = state.position;
            const glm::quat turnedFrom = state.orientation;
            const double now = clock - state.startClock;
            const double from = std::min(state.time, now);
            const ParticleSpawnStep spawn = stepParticleSpawns(state.desc, state.spawns, from, now);
            const double dt = now - from;

            gfx::ParticleEmitterFrame &step = particles.steps[row];
            if (glm::length(position - state.anchor) > PARTICLE_ANCHOR_RANGE)
            {
                step.shift = glm::vec3(state.anchor - position);
                state.anchor = position;
            }
            const SplitPosition anchor = splitPosition(state.anchor);
            step.anchorHigh = anchor.high;
            step.anchorLow = anchor.low;
            step.previousPosition = glm::vec3(before - state.anchor);
            step.position = glm::vec3(position - state.anchor);
            step.previousOrientation = toVec4(turnedFrom);
            step.orientation = toVec4(orientation);
            step.scale = scale;
            if (dt > 0.0)
                step.velocity = glm::vec3((position - before) / dt) * state.desc.inheritVelocity;
            step.spawnFirst = static_cast<uint32_t>(state.spawns.spawned);
            step.spawnSlot = static_cast<uint32_t>(state.spawns.spawned % state.ring);
            state.spawns.spawned += spawn.total;
            step.written = static_cast<uint32_t>(std::min<uint64_t>(state.spawns.spawned, state.ring));
            step.rateCount = spawn.rateCount;
            step.rateAge = static_cast<float>(spawn.rateAge);
            step.rateSpacing = static_cast<float>(spawn.rateSpacing);
            for (uint32_t e = 0; e < gfx::PARTICLE_BURST_EVENTS; ++e)
            {
                step.burstCounts[e] = spawn.burstCounts[e];
                step.burstAges[e] = static_cast<float>(spawn.burstAges[e]);
            }
            step.dt = static_cast<float>(dt);
            step.time = static_cast<float>(now);

            // The depth this slot's frame two frames ago copied, if its view still holds it.
            const ParticleCollisionView &collision = particles.collision[state.scene.index][frame];
            if (state.desc.collision != ParticleCollision::NONE && collision.view < MAX_SCENE_VIEWS && collision.depth != 0 && gpuScene->views[collision.view].particleDepthAddress[frame] == collision.depth)
            {
                step.depthViewProjection = collision.viewProjection;
                step.depthInverse = glm::inverse(collision.viewProjection);
                step.depthViewRow = collision.viewRow;
                step.depthAnchor = glm::vec3(state.anchor - collision.origin);
                step.depthWidth = collision.width;
                step.depthHeight = collision.height;
                step.depth = collision.depth;
            }

            state.position = position;
            state.orientation = orientation;
            state.scale = scale;
            state.time = now;

            // A texture that loads, or goes, changes the row.
            const TextureHandle texture = state.desc.texture;
            uint32_t textureSlot = INVALID_TEXTURE_INDEX;
            if (texture.isValid() && isLoaded(texture))
            {
                // A texture no material samples yet gets its slot here, as a material would give it.
                textureSlot = getBindlessTextureIndex(texture);
                if (textureSlot == INVALID_TEXTURE_INDEX)
                    textureSlot = addBindlessTexture(bindlessDescriptorSet, texture);
            }
            if (textureSlot != state.textureSlot)
            {
                state.textureSlot = textureSlot;
                writeParticleEmitterRow(row);
            }

            for (uint32_t g = 0; g < state.ring / PARTICLE_GROUP_SIZE; ++g)
                particles.groups.push_back({.emitter = row, .first = state.first + g * PARTICLE_GROUP_SIZE});
            particles.sceneRings[state.scene.index][static_cast<uint32_t>(getDrawnBlend(state.desc, ctx.hasIndependentBlend()))] += state.ring;
        }

        const uint64_t frameAddress = ctx.getBufferDeviceAddress(particles.frames[frame]);
        const uint64_t pool = ctx.getBufferDeviceAddress(particles.pools[frame]);
        const uint64_t boundsBytes = getBoundsBytes(particles.maxGroups);
        if (!particles.table.upload(ctx, frame))
            return;
        const gfx::ParticleFrame header{.emitters = ctx.getBufferDeviceAddress(particles.table.buffer(frame)),
                                        .emitterFrames = frameAddress + getParticleStepsOffset(),
                                        .groups = frameAddress + getParticleGroupsOffset(rows),
                                        .particles = pool + boundsBytes,
                                        .previousParticles = ctx.getBufferDeviceAddress(particles.pools[previous]) + boundsBytes,
                                        .bounds = pool,
                                        .groupCount = static_cast<uint32_t>(particles.groups.size()),
                                        .zero = 0};
        const gfx::ParticleView simulation{.frame = frameAddress, .groupCount = header.groupCount};
        ctx.fillBuffer(particles.frames[frame], &header, sizeof(header), 0);
        ctx.fillBuffer(particles.frames[frame], &simulation, sizeof(simulation), FRAME_HEADER_BYTES + MAX_SCENE_VIEWS * sizeof(gfx::ParticleView));
        ctx.fillBuffer(particles.frames[frame], particles.steps.data(), particles.steps.size() * sizeof(gfx::ParticleEmitterFrame), getParticleStepsOffset());
        if (!particles.groups.empty())
            ctx.fillBuffer(particles.frames[frame], particles.groups.data(), particles.groups.size() * sizeof(gfx::ParticleGroup), getParticleGroupsOffset(rows));
        particles.simulate = !particles.groups.empty();
    }

    // The particle kernels, made at the first frame with particles; a shader error logs once and retries each frame.
    bool Renderer::particleKernelsReady()
    {
        GpuParticles &particles = *gpuParticles;
        bool ready = true;
        for (const PipelineHandle &kernel : particles.kernels)
            ready = ready && kernel.isValid();
        if (ready)
            return true;
        const std::string source = readShaderFile(config, "passes/particles.slang");
        ready = true;
        for (uint32_t i = 0; i < PARTICLE_KERNELS; ++i)
        {
            if (!particles.kernels[i].isValid())
                particles.kernels[i] = createComputePipeline(KERNEL_NAMES[i], source, KERNEL_ENTRIES[i]);
            ready = ready && particles.kernels[i].isValid();
        }
        if (!ready && !std::exchange(particles.kernelsFailed, true))
            spdlog::error("Failed to create the particle pipelines; particles are not drawn until they compile.");
        return ready;
    }

    // In the Animate pass, once per frame: a group per pool group spawns, moves and ages its particles, from the frame
    // before's pool into this slot's.
    void Renderer::recordParticleSimulation()
    {
        GpuParticles &particles = *gpuParticles;
        if (!particles.simulate || !particleKernelsReady())
            return;
        const auto frame = static_cast<uint32_t>(frameCount);
        const auto commandBuffer = frameResources[frame].commandBuffer;
        const uint32_t timer = beginGpuTimer(commandBuffer, "Particle Step");
        const PipelineHandle pipeline = particles.kernels[static_cast<uint32_t>(ParticleKernel::SIMULATE)];
        const gfx::ParticlePushConstants pushConstants{.view = ctx.getBufferDeviceAddress(particles.frames[frame]) + FRAME_HEADER_BYTES + MAX_SCENE_VIEWS * sizeof(gfx::ParticleView), .argument = 0, .zero = 0};
        ctx.bindPipeline(commandBuffer, pipeline);
        ctx.pushConstants(commandBuffer, pipeline, &pushConstants, sizeof(pushConstants), 0);
        ctx.dispatch(commandBuffer, static_cast<uint32_t>(particles.groups.size()));
        endGpuTimer(commandBuffer, timer);
    }

    uint64_t Renderer::getParticleViewAddress(uint32_t viewIndex)
    {
        const auto frame = static_cast<uint32_t>(frameCount);
        return ctx.getBufferDeviceAddress(gpuParticles->frames[frame]) + FRAME_HEADER_BYTES + static_cast<uint64_t>(viewIndex) * sizeof(gfx::ParticleView);
    }

    // What a shaded view's particles need this frame: its pipelines, its buffer for the lists, and, in a 2D target, a
    // depth copy for soft particles, which the first such view of each scene also leaves for the collisions of this
    // slot's next frame.
    void Renderer::prepareParticleView(uint32_t viewIndex, const gfx::SceneData &sceneData)
    {
        SceneView &view = gpuScene->views[viewIndex];
        GpuParticles &particles = *gpuParticles;
        const auto frame = static_cast<uint32_t>(frameCount);
        view.drawParticles = false;
        view.particleDepthCopy = false;
        view.particleDepthAddress[frame] = 0;
        std::fill(std::begin(view.particleLists), std::end(view.particleLists), false);
        if (!particles.simulate || view.depthOnly || !view.particleDraws[frame].isValid())
            return;
        const uint32_t *rings = particles.sceneRings[view.scene.index];
        const uint32_t total = rings[0] + rings[1] + rings[2];
        if (total == 0 || !particleKernelsReady())
            return;

        ShadedPipelines &shaded = getShadedPipelines(*gpuScene, ctx, view);
        const RenderTarget &sceneTarget = ctx.getRenderTarget(view.renderTarget);
        const bool motion = sceneTarget.colorCount > 1;
        for (uint32_t list = 0; list < gfx::PARTICLE_LISTS; ++list)
        {
            // A debug view has no weighted target: its weighted particles are left out.
            const bool weighted = list == static_cast<uint32_t>(ParticleBlend::WEIGHTED);
            if (rings[list] == 0 || (weighted && view.debugView != DebugView::NONE))
                continue;
            PipelineHandle &pipeline = shaded.particlePipelines[list];
            if (!pipeline.isValid() && weighted)
            {
                const Format colorFormats[MAX_COLOR_ATTACHMENTS] = {WEIGHTED_ACCUM_FORMAT, motion ? WEIGHTED_MOTION_FORMAT : WEIGHTED_COVERAGE_FORMAT};
                pipeline = createGraphicsPipeline("particlesWeighted", getShaderVariant(getMotionDefine(ctx, view) + std::string(LIST_DEFINES[list]), readShaderFile(config, "passes/particles.slang")),
                                                  colorFormats, sceneTarget.depthFormat, "vertMain", "fragMain", motion ? BlendMode::WEIGHTED_MOTION : BlendMode::WEIGHTED, false, sceneTarget.samples);
            }
            if (!pipeline.isValid() && !weighted)
            {
                const bool additive = list == static_cast<uint32_t>(ParticleBlend::ADDITIVE);
                pipeline = createScenePipeline(additive ? "particlesAdditive" : "particlesSorted", "passes/particles.slang", getMotionDefine(ctx, view) + std::string(LIST_DEFINES[list]), view.renderTarget,
                                               "vertMain", "fragMain", additive ? BlendMode::ADDITIVE_COLOR : BlendMode::PREMULTIPLIED_ALPHA, false);
            }
            if (!pipeline.isValid())
            {
                spdlog::error("Failed to create a particle pipeline; those particles are not drawn.");
                continue;
            }
            view.particleLists[list] = true;
        }

        // Nothing to draw (every pipeline failed, or a debug view of weighted emitters only): no lists, no depth copy, and no
        // collision depth for the slot's next frame.
        if (!view.particleLists[0] && !view.particleLists[1] && !view.particleLists[2])
            return;
        const uint32_t sortCapacity = rings[static_cast<uint32_t>(ParticleBlend::SORTED)] > 0 ? getBlendSortCapacity(rings[static_cast<uint32_t>(ParticleBlend::SORTED)]) : 0;
        const auto groups = static_cast<uint32_t>(particles.groups.size());
        const ParticleViewLayout layout = getParticleViewLayout(groups, total, sortCapacity, ctx.getIndirectDrawStride());
        if (layout.size > view.particleDrawBytes[frame])
        {
            const uint64_t grown = std::max(layout.size, 2 * view.particleDrawBytes[frame]);
            if (!ctx.resizeBuffer(view.particleDraws[frame], grown))
            {
                spdlog::error("Failed to grow a particle view buffer to {} bytes; the particles are not drawn.", grown);
                return;
            }
            view.particleDrawBytes[frame] = grown;
        }

        // The Label Depth pass copies the depth: a 2D target's view has one, when its depth can be sampled (a bindless slot).
        const uint32_t width = sceneData.viewportWidth;
        const uint32_t height = sceneData.viewportHeight;
        uint64_t depth = 0;
        if (!ctx.getRenderTargetDesc(view.renderTarget).cube && sceneData.depthTexture != INVALID_TEXTURE_INDEX && width > 0 && height > 0)
        {
            const uint64_t bytes = static_cast<uint64_t>(width) * height * sizeof(float);
            if (bytes > view.particleDepthBytes[frame])
            {
                if (ctx.resizeBuffer(view.particleDepth[frame], bytes))
                    view.particleDepthBytes[frame] = bytes;
                else
                    spdlog::error("Failed to grow a particle depth buffer to {} bytes; the particles are drawn hard.", bytes);
            }
            if (bytes <= view.particleDepthBytes[frame])
            {
                depth = ctx.getBufferDeviceAddress(view.particleDepth[frame]);
                view.particleDepthCopy = true;
            }
        }
        view.particleDepthAddress[frame] = depth;
        ParticleCollisionView &collision = particles.collision[view.scene.index][frame];
        if (depth != 0 && collision.stamp != gpuScene->syncCount)
        {
            collision = {.view = viewIndex,
                         .stamp = gpuScene->syncCount,
                         .depth = depth,
                         .width = width,
                         .height = height,
                         .viewProjection = sceneData.projection * sceneData.view,
                         .viewRow = getViewRow(sceneData.view),
                         .origin = glm::dvec3(sceneData.originHigh) + glm::dvec3(sceneData.originLow)};
        }

        const uint64_t buffer = ctx.getBufferDeviceAddress(view.particleDraws[frame]);
        const gfx::ParticleView header{.scene = getSceneDataAddress(ctx, *gpuScene, frame, viewIndex),
                                       .frame = ctx.getBufferDeviceAddress(particles.frames[frame]),
                                       .draws = buffer,
                                       .groupCounts = buffer + layout.groupCounts,
                                       .groupPlaces = buffer + layout.groupPlaces,
                                       .entries = buffer + layout.entries,
                                       .sortKeys = buffer + layout.sortKeys,
                                       .depth = depth,
                                       .listFirst = {0, rings[0], rings[0] + rings[1]},
                                       .sortCapacity = sortCapacity,
                                       .depthWidth = width,
                                       .depthHeight = height,
                                       .groupCount = groups,
                                       .sceneIndex = static_cast<uint32_t>(view.scene.index)};
        ctx.fillBuffer(particles.frames[frame], &header, sizeof(header), FRAME_HEADER_BYTES + static_cast<uint64_t>(viewIndex) * sizeof(gfx::ParticleView));
        view.particleSortCapacity = sortCapacity;
        view.drawParticles = view.particleLists[0] || view.particleLists[1] || view.particleLists[2];
    }

    // In the view's first cull pass, after this frame's simulation: each group's live particles in view counted, their
    // places in their lists, the lists written, and the SORTED one sorted back to front.
    void Renderer::recordParticleCull(uint32_t viewIndex)
    {
        const SceneView &view = gpuScene->views[viewIndex];
        if (!(view.ready || view.particlesOnly) || !view.drawParticles)
            return;
        const GpuParticles &particles = *gpuParticles;
        const auto commandBuffer = frameResources[frameCount].commandBuffer;
        const uint32_t timer = beginGpuTimer(commandBuffer, "Particle Cull");
        gfx::ParticlePushConstants pushConstants{.view = getParticleViewAddress(viewIndex), .argument = 0, .zero = 0};
        auto run = [&](ParticleKernel kernel, uint32_t groups)
        {
            const PipelineHandle pipeline = particles.kernels[static_cast<uint32_t>(kernel)];
            ctx.bindPipeline(commandBuffer, pipeline);
            ctx.pushConstants(commandBuffer, pipeline, &pushConstants, sizeof(pushConstants), 0);
            ctx.dispatch(commandBuffer, groups);
        };
        const auto groups = static_cast<uint32_t>(particles.groups.size());
        run(ParticleKernel::COUNT, groups);
        ctx.memoryBarrier(commandBuffer, PipelineStage::COMPUTE, PipelineStage::COMPUTE);
        run(ParticleKernel::SCAN, 1);
        ctx.memoryBarrier(commandBuffer, PipelineStage::COMPUTE, PipelineStage::COMPUTE);
        run(ParticleKernel::WRITE, groups);
        if (view.particleSortCapacity > 0)
        {
            BlendSortDispatch dispatches[MAX_BLEND_SORT_DISPATCHES];
            const uint32_t count = getBlendSortDispatches(view.particleSortCapacity, dispatches, MAX_BLEND_SORT_DISPATCHES);
            const ParticleKernel kernels[BLEND_SORT_STEPS] = {ParticleKernel::SORT_KEYS, ParticleKernel::SORT_MERGE, ParticleKernel::SORT_LOCAL_MERGE, ParticleKernel::SORT_WRITE};
            for (uint32_t i = 0; i < count && count <= MAX_BLEND_SORT_DISPATCHES; ++i)
            {
                ctx.memoryBarrier(commandBuffer, PipelineStage::COMPUTE, PipelineStage::COMPUTE);
                pushConstants.argument = dispatches[i].argument;
                run(kernels[static_cast<uint32_t>(dispatches[i].step)], dispatches[i].groups);
            }
        }
        endGpuTimer(commandBuffer, timer);
    }

    // In the view's Label Depth pass, which holds its depth for sampling: a linear view depth per pixel, one sample.
    void Renderer::recordParticleDepth(uint32_t viewIndex)
    {
        const SceneView &view = gpuScene->views[viewIndex];
        if (!(view.ready || view.particlesOnly) || !view.drawParticles || !view.particleDepthCopy)
            return;
        const auto frame = static_cast<uint32_t>(frameCount);
        const auto commandBuffer = frameResources[frame].commandBuffer;
        const uint32_t timer = beginGpuTimer(commandBuffer, "Particle Depth");
        const PipelineHandle pipeline = gpuParticles->kernels[static_cast<uint32_t>(ParticleKernel::DEPTH)];
        const gfx::ParticlePushConstants pushConstants{.view = getParticleViewAddress(viewIndex), .argument = 0, .zero = 0};
        ctx.bindPipeline(commandBuffer, pipeline);
        ctx.bindDescriptorSet(commandBuffer, pipeline, bindlessDescriptorSet, 0);
        ctx.pushConstants(commandBuffer, pipeline, &pushConstants, sizeof(pushConstants), 0);
        ctx.dispatch(commandBuffer, (view.sceneData.viewportWidth + PARTICLE_DEPTH_GROUP_SIZE - 1) / PARTICLE_DEPTH_GROUP_SIZE,
                     (view.sceneData.viewportHeight + PARTICLE_DEPTH_GROUP_SIZE - 1) / PARTICLE_DEPTH_GROUP_SIZE);
        endGpuTimer(commandBuffer, timer);
    }

    // One list's particles: an instanced quad each, with the count its scan wrote.
    void Renderer::drawParticles(uint32_t viewIndex, ParticleBlend blend)
    {
        const SceneView &view = gpuScene->views[viewIndex];
        const auto list = static_cast<uint32_t>(blend);
        if (!(view.ready || view.particlesOnly) || !view.drawParticles || !view.particleLists[list])
            return;
        const auto frame = static_cast<uint32_t>(frameCount);
        const auto commandBuffer = frameResources[frame].commandBuffer;
        const uint32_t timer = beginGpuTimer(commandBuffer, LIST_TIMERS[list]);
        const PipelineHandle pipeline = getShadedPipelines(*gpuScene, ctx, view).particlePipelines[list];
        const gfx::ParticlePushConstants pushConstants{.view = getParticleViewAddress(viewIndex), .argument = list, .zero = 0};
        ctx.bindPipeline(commandBuffer, pipeline);
        ctx.bindDescriptorSet(commandBuffer, pipeline, bindlessDescriptorSet, 0);
        ctx.pushConstants(commandBuffer, pipeline, &pushConstants, sizeof(pushConstants), 0);
        ctx.bindIndexBuffer(commandBuffer, gpuParticles->quadIndices, 0, Format::U32_UINT);
        ctx.setCullMode(commandBuffer, CullMode::NONE);
        // Tier B binds the textures a pass samples: the emitters'.
        if (ctx.bindsPassTextures())
        {
            std::vector<TextureHandle> &textures = gpuParticles->passTextures;
            textures.clear();
            for (uint32_t row : gpuParticles->order)
            {
                const ParticleEmitterState &state = gpuParticles->emitters[row];
                if (state.textureSlot != INVALID_TEXTURE_INDEX && std::find(textures.begin(), textures.end(), state.desc.texture) == textures.end())
                    textures.push_back(state.desc.texture);
            }
            ctx.addPassTextures(commandBuffer, textures.data(), static_cast<uint32_t>(textures.size()));
        }
        // The count is the command's own instance count, capped at 1: an empty list draws nothing. (lavapipe also loses a
        // plain indirect draw of arguments a compute pass wrote.) Tier B has no count: the command draws its instances.
        // A record ends with its DrawInfo (RenderContext::getIndirectDrawStride).
        const uint32_t drawStride = ctx.getIndirectDrawStride();
        const uint64_t command = offsetof(gfx::ParticleDraws, draws) + list * drawStride;
        const uint64_t count = command + drawStride - sizeof(gfx::DrawInfo) + offsetof(gfx::DrawInfo, instanceCount);
        if (ctx.hasIndirectDrawCount())
            ctx.drawIndexedIndirectCount(commandBuffer, view.particleDraws[frame], command, view.particleDraws[frame], count, 1, drawStride);
        else
            ctx.drawIndexedIndirect(commandBuffer, view.particleDraws[frame], static_cast<uint32_t>(command), 1, drawStride);
        endGpuTimer(commandBuffer, timer);
    }

    // In the Transparent pass, before the composite: the pass's rendering stops, the weighted particles go into the
    // weighted target over what the last draw pass left there (drawWeighted), against the depth, and the pass goes on.
    // They need the depth copy, which exists only after the last draw pass.
    void Renderer::drawWeightedParticles(uint32_t viewIndex)
    {
        const SceneView &view = gpuScene->views[viewIndex];
        const auto list = static_cast<uint32_t>(ParticleBlend::WEIGHTED);
        if (!(view.ready || view.particlesOnly) || !view.drawParticles || !view.particleLists[list] || !view.drawWeighted)
            return;
        const auto frame = static_cast<uint32_t>(frameCount);
        const auto commandBuffer = frameResources[frame].commandBuffer;
        const RenderTarget &sceneTarget = ctx.getRenderTarget(view.renderTarget);
        const RenderTarget &weighted = ctx.getRenderTarget(view.weightedTarget);
        const RenderTargetAttachments &sceneAttachments = sceneTarget.attachments[frame];
        const RenderTargetAttachments &weightedAttachments = weighted.attachments[frame];
        ctx.endRendering(commandBuffer);
        for (uint32_t i = 0; i < weighted.colorCount; ++i)
            ctx.transitionImageLayout(commandBuffer, weightedAttachments.color[i], TextureUsage::COLOR_ATTACHMENT, false);
        ctx.beginRendering(commandBuffer, weightedAttachments.color, weighted.colorCount, sceneAttachments.depth, glm::vec4(0.0f), {.loadColor = true, .loadDepth = true, .storeDepth = true}, view.face);
        ctx.setViewport(commandBuffer, 0.0f, 0.0f, static_cast<float>(sceneTarget.width), static_cast<float>(sceneTarget.height));
        ctx.setScissor(commandBuffer, 0, 0, sceneTarget.width, sceneTarget.height);
        drawParticles(viewIndex, ParticleBlend::WEIGHTED);
        ctx.endRendering(commandBuffer);
        for (uint32_t i = 0; i < weighted.colorCount; ++i)
            ctx.transitionImageLayout(commandBuffer, weightedAttachments.color[i], TextureUsage::SAMPLED);
        ctx.beginRendering(commandBuffer, sceneAttachments.color, sceneTarget.colorCount, sceneAttachments.depth, sceneTarget.clearColor, {.loadColor = true, .loadDepth = true, .storeDepth = true},
                           view.face);
        ctx.setViewport(commandBuffer, 0.0f, 0.0f, static_cast<float>(sceneTarget.width), static_cast<float>(sceneTarget.height));
        ctx.setScissor(commandBuffer, 0, 0, sceneTarget.width, sceneTarget.height);
        ctx.setCullMode(commandBuffer, CullMode::NONE);
    }
}
