#include "c/cApi.h"

#include "rasm/particles.h"
#include "rasm/renderer.h"

#include <cstddef>

using namespace rasm;

namespace
{
    glm::vec2 toVec2(const rasm_vec2 &v)
    {
        return {v.x, v.y};
    }

    rasm_vec2 toC2(const glm::vec2 &v)
    {
        return {v.x, v.y};
    }

    rasm_vec3 toC3(const glm::vec3 &v)
    {
        return {v.x, v.y, v.z};
    }

    // The mesh pointers are the caller's (create, update) or the renderer's copy (get): rasm_vec3 and glm::vec3 are three
    // floats each.
    ParticleEmitterDesc toCpp(const rasm_particle_emitter_desc &desc)
    {
        static_assert(sizeof(rasm_vec3) == sizeof(glm::vec3));
        ParticleEmitterDesc out;
        out.transform = c::toCpp(desc.transform);
        out.parent = c::toCpp(desc.parent);
        out.node = desc.node;
        out.capacity = desc.capacity;
        out.seed = desc.seed;
        out.rate = desc.rate;
        out.burstCount = desc.burst_count;
        for (uint32_t i = 0; i < MAX_PARTICLE_BURSTS; ++i)
            out.bursts[i] = {.time = desc.bursts[i].time, .count = desc.bursts[i].count, .cycles = desc.bursts[i].cycles, .interval = desc.bursts[i].interval};
        out.shape = static_cast<ParticleShape>(desc.shape);
        out.shapeSize = c::toCpp(desc.shape_size);
        out.coneAngle = desc.cone_angle;
        out.meshPositions = reinterpret_cast<const glm::vec3 *>(desc.mesh_positions);
        out.meshVertexCount = desc.mesh_vertex_count;
        out.meshIndices = desc.mesh_indices;
        out.meshIndexCount = desc.mesh_index_count;
        out.speed = toVec2(desc.speed);
        out.lifetime = toVec2(desc.lifetime);
        out.size = toVec2(desc.particle_size);
        out.spin = toVec2(desc.spin);
        out.randomRotation = desc.random_rotation != RASM_FALSE;
        out.inheritVelocity = desc.inherit_velocity;
        out.gravity = c::toCpp(desc.gravity);
        out.drag = desc.drag;
        out.noiseStrength = desc.noise_strength;
        out.noiseScale = desc.noise_scale;
        out.noiseSpeed = desc.noise_speed;
        out.collision = static_cast<ParticleCollision>(desc.collision);
        out.bounce = desc.bounce;
        out.blend = static_cast<ParticleBlend>(desc.blend);
        out.texture = c::toCpp(desc.texture);
        out.flipbookColumns = desc.flipbook_columns;
        out.flipbookRows = desc.flipbook_rows;
        out.flipbookFrames = desc.flipbook_frames;
        out.flipbookFps = desc.flipbook_fps;
        out.colorCount = desc.color_count;
        for (uint32_t i = 0; i < MAX_PARTICLE_CURVE_KEYS; ++i)
        {
            const rasm_vec4 &color = desc.colors[i].color;
            out.colors[i] = {.time = desc.colors[i].time, .color = glm::vec4(color.x, color.y, color.z, color.w)};
            out.sizes[i] = {.time = desc.sizes[i].time, .size = desc.sizes[i].size};
        }
        out.sizeCount = desc.size_count;
        out.intensity = desc.intensity;
        out.softness = desc.softness;
        out.stretch = desc.stretch;
        return out;
    }

    rasm_particle_emitter_desc toC(const ParticleEmitterDesc &desc)
    {
        rasm_particle_emitter_desc out = {};
        out.size = sizeof(rasm_particle_emitter_desc);
        out.transform = c::toTransformD(desc.transform);
        out.parent = c::toC(desc.parent);
        out.node = desc.node;
        out.capacity = desc.capacity;
        out.seed = desc.seed;
        out.rate = desc.rate;
        out.burst_count = desc.burstCount;
        for (uint32_t i = 0; i < MAX_PARTICLE_BURSTS; ++i)
            out.bursts[i] = {.time = desc.bursts[i].time, .count = desc.bursts[i].count, .cycles = desc.bursts[i].cycles, .interval = desc.bursts[i].interval};
        out.shape = static_cast<rasm_particle_shape>(desc.shape);
        out.shape_size = toC3(desc.shapeSize);
        out.cone_angle = desc.coneAngle;
        out.mesh_positions = reinterpret_cast<const rasm_vec3 *>(desc.meshPositions);
        out.mesh_vertex_count = desc.meshVertexCount;
        out.mesh_indices = desc.meshIndices;
        out.mesh_index_count = desc.meshIndexCount;
        out.speed = toC2(desc.speed);
        out.lifetime = toC2(desc.lifetime);
        out.particle_size = toC2(desc.size);
        out.spin = toC2(desc.spin);
        out.random_rotation = desc.randomRotation ? RASM_TRUE : RASM_FALSE;
        out.inherit_velocity = desc.inheritVelocity;
        out.gravity = toC3(desc.gravity);
        out.drag = desc.drag;
        out.noise_strength = desc.noiseStrength;
        out.noise_scale = desc.noiseScale;
        out.noise_speed = desc.noiseSpeed;
        out.collision = static_cast<rasm_particle_collision>(desc.collision);
        out.bounce = desc.bounce;
        out.blend = static_cast<rasm_particle_blend>(desc.blend);
        out.texture = c::toC(desc.texture);
        out.flipbook_columns = desc.flipbookColumns;
        out.flipbook_rows = desc.flipbookRows;
        out.flipbook_frames = desc.flipbookFrames;
        out.flipbook_fps = desc.flipbookFps;
        out.color_count = desc.colorCount;
        for (uint32_t i = 0; i < MAX_PARTICLE_CURVE_KEYS; ++i)
        {
            const glm::vec4 &color = desc.colors[i].color;
            out.colors[i] = {.time = desc.colors[i].time, .color = {color.x, color.y, color.z, color.w}};
            out.sizes[i] = {.time = desc.sizes[i].time, .size = desc.sizes[i].size};
        }
        out.size_count = desc.sizeCount;
        out.intensity = desc.intensity;
        out.softness = desc.softness;
        out.stretch = desc.stretch;
        return out;
    }

