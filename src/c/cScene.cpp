#include "c/cApi.h"

#include "rasm/mesh.h"
#include "rasm/renderer.h"
#include "rasm/renderSpace.h"

#include <cstring>
#include <vector>

using namespace rasm;

// NOLINTBEGIN(readability-identifier-naming): the parameters keep their names from rasm_c.h

namespace
{
    // A perspective of 45 degrees with an infinite far plane, and a 2 x 2 orthographic box.
    rasm_camera_projection getProjectionDefaults()
    {
        return {.size = sizeof(rasm_camera_projection),
                .type = RASM_PROJECTION_TYPE_PERSPECTIVE,
                .fov_y = 45.0f,
                .aspect = 1.0f,
                .near_z = 0.1f,
                .far_z = 0.0f,
                .left = -1.0f,
                .right = 1.0f,
                .bottom = -1.0f,
                .top = 1.0f};
    }

    rasm_grid toC(const Grid &grid)
    {
        return {.size = sizeof(rasm_grid),
                .enabled = grid.enabled ? RASM_TRUE : RASM_FALSE,
                .origin = c::toC(grid.origin),
                .orientation = {grid.orientation.x, grid.orientation.y, grid.orientation.z, grid.orientation.w},
                .cell_size = grid.cellSize,
                .subdivisions = grid.subdivisions,
                .extent = c::toC(grid.extent),
                .minor_color = c::toC(grid.minorColor),
                .major_color = c::toC(grid.majorColor),
                .line_width = grid.lineWidth,
                .major_line_width = grid.majorLineWidth,
                .axes = grid.axes ? RASM_TRUE : RASM_FALSE,
                .x_axis_color = c::toC(grid.xAxisColor),
                .z_axis_color = c::toC(grid.zAxisColor),
                .fade_distance = grid.fadeDistance};
    }

    Grid toCpp(const rasm_grid &grid)
    {
        return {.enabled = grid.enabled != 0,
                .origin = c::toCpp(grid.origin),
                .orientation = glm::quat(grid.orientation.w, grid.orientation.x, grid.orientation.y, grid.orientation.z),
                .cellSize = grid.cell_size,
                .subdivisions = grid.subdivisions,
                .extent = c::toCpp(grid.extent),
                .minorColor = c::toCpp(grid.minor_color),
                .majorColor = c::toCpp(grid.major_color),
                .lineWidth = grid.line_width,
                .majorLineWidth = grid.major_line_width,
                .axes = grid.axes != 0,
                .xAxisColor = c::toCpp(grid.x_axis_color),
                .zAxisColor = c::toCpp(grid.z_axis_color),
                .fadeDistance = grid.fade_distance};
    }

    rasm_ambient_occlusion toC(const AmbientOcclusion &occlusion)
    {
        return {.size = sizeof(rasm_ambient_occlusion), .radius = occlusion.radius, .strength = occlusion.strength};
    }

    rasm_environment_shadows toC(const EnvironmentShadows &shadows)
    {
        return {.size = sizeof(rasm_environment_shadows), .distance = shadows.distance, .strength = shadows.strength};
    }

    rasm_section_fill toC(const SectionFill &fill)
    {
        return {.size = sizeof(rasm_section_fill),
                .enabled = fill.enabled ? RASM_TRUE : RASM_FALSE,
                .hatch_color = {fill.hatchColor.r, fill.hatchColor.g, fill.hatchColor.b, fill.hatchColor.a},
                .hatch_spacing = fill.hatchSpacing,
                .hatch_width = fill.hatchWidth};
    }

    rasm_auto_exposure toC(const AutoExposure &settings)
    {
        return {.size = sizeof(rasm_auto_exposure),
                .enabled = settings.enabled ? RASM_TRUE : RASM_FALSE,
                .minimum = settings.minimum,
                .maximum = settings.maximum,
                .brighten_seconds = settings.brightenSeconds,
                .darken_seconds = settings.darkenSeconds};
    }

    rasm_sky toC(const SkyDesc &desc)
    {
        return {.size = sizeof(rasm_sky),
                .sun_direction = {desc.sunDirection.x, desc.sunDirection.y, desc.sunDirection.z},
                .sun_intensity = desc.sunIntensity,
                .altitude = desc.altitude,
                .haze = desc.haze,
                .ground_color = {desc.groundColor.x, desc.groundColor.y, desc.groundColor.z},
                .sun_disk = desc.sunDisk ? RASM_TRUE : RASM_FALSE};
    }

