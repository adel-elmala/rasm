// clang-format off
#pragma once

#include "rasm/types.h"
#include "rasm/assetLoader.h"
#include "rasm/camera.h"
#include "rasm/cameraInput.h"
#include "rasm/entity.h"
#include "rasm/export.h"
#include "rasm/scene.h"
#include "rasm/material.h"
#include "rasm/render/renderGraph.h"
#include "rasm/window.h"
#include "rasm/input.h"
#include "rasm/light.h"
#include "rasm/mesh.h"
#include "rasm/decal.h"
#include "rasm/sky.h"
#include "rasm/particles.h"
#include "rasm/picking.h"
#include "rasm/pointCloud.h"
#include "rasm/readback.h"
#include "rasm/terrain.h"
#include "rasm/text.h"
#include "rasm/tileStreamer.h"
#include "rasm/view.h"
#include "rasm/handle.h"
#include "rasm/render/renderContext.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct ImGuiContext;

namespace rasm
{

    class GeometryPool;
    struct SceneFiles;
    class LoadHooks;
    class Platform;
    struct InputState;
    class ViewGraph;
    class ShaderCompiler;
    struct GpuScene;
    struct GpuLights;
    struct GpuAnimation;
    struct GpuParticles;
    struct GpuDecals;
    struct ParticleEmitterState;
    struct AnimationTrack;
    struct AnimationLayerState;
    struct Environment;
    struct Environments;
    struct SceneDrawList;
    struct ShadowPasses;
    struct OcclusionTargets;
    struct FrameStatsCollector;
    struct StatsOverlay;
    struct GLTFRaw;
    struct Ui;
    struct Inspector;
    struct Readbacks;
    struct Picks;
    struct Exports;
    struct ExposureMeters;
    struct EnvironmentShadowGrids;
    struct SceneView;
    struct ExportJob;
    struct PickRequest;
    struct InspectEntry;
    struct TaaState;
    namespace gfx { struct SceneData; }

    constexpr uint32_t MAX_CAMERAS          = 32;
    constexpr uint32_t MAX_GPU_TIMERS       = 256;
    // Output formats the tone-map pass keeps pipelines for at once: the swapchain's and its view textures'.
    constexpr uint32_t MAX_TONE_MAP_FORMATS = 4;

    struct GpuTimer
    {
        std::string                 name;
        float                       milliseconds        = 0.0f;
    };

    struct FrameStats
    {
        float                       frameMs                     = 0.0f;     // the time from frame to frame: with vsync, the display's refresh interval
        float                       cpuWorkMs                   = 0.0f;     // frameMs less the CPU's waits for the GPU and the swapchain
        float                       cpuThreadMs                 = 0.0f;     // the CPU time the thread that runs the frames spent since the last frame: not its waits, not other threads' work
        float                       gpuFrameMs                  = 0.0f;
        float                       uploadGpuMs                 = 0.0f;     // GPU time of the upload copies that finished since the last frame, on their queues
        GpuTimer                    gpuTimers[MAX_GPU_TIMERS - 1];
        uint32_t                    gpuTimerCount               = 0;
        uint32_t                    draws                       = 0;
        uint32_t                    drawsVisible                = 0;
        uint64_t                    triangles                   = 0;
        uint64_t                    trianglesVisible            = 0;
        uint64_t                    trianglesVisibleLod0        = 0;
        uint64_t                    trianglesVisibleLod         = 0;    // the visible draws' triangles at their LOD, before meshlet culling
        uint32_t                    drawsPerLod[MAX_MESH_LODS]  = {};
        uint32_t                    meshletsVisible             = 0;    // meshlets drawn, in every view
        uint32_t                    meshletsCulled              = 0;    // meshlets of visible draws that the frustum, the normal cone or the Hi-Z culled
        uint32_t                    meshletDrawsWhole           = 0;    // draws past a view's RendererConfig::maxViewMeshlets, drawn whole
        uint32_t                    lightsGlobal                = 0;    // directional lights and lights without a range, at every pixel
        uint32_t                    lightsVisible               = 0;    // local lights in a view's frustum
        uint32_t                    lightsDropped               = 0;    // lights left out of a full cluster (MAX_CLUSTER_LIGHTS) or screen tile
        uint32_t                    glyphs                      = 0;
        uint32_t                    glyphsVisible               = 0;
        uint32_t                    decalsVisible               = 0;    // decals in a view's frustum and fade distance
        uint32_t                    decalsDropped               = 0;    // decals left out of a full cluster (MAX_CLUSTER_DECALS)
        VRAMStats                   memory                      = {};
    };

    // The renderer alone: the scene objects, the GPU scene and the frame, drawn into the application's windows
    // (RendererConfig::nativeWindow, addWindow with WindowDesc::native), or into offscreen images without one. It
    // opens no window, reads no events (the application sends them with addInputEvent) and starts no SDL. Engine is a
    // Renderer that opens its own windows with SDL.
    class Renderer
    {
        friend class RenderGraph;
        friend class ViewGraph;
        friend struct AssetLoader::Impl;
        friend struct TileStreamer::Impl;
        friend struct SceneFiles;

