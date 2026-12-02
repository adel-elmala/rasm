#include "c/cApi.h"

#include "rasm/assetLoader.h"
#include "rasm/engine.h"
#include "rasm/sceneFile.h"

#include <memory>

struct rasm_asset_loader
{
    rasm::AssetLoader *loader = nullptr;
    std::unique_ptr<rasm::AssetLoader> owned; // null for an engine's loader
};

// The C++ Engine with the C views of its renderer and loader, which live as long as it does.
struct rasm_engine
{
    explicit rasm_engine(const rasm::EngineConfig &config) : engine(config)
    {
        renderer.renderer = &engine;
        loader.loader = &engine.getAssetLoader();
    }

    rasm::Engine engine;
    rasm_renderer renderer;
    rasm_asset_loader loader;
};

using namespace rasm;

struct rasm_point_cloud
{
    PointCloudData data;
};

struct rasm_loaded_scene
{
    LoadedScene loaded;
};

namespace
{
    static_assert(RASM_POINT_CLOUD_SCALAR_NONE == static_cast<uint32_t>(PointCloudScalar::NONE));
    static_assert(RASM_POINT_CLOUD_SCALAR_INTENSITY == static_cast<uint32_t>(PointCloudScalar::INTENSITY));
    static_assert(RASM_POINT_CLOUD_SCALAR_CLASSIFICATION == static_cast<uint32_t>(PointCloudScalar::CLASSIFICATION));
    static_assert(RASM_POINT_CLOUD_SCALAR_ELEVATION == static_cast<uint32_t>(PointCloudScalar::ELEVATION));
    static_assert(RASM_POINT_CLOUD_SCALAR_GPS_TIME == static_cast<uint32_t>(PointCloudScalar::GPS_TIME));
    static_assert(RASM_POINT_CLOUD_SCALAR_RETURN_NUMBER == static_cast<uint32_t>(PointCloudScalar::RETURN_NUMBER));
}

// NOLINTBEGIN(readability-identifier-naming): the parameters keep their names from rasm_c.h

namespace
{
    AssetLoaderConfig toCpp(const rasm_asset_loader_config &config)
    {
        return {.assetRoot = config.asset_root != nullptr ? config.asset_root : "",
                .loadThreads = config.load_threads,
                .loadMemoryBudget = config.load_memory_budget,
                .cookedRoot = config.cooked_root != nullptr ? config.cooked_root : "",
                .cookedOnly = config.cooked_only != RASM_FALSE};
    }

    rasm_asset_loader_config getLoaderDefaults()
    {
        const AssetLoaderConfig defaults;
        return {.size = sizeof(rasm_asset_loader_config),
                .asset_root = nullptr,
                .load_threads = defaults.loadThreads,
                .load_memory_budget = defaults.loadMemoryBudget,
                .cooked_root = nullptr,
                .cooked_only = defaults.cookedOnly ? RASM_TRUE : RASM_FALSE};
    }

    AssetLoader *getLoader(rasm_asset_loader *loader, const char *function)
    {
        if (loader == nullptr || loader->loader == nullptr)
        {
            c::reportError(function, "loader is NULL.");
            return nullptr;
        }
        return loader->loader;
    }

    rasm_font_load_options toC(const FontLoadOptions &options)
    {
        return {.size = sizeof(rasm_font_load_options),
                .em_size = options.emSize,
                .distance_range = options.distanceRange,
                .codepoints = options.codepoints,
                .codepoint_count = options.codepointCount};
    }

    // The options a font call reads, from its sized struct or the defaults.
    bool readFontOptions(const rasm_font_load_options *options, FontLoadOptions &result, const char *function)
    {
        rasm_font_load_options values = toC(FontLoadOptions{});
        if (options != nullptr && !c::readSized(options, c::FONT_LOAD_OPTIONS_SIZE_1_6, &values, sizeof(values), function, "options"))
            return false;
        if (values.codepoint_count > 0 && !c::checkPointer(values.codepoints, function, "options->codepoints"))
            return false;
        result = {.emSize = values.em_size, .distanceRange = values.distance_range, .codepoints = values.codepoints, .codepointCount = values.codepoint_count};
        return true;
    }

