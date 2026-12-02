#include "c/cApi.h"

#include "rasm/decal.h"
#include "rasm/renderer.h"

using namespace rasm;

namespace
{
    DecalDesc toCpp(const rasm_decal_desc &desc)
    {
        return {.position = c::toCpp(desc.position),
                .rotation = glm::quat(desc.rotation.w, desc.rotation.x, desc.rotation.y, desc.rotation.z),
                .halfExtents = c::toCpp(desc.half_extents),
                .albedo = c::toCpp(desc.albedo),
                .normal = c::toCpp(desc.normal),
                .orm = c::toCpp(desc.orm),
                .tint = c::toCpp(desc.tint),
                .opacity = desc.opacity,
                .normalStrength = desc.normal_strength,
                .ormStrength = desc.orm_strength,
                .angleFadeStart = desc.angle_fade_start,
                .angleFadeEnd = desc.angle_fade_end,
                .fadeStart = desc.fade_start,
                .fadeEnd = desc.fade_end,
                .priority = desc.priority};
    }

    rasm_decal_desc toC(const DecalDesc &desc)
    {
        return {.size = sizeof(rasm_decal_desc),
                .position = c::toC(desc.position),
                .rotation = {desc.rotation.x, desc.rotation.y, desc.rotation.z, desc.rotation.w},
                .half_extents = c::toC(desc.halfExtents),
                .albedo = c::toC(desc.albedo),
                .normal = c::toC(desc.normal),
                .orm = c::toC(desc.orm),
                .tint = c::toC(desc.tint),
                .opacity = desc.opacity,
                .normal_strength = desc.normalStrength,
                .orm_strength = desc.ormStrength,
                .angle_fade_start = desc.angleFadeStart,
                .angle_fade_end = desc.angleFadeEnd,
                .fade_start = desc.fadeStart,
                .fade_end = desc.fadeEnd,
                .priority = desc.priority};
    }

    bool readDesc(const rasm_decal_desc *desc, DecalDesc &out, const char *function)
    {
        rasm_decal_desc values = toC(DecalDesc{});
        if (!c::readSized(desc, c::DECAL_DESC_SIZE_1_27, &values, sizeof(values), function, "desc"))
            return false;
        out = toCpp(values);
        return true;
    }
}

// NOLINTBEGIN(readability-identifier-naming): the parameters keep their names from rasm_c.h
extern "C"
{

    rasm_result RASM_CALL rasm_decal_desc_init(rasm_decal_desc *desc, uint32_t size)
    try
    {
        const rasm_decal_desc defaults = toC(DecalDesc{});
        return c::initSized(desc, size, c::DECAL_DESC_SIZE_1_27, &defaults, sizeof(defaults), __func__, "desc");
    }
    RASM_C_CATCH_RESULT

    rasm_result RASM_CALL rasm_create_decal(rasm_renderer *renderer, rasm_scene scene, const rasm_decal_desc *desc, rasm_decal *decal)
    try
    {
        Renderer *r = c::getRenderer(renderer, __func__);
        if (r == nullptr || !c::checkPointer(decal, __func__, "decal"))
            return RASM_ERROR_INVALID_ARGUMENT;
        *decal = {0};
        DecalDesc values;
        if (!c::checkHandle(scene.id, __func__, "scene") || !readDesc(desc, values, __func__))
            return RASM_ERROR_INVALID_ARGUMENT;
        const DecalHandle created = r->createDecal(c::toCpp(scene), values);
        *decal = c::toC(created);
        return created.isValid() ? RASM_OK : RASM_ERROR_FAILED;
    }
    RASM_C_CATCH_RESULT

    rasm_result RASM_CALL rasm_update_decal(rasm_renderer *renderer, rasm_decal decal, const rasm_decal_desc *desc)
    try
    {
        Renderer *r = c::getRenderer(renderer, __func__);
        DecalDesc values;
        if (r == nullptr || !c::checkHandle(decal.id, __func__, "decal") || !readDesc(desc, values, __func__))
            return RASM_ERROR_INVALID_ARGUMENT;
        return r->updateDecal(c::toCpp(decal), values) ? RASM_OK : RASM_ERROR_FAILED;
    }
    RASM_C_CATCH_RESULT

    rasm_result RASM_CALL rasm_get_decal(rasm_renderer *renderer, rasm_decal decal, rasm_decal_desc *desc)
    try
    {
        Renderer *r = c::getRenderer(renderer, __func__);
        if (r == nullptr || !c::checkHandle(decal.id, __func__, "decal"))
            return RASM_ERROR_INVALID_ARGUMENT;
        DecalDesc values;
        if (!r->getDecal(c::toCpp(decal), values))
            return RASM_ERROR_FAILED;
        const rasm_decal_desc found = toC(values);
        return c::writeSized(desc, c::DECAL_DESC_SIZE_1_27, &found, sizeof(found), __func__, "desc") ? RASM_OK : RASM_ERROR_INVALID_ARGUMENT;
    }
    RASM_C_CATCH_RESULT

    rasm_result RASM_CALL rasm_destroy_decal(rasm_renderer *renderer, rasm_decal decal)
    try
    {
        Renderer *r = c::getRenderer(renderer, __func__);
        if (r == nullptr || !c::checkHandle(decal.id, __func__, "decal"))
            return RASM_ERROR_INVALID_ARGUMENT;
        const c::CallErrors errors;
        r->destroyDecal(c::toCpp(decal));
        return errors.result();
    }
    RASM_C_CATCH_RESULT

    rasm_result RASM_CALL rasm_set_receives_decals(rasm_renderer *renderer, rasm_entity entity, rasm_decal_receive receive)
    try
    {
        Renderer *r = c::getRenderer(renderer, __func__);
        if (r == nullptr || !c::checkHandle(entity.id, __func__, "entity") || !c::checkEnum(receive, RASM_DECAL_RECEIVE_OFF + 1, __func__, "receive"))
            return RASM_ERROR_INVALID_ARGUMENT;
        const c::CallErrors errors;
        r->setReceivesDecals(c::toCpp(entity), static_cast<DecalReceive>(receive));
        return errors.result();
    }
    RASM_C_CATCH_RESULT

    rasm_result RASM_CALL rasm_get_receives_decals(rasm_renderer *renderer, rasm_entity entity, rasm_bool *receives)
    try
    {
        Renderer *r = c::getRenderer(renderer, __func__);
        if (r == nullptr || !c::checkHandle(entity.id, __func__, "entity") || !c::checkPointer(receives, __func__, "receives"))
            return RASM_ERROR_INVALID_ARGUMENT;
        *receives = RASM_FALSE;
        if (!r->isAlive(c::toCpp(entity)))
            return RASM_ERROR_FAILED;
        *receives = r->receivesDecals(c::toCpp(entity)) ? RASM_TRUE : RASM_FALSE;
        return RASM_OK;
    }
    RASM_C_CATCH_RESULT

} // extern "C"
// NOLINTEND(readability-identifier-naming)
