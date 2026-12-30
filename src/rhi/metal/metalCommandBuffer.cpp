#include "rhi/metal/metalCommandBuffer.h"
#include "rhi/metal/metalDevice.h"
#include "rhi/metal/metalUtils.h"

#include "spdlog/spdlog.h"

#include <algorithm>
#include <cstring>

namespace rasm::rhi
{
    namespace
    {
        constexpr uint32_t CONSTANT_BLOCK_BYTES = 64 * 1024;
        // Every earlier stage of the queue before any of the encoder's.
        constexpr MTL::Stages RENDER_STAGES = MTL::StageVertex | MTL::StageObject | MTL::StageMesh | MTL::StageFragment;
        constexpr MTL::Stages COMPUTE_STAGES = MTL::StageDispatch | MTL::StageBlit;

        struct DrawConstants
        {
            uint32_t drawIndex = 0;
            uint32_t firstInstance = 0;
        };
    }

    namespace
    {
        MTL::CullMode toCullMode(CullMode mode)
        {
            switch (mode)
            {
            case CullMode::FRONT:
                return MTL::CullModeFront;
            case CullMode::BACK:
                return MTL::CullModeBack;
            default:
                return MTL::CullModeNone;
            }
        }

        uint32_t getIndexBytes(MTL::IndexType type)
        {
            return type == MTL::IndexTypeUInt16 ? 2 : 4;
        }

        MTL4::ArgumentTable *newArgumentTable(MTL::Device *device)
        {
            auto *tableDesc = MTL4::ArgumentTableDescriptor::alloc()->init();
            tableDesc->setMaxBufferBindCount(ARGUMENT_BUFFERS);
            NS::Error *error = nullptr;
            MTL4::ArgumentTable *table = device->newArgumentTable(tableDesc, &error);
            tableDesc->release();
            if (table == nullptr)
                spdlog::error("Metal: failed to create an argument table: {}", getErrorText(error));
            return table;
        }
    }

    MetalCommandBuffer::MetalCommandBuffer(MetalDevice &device, const std::string &name) : device(device), name(name) {}

    MetalCommandBuffer::~MetalCommandBuffer()
    {
        if (renderEncoder != nullptr)
            renderEncoder->release();
        if (computeEncoder != nullptr)
            computeEncoder->release();
        for (MTL::Buffer *block : constantBlocks)
            block->release();
        if (renderTable != nullptr)
            renderTable->release();
        if (computeTable != nullptr)
            computeTable->release();
        if (commandBuffer != nullptr)
            commandBuffer->release();
        if (allocator != nullptr)
            allocator->release();
    }

    bool MetalCommandBuffer::initialize()
    {
        AutoreleaseScope scope;
        MTL::Device *mtlDevice = device.getMTLDevice();
        allocator = mtlDevice->newCommandAllocator();
        commandBuffer = mtlDevice->newCommandBuffer();
        renderTable = newArgumentTable(mtlDevice);
        computeTable = newArgumentTable(mtlDevice);
        if (allocator == nullptr || commandBuffer == nullptr || renderTable == nullptr || computeTable == nullptr)
        {
            spdlog::error("Metal: failed to create the command buffer '{}'.", name);
            return false;
        }
        commandBuffer->setLabel(toNSString(name));
        return true;
    }

    MTL4::CommandBuffer *MetalCommandBuffer::getMTLCommandBuffer() const
    {
        return commandBuffer;
    }

    bool MetalCommandBuffer::isRecording(const char *what) const
    {
        if (!recording)
            spdlog::error("Metal: {} on the command buffer '{}', which is not recording.", what, name);
        return recording;
    }

    // The last submit of this command buffer is done (RenderContext waited for its fence), so its commands and constant
    // slots may be written again.
    bool MetalCommandBuffer::begin()
    {
        allocator->reset();
        commandBuffer->beginCommandBuffer(allocator);
        recording = true;
        constantBlock = 0;
        constantUsed = 0;
        pushChanged = true;
        pushAddress = 0;
        renderPipeline = nullptr;
        computePipeline = nullptr;
        indexBuffer = nullptr;
        viewportSet = false;
        scissorSet = false;
        aliased = false;
        cullMode = CullMode::NONE;
        return true;
    }