    public:
        explicit                    Renderer(const RendererConfig& config);
        virtual                     ~Renderer();
                                    Renderer(const Renderer&) = delete;
        Renderer&                   operator=(const Renderer&) = delete;
        SceneHandle                 createScene();
        EntityHandle                createEntity(const std::string& name, MeshHandle mesh = MeshHandle{}, MaterialHandle material = MaterialHandle{}, Transform transform = Transform{});
        CameraHandle                createCamera(CameraProjection projection, Transform transform);
        LightHandle                 createLight(LightType type, glm::vec3 color = glm::vec3(1.0f), glm::dvec3 position = glm::dvec3(1.0), glm::vec3 direction = glm::vec3(0.0f, -1.0f, 0.0f), float intensity = 1.0f, float range = 10.0f, float innerConeAngle = 0.0f, float outerConeAngle = SPOT_OUTER_CONE_ANGLE);
        Light                       getLight(LightHandle light) const;
        void                        updateLight(LightHandle light, const Light& values);
        void                        addEntityToScene(SceneHandle scene, EntityHandle entity);
        void                        addCameraToScene(SceneHandle scene, CameraHandle camera);
        void                        addLightToScene(SceneHandle scene, LightHandle light);
        void                        removeEntityFromScene(SceneHandle scene, EntityHandle entity);
        void                        removeLightFromScene(SceneHandle scene, LightHandle light);
        // Destroying an object makes its handle invalid at once; what the GPU may still use (geometry, textures, bindless
        // slots) is freed once it has finished the frames in flight, and its rows, ranges and index are reused. What
        // used it falls back: an entity of a destroyed mesh draws nothing, a destroyed material's users take the entity's or
        // the default material, a destroyed environment leaves its scenes without one.
        void                        destroyEntity(EntityHandle entity);
        // Also destroys the materials and textures its glTF import made, which belong to it.
        void                        destroyMesh(MeshHandle mesh);
        void                        destroyMaterial(MaterialHandle material);
        void                        destroyLight(LightHandle light);
        void                        destroyEnvironment(EnvironmentHandle environment);
        // A sky made from a description (rasm/sky.h) in place of an image: an environment like a loaded one, for
        // setSceneEnvironment, there from the next frame on. A change is baked on the GPU, at most every second frame.
        // Invalid for a bad desc.
        EnvironmentHandle           createSky(const SkyDesc& desc);
        bool                        updateSky(EnvironmentHandle sky, const SkyDesc& desc);
        bool                        getSky(EnvironmentHandle sky, SkyDesc& desc) const;
        // Refused while a render graph draws a view of it: destroy the graph first. Renderer::render lets go by itself.
        void                        destroyCamera(CameraHandle camera);
        void                        destroyScene(SceneHandle scene);
        PoolStats                   getPoolStats() const;
        // The attached AssetLoader's (zero without one).
        LoadStats                   getLoadStats() const;
        void                        setSceneEnvironment(SceneHandle scene, const SceneEnvironment& environment);
        // Refused with an error for values out of range. The first fog of all may wait for its shaders in the next frame.
        void                        setSceneFog(SceneHandle scene, const SceneFog& fog);
        void                        setAnimationTime(double seconds);
        double                      getAnimationTime() const;
        void                        playAnimation(EntityHandle entity, const AnimationPlay& play);
        void                        stopAnimation(EntityHandle entity);
        void                        stopAnimationLayer(EntityHandle entity, uint32_t layer, float fadeTime);
        void                        setAnimationLayer(EntityHandle entity, uint32_t layer, const AnimationLayer& desc);
        void                        setAnimationSpeed(EntityHandle entity, uint32_t layer, float speed);
        void                        seekAnimation(EntityHandle entity, uint32_t layer, float clipTime);
        void                        setAnimationWeight(EntityHandle entity, uint32_t layer, uint32_t clip, float weight, float fadeTime);
        bool                        getAnimationState(EntityHandle entity, uint32_t layer, AnimationState& state) const;
        void                        setAnimationEvents(MeshHandle mesh, uint32_t clip, const AnimationEvent* events, uint32_t count);
        // The events the last setAnimationTime passed, valid until the next one: by entity, then layer, then clock.
        const AnimationEventHit*    getAnimationEvents(uint32_t& count) const;
        std::vector<AnimationClip>  getAnimations(MeshHandle mesh) const;
        int32_t                     findAnimation(MeshHandle mesh, const std::string& name) const;
        std::vector<std::string>    getAnimationNodeNames(MeshHandle mesh) const;
        int32_t                     findAnimationNode(MeshHandle mesh, const std::string& name) const;
        // The child's transform becomes local to the parent's node (findAnimationNode), which the Animate pass follows on
        // the GPU. A child plays no animation of its own; detachEntity leaves it where it is now.
        bool                        attachEntity(EntityHandle child, EntityHandle parent, int32_t node);
        void                        detachEntity(EntityHandle child);
        bool                        getAttachment(EntityHandle child, EntityHandle& parent, int32_t& node) const;
        // The node's world matrix at the animation clock now, sampled on the CPU by the rules the GPU poses with.
        bool                        getAnimationNodeTransform(EntityHandle entity, int32_t node, glm::dmat4& world) const;
        // The pose keeps the node's translation at each clip's first key; takeRootMotion gives its travel since the last
        // call, in world space, for the application to move the entity by. -1: no root motion. With turn the node's turn
        // about the mesh's up axis leaves the pose too, and the entity turns by it.
        void                        setRootMotion(EntityHandle entity, int32_t node, bool turn = false);
        RootMotion                  takeRootMotion(EntityHandle entity);
        // An emitter of particles in a scene (rasm/particles.h), simulated on the GPU on the animation clock. Invalid for a
        // bad desc or scene, or when RendererConfig::maxParticles has no free ring of its capacity.
        ParticleEmitterHandle       createParticleEmitter(SceneHandle scene, const ParticleEmitterDesc& desc);
        // Its live particles stay and take the new rules; a new capacity starts it over. A new transform or parent is a jump:
        // the next step spawns there, with no trail from where it was.
        bool                        updateParticleEmitter(ParticleEmitterHandle emitter, const ParticleEmitterDesc& desc);
        // Moves it (local to its parent's node when it has one): the next step spawns along the way, each at its own time.
        void                        setParticleEmitterTransform(ParticleEmitterHandle emitter, const Transform& transform);
        bool                        getParticleEmitter(ParticleEmitterHandle emitter, ParticleEmitterDesc& desc) const;
        // Its particles go at once.
        void                        destroyParticleEmitter(ParticleEmitterHandle emitter);

