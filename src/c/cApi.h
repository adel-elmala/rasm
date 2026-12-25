// clang-format off
#pragma once

#include "rasm/rasm_c.h"
#include "rasm/pointCloudOctree.h"
#include "rasm/renderer.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace rasm::c
{
    // What rasm_create_pipeline made, by the pipeline's index: rasm_cmd_bind_pipeline checks it against the pass.
    struct PipelineInfo
    {
        uint8_t                         type            = 0;                    // rasm_pipeline_type + 1, 0 for none
        Format                          colors[MAX_COLOR_ATTACHMENTS] = {};     // a graphics pipeline's attachments
        Format                          depth           = Format::UNKNOWN;
        uint32_t                        samples         = 1;
    };

    // What rasm_create_buffer made, by the buffer's index: the commands check a buffer's use and size without a lookup
    // that copies its desc.
    struct BufferInfo
    {
        uint64_t                        generation      = 0;                    // 0: none
        BufferUsage                     usage           = BufferUsage::STORAGE;
        uint64_t                        size            = 0;
    };
}

struct rasm_renderer
{
                                        rasm_renderer() = default;
                                        rasm_renderer(const rasm_renderer&) = delete;
    rasm_renderer&                      operator=(const rasm_renderer&) = delete;
                                        ~rasm_renderer();                       // detaches its graphs while the renderer still lives

    rasm::Renderer*                     renderer        = nullptr;
    std::unique_ptr<rasm::Renderer>     owned;                                  // null for an engine's renderer
    std::vector<rasm_render_graph*>     graphs;                                 // the live graphs made on it
    std::vector<rasm::c::PipelineInfo>  pipelines;                              // by pipeline index
    std::vector<rasm::c::BufferInfo>    buffers;                                // by buffer index
    uint32_t                            recording       = 0;                    // inside a pass or UI callback's frame
    rasm_ui_callback                    uiCallback      = nullptr;
    void*                               uiUserData      = nullptr;
};

namespace rasm::c
{
    // Around the calls back into the application while a frame records: checkNotRecording refuses the calls that
    // would break the frame.
    struct Recording
    {
        rasm_renderer&                  renderer;
        explicit                        Recording(rasm_renderer& owner) : renderer(owner) { ++renderer.recording; }
                                        ~Recording() { --renderer.recording; }
                                        Recording(const Recording&) = delete;
        Recording&                      operator=(const Recording&) = delete;
    };
}

struct rasm_image
{
    rasm::ReadbackImage                 image;
};

struct rasm_camera_rig
{
    rasm::CameraRig                     rig;
};

struct rasm_camera_input_state
{
    rasm::CameraInputState              state;
};

struct rasm_font_atlas
{
    rasm::FontAtlas                     atlas;
};

// A mesh's built data (rasm_build_mesh, rasm_build_vector_mesh, rasm_build_point_cloud_chunk).
struct rasm_mesh_build
{
    rasm::MeshBuild build;
};

struct rasm_point_cloud_octree
{
    rasm::PointCloudOctree              octree;
};

namespace rasm::c
{

    // Every entry point calls it before it logs or creates: the log sink, and the shared library as the base folder.
    void                    initialize();
    // Logs as RASM does, which sets this thread's last error through the sink.
    void                    reportError(const char* function, const char* message);
    // In a catch (...) handler: logs the exception and gives its code.
    rasm_result             reportException(const char* function) noexcept;
    // Errors this thread logged so far, so a call can tell whether RASM refused it.
    uint64_t                getErrorCount();

    struct CallErrors
    {
        uint64_t            before          = getErrorCount();

        rasm_result         result() const  { return getErrorCount() == before ? RASM_OK : RASM_ERROR_FAILED; }
    };

    // A creation call's check of the caller's RASM_C_API_VERSION: the same major version, and a minor one no newer.
    rasm_result             checkVersion(uint32_t apiVersion, const char* function);
    Renderer*               getRenderer(rasm_renderer* renderer, const char* function);
    // The snprintf rule: writes what fits with its terminating zero, returns the full length.
    uint32_t                copyString(const std::string& text, char* buffer, uint32_t capacity);

    // A sized struct: source's first size bytes over target, which holds the defaults. Refuses null and a size under
    // minSize (the struct's size in version 1.0).
    bool                    readSized(const void* source, size_t minSize, void* target, size_t targetSize, const char* function, const char* name);
    // The other way: source's fields over target's, as far as target's size reaches; its size stays.
    bool                    writeSized(void* target, size_t minSize, const void* source, size_t sourceSize, const char* function, const char* name);
    // Fills target with defaults up to size, and sets its size.
    rasm_result             initSized(void* target, uint32_t size, size_t minSize, const void* defaults, size_t defaultsSize, const char* function, const char* name);

