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
            wgpuBindGroupRelease(block.bindGroup);
            wgpuBufferRelease(block.buffer);
        }
    }

    void WebGPUCommandBuffer::releaseEncoder()
    {
        if (pass != nullptr)
            wgpuRenderPassEncoderRelease(pass);
        if (encoder != nullptr)
            wgpuCommandEncoderRelease(encoder);
        pass = nullptr;
        encoder = nullptr;
    }

    // Recorded again each time it is used, like a Vulkan command buffer of RASM's: a command buffer ended and never
    // submitted is dropped.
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
        pushChanged = true;
        pipeline = nullptr;
        cullMode = CullMode::NONE;
        viewportSet = false;
        scissorSet = false;
        timestampPools.clear();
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

    WGPUCommandBuffer WebGPUCommandBuffer::takeFinished()
    {
        WGPUCommandBuffer taken = finished;
        finished = nullptr;
        return taken;
    }

    // WebGPU tracks every texture's use itself and moves it between layouts.
    bool WebGPUCommandBuffer::transitionTexture(Texture * /*texture*/, TextureUsage /*oldUsage*/, TextureUsage /*newUsage*/)
    {
        return true;
    }

    // Depth clears to 0: RASM's depth is reversed. A cube is drawn one face at a time, through its face's view.
    void WebGPUCommandBuffer::beginRendering(Texture *const *colorAttachments, uint32_t colorCount, Texture *depthAttachment, const glm::vec4 &clearColor, const AttachmentOps &ops, uint32_t face)
    {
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
        pushBound = false;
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

    void WebGPUCommandBuffer::bindPipeline(Pipeline *newPipeline)
    {
        pipeline = static_cast<WebGPUPipeline *>(newPipeline);
    }

    void WebGPUCommandBuffer::bindIndexBuffer(Buffer * /*buffer*/, uint64_t /*offset*/, Format /*indexType*/)
    {
        logNotYet("An index buffer", 11);
    }

    // The bindless set becomes bind groups per pass and material (phase 6 PR 10); the full-screen passes bind none.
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
    }

    // The pipeline of the bound cull mode, and the push constants: a new slot when they changed, bound again in a new pass.
    void WebGPUCommandBuffer::setDrawState()
    {
        WGPURenderPipeline renderPipeline = pipeline->render[static_cast<uint32_t>(cullMode)];
        if (renderPipeline != passPipeline)
        {
            wgpuRenderPassEncoderSetPipeline(pass, renderPipeline);
            passPipeline = renderPipeline;
        }
        if (!pushChanged && pushBound)
            return;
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
                const WGPUBindGroupEntry entry = {.binding = 0, .buffer = block.buffer, .offset = 0, .size = PUSH_CONSTANTS_BYTES};
                const WGPUBindGroupDescriptor groupDesc = {.label = toStringView(label), .layout = device.getPushConstantsLayout(), .entryCount = 1, .entries = &entry};
                block.bindGroup = wgpuDeviceCreateBindGroup(device.getWGPUDevice(), &groupDesc);
            }
            UniformBlock &block = uniforms[uniformBlock];
            pushOffset = block.used;
            std::memcpy(block.bytes.data() + pushOffset, pushData, PUSH_CONSTANTS_BYTES);
            block.used += slot;
            pushChanged = false;
        }
        wgpuRenderPassEncoderSetBindGroup(pass, PUSH_CONSTANTS_GROUP, uniforms[uniformBlock].bindGroup, 1, &pushOffset);
        pushBound = true;
    }

    void WebGPUCommandBuffer::draw(uint32_t vertexCount, uint32_t instanceCount)
    {
        if (pass == nullptr || pipeline == nullptr)
        {
            spdlog::error("WebGPU: a draw needs a render pass and a pipeline.");
            return;
        }
        setDrawState();
        wgpuRenderPassEncoderDraw(pass, vertexCount, instanceCount, 0, 0);
    }

    void WebGPUCommandBuffer::drawIndexed(uint32_t /*indexCount*/, uint32_t /*instanceCount*/, uint32_t /*vertexOffset*/, uint32_t /*firstIndex*/, uint32_t /*firstInstance*/)
    {
        logNotYet("An indexed draw", 11);
    }

    void WebGPUCommandBuffer::drawIndexedIndirect(Buffer * /*buffer*/, uint64_t /*offset*/, uint32_t /*drawCount*/, uint32_t /*stride*/)
    {
        logNotYet("An indirect draw", 11);
    }

    void WebGPUCommandBuffer::drawIndexedIndirectCount(Buffer * /*buffer*/, uint64_t /*offset*/, Buffer * /*countBuffer*/, uint64_t /*countOffset*/, uint32_t /*maxDrawCount*/, uint32_t /*stride*/)
    {
        logNotYet("An indirect draw with a count", 11);
    }

    void WebGPUCommandBuffer::drawMeshTasksIndirect(Buffer * /*buffer*/, uint64_t /*offset*/, uint32_t /*drawCount*/, uint32_t /*stride*/)
    {
        spdlog::error("WebGPU has no mesh shaders (Device::hasMeshShaders): the meshlets draw through vertex pulling.");
    }

    void WebGPUCommandBuffer::dispatch(uint32_t /*groupCountX*/, uint32_t /*groupCountY*/, uint32_t /*groupCountZ*/)
    {
        logNotYet("A dispatch", 10);
    }

    void WebGPUCommandBuffer::dispatchIndirect(Buffer * /*buffer*/, uint64_t /*offset*/)
    {
        logNotYet("An indirect dispatch", 11);
    }

    void WebGPUCommandBuffer::memoryBarrier(PipelineStage /*before*/, PipelineStage /*after*/) {}

    void WebGPUCommandBuffer::aliasingBarrier() {}

    // Offsets and sizes are multiples of 4 bytes (WebGPU's rule, which RASM's buffers keep).
    void WebGPUCommandBuffer::copyBuffers(Buffer *src, const BufferCopy *copies, uint32_t copyCount)
    {
        WGPUBuffer source = static_cast<WebGPUBuffer *>(src)->buffer;
        for (uint32_t i = 0; i < copyCount; ++i)
            wgpuCommandEncoderCopyBufferToBuffer(encoder, source, copies[i].srcOffset, static_cast<WebGPUBuffer *>(copies[i].dst)->buffer, copies[i].dstOffset, copies[i].size);
    }

    // Rows of blocks at TextureCopy::rowPitch, a multiple of 256 (DeviceFacts::copyRowAlignment); a mip's last row of
    // blocks may be partial in texels.
    void WebGPUCommandBuffer::copyToTextures(Buffer *src, const TextureCopy *copies, uint32_t copyCount)
    {
        WGPUBuffer source = static_cast<WebGPUBuffer *>(src)->buffer;
        for (uint32_t i = 0; i < copyCount; ++i)
        {
            const TextureCopy &copy = copies[i];
            auto *texture = static_cast<WebGPUTexture *>(copy.dst);
            const FormatBlock block = getFormatBlock(texture->desc.format);
            const uint32_t width = static_cast<uint32_t>(alignUp(std::max(1u, texture->desc.width >> copy.mip), block.width));
            const uint32_t mipHeight = static_cast<uint32_t>(alignUp(std::max(1u, texture->desc.height >> copy.mip), block.height));
            const uint32_t height = std::min(static_cast<uint32_t>(alignUp(copy.height, block.height)), mipHeight - copy.y);
            const WGPUTexelCopyBufferInfo from = {.layout = {.offset = copy.srcOffset, .bytesPerRow = copy.rowPitch, .rowsPerImage = height / block.height}, .buffer = source};
            const WGPUTexelCopyTextureInfo to = {.texture = texture->texture, .mipLevel = copy.mip, .origin = {.x = 0, .y = copy.y, .z = 0}, .aspect = WGPUTextureAspect_All};
            const WGPUExtent3D size = {.width = width, .height = height, .depthOrArrayLayers = 1};
            wgpuCommandEncoderCopyBufferToTexture(encoder, &from, &to, &size);
        }
    }

    // WebGPU copies rows at multiples of 256 bytes: a frame whose rows are not goes through a buffer of padded rows and
    // then a copy per row into dst, rows packed. The padded buffer is released at once: the command buffer keeps it.
    void WebGPUCommandBuffer::copyFromTexture(Texture *src, TextureUsage /*state*/, uint32_t layer, uint32_t mip, Buffer *dst, uint64_t dstOffset, uint32_t width, uint32_t height)
    {
        auto *texture = static_cast<WebGPUTexture *>(src);
        WGPUBuffer destination = static_cast<WebGPUBuffer *>(dst)->buffer;
        const uint32_t rowBytes = width * getFormatBlock(texture->desc.format).bytes;
        const bool packed = rowBytes % COPY_ROW_ALIGNMENT == 0;
        // The padded rows go on with a buffer copy per row, whose size WebGPU wants a multiple of 4 bytes.
        if (!packed && rowBytes % 4 != 0)
        {
            spdlog::error("WebGPU: a readback of '{}' with rows of {} bytes, not a multiple of 4, is not supported yet: it comes with phase 6 PR 10.", texture->desc.name, rowBytes);
            return;
        }
        const uint32_t rowPitch = static_cast<uint32_t>(alignUp(rowBytes, COPY_ROW_ALIGNMENT));
        WGPUBuffer rows = destination;
        if (!packed)
        {
            const std::string label = name + " Readback Rows";
            const WGPUBufferDescriptor rowsDesc = {.label = toStringView(label), .usage = WGPUBufferUsage_CopySrc | WGPUBufferUsage_CopyDst, .size = uint64_t{rowPitch} * height};
            rows = wgpuDeviceCreateBuffer(device.getWGPUDevice(), &rowsDesc);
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
        wgpuBufferRelease(rows);
    }

    // Core WebGPU writes timestamps at pass boundaries only: one between passes is the end of an empty compute pass,
    // which Dawn writes once the work before it is done (Vulkan: BOTTOM_OF_PIPE), as RASM's Vulkan timestamps wait for
    // every earlier command.
    void WebGPUCommandBuffer::writeTimestamp(QueryPool *pool, uint32_t index)
    {
        auto *webgpuPool = static_cast<WebGPUQueryPool *>(pool);
        if (pass != nullptr)
        {
            if (!warnedTimestampInPass)
                spdlog::error("WebGPU: a timestamp inside a render pass ('{}'): core WebGPU writes them at pass boundaries only.", name);
            warnedTimestampInPass = true;
            return;
        }
        const WGPUPassTimestampWrites writes = {.querySet = webgpuPool->querySet, .beginningOfPassWriteIndex = WGPU_QUERY_SET_INDEX_UNDEFINED, .endOfPassWriteIndex = index};
        const WGPUComputePassDescriptor passDesc = {.timestampWrites = &writes};
        WGPUComputePassEncoder computePass = wgpuCommandEncoderBeginComputePass(encoder, &passDesc);
        wgpuComputePassEncoderEnd(computePass);
        wgpuComputePassEncoderRelease(computePass);
        if (std::find(timestampPools.begin(), timestampPools.end(), webgpuPool) == timestampPools.end())
            timestampPools.push_back(webgpuPool);
    }
}
