#include "renderer/ui.h"
#include "rasm/renderer.h"
#include "platform/uiPlatform.h"
#include "renderer/inspector.h"
#include "renderer/pipelineWarmup.h"
#include "renderer/shaderCompiler.h"
#include "renderer/uberMaterialTypes.h"

#include "imgui.h"
#include "imgui_internal.h"
#include "spdlog/spdlog.h"
#include "tracy/Tracy.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>

namespace rasm
{
    namespace
    {
        constexpr uint64_t MIN_VERTEX_BYTES = 64u << 10;
        constexpr uint64_t MIN_INDEX_BYTES = 16u << 10;
        // An ImTextureID is the bindless slot + 1 (0 is ImGui's "no texture"), with this bit for a texture in an sRGB
        // format. The push constant carries the slot with SRGB_TEXTURE_BIT.
        constexpr uint64_t SRGB_TEXTURE_ID = 1ull << 32;
        constexpr uint32_t SRGB_TEXTURE_BIT = 1u << 31;

        // shaders/passes/ui.slang pulls ImDrawVert as UiVertex and the indices are 16-bit.
        static_assert(sizeof(ImDrawVert) == 20 && offsetof(ImDrawVert, uv) == 8 && offsetof(ImDrawVert, col) == 16, "ImDrawVert must match UiVertex in shaders/passes/ui.slang");
        static_assert(sizeof(ImDrawIdx) == 2, "the UI pass binds 16-bit indices");
    }

    namespace
    {
        bool isSrgb(Format format)
        {
            return format == Format::R8G8B8A8_SRGB || format == Format::B8G8R8A8_SRGB || format == Format::BC7_SRGB || format == Format::ASTC_4x4_SRGB ||
                   format == Format::ETC2_R8G8B8A8_SRGB;
        }

        // A UI buffer that is too small is made again, one size up. Only its frame slot uses it, and the slot's fence
        // was waited for, so the old one can go at once.
        bool reserveUiBuffer(RenderContext &ctx, BufferHandle &buffer, uint64_t &capacity, uint64_t size, uint64_t minimum, BufferUsage usage, const std::string &name)
        {
            if (buffer.isValid() && size <= capacity)
                return true;
            if (buffer.isValid())
                ctx.destroyBuffer(buffer);
            capacity = growUiCapacity(size, minimum);
            buffer = ctx.createBuffer({.name = name, .usage = usage, .size = capacity, .hostVisible = true});
            if (!buffer.isValid())
            {
                capacity = 0;
                spdlog::error("Failed to create the UI's {} of {} bytes.", name, growUiCapacity(size, minimum));
                return false;
            }
            return true;
        }

        // The frames submitted so far may still draw with the UI texture of id, so it and its slot are freed once the GPU
        // is done with them (RenderContext::destroyTexture), and no new texture takes the slot before.
        void releaseUiTexture(RenderContext &ctx, Ui &ui, ImTextureID id)
        {
            const auto slot = static_cast<uint32_t>((id & ~SRGB_TEXTURE_ID) - 1);
            ctx.destroyTexture(ui.textures[slot]);
            ui.textures.erase(slot);
        }