    // A handle as one uint64: generation << 32 | index. Generations start at 1 and stop at MAX_HANDLE_GENERATION, so a
    // valid handle is never 0 and always fits.
    inline uint64_t         packHandle(uint64_t index, uint64_t generation)
    {
        return index > UINT32_MAX || generation > UINT32_MAX || generation == 0 ? 0 : (generation << 32 | index);
    }
    inline uint64_t         unpackIndex(uint64_t id)        { return id & UINT32_MAX; }
    inline uint64_t         unpackGeneration(uint64_t id)   { return id >> 32; }

    inline SceneHandle      toCpp(rasm_scene h)             { return {unpackIndex(h.id), unpackGeneration(h.id)}; }
    inline EntityHandle     toCpp(rasm_entity h)            { return {unpackIndex(h.id), unpackGeneration(h.id)}; }
    inline MeshHandle       toCpp(rasm_mesh h)              { return {unpackIndex(h.id), unpackGeneration(h.id)}; }
    inline MaterialHandle   toCpp(rasm_material h)          { return {unpackIndex(h.id), unpackGeneration(h.id)}; }
    inline TextureHandle    toCpp(rasm_texture h)           { return {unpackIndex(h.id), unpackGeneration(h.id)}; }
    inline LightHandle      toCpp(rasm_light h)             { return {unpackIndex(h.id), unpackGeneration(h.id)}; }
    inline CameraHandle     toCpp(rasm_camera h)            { return {unpackIndex(h.id), unpackGeneration(h.id)}; }
    inline EnvironmentHandle toCpp(rasm_environment h)      { return {unpackIndex(h.id), unpackGeneration(h.id)}; }
    inline ReadbackHandle   toCpp(rasm_readback h)          { return {unpackIndex(h.id), unpackGeneration(h.id)}; }
    inline WindowHandle     toCpp(rasm_window h)            { return {unpackIndex(h.id), unpackGeneration(h.id)}; }
    inline RenderTargetHandle toCpp(rasm_render_target h)   { return {unpackIndex(h.id), unpackGeneration(h.id)}; }
    inline TileHandle       toCpp(rasm_tile h)              { return {unpackIndex(h.id), unpackGeneration(h.id)}; }
    inline FontHandle       toCpp(rasm_font h)              { return {unpackIndex(h.id), unpackGeneration(h.id)}; }
    inline PickHandle       toCpp(rasm_pick h)              { return {unpackIndex(h.id), unpackGeneration(h.id)}; }
    inline ExportHandle     toCpp(rasm_export h)            { return {unpackIndex(h.id), unpackGeneration(h.id)}; }
    inline BufferHandle     toCpp(rasm_buffer h)            { return {unpackIndex(h.id), unpackGeneration(h.id)}; }
    inline PipelineHandle   toCpp(rasm_pipeline h)          { return {unpackIndex(h.id), unpackGeneration(h.id)}; }
    inline ParticleEmitterHandle toCpp(rasm_particle_emitter h) { return {unpackIndex(h.id), unpackGeneration(h.id)}; }
    inline DecalHandle      toCpp(rasm_decal h)             { return {unpackIndex(h.id), unpackGeneration(h.id)}; }

    inline rasm_scene       toC(SceneHandle h)              { return {packHandle(h.index, h.generation)}; }
    inline rasm_entity      toC(EntityHandle h)             { return {packHandle(h.index, h.generation)}; }
    inline rasm_mesh        toC(MeshHandle h)               { return {packHandle(h.index, h.generation)}; }
    inline rasm_material    toC(MaterialHandle h)           { return {packHandle(h.index, h.generation)}; }
    inline rasm_texture     toC(TextureHandle h)            { return {packHandle(h.index, h.generation)}; }
    inline rasm_light       toC(LightHandle h)              { return {packHandle(h.index, h.generation)}; }
    inline rasm_camera      toC(CameraHandle h)             { return {packHandle(h.index, h.generation)}; }
    inline rasm_environment toC(EnvironmentHandle h)        { return {packHandle(h.index, h.generation)}; }
    inline rasm_readback    toC(ReadbackHandle h)           { return {packHandle(h.index, h.generation)}; }
    inline rasm_window      toC(WindowHandle h)             { return {packHandle(h.index, h.generation)}; }
    inline rasm_render_target toC(RenderTargetHandle h)     { return {packHandle(h.index, h.generation)}; }
    inline rasm_tile        toC(TileHandle h)               { return {packHandle(h.index, h.generation)}; }
    inline rasm_font        toC(FontHandle h)               { return {packHandle(h.index, h.generation)}; }
    inline rasm_pick        toC(PickHandle h)               { return {packHandle(h.index, h.generation)}; }
    inline rasm_export      toC(ExportHandle h)             { return {packHandle(h.index, h.generation)}; }
    inline rasm_buffer      toC(BufferHandle h)             { return {packHandle(h.index, h.generation)}; }
    inline rasm_pipeline    toC(PipelineHandle h)           { return {packHandle(h.index, h.generation)}; }
    inline rasm_particle_emitter toC(ParticleEmitterHandle h) { return {packHandle(h.index, h.generation)}; }
    inline rasm_decal       toC(DecalHandle h)              { return {packHandle(h.index, h.generation)}; }