    SkyDesc toCpp(const rasm_sky &sky)
    {
        return {.sunDirection = {sky.sun_direction.x, sky.sun_direction.y, sky.sun_direction.z},
                .sunIntensity = sky.sun_intensity,
                .altitude = sky.altitude,
                .haze = sky.haze,
                .groundColor = {sky.ground_color.x, sky.ground_color.y, sky.ground_color.z},
                .sunDisk = sky.sun_disk != 0};
    }

    rasm_scene_fog toC(const SceneFog &fog)
    {
        return {.size = sizeof(rasm_scene_fog),
                .enabled = fog.enabled ? RASM_TRUE : RASM_FALSE,
                .visibility = fog.visibility,
                .scale_height = fog.scaleHeight,
                .base_height = fog.baseHeight,
                .color = {fog.color.x, fog.color.y, fog.color.z},
                .from_sky = fog.fromSky ? RASM_TRUE : RASM_FALSE,
                .sky_amount = fog.skyAmount};
    }

    SceneFog toCpp(const rasm_scene_fog &fog)
    {
        return {.enabled = fog.enabled != 0,
                .visibility = fog.visibility,
                .scaleHeight = fog.scale_height,
                .baseHeight = fog.base_height,
                .color = {fog.color.x, fog.color.y, fog.color.z},
                .fromSky = fog.from_sky != 0,
                .skyAmount = fog.sky_amount};
    }

    // False with an error for a null pointer or a size this version does not know.
    bool readSky(const rasm_sky *sky, SkyDesc &desc, const char *function)
    {
        rasm_sky values = toC(SkyDesc{});
        if (!c::checkPointer(sky, function, "sky") || !c::readSized(sky, sizeof(rasm_sky), &values, sizeof(values), function, "sky"))
            return false;
        desc = toCpp(values);
        return true;
    }
}

rasm_result RASM_CALL rasm_grid_init(rasm_grid *grid, uint32_t size)
try
{
    const rasm_grid defaults = toC(Grid{});
    return c::initSized(grid, size, sizeof(rasm_grid), &defaults, sizeof(defaults), __func__, "grid");
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_set_camera_grid(rasm_renderer *renderer, rasm_camera camera, const rasm_grid *grid)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    rasm_grid values = toC(Grid{});
    if (r == nullptr || !c::checkHandle(camera.id, __func__, "camera") || !c::checkPointer(grid, __func__, "grid") ||
        !c::readSized(grid, sizeof(rasm_grid), &values, sizeof(values), __func__, "grid"))
        return RASM_ERROR_INVALID_ARGUMENT;
    return r->setCameraGrid(c::toCpp(camera), toCpp(values)) ? RASM_OK : RASM_ERROR_INVALID_ARGUMENT;
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_get_camera_grid(rasm_renderer *renderer, rasm_camera camera, rasm_grid *grid)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(camera.id, __func__, "camera"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    const rasm_grid values = toC(r->getCameraGrid(c::toCpp(camera)));
    if (errors.result() != RASM_OK)
        return errors.result();
    return c::writeSized(grid, sizeof(rasm_grid), &values, sizeof(values), __func__, "grid") ? RASM_OK : RASM_ERROR_INVALID_ARGUMENT;
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_set_camera_clip_planes(rasm_renderer *renderer, rasm_camera camera, const rasm_clip_plane *planes, uint32_t count)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(camera.id, __func__, "camera") || (count > 0 && !c::checkPointer(planes, __func__, "planes")))
        return RASM_ERROR_INVALID_ARGUMENT;
    ClipPlanes clip;
    clip.count = count; // more than MAX_CLIP_PLANES: setCameraClipPlanes says so
    for (uint32_t i = 0; i < count && i < MAX_CLIP_PLANES; ++i)
        clip.planes[i] = {.point = c::toCpp(planes[i].point), .normal = c::toCpp(planes[i].normal)};
    return r->setCameraClipPlanes(c::toCpp(camera), clip) ? RASM_OK : RASM_ERROR_INVALID_ARGUMENT;
}
RASM_C_CATCH_RESULT

uint32_t RASM_CALL rasm_get_camera_clip_planes(rasm_renderer *renderer, rasm_camera camera, rasm_clip_plane *planes, uint32_t capacity)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(camera.id, __func__, "camera") || (capacity > 0 && !c::checkPointer(planes, __func__, "planes")))
        return 0;
    const ClipPlanes clip = r->getCameraClipPlanes(c::toCpp(camera));
    for (uint32_t i = 0; i < clip.count && i < capacity; ++i)
        planes[i] = {.point = c::toC(clip.planes[i].point), .normal = c::toC(clip.planes[i].normal)};
    return clip.count;
}
RASM_C_CATCH(0)