        // A texture ImGui asks for, or one that changed: a new texture with all of its pixels in a slot nobody samples,
        // and the old one released. A texture that can't be made keeps the request, so ImGui's old texture stays drawn
        // and the next frame tries again.
        void updateUiTexture(Renderer &engine, RenderContext &ctx, Ui &ui, ImTextureData &texture)
        {
            if (texture.Status == ImTextureStatus_WantDestroy)
            {
                if (texture.GetTexID() != ImTextureID_Invalid)
                    releaseUiTexture(ctx, ui, texture.GetTexID());
                texture.SetTexID(ImTextureID_Invalid);
                texture.SetStatus(ImTextureStatus_Destroyed);
                return;
            }

            const auto width = static_cast<uint32_t>(texture.Width);
            const auto height = static_cast<uint32_t>(texture.Height);
            const void *pixels = texture.GetPixels();
            if (texture.Format == ImTextureFormat_Alpha8)
            {
                ui.expanded.resize(static_cast<size_t>(width) * height * 4);
                const auto *alpha = static_cast<const uint8_t *>(pixels);
                for (size_t i = 0; i < static_cast<size_t>(width) * height; ++i)
                {
                    ui.expanded[i * 4] = 255;
                    ui.expanded[i * 4 + 1] = 255;
                    ui.expanded[i * 4 + 2] = 255;
                    ui.expanded[i * 4 + 3] = alpha[i];
                }
                pixels = ui.expanded.data();
            }

            const TextureHandle handle = ctx.createTexture({.name = "UI Texture " + std::to_string(texture.UniqueID), .width = width, .height = height, .format = Format::R8G8B8A8_UNORM, .mipLevels = 1});
            const TextureLevel level{.data = pixels, .size = static_cast<uint64_t>(width) * height * 4};
            if (!handle.isValid() || !ctx.fillTexture(handle, &level, 1))
            {
                spdlog::error("Failed to create a UI texture of {} x {}; trying again next frame.", width, height);
                if (handle.isValid())
                    ctx.destroyTexture(handle);
                return;
            }
            const uint32_t index = engine.addBindlessTexture(engine.getBindlessDescriptorSet(), handle, SamplerType::LINEAR_CLAMP);
            if (index == UINT32_MAX)
            {
                ctx.destroyTexture(handle);
                return;
            }
            if (texture.GetTexID() != ImTextureID_Invalid)
                releaseUiTexture(ctx, ui, texture.GetTexID());
            ui.textures[index] = handle;
            texture.SetTexID(static_cast<ImTextureID>(index) + 1);
            texture.SetStatus(ImTextureStatus_OK);
        }
    }

    bool getUiScissor(const float clip[4], const float displayPos[2], const float framebufferScale[2], uint32_t width, uint32_t height, UiScissor &scissor)
    {
        const float left = std::max((clip[0] - displayPos[0]) * framebufferScale[0], 0.0f);
        const float top = std::max((clip[1] - displayPos[1]) * framebufferScale[1], 0.0f);
        const float right = std::min((clip[2] - displayPos[0]) * framebufferScale[0], static_cast<float>(width));
        const float bottom = std::min((clip[3] - displayPos[1]) * framebufferScale[1], static_cast<float>(height));
        if (right <= left || bottom <= top)
            return false;
        scissor.x = static_cast<int32_t>(left);
        scissor.y = static_cast<int32_t>(top);
        scissor.width = static_cast<uint32_t>(std::ceil(right)) - static_cast<uint32_t>(scissor.x);
        scissor.height = static_cast<uint32_t>(std::ceil(bottom)) - static_cast<uint32_t>(scissor.y);
        return true;
    }

    uint64_t growUiCapacity(uint64_t size, uint64_t minimum)
    {
        uint64_t capacity = std::max<uint64_t>(minimum, 1);
        while (capacity < size)
            capacity *= 2;
        return capacity;
    }

    UiLayout getUiLayout()
    {
        return {.version = IMGUI_VERSION,
                .io = sizeof(ImGuiIO),
                .style = sizeof(ImGuiStyle),
                .vec2 = sizeof(ImVec2),
                .vec4 = sizeof(ImVec4),
                .drawVert = sizeof(ImDrawVert),
                .drawIdx = sizeof(ImDrawIdx)};
    }

    std::string findUiLayoutMismatch(const UiLayout &rasm, const UiLayout &other, const char *owner)
    {
        if (other.version != rasm.version)
            return std::string("Dear ImGui is ") + other.version + " in " + owner + " copy and " + rasm.version + " in RASM's: use the same version.";
        const struct
        {
            const char *name;
            uint64_t rasm;
            uint64_t other;
        } sizes[] = {{"ImGuiIO", rasm.io, other.io},
                     {"ImGuiStyle", rasm.style, other.style},
                     {"ImVec2", rasm.vec2, other.vec2},
                     {"ImVec4", rasm.vec4, other.vec4},
                     {"ImDrawVert", rasm.drawVert, other.drawVert},
                     {"ImDrawIdx", rasm.drawIdx, other.drawIdx}};
        for (const auto &size : sizes)
        {
            if (size.other != size.rasm)
                return std::string(size.name) + " is " + std::to_string(size.other) + " bytes in " + owner + " copy of Dear ImGui and " + std::to_string(size.rasm) +
                       " in RASM's: both need the same imconfig.h and defines (IMGUI_DISABLE_OBSOLETE_FUNCTIONS, ImDrawIdx, IMGUI_USE_WCHAR32).";
        }
        return {};
    }