    bool MetalCommandBuffer::end()
    {
        if (!isRecording("end"))
            return false;
        if (renderEncoder != nullptr)
        {
            spdlog::error("Metal: the command buffer '{}' ended inside a render pass.", name);
            endRendering();
        }
        endCompute();
        commandBuffer->endCommandBuffer();
        recording = false;
        return true;
    }

    // Metal keeps no layouts: a transition only makes the next dispatch of the encoder wait, as memoryBarrier does.
    bool MetalCommandBuffer::transitionTexture(Texture * /*texture*/, TextureUsage /*oldUsage*/, TextureUsage newUsage)
    {
        computeWaits = true;
        return newUsage != TextureUsage::UNKNOWN;
    }

    uint64_t MetalCommandBuffer::takeConstantSlot(const void *data, uint32_t size)
    {
        if (constantUsed + CONSTANT_SLOT_BYTES > CONSTANT_BLOCK_BYTES)
        {
            ++constantBlock;
            constantUsed = 0;
        }
        if (constantBlock == constantBlocks.size())
        {
            MTL::Buffer *block = device.getMTLDevice()->newBuffer(CONSTANT_BLOCK_BYTES, MTL::ResourceStorageModeShared | MTL::ResourceHazardTrackingModeUntracked |
                                                                                            MTL::ResourceCPUCacheModeWriteCombined);
            device.makeResident(block);
            constantBlocks.push_back(block);
        }
        MTL::Buffer *block = constantBlocks[constantBlock];
        std::memcpy(static_cast<uint8_t *>(block->contents()) + constantUsed, data, std::min(size, CONSTANT_SLOT_BYTES));
        const uint64_t address = block->gpuAddress() + constantUsed;
        constantUsed += CONSTANT_SLOT_BYTES;
        return address;
    }

    // A draw or dispatch whose push constants changed takes a new slot; a table holds the last slot it was given.
    void MetalCommandBuffer::bindPushConstants(MTL4::ArgumentTable *table, uint64_t &boundAddress)
    {
        if (pushChanged)
        {
            pushAddress = takeConstantSlot(pushData, PUSH_CONSTANTS_SIZE);
            pushChanged = false;
        }
        if (boundAddress != pushAddress)
        {
            table->setAddress(pushAddress, PUSH_CONSTANTS_INDEX);
            boundAddress = pushAddress;
        }
    }

    void MetalCommandBuffer::setDrawIndex(uint32_t drawIndex)
    {
        const uint64_t address = device.getDrawIndexConstants(drawIndex);
        const DrawConstants constants = {.drawIndex = drawIndex};
        renderTable->setAddress(address != 0 ? address : takeConstantSlot(&constants, sizeof(constants)), DRAW_CONSTANTS_INDEX);
    }