rasm_result RASM_CALL rasm_make_clip_box(rasm_dvec3 center, rasm_dvec3 half_size, rasm_quat orientation, rasm_clip_plane planes[6])
try
{
    if (!c::checkPointer(planes, __func__, "planes"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const ClipPlanes clip = makeClipBox(c::toCpp(center), c::toCpp(half_size), glm::quat(orientation.w, orientation.x, orientation.y, orientation.z));
    for (uint32_t i = 0; i < clip.count; ++i)
        planes[i] = {.point = c::toC(clip.planes[i].point), .normal = c::toC(clip.planes[i].normal)};
    return RASM_OK;
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_texture_desc_init(rasm_texture_desc *desc, uint32_t size)
try
{
    const rasm_texture_desc defaults = {.size = sizeof(rasm_texture_desc), .format = RASM_FORMAT_R8G8B8A8_SRGB};
    return c::initSized(desc, size, sizeof(rasm_texture_desc), &defaults, sizeof(defaults), __func__, "desc");
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_light_desc_init(rasm_light_desc *desc, uint32_t size)
try
{
    const rasm_light_desc defaults = c::toC(Light{.type = LightType::DIRECTIONAL});
    return c::initSized(desc, size, sizeof(rasm_light_desc), &defaults, sizeof(defaults), __func__, "desc");
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_scene_environment_init(rasm_scene_environment *environment, uint32_t size)
try
{
    const rasm_scene_environment defaults = c::toC(SceneEnvironment{});
    return c::initSized(environment, size, sizeof(rasm_scene_environment), &defaults, sizeof(defaults), __func__, "environment");
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_camera_projection_init(rasm_camera_projection *projection, uint32_t size)
try
{
    const rasm_camera_projection defaults = getProjectionDefaults();
    return c::initSized(projection, size, sizeof(rasm_camera_projection), &defaults, sizeof(defaults), __func__, "projection");
}
RASM_C_CATCH_RESULT

rasm_scene RASM_CALL rasm_create_scene(rasm_renderer *renderer)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    return r != nullptr ? c::toC(r->createScene()) : rasm_scene{};
}
RASM_C_CATCH({})

rasm_result RASM_CALL rasm_destroy_scene(rasm_renderer *renderer, rasm_scene scene)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr)
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->destroyScene(c::toCpp(scene));
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_add_entity_to_scene(rasm_renderer *renderer, rasm_scene scene, rasm_entity entity)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr)
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->addEntityToScene(c::toCpp(scene), c::toCpp(entity));
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_remove_entity_from_scene(rasm_renderer *renderer, rasm_scene scene, rasm_entity entity)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr)
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->removeEntityFromScene(c::toCpp(scene), c::toCpp(entity));
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_add_camera_to_scene(rasm_renderer *renderer, rasm_scene scene, rasm_camera camera)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr)
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->addCameraToScene(c::toCpp(scene), c::toCpp(camera));
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_add_light_to_scene(rasm_renderer *renderer, rasm_scene scene, rasm_light light)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr)
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->addLightToScene(c::toCpp(scene), c::toCpp(light));
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_remove_light_from_scene(rasm_renderer *renderer, rasm_scene scene, rasm_light light)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr)
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->removeLightFromScene(c::toCpp(scene), c::toCpp(light));
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_set_scene_environment(rasm_renderer *renderer, rasm_scene scene, const rasm_scene_environment *environment)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    rasm_scene_environment values = c::toC(SceneEnvironment{});
    if (r == nullptr || !c::readSized(environment, sizeof(rasm_scene_environment), &values, sizeof(values), __func__, "environment"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->setSceneEnvironment(c::toCpp(scene), c::toCpp(values));
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_entity RASM_CALL rasm_create_entity(rasm_renderer *renderer, const char *name, rasm_mesh mesh, rasm_material material, const rasm_transform *transform)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr)
        return {};
    return c::toC(r->createEntity(name != nullptr ? name : "", c::toCpp(mesh), c::toCpp(material), transform != nullptr ? c::toCpp(*transform) : Transform{}));
}
RASM_C_CATCH({})

rasm_result RASM_CALL rasm_destroy_entity(rasm_renderer *renderer, rasm_entity entity)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr)
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->destroyEntity(c::toCpp(entity));
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_bool RASM_CALL rasm_is_entity_alive(rasm_renderer *renderer, rasm_entity entity)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    return r != nullptr && r->isAlive(c::toCpp(entity)) ? RASM_TRUE : RASM_FALSE;
}
RASM_C_CATCH(RASM_FALSE)