        // A decal of a scene (rasm/decal.h): an oriented box that paints the opaque and MASK surfaces in it, binned into the
        // light clusters. Invalid for a bad desc or scene.
        DecalHandle                 createDecal(SceneHandle scene, const DecalDesc& desc);
        bool                        updateDecal(DecalHandle decal, const DecalDesc& desc);
        bool                        getDecal(DecalHandle decal, DecalDesc& desc) const;
        void                        destroyDecal(DecalHandle decal);
        // Whether the entity's surfaces take decals (Entity::receivesDecals); receivesDecals gives what AUTO resolves to.
        void                        setReceivesDecals(EntityHandle entity, DecalReceive receive);
        bool                        receivesDecals(EntityHandle entity) const;
        void                        setMorphWeights(EntityHandle entity, const float* weights, uint32_t count);
        void                        clearMorphWeights(EntityHandle entity);
        std::vector<std::string>    getMorphTargetNames(MeshHandle mesh) const;
        // buildMesh, with LODs as RendererConfig::meshLods says, then createMesh(MeshBuild), on this thread.
        MeshHandle                  createMesh(std::vector<Vertex> vertices, std::vector<uint32_t> indices, std::vector<uint32_t> colors = {});
        // Uploads what buildMesh made on any thread, and takes it: no LOD or meshlet is built here. Invalid for a build
        // that is not valid, or a full pool.
        MeshHandle                  createMesh(MeshBuild&& build);
        // The grid every terrain tile of cells x cells shares, made on first use and kept until the renderer goes (not
        // listed in a tile's content, and destroyMesh refuses it). Invalid for 0 or more than MAX_TERRAIN_CELLS.
        MeshHandle                  getTerrainMesh(uint32_t cells);
        // A TERRAIN material from the desc and an entity on getTerrainMesh with getTerrainTransform. The heights decide
        // the cells (their width - 3). Both invalid on failure. To change the heights' range later, update the
        // material's terrain and the entity's transform together.
        TerrainTile                 createTerrainTile(const TerrainTileDesc& desc);
        // Uploads a font's distance atlas (an R8_UNORM texture, its own bindless slot) for labels: a VECTOR material
        // draws glyphs from the font it names. Invalid for an empty atlas or a full font table (MAX_FONTS).
        FontHandle                  createFont(const FontAtlas& atlas);
        // Its atlas goes through the release queue; materials that name it lose it (their labels draw nothing).
        void                        destroyFont(FontHandle font);
        // A 256 x 1 sRGB texture in its own bindless slot for PointMaterial::colormap: 1 to COLORMAP_SIZE linear colors,
        // evenly spread and interpolated, or a preset. Destroyed with destroyTexture.
        TextureHandle               createColormap(const glm::vec4* colors, uint32_t count);
        TextureHandle               createColormap(ColormapPreset preset);
        // A mesh, texture or environment from an AssetLoader is in: its data is on the GPU (an environment: baked).
        // Made with createMesh or createTexture, it is in at once.
        bool                        isLoaded(MeshHandle mesh) const;
        bool                        isLoaded(TextureHandle texture) const;
        bool                        isLoaded(EnvironmentHandle environment) const;
        // Blocks until every load of the attached AssetLoader is in; returns at once without one.
        void                        waitForLoads();
        MaterialHandle              createMaterial(MaterialType type, std::vector<TextureHandle> textures = {}, bool doubleSided = false);
        void                        updateMaterial(MaterialHandle material, const Material& values);
        TextureHandle               createTexture(const TextureDesc& desc);
        BufferHandle                createBuffer(const BufferDesc& desc);
        RenderTargetHandle          createRenderTarget(const RenderTargetDesc& desc);
        // The handle is invalid at once; the GPU memory and the bindless slot are freed once the GPU has finished every
        // frame that may use them, so the call never waits. Materials that use the texture lose it (that slot samples
        // nothing), and a load that has not finished is dropped. For textures from loadTexture or createTexture.
        void                        destroyTexture(const TextureHandle& texture);
        void                        destroyBuffer(const BufferHandle& buffer);
        void                        destroyRenderTarget(const RenderTargetHandle& renderTarget);
        // A fixed-size target (no swapchainScale, not a cube) at a new size, for a view whose window part or texture
        // changed. Its texture handles and bindless slots stay, so materials and UI images that show it keep working;
        // its contents do not. A new size waits once for the frames in flight, as a window resize does; the same size
        // costs nothing. Not while a frame records (between beginFrame and endFrame).
        bool                        resizeRenderTarget(const RenderTargetHandle& renderTarget, uint32_t width, uint32_t height);
        RenderGraph                 createRenderGraph();
        // Compiles Slang source with vertMain and fragMain entry points. The pipeline has no vertex input and
        // renders to the swapchain's color format with no depth, or to renderTarget's formats, where a depth is tested and
        // written (reversed-Z, compare GREATER_OR_EQUAL). Returns invalid on failure.
        // The name is a label, so two pipelines can share one.
        PipelineHandle              createPipeline(const std::string& name, const std::string& shaderSource);
        PipelineHandle              createPipeline(const std::string& name, const std::string& shaderSource, const RenderTargetHandle& renderTarget);
        PipelineHandle              createComputePipeline(const std::string& name, const std::string& shaderSource, const std::string& entryPoint = "compMain");
        // One entry point of Slang source compiled into a shader, for a PipelineDesc of your own
        // (RenderContext::createPipeline): blend, depth and topology as you choose. Returns invalid on failure.
        ShaderHandle                createShader(const std::string& name, const std::string& shaderSource, ShaderType type, const std::string& entryPoint);
        // A copy: change it and give it to updateMaterial. An invalid handle gives the default material's.
        Material                    getMaterial(const MaterialHandle& handle) const;
        Transform                   getTransform(EntityHandle entity);
        // False for an entity that was destroyed (a pick may name one) or never made.
        bool                        isAlive(EntityHandle entity) const;
        Transform                   getCameraTransform(CameraHandle camera);
        CameraProjection            getCameraProjection(CameraHandle camera);
        CameraController            getCameraController(CameraHandle camera);
        float                       getCameraExposure(CameraHandle camera);
        // What the camera's image is multiplied by now: its exposure, times what auto exposure has found.
        float                       getCameraShownExposure(CameraHandle camera);
        AutoExposure                getCameraAutoExposure(CameraHandle camera);
        float                       getCameraBloomStrength(CameraHandle camera);
        Grid                        getCameraGrid(CameraHandle camera);
        ClipPlanes                  getCameraClipPlanes(CameraHandle camera);
        SectionFill                 getCameraSectionFill(CameraHandle camera);
        glm::mat4                   getProjectionMatrix(CameraHandle camera);
        // The camera's projection fitted to another aspect ratio. The camera itself does not change.
        glm::mat4                   getProjectionMatrix(CameraHandle camera, float aspect);
        glm::dmat4                  getViewMatrix(CameraHandle camera);
        void                        updateCameraAspectRatio(float aspect);
        void                        updateCamera(CameraHandle camera, const CameraInput& input);
        void                        updateTransform(EntityHandle entity, Transform transform);
        void                        setPointChunkLod(EntityHandle entity, const PointChunkLod& lod);
        void                        setCameraTransform(CameraHandle camera, Transform transform);
        void                        setCameraProjection(CameraHandle camera, CameraProjection projection);
        void                        setCameraController(CameraHandle camera, CameraController controller);
        void                        setCameraExposure(CameraHandle camera, float exposure);
        // Finds the exposure from the image of the camera's first tone-mapped view, for all its views. The limits are above
        // 0, the times from 0 up. resetCameraHistory makes it take the next measurement at once.
        void                        setCameraAutoExposure(CameraHandle camera, const AutoExposure& settings);
        // The share of bloom in the tone-mapped image, 0 to 1: at 0 the bloom passes dispatch nothing.
        void                        setCameraBloomStrength(CameraHandle camera, float strength);
        AmbientOcclusion            getCameraAmbientOcclusion(CameraHandle camera);
        // The radius is above 0, the strength from 0 to 1. It counts in views with ambient occlusion on.
        void                        setCameraAmbientOcclusion(CameraHandle camera, const AmbientOcclusion& occlusion);
        EnvironmentShadows          getCameraEnvironmentShadows(CameraHandle camera);
        // The distance is above 0, the strength from 0 to 1. They count in views with environment shadows on.
        void                        setCameraEnvironmentShadows(CameraHandle camera, const EnvironmentShadows& shadows);
        // A reference grid in every shaded view of the camera, over its opaque scene (rasm/grid.h); Grid{} turns it off.
        // Returns false, and keeps the grid it had, for an invalid camera or grid.
        bool                        setCameraGrid(CameraHandle camera, const Grid& grid);
        // Cuts every shaded view of the camera, and its picks, by up to MAX_CLIP_PLANES planes (rasm/clipPlanes.h);
        // ClipPlanes{} cuts nothing. Shadows stay whole. Returns false, and keeps the planes it had, for an invalid camera or plane.
        bool                        setCameraClipPlanes(CameraHandle camera, const ClipPlanes& clip);
        // Fills what the clip planes cut through (rasm/clipPlanes.h), in every shaded view of the camera. Each such view
        // takes one more of the MAX_SCENE_VIEWS. In a graph of your own, enabled counts when addScenePasses is called; the
        // rest counts at once. Returns false, and keeps the fill it had, for an invalid camera or fill.
        bool                        setCameraSectionFill(CameraHandle camera, const SectionFill& fill);
        // The camera's next frame starts TAA over, without the frames before, and auto exposure takes the next measurement
        // at once: call it on a camera cut.
        void                        resetCameraHistory(CameraHandle camera);
        // Polls unless pollEvents ran, then moves the camera with its controller unless it is NONE or invalid. Returns
        // false when the frame must be skipped (minimized, swapchain out of date); then do not record anything or call endFrame.
        [[nodiscard]] bool          beginFrame(CameraHandle camera);
        // Presents the swapchain image, cleared if no pass rendered to it this frame.
        void                        endFrame();
        void                        beginPass(const std::string& name = "Pass", const AttachmentOps& ops = {});
        void                        endPass();
        void                        render(SceneHandle scene, CameraHandle camera);
        // One frame of several views (split screen, a minimap over the scene, view textures for materials or the UI). A
        // view keeps its targets, culling and TAA history while its camera and output stay in the list, wherever it
        // is in the list. Views draw in list order: a later rect goes over an earlier one, and a view samples this
        // frame's image of the view textures listed before it. The first view in the window (no output target) takes
        // the built-in controller (CameraController::Type::NONE turns it off).
        void                        render(const View* views, uint32_t viewCount);
        // sampled: view textures (color targets other passes draw this frame) that the scene's materials sample. The
        // draws run after the passes that draw them, so they see this frame's image; without it a material sees this
        // frame's or the last frame's, whichever the graph's order gives. ambientOcclusion: the passes that find the light
        // close surroundings hide run before the view is shaded (setCameraAmbientOcclusion); not for a depth-only target.
        // environmentShadows: so do the passes that find what hides the environment's light from farther away
        // (setCameraEnvironmentShadows); they take one more scene view.
        bool                        addScenePasses(RenderGraph& graph, SceneHandle scene, CameraHandle camera, const RenderTargetHandle& renderTarget, const SceneShadow* shadows = nullptr, uint32_t shadowCount = 0,
                                                   const RenderTargetHandle* sampled = nullptr, uint32_t sampledCount = 0, bool ambientOcclusion = false, bool environmentShadows = false);
        SceneShadow                 addShadowPasses(RenderGraph& graph, SceneHandle scene, CameraHandle camera, const ShadowDesc& desc);
        // Resolves a multisampled target's color 0 into a new single-sample target (weighted by brightness, so bright
        // edges stay smooth), which addBloomPasses and addToneMapPass read. Returns invalid on failure.
        RenderTargetHandle          addMsaaResolvePass(RenderGraph& graph, const RenderTargetHandle& source, CameraHandle camera);
        // Temporal anti-aliasing of a scene target with a MOTION_FORMAT second color, which addScenePasses drew in this
        // graph: its view is jittered from now on, and the pass blends each frame into a history target, which it
        // returns for addBloomPasses and addToneMapPass. Returns invalid on failure.
        RenderTargetHandle          addTaaPass(RenderGraph& graph, const RenderTargetHandle& source, CameraHandle camera);
        // Returns the bloom target for addToneMapPass, or invalid on failure.
        RenderTargetHandle          addBloomPasses(RenderGraph& graph, const RenderTargetHandle& source, CameraHandle camera);
        // Maps the HDR source to display colors into the output: a rect of the swapchain, or of a view texture (one color,
        // no depth). Passes that draw one output run in the order they were added, so a later rect goes over an earlier one.
        bool                        addToneMapPass(RenderGraph& graph, const RenderTargetHandle& source, CameraHandle camera, const RenderTargetHandle& bloom = {}, const ViewOutput& output = {});
        // Draws the frame's Dear ImGui windows onto the swapchain: add it after addToneMapPass. Without it endFrame draws
        // them in a render pass of its own. Returns false when the UI is off (RendererConfig::ui). shown: view textures the
        // UI shows (ImGui::Image), so it draws after the passes that draw them this frame.
        bool                        addUiPass(RenderGraph& graph, const RenderTargetHandle* shown = nullptr, uint32_t shownCount = 0);
        // Runs every frame between ImGui::NewFrame and ImGui::Render, after the input and before the scene is uploaded,
        // so what it changes shows in the same frame. Needs RendererConfig::ui.
        void                        setUiCallback(std::function<void()> callback);
        // The ImTextureID that shows a sampled texture with ImGui::Image, or 0 while the texture loads. A loaded texture
        // without a bindless slot gets one.
        uint64_t                    getUiTexture(const TextureHandle& texture);
        // The renderer's Dear ImGui context, or null while the UI is off. Another copy of Dear ImGui (a binding's, a
        // DLL's) draws into it after its own SetCurrentContext and SetAllocatorFunctions with ImGui::GetAllocatorFunctions'.
        ImGuiContext*               getUiContext() const;
        void                        setDebugView(DebugView view);
        DebugView                   getDebugView() const;
        void                        setCullingFrozen(bool frozen);
        void                        setMeshletPath(MeshletPath path);
        MeshletPath                 getMeshletPath() const;
        void                        setComputePoints(bool on);
        bool                        getComputePoints() const;
        // What the RASM window's Buffers section shows, as picking it there does (RendererConfig::ui). The pass that
        // copies it runs only while that section is open.
        void                        setInspection(const Inspection& inspection);
        const Inspection&           getInspection() const;
        // Copies the image this frame shows (the swapchain's, with the UI) to the CPU at the end of the frame. Call it
        // before or during the frame you want: the copy goes into the next endFrame. Needs a headless renderer or a
        // surface that allows copies; returns invalid otherwise.
        ReadbackHandle              readFrame(ReadbackFormat format = ReadbackFormat::RGBA8_SRGB);
        // The same for another window. A window with no image in the frame that would copy it (minimized) is copied in a
        // later frame.
        ReadbackHandle              readFrame(WindowHandle window, ReadbackFormat format = ReadbackFormat::RGBA8_SRGB);
        // The same for one layer and mip of a readable texture (TextureDesc::readable), such as a readable render target's
        // color or depth for this frame slot (RenderContext::getRenderTargetTexture). A depth reads only as RGBA32_FLOAT.
        ReadbackHandle              readTexture(const TextureHandle& texture, ReadbackFormat format = ReadbackFormat::RGBA8_SRGB, uint32_t layer = 0, uint32_t mip = 0);
        // True once takeReadback would not wait: the GPU finished the frame that copied it, or the copy failed. With
        // MAX_FRAMES_IN_FLIGHT frames that is usually two frames after the request; poll it to avoid a stall.
        bool                        isReadbackReady(ReadbackHandle readback);
        // Converts the copy into image and frees it. Blocks until the GPU has finished the frame that copied it when it
        // is not ready yet. Returns false when the copy failed, or no frame has copied it yet (then it stays pending).
        bool                        takeReadback(ReadbackHandle readback, ReadbackImage& image);
        // What is under desc.rect of a view that render(views, count) draws, as that frame drew it (no TAA jitter, one
        // sample per pixel, at the pixels' centres). Call it before or during the frame you want: the next endFrame
        // records it, and its answer is ready a couple of frames later, without waiting. Returns invalid for a rect
        // bigger than MAX_PICK_SIZE or empty.
        PickHandle                  pick(const View& view, const PickDesc& desc);
        // The same for a scene view of the application's own graph (addScenePasses into renderTarget).
        PickHandle                  pick(SceneHandle scene, CameraHandle camera, const RenderTargetHandle& renderTarget, const PickDesc& desc);
        // True once takePick would not wait: the GPU finished the frame that drew it, or it failed.
        bool                        isPickReady(PickHandle pick);
        // The hits, nearest the rect's centre first (then nearest the camera), at most capacity of them; hitCount is
        // how many there are. Blocks until the GPU has finished the frame that drew it when it is not ready yet.
        // Returns false when it failed (its view did not draw in that frame), or no frame has drawn it yet (then it
        // stays pending).
        bool                        takePick(PickHandle pick, PickHit* hits, uint32_t capacity, uint32_t& hitCount);
        // A still of the view (its scene, camera, shadows, bloom and anti-aliasing; not its output) at desc.width x desc.height,
        // any size: drawn in tiles with an off-center projection, one sample a frame in the frames of render(...) after
        // the application's views, and written to desc.path as it goes, so neither the device's largest image nor memory
        // bounds it. The camera is copied when it starts, so the application's camera may move; the scene must hold still
        // (tile streamers of the scene keep what they draw while it runs). While it runs it holds scene views of its own, one
        // and one per map of its shadows, and fails when MAX_SCENE_VIEWS leaves too few. Exports run one after another.
        // Returns invalid for a bad view or desc.
        ExportHandle                exportView(const View& view, const ExportDesc& desc);
        // Never waits. A handle that is unknown, cancelled or taken gives FAILED.
        ExportProgress              getExportProgress(ExportHandle exportHandle) const;
        // Stops it (a file it was writing is removed) or forgets a finished one.
        bool                        cancelExport(ExportHandle exportHandle);
        // For a DONE export: the image of an export without a path (an empty image for a file), and the export is
        // forgotten. False while it runs or when it failed.
        bool                        takeExport(ExportHandle exportHandle, ReadbackImage& image);
        bool                        running() const;
        bool                        recreateSwapchain();
        bool                        recreateSwapchain(WindowHandle window);
        void                        setRenderTarget(const RenderTargetHandle& renderTarget, uint32_t face = 0);
        void                        resetRenderTarget();
        RendererConfig              getConfig() const;
        const Window&               getMainWindow() const;
        RenderContext&              getRenderContext();
        MeshSize                    getMeshByteSize(const MeshHandle& handle) const;
        VRAMStats                   queryMemoryStats();
        // The first call turns on measuring, so the stats fill in a few frames later.
        const FrameStats&           getFrameStats() const;
        // Times the GPU work recorded between the two calls into the frame's command buffer, for getFrameStats
        // and the stats overlay. Returns UINT32_MAX, which endGpuTimer ignores, when nothing is measured.
        uint32_t                    beginGpuTimer(const CommandBufferHandle& commandBuffer, const std::string& name);
        void                        endGpuTimer(const CommandBufferHandle& commandBuffer, uint32_t timer);