    // A render encoder per pass. Color 0 goes through its UNORM view when ops ask (encodedColor); the depth clears to 0,
    // reversed-Z's far plane.
    void MetalCommandBuffer::beginRendering(Texture *const *colorAttachments, uint32_t colorCount, Texture *depthAttachment, const glm::vec4 &clearColor, const AttachmentOps &ops, uint32_t face)
    {
        if (!isRecording("beginRendering"))
            return;
        endCompute();
        AutoreleaseScope scope;
        auto *pass = MTL4::RenderPassDescriptor::alloc()->init();
        targetWidth = 0;
        targetHeight = 0;
        for (uint32_t i = 0; i < colorCount; ++i)
        {
            auto *texture = static_cast<MetalTexture *>(colorAttachments[i]);
            MTL::RenderPassColorAttachmentDescriptor *attachment = pass->colorAttachments()->object(i);
            attachment->setTexture(i == 0 && ops.encodedColor && texture->encodedTexture != nullptr ? texture->encodedTexture : texture->texture);
            attachment->setSlice(texture->desc.cube ? face : 0);
            attachment->setLoadAction(ops.loadColor ? MTL::LoadActionLoad : MTL::LoadActionClear);
            attachment->setClearColor(MTL::ClearColor(clearColor.r, clearColor.g, clearColor.b, clearColor.a));
            attachment->setStoreAction(MTL::StoreActionStore);
            targetWidth = texture->desc.width;
            targetHeight = texture->desc.height;
        }
        if (depthAttachment != nullptr)
        {
            auto *texture = static_cast<MetalTexture *>(depthAttachment);
            MTL::RenderPassDepthAttachmentDescriptor *depth = pass->depthAttachment();
            depth->setTexture(texture->texture);
            depth->setSlice(texture->desc.cube ? face : 0);
            depth->setLoadAction(ops.loadDepth ? MTL::LoadActionLoad : MTL::LoadActionClear);
            depth->setClearDepth(0.0);
            depth->setStoreAction(ops.storeDepth ? MTL::StoreActionStore : MTL::StoreActionDontCare);
            if (hasStencilFormat(texture->desc.format))
            {
                MTL::RenderPassStencilAttachmentDescriptor *stencil = pass->stencilAttachment();
                stencil->setTexture(texture->texture);
                stencil->setSlice(texture->desc.cube ? face : 0);
                stencil->setLoadAction(ops.loadDepth ? MTL::LoadActionLoad : MTL::LoadActionClear);
                stencil->setStoreAction(ops.storeDepth ? MTL::StoreActionStore : MTL::StoreActionDontCare);
            }
            targetWidth = texture->desc.width;
            targetHeight = texture->desc.height;
        }

        renderEncoder = commandBuffer->renderCommandEncoder(pass);
        pass->release();
        if (renderEncoder == nullptr)
        {
            spdlog::error("Metal: failed to begin a render pass in '{}'.", name);
            return;
        }
        renderEncoder->retain();
        renderEncoder->barrierAfterQueueStages(MTL::StageAll, RENDER_STAGES, takeQueueVisibility());
        renderTable->setAddress(pushAddress != 0 ? pushAddress : device.getZeroConstants(), PUSH_CONSTANTS_INDEX);
        renderPushAddress = pushAddress;
        renderTable->setAddress(device.getZeroConstants(), DRAW_CONSTANTS_INDEX);
        renderTable->setAddress(device.getBindlessTables(), BINDLESS_TABLES_INDEX);
        renderEncoder->setArgumentTable(renderTable, MTL::RenderStageVertex | MTL::RenderStageObject | MTL::RenderStageMesh | MTL::RenderStageFragment);
        renderEncoder->setFrontFacingWinding(MTL::WindingCounterClockwise);
        renderEncoder->setCullMode(toCullMode(cullMode));
        if (viewportSet)
            renderEncoder->setViewport(viewport);
        if (scissorSet)
            setScissor(static_cast<int32_t>(scissor.x), static_cast<int32_t>(scissor.y), static_cast<uint32_t>(scissor.width), static_cast<uint32_t>(scissor.height));
        encoderPipeline = nullptr;
    }

    void MetalCommandBuffer::endRendering()
    {
        if (renderEncoder == nullptr)
            return;
        renderEncoder->endEncoding();
        renderEncoder->release();
        renderEncoder = nullptr;
    }

    // Metal's viewport is D3D12's: from the top-left corner, Y-up clip space.
    void MetalCommandBuffer::setViewport(float x, float y, float width, float height, float minDepth, float maxDepth)
    {
        viewport = {.originX = x, .originY = y, .width = width, .height = height, .znear = minDepth, .zfar = maxDepth};
        viewportSet = true;
        if (renderEncoder != nullptr)
            renderEncoder->setViewport(viewport);
    }

    // Metal refuses a scissor that leaves the pass's attachments: it is clipped to them.
    void MetalCommandBuffer::setScissor(int32_t x, int32_t y, uint32_t width, uint32_t height)
    {
        scissor = {.x = static_cast<NS::UInteger>(std::max(x, 0)), .y = static_cast<NS::UInteger>(std::max(y, 0)), .width = width, .height = height};
        scissorSet = true;
        if (renderEncoder == nullptr)
            return;
        MTL::ScissorRect clipped = scissor;
        clipped.x = std::min<NS::UInteger>(clipped.x, targetWidth);
        clipped.y = std::min<NS::UInteger>(clipped.y, targetHeight);
        clipped.width = std::min<NS::UInteger>(clipped.width, targetWidth - clipped.x);
        clipped.height = std::min<NS::UInteger>(clipped.height, targetHeight - clipped.y);
        renderEncoder->setScissorRect(clipped);
    }

    void MetalCommandBuffer::setCullMode(CullMode mode)
    {
        cullMode = mode;
        if (renderEncoder != nullptr)
            renderEncoder->setCullMode(toCullMode(mode));
    }

