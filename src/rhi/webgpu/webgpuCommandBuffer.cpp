#include "rhi/webgpu/webgpuCommandBuffer.h"
#include "rhi/webgpu/webgpuDevice.h"
#include "rhi/webgpu/webgpuUtils.h"

#include "spdlog/spdlog.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace rasm::rhi
{
    namespace
    {
        // Slots per block of the uniform ring: 64 KiB of 256-byte slots.
        constexpr uint32_t UNIFORM_BLOCK_SLOTS = 256;
        // A copy's rows between a texture and a buffer start at multiples of 256 bytes (WebGPU's bytesPerRow rule).
        constexpr uint32_t COPY_ROW_ALIGNMENT = 256;
        // A dispatch's three group counts, copied out of a pool (dispatchIndirect), at 16-byte steps.
        constexpr uint32_t DISPATCH_ARGUMENT_BYTES = 12;
        constexpr uint32_t DISPATCH_ARGUMENT_STRIDE = 16;
        constexpr uint32_t DISPATCH_ARGUMENTS_FIRST = 64;
        // A drawIndexedIndirect record's bytes: MultiDrawIndirect reads them packed.
        constexpr uint32_t INDEXED_INDIRECT_BYTES = 20;

        float encodeSrgb(float linear)
        {
            return linear <= 0.0031308f ? linear * 12.92f : 1.055f * std::pow(linear, 1.0f / 2.4f) - 0.055f;
        }

        uint64_t alignUp(uint64_t value, uint64_t alignment)
        {
            return (value + alignment - 1) / alignment * alignment;
        }

        WGPUTextureView attachmentView(const WebGPUTexture *texture, uint32_t face, bool encoded)
        {
            if (encoded && texture->encodedView != nullptr)
                return texture->encodedView;
            return texture->desc.cube ? texture->faceViews[face] : texture->view;
        }
    }

    WebGPUCommandBuffer::WebGPUCommandBuffer(WebGPUDevice &device, const std::string &name) : device(device), name(name) {}

    WebGPUCommandBuffer::~WebGPUCommandBuffer()
    {
        releaseEncoder();
        if (finished != nullptr)
            wgpuCommandBufferRelease(finished);
        for (UniformBlock &block : uniforms)
        {
            for (WGPUBindGroup group : block.groups)
            {
                if (group != nullptr)
                    wgpuBindGroupRelease(group);
            }
            wgpuBufferRelease(block.buffer);
        }
        for (WGPUBuffer buffer : {indirectArguments, readbackRows})
        {
            if (buffer != nullptr)
                wgpuBufferRelease(buffer);
        }
    }

    void WebGPUCommandBuffer::releaseEncoder()
    {
        if (pass != nullptr)
            wgpuRenderPassEncoderRelease(pass);
        if (computePass != nullptr)
            wgpuComputePassEncoderRelease(computePass);
        if (encoder != nullptr)
            wgpuCommandEncoderRelease(encoder);
        pass = nullptr;
        computePass = nullptr;
        encoder = nullptr;
    }

    // Recorded again each time it is used, like a Vulkan command buffer of RASM's: a command buffer ended and never
    // submitted is dropped. Its frame's fence was waited for, so the ring and the dispatch arguments are free again.
    bool WebGPUCommandBuffer::begin()
    {
        releaseEncoder();
        if (finished != nullptr)
            wgpuCommandBufferRelease(finished);
        finished = nullptr;
        const WGPUCommandEncoderDescriptor encoderDesc = {.label = toStringView(name)};
        encoder = wgpuDeviceCreateCommandEncoder(device.getWGPUDevice(), &encoderDesc);
        for (UniformBlock &block : uniforms)
            block.used = 0;
        uniformBlock = 0;
        sceneOffset = 0;
        pushChanged = true;
        pipeline = nullptr;
        computePipeline = nullptr;
        cullMode = CullMode::NONE;
        passGroup = nullptr;
        materialGroup = nullptr;
        std::fill(std::begin(materialTextures), std::end(materialTextures), nullptr);
        indexBuffer = nullptr;
        indirectUsed = 0;
        viewportSet = false;
        scissorSet = false;
        timestampPools.clear();
        readTargets.clear();
        return encoder != nullptr;
    }

    // The ring's used slots reach the buffer before the submit: the queue runs its writes before any later submit. The
    // timestamps go to their pools' readback buffers.
    bool WebGPUCommandBuffer::end()
    {
        if (encoder == nullptr)
            return false;
        if (pass != nullptr)
        {
            spdlog::error("WebGPU: '{}' ended inside a render pass.", name);
            endRendering();
        }
        endComputePass();
        for (UniformBlock &block : uniforms)
        {
            if (block.used > 0)
                wgpuQueueWriteBuffer(device.getWGPUQueue(), block.buffer, 0, block.bytes.data(), block.used);
        }
        for (WebGPUQueryPool *pool : timestampPools)
        {
            wgpuCommandEncoderResolveQuerySet(encoder, pool->querySet, 0, pool->count, pool->resolve, 0);
            wgpuCommandEncoderCopyBufferToBuffer(encoder, pool->resolve, 0, pool->readback, 0, uint64_t{pool->count} * sizeof(uint64_t));
            pool->written = true;
        }
        const WGPUCommandBufferDescriptor commandBufferDesc = {.label = toStringView(name)};
        finished = wgpuCommandEncoderFinish(encoder, &commandBufferDesc);
        releaseEncoder();
        return finished != nullptr;
    }

    // A buffer the host maps to read (not a pool's range, which a read copies out).
    void WebGPUCommandBuffer::addReadTarget(WebGPUBuffer *buffer)
    {
        if (buffer->desc.hostReadable && buffer->pool == NO_POOL && std::find(readTargets.begin(), readTargets.end(), buffer) == readTargets.end())
            readTargets.push_back(buffer);
    }

    // The queue takes no command buffer that writes a mapped buffer: the mappings end before the submit, and new ones are
    // asked for after it, before its fence's future, so they are there when the fence is.
    void WebGPUCommandBuffer::endMappings()
    {
        for (WebGPUBuffer *buffer : readTargets)
            device.endMapping(buffer->buffer, buffer->mapping);
        for (WebGPUQueryPool *pool : timestampPools)
            device.endMapping(pool->readback, pool->mapping);
    }

    void WebGPUCommandBuffer::beginMappings()
    {
        for (WebGPUBuffer *buffer : readTargets)
            device.beginMapping(buffer->buffer, buffer->mapping);
        for (WebGPUQueryPool *pool : timestampPools)
            device.beginMapping(pool->readback, pool->mapping);
    }

    WGPUCommandBuffer WebGPUCommandBuffer::takeFinished()
    {
        WGPUCommandBuffer taken = finished;
        finished = nullptr;
        return taken;
    }

    void WebGPUCommandBuffer::endComputePass()
    {
        if (computePass == nullptr)
            return;
        wgpuComputePassEncoderEnd(computePass);
        wgpuComputePassEncoderRelease(computePass);
        computePass = nullptr;
    }

    // WebGPU tracks every texture's use itself and moves it between layouts.
    bool WebGPUCommandBuffer::transitionTexture(Texture * /*texture*/, TextureUsage /*oldUsage*/, TextureUsage /*newUsage*/)
    {
        return true;
    }

    // Depth clears to 0: RASM's depth is reversed. A cube is drawn one face at a time, through its face's view.
    void WebGPUCommandBuffer::beginRendering(Texture *const *colorAttachments, uint32_t colorCount, Texture *depthAttachment, const glm::vec4 &clearColor, const AttachmentOps &ops, uint32_t face)
    {
        endComputePass();
        WGPURenderPassColorAttachment colors[MAX_COLOR_ATTACHMENTS] = {};
        for (uint32_t i = 0; i < colorCount; ++i)
        {
            const auto *color = static_cast<WebGPUTexture *>(colorAttachments[i]);
            const bool encoded = ops.encodedColor && i == 0 && color->encodedView != nullptr;
            const glm::vec4 clear = encoded ? glm::vec4(encodeSrgb(clearColor.r), encodeSrgb(clearColor.g), encodeSrgb(clearColor.b), clearColor.a) : clearColor;
            colors[i] = {.view = attachmentView(color, face, encoded),
                         .depthSlice = WGPU_DEPTH_SLICE_UNDEFINED,
                         .loadOp = ops.loadColor ? WGPULoadOp_Load : WGPULoadOp_Clear,
                         .storeOp = WGPUStoreOp_Store,
                         .clearValue = {.r = clear.r, .g = clear.g, .b = clear.b, .a = clear.a}};
        }
        WGPURenderPassDepthStencilAttachment depth = {};
        const auto *depthTexture = static_cast<WebGPUTexture *>(depthAttachment);
        if (depthTexture != nullptr)
        {
            // Stored only when a later pass loads or samples it (RenderGraph::assignAttachmentOps).
            const WGPULoadOp load = ops.loadDepth ? WGPULoadOp_Load : WGPULoadOp_Clear;
            const WGPUStoreOp store = ops.storeDepth ? WGPUStoreOp_Store : WGPUStoreOp_Discard;
            const bool stencil = hasStencilFormat(depthTexture->desc.format);
            depth = {.view = attachmentView(depthTexture, face, false),
                     .depthLoadOp = load,
                     .depthStoreOp = store,
                     .depthClearValue = 0.0f,
                     .stencilLoadOp = stencil ? load : WGPULoadOp_Undefined,
                     .stencilStoreOp = stencil ? store : WGPUStoreOp_Undefined};
        }
        const WGPURenderPassDescriptor passDesc = {.colorAttachmentCount = colorCount,
                                                   .colorAttachments = colors,
                                                   .depthStencilAttachment = depthTexture != nullptr ? &depth : nullptr};
        pass = wgpuCommandEncoderBeginRenderPass(encoder, &passDesc);
        passPipeline = nullptr;
        passDepthOrSample = false;
        bound = {};
        indexBound = false;
        // A material group is a pass's own: the last pass's may hold this pass's attachments.
        std::fill(std::begin(attachments), std::end(attachments), nullptr);
        std::copy(colorAttachments, colorAttachments + colorCount, attachments);
        attachments[MAX_COLOR_ATTACHMENTS] = depthAttachment;
        materialGroup = nullptr;
        std::fill(std::begin(materialTextures), std::end(materialTextures), nullptr);
        if (viewportSet)
            wgpuRenderPassEncoderSetViewport(pass, viewport[0], viewport[1], viewport[2], viewport[3], viewport[4], viewport[5]);
        if (scissorSet)
            wgpuRenderPassEncoderSetScissorRect(pass, scissor[0], scissor[1], scissor[2], scissor[3]);
        viewportSet = false;
        scissorSet = false;
    }

    void WebGPUCommandBuffer::endRendering()
    {
        if (pass == nullptr)
            return;
        wgpuRenderPassEncoderEnd(pass);
        wgpuRenderPassEncoderRelease(pass);
        pass = nullptr;
        std::fill(std::begin(attachments), std::end(attachments), nullptr);
        // A dispatch after the pass binds the empty material group: the last material may sample its storage images.
        materialGroup = nullptr;
        std::fill(std::begin(materialTextures), std::end(materialTextures), nullptr);
    }

    // RASM's clip space is Y-up, as WebGPU's is: no flip (Vulkan's viewport has a negative height, D8). Set outside a
    // pass, it applies to the next one.
    void WebGPUCommandBuffer::setViewport(float x, float y, float width, float height, float minDepth, float maxDepth)
    {
        if (pass != nullptr)
        {
            wgpuRenderPassEncoderSetViewport(pass, x, y, width, height, minDepth, maxDepth);
            return;
        }
        const float values[6] = {x, y, width, height, minDepth, maxDepth};
        std::memcpy(viewport, values, sizeof(viewport));
        viewportSet = true;
    }

    // WebGPU's rectangle starts at 0: a part left of or above the target is cut off, as Vulkan and D3D12 cut it.
    void WebGPUCommandBuffer::setScissor(int32_t x, int32_t y, uint32_t width, uint32_t height)
    {
        const uint32_t left = static_cast<uint32_t>(std::max(x, 0));
        const uint32_t top = static_cast<uint32_t>(std::max(y, 0));
        width -= std::min(width, left - static_cast<uint32_t>(x));
        height -= std::min(height, top - static_cast<uint32_t>(y));
        if (pass != nullptr)
        {
            wgpuRenderPassEncoderSetScissorRect(pass, left, top, width, height);
            return;
        }
        scissor[0] = left;
        scissor[1] = top;
        scissor[2] = width;
        scissor[3] = height;
        scissorSet = true;
    }

    // The next draw binds the render pipeline of the new cull mode.
    void WebGPUCommandBuffer::setCullMode(CullMode mode)
    {
        cullMode = mode;
    }

    // Compute has its own bind point, as on Vulkan: binding one leaves the graphics pipeline for the pass's next draws.
    void WebGPUCommandBuffer::bindPipeline(Pipeline *newPipeline)
    {
        auto *webgpuPipeline = static_cast<WebGPUPipeline *>(newPipeline);
        if (webgpuPipeline->compute != nullptr)
            computePipeline = webgpuPipeline;
        else
            pipeline = webgpuPipeline;
    }

    // The index buffer is state of a render pass: set again in the next pass that draws indexed.
    void WebGPUCommandBuffer::bindIndexBuffer(Buffer *buffer, uint64_t offset, Format indexType)
    {
        indexBuffer = static_cast<WebGPUBuffer *>(buffer);
        indexOffset = offset;
        indexFormat = indexType == Format::U16_UINT ? WGPUIndexFormat_Uint16 : WGPUIndexFormat_Uint32;
        indexBound = false;
    }

    // Tier B has no bindless set: a pass's textures are group 1 (setPassTextures).
    void WebGPUCommandBuffer::bindDescriptorSet(Pipeline * /*pipeline*/, DescriptorSet * /*descriptorSet*/, uint32_t /*setIndex*/) {}

    void WebGPUCommandBuffer::pushConstants(Pipeline * /*pipeline*/, const void *data, uint32_t size, uint32_t offset)
    {
        if (offset + size > PUSH_CONSTANTS_BYTES)
        {
            spdlog::error("WebGPU: push constants take at most {} bytes ({} at offset {}).", PUSH_CONSTANTS_BYTES, size, offset);
            return;
        }
        std::memcpy(pushData + offset, data, size);
        pushChanged = true;
        // RASM's push constants start with the view's scene data (core.slang's PushConstants::scene), which shaders read
        // through binding 8 (gSceneData): its offset there, as D3D12 binds b2.
        if (offset == 0 && size >= sizeof(uint64_t))
        {
            uint64_t reference = 0;
            std::memcpy(&reference, data, sizeof(reference));
            sceneOffset = device.getBindings().findUniformOffset(reference);
        }
    }

    void WebGPUCommandBuffer::setPassTextures(const PassTextures &passTextures)
    {
        passGroup = device.getBindings().getPassGroup(passTextures);
    }

    // The scene calls it per draw slot, mostly with the material it bound last: the group is looked up only for new textures.
    // A texture the pass draws into is left out, and samples as 0: WebGPU refuses a texture bound and drawn into in one
    // pass (a material that shows a view's target, drawn into that target), where Vulkan reads it as it is.
    void WebGPUCommandBuffer::setMaterialTextures(Texture *const *textures, uint32_t count)
    {
        Texture *named[MATERIAL_GROUP_TEXTURES] = {};
        for (uint32_t i = 0; i < std::min(count, MATERIAL_GROUP_TEXTURES); ++i)
            named[i] = std::find(std::begin(attachments), std::end(attachments), textures[i]) == std::end(attachments) ? textures[i] : nullptr;
        if (materialGroup != nullptr && std::equal(std::begin(named), std::end(named), std::begin(materialTextures)))
            return;
        std::copy(std::begin(named), std::end(named), std::begin(materialTextures));
        materialGroup = device.getBindings().getMaterialGroup(named, MATERIAL_GROUP_TEXTURES);
    }

    // Group 0 of the slot that holds the push constants: a new slot when they changed. A block's groups are made again
    // when a storage pool was added since, so the pools they bind are all there are.
    WGPUBindGroup WebGPUCommandBuffer::takePushSlot(LayoutKind kind)
    {
        WebGPUBindings &bindings = device.getBindings();
        if (pushChanged)
        {
            const uint32_t slot = device.getUniformAlignment();
            if (uniformBlock < uniforms.size() && uniforms[uniformBlock].used + slot > uniforms[uniformBlock].bytes.size())
                ++uniformBlock;
            if (uniformBlock == uniforms.size())
            {
                UniformBlock &block = uniforms.emplace_back();
                block.bytes.resize(size_t{slot} * UNIFORM_BLOCK_SLOTS);
                const std::string label = name + " Push Constants " + std::to_string(uniformBlock);
                const WGPUBufferDescriptor bufferDesc = {.label = toStringView(label), .usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst, .size = block.bytes.size()};
                block.buffer = wgpuDeviceCreateBuffer(device.getWGPUDevice(), &bufferDesc);
            }
            UniformBlock &block = uniforms[uniformBlock];
            pushOffset = block.used;
            std::memcpy(block.bytes.data() + pushOffset, pushData, PUSH_CONSTANTS_BYTES);
            block.used += slot;
            pushChanged = false;
        }
        UniformBlock &block = uniforms[uniformBlock];
        if (block.generation != bindings.getPoolGeneration())
        {
            for (WGPUBindGroup &group : block.groups)
            {
                if (group != nullptr)
                    wgpuBindGroupRelease(group);
                group = nullptr;
            }
            block.generation = bindings.getPoolGeneration();
        }
        WGPUBindGroup &group = block.groups[static_cast<uint32_t>(kind)];
        if (group == nullptr)
            group = bindings.createPoolGroup(block.buffer, kind);
        return group;
    }

    // Sets a group on the open pass where it, or its dynamic offset, changed.
    void WebGPUCommandBuffer::bindGroup(uint32_t index, WGPUBindGroup group, const uint32_t *offsets, uint32_t offsetCount)
    {
        uint32_t *boundOffsets = bound.offsets[index];
        if (bound.groups[index] == group && std::equal(offsets, offsets + offsetCount, boundOffsets))
            return;
        bound.groups[index] = group;
        std::copy(offsets, offsets + offsetCount, boundOffsets);
        if (pass != nullptr)
            wgpuRenderPassEncoderSetBindGroup(pass, index, group, offsetCount, offsets);
        else
            wgpuComputePassEncoderSetBindGroup(computePass, index, group, offsetCount, offsets);
    }

    // The render pipeline of the bound cull mode, the four groups (group 3's draw index 0) and the index buffer.
    bool WebGPUCommandBuffer::setDrawState()
    {
        if (pass == nullptr || pipeline == nullptr || pipeline->render[0] == nullptr)
        {
            spdlog::error("WebGPU: a draw needs a render pass and a graphics pipeline.");
            return false;
        }
        WebGPUBindings &bindings = device.getBindings();
        WGPURenderPipeline renderPipeline = pipeline->render[static_cast<uint32_t>(cullMode)];
        if (renderPipeline != passPipeline)
        {
            wgpuRenderPassEncoderSetPipeline(pass, renderPipeline);
            passPipeline = renderPipeline;
            // Dawn's Vulkan backend gives a pipeline that writes frag_depth (the points) or shades per sample a
            // VkPipelineLayout of its own (its internal immediate data), and on a switch to or from one binds again only the
            // groups set since, as dynamic offsets: every group has one (the slots' 0), and all are set again (B53).
            if (pipeline->depthOrSample != passDepthOrSample)
                bound = {};
            passDepthOrSample = pipeline->depthOrSample;
        }
        WGPUBindGroup pushGroup = takePushSlot(LayoutKind::RENDER); // before pushOffset, which it moves
        const uint32_t poolOffsets[2] = {pushOffset, sceneOffset};
        bindGroup(0, pushGroup, poolOffsets, 2);
        // Until a pass names textures, the empty slots' groups, looked up once.
        passGroup = passGroup != nullptr ? passGroup : bindings.getPassGroup({});
        materialGroup = materialGroup != nullptr ? materialGroup : bindings.getMaterialGroup(nullptr, 0);
        const uint32_t slotsOffset = 0;
        bindGroup(1, passGroup, &slotsOffset, 1);
        bindGroup(2, materialGroup, &slotsOffset, 1);
        const uint32_t drawOffset = 0;
        bindGroup(3, bindings.getDrawGroup(), &drawOffset, 1);
        if (indexBuffer != nullptr && !indexBound)
        {
            wgpuRenderPassEncoderSetIndexBuffer(pass, indexBuffer->buffer, indexFormat, indexBuffer->offset + indexOffset, indexBuffer->desc.size - indexOffset);
            indexBound = true;
        }
        return true;
    }

    // A compute pass opens at the first dispatch after anything else; WebGPU orders the dispatches' writes and reads.
    bool WebGPUCommandBuffer::setDispatchState()
    {
        if (pass != nullptr || computePipeline == nullptr)
        {
            spdlog::error("WebGPU: a dispatch needs a compute pipeline, outside a render pass.");
            return false;
        }
        if (computePass == nullptr)
        {
            computePass = wgpuCommandEncoderBeginComputePass(encoder, nullptr);
            passCompute = nullptr;
            bound = {};
        }
        WebGPUBindings &bindings = device.getBindings();
        if (computePipeline->compute != passCompute)
        {
            wgpuComputePassEncoderSetPipeline(computePass, computePipeline->compute);
            passCompute = computePipeline->compute;
        }
        WGPUBindGroup pushGroup = takePushSlot(LayoutKind::COMPUTE); // before pushOffset, which it moves
        const uint32_t poolOffsets[2] = {pushOffset, sceneOffset};
        bindGroup(0, pushGroup, poolOffsets, 2);
        // Until a pass names textures, the empty slots' groups, looked up once.
        passGroup = passGroup != nullptr ? passGroup : bindings.getPassGroup({});
        materialGroup = materialGroup != nullptr ? materialGroup : bindings.getMaterialGroup(nullptr, 0);
        const uint32_t slotsOffset = 0;
        bindGroup(1, passGroup, &slotsOffset, 1);
        bindGroup(2, materialGroup, &slotsOffset, 1);
        const uint32_t drawOffset = 0;
        bindGroup(3, bindings.getDrawGroup(), &drawOffset, 1);
        return true;
    }

    void WebGPUCommandBuffer::draw(uint32_t vertexCount, uint32_t instanceCount)
    {
        if (setDrawState())
            wgpuRenderPassEncoderDraw(pass, vertexCount, instanceCount, 0, 0);
    }

    void WebGPUCommandBuffer::drawIndexed(uint32_t indexCount, uint32_t instanceCount, uint32_t vertexOffset, uint32_t firstIndex, uint32_t firstInstance)
    {
        if (setDrawState())
            wgpuRenderPassEncoderDrawIndexed(pass, indexCount, instanceCount, firstIndex, static_cast<int32_t>(vertexOffset), firstInstance);
    }

    // Tier B's shaders find a draw's data by its instance index (getSceneDrawIndex, getIndirectInstanceIndex), never by its
    // index in the call, so the draws of a call share one state: one MultiDrawIndirect where the device has it (Dawn's,
    // experimental), else core WebGPU's one indirect draw per record. A render pass may read a pool as indirect arguments,
    // as it reads the pools read-only.
    void WebGPUCommandBuffer::drawIndexedIndirect(Buffer *buffer, uint64_t offset, uint32_t drawCount, uint32_t stride)
    {
        const auto *webgpuBuffer = static_cast<WebGPUBuffer *>(buffer);
        if (drawCount == 0 || !setDrawState())
            return;
        if (drawCount > 1 && stride == INDEXED_INDIRECT_BYTES && device.hasMultiDraw())
        {
            wgpuRenderPassEncoderMultiDrawIndexedIndirect(pass, webgpuBuffer->buffer, webgpuBuffer->offset + offset, drawCount, nullptr, 0);
            return;
        }
        for (uint32_t i = 0; i < drawCount; ++i)
            wgpuRenderPassEncoderDrawIndexedIndirect(pass, webgpuBuffer->buffer, webgpuBuffer->offset + offset + uint64_t{i} * stride);
    }

    // Core WebGPU has no draw count (DeviceFacts::indirectDrawCount): the scene culls into draw slots and draws their
    // records one by one; a pass that still asks for a count (glyphs, particles, phase 6 PR 12) draws nothing.
    void WebGPUCommandBuffer::drawIndexedIndirectCount(Buffer * /*buffer*/, uint64_t /*offset*/, Buffer * /*countBuffer*/, uint64_t /*countOffset*/, uint32_t /*maxDrawCount*/, uint32_t /*stride*/)
    {
        if (!warnedIndirectCount)
            spdlog::error("WebGPU: '{}' records an indirect draw with a count, which WebGPU lacks (DeviceFacts::indirectDrawCount): it draws nothing.", name);
        warnedIndirectCount = true;
    }

    void WebGPUCommandBuffer::drawMeshTasksIndirect(Buffer * /*buffer*/, uint64_t /*offset*/, uint32_t /*drawCount*/, uint32_t /*stride*/)
    {
        spdlog::error("WebGPU has no mesh shaders (Device::hasMeshShaders): the meshlets draw through vertex pulling.");
    }

    void WebGPUCommandBuffer::dispatch(uint32_t groupCountX, uint32_t groupCountY, uint32_t groupCountZ)
    {
        if (setDispatchState())
            wgpuComputePassEncoderDispatchWorkgroups(computePass, groupCountX, groupCountY, groupCountZ);
    }

    // A dispatch's pools are read-write, and a buffer may not be read-write and indirect arguments in one dispatch, so
    // arguments in a pool are copied to a buffer of the command buffer's own first, between two compute passes.
    void WebGPUCommandBuffer::dispatchIndirect(Buffer *buffer, uint64_t offset)
    {
        const auto *webgpuBuffer = static_cast<WebGPUBuffer *>(buffer);
        WGPUBuffer arguments = webgpuBuffer->buffer;
        uint64_t argumentsOffset = webgpuBuffer->offset + offset;
        if (webgpuBuffer->pool != NO_POOL)
        {
            endComputePass();
            if (indirectUsed == indirectCapacity)
            {
                // The arguments copied so far stay in the old buffer, which the encoder keeps alive.
                indirectCapacity = std::max(indirectCapacity * 2, DISPATCH_ARGUMENTS_FIRST);
                indirectUsed = 0;
                if (indirectArguments != nullptr)
                    wgpuBufferRelease(indirectArguments);
                const std::string label = name + " Dispatch Arguments";
                const WGPUBufferDescriptor desc = {.label = toStringView(label), .usage = WGPUBufferUsage_Indirect | WGPUBufferUsage_CopyDst, .size = uint64_t{indirectCapacity} * DISPATCH_ARGUMENT_STRIDE};
                indirectArguments = wgpuDeviceCreateBuffer(device.getWGPUDevice(), &desc);
            }
            const uint64_t slot = uint64_t{indirectUsed++} * DISPATCH_ARGUMENT_STRIDE;
            wgpuCommandEncoderCopyBufferToBuffer(encoder, webgpuBuffer->buffer, argumentsOffset, indirectArguments, slot, DISPATCH_ARGUMENT_BYTES);
            arguments = indirectArguments;
            argumentsOffset = slot;
        }
        if (setDispatchState())
            wgpuComputePassEncoderDispatchWorkgroupsIndirect(computePass, arguments, argumentsOffset);
    }

    void WebGPUCommandBuffer::memoryBarrier(PipelineStage /*before*/, PipelineStage /*after*/) {}

    void WebGPUCommandBuffer::aliasingBarrier() {}

    // Offsets and sizes are multiples of 4 bytes (WebGPU's rule, which RASM's buffers keep); a pool's range starts at its
    // offset. WebGPU copies nothing within one buffer, so a copy between two ranges of a pool goes through a buffer of its
    // own, which the command buffer keeps alive.
    void WebGPUCommandBuffer::copyBuffers(Buffer *src, const BufferCopy *copies, uint32_t copyCount)
    {
        endComputePass();
        const auto *source = static_cast<WebGPUBuffer *>(src);
        for (uint32_t i = 0; i < copyCount; ++i)
        {
            const BufferCopy &copy = copies[i];
            auto *destination = static_cast<WebGPUBuffer *>(copy.dst);
            addReadTarget(destination);
            if (source->buffer != destination->buffer)
            {
                wgpuCommandEncoderCopyBufferToBuffer(encoder, source->buffer, source->offset + copy.srcOffset, destination->buffer, destination->offset + copy.dstOffset, copy.size);
                continue;
            }
            // A fixed label: a frame's copies make no string (the image tests' steady frames allocate nothing).
            const WGPUBufferDescriptor betweenDesc = {.label = toStringView("Copy Within A Pool"), .usage = WGPUBufferUsage_CopySrc | WGPUBufferUsage_CopyDst, .size = copy.size};
            WGPUBuffer between = wgpuDeviceCreateBuffer(device.getWGPUDevice(), &betweenDesc);
            wgpuCommandEncoderCopyBufferToBuffer(encoder, source->buffer, source->offset + copy.srcOffset, between, 0, copy.size);
            wgpuCommandEncoderCopyBufferToBuffer(encoder, between, 0, destination->buffer, destination->offset + copy.dstOffset, copy.size);
            wgpuBufferRelease(between);
        }
    }

    // Rows of blocks at TextureCopy::rowPitch, a multiple of 256 (DeviceFacts::copyRowAlignment); a mip's last row of
    // blocks may be partial in texels.
    void WebGPUCommandBuffer::copyToTextures(Buffer *src, const TextureCopy *copies, uint32_t copyCount)
    {
        endComputePass();
        const auto *source = static_cast<WebGPUBuffer *>(src);
        for (uint32_t i = 0; i < copyCount; ++i)
        {
            const TextureCopy &copy = copies[i];
            auto *texture = static_cast<WebGPUTexture *>(copy.dst);
            const FormatBlock block = getFormatBlock(texture->desc.format);
            const uint32_t width = static_cast<uint32_t>(alignUp(std::max(1u, texture->desc.width >> copy.mip), block.width));
            const uint32_t mipHeight = static_cast<uint32_t>(alignUp(std::max(1u, texture->desc.height >> copy.mip), block.height));
            const uint32_t height = std::min(static_cast<uint32_t>(alignUp(copy.height, block.height)), mipHeight - copy.y);
            const WGPUTexelCopyBufferInfo from = {.layout = {.offset = source->offset + copy.srcOffset, .bytesPerRow = copy.rowPitch, .rowsPerImage = height / block.height},
                                                  .buffer = source->buffer};
            const WGPUTexelCopyTextureInfo to = {.texture = texture->texture, .mipLevel = copy.mip, .origin = {.x = 0, .y = copy.y, .z = 0}, .aspect = WGPUTextureAspect_All};
            const WGPUExtent3D size = {.width = width, .height = height, .depthOrArrayLayers = 1};
            wgpuCommandEncoderCopyBufferToTexture(encoder, &from, &to, &size);
        }
    }

    // WebGPU copies rows at multiples of 256 bytes: a frame whose rows are not goes through a buffer of padded rows and
    // then a copy per row into dst, rows packed. The padded rows' buffer stays with the command buffer for the next readback.
    void WebGPUCommandBuffer::copyFromTexture(Texture *src, TextureUsage /*state*/, uint32_t layer, uint32_t mip, Buffer *dst, uint64_t dstOffset, uint32_t width, uint32_t height)
    {
        endComputePass();
        auto *texture = static_cast<WebGPUTexture *>(src);
        auto *destinationBuffer = static_cast<WebGPUBuffer *>(dst);
        addReadTarget(destinationBuffer);
        WGPUBuffer destination = destinationBuffer->buffer;
        dstOffset += destinationBuffer->offset;
        const uint32_t rowBytes = width * getFormatBlock(texture->desc.format).bytes;
        const bool packed = rowBytes % COPY_ROW_ALIGNMENT == 0;
        // The padded rows go on with a buffer copy per row, whose size WebGPU wants a multiple of 4 bytes.
        if (!packed && rowBytes % 4 != 0)
        {
            spdlog::error("WebGPU: a readback of '{}' with rows of {} bytes, not a multiple of 4, is not supported.", texture->desc.name, rowBytes);
            return;
        }
        const uint32_t rowPitch = static_cast<uint32_t>(alignUp(rowBytes, COPY_ROW_ALIGNMENT));
        // The padded rows go to a buffer kept for the next readbacks (picks read back every frame); WebGPU runs the copies
        // in order, so the readbacks of one command buffer may share it.
        WGPUBuffer rows = destination;
        if (!packed)
        {
            const uint64_t rowsSize = uint64_t{rowPitch} * height;
            if (readbackRowsSize < rowsSize)
            {
                if (readbackRows != nullptr)
                    wgpuBufferRelease(readbackRows);
                readbackRowsSize = std::max(rowsSize, readbackRowsSize * 2);
                const WGPUBufferDescriptor rowsDesc = {.label = toStringView("Readback Rows"), .usage = WGPUBufferUsage_CopySrc | WGPUBufferUsage_CopyDst, .size = readbackRowsSize};
                readbackRows = wgpuDeviceCreateBuffer(device.getWGPUDevice(), &rowsDesc);
            }
            rows = readbackRows;
        }
        const WGPUTexelCopyTextureInfo from = {.texture = texture->texture,
                                               .mipLevel = mip,
                                               .origin = {.x = 0, .y = 0, .z = layer},
                                               .aspect = isDepthFormat(texture->desc.format) ? WGPUTextureAspect_DepthOnly : WGPUTextureAspect_All};
        const WGPUTexelCopyBufferInfo to = {.layout = {.offset = packed ? dstOffset : 0, .bytesPerRow = rowPitch, .rowsPerImage = height}, .buffer = rows};
        const WGPUExtent3D size = {.width = width, .height = height, .depthOrArrayLayers = 1};
        wgpuCommandEncoderCopyTextureToBuffer(encoder, &from, &to, &size);
        if (packed)
            return;
        for (uint32_t row = 0; row < height; ++row)
            wgpuCommandEncoderCopyBufferToBuffer(encoder, rows, uint64_t{row} * rowPitch, destination, dstOffset + uint64_t{row} * rowBytes, rowBytes);
    }

    // Core WebGPU writes timestamps at pass boundaries only: one between passes is the end of an empty compute pass,
    // which Dawn writes once the work before it is done (Vulkan: BOTTOM_OF_PIPE), as RASM's Vulkan timestamps wait for
    // every earlier command. One inside a render pass (the glyphs' and particles' timers, in the scene's passes) is left
    // out: that timer reads 0, and its time counts in its pass's. Where the device has Dawn's timestamps inside passes
    // (experimental, D82), every timestamp is written where it is, in a pass or between passes, with no empty pass.
    void WebGPUCommandBuffer::writeTimestamp(QueryPool *pool, uint32_t index)
    {
        auto *webgpuPool = static_cast<WebGPUQueryPool *>(pool);
        if (std::find(timestampPools.begin(), timestampPools.end(), webgpuPool) == timestampPools.end())
            timestampPools.push_back(webgpuPool);
        if (device.hasTimestampsInPasses())
        {
            if (pass != nullptr)
                wgpuRenderPassEncoderWriteTimestamp(pass, webgpuPool->querySet, index);
            else if (computePass != nullptr)
                wgpuComputePassEncoderWriteTimestamp(computePass, webgpuPool->querySet, index);
            else
                wgpuCommandEncoderWriteTimestamp(encoder, webgpuPool->querySet, index);
            return;
        }
        if (pass != nullptr)
        {
            if (!warnedTimestampInPass)
                spdlog::info("WebGPU: timers inside a render pass read 0 ('{}'): core WebGPU writes timestamps at pass boundaries only.", name);
            warnedTimestampInPass = true;
            return;
        }
        endComputePass();
        const WGPUPassTimestampWrites writes = {.querySet = webgpuPool->querySet, .beginningOfPassWriteIndex = WGPU_QUERY_SET_INDEX_UNDEFINED, .endOfPassWriteIndex = index};
        const WGPUComputePassDescriptor passDesc = {.timestampWrites = &writes};
        WGPUComputePassEncoder timestampPass = wgpuCommandEncoderBeginComputePass(encoder, &passDesc);
        wgpuComputePassEncoderEnd(timestampPass);
        wgpuComputePassEncoderRelease(timestampPass);
    }
}