        // window related
        // Another window to draw into (a view's ViewOutput::window, or a pass's writeSwapchain(window)), with a swapchain
        // of its own: an SDL window the SDL platform opens, the application's window (NATIVE, WindowDesc::native), or an
        // offscreen image (HEADLESS). At most MAX_WINDOWS - 1 windows, the main one included. Returns invalid on failure.
        WindowHandle                addWindow(const WindowDesc& desc);
        // Waits for the device to be idle, then destroys the window's swapchain (and the SDL window). Views and passes
        // that name it draw nothing. Not the main window, and not while a frame records.
        void                        removeWindow(WindowHandle window);
        // The window's state, or the main window's for an invalid handle; an empty Window for a removed one.
        const Window&               getWindow(WindowHandle window) const;
        // The frame's input. Only the first call after a beginFrame works: call it before render to read this frame's.
        void                        pollEvents();
        // Input from an application that runs the event loop (its own window, or a script of a headless renderer):
        // queued for the next pollEvents, like the SDL platform's own events.
        void                        addInputEvent(const InputEvent& event);
        // Valid until the next frame's pollEvents.
        const InputEvent*           getInputEvents(uint32_t& count) const;
        CameraInput                 getCameraInput() const;
        // The frame's input for an application's own rig (a CameraInputState it feeds the view's events), with what the
        // view shows under the pointer: a perspective trackball then pans and zooms at that point (CameraInput::point),
        // as the built-in controller does. A small pick finds it when the wheel turns or a pan starts, so the camera
        // follows a few frames later, with nothing lost; over the background, the point is as far as the trackball's
        // center. Orthographic views and other controllers need no pick. Once a frame, after pollEvents; call
        // restartCameraInput after giving the rig another pose. What the UI took is left out in the main window.
        CameraInput                 takeCameraInput(CameraInputState& state, const CameraRig& rig, const View& view);
        // Which drag each mouse button starts for the main window's camera input (CameraButtons' defaults: left and
        // middle pan, right and shift + left orbit).
        void                        setCameraButtons(const CameraButtons& buttons);
        // A camera drag's grab of the mouse: the SDL platform hides the pointer and sends motion only (InputEvent::dx,
        // dy), so a drag goes on past the window's edge, and puts the pointer back on release. The engine's own camera
        // input grabs during its drags; an application with its own CameraInputState calls it with dragActive.
        void                        setMouseGrab(bool on, WindowHandle window = {});
        UiInputCapture              getUiInputCapture() const;
        float                       getDeltaTime() const;
        // The main window's size in points and in pixels, for NATIVE and HEADLESS; the SDL platform reads its own. A
        // size of 0 skips frames, as a minimized window does.
        void                        setWindowSize(uint32_t width, uint32_t height, uint32_t pixelWidth, uint32_t pixelHeight);
        void                        setWindowSize(WindowHandle window, uint32_t width, uint32_t height, uint32_t pixelWidth, uint32_t pixelHeight);
        // The display's scale setting (1.5 at 150 %), which sizes the UI; for NATIVE when the window moves to another display.
        void                        setWindowContentScale(float scale);
        void                        setWindowContentScale(WindowHandle window, float scale);