    // A sized desc over the defaults, its enums checked.
    bool readDesc(const rasm_particle_emitter_desc *desc, ParticleEmitterDesc &out, const char *function)
    {
        rasm_particle_emitter_desc values = toC(ParticleEmitterDesc{});
        if (!c::readSized(desc, c::PARTICLE_EMITTER_DESC_SIZE_1_26, &values, sizeof(values), function, "desc") ||
            !c::checkEnum(values.shape, RASM_PARTICLE_SHAPE_MESH + 1, function, "desc->shape") || !c::checkEnum(values.blend, RASM_PARTICLE_BLEND_SORTED + 1, function, "desc->blend") ||
            !c::checkEnum(values.collision, RASM_PARTICLE_COLLISION_DIE + 1, function, "desc->collision"))
            return false;
        out = toCpp(values);
        return true;
    }
}

// NOLINTBEGIN(readability-identifier-naming): the parameters keep their names from rasm_c.h
extern "C"
{

    rasm_result RASM_CALL rasm_particle_emitter_desc_init(rasm_particle_emitter_desc *desc, uint32_t size)
    try
    {
        const rasm_particle_emitter_desc defaults = toC(ParticleEmitterDesc{});
        return c::initSized(desc, size, c::PARTICLE_EMITTER_DESC_SIZE_1_26, &defaults, sizeof(defaults), __func__, "desc");
    }
    RASM_C_CATCH_RESULT

    rasm_result RASM_CALL rasm_create_particle_emitter(rasm_renderer *renderer, rasm_scene scene, const rasm_particle_emitter_desc *desc, rasm_particle_emitter *emitter)
    try
    {
        Renderer *r = c::getRenderer(renderer, __func__);
        if (r == nullptr || !c::checkPointer(emitter, __func__, "emitter"))
            return RASM_ERROR_INVALID_ARGUMENT;
        *emitter = {0};
        ParticleEmitterDesc values;
        if (!c::checkHandle(scene.id, __func__, "scene") || !readDesc(desc, values, __func__))
            return RASM_ERROR_INVALID_ARGUMENT;
        const ParticleEmitterHandle created = r->createParticleEmitter(c::toCpp(scene), values);
        *emitter = c::toC(created);
        return created.isValid() ? RASM_OK : RASM_ERROR_FAILED;
    }
    RASM_C_CATCH_RESULT

    rasm_result RASM_CALL rasm_update_particle_emitter(rasm_renderer *renderer, rasm_particle_emitter emitter, const rasm_particle_emitter_desc *desc)
    try
    {
        Renderer *r = c::getRenderer(renderer, __func__);
        ParticleEmitterDesc values;
        if (r == nullptr || !c::checkHandle(emitter.id, __func__, "emitter") || !readDesc(desc, values, __func__))
            return RASM_ERROR_INVALID_ARGUMENT;
        return r->updateParticleEmitter(c::toCpp(emitter), values) ? RASM_OK : RASM_ERROR_FAILED;
    }
    RASM_C_CATCH_RESULT

    rasm_result RASM_CALL rasm_set_particle_emitter_transform(rasm_renderer *renderer, rasm_particle_emitter emitter, const rasm_transform_d *transform)
    try
    {
        Renderer *r = c::getRenderer(renderer, __func__);
        if (r == nullptr || !c::checkHandle(emitter.id, __func__, "emitter") || !c::checkPointer(transform, __func__, "transform"))
            return RASM_ERROR_INVALID_ARGUMENT;
        const c::CallErrors errors;
        r->setParticleEmitterTransform(c::toCpp(emitter), c::toCpp(*transform));
        return errors.result();
    }
    RASM_C_CATCH_RESULT

    rasm_result RASM_CALL rasm_get_particle_emitter(rasm_renderer *renderer, rasm_particle_emitter emitter, rasm_particle_emitter_desc *desc)
    try
    {
        Renderer *r = c::getRenderer(renderer, __func__);
        if (r == nullptr || !c::checkHandle(emitter.id, __func__, "emitter"))
            return RASM_ERROR_INVALID_ARGUMENT;
        ParticleEmitterDesc values;
        if (!r->getParticleEmitter(c::toCpp(emitter), values))
            return RASM_ERROR_FAILED;
        const rasm_particle_emitter_desc found = toC(values);
        return c::writeSized(desc, c::PARTICLE_EMITTER_DESC_SIZE_1_26, &found, sizeof(found), __func__, "desc") ? RASM_OK : RASM_ERROR_INVALID_ARGUMENT;
    }
    RASM_C_CATCH_RESULT

    rasm_result RASM_CALL rasm_destroy_particle_emitter(rasm_renderer *renderer, rasm_particle_emitter emitter)
    try
    {
        Renderer *r = c::getRenderer(renderer, __func__);
        if (r == nullptr || !c::checkHandle(emitter.id, __func__, "emitter"))
            return RASM_ERROR_INVALID_ARGUMENT;
        const c::CallErrors errors;
        r->destroyParticleEmitter(c::toCpp(emitter));
        return errors.result();
    }
    RASM_C_CATCH_RESULT

} // extern "C"
// NOLINTEND(readability-identifier-naming)