    inline glm::vec2        toCpp(const rasm_vec2& v)       { return {v.x, v.y}; }
    inline glm::vec3        toCpp(const rasm_vec3& v)       { return {v.x, v.y, v.z}; }
    inline glm::vec4        toCpp(const rasm_vec4& v)       { return {v.x, v.y, v.z, v.w}; }
    inline rasm_vec2        toC(const glm::vec2& v)         { return {v.x, v.y}; }
    inline rasm_vec3        toC(const glm::vec3& v)         { return {v.x, v.y, v.z}; }
    inline rasm_vec4        toC(const glm::vec4& v)         { return {v.x, v.y, v.z, v.w}; }
    inline glm::dvec3       toCpp(const rasm_dvec3& v)      { return {v.x, v.y, v.z}; }
    inline rasm_dvec3       toC(const glm::dvec3& v)        { return {v.x, v.y, v.z}; }

    Transform               toCpp(const rasm_transform& transform);
    rasm_transform          toC(const Transform& transform);
    Transform               toCpp(const rasm_transform_d& transform);
    rasm_transform_d        toTransformD(const Transform& transform);
    // A double as a float and the double of what the float left over: float + remainder is the double again.
    rasm_vec3               toFloatPart(const glm::dvec3& v);
    rasm_dvec3              toRemainder(const glm::dvec3& v);
    bool                    checkFinite(const rasm_dvec3& v, const char* function, const char* name);
    // A 1.1 caller's update of a position split in a float and a double rest, which it cannot see: the float position,
    // or the exact one when the caller left the float part as a get gave it.
    rasm_dvec3              keepRemainder(const rasm_vec3& given, const rasm_vec3& current, const rasm_dvec3& currentRemainder);
    rasm_mat4               toC(const glm::mat4& matrix);
    NativeWindow            toCpp(const rasm_native_window& window);
    rasm_native_window      toC(const NativeWindow& window);
    RendererConfig          toCpp(const rasm_renderer_config& config);
    rasm_renderer_config    toC(const RendererConfig& config);
    CameraProjection        toCpp(const rasm_camera_projection& projection);
    rasm_camera_projection  toC(const CameraProjection& projection);
    Light                   toCpp(const rasm_light_desc& light);
    rasm_light_desc         toC(const Light& light);
    Material                toCpp(const rasm_material_desc& material, const Material& current);
    rasm_material_desc      toC(const Material& material);
    TerrainMaterial         toCpp(const rasm_terrain_material& terrain);
    rasm_terrain_material   toC(const TerrainMaterial& terrain);
    VectorMaterial          toCpp(const rasm_vector_material& vector);
    rasm_vector_material    toC(const VectorMaterial& vector);
    PointMaterial           toCpp(const rasm_point_material& points);
    rasm_point_material     toC(const PointMaterial& points);
    ScalarRange             toCpp(const rasm_scalar_range& range);
    rasm_scalar_range       toC(const ScalarRange& range);
    // A material desc's enums, its vector style's included.
    bool                    checkMaterialDesc(const rasm_material_desc& desc, const char* function);
    // A sized rasm_terrain_tile_desc, its defaults past the caller's size.
    bool                    readTerrainTileDesc(const rasm_terrain_tile_desc* desc, TerrainTileDesc& tile, const char* function);
    SceneEnvironment        toCpp(const rasm_scene_environment& environment);
    rasm_scene_environment  toC(const SceneEnvironment& environment);
    InputEvent              toCpp(const rasm_input_event& event);
    rasm_input_event        toC(const InputEvent& event);
    CameraInput             toCpp(const rasm_camera_input& input);
    rasm_camera_input       toC(const CameraInput& input);
    CameraController        toCpp(const rasm_camera_controller& controller);
    rasm_camera_controller  toC(const CameraController& controller);
    ViewRect                toCpp(const rasm_view_rect& rect);
    InputArea               toCpp(const rasm_input_area& area);
    rasm_input_area         toC(const InputArea& area);
    UiInputCapture          toCpp(const rasm_ui_input_capture& capture);
    rasm_ui_input_capture   toC(const UiInputCapture& capture);
    View                    toCpp(const rasm_view& view);
    rasm_view               toC(const View& view);
    rasm_window_info        toC(const Window& window);
    AnimationPlay           toCpp(const rasm_animation_play& play);
    rasm_animation_play     toC(const AnimationPlay& play);
    rasm_animation_loop     toC(AnimationLoop loop);
    AnimationLayer          toCpp(const rasm_animation_layer& layer);
    rasm_animation_layer    toC(const AnimationLayer& layer);
    rasm_animation_event_hit toC(const AnimationEventHit& hit);
    rasm_animation_state    toC(const AnimationState& state);
    rasm_frame_stats        toC(const FrameStats& stats);
    rasm_pool_stats         toC(const PoolStats& stats);
    rasm_load_stats         toC(const LoadStats& stats);

