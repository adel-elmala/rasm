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
    rasm::Backend                       backend         = rasm::Backend::VULKAN;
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

    // The size of rasm_renderer_config in 2.0: what comes after it is optional.
    constexpr size_t        RENDERER_CONFIG_MIN_SIZE = offsetof(rasm_renderer_config, occlusion_min_draws);
    // And of rasm_view.
    constexpr size_t        VIEW_MIN_SIZE           = offsetof(rasm_view, ambient_occlusion);
    // And of rasm_shadow_desc.
    constexpr size_t        SHADOW_DESC_MIN_SIZE    = offsetof(rasm_shadow_desc, light_size);

    // A sized struct: source's first size bytes over target, which holds the defaults. Refuses null and a size under
    // minSize: the struct's size in version 2.0, so its sizeof until a field is added. A field that would land in the
    // struct's tail padding leaves the size as it is: put a padding word before it, which old programs never set.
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
    bool                    checkFinite(const rasm_dvec3& v, const char* function, const char* name);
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
    bool                    readRendererConfig(const rasm_renderer_config* source, rasm_renderer_config& config, const char* function, const char* name);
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


}

// Each entry point is a function try block that ends with one of these, so no exception crosses the C boundary.
#define RASM_C_CATCH(failValue)     catch (...) { rasm::c::reportException(__func__); return failValue; }
#define RASM_C_CATCH_VOID           catch (...) { rasm::c::reportException(__func__); }
#define RASM_C_CATCH_RESULT         catch (...) { return rasm::c::reportException(__func__); }
// clang-format on