    uint32_t copyHandles(const std::vector<EntityHandle> &handles, rasm_entity *out, uint32_t capacity)
    {
        for (uint32_t i = 0; out != nullptr && i < capacity && i < handles.size(); ++i)
            out[i] = c::toC(handles[i]);
        return static_cast<uint32_t>(handles.size());
    }

    uint32_t copyHandles(const std::vector<CameraHandle> &handles, rasm_camera *out, uint32_t capacity)
    {
        for (uint32_t i = 0; out != nullptr && i < capacity && i < handles.size(); ++i)
            out[i] = c::toC(handles[i]);
        return static_cast<uint32_t>(handles.size());
    }

    uint32_t copyHandles(const std::vector<DecalHandle> &handles, rasm_decal *out, uint32_t capacity)
    {
        for (uint32_t i = 0; out != nullptr && i < capacity && i < handles.size(); ++i)
            out[i] = c::toC(handles[i]);
        return static_cast<uint32_t>(handles.size());
    }

    uint32_t copyHandles(const std::vector<ParticleEmitterHandle> &handles, rasm_particle_emitter *out, uint32_t capacity)
    {
        for (uint32_t i = 0; out != nullptr && i < capacity && i < handles.size(); ++i)
            out[i] = c::toC(handles[i]);
        return static_cast<uint32_t>(handles.size());
    }

    uint32_t copyHandles(const std::vector<LightHandle> &handles, rasm_light *out, uint32_t capacity)
    {
        for (uint32_t i = 0; out != nullptr && i < capacity && i < handles.size(); ++i)
            out[i] = c::toC(handles[i]);
        return static_cast<uint32_t>(handles.size());
    }

    uint32_t copyHandles(const std::vector<MaterialHandle> &handles, rasm_material *out, uint32_t capacity)
    {
        for (uint32_t i = 0; out != nullptr && i < capacity && i < handles.size(); ++i)
            out[i] = c::toC(handles[i]);
        return static_cast<uint32_t>(handles.size());
    }

    uint32_t copyHandles(const std::vector<MeshHandle> &handles, rasm_mesh *out, uint32_t capacity)
    {
        for (uint32_t i = 0; out != nullptr && i < capacity && i < handles.size(); ++i)
            out[i] = c::toC(handles[i]);
        return static_cast<uint32_t>(handles.size());
    }

    uint32_t copyHandles(const std::vector<TextureHandle> &handles, rasm_texture *out, uint32_t capacity)
    {
        for (uint32_t i = 0; out != nullptr && i < capacity && i < handles.size(); ++i)
            out[i] = c::toC(handles[i]);
        return static_cast<uint32_t>(handles.size());
    }

    bool checkPath(const char *path, const char *function)
    {
        if (path != nullptr)
            return true;
        c::reportError(function, "path is NULL.");
        return false;
    }
}