    // An orbit 5 units out for a trackball, 5 units a second for a free-fly camera; NONE until the caller picks one.
    rasm_camera_controller  getControllerDefaults();
    // The enum fields of an input event, a camera controller and a view.
    bool                    checkInputEvent(const rasm_input_event& event, const char* function);
    bool                    checkCameraController(const rasm_camera_controller& controller, const char* function);
    bool                    checkView(const rasm_view& view, const char* function);
    // A sized rasm_view array, each element the size of the first, into views (at most MAX_SCENE_VIEWS), with each
    // view's shadows read the same way.
    bool                    readViews(const rasm_view* views, uint32_t viewCount, View* converted, const char* function);
    rasm_shadow_desc        getShadowDescDefaults();
    // A sized rasm_shadow_desc with a light, its defaults past the caller's size, as the C++ desc.
    bool                    readShadowDesc(const rasm_shadow_desc* desc, ShadowDesc& shadow, const char* function, const char* name);

    // An enum value from the caller: false, with an error, when it is past the last constant.
    bool                    checkEnum(uint32_t value, uint32_t count, const char* function, const char* name);
    // The caller's config over the defaults, checked: false with the error reported when it cannot be used.
    bool                    readRendererConfig(const rasm_renderer_config* source, uint32_t apiVersion, rasm_renderer_config& config, const char* function, const char* name);
    // False, with an error, while the renderer records a frame and calls back (rasm_render_graph_execute's pass callbacks,
    // the UI callback): the call would start a frame, change a graph or free what the frame uses.
    bool                    checkNotRecording(const rasm_renderer* renderer, const char* function);
    // A sized rasm_render_target_desc, its defaults past the caller's size, as the C++ desc.
    bool                    readRenderTargetDesc(const rasm_render_target_desc* desc, RenderTargetDesc& target, const char* function);
    rasm_render_target_desc getRenderTargetDefaults();

    // A pointer the call needs: false, with an error, for NULL.
    bool                    checkPointer(const void* pointer, const char* function, const char* name);
    // A handle the call acts on: false, with an error, for 0, which names no object.
    bool                    checkHandle(uint64_t id, const char* function, const char* name);

