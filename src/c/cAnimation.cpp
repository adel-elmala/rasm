#include "c/cApi.h"

#include "rasm/animation.h"
#include "rasm/renderer.h"

#include <cstddef>
#include <string>
#include <vector>

using namespace rasm;

// NOLINTBEGIN(readability-identifier-naming): the parameters keep their names from rasm_c.h
rasm_result RASM_CALL rasm_animation_play_init(rasm_animation_play *play, uint32_t size)
try
{
    const rasm_animation_play defaults = c::toC(AnimationPlay{});
    return c::initSized(play, size, sizeof(rasm_animation_play), &defaults, sizeof(defaults), __func__, "play");
}
RASM_C_CATCH_RESULT

void RASM_CALL rasm_set_animation_time(rasm_renderer *renderer, double seconds)
try
{
    if (Renderer *r = c::getRenderer(renderer, __func__))
        r->setAnimationTime(seconds);
}
RASM_C_CATCH_VOID

double RASM_CALL rasm_get_animation_time(rasm_renderer *renderer)
try
{
    const Renderer *r = c::getRenderer(renderer, __func__);
    return r != nullptr ? r->getAnimationTime() : 0.0;
}
RASM_C_CATCH(0.0)

rasm_result RASM_CALL rasm_play_animation(rasm_renderer *renderer, rasm_entity entity, const rasm_animation_play *play)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    rasm_animation_play values = c::toC(AnimationPlay{});
    if (r == nullptr || !c::checkHandle(entity.id, __func__, "entity") || !c::readSized(play, sizeof(rasm_animation_play), &values, sizeof(values), __func__, "play"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->playAnimation(c::toCpp(entity), c::toCpp(values));
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_stop_animation(rasm_renderer *renderer, rasm_entity entity)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(entity.id, __func__, "entity"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->stopAnimation(c::toCpp(entity));
    return errors.result();
}
RASM_C_CATCH_RESULT

uint32_t RASM_CALL rasm_get_animation_count(rasm_renderer *renderer, rasm_mesh mesh)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    return r != nullptr ? static_cast<uint32_t>(r->getAnimations(c::toCpp(mesh)).size()) : 0;
}
RASM_C_CATCH(0)

uint32_t RASM_CALL rasm_get_animation_name(rasm_renderer *renderer, rasm_mesh mesh, uint32_t index, char *buffer, uint32_t capacity)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr)
        return c::copyString({}, buffer, capacity);
    const std::vector<AnimationClip> clips = r->getAnimations(c::toCpp(mesh));
    if (index >= clips.size())
    {
        c::reportError(__func__, ("index " + std::to_string(index) + " is past the mesh's " + std::to_string(clips.size()) + " clips.").c_str());
        return c::copyString({}, buffer, capacity);
    }
    return c::copyString(clips[index].name, buffer, capacity);
}
RASM_C_CATCH(0)

float RASM_CALL rasm_get_animation_duration(rasm_renderer *renderer, rasm_mesh mesh, uint32_t index)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr)
        return 0.0f;
    const std::vector<AnimationClip> clips = r->getAnimations(c::toCpp(mesh));
    if (index >= clips.size())
    {
        c::reportError(__func__, ("index " + std::to_string(index) + " is past the mesh's " + std::to_string(clips.size()) + " clips.").c_str());
        return 0.0f;
    }
    return clips[index].duration;
}
RASM_C_CATCH(0.0f)

int32_t RASM_CALL rasm_find_animation(rasm_renderer *renderer, rasm_mesh mesh, const char *name)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkPointer(name, __func__, "name"))
        return -1;
    return r->findAnimation(c::toCpp(mesh), name);
}
RASM_C_CATCH(-1)

rasm_result RASM_CALL rasm_set_morph_weights(rasm_renderer *renderer, rasm_entity entity, const float *weights, uint32_t count)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(entity.id, __func__, "entity") || (count > 0 && !c::checkPointer(weights, __func__, "weights")))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->setMorphWeights(c::toCpp(entity), weights, count);
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_clear_morph_weights(rasm_renderer *renderer, rasm_entity entity)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(entity.id, __func__, "entity"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->clearMorphWeights(c::toCpp(entity));
    return errors.result();
}
RASM_C_CATCH_RESULT

uint32_t RASM_CALL rasm_get_morph_target_count(rasm_renderer *renderer, rasm_mesh mesh)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    return r != nullptr ? static_cast<uint32_t>(r->getMorphTargetNames(c::toCpp(mesh)).size()) : 0;
}
RASM_C_CATCH(0)