rasm_result RASM_CALL rasm_asset_loader_config_init(rasm_asset_loader_config *config, uint32_t size)
try
{
    const rasm_asset_loader_config defaults = getLoaderDefaults();
    return c::initSized(config, size, c::ASSET_LOADER_CONFIG_SIZE_1_0, &defaults, sizeof(defaults), __func__, "config");
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_engine_config_init(rasm_engine_config *config, uint32_t size)
try
{
    const rasm_engine_config defaults = {.size = sizeof(rasm_engine_config), .platform = RASM_PLATFORM_TYPE_SDL};
    return c::initSized(config, size, c::ENGINE_CONFIG_SIZE_1_0, &defaults, sizeof(defaults), __func__, "config");
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_engine_create(uint32_t api_version, const rasm_engine_config *config, rasm_engine **engine)
try
{
    c::initialize();
    if (engine == nullptr)
    {
        c::reportError(__func__, "engine is NULL.");
        return RASM_ERROR_INVALID_ARGUMENT;
    }
    *engine = nullptr;
    const rasm_result version = c::checkVersion(api_version, __func__);
    if (version != RASM_OK)
        return version;
    rasm_engine_config values = {.platform = RASM_PLATFORM_TYPE_SDL};
    if (!c::readSized(config, c::ENGINE_CONFIG_SIZE_1_0, &values, sizeof(values), __func__, "config") || !c::checkEnum(values.platform, RASM_PLATFORM_TYPE_NATIVE + 1, __func__, "config->platform"))
        return RASM_ERROR_INVALID_ARGUMENT;
    if (values.renderer == nullptr)
    {
        c::reportError(__func__, "config->renderer is NULL: fill one with rasm_renderer_config_init.");
        return RASM_ERROR_INVALID_ARGUMENT;
    }
    rasm_renderer_config rendererValues = c::toC(RendererConfig{});
    rasm_asset_loader_config loaderValues = getLoaderDefaults();
    if (!c::readSized(values.renderer, c::RENDERER_CONFIG_SIZE_1_0, &rendererValues, sizeof(rendererValues), __func__, "config->renderer") || !c::checkRendererConfig(rendererValues, __func__) ||
        (values.loader != nullptr && !c::readSized(values.loader, c::ASSET_LOADER_CONFIG_SIZE_1_0, &loaderValues, sizeof(loaderValues), __func__, "config->loader")))
        return RASM_ERROR_INVALID_ARGUMENT;

    auto created = std::make_unique<rasm_engine>(toEngineConfig(c::toCpp(rendererValues), static_cast<PlatformType>(values.platform), toCpp(loaderValues)));
    if (!created->engine.running())
        return RASM_ERROR_FAILED;
    *engine = created.release();
    return RASM_OK;
}
RASM_C_CATCH_RESULT

void RASM_CALL rasm_engine_destroy(rasm_engine *engine)
try
{
    if (engine != nullptr && !c::checkNotRecording(&engine->renderer, __func__))
        return;
    delete engine;
}
RASM_C_CATCH_VOID

rasm_renderer *RASM_CALL rasm_engine_get_renderer(rasm_engine *engine)
try
{
    return engine != nullptr ? &engine->renderer : nullptr;
}
RASM_C_CATCH(nullptr)

rasm_asset_loader *RASM_CALL rasm_engine_get_asset_loader(rasm_engine *engine)
try
{
    return engine != nullptr ? &engine->loader : nullptr;
}
RASM_C_CATCH(nullptr)

rasm_result RASM_CALL rasm_asset_loader_create(rasm_renderer *renderer, const rasm_asset_loader_config *config, rasm_asset_loader **loader)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || loader == nullptr)
    {
        if (loader == nullptr)
            c::reportError(__func__, "loader is NULL.");
        return RASM_ERROR_INVALID_ARGUMENT;
    }
    *loader = nullptr;
    rasm_asset_loader_config values = getLoaderDefaults();
    if (config != nullptr && !c::readSized(config, c::ASSET_LOADER_CONFIG_SIZE_1_0, &values, sizeof(values), __func__, "config"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const c::CallErrors errors;
    auto created = std::make_unique<rasm_asset_loader>();
    created->owned = std::make_unique<AssetLoader>(*r, toCpp(values));
    created->loader = created->owned.get();
    // The constructor refuses a second loader of one renderer by logging.
    if (errors.result() != RASM_OK)
        return RASM_ERROR_FAILED;
    *loader = created.release();
    return RASM_OK;
}
RASM_C_CATCH_RESULT

void RASM_CALL rasm_asset_loader_destroy(rasm_asset_loader *loader)
try
{
    if (loader == nullptr)
        return;
    if (!loader->owned)
    {
        c::reportError(__func__, "this loader belongs to an engine: destroy the engine with rasm_engine_destroy.");
        return;
    }
    delete loader;
}
RASM_C_CATCH_VOID

rasm_mesh RASM_CALL rasm_asset_loader_load_mesh(rasm_asset_loader *loader, const char *path)
try
{
    AssetLoader *l = getLoader(loader, __func__);
    return l != nullptr && checkPath(path, __func__) ? c::toC(l->loadMesh(path)) : rasm_mesh{};
}
RASM_C_CATCH({})

rasm_mesh RASM_CALL rasm_asset_loader_load_gltf(rasm_asset_loader *loader, const char *path)
try
{
    AssetLoader *l = getLoader(loader, __func__);
    return l != nullptr && checkPath(path, __func__) ? c::toC(l->loadGLTF(path)) : rasm_mesh{};
}
RASM_C_CATCH({})

rasm_texture RASM_CALL rasm_asset_loader_load_texture(rasm_asset_loader *loader, const char *path, rasm_format format)
try
{
    AssetLoader *l = getLoader(loader, __func__);
    if (l == nullptr || !checkPath(path, __func__) || !c::checkEnum(format, RASM_FORMAT_R16G16_SFLOAT + 1, __func__, "format"))
        return {};
    return c::toC(l->loadTexture(path, static_cast<Format>(format)));
}
RASM_C_CATCH({})

rasm_environment RASM_CALL rasm_asset_loader_load_environment(rasm_asset_loader *loader, const char *path)
try
{
    AssetLoader *l = getLoader(loader, __func__);
    return l != nullptr && checkPath(path, __func__) ? c::toC(l->loadEnvironment(path)) : rasm_environment{};
}
RASM_C_CATCH({})

void RASM_CALL rasm_asset_loader_wait_for_loads(rasm_asset_loader *loader)
try
{
    if (AssetLoader *l = getLoader(loader, __func__))
        l->waitForLoads();
}
RASM_C_CATCH_VOID

uint32_t RASM_CALL rasm_asset_loader_resolve_asset_path(rasm_asset_loader *loader, const char *path, char *buffer, uint32_t capacity)
try
{
    AssetLoader *l = getLoader(loader, __func__);
    if (l == nullptr || !checkPath(path, __func__))
        return c::copyString({}, buffer, capacity);
    return c::copyString(l->resolveAssetPath(path), buffer, capacity);
}
RASM_C_CATCH(0)

rasm_result RASM_CALL rasm_asset_loader_get_load_stats(rasm_asset_loader *loader, rasm_load_stats *stats)
try
{
    AssetLoader *l = getLoader(loader, __func__);
    if (l == nullptr)
        return RASM_ERROR_INVALID_ARGUMENT;
    const rasm_load_stats values = c::toC(l->getLoadStats());
    return c::writeSized(stats, c::LOAD_STATS_SIZE_1_1, &values, sizeof(values), __func__, "stats") ? RASM_OK : RASM_ERROR_INVALID_ARGUMENT;
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_font_load_options_init(rasm_font_load_options *options, uint32_t size)
try
{
    const rasm_font_load_options defaults = toC(FontLoadOptions{});
    return c::initSized(options, size, c::FONT_LOAD_OPTIONS_SIZE_1_6, &defaults, sizeof(defaults), __func__, "options");
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_build_font_atlas(const void *data, uint64_t data_size, const rasm_font_load_options *options, rasm_font_atlas **atlas)
try
{
    FontLoadOptions fontOptions;
    if (!c::checkPointer(atlas, __func__, "atlas"))
        return RASM_ERROR_INVALID_ARGUMENT;
    *atlas = nullptr;
    if (!c::checkPointer(data, __func__, "data") || !readFontOptions(options, fontOptions, __func__))
        return RASM_ERROR_INVALID_ARGUMENT;
    auto made = std::make_unique<rasm_font_atlas>();
    if (!buildFontAtlas(static_cast<const uint8_t *>(data), static_cast<size_t>(data_size), fontOptions, made->atlas))
        return RASM_ERROR_FAILED;
    *atlas = made.release();
    return RASM_OK;
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_asset_loader_load_font(rasm_asset_loader *loader, const char *path, const rasm_font_load_options *options, rasm_font_atlas **atlas)
try
{
    FontLoadOptions fontOptions;
    if (!c::checkPointer(atlas, __func__, "atlas"))
        return RASM_ERROR_INVALID_ARGUMENT;
    *atlas = nullptr;
    AssetLoader *l = getLoader(loader, __func__);
    if (l == nullptr || !checkPath(path, __func__) || !readFontOptions(options, fontOptions, __func__))
        return RASM_ERROR_INVALID_ARGUMENT;
    auto made = std::make_unique<rasm_font_atlas>();
    if (!l->loadFont(path, made->atlas, fontOptions))
        return RASM_ERROR_FAILED;
    *atlas = made.release();
    return RASM_OK;
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_point_cloud_load_options_init(rasm_point_cloud_load_options *options, uint32_t size)
try
{
    const PointCloudLoadOptions cpp;
    const rasm_point_cloud_load_options defaults = {.size = sizeof(rasm_point_cloud_load_options), .scalar = static_cast<uint32_t>(cpp.scalar), .z_up_to_y_up = cpp.zUpToYUp ? RASM_TRUE : RASM_FALSE};
    return c::initSized(options, size, c::POINT_CLOUD_LOAD_OPTIONS_SIZE_1_12, &defaults, sizeof(defaults), __func__, "options");
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_asset_loader_load_point_cloud(rasm_asset_loader *loader, const char *path, const rasm_point_cloud_load_options *options, rasm_point_cloud **cloud)
try
{
    if (!c::checkPointer(cloud, __func__, "cloud"))
        return RASM_ERROR_INVALID_ARGUMENT;
    *cloud = nullptr;
    // NULL options: the defaults.
    const PointCloudLoadOptions cpp;
    rasm_point_cloud_load_options values = {.size = sizeof(rasm_point_cloud_load_options), .scalar = static_cast<uint32_t>(cpp.scalar), .z_up_to_y_up = cpp.zUpToYUp ? RASM_TRUE : RASM_FALSE};
    AssetLoader *l = getLoader(loader, __func__);
    if (l == nullptr || !checkPath(path, __func__) || (options != nullptr && !c::readSized(options, c::POINT_CLOUD_LOAD_OPTIONS_SIZE_1_12, &values, sizeof(values), __func__, "options")) ||
        !c::checkEnum(values.scalar, RASM_POINT_CLOUD_SCALAR_RETURN_NUMBER + 1, __func__, "options->scalar"))
        return RASM_ERROR_INVALID_ARGUMENT;
    auto made = std::make_unique<rasm_point_cloud>();
    if (!l->loadPointCloud(path, made->data, {.scalar = static_cast<PointCloudScalar>(values.scalar), .zUpToYUp = values.z_up_to_y_up != 0}))
        return RASM_ERROR_FAILED;
    *cloud = made.release();
    return RASM_OK;
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_get_point_cloud_info(const rasm_point_cloud *cloud, rasm_point_cloud_info *info)
try
{
    if (!c::checkPointer(cloud, __func__, "cloud"))
        return RASM_ERROR_INVALID_ARGUMENT;
    const PointCloudData &data = cloud->data;
    const rasm_point_cloud_info values = {.size = sizeof(rasm_point_cloud_info),
                                          .positions = reinterpret_cast<const rasm_dvec3 *>(data.positions.data()),
                                          .colors = data.colors.empty() ? nullptr : data.colors.data(),
                                          .scalars = data.scalars.empty() ? nullptr : data.scalars.data(),
                                          .count = static_cast<uint32_t>(data.positions.size()),
                                          .bounds_min = c::toC(data.boundsMin),
                                          .bounds_max = c::toC(data.boundsMax),
                                          .coordinate_system = data.coordinateSystem.c_str(),
                                          .point_format = data.pointFormat,
                                          .version_minor = data.versionMinor,
                                          .compressed = data.compressed ? RASM_TRUE : RASM_FALSE};
    return c::writeSized(info, c::POINT_CLOUD_INFO_SIZE_1_12, &values, sizeof(values), __func__, "info") ? RASM_OK : RASM_ERROR_INVALID_ARGUMENT;
}
RASM_C_CATCH_RESULT

void RASM_CALL rasm_point_cloud_destroy(rasm_point_cloud *cloud)
try
{
    delete cloud;
}
RASM_C_CATCH_VOID
rasm_result RASM_CALL rasm_scene_save_options_init(rasm_scene_save_options *options, uint32_t size)
try
{
    const rasm_scene_save_options defaults = {.size = sizeof(rasm_scene_save_options), .mesh_files = nullptr, .mesh_file_count = 0, .skip_unsaved = RASM_FALSE};
    return c::initSized(options, size, c::SCENE_SAVE_OPTIONS_SIZE_1_22, &defaults, sizeof(defaults), __func__, "options");
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_save_mesh_file(const char *path, const rasm_mesh_build *build)
try
{
    c::initialize();
    if (!checkPath(path, __func__) || !c::checkPointer(build, __func__, "build"))
        return RASM_ERROR_INVALID_ARGUMENT;
    return saveMeshFile(path, build->build) ? RASM_OK : RASM_ERROR_FAILED;
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_scene_save(rasm_renderer *renderer, rasm_asset_loader *loader, rasm_scene scene, const char *path, const rasm_scene_save_options *options)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    AssetLoader *l = getLoader(loader, __func__);
    if (r == nullptr || l == nullptr || !checkPath(path, __func__))
        return RASM_ERROR_INVALID_ARGUMENT;
    rasm_scene_save_options values = {.size = sizeof(rasm_scene_save_options), .mesh_files = nullptr, .mesh_file_count = 0, .skip_unsaved = RASM_FALSE};
    if (options != nullptr && !c::readSized(options, c::SCENE_SAVE_OPTIONS_SIZE_1_22, &values, sizeof(values), __func__, "options"))
        return RASM_ERROR_INVALID_ARGUMENT;
    if (values.mesh_file_count > 0 && !c::checkPointer(values.mesh_files, __func__, "options->mesh_files"))
        return RASM_ERROR_INVALID_ARGUMENT;
    std::vector<SceneMeshFile> meshFiles;
    for (uint32_t i = 0; i < values.mesh_file_count; ++i)
    {
        if (!c::checkPointer(values.mesh_files[i].path, __func__, "options->mesh_files[i].path"))
            return RASM_ERROR_INVALID_ARGUMENT;
        meshFiles.push_back({.mesh = c::toCpp(values.mesh_files[i].mesh), .path = values.mesh_files[i].path});
    }
    const SceneSaveOptions saveOptions = {.meshFiles = meshFiles.data(), .meshFileCount = static_cast<uint32_t>(meshFiles.size()), .skipUnsaved = values.skip_unsaved != RASM_FALSE};
    return saveScene(*r, *l, c::toCpp(scene), path, saveOptions) ? RASM_OK : RASM_ERROR_FAILED;
}
RASM_C_CATCH_RESULT

rasm_result RASM_CALL rasm_scene_load(rasm_renderer *renderer, rasm_asset_loader *loader, const char *path, rasm_loaded_scene **loaded)
try
{
    if (loaded == nullptr)
    {
        c::reportError(__func__, "loaded is NULL.");
        return RASM_ERROR_INVALID_ARGUMENT;
    }
    *loaded = nullptr;
    Renderer *r = c::getRenderer(renderer, __func__);
    AssetLoader *l = getLoader(loader, __func__);
    if (r == nullptr || l == nullptr || !checkPath(path, __func__))
        return RASM_ERROR_INVALID_ARGUMENT;
    auto created = std::make_unique<rasm_loaded_scene>();
    if (!loadScene(*r, *l, path, created->loaded))
        return RASM_ERROR_FAILED;
    *loaded = created.release();
    return RASM_OK;
}
RASM_C_CATCH_RESULT

rasm_scene RASM_CALL rasm_loaded_scene_get_scene(const rasm_loaded_scene *loaded)
try
{
    return c::checkPointer(loaded, __func__, "loaded") ? c::toC(loaded->loaded.scene) : rasm_scene{};
}
RASM_C_CATCH({})

uint32_t RASM_CALL rasm_loaded_scene_get_entities(const rasm_loaded_scene *loaded, rasm_entity *entities, uint32_t capacity)
try
{
    return c::checkPointer(loaded, __func__, "loaded") ? copyHandles(loaded->loaded.entities, entities, capacity) : 0;
}
RASM_C_CATCH(0)

uint32_t RASM_CALL rasm_loaded_scene_get_cameras(const rasm_loaded_scene *loaded, rasm_camera *cameras, uint32_t capacity)
try
{
    return c::checkPointer(loaded, __func__, "loaded") ? copyHandles(loaded->loaded.cameras, cameras, capacity) : 0;
}
RASM_C_CATCH(0)

uint32_t RASM_CALL rasm_loaded_scene_get_lights(const rasm_loaded_scene *loaded, rasm_light *lights, uint32_t capacity)
try
{
    return c::checkPointer(loaded, __func__, "loaded") ? copyHandles(loaded->loaded.lights, lights, capacity) : 0;
}
RASM_C_CATCH(0)

uint32_t RASM_CALL rasm_loaded_scene_get_emitters(const rasm_loaded_scene *loaded, rasm_particle_emitter *emitters, uint32_t capacity)
try
{
    return c::checkPointer(loaded, __func__, "loaded") ? copyHandles(loaded->loaded.emitters, emitters, capacity) : 0;
}
RASM_C_CATCH(0)

uint32_t RASM_CALL rasm_loaded_scene_get_decals(const rasm_loaded_scene *loaded, rasm_decal *decals, uint32_t capacity)
try
{
    return c::checkPointer(loaded, __func__, "loaded") ? copyHandles(loaded->loaded.decals, decals, capacity) : 0;
}
RASM_C_CATCH(0)

uint32_t RASM_CALL rasm_loaded_scene_get_materials(const rasm_loaded_scene *loaded, rasm_material *materials, uint32_t capacity)
try
{
    return c::checkPointer(loaded, __func__, "loaded") ? copyHandles(loaded->loaded.materials, materials, capacity) : 0;
}
RASM_C_CATCH(0)

uint32_t RASM_CALL rasm_loaded_scene_get_meshes(const rasm_loaded_scene *loaded, rasm_mesh *meshes, uint32_t capacity)
try
{
    return c::checkPointer(loaded, __func__, "loaded") ? copyHandles(loaded->loaded.meshes, meshes, capacity) : 0;
}
RASM_C_CATCH(0)

uint32_t RASM_CALL rasm_loaded_scene_get_textures(const rasm_loaded_scene *loaded, rasm_texture *textures, uint32_t capacity)
try
{
    return c::checkPointer(loaded, __func__, "loaded") ? copyHandles(loaded->loaded.textures, textures, capacity) : 0;
}
RASM_C_CATCH(0)

rasm_environment RASM_CALL rasm_loaded_scene_get_environment(const rasm_loaded_scene *loaded)
try
{
    return c::checkPointer(loaded, __func__, "loaded") ? c::toC(loaded->loaded.environment) : rasm_environment{};
}
RASM_C_CATCH({})

rasm_entity RASM_CALL rasm_loaded_scene_find_entity(const rasm_loaded_scene *loaded, const char *name)
try
{
    if (!c::checkPointer(loaded, __func__, "loaded") || !c::checkPointer(name, __func__, "name"))
        return {};
    return c::toC(findLoadedEntity(loaded->loaded, name));
}
RASM_C_CATCH({})

rasm_result RASM_CALL rasm_destroy_loaded_scene(rasm_renderer *renderer, rasm_loaded_scene *loaded)
try
{
    Renderer *r = c::getRenderer(renderer, __func__);
    if (r == nullptr || !c::checkPointer(loaded, __func__, "loaded"))
        return RASM_ERROR_INVALID_ARGUMENT;
    destroyLoadedScene(*r, loaded->loaded);
    return RASM_OK;
}
RASM_C_CATCH_RESULT

void RASM_CALL rasm_loaded_scene_destroy(rasm_loaded_scene *loaded)
try
{
    delete loaded;
}
RASM_C_CATCH_VOID
// NOLINTEND(readability-identifier-naming)