    // The struct sizes of version 1.0: the smallest a caller may pass. They stay when fields are added.
    constexpr size_t        RENDERER_CONFIG_SIZE_1_0        = offsetof(rasm_renderer_config, anti_aliasing) + sizeof(rasm_anti_aliasing);
    constexpr size_t        ASSET_LOADER_CONFIG_SIZE_1_0    = offsetof(rasm_asset_loader_config, load_memory_budget) + sizeof(uint64_t);
    constexpr size_t        ENGINE_CONFIG_SIZE_1_0          = offsetof(rasm_engine_config, loader) + sizeof(void*);
    constexpr size_t        MATERIAL_DESC_SIZE_1_0          = offsetof(rasm_material_desc, alpha_cutoff) + sizeof(float);
    constexpr size_t        TEXTURE_DESC_SIZE_1_0           = offsetof(rasm_texture_desc, format) + sizeof(rasm_format);
    constexpr size_t        LIGHT_DESC_SIZE_1_0             = offsetof(rasm_light_desc, outer_cone_angle) + sizeof(float);
    constexpr size_t        LIGHT_DESC_SIZE_1_2             = offsetof(rasm_light_desc, position_d) + sizeof(rasm_dvec3);
    constexpr size_t        CAMERA_CONTROLLER_SIZE_1_2      = offsetof(rasm_camera_controller, free_fly_up) + sizeof(rasm_vec3);
    constexpr size_t        SCENE_ENVIRONMENT_SIZE_1_0      = offsetof(rasm_scene_environment, sky) + sizeof(rasm_bool);
    constexpr size_t        CAMERA_PROJECTION_SIZE_1_0      = offsetof(rasm_camera_projection, top) + sizeof(float);
    constexpr size_t        TERRAIN_TILE_DESC_SIZE_1_4      = offsetof(rasm_terrain_tile_desc, roughness) + sizeof(float);
    constexpr size_t        MESH_BUILD_OPTIONS_SIZE_1_5     = offsetof(rasm_mesh_build_options, meshlets) + sizeof(rasm_bool);
    constexpr size_t        LINE_SHAPE_SIZE_1_5             = offsetof(rasm_line_shape, miter_limit) + sizeof(float);
    constexpr size_t        VECTOR_PLACEMENT_SIZE_1_5       = offsetof(rasm_vector_placement, drape_heights) + sizeof(rasm_terrain_heights);
    // The structs of version 1.1.
    constexpr size_t        WINDOW_DESC_SIZE_1_1            = offsetof(rasm_window_desc, hidden) + sizeof(rasm_bool);
    constexpr size_t        WINDOW_INFO_SIZE_1_1            = offsetof(rasm_window_info, minimized) + sizeof(rasm_bool);
    constexpr size_t        INPUT_EVENT_SIZE_1_1            = offsetof(rasm_input_event, codepoint) + sizeof(uint32_t);
    constexpr size_t        CAMERA_INPUT_SIZE_1_1           = offsetof(rasm_camera_input, right) + sizeof(rasm_bool);
    constexpr size_t        CAMERA_CONTROLLER_SIZE_1_1      = offsetof(rasm_camera_controller, free_fly_look_sensitivity) + sizeof(float);
    constexpr size_t        VIEW_SIZE_1_1                   = offsetof(rasm_view, anti_aliasing) + sizeof(rasm_anti_aliasing);
    constexpr size_t        RENDER_TARGET_DESC_SIZE_1_1     = offsetof(rasm_render_target_desc, readable) + sizeof(rasm_bool);
    constexpr size_t        ANIMATION_PLAY_SIZE_1_1         = offsetof(rasm_animation_play, loop) + sizeof(rasm_bool);
    constexpr size_t        ANIMATION_LAYER_SIZE_1_24       = offsetof(rasm_animation_layer, mask_node) + sizeof(int32_t);
    constexpr size_t        PARTICLE_EMITTER_DESC_SIZE_1_26 = offsetof(rasm_particle_emitter_desc, stretch) + sizeof(float);
    constexpr size_t        DECAL_DESC_SIZE_1_27            = offsetof(rasm_decal_desc, priority) + sizeof(int32_t);
    constexpr size_t        ANIMATION_EVENT_HIT_SIZE_1_24   = offsetof(rasm_animation_event_hit, weight) + sizeof(float);
    constexpr size_t        ANIMATION_STATE_SIZE_1_24       = offsetof(rasm_animation_state, track_count) + sizeof(uint32_t);
    constexpr size_t        FRAME_STATS_SIZE_1_1            = offsetof(rasm_frame_stats, lights_dropped) + sizeof(uint32_t);
    constexpr size_t        POOL_STATS_SIZE_1_1             = offsetof(rasm_pool_stats, releases_waiting) + sizeof(uint32_t);
    constexpr size_t        LOAD_STATS_SIZE_1_1             = offsetof(rasm_load_stats, peak_decoded_bytes) + sizeof(uint64_t);
    // The structs of version 1.3.
    constexpr size_t        TILE_STREAMER_CONFIG_SIZE_1_3   = offsetof(rasm_tile_streamer_config, retry_failed_after) + sizeof(uint32_t);
    constexpr size_t        TILE_DESC_SIZE_1_3              = offsetof(rasm_tile_desc, estimated_bytes) + sizeof(uint64_t);
    constexpr size_t        TILE_CONTENT_SIZE_1_3           = offsetof(rasm_tile_content, texture_count) + sizeof(uint32_t);
    constexpr size_t        TILE_STREAMER_STATS_SIZE_1_3    = offsetof(rasm_tile_streamer_stats, total_drops) + sizeof(uint64_t);
    // The structs of version 1.6.
    constexpr size_t        FONT_LOAD_OPTIONS_SIZE_1_6      = offsetof(rasm_font_load_options, codepoint_count) + sizeof(uint32_t);
    constexpr size_t        LABEL_DESC_SIZE_1_6             = offsetof(rasm_label_desc, feature_id) + sizeof(uint32_t);
    // The structs of version 1.7.
    constexpr size_t        PICK_DESC_SIZE_1_7              = offsetof(rasm_pick_desc, skip) + sizeof(uint32_t);
    constexpr size_t        PICK_HIT_SIZE_1_7               = offsetof(rasm_pick_hit, distance) + sizeof(double);