    // A render pipeline binds at the pass's next draw (beginDraw); a compute one now, or with the next compute encoder.
    void MetalCommandBuffer::bindPipeline(Pipeline *pipeline)
    {
        auto *metalPipeline = static_cast<MetalPipeline *>(pipeline);
        if (metalPipeline->compute != nullptr)
        {
            computePipeline = metalPipeline;
            if (computeEncoder != nullptr)
                computeEncoder->setComputePipelineState(metalPipeline->compute);
            return;
        }
        renderPipeline = metalPipeline;
    }

    // A pass's encoder gets the pipeline at its first draw with it: one left bound from an earlier pass may not fit this
    // pass's attachments, and Metal checks that when it is set (Vulkan at a draw).
    bool MetalCommandBuffer::beginDraw()
    {
        if (renderEncoder == nullptr || renderPipeline == nullptr)
            return false;
        if (encoderPipeline != renderPipeline)
        {
            renderEncoder->setRenderPipelineState(renderPipeline->render);
            renderEncoder->setDepthStencilState(renderPipeline->depthStencil);
            encoderPipeline = renderPipeline;
        }
        bindPushConstants(renderTable, renderPushAddress);
        return true;
    }

    void MetalCommandBuffer::bindIndexBuffer(Buffer *buffer, uint64_t offset, Format format)
    {
        indexBuffer = static_cast<MetalBuffer *>(buffer);
        indexOffset = offset;
        indexType = format == Format::U16_UINT ? MTL::IndexTypeUInt16 : MTL::IndexTypeUInt32;
    }

    // The bindless tables are the device's, at BINDLESS_TABLES_INDEX in every encoder's argument table from its start.
    void MetalCommandBuffer::bindDescriptorSet(Pipeline * /*pipeline*/, DescriptorSet * /*descriptorSet*/, uint32_t /*setIndex*/) {}

    void MetalCommandBuffer::pushConstants(Pipeline * /*pipeline*/, const void *data, uint32_t size, uint32_t offset)
    {
        if (offset >= PUSH_CONSTANTS_SIZE)
            return;
        std::memcpy(pushData + offset, data, std::min(size, PUSH_CONSTANTS_SIZE - offset));
        pushChanged = true;
    }

    void MetalCommandBuffer::draw(uint32_t vertexCount, uint32_t instanceCount)
    {
        if (!beginDraw())
            return;
        renderEncoder->drawPrimitives(renderPipeline->primitive, 0, vertexCount, instanceCount, 0);
    }

    void MetalCommandBuffer::drawIndexed(uint32_t indexCount, uint32_t instanceCount, uint32_t vertexOffset, uint32_t firstIndex, uint32_t firstInstance)
    {
        if (indexBuffer == nullptr || !beginDraw())
            return;
        const uint64_t start = indexOffset + uint64_t{firstIndex} * getIndexBytes(indexType);
        renderEncoder->drawIndexedPrimitives(renderPipeline->primitive, indexCount, indexType, indexBuffer->buffer->gpuAddress() + start, indexBuffer->buffer->length() - start,
                                             instanceCount, static_cast<NS::Integer>(vertexOffset), firstInstance);
    }

    // One draw per record, each with its index in the call at buffer(1), as Vulkan's gl_DrawID. Metal's record is
    // Vulkan's: index count, instance count, first index, vertex offset, first instance.
    void MetalCommandBuffer::drawIndexedIndirect(Buffer *buffer, uint64_t offset, uint32_t drawCount, uint32_t stride)
    {
        if (indexBuffer == nullptr || !beginDraw())
            return;
        const uint64_t records = static_cast<MetalBuffer *>(buffer)->buffer->gpuAddress() + offset;
        const uint64_t indices = indexBuffer->buffer->gpuAddress() + indexOffset;
        const uint64_t indexBytes = indexBuffer->buffer->length() - indexOffset;
        for (uint32_t i = 0; i < drawCount; ++i)
        {
            setDrawIndex(i);
            renderEncoder->drawIndexedPrimitives(renderPipeline->primitive, indexType, indices, indexBytes, records + uint64_t{i} * stride);
        }
        if (drawCount > 1)
            setDrawIndex(0);
    }

    // Metal has no draw count (DeviceFacts::indirectDrawCount): an indirect command buffer's range can come from the GPU,
    // but its draws are written by a compute pass, which cannot run inside the render pass that records this call. The
    // scene culls into draw slots instead, a record each, as on WebGPU.
    void MetalCommandBuffer::drawIndexedIndirectCount(Buffer * /*buffer*/, uint64_t /*offset*/, Buffer * /*countBuffer*/, uint64_t /*countOffset*/, uint32_t /*maxDrawCount*/, uint32_t /*stride*/)
    {
        if (!warnedIndirectCount)
            spdlog::error("Metal: '{}' records an indirect draw with a count, which Metal lacks (DeviceFacts::indirectDrawCount): it draws nothing.", name);
        warnedIndirectCount = true;
    }