    protected:
        // The windows come from platform: Engine gives the SDL one, the public constructor the native or headless one.
                                                                    Renderer(const RendererConfig& config, std::unique_ptr<Platform> platform);

        // A window's swapchain in the frame being made.
        struct WindowFrame
        {
            Swapchain                                               swapchain                               = {};
            uint32_t                                                imageIdx                                = 0;
            bool                                                    acquired                                = false; // the frame has an image of it
            bool                                                    rendered                                = false; // a pass drew it this frame
            bool                                                    outOfDate                               = false; // recreate it before the next acquire
        };

        bool                                                        createSwapchainResources(WindowHandle window);
        bool                                                        updateSwapchain();
        bool                                                        isLive(const WindowHandle& window) const;
        WindowFrame&                                                frameOf(const WindowHandle& window);
        Window&                                                     windowOf(const WindowHandle& window);
        bool                                                        useQueue(QueueType queue);
        uint64_t                                                    openBatchValue(QueueType queue) const;
        void                                                        waitForQueue(QueueType waiter, QueueType queue, uint64_t value);
        void                                                        waitForQueueWork(QueueType waiter, QueueType queue);
        void                                                        closeBatch(QueueType queue);
        bool                                                        submitBatches();

        struct FrameResources
        {
            CommandBufferHandle                                     commandBuffer;
            uint64_t                                                fenceValue                              = 0; // frameFence value the slot's last graphics submit signals
            uint64_t                                                computeFenceValue                       = 0;
        };

        RendererConfig                                              config                                  = {};
        FrameResources                                              frameResources[MAX_FRAMES_IN_FLIGHT]    = {}; // Double buffering
        FenceHandle                                                 frameFence                              = {};
        uint64_t                                                    frameFenceValue                         = 0;  // last value a graphics submit signaled
        FenceHandle                                                 computeFence                            = {};
        uint64_t                                                    computeFenceValue                       = 0;
        struct ClosedBatch
        {
            QueueType                                               queue                                   = QueueType::GRAPHICS;
            CommandBufferHandle                                     commandBuffer;
            uint64_t                                                waits[QUEUE_COUNT]                      = {};
            uint64_t                                                value                                   = 0;
        };