rasm_result RASM_CALL rasm_get_transform(rasm_renderer *renderer, rasm_entity entity, rasm_transform *transform)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(entity.id, __func__, "entity") || !c::checkPointer(transform, __func__, "transform"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    *transform = c::toC(r->getTransform(c::toCpp(entity)));
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_update_transform(rasm_renderer *renderer, rasm_entity entity, const rasm_transform *transform)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(entity.id, __func__, "entity") || !c::checkPointer(transform, __func__, "transform"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->updateTransform(c::toCpp(entity), c::toCpp(*transform));
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_mesh RASM_CALL rasm_create_mesh(rasm_renderer *renderer, const rasm_vertex *vertices, uint32_t vertex_count, const uint32_t *indices, uint32_t index_count, const uint32_t *colors)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || (vertex_count > 0 && !c::checkPointer(vertices, __func__, "vertices")) || (index_count > 0 && !c::checkPointer(indices, __func__, "indices")))
        return {};
    // The vectors createMesh takes, as a C++ caller builds them: rasm_vertex has Vertex's layout.
    std::vector<Vertex> meshVertices(vertex_count);
    if (vertex_count > 0)
        std::memcpy(meshVertices.data(), vertices, sizeof(Vertex) * vertex_count);
    std::vector<uint32_t> meshIndices(indices, indices + index_count);
    std::vector<uint32_t> meshColors;
    if (colors != nullptr)
        meshColors.assign(colors, colors + vertex_count);
    return c::toC(r->createMesh(std::move(meshVertices), std::move(meshIndices), std::move(meshColors)));
}
RASM_C_CATCH({})

rasm_result RASM_CALL rasm_destroy_mesh(rasm_renderer *renderer, rasm_mesh mesh)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr)
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->destroyMesh(c::toCpp(mesh));
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_bool RASM_CALL rasm_is_mesh_loaded(rasm_renderer *renderer, rasm_mesh mesh)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    return r != nullptr && r->isLoaded(c::toCpp(mesh)) ? RASM_TRUE : RASM_FALSE;
}
RASM_C_CATCH(RASM_FALSE)

uint32_t RASM_CALL rasm_pack_vertex_color(rasm_vec4 linear_color)
try
{
    return packVertexColor(c::toCpp(linear_color));
}
RASM_C_CATCH(0)

rasm_material RASM_CALL rasm_create_material(rasm_renderer *renderer, rasm_material_type type, const rasm_texture *textures, uint32_t texture_count, rasm_bool double_sided)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkEnum(type, RASM_MATERIAL_TYPE_GLYPHS + 1, __func__, "type") || (texture_count > 0 && !c::checkPointer(textures, __func__, "textures")))
        return {};
    std::vector<TextureHandle> slots(texture_count);
    for (uint32_t i = 0; i < texture_count; ++i)
        slots[i] = c::toCpp(textures[i]);
    return c::toC(r->createMaterial(static_cast<MaterialType>(type), std::move(slots), double_sided != 0));
}
RASM_C_CATCH({})

rasm_result RASM_CALL rasm_get_material(rasm_renderer *renderer, rasm_material material, rasm_material_desc *desc)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(material.id, __func__, "material"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    const rasm_material_desc values = c::toC(r->getMaterial(c::toCpp(material)));
    if (errors.result() != RASM_OK)
        return RASM_ERROR_FAILED;
    return c::writeSized(desc, sizeof(rasm_material_desc), &values, sizeof(values), __func__, "desc") ? RASM_OK : RASM_ERROR_INVALID_ARGUMENT;
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_update_material(rasm_renderer *renderer, rasm_material material, const rasm_material_desc *desc)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(material.id, __func__, "material"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    const Material current = r->getMaterial(c::toCpp(material));
    if (errors.result() != RASM_OK)
        return RASM_ERROR_FAILED;
    // A field past the caller's size keeps its current value.
    rasm_material_desc values = c::toC(current);
    if (!c::readSized(desc, sizeof(rasm_material_desc), &values, sizeof(values), __func__, "desc") || !c::checkMaterialDesc(values, __func__))
        return RASM_ERROR_INVALID_ARGUMENT;
    r->updateMaterial(c::toCpp(material), c::toCpp(values, current));
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_destroy_material(rasm_renderer *renderer, rasm_material material)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr)
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->destroyMaterial(c::toCpp(material));
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_texture RASM_CALL rasm_create_texture(rasm_renderer *renderer, const rasm_texture_desc *desc, const void *pixels)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    rasm_texture_desc values = {.format = RASM_FORMAT_R8G8B8A8_SRGB};
    if (r == nullptr || !c::readSized(desc, sizeof(rasm_texture_desc), &values, sizeof(values), __func__, "desc") || !c::checkPointer(pixels, __func__, "pixels"))
        return {};
    if (values.format != RASM_FORMAT_R8G8B8A8_SRGB && values.format != RASM_FORMAT_R8G8B8A8_UNORM && values.format != RASM_FORMAT_R16_UNORM && values.format != RASM_FORMAT_R32_SFLOAT)
    {
        c::reportError(__func__, "desc->format must be RASM_FORMAT_R8G8B8A8_SRGB (color), RASM_FORMAT_R8G8B8A8_UNORM (data), or RASM_FORMAT_R16_UNORM or RASM_FORMAT_R32_SFLOAT (heights, one level).");
        return {};
    }
    const TextureHandle texture = r->createTexture({.name = values.name != nullptr ? values.name : "", .width = values.width, .height = values.height, .format = static_cast<Format>(values.format)});
    if (!texture.isValid())
        return {};
    // The pixels go to the GPU with their mips made, as 21_renderer's texture does.
    if (!r->getRenderContext().fillTexture(texture, pixels))
    {
        r->destroyTexture(texture);
        return {};
    }
    return c::toC(texture);
}
RASM_C_CATCH({})