uint32_t RASM_CALL rasm_get_morph_target_name(rasm_renderer *renderer, rasm_mesh mesh, uint32_t index, char *buffer, uint32_t capacity)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr)
        return c::copyString({}, buffer, capacity);
    const std::vector<std::string> names = r->getMorphTargetNames(c::toCpp(mesh));
    if (index >= names.size())
    {
        c::reportError(__func__, ("index " + std::to_string(index) + " is past the mesh's " + std::to_string(names.size()) + " morph targets.").c_str());
        return c::copyString({}, buffer, capacity);
    }
    return c::copyString(names[index], buffer, capacity);
}
RASM_C_CATCH(0)
rasm_result RASM_CALL rasm_animation_layer_init(rasm_animation_layer *layer, uint32_t size)
try
{
    const rasm_animation_layer defaults = c::toC(AnimationLayer{});
    return c::initSized(layer, size, sizeof(rasm_animation_layer), &defaults, sizeof(defaults), __func__, "layer");
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_stop_animation_layer(rasm_renderer *renderer, rasm_entity entity, uint32_t layer, float fade_time)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(entity.id, __func__, "entity"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->stopAnimationLayer(c::toCpp(entity), layer, fade_time);
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_set_animation_layer(rasm_renderer *renderer, rasm_entity entity, uint32_t layer, const rasm_animation_layer *desc)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    rasm_animation_layer values = c::toC(AnimationLayer{});
    if (r == nullptr || !c::checkHandle(entity.id, __func__, "entity") || !c::readSized(desc, sizeof(rasm_animation_layer), &values, sizeof(values), __func__, "desc"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->setAnimationLayer(c::toCpp(entity), layer, c::toCpp(values));
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_set_animation_speed(rasm_renderer *renderer, rasm_entity entity, uint32_t layer, float speed)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(entity.id, __func__, "entity"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->setAnimationSpeed(c::toCpp(entity), layer, speed);
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_seek_animation(rasm_renderer *renderer, rasm_entity entity, uint32_t layer, float clip_time)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(entity.id, __func__, "entity"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->seekAnimation(c::toCpp(entity), layer, clip_time);
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_set_animation_weight(rasm_renderer *renderer, rasm_entity entity, uint32_t layer, uint32_t clip, float weight, float fade_time)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(entity.id, __func__, "entity"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->setAnimationWeight(c::toCpp(entity), layer, clip, weight, fade_time);
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_get_animation_state(rasm_renderer *renderer, rasm_entity entity, uint32_t layer, rasm_animation_state *state)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(entity.id, __func__, "entity"))
        return RASM_ERROR_INVALID_ARGUMENT;
    AnimationState result;
    const bool found = r->getAnimationState(c::toCpp(entity), layer, result);
    const rasm_animation_state values = c::toC(result);
    if (!c::writeSized(state, sizeof(rasm_animation_state), &values, sizeof(values), __func__, "state"))
        return RASM_ERROR_INVALID_ARGUMENT;
    return found ? RASM_OK : RASM_ERROR_FAILED;
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_set_animation_events(rasm_renderer *renderer, rasm_mesh mesh, uint32_t clip, const rasm_animation_event *events, uint32_t count)
try
{
    static_assert(sizeof(rasm_animation_event) == sizeof(AnimationEvent) && offsetof(rasm_animation_event, id) == offsetof(AnimationEvent, id));
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || (count > 0 && !c::checkPointer(events, __func__, "events")))
        return RASM_ERROR_INVALID_ARGUMENT;
    std::vector<AnimationEvent> list(count);
    for (uint32_t i = 0; i < count; ++i)
        list[i] = {.time = events[i].time, .id = events[i].id};
    const c::CallErrors errors;
    r->setAnimationEvents(c::toCpp(mesh), clip, list.data(), count);
    return errors.result();
}
RASM_C_CATCH_RESULT

uint32_t RASM_CALL rasm_get_animation_event_count(rasm_renderer *renderer)
try
{
    const Renderer *r = c::getRenderer(renderer, __func__);
    uint32_t count = 0;
    if (r != nullptr)
        r->getAnimationEvents(count);
    return count;
}
RASM_C_CATCH(0)

rasm_result RASM_CALL rasm_get_animation_event(rasm_renderer *renderer, uint32_t index, rasm_animation_event_hit *hit)
try
{
    const Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr)
        return RASM_ERROR_INVALID_ARGUMENT;
    uint32_t count = 0;
    const AnimationEventHit *hits = r->getAnimationEvents(count);
    if (index >= count)
    {
        c::reportError(__func__, ("index " + std::to_string(index) + " is past the " + std::to_string(count) + " events of the last rasm_set_animation_time.").c_str());
        return RASM_ERROR_INVALID_ARGUMENT;
    }
    const rasm_animation_event_hit values = c::toC(hits[index]);
    return c::writeSized(hit, sizeof(rasm_animation_event_hit), &values, sizeof(values), __func__, "hit") ? RASM_OK : RASM_ERROR_INVALID_ARGUMENT;
}
RASM_C_CATCH_RESULT

uint32_t RASM_CALL rasm_get_animation_node_count(rasm_renderer *renderer, rasm_mesh mesh)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    return r != nullptr ? static_cast<uint32_t>(r->getAnimationNodeNames(c::toCpp(mesh)).size()) : 0;
}
RASM_C_CATCH(0)

uint32_t RASM_CALL rasm_get_animation_node_name(rasm_renderer *renderer, rasm_mesh mesh, uint32_t index, char *buffer, uint32_t capacity)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr)
        return c::copyString({}, buffer, capacity);
    const std::vector<std::string> names = r->getAnimationNodeNames(c::toCpp(mesh));
    if (index >= names.size())
    {
        c::reportError(__func__, ("index " + std::to_string(index) + " is past the mesh's " + std::to_string(names.size()) + " animation nodes.").c_str());
        return c::copyString({}, buffer, capacity);
    }
    return c::copyString(names[index], buffer, capacity);
}
RASM_C_CATCH(0)

int32_t RASM_CALL rasm_find_animation_node(rasm_renderer *renderer, rasm_mesh mesh, const char *name)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkPointer(name, __func__, "name"))
        return -1;
    return r->findAnimationNode(c::toCpp(mesh), name);
}
RASM_C_CATCH(-1)
rasm_result RASM_CALL rasm_attach_entity(rasm_renderer *renderer, rasm_entity child, rasm_entity parent, int32_t node)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(child.id, __func__, "child") || !c::checkHandle(parent.id, __func__, "parent"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    const bool attached = r->attachEntity(c::toCpp(child), c::toCpp(parent), node);
    return attached ? errors.result() : RASM_ERROR_FAILED;
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_detach_entity(rasm_renderer *renderer, rasm_entity child)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(child.id, __func__, "child"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->detachEntity(c::toCpp(child));
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_get_attachment(rasm_renderer *renderer, rasm_entity child, rasm_entity *parent, int32_t *node)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(child.id, __func__, "child") || !c::checkPointer(parent, __func__, "parent") || !c::checkPointer(node, __func__, "node"))
        return RASM_ERROR_INVALID_ARGUMENT;
    EntityHandle found;
    int32_t foundNode = -1;
    const bool attached = r->getAttachment(c::toCpp(child), found, foundNode);
    *parent = attached ? c::toC(found) : rasm_entity{0};
    *node = foundNode;
    return attached ? RASM_OK : RASM_ERROR_FAILED;
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_get_animation_node_transform(rasm_renderer *renderer, rasm_entity entity, int32_t node, rasm_dmat4 *world)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(entity.id, __func__, "entity") || !c::checkPointer(world, __func__, "world"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    glm::dmat4 matrix(1.0);
    if (!r->getAnimationNodeTransform(c::toCpp(entity), node, matrix))
        return RASM_ERROR_FAILED;
    for (int column = 0; column < 4; ++column)
    {
        for (int row = 0; row < 4; ++row)
            world->m[column * 4 + row] = matrix[column][row];
    }
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_set_root_motion(rasm_renderer *renderer, rasm_entity entity, int32_t node)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(entity.id, __func__, "entity"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->setRootMotion(c::toCpp(entity), node);
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_take_root_motion(rasm_renderer *renderer, rasm_entity entity, rasm_dvec3 *motion)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(entity.id, __func__, "entity") || !c::checkPointer(motion, __func__, "motion"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    const glm::dvec3 taken = r->takeRootMotion(c::toCpp(entity)).translation;
    *motion = {taken.x, taken.y, taken.z};
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_set_root_motion_with_turn(rasm_renderer *renderer, rasm_entity entity, int32_t node)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(entity.id, __func__, "entity"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->setRootMotion(c::toCpp(entity), node, true);
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_take_root_motion_with_turn(rasm_renderer *renderer, rasm_entity entity, rasm_dvec3 *motion, rasm_quat *turn)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(entity.id, __func__, "entity") || !c::checkPointer(motion, __func__, "motion") || !c::checkPointer(turn, __func__, "turn"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    const RootMotion taken = r->takeRootMotion(c::toCpp(entity));
    *motion = {taken.translation.x, taken.translation.y, taken.translation.z};
    *turn = {taken.turn.x, taken.turn.y, taken.turn.z, taken.turn.w};
    return errors.result();
}
RASM_C_CATCH_RESULT
// NOLINTEND(readability-identifier-naming)