    // Startup with RendererConfig::ui: the context, its input from the engine's InputEvents and the pipeline. The font atlas is made by the
    // first frame's texture requests. A failure leaves the UI off and the engine running.
    bool Renderer::createUi()
    {
        // In place of IMGUI_CHECKVERSION, which asserts: the library's version and the sizes its code uses, measured
        // against the layout RASM's code was compiled with. They differ when the application links a Dear ImGui built
        // with other defines (IMGUI_DISABLE_OBSOLETE_FUNCTIONS, ImDrawIdx) than RASM's headers had. ImGuiStyle has no
        // member after it the library gives, so its size is not measured; ImVec2 and ImVec4 are always 2 and 4 floats.
        ImGuiContext *context = ImGui::CreateContext();
        const UiLayout layout = getUiLayout();
        UiLayout library = layout;
        library.version = ImGui::GetVersion();
        // ImGuiContext holds IO and then PlatformIO, so the distance between them is sizeof(ImGuiIO), with its padding.
        const ptrdiff_t libraryDistance = reinterpret_cast<const char *>(&ImGui::GetPlatformIO()) - reinterpret_cast<const char *>(&ImGui::GetIO());
        const ptrdiff_t rasmDistance = reinterpret_cast<const char *>(&context->PlatformIO) - reinterpret_cast<const char *>(&context->IO);
        library.io = static_cast<uint64_t>(static_cast<ptrdiff_t>(layout.io) + libraryDistance - rasmDistance);
        {
            // The library's code writes a rectangle, 4 vertices and 6 indices, into a draw list of its own types: how
            // far its write pointers move gives its sizeof(ImDrawVert) and sizeof(ImDrawIdx). ImDrawList itself holds
            // only pointers to them, so it has one layout either way.
            ImDrawList probe(ImGui::GetDrawListSharedData());
            probe._ResetForNewFrame();
            probe.PrimReserve(6, 4);
            probe.PrimRect(ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f), 0);
            library.drawVert = static_cast<uint64_t>(reinterpret_cast<const char *>(probe._VtxWritePtr) - reinterpret_cast<const char *>(probe.VtxBuffer.Data)) / 4;
            library.drawIdx = static_cast<uint64_t>(reinterpret_cast<const char *>(probe._IdxWritePtr) - reinterpret_cast<const char *>(probe.IdxBuffer.Data)) / 6;
        }
        const std::string mismatch = findUiLayoutMismatch(layout, library, "the linked library's");
        if (!mismatch.empty())
        {
            ImGui::DestroyContext(context);
            spdlog::error("The UI stays off: {}", mismatch);
            return false;
        }
        ui = std::make_unique<Ui>();
        // The Buffers section's state.
        inspector = std::make_unique<Inspector>();
        ui->context = context;
        ImGuiIO &io = ImGui::GetIO();
        // No imgui.ini in the working directory (principle 5), and nothing that carries over between runs.
        io.IniFilename = nullptr;
        io.BackendRendererName = "rasm";
        io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset | ImGuiBackendFlags_RendererHasTextures;

