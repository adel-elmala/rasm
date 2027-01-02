#include "renderer/sectionFill.h"
#include "rasm/renderer.h"
#include "renderer/animation.h"
#include "renderer/gpuScene.h"
#include "renderer/pipelineWarmup.h"
#include "renderer/uberMaterialTypes.h"
#include "renderer/weightedBlend.h"

#include "spdlog/spdlog.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace rasm
{
    namespace
    {
        constexpr float MAX_HATCH_PIXELS = 1e6f; // a larger spacing could overflow in the shader
    }

    bool checkSectionFill(const SectionFill &fill)
    {
        // The checks are written so that NaN fails them.
        const glm::vec4 &color = fill.hatchColor;
        const bool colored = std::isfinite(color.r) && std::isfinite(color.g) && std::isfinite(color.b) && color.r >= 0.0f && color.g >= 0.0f && color.b >= 0.0f && color.a >= 0.0f && color.a <= 1.0f;
        if (colored && fill.hatchSpacing >= 0.0f && fill.hatchSpacing <= MAX_HATCH_PIXELS && fill.hatchWidth >= 0.0f && fill.hatchWidth <= MAX_HATCH_PIXELS)
            return true;
        spdlog::error("A section fill needs a hatch color from 0 up, its alpha from 0 to 1, and a spacing and a width from 0 to {} pixels.", MAX_HATCH_PIXELS);
        return false;
    }

    // The lines run at 45 degrees, at the spacing or twice it (section.slang), so along an axis they repeat every
    // 2 * sqrt(2) spacings.
    glm::vec2 getHatchOrigin(const glm::dmat4 &projectionView, const glm::dvec3 &point, uint32_t width, uint32_t height, float spacing)
    {
        const glm::dvec4 clip = projectionView * glm::dvec4(point, 1.0);
        if (!(clip.w > 0.0) || !(spacing > 0.0f))
            return glm::vec2(0.0f);
        const glm::dvec2 pixel = glm::dvec2(0.5 + 0.5 * clip.x / clip.w, 0.5 - 0.5 * clip.y / clip.w) * glm::dvec2(width, height);
        const double period = 2.0 * std::sqrt(2.0) * static_cast<double>(spacing);
        return glm::vec2(pixel - glm::floor(pixel / period) * period);
    }

    SectionFill Renderer::getCameraSectionFill(CameraHandle camera)
    {
        if (!isLive(camera))
        {
            spdlog::error("Invalid camera handle.");
            return {};
        }
        return registry.cameras[camera.index].sectionFill;
    }

    bool Renderer::setCameraSectionFill(CameraHandle camera, const SectionFill &fill)
    {
        if (!isLive(camera))
        {
            spdlog::error("Invalid camera handle.");
            return false;
        }
        if (!checkSectionFill(fill))
            return false;
        registry.cameras[camera.index].sectionFill = fill;
        return true;
    }

    // The view that draws what the clip planes of a shaded view cross, into a target of that one's size and samples that
    // lives in the graph. A graph that shares the shaded view shares this one too, and gives it its own target when it
    // runs (addSceneViewPasses): a graph that is built again needs no second view. UINT32_MAX when it can't be made.
    uint32_t Renderer::addSectionView(RenderGraph &graph, uint32_t shadedView, RenderTargetHandle &target)
    {
        const SceneHandle scene = gpuScene->views[shadedView].scene;
        const CameraHandle camera = gpuScene->views[shadedView].camera;
        RenderTargetDesc desc = ctx.getRenderTargetDesc(gpuScene->views[shadedView].renderTarget);
        desc = {.name = desc.name + "_section", .width = desc.width, .height = desc.height, .swapchainScale = desc.swapchainScale, .colorFormats = {SCENE_COLOR_FORMAT}, .samples = desc.samples};
        target = graph.createRenderTarget(desc);
        uint32_t view = UINT32_MAX;
        for (uint32_t i = 0; target.isValid() && i < MAX_SCENE_VIEWS; ++i)
        {
            if (gpuScene->views[i].graphs > 0 && gpuScene->views[i].sectionOf == shadedView)
                view = i;
        }
        if (view != UINT32_MAX)
            ++gpuScene->views[view].graphs;
        else if (target.isValid())
            view = createSceneView(scene, camera, target, 0, nullptr, 0, true);
        if (view == UINT32_MAX)
        {
            spdlog::error("The view of camera {}'s section fill could not be made; the cuts of its clip planes stay hollow.", camera.index);
            return UINT32_MAX;
        }
        gpuScene->views[view].sectionOf = shadedView;
        graph.sceneViews.push_back(view);
        graph.sceneViewJitter.push_back(std::make_shared<bool>(false));
        return view;
    }

    // The pipelines and the hatch of a section's view, for the shaded view it belongs to. False when the cut is not filled
    // this frame: the camera cuts nothing or has no fill, a debug view is on, or a pipeline is missing.
    bool Renderer::prepareSectionFill(uint32_t viewIndex, uint32_t sectionIndex, gfx::SceneData &sceneData)
    {
        const SceneView &view = gpuScene->views[viewIndex];
        const Camera &camera = registry.cameras[view.camera.index];
        const SectionFill &fill = camera.sectionFill;
        if (!view.ready || !view.culled || !view.clipped || !fill.enabled || view.debugView != DebugView::NONE)
            return false;
        const RenderTarget &target = ctx.getRenderTarget(view.renderTarget);
        PipelineHandle &countPipeline = gpuScene->sectionPipelines[std::countr_zero(target.samples)];
        PipelineHandle &fillPipeline = getShadedPipelines(*gpuScene, ctx, view).sectionFillPipeline;
        if (!countPipeline.isValid())
        {
            const Format colorFormats[MAX_COLOR_ATTACHMENTS] = {SCENE_COLOR_FORMAT};
            countPipeline = createGraphicsPipeline("section", readShaderFile(config, "passes/section.slang"), colorFormats, Format::UNKNOWN, "countVert", "countFrag", BlendMode::ADDITIVE, false, target.samples, false, false);
        }
        if (!fillPipeline.isValid())
            fillPipeline = createScenePipeline("sectionFill", "passes/section.slang", std::string(getMotionDefine(ctx, view)) + getCompositeDefines(target.samples, ctx.hasSampleRateShading()), view.renderTarget, "fillVert", "fillFrag", BlendMode::NONE, true);
        if (!countPipeline.isValid() || !fillPipeline.isValid())
        {
            spdlog::error("Failed to create the section fill pipelines; the cuts of the clip planes stay hollow.");
            return false;
        }
        sceneData.sectionTexture = ctx.getBindlessTextureIndex(ctx.getRenderTargetTexture(gpuScene->views[sectionIndex].renderTarget));
        // A section draws no reference grid, so the grid's fields hold its hatch, in pixels of the target, and no other view
        // reads a larger SceneData for it. Counted from the first plane's point, the lines stay with the model in an
        // orthographic view that moves, and go on from one tile of an export to the next.
        const float spacing = (fill.hatchSpacing > 0.0f ? std::max(fill.hatchSpacing, 1.0f) : 0.0f) * sceneData.pixelScale;
        sceneData.grid = {.cellSize = spacing,
                          .originCells = getHatchOrigin(glm::dmat4(sceneData.projection) * glm::dmat4(sceneData.view), camera.clipPlanes.planes[0].point - view.origin, view.width, view.height, spacing),
                          .minorColor = fill.hatchColor,
                          .lineWidth = fill.hatchWidth * sceneData.pixelScale};
        return true;
    }

    // After the view's last draw pass, so the cut is tested against the whole depth of the scene, and before the passes
    // that read that depth (labels, particles) or blend over it.
    void Renderer::addSectionFillPasses(RenderGraph &graph, uint32_t sectionIndex, const RenderTargetHandle &sectionTarget, const RenderTargetHandle &renderTarget)
    {
        const SceneView &section = gpuScene->views[sectionIndex];
        const std::function<bool()> isNeeded = [this, sectionIndex]()
        { return gpuScene->views[sectionIndex].ready; };
        graph.addPass(
            "Section",
            [&](PassBuilder &builder)
            {
                builder.read(gpuAnimation->transforms);
                builder.read(gpuAnimation->skinnedVertices);
                builder.read(section.visibleDraws);
                builder.write(sectionTarget);
            },
            [this, sectionIndex](RenderContext &)
            {
                const SceneView &view = gpuScene->views[sectionIndex];
                const PipelineHandle pipeline = gpuScene->sectionPipelines[std::countr_zero(ctx.getRenderTarget(view.renderTarget).samples)];
                const std::vector<DrawRun> &runs = gpuScene->drawLists[view.scene.index].runs;
                for (uint32_t i = 0; i < runs.size(); ++i)
                {
                    if (runs[i].alphaMode == AlphaMode::NONE && !runs[i].points)
                        drawBlendRun(sectionIndex, i, pipeline);
                }
            });
        graph.passes.back().isNeeded = isNeeded;
        graph.addPass(
            "Section Fill",
            [&](PassBuilder &builder)
            {
                builder.read(sectionTarget);
                builder.write(renderTarget);
            },
            [this, sectionIndex](RenderContext &)
            {
                const SceneView &view = gpuScene->views[sectionIndex];
                const auto commandBuffer = frameResources[frameCount].commandBuffer;
                const PipelineHandle pipeline = view.sectionFillPipeline;
                const gfx::PushConstants pushConstants{.scene = getSceneDataAddress(ctx, *gpuScene, static_cast<uint32_t>(frameCount), sectionIndex)};
                const TextureHandle counts = ctx.getRenderTargetTexture(view.renderTarget);
                ctx.addPassTextures(commandBuffer, &counts, 1);
                ctx.bindPipeline(commandBuffer, pipeline);
                ctx.bindTextures(commandBuffer, pipeline);
                ctx.pushConstants(commandBuffer, pipeline, &pushConstants, sizeof(pushConstants), 0);
                ctx.setCullMode(commandBuffer, CullMode::NONE);
                ctx.draw(commandBuffer, 3);
            });
        graph.passes.back().isNeeded = isNeeded;
    }
}