        std::vector<CommandBufferHandle>                            batchCommandBuffers[MAX_FRAMES_IN_FLIGHT][QUEUE_COUNT];
        uint32_t                                                    batchesUsed[QUEUE_COUNT]                = {};
        bool                                                        batchOpen[QUEUE_COUNT]                  = {};
        uint64_t                                                    batchWaits[QUEUE_COUNT][QUEUE_COUNT]    = {};
        uint64_t                                                    batchValues[QUEUE_COUNT]                = {};
        std::vector<ClosedBatch>                                    closedBatches;
        QueueType                                                   recordingQueue                          = QueueType::GRAPHICS;
        bool                                                        recordingFailed                         = false; // the frame is dropped at endFrame
        bool                                                        recordingFrame                          = false; // between a beginFrame that returned true and its endFrame
        bool                                                        asyncCompute                            = false;
        uint64_t                                                    readbackComputeWait                     = 0;  // graphics value of the last frame with readback copies, which compute batches wait for
        std::unique_ptr<GeometryPool>                               geometryPool;
        std::unique_ptr<GpuScene>                                   gpuScene;
        std::unique_ptr<GpuLights>                                  gpuLights;
        std::unique_ptr<GpuAnimation>                               gpuAnimation;
        std::unique_ptr<GpuParticles>                               gpuParticles;
        std::unique_ptr<GpuDecals>                                  gpuDecals;
        std::unique_ptr<Environments>                               environments;
        std::unique_ptr<FrameStatsCollector>                        frameStats;
        std::unique_ptr<StatsOverlay>                               statsOverlay;
        std::unique_ptr<Ui>                                         ui;
        std::unique_ptr<ViewGraph>                                  viewGraph;
        struct ToneMapPipelines
        {
            Format                                                  format                                  = Format::UNKNOWN;
            PipelineHandle                                          toneMap                                 = {};
            PipelineHandle                                          debugDisplay                            = {};
            PipelineHandle                                          debugHeat                               = {};
        };
        ToneMapPipelines                                            toneMapPipelines[MAX_TONE_MAP_FORMATS]  = {}; // by output format, made the first time a pass draws one
        PipelineHandle                                              msaaResolvePipeline                     = {};
        PipelineHandle                                              taaPipeline                             = {};
        PipelineHandle                                              bloomFirstDownPipeline                  = {};
        PipelineHandle                                              bloomDownPipeline                       = {};
        PipelineHandle                                              bloomUpPipeline                         = {};
        RenderContext                                               ctx;
        std::unique_ptr<ShaderCompiler>                             shaderCompiler;
        std::unique_ptr<Platform>                                   platform; // its windows and events: SDL, the application's windows, or none
        Window                                                      windows[MAX_WINDOWS]                    = {}; // by handle index; MAIN_WINDOW_INDEX is the main window
        WindowFrame                                                 windowFrames[MAX_WINDOWS]               = {};
        HandlePool                                                  windowHandles                           = HandlePool(MAX_WINDOWS);
        WindowHandle                                                currentWindow                           = {}; // the window a swapchain pass draws, set like currentRenderTarget
        std::unique_ptr<InputState>                                 inputState;
        std::vector<InputEvent>                                     inputEvents                             = {}; // the last pollEvents', until the next one; keeps its capacity
        std::vector<InputEvent>                                     pendingInputEvents                      = {}; // added since the last pollEvents; keeps its capacity
        CameraInput                                                 cameraInput                             = {}; // the main window's, from the last pollEvents
        CameraHandle                                                aimedCamera                             = {}; // the camera inputState->camera.aim is of
        const View*                                                 controlledView                          = nullptr; // render(views): the view of beginFrame's camera, while the graph runs
        bool                                                        inputPolled                             = false; // pollEvents ran since the last beginFrame
        bool                                                        engineMouseGrab                         = false; // beginFrame grabbed the mouse for the engine's camera drag
        MaterialHandle                                              defaultMaterial                         = {}; // used for invalid material handles
        RenderTargetHandle                                          currentRenderTarget                     = {};
        uint32_t                                                    currentFace                             = 0;  // of a cube target
        uint64_t                                                    frameCount                              = 0;
        float                                                       deltaTime                               = 0.0f; // the frame's step: RendererConfig::fixedDeltaTime, else frameTime
        float                                                       frameTime                               = 0.0f; // seconds since the previous frame
        float                                                       frameWorkMs                             = 0.0f; // the CPU's time since the previous frame, less its waits for the GPU and the swapchain (uncapped)
        float                                                       frameThreadMs                           = 0.0f; // the CPU time this thread ran since the previous frame
        uint64_t                                                    lastThreadTicks                         = 0;
        std::chrono::steady_clock::time_point                       lastFrameTime                           = {};
        bool                                                        isRunning                               = false;
        bool                                                        graphDumpRequested                      = false; // F3: the next graph that runs logs its dump
        std::string                                                 graphDump                               = {};    // the last one, for the RASM window
        DebugView                                                   debugView                               = DebugView::NONE;
        bool                                                        cullingFrozen                           = false;
        Inspection                                                  inspection                              = {};
        std::unique_ptr<Inspector>                                  inspector;
        std::unique_ptr<Readbacks>                                  readbacks;
        std::unique_ptr<Picks>                                      picks;
        std::unique_ptr<Exports>                                    exports;
        std::unique_ptr<ExposureMeters>                             exposureMeters;
        std::unique_ptr<EnvironmentShadowGrids>                     environmentGrids;
        uint32_t                                                    warmedSceneVariants                     = 0;
        uint32_t                                                    warmedDebugVariants                     = 0;
        uint32_t                                                    warmedClipVariants                      = 0;
        uint32_t                                                    warmedOcclusionVariants                 = 0;
        uint32_t                                                    warmedFogVariants                       = 0;
        uint32_t                                                    warmedSoftShadowVariants                = 0;
        bool                                                        clipPlanesUsed                          = false;    // a camera has had clip planes
        bool                                                        fogUsed                                 = false;    // a scene has had fog

    private:
        static constexpr Format     DEPTH_FORMAT    = Format::D32_SFLOAT;

