// clang-format off
#pragma once

#include "rasm/handle.h"
#include "rasm/view.h"
#include "rasm/render/renderGraph.h"

#include "glm/glm.hpp"

#include <memory>
#include <vector>

namespace rasm
{
    class Renderer;
    struct TaaState;

    // The frame's background, linear. The scene's HDR target clears to it, and the tone-map pass maps it like the
    // scene's light, so exposure changes it. A frame with no pass on the swapchain shows it unmapped.
    constexpr glm::vec4             BACKGROUND_COLOR    = glm::vec4(0.018f, 0.018f, 0.018f, 1.0f);

    // What a view keeps from one graph to the next. Its camera and output target say which view it is, not its place in
    // the list, so adding, removing or moving another view leaves it as it is.
    struct ViewState
    {
        CameraHandle                camera;
        RenderTargetHandle          output;                         // ViewOutput::target; invalid: the swapchain of window
        WindowHandle                window;                         // ViewOutput::window
        SceneHandle                 scene;
        AntiAliasing                antiAliasing        = AntiAliasing::NONE;   // the one its targets were made for
        RenderTargetHandle          sceneTarget;                    // HDR color (and motion with TAA) and depth, the scene view's target
        RenderTargetHandle          taaHistory;
        std::shared_ptr<TaaState>   taa;
        uint32_t                    number              = 0;        // names its targets: scene_hdr for 0, scene_hdr_1, ... for the others alive
        bool                        used                = false;    // in the list the graph was built from
    };

    // The map of a light's shadow of one size and cascade count, kept from one graph to the next. Views of different cameras
    // draw them in turn, each from its own camera before its scene passes read them, so a set costs its memory once
    // whatever the number of views.
    struct ShadowSet
    {
        LightHandle                 light;
        uint32_t                    size                = 0;
        uint32_t                    cascadeCount        = 0;
        bool                        cube                = false;
        RenderTargetHandle          map;
        uint32_t                    number              = 0;        // names its map: shadow_cascades for 0, shadow_cascades_1, ... for the others
        std::vector<CameraHandle>   cameras;                        // the cameras whose views draw it in the graph being built
    };

    class ViewGraph
    {
    public:
        explicit                    ViewGraph(Renderer& owner);
        void                        render(const View* views, uint32_t viewCount);
        // Lets go of its graph and of the views of this scene or camera, so they can be destroyed.
        void                        release(SceneHandle scene, CameraHandle camera);
        // Its graph holds the scene view (GpuScene::views): a view's own, or that of a shadow map, an export or the environment's shadows.
        bool                        draws(uint32_t sceneView) const;
        // The scene target the graph draws the view into (its HDR target), or invalid when it does not draw the view.
        RenderTargetHandle          getSceneTarget(const View& view) const;

    private:
        void                        build(const View* views, uint32_t viewCount);
        bool                        addView(RenderGraph& graph, const View& view, glm::uvec2 size);
        RenderTargetHandle          getShadowMap(const ShadowDesc& desc, CameraHandle camera);
        void                        destroyState(ViewState& state);

        Renderer&                           renderer;
        RenderGraph                         graph;
        std::vector<View>                   graphViews;             // the list the graph was built from; keeps its capacity
        std::vector<glm::uvec2>             graphSizes;             // each view's size in pixels then
        std::vector<bool>                   graphFills;             // and whether its camera fills sections, which takes passes of its own
        std::vector<glm::uvec2>             sizes;                  // this frame's, compared with graphSizes
        std::vector<bool>                   fills;                  // and with graphFills
        std::vector<ViewState>              states;
        std::vector<ShadowSet>              shadowSets;
        std::vector<RenderTargetHandle>     textures;               // the view textures added so far, which later views sample
        bool                                built       = false;
        uint64_t                            exportKey   = 0;        // Exports::graphKey of the graph's export passes
    };
}
// clang-format on