    constexpr size_t        CAMERA_BUTTONS_SIZE_1_8         = offsetof(rasm_camera_buttons, shift_left) + sizeof(rasm_camera_drag);
    constexpr size_t        GRID_SIZE_1_8                   = offsetof(rasm_grid, fade_distance) + sizeof(float);

    constexpr size_t        POINT_CLOUD_CHUNK_DESC_SIZE_1_10 = offsetof(rasm_point_cloud_chunk_desc, count) + sizeof(uint32_t);

    constexpr size_t        POINT_CHUNK_LOD_SIZE_1_12       = offsetof(rasm_point_chunk_lod, finer) + 8 * sizeof(float);
    constexpr size_t        POINT_CLOUD_OCTREE_DESC_SIZE_1_12 = offsetof(rasm_point_cloud_octree_desc, max_node_points) + sizeof(uint32_t);
    constexpr size_t        POINT_CLOUD_NODE_SIZE_1_12      = offsetof(rasm_point_cloud_node, level) + sizeof(uint32_t);
    constexpr size_t        POINT_CLOUD_LOAD_OPTIONS_SIZE_1_12 = offsetof(rasm_point_cloud_load_options, z_up_to_y_up) + sizeof(rasm_bool);
    constexpr size_t        POINT_CLOUD_INFO_SIZE_1_12      = offsetof(rasm_point_cloud_info, compressed) + sizeof(rasm_bool);

    constexpr size_t        GLYPH_CHUNK_DESC_SIZE_1_14      = offsetof(rasm_glyph_chunk_desc, count) + sizeof(uint32_t);

    constexpr size_t        EXPORT_DESC_SIZE_1_16           = offsetof(rasm_export_desc, tile_size) + sizeof(uint32_t);
    constexpr size_t        EXPORT_PROGRESS_SIZE_1_16       = offsetof(rasm_export_progress, fraction) + sizeof(float);

    constexpr size_t        PASS_DESC_SIZE_1_17             = offsetof(rasm_pass_desc, user_data) + sizeof(void*);
    constexpr size_t        PASS_INFO_SIZE_1_17             = offsetof(rasm_pass_info, height) + sizeof(uint32_t);
    constexpr size_t        SHADOW_DESC_SIZE_1_17           = offsetof(rasm_shadow_desc, split_lambda) + sizeof(float);
    constexpr size_t        VIEW_OUTPUT_SIZE_1_17           = offsetof(rasm_view_output, window) + sizeof(rasm_window);
    constexpr size_t        BUFFER_DESC_SIZE_1_17           = offsetof(rasm_buffer_desc, staged) + sizeof(rasm_bool);
    constexpr size_t        PIPELINE_DESC_SIZE_1_17         = offsetof(rasm_pipeline_desc, topology) + sizeof(rasm_primitive_topology);

    constexpr size_t        INSPECTION_SIZE_1_18            = offsetof(rasm_inspection, entity) + sizeof(rasm_entity);

    constexpr size_t        SCENE_SAVE_OPTIONS_SIZE_1_22    = offsetof(rasm_scene_save_options, skip_unsaved) + sizeof(rasm_bool);

}

// Each entry point is a function try block that ends with one of these, so no exception crosses the C boundary.
#define RASM_C_CATCH(failValue)     catch (...) { rasm::c::reportException(__func__); return failValue; }
#define RASM_C_CATCH_VOID           catch (...) { rasm::c::reportException(__func__); }
#define RASM_C_CATCH_RESULT         catch (...) { return rasm::c::reportException(__func__); }
// clang-format on