rasm_result RASM_CALL rasm_destroy_texture(rasm_renderer *renderer, rasm_texture texture)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr)
        return RASM_ERROR_INVALID_ARGUMENT;
    if (!c::checkNotRecording(renderer, __func__))
        return RASM_ERROR_FAILED;
    const c::CallErrors errors;
    r->destroyTexture(c::toCpp(texture));
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_bool RASM_CALL rasm_is_texture_loaded(rasm_renderer *renderer, rasm_texture texture)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    return r != nullptr && r->isLoaded(c::toCpp(texture)) ? RASM_TRUE : RASM_FALSE;
}
RASM_C_CATCH(RASM_FALSE)

rasm_light RASM_CALL rasm_create_light(rasm_renderer *renderer, const rasm_light_desc *desc)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    rasm_light_desc values = c::toC(Light{.type = LightType::DIRECTIONAL});
    if (r == nullptr || !c::readSized(desc, sizeof(rasm_light_desc), &values, sizeof(values), __func__, "desc") || !c::checkEnum(values.type, RASM_LIGHT_TYPE_SPOT + 1, __func__, "desc->type") ||
        !c::checkFinite(values.position, __func__, "desc->position"))
        return {};
    const Light light = c::toCpp(values);
    return c::toC(r->createLight(light.type, light.color, light.position, light.direction, light.intensity, light.range, light.innerConeAngle, light.outerConeAngle));
}
RASM_C_CATCH({})

rasm_result RASM_CALL rasm_get_light(rasm_renderer *renderer, rasm_light light, rasm_light_desc *desc)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(light.id, __func__, "light"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    const rasm_light_desc values = c::toC(r->getLight(c::toCpp(light)));
    if (errors.result() != RASM_OK)
        return RASM_ERROR_FAILED;
    return c::writeSized(desc, sizeof(rasm_light_desc), &values, sizeof(values), __func__, "desc") ? RASM_OK : RASM_ERROR_INVALID_ARGUMENT;
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_update_light(rasm_renderer *renderer, rasm_light light, const rasm_light_desc *desc)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(light.id, __func__, "light"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    rasm_light_desc values = c::toC(r->getLight(c::toCpp(light)));
    if (errors.result() != RASM_OK)
        return RASM_ERROR_FAILED;
    if (!c::readSized(desc, sizeof(rasm_light_desc), &values, sizeof(values), __func__, "desc") || !c::checkEnum(values.type, RASM_LIGHT_TYPE_SPOT + 1, __func__, "desc->type"))
        return RASM_ERROR_INVALID_ARGUMENT;
    if (!c::checkFinite(values.position, __func__, "desc->position"))
        return RASM_ERROR_INVALID_ARGUMENT;
    Light updated = c::toCpp(values);
    updated.handle = c::toCpp(light);
    r->updateLight(c::toCpp(light), updated);
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_destroy_light(rasm_renderer *renderer, rasm_light light)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr)
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->destroyLight(c::toCpp(light));
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_vec3 RASM_CALL rasm_to_render_position(rasm_dvec3 world_position, rasm_dvec3 origin)
try
{
    return c::toC(toRenderPosition(c::toCpp(world_position), c::toCpp(origin)));
}
RASM_C_CATCH({})

rasm_dvec3 RASM_CALL rasm_to_world_position(rasm_vec3 render_position, rasm_dvec3 origin)
try
{
    return c::toC(toWorldPosition(c::toCpp(render_position), c::toCpp(origin)));
}
RASM_C_CATCH({})

rasm_camera RASM_CALL rasm_create_camera(rasm_renderer *renderer, const rasm_camera_projection *projection, const rasm_transform *transform)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    rasm_camera_projection values = getProjectionDefaults();
    if (r == nullptr || !c::readSized(projection, sizeof(rasm_camera_projection), &values, sizeof(values), __func__, "projection") ||
        !c::checkEnum(values.type, RASM_PROJECTION_TYPE_ORTHOGRAPHIC + 1, __func__, "projection->type"))
        return {};
    return c::toC(r->createCamera(c::toCpp(values), transform != nullptr ? c::toCpp(*transform) : Transform{}));
}
RASM_C_CATCH({})