    // One draw per record: Metal's is Vulkan's, three group counts.
    void MetalCommandBuffer::drawMeshTasksIndirect(Buffer *buffer, uint64_t offset, uint32_t drawCount, uint32_t stride)
    {
        if (!beginDraw())
            return;
        const uint64_t records = static_cast<MetalBuffer *>(buffer)->buffer->gpuAddress() + offset;
        for (uint32_t i = 0; i < drawCount; ++i)
            renderEncoder->drawMeshThreadgroups(records + uint64_t{i} * stride, renderPipeline->taskThreadgroup, renderPipeline->meshThreadgroup);
    }

    // Copies and dispatches outside a pass share a compute encoder. A copy waits for everything before it, and what follows
    // a copy waits for it. A dispatch waits only where RASM asked for a barrier since the last wait, so independent ones
    // run side by side.
    MTL4::ComputeCommandEncoder *MetalCommandBuffer::beginComputeWork(bool copy)
    {
        if (!isRecording("a copy or dispatch"))
            return nullptr;
        if (renderEncoder != nullptr)
        {
            spdlog::error("Metal: a copy or dispatch inside a render pass in '{}'.", name);
            return nullptr;
        }
        if (computeEncoder == nullptr)
        {
            AutoreleaseScope scope;
            computeEncoder = commandBuffer->computeCommandEncoder();
            if (computeEncoder == nullptr)
            {
                spdlog::error("Metal: failed to begin a compute encoder in '{}'.", name);
                return nullptr;
            }
            computeEncoder->retain();
            computeEncoder->barrierAfterQueueStages(MTL::StageAll, COMPUTE_STAGES, takeQueueVisibility());
            computeTable->setAddress(pushAddress != 0 ? pushAddress : device.getZeroConstants(), PUSH_CONSTANTS_INDEX);
            computePushAddress = pushAddress;
            computeTable->setAddress(device.getZeroConstants(), DRAW_CONSTANTS_INDEX);
            computeTable->setAddress(device.getBindlessTables(), BINDLESS_TABLES_INDEX);
            computeEncoder->setArgumentTable(computeTable);
            if (computePipeline != nullptr)
                computeEncoder->setComputePipelineState(computePipeline->compute);
        }
        else if (computeWaits || copy)
        {
            computeEncoder->barrierAfterEncoderStages(COMPUTE_STAGES, COMPUTE_STAGES, MTL4::VisibilityOptionDevice);
        }
        computeWaits = copy;
        return computeEncoder;
    }

    void MetalCommandBuffer::endCompute()
    {
        if (computeEncoder == nullptr)
            return;
        computeEncoder->endEncoding();
        computeEncoder->release();
        computeEncoder = nullptr;
    }

    void MetalCommandBuffer::dispatch(uint32_t groupCountX, uint32_t groupCountY, uint32_t groupCountZ)
    {
        if (computePipeline == nullptr)
            return;
        MTL4::ComputeCommandEncoder *encoder = beginComputeWork(false);
        if (encoder == nullptr)
            return;
        bindPushConstants(computeTable, computePushAddress);
        encoder->dispatchThreadgroups(MTL::Size(groupCountX, groupCountY, groupCountZ), computePipeline->threadgroup);
    }

    // Metal's record is Vulkan's: three group counts.
    void MetalCommandBuffer::dispatchIndirect(Buffer *buffer, uint64_t offset)
    {
        if (computePipeline == nullptr)
            return;
        MTL4::ComputeCommandEncoder *encoder = beginComputeWork(false);
        if (encoder == nullptr)
            return;
        bindPushConstants(computeTable, computePushAddress);
        encoder->dispatchThreadgroups(static_cast<MetalBuffer *>(buffer)->buffer->gpuAddress() + offset, computePipeline->threadgroup);
    }

    // The barrier at each encoder's start orders it after everything before it, so only the next dispatch of the same
    // encoder has to wait (P48).
    void MetalCommandBuffer::memoryBarrier(PipelineStage /*before*/, PipelineStage /*after*/)
    {
        computeWaits = true;
    }