        PipelineHandle              createGraphicsPipeline(const std::string& name, const std::string& shaderSource, const Format* colorFormats, Format depthFormat, const char* vertexEntryPoint, const char* fragmentEntryPoint, BlendMode blendMode, bool depthWrite, uint32_t samples = 1, bool alphaToCoverage = false, bool depthTest = true, bool* pending = nullptr);
        PipelineHandle              createMeshScenePipeline(const std::string& name, const std::string& shaderFile, const std::string& defines, const RenderTargetHandle& renderTarget, const char* meshEntryPoint, const char* fragmentEntryPoint, BlendMode blendMode, bool depthWrite, bool alphaToCoverage = false, bool* pending = nullptr);
        PipelineHandle              createScenePipeline(const std::string& name, const std::string& shaderFile, const std::string& defines, const RenderTargetHandle& renderTarget, const char* vertexEntryPoint, const char* fragmentEntryPoint, BlendMode blendMode, bool depthWrite, bool alphaToCoverage = false, bool depthTest = true, bool* pending = nullptr);
        void                        warmPipelines();
        void                        warmScenePipelines(bool motion, bool multisampled, bool exported, bool first);
        void                        warmDebugPipelines(bool motion);
        void                        warmClipPipelines();
        void                        warmFogPipelines();
        void                        warmSoftShadowPipelines(bool motion, bool multisampled, bool exported);
        const Light*                findSun(const Scene& scene) const;
        void                        warmOcclusionPipelines(bool motion, bool multisampled);
        bool                        hasMeshShaderPipelines() const;
        EnvironmentHandle           createEnvironment(const std::string& name);
        bool                        setEnvironmentImage(EnvironmentHandle environment, const std::string& name, const EnvironmentRaw& raw);
        void                        textureLoaded(TextureHandle texture);
        bool                        createEnvironmentCubes(Environment& environment, uint32_t cubeSize, uint32_t specularSize);
        bool                        createEnvironments();
        void                        recordEnvironmentBakes();
        void                        finishEnvironmentBakes(bool submitted);
        void                        drawSky(uint32_t view);
        void                        drawGrid(uint32_t view);
        PipelineHandle              getToneMapPipeline(Format format, DebugView shown);
        void                        addExposurePass(RenderGraph& graph, const RenderTargetHandle& source, const RenderTargetHandle& bloom, CameraHandle camera);
        void                        recordExposure(const RenderTargetHandle& source, CameraHandle camera);
        void                        readExposures(uint32_t slot);
        void                        finishExposureSubmit(bool submitted);
        void                        destroyExposureMeter(uint64_t cameraIndex);
        RenderTargetHandle          addTaaPass(RenderGraph& graph, const RenderTargetHandle& source, CameraHandle camera, RenderTargetHandle history, std::shared_ptr<TaaState> state);
        bool                        bloomPipelinesReady() const;
        bool                        bloomRuns(CameraHandle camera) const;
        bool                        createBloomPipelines();
        bool                        createGpuScene();
        void                        syncGpuScene();
        void                        queueInstanceRows(EntityHandle entity);
        void                        writeInstanceRows(EntityHandle entity, bool moved = true);
        void                        updateDrawModes(EntityHandle entity);
        void                        refreshEntitiesAfterMaterialChange(bool rebuildDrawLists);
        const Material&             findMaterial(const MaterialHandle& handle) const;  // valid until the next createMaterial or load
        const Material&             getSubMeshMaterial(const Entity& entity, const SubMesh& subMesh) const;
        bool                        texturesLoaded(const Entity& entity, const Mesh& mesh) const;
        void                        writeMaterialRow(MaterialHandle material);
        bool                        addEntityToDrawList(SceneHandle scene, EntityHandle entity);
        void                        markDrawListsDirty(EntityHandle entity);
        void                        rebuildDrawList(SceneHandle scene);
        void                        compactSceneEntities(SceneHandle scene);
        void                        uploadDrawList(SceneDrawList& drawList);
        bool                        createGpuLights();
        void                        writeLightRow(LightHandle light);
        void                        markLightListsDirty(LightHandle light);
        void                        syncGpuLights();
        void                        createViewClusters(uint32_t view);
        void                        releaseViewClusters(uint32_t view);
        void                        writeSceneLights(uint32_t view, SceneHandle scene, gfx::SceneData& sceneData);
        void                        recordLightClusters(uint32_t view, uint64_t sceneDataAddress);
        bool                        createGpuAnimation();
        uint64_t                    getMeshAnimationBytes(const GLTFRaw& raw) const;
        uint64_t                    getAnimationPoolUsed() const;
        bool                        uploadMeshAnimation(MeshHandle mesh, const GLTFRaw& raw);
        void                        startPendingAnimation(EntityHandle entity);
        void                        startAnimation(EntityHandle entity, uint32_t firstSync);
        bool                        addAnimationTrack(EntityHandle entity, const AnimationPlay& play);
        void                        retireAnimationTracks(EntityHandle entity);
        void                        endAnimation(EntityHandle entity, bool jump);
        void                        applyAnimationChange(EntityHandle entity, bool jump);
        void                        watchAnimationEnd(EntityHandle entity);
        void                        syncAnimationEnds();
        void                        watchAnimationEvents(EntityHandle entity);
        void                        sweepAnimationEvents(double from, double to);
        void                        sweepRootMotion(double from, double to);
        bool                        sampleNodeTransform(EntityHandle entity, uint32_t node, glm::dmat4& world) const;
        bool                        needsRestPose(EntityHandle entity) const;
        void                        startAttachments(EntityHandle entity, uint32_t firstSync);
        bool                        activateAttachment(EntityHandle child, uint32_t firstSync);
        void                        deactivateAttachment(EntityHandle child);
        void                        dropAttachment(EntityHandle child);
        bool                        isAttachmentWaiting(EntityHandle entity) const;
        void                        writeAttachmentRows(EntityHandle child);
        bool                        attachmentCanMirror(EntityHandle child) const;
        void                        releaseEntityAttachments(EntityHandle entity);
        void                        restoreAnimation(EntityHandle entity, const AnimationTrack* tracks, uint32_t trackCount, const AnimationLayerState* layers);
        void                        poseAtRest(EntityHandle entity, uint32_t firstSync);
        bool                        takeAnimationRow(EntityHandle entity, uint32_t firstSync);
        bool                        growAnimationBuffers(uint32_t transformCount, uint32_t poseCount, uint32_t jointCount, uint32_t skinnedCount, uint32_t firstSync);
        int32_t                     getAnimationRow(EntityHandle entity, uint32_t subMesh) const;
        bool                        animationCanMirror(MeshHandle mesh, uint32_t subMesh) const;
        void                        writeAnimationRow(EntityHandle entity);
        void                        writeMorphWeightRows(EntityHandle entity);
        void                        syncGpuAnimation();
        void                        addAnimationPass(RenderGraph& graph);
        bool                        createGpuParticles();
        void                        placeParticleEmitter(const ParticleEmitterDesc& desc, glm::dvec3& position, glm::quat& orientation, glm::vec3& scale) const;
        void                        writeParticleEmitterRow(uint32_t row);
        bool                        setParticleEmitterMesh(ParticleEmitterState& state, const ParticleEmitterDesc& desc);
        void                        destroySceneParticleEmitters(SceneHandle scene);
        bool                        createGpuDecals();
        void                        writeDecalRow(uint32_t row);
        void                        destroySceneDecals(SceneHandle scene);
        void                        detachDecalTexture(const TextureHandle& texture);
        void                        syncDecals();
        void                        writeSceneDecals(SceneHandle scene, gfx::SceneData& sceneData);
        void                        syncParticles();
        bool                        particleKernelsReady();
        void                        recordParticleSimulation();
        uint64_t                    getParticleViewAddress(uint32_t view);
        void                        prepareParticleView(uint32_t view, const gfx::SceneData& sceneData);
        void                        recordParticleCull(uint32_t view);
        void                        recordParticleDepth(uint32_t view);
        void                        drawParticles(uint32_t view, ParticleBlend blend);
        void                        recordAnimation();
        void                        recordSkinning();
        SceneShadow                 addShadowPasses(RenderGraph& graph, SceneHandle scene, CameraHandle camera, const ShadowDesc& desc, const RenderTargetHandle& map);
        static RenderTargetDesc     getShadowMapDesc(LightType type, const ShadowDesc& desc);
        bool                        checkShadow(const ShadowDesc& desc, CameraHandle camera);
        static uint32_t             getShadowViewCount(LightType type, const ShadowDesc& desc);
        bool                        addSceneViewPasses(RenderGraph& graph, SceneHandle scene, CameraHandle camera, const RenderTargetHandle& renderTarget, uint32_t face, const SceneShadow* shadows, uint32_t shadowCount, bool depthOnly, const RenderTargetHandle* sampled, uint32_t sampledCount, const std::shared_ptr<ShadowPasses>& shared, bool ambientOcclusion, bool environmentShadows);
        uint32_t                    createSceneView(SceneHandle scene, CameraHandle camera, const RenderTargetHandle& renderTarget, uint32_t face, const SceneShadow* shadows, uint32_t shadowCount, bool depthOnly);
        void                        releaseSceneView(uint32_t view);
        void                        prepareSceneView(uint32_t view);
        void                        placeViewLabels(uint32_t view, const glm::mat4& projection, const glm::dmat4& worldView, uint32_t width, uint32_t height, gfx::SceneData& sceneData);
        void                        recordSceneCulling(const uint32_t* views, uint32_t viewCount, uint32_t phase);
        void                        recordMeshletCulling(uint32_t view, uint32_t phase);
        bool                        createMeshletPipelines(uint32_t view, bool opaque, bool mask);
        void                        recordHiz(uint32_t view);
        void                        recordLabelDepth(uint32_t view);
        void                        recordBlendSort(uint32_t view);
        void                        recordBlendSort(uint64_t sceneDataAddress, uint32_t capacity);
        void                        drawSceneView(uint32_t view, uint32_t phase, bool depthOnly);
        bool                        createOcclusionTargets(RenderGraph& graph, const RenderTargetHandle& renderTarget, OcclusionTargets& targets);
        void                        addAmbientOcclusionPasses(RenderGraph& graph, uint32_t view, const OcclusionTargets& targets, const RenderTargetHandle* sampled, uint32_t sampledCount);
        bool                        prepareAmbientOcclusion(uint32_t view, gfx::SceneData& sceneData);
        void                        recordAmbientOcclusion(uint32_t view, PipelineHandle pipeline, TextureHandle source, const RenderTargetHandle& target);
        uint32_t                    addSectionView(RenderGraph& graph, uint32_t shadedView, RenderTargetHandle& target);
        void                        addSectionFillPasses(RenderGraph& graph, uint32_t sectionView, const RenderTargetHandle& sectionTarget, const RenderTargetHandle& renderTarget);
        void                        prepareSectionView(uint32_t sectionView, uint32_t view);
        bool                        prepareSectionFill(uint32_t view, uint32_t sectionView, gfx::SceneData& sceneData);
        uint32_t                    createEnvironmentGrid(SceneHandle scene, CameraHandle camera);
        uint32_t                    addEnvironmentMapView(RenderGraph& graph, SceneHandle scene, CameraHandle camera);
        void                        destroyEnvironmentGrid(uint32_t index);
        void                        destroyEnvironmentGrids(SceneHandle scene, CameraHandle camera);
        void                        addEnvironmentShadowPasses(RenderGraph& graph, uint32_t mapView, const RenderTargetHandle* sampled, uint32_t sampledCount);
        bool                        prepareEnvironmentGrid(const SceneView& map, const glm::dvec3& origin, gfx::SceneData& sceneData);
        uint64_t                    getEnvironmentGridAddress(const SceneView& view);
        void                        drawCascade(uint32_t view);
        void                        addSceneTextures(uint32_t view);
        void                        preparePointRaster(uint32_t view, gfx::SceneData& sceneData);
        void                        recordPointReset(uint32_t view);
        void                        recordPointRaster(uint32_t view);
        void                        drawPointResolve(uint32_t view);
        void                        prepareGlyphCull(uint32_t view, gfx::SceneData& sceneData);
        void                        recordGlyphReset(uint64_t sceneAddress, uint32_t commandCapacity);
        void                        recordGlyphCull(uint64_t sceneAddress, BufferHandle buffer, uint64_t headerOffset);
        void                        drawViewGlyphs(uint32_t view);
        void                        drawGlyphs(uint64_t sceneAddress, BufferHandle buffer, uint64_t headerOffset, uint64_t commandsOffset, uint32_t commandCapacity, uint32_t chunks, bool weighted, PipelineHandle pipeline, CullMode cullMode, uint32_t argument);
        void                        drawTransparent(uint32_t view);
        void                        drawBlendRun(uint32_t view, uint32_t run, PipelineHandle pipeline);
        void                        drawRunSlots(uint32_t view, uint32_t run);
        void                        drawSlotRecords(const SceneDrawList& drawList, uint32_t run, bool places, BufferHandle buffer, uint64_t recordsOffset);
        void                        getMaterialGroupTextures(const Material& material, TextureHandle* textures) const;
        const std::vector<uint32_t>& getTextureSets(const SceneDrawList& drawList) const;
        void                        prepareWeightedBlend(uint32_t view, gfx::SceneData& sceneData);
        void                        drawWeighted(uint32_t view);
        void                        drawWeightedComposite(uint32_t view);
        void                        drawAdditive(uint32_t view);
        void                        drawCullingGhosts(uint32_t view);
        void                        drawFrozenFrustums(CameraHandle camera);
        DebugView                   getDrawnDebugView(CameraHandle camera) const;
        void                        createFrameStats();
        void                        updateFrameStats();
        bool                        createStatsOverlay();
        void                        updateStatsOverlay();
        void                        drawStatsOverlay();
        bool                        createUi();
        void                        destroyUi();
        void                        buildUi(CameraHandle camera);
        void                        drawUi();
        void                        drawUiFallback();
        void                        drawEngineWindow();
        void                        updateInspectPass(RenderGraph& graph);
        void                        recordInspect(const InspectEntry& entry);
        void                        drawBuffersSection();
        void                        drawTablesSection();
        void                        recordReadbacks();
        void                        finishReadbackSubmit(bool submitted);
        void                        aimCameraInput(CameraInputState& state, const CameraRig& rig, const View* view, CameraHandle camera, CameraInput& input);
        PickHandle                  askUnderPointer(const View* view, CameraHandle camera, const glm::vec2& pointer);
        PickHandle                  queuePick(const View* view, SceneHandle scene, CameraHandle camera, const RenderTargetHandle& renderTarget, const PickDesc& desc);
        bool                        makePickPipelines();
        void                        recordPicks();
        void                        finishPickSubmit(bool submitted);
        void                        readPicks(uint32_t slot);
        void                        updateExports();
        bool                        checkExportShadows(const View& view, CameraHandle camera);
        bool                        startExport(ExportJob& job);
        void                        failExport(ExportJob& job, const char* reason);
        void                        destroyExportResources(ExportJob& job);
        bool                        addExportPasses(RenderGraph& graph, const RenderTargetHandle* sampled, uint32_t sampledCount);
        void                        recordExport(ExportJob& job, const RenderTargetHandle& source, const RenderTargetHandle& bloom);
        void                        finishExportSubmit(bool submitted);
        void                        readExports(uint32_t slot);
        void                        collectExports();