rasm_result RASM_CALL rasm_destroy_camera(rasm_renderer *renderer, rasm_camera camera)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr)
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->destroyCamera(c::toCpp(camera));
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_get_camera_transform(rasm_renderer *renderer, rasm_camera camera, rasm_transform *transform)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(camera.id, __func__, "camera") || !c::checkPointer(transform, __func__, "transform"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    *transform = c::toC(r->getCameraTransform(c::toCpp(camera)));
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_set_camera_transform(rasm_renderer *renderer, rasm_camera camera, const rasm_transform *transform)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(camera.id, __func__, "camera") || !c::checkPointer(transform, __func__, "transform"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->setCameraTransform(c::toCpp(camera), c::toCpp(*transform));
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_get_camera_projection(rasm_renderer *renderer, rasm_camera camera, rasm_camera_projection *projection)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(camera.id, __func__, "camera"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    const rasm_camera_projection values = c::toC(r->getCameraProjection(c::toCpp(camera)));
    if (errors.result() != RASM_OK)
        return RASM_ERROR_FAILED;
    return c::writeSized(projection, sizeof(rasm_camera_projection), &values, sizeof(values), __func__, "projection") ? RASM_OK : RASM_ERROR_INVALID_ARGUMENT;
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_set_camera_projection(rasm_renderer *renderer, rasm_camera camera, const rasm_camera_projection *projection)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(camera.id, __func__, "camera"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    // A field past the caller's size keeps its current value.
    rasm_camera_projection values = c::toC(r->getCameraProjection(c::toCpp(camera)));
    if (errors.result() != RASM_OK)
        return RASM_ERROR_FAILED;
    if (!c::readSized(projection, sizeof(rasm_camera_projection), &values, sizeof(values), __func__, "projection") ||
        !c::checkEnum(values.type, RASM_PROJECTION_TYPE_ORTHOGRAPHIC + 1, __func__, "projection->type"))
        return RASM_ERROR_INVALID_ARGUMENT;
    r->setCameraProjection(c::toCpp(camera), c::toCpp(values));
    return errors.result();
}
RASM_C_CATCH_RESULT

float RASM_CALL rasm_get_camera_exposure(rasm_renderer *renderer, rasm_camera camera)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    return r != nullptr ? r->getCameraExposure(c::toCpp(camera)) : 0.0f;
}
RASM_C_CATCH(0.0f)

rasm_result RASM_CALL rasm_set_camera_exposure(rasm_renderer *renderer, rasm_camera camera, float exposure)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(camera.id, __func__, "camera"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->setCameraExposure(c::toCpp(camera), exposure);
    return errors.result();
}
RASM_C_CATCH_RESULT

float RASM_CALL rasm_get_camera_bloom_strength(rasm_renderer *renderer, rasm_camera camera)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    return r != nullptr ? r->getCameraBloomStrength(c::toCpp(camera)) : 0.0f;
}
RASM_C_CATCH(0.0f)

rasm_result RASM_CALL rasm_set_camera_bloom_strength(rasm_renderer *renderer, rasm_camera camera, float strength)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(camera.id, __func__, "camera"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->setCameraBloomStrength(c::toCpp(camera), strength);
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_ambient_occlusion_init(rasm_ambient_occlusion *occlusion, uint32_t size)
try
{
    const rasm_ambient_occlusion defaults = toC(AmbientOcclusion{});
    return c::initSized(occlusion, size, sizeof(rasm_ambient_occlusion), &defaults, sizeof(defaults), __func__, "occlusion");
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_set_camera_ambient_occlusion(rasm_renderer *renderer, rasm_camera camera, const rasm_ambient_occlusion *occlusion)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    rasm_ambient_occlusion values = toC(AmbientOcclusion{});
    if (r == nullptr || !c::checkHandle(camera.id, __func__, "camera") || !c::checkPointer(occlusion, __func__, "occlusion") ||
        !c::readSized(occlusion, sizeof(rasm_ambient_occlusion), &values, sizeof(values), __func__, "occlusion"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->setCameraAmbientOcclusion(c::toCpp(camera), {.radius = values.radius, .strength = values.strength});
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_get_camera_ambient_occlusion(rasm_renderer *renderer, rasm_camera camera, rasm_ambient_occlusion *occlusion)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(camera.id, __func__, "camera"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    const rasm_ambient_occlusion values = toC(r->getCameraAmbientOcclusion(c::toCpp(camera)));
    if (errors.result() != RASM_OK)
        return errors.result();
    return c::writeSized(occlusion, sizeof(rasm_ambient_occlusion), &values, sizeof(values), __func__, "occlusion") ? RASM_OK : RASM_ERROR_INVALID_ARGUMENT;
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_environment_shadows_init(rasm_environment_shadows *shadows, uint32_t size)
try
{
    const rasm_environment_shadows defaults = toC(EnvironmentShadows{});
    return c::initSized(shadows, size, sizeof(rasm_environment_shadows), &defaults, sizeof(defaults), __func__, "shadows");
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_set_camera_environment_shadows(rasm_renderer *renderer, rasm_camera camera, const rasm_environment_shadows *shadows)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    rasm_environment_shadows values = toC(EnvironmentShadows{});
    if (r == nullptr || !c::checkHandle(camera.id, __func__, "camera") || !c::checkPointer(shadows, __func__, "shadows") ||
        !c::readSized(shadows, sizeof(rasm_environment_shadows), &values, sizeof(values), __func__, "shadows"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->setCameraEnvironmentShadows(c::toCpp(camera), {.distance = values.distance, .strength = values.strength});
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_get_camera_environment_shadows(rasm_renderer *renderer, rasm_camera camera, rasm_environment_shadows *shadows)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(camera.id, __func__, "camera"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    const rasm_environment_shadows values = toC(r->getCameraEnvironmentShadows(c::toCpp(camera)));
    if (errors.result() != RASM_OK)
        return errors.result();
    return c::writeSized(shadows, sizeof(rasm_environment_shadows), &values, sizeof(values), __func__, "shadows") ? RASM_OK : RASM_ERROR_INVALID_ARGUMENT;
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_section_fill_init(rasm_section_fill *fill, uint32_t size)
try
{
    const rasm_section_fill defaults = toC(SectionFill{});
    return c::initSized(fill, size, sizeof(rasm_section_fill), &defaults, sizeof(defaults), __func__, "fill");
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_set_camera_section_fill(rasm_renderer *renderer, rasm_camera camera, const rasm_section_fill *fill)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    rasm_section_fill values = toC(SectionFill{});
    if (r == nullptr || !c::checkHandle(camera.id, __func__, "camera") || !c::checkPointer(fill, __func__, "fill") ||
        !c::readSized(fill, sizeof(rasm_section_fill), &values, sizeof(values), __func__, "fill"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->setCameraSectionFill(c::toCpp(camera), {.enabled = values.enabled != 0,
                                               .hatchColor = glm::vec4(values.hatch_color.x, values.hatch_color.y, values.hatch_color.z, values.hatch_color.w),
                                               .hatchSpacing = values.hatch_spacing,
                                               .hatchWidth = values.hatch_width});
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_get_camera_section_fill(rasm_renderer *renderer, rasm_camera camera, rasm_section_fill *fill)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(camera.id, __func__, "camera"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    const rasm_section_fill values = toC(r->getCameraSectionFill(c::toCpp(camera)));
    if (errors.result() != RASM_OK)
        return errors.result();
    return c::writeSized(fill, sizeof(rasm_section_fill), &values, sizeof(values), __func__, "fill") ? RASM_OK : RASM_ERROR_INVALID_ARGUMENT;
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_auto_exposure_init(rasm_auto_exposure *settings, uint32_t size)
try
{
    const rasm_auto_exposure defaults = toC(AutoExposure{});
    return c::initSized(settings, size, sizeof(rasm_auto_exposure), &defaults, sizeof(defaults), __func__, "settings");
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_set_camera_auto_exposure(rasm_renderer *renderer, rasm_camera camera, const rasm_auto_exposure *settings)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    rasm_auto_exposure values = toC(AutoExposure{});
    if (r == nullptr || !c::checkHandle(camera.id, __func__, "camera") || !c::checkPointer(settings, __func__, "settings") ||
        !c::readSized(settings, sizeof(rasm_auto_exposure), &values, sizeof(values), __func__, "settings"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->setCameraAutoExposure(c::toCpp(camera), {.enabled = values.enabled != 0,
                                                .minimum = values.minimum,
                                                .maximum = values.maximum,
                                                .brightenSeconds = values.brighten_seconds,
                                                .darkenSeconds = values.darken_seconds});
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_get_camera_auto_exposure(rasm_renderer *renderer, rasm_camera camera, rasm_auto_exposure *settings)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(camera.id, __func__, "camera"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    const rasm_auto_exposure values = toC(r->getCameraAutoExposure(c::toCpp(camera)));
    if (errors.result() != RASM_OK)
        return errors.result();
    return c::writeSized(settings, sizeof(rasm_auto_exposure), &values, sizeof(values), __func__, "settings") ? RASM_OK : RASM_ERROR_INVALID_ARGUMENT;
}
RASM_C_CATCH_RESULT

float RASM_CALL rasm_get_camera_shown_exposure(rasm_renderer *renderer, rasm_camera camera)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    return r != nullptr ? r->getCameraShownExposure(c::toCpp(camera)) : 0.0f;
}
RASM_C_CATCH(0.0f)
rasm_result RASM_CALL rasm_reset_camera_history(rasm_renderer *renderer, rasm_camera camera)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(camera.id, __func__, "camera"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->resetCameraHistory(c::toCpp(camera));
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_get_view_matrix(rasm_renderer *renderer, rasm_camera camera, rasm_mat4 *matrix)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(camera.id, __func__, "camera") || !c::checkPointer(matrix, __func__, "matrix"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    *matrix = c::toC(glm::mat4(r->getViewMatrix(c::toCpp(camera))));
    return errors.result();
}
RASM_C_CATCH_RESULT

// aspect 0 keeps the camera's own aspect ratio.
rasm_result RASM_CALL rasm_get_projection_matrix(rasm_renderer *renderer, rasm_camera camera, float aspect, rasm_mat4 *matrix)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(camera.id, __func__, "camera") || !c::checkPointer(matrix, __func__, "matrix"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    *matrix = c::toC(aspect > 0.0f ? r->getProjectionMatrix(c::toCpp(camera), aspect) : r->getProjectionMatrix(c::toCpp(camera)));
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_destroy_environment(rasm_renderer *renderer, rasm_environment environment)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr)
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->destroyEnvironment(c::toCpp(environment));
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_bool RASM_CALL rasm_is_environment_loaded(rasm_renderer *renderer, rasm_environment environment)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    return r != nullptr && r->isLoaded(c::toCpp(environment)) ? RASM_TRUE : RASM_FALSE;
}
RASM_C_CATCH(RASM_FALSE)

rasm_result RASM_CALL rasm_sky_init(rasm_sky *sky, uint32_t size)
try
{
    const rasm_sky defaults = toC(SkyDesc{});
    return c::initSized(sky, size, sizeof(rasm_sky), &defaults, sizeof(defaults), __func__, "sky");
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_create_sky(rasm_renderer *renderer, const rasm_sky *sky, rasm_environment *environment)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    SkyDesc desc;
    if (r == nullptr || !readSky(sky, desc, __func__) || !c::checkPointer(environment, __func__, "environment"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    *environment = c::toC(r->createSky(desc));
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_update_sky(rasm_renderer *renderer, rasm_environment environment, const rasm_sky *sky)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    SkyDesc desc;
    if (r == nullptr || !c::checkHandle(environment.id, __func__, "environment") || !readSky(sky, desc, __func__))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->updateSky(c::toCpp(environment), desc);
    return errors.result();
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_get_sky(rasm_renderer *renderer, rasm_environment environment, rasm_sky *sky)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkHandle(environment.id, __func__, "environment"))
        return RASM_ERROR_INVALID_ARGUMENT;
    SkyDesc desc;
    if (!r->getSky(c::toCpp(environment), desc))
        return RASM_ERROR_FAILED;
    const rasm_sky values = toC(desc);
    return c::writeSized(sky, sizeof(rasm_sky), &values, sizeof(values), __func__, "sky") ? RASM_OK : RASM_ERROR_INVALID_ARGUMENT;
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_get_sun_color(const rasm_sky *sky, rasm_vec3 *color)
try
{
    SkyDesc desc;
    if (!readSky(sky, desc, __func__) || !c::checkPointer(color, __func__, "color"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const glm::vec3 found = getSunColor(desc);
    *color = {found.x, found.y, found.z};
    return RASM_OK;
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_scene_fog_init(rasm_scene_fog *fog, uint32_t size)
try
{
    const rasm_scene_fog defaults = toC(SceneFog{});
    return c::initSized(fog, size, sizeof(rasm_scene_fog), &defaults, sizeof(defaults), __func__, "fog");
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_set_scene_fog(rasm_renderer *renderer, rasm_scene scene, const rasm_scene_fog *fog)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    rasm_scene_fog values = toC(SceneFog{});
    if (r == nullptr || !c::readSized(fog, sizeof(rasm_scene_fog), &values, sizeof(values), __func__, "fog"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    r->setSceneFog(c::toCpp(scene), toCpp(values));
    return errors.result();
}
RASM_C_CATCH_RESULT
// NOLINTEND(readability-identifier-naming)