    // Textures placed in the same memory: the next encoder's barrier also flushes what the ones there before left in the
    // caches, so the next copy or dispatch needs an encoder of its own.
    void MetalCommandBuffer::aliasingBarrier()
    {
        endCompute();
        aliased = true;
    }

    MTL4::VisibilityOptions MetalCommandBuffer::takeQueueVisibility()
    {
        const MTL4::VisibilityOptions options = aliased ? MTL4::VisibilityOptionDevice | MTL4::VisibilityOptionResourceAlias : MTL4::VisibilityOptionDevice;
        aliased = false;
        return options;
    }

    void MetalCommandBuffer::copyBuffers(Buffer *src, const BufferCopy *copies, uint32_t copyCount)
    {
        MTL4::ComputeCommandEncoder *encoder = beginComputeWork(true);
        if (encoder == nullptr)
            return;
        MTL::Buffer *source = static_cast<MetalBuffer *>(src)->buffer;
        for (uint32_t i = 0; i < copyCount; ++i)
            encoder->copyFromBuffer(source, copies[i].srcOffset, static_cast<MetalBuffer *>(copies[i].dst)->buffer, copies[i].dstOffset, copies[i].size);
    }

    // Rows [y, y + height) of a mip, rowPitch bytes apart in the buffer (DeviceFacts::copyRowAlignment is 1: packed).
    void MetalCommandBuffer::copyToTextures(Buffer *src, const TextureCopy *copies, uint32_t copyCount)
    {
        MTL4::ComputeCommandEncoder *encoder = beginComputeWork(true);
        if (encoder == nullptr)
            return;
        MTL::Buffer *source = static_cast<MetalBuffer *>(src)->buffer;
        for (uint32_t i = 0; i < copyCount; ++i)
        {
            const TextureCopy &copy = copies[i];
            auto *texture = static_cast<MetalTexture *>(copy.dst);
            const FormatBlock block = getFormatBlock(texture->desc.format);
            const uint32_t width = std::max(1u, texture->desc.width >> copy.mip);
            const uint32_t mipHeight = std::max(1u, texture->desc.height >> copy.mip);
            const uint32_t height = std::min(copy.height, mipHeight - copy.y);
            const uint32_t rows = (height + block.height - 1) / block.height;
            encoder->copyFromBuffer(source, copy.srcOffset, copy.rowPitch, uint64_t{copy.rowPitch} * rows, MTL::Size(width, height, 1), texture->texture, 0, copy.mip,
                                    MTL::Origin(0, copy.y, 0));
        }
    }

    // A depth texture gives its depth: 4 bytes a texel, its stencil left out.
    void MetalCommandBuffer::copyFromTexture(Texture *src, TextureUsage /*state*/, uint32_t layer, uint32_t mip, Buffer *dst, uint64_t dstOffset, uint32_t width, uint32_t height)
    {
        MTL4::ComputeCommandEncoder *encoder = beginComputeWork(true);
        if (encoder == nullptr)
            return;
        const bool depth = isDepthFormat(src->desc.format);
        const uint64_t rowPitch = depth ? uint64_t{4} * width : getTextureLevelSize(src->desc.format, width, 1);
        const MTL::BlitOption options = hasStencilFormat(src->desc.format) ? MTL::BlitOptionDepthFromDepthStencil : MTL::BlitOptionNone;
        encoder->copyFromTexture(static_cast<MetalTexture *>(src)->texture, layer, mip, MTL::Origin(0, 0, 0), MTL::Size(width, height, 1), static_cast<MetalBuffer *>(dst)->buffer,
                                 dstOffset, rowPitch, rowPitch * height, options);
    }

    // In a pass after its fragments, or between encoders: the compute encoder ends first. Two timestamps written into a
    // compute encoder with no work between them (a timer's end, the next one's begin) leave the second unwritten.
    void MetalCommandBuffer::writeTimestamp(QueryPool *pool, uint32_t index)
    {
        if (!isRecording("writeTimestamp"))
            return;
        MTL4::CounterHeap *heap = static_cast<MetalQueryPool *>(pool)->heap;
        if (renderEncoder != nullptr)
        {
            renderEncoder->writeTimestamp(MTL4::TimestampGranularityPrecise, MTL::RenderStageFragment, heap, index);
            return;
        }
        endCompute();
        commandBuffer->writeTimestampIntoHeap(heap, index);
    }
}