        LoadHooks*                                                              loads               = nullptr;  // the attached AssetLoader's
        std::unordered_set<TextureHandle, HandleHash>                           loadingTextures;    // made by a loader, not filled yet: isLoaded false
        std::vector<MeshHandle>                                                 terrainMeshes;      // by cells: getTerrainMesh's grids

        bool                        isLive(const EntityHandle& entity) const;
        bool                        isLive(const MeshHandle& mesh) const;
        bool                        isLive(const MaterialHandle& material) const;
        bool                        isLive(const CameraHandle& camera) const;
        bool                        isLive(const LightHandle& light) const;
        bool                        isLive(const ParticleEmitterHandle& emitter) const;
        bool                        isLive(const DecalHandle& decal) const;
        bool                        isLive(const SceneHandle& scene) const;
        bool                        isLive(const EnvironmentHandle& environment) const;
        bool                        isLive(const FontHandle& font) const;
        void                        releaseEntityRows(EntityHandle entity);
        void                        releaseEntityAnimation(EntityHandle entity);
        void                        releaseMeshAnimation(MeshHandle mesh);
        void                        detachMaterial(MaterialHandle material);
        void                        detachTexture(const TextureHandle& texture);
        bool                        viewHolds(SceneHandle scene, CameraHandle camera, const char* caller) const;

        // Each object vector is indexed by handle index and holds a slot for every index its pool handed out.
        struct Registry
        {
            HandlePool               entityHandles          = HandlePool(MAX_ENTITIES);
            HandlePool               meshHandles;
            HandlePool               materialHandles;                                       // RendererConfig::maxMaterials + 1, set by the constructor
            HandlePool               cameraHandles          = HandlePool(MAX_CAMERAS);
            HandlePool               lightHandles;                                          // RendererConfig::maxLights + 1, set by the constructor
            HandlePool               sceneHandles           = HandlePool(MAX_SCENES);
            HandlePool               environmentHandles;
            HandlePool               fontHandles            = HandlePool(MAX_FONTS + 1);
            HandlePool               readbackHandles;
            std::vector<Entity>      entities;
            std::vector<Material>    materials;
            std::vector<Camera>      cameras;
            std::vector<Mesh>        meshes;
            std::vector<Light>       lights;
            std::vector<Scene>       scenes;
            std::vector<Font>        fonts;

            std::vector<uint32_t>                                       materialUsers;      // by material index: entities made with it
            std::vector<MeshHandle>                                     materialOwners;     // by material index: the mesh whose glTF import made it
        };

        Registry registry = {};
    };

}
// clang-format on