        ui->scale = windows[MAIN_WINDOW_INDEX].contentScale;
        setUiScale(1.0f, ui->scale);
        initUiPlatform(*platform);
        // Dear ImGui's colors and its blending are meant for sRGB numbers. Through the swapchain's UNORM view the blend
        // works on them, as ImGui's own backends do; without one the shader decodes the colors and the blend is in
        // linear light, which makes light text on a dark window look a little bolder.
        const Format encodedFormat = ctx.getSwapchainEncodedFormat();
        ui->encoded = encodedFormat != Format::UNKNOWN;
        const Format colorFormats[MAX_COLOR_ATTACHMENTS] = {ui->encoded ? encodedFormat : ctx.getSwapchainImageFormat()};
        const std::string source = std::string(ui->encoded ? "#define RASM_UI_ENCODED 1\n" : "") + readShaderFile(config, "passes/ui.slang");
        ui->pipeline = createGraphicsPipeline("ui", source, colorFormats, Format::UNKNOWN, "vertMain", "fragMain", BlendMode::PREMULTIPLIED_ALPHA, false);
        if (!ui->pipeline.isValid())
        {
            spdlog::error("Failed to start the UI; it stays off.");
            destroyUi();
            return false;
        }
        spdlog::info("Dear ImGui {} is on, at a scale of {:.2f}; F1 shows the RASM window.", ImGui::GetVersion(), ui->scale);
        return true;
    }

    void Renderer::destroyUi()
    {
        if (!ui)
            return;
        if (ui->context)
        {
            // Every texture is freed with the context below, so ImGui must not ask for it again.
            for (ImTextureData *texture : ImGui::GetPlatformIO().Textures)
            {
                texture->SetTexID(ImTextureID_Invalid);
                texture->SetStatus(ImTextureStatus_Destroyed);
            }
            suspendUiPlatform(*platform, windows[MAIN_WINDOW_INDEX], ui->platformState);
            shutdownUiPlatform();
            ImGui::GetIO().BackendRendererName = nullptr;
            ImGui::GetIO().BackendFlags &= ~(ImGuiBackendFlags_RendererHasVtxOffset | ImGuiBackendFlags_RendererHasTextures);
            ImGui::DestroyContext(ui->context);
        }
        ui.reset();
        inspector.reset();
    }

    // Runs in beginFrame after the slot's fence wait and before syncGpuScene, so what the UI changes reaches this frame.
    // Without the RASM window and a callback nothing is built: no ImGui frame, no events, no draws.
    void Renderer::buildUi(CameraHandle camera)
    {
        ui->draws.clear();
        ui->drawn = false;
        inspector->shown = false;
        // Also while the RASM window is hidden, so it shows fresh numbers when it opens again.
        ui->statsAge += deltaTime;
        const bool active = config.showStats || static_cast<bool>(ui->callback);
        if (!active)
        {
            if (ui->active)
                suspendUiPlatform(*platform, windows[MAIN_WINDOW_INDEX], ui->platformState);
            ui->active = false;
            return;
        }
        ZoneScopedN("UI");
        // The UI got no events while it slept: keys would stay down and the mouse would be where it was.
        if (!ui->active)
            resumeUiInput(*inputState);
        ui->active = true;

        // The window moved to a display of another scale, or its scale setting changed.
        if (windows[MAIN_WINDOW_INDEX].contentScale != ui->scale)
        {
            setUiScale(ui->scale, windows[MAIN_WINDOW_INDEX].contentScale);
            ui->scale = windows[MAIN_WINDOW_INDEX].contentScale;
        }
        newUiPlatformFrame(windows[MAIN_WINDOW_INDEX], deltaTime);
        ImGui::NewFrame();
        drawFrozenFrustums(camera);
        if (config.showStats)
            drawEngineWindow();
        if (ui->callback)
            ui->callback();
        ImGui::Render();
        updateUiPlatform(*platform, windows[MAIN_WINDOW_INDEX], ui->platformState);

        const ImDrawData *drawData = ImGui::GetDrawData();
        if (drawData->Textures)
        {
            for (ImTextureData *texture : *drawData->Textures)
            {
                if (texture->Status != ImTextureStatus_OK)
                    updateUiTexture(*this, ctx, *ui, *texture);
            }
        }
        if (drawData->TotalVtxCount == 0 || drawData->TotalIdxCount == 0)
            return;

        UiSlot &slot = ui->slots[frameCount];
        const uint64_t vertexBytes = static_cast<uint64_t>(drawData->TotalVtxCount) * sizeof(ImDrawVert);
        const uint64_t indexBytes = static_cast<uint64_t>(drawData->TotalIdxCount) * sizeof(ImDrawIdx);
        if (!reserveUiBuffer(ctx, slot.vertices, slot.vertexBytes, vertexBytes, MIN_VERTEX_BYTES, BufferUsage::STORAGE, "UI Vertices " + std::to_string(frameCount)) ||
            !reserveUiBuffer(ctx, slot.indices, slot.indexBytes, indexBytes, MIN_INDEX_BYTES, BufferUsage::INDEX, "UI Indices " + std::to_string(frameCount)))
            return;

        const auto displayWidth = static_cast<uint32_t>(std::clamp(drawData->DisplaySize.x, 1.0f, 65535.0f));
        const auto displayHeight = static_cast<uint32_t>(std::clamp(drawData->DisplaySize.y, 1.0f, 65535.0f));
        ui->displaySize = displayWidth | displayHeight << 16;
        const float displayPos[2] = {drawData->DisplayPos.x, drawData->DisplayPos.y};
        const float framebufferScale[2] = {drawData->FramebufferScale.x, drawData->FramebufferScale.y};
        const uint64_t vertexAddress = ctx.getBufferDeviceAddress(slot.vertices);
        uint64_t vertexOffset = 0;
        uint32_t indexOffset = 0;
        for (const ImDrawList *list : drawData->CmdLists)
        {
            const auto listVertexBytes = static_cast<size_t>(list->VtxBuffer.Size) * sizeof(ImDrawVert);
            const auto listIndexBytes = static_cast<size_t>(list->IdxBuffer.Size) * sizeof(ImDrawIdx);
            if (listVertexBytes == 0 || listIndexBytes == 0 ||
                !ctx.fillBuffer(slot.vertices, list->VtxBuffer.Data, listVertexBytes, vertexOffset * sizeof(ImDrawVert)) ||
                !ctx.fillBuffer(slot.indices, list->IdxBuffer.Data, listIndexBytes, static_cast<size_t>(indexOffset) * sizeof(ImDrawIdx)))
            {
                vertexOffset += static_cast<uint64_t>(list->VtxBuffer.Size);
                indexOffset += static_cast<uint32_t>(list->IdxBuffer.Size);
                continue;
            }
            for (const ImDrawCmd &command : list->CmdBuffer)
            {
                // A user callback runs here, while the frame is built: RASM records the UI later, in its pass.
                if (command.UserCallback)
                {
                    if (command.UserCallback != ImDrawCallback_ResetRenderState)
                        command.UserCallback(list, &command);
                    continue;
                }
                const float clip[4] = {command.ClipRect.x, command.ClipRect.y, command.ClipRect.z, command.ClipRect.w};
                UiDraw draw = {};
                const ImTextureID texture = command.GetTexID();
                if (command.ElemCount == 0 || texture == ImTextureID_Invalid || !getUiScissor(clip, displayPos, framebufferScale, windowFrames[MAIN_WINDOW_INDEX].swapchain.width, windowFrames[MAIN_WINDOW_INDEX].swapchain.height, draw.scissor))
                    continue;
                draw.vertices = vertexAddress + (vertexOffset + command.VtxOffset) * sizeof(ImDrawVert);
                draw.firstIndex = indexOffset + command.IdxOffset;
                draw.indexCount = command.ElemCount;
                draw.texture = static_cast<uint32_t>((texture & ~SRGB_TEXTURE_ID) - 1) | ((texture & SRGB_TEXTURE_ID) != 0 ? SRGB_TEXTURE_BIT : 0u);
                ui->draws.push_back(draw);
            }
            vertexOffset += static_cast<uint64_t>(list->VtxBuffer.Size);
            indexOffset += static_cast<uint32_t>(list->IdxBuffer.Size);
        }
    }

    // Records the frame's UI into the open render pass on the swapchain.
    void Renderer::drawUi()
    {
        ui->drawn = true;
        if (ui->draws.empty())
            return;
        const auto commandBuffer = frameResources[frameCount].commandBuffer;
        // Tier B binds the textures the draws sample: ImGui's own, and the application's that UI images show.
        if (ctx.bindsPassTextures())
        {
            for (const UiDraw &draw : ui->draws)
            {
                const uint32_t slot = draw.texture & ~SRGB_TEXTURE_BIT;
                const auto found = ui->textures.find(slot);
                const auto shown = ui->shownTextures.find(slot);
                if (found != ui->textures.end())
                    ctx.addPassTextures(commandBuffer, &found->second, 1);
                else if (shown != ui->shownTextures.end())
                    ctx.addPassTextures(commandBuffer, &shown->second, 1);
            }
        }
        ctx.bindPipeline(commandBuffer, ui->pipeline);
        ctx.bindDescriptorSet(commandBuffer, ui->pipeline, bindlessDescriptorSet, 0);
        ctx.bindIndexBuffer(commandBuffer, ui->slots[frameCount].indices, 0, Format::U16_UINT);
        for (const UiDraw &draw : ui->draws)
        {
            const gfx::UiPushConstants pushConstants{.vertices = draw.vertices, .texture = draw.texture, .displaySize = ui->displaySize};
            ctx.setScissor(commandBuffer, draw.scissor.x, draw.scissor.y, draw.scissor.width, draw.scissor.height);
            ctx.pushConstants(commandBuffer, ui->pipeline, &pushConstants, sizeof(pushConstants), 0);
            ctx.drawIndexed(commandBuffer, draw.indexCount, 1, 0, draw.firstIndex, 0);
        }
        ctx.setScissor(commandBuffer, 0, 0, windowFrames[MAIN_WINDOW_INDEX].swapchain.width, windowFrames[MAIN_WINDOW_INDEX].swapchain.height);
    }

    // The frame's last draw on the swapchain, after the tone map. It keeps the image and has no depth.
    bool Renderer::addUiPass(RenderGraph &graph, const RenderTargetHandle *shown, uint32_t shownCount)
    {
        if (!ui)
            return false;
        if (shownCount > 0 && shown == nullptr)
        {
            spdlog::error("addUiPass: shownCount is {} and shown is null.", shownCount);
            return false;
        }
        graph.addPass(
            "UI",
            [shown, shownCount](PassBuilder &builder)
            {
                for (uint32_t i = 0; i < shownCount; ++i)
                    builder.read(shown[i]);
                builder.writeSwapchain();
            },
            [this](RenderContext &)
            {
                if (ui)
                    drawUi();
            });
        graph.passes.back().encodedSwapchain = true;
        return true;
    }

    // A frame whose graph has no UI pass gets one in endFrame, so the RASM window shows in every application.
    void Renderer::drawUiFallback()
    {
        if (!ui || ui->drawn || ui->draws.empty())
            return;
        if (!ui->fallbackLogged)
        {
            spdlog::debug("No UI pass drew the UI this frame, so endFrame draws it in a render pass of its own; Renderer::addUiPass after the tone map saves it.");
            ui->fallbackLogged = true;
        }
        const auto renderTarget = currentRenderTarget;
        const uint32_t face = currentFace;
        resetRenderTarget();
        beginPass("UI", {.loadColor = true, .encodedColor = true});
        drawUi();
        endPass();
        setRenderTarget(renderTarget, face);
    }

    void Renderer::setUiCallback(std::function<void()> callback)
    {
        if (!ui)
        {
            spdlog::warn("setUiCallback: the UI is off (RendererConfig::ui), so the callback never runs.");
            return;
        }
        ui->callback = std::move(callback);
    }

    ImGuiContext *Renderer::getUiContext() const
    {
        return ui ? ui->context : nullptr;
    }

    // A loaded texture that no material samples yet gets its bindless slot here, as a material would give it.
    uint64_t Renderer::getUiTexture(const TextureHandle &texture)
    {
        uint32_t index = getBindlessTextureIndex(texture);
        if (index == UINT32_MAX && texture.isValid() && isLoaded(texture))
            index = addBindlessTexture(bindlessDescriptorSet, texture);
        if (index == UINT32_MAX)
            return 0;
        // Tier B binds it in the UI pass's group (drawUi), which knows it by its slot.
        if (ui && ctx.bindsPassTextures())
            ui->shownTextures[index & ~SRGB_TEXTURE_BIT] = texture;
        return (static_cast<uint64_t>(index) + 1) | (isSrgb(ctx.getTextureDesc(texture).format) ? SRGB_TEXTURE_ID : 0);
    }
}
