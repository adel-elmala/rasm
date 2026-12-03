#include "rhi/d3d12/d3d12CommandBuffer.h"
#include "rhi/d3d12/d3d12Device.h"
#include "rhi/d3d12/d3d12Utils.h"

#include "spdlog/spdlog.h"

#include <algorithm>
#include <cmath>

namespace rasm::rhi
{
    namespace
    {
        // A linear color as the sRGB number a UNORM view stores for it.
        float encodeSrgb(float linear)
        {
            return linear <= 0.0031308f ? linear * 12.92f : 1.055f * std::pow(linear, 1.0f / 2.4f) - 0.055f;
        }

        D3D12_TEXTURE_BARRIER textureBarrier(ID3D12Resource *resource, const D3D12TextureState &before, const D3D12TextureState &after, const D3D12_BARRIER_SUBRESOURCE_RANGE &range)
        {
            return {.SyncBefore = before.sync,
                    .SyncAfter = after.sync,
                    .AccessBefore = before.access,
                    .AccessAfter = after.access,
                    .LayoutBefore = before.layout,
                    .LayoutAfter = after.layout,
                    .pResource = resource,
                    .Subresources = range,
                    .Flags = D3D12_TEXTURE_BARRIER_FLAG_NONE};
        }

        constexpr D3D12_BARRIER_SUBRESOURCE_RANGE ALL_SUBRESOURCES = {.IndexOrFirstMipLevel = 0xFFFFFFFF};
    }

    D3D12CommandBuffer::D3D12CommandBuffer(D3D12Device &device) : device(device) {}

    bool D3D12CommandBuffer::initialize(const std::string &name)
    {
        ID3D12Device10 *d3d12 = device.getD3D12Device();
        HRESULT result = d3d12->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator));
        if (SUCCEEDED(result))
            result = d3d12->CreateCommandList1(0, D3D12_COMMAND_LIST_TYPE_DIRECT, D3D12_COMMAND_LIST_FLAG_NONE, IID_PPV_ARGS(&list));
        if (FAILED(result))
        {
            spdlog::error("D3D12: failed to create the command list '{}': {}.", name, toHresultString(result));
            return false;
        }
        const std::wstring wide(name.begin(), name.end());
        allocator->SetName(wide.c_str());
        list->SetName(wide.c_str());
        return true;
    }

    // The heaps come before the root signature, which indexes them directly. Root constants start at 0, as a shader may
    // read the draw constants of a draw that set none, and every pipeline shares the one root signature.
    bool D3D12CommandBuffer::begin()
    {
        HRESULT result = allocator->Reset();
        if (SUCCEEDED(result))
            result = list->Reset(allocator.Get(), nullptr);
        if (FAILED(result))
        {
            spdlog::error("D3D12: failed to reset a command list: {}.", toHresultString(result));
            device.checkDeviceRemoved(result);
            return false;
        }
        ID3D12DescriptorHeap *heaps[2] = {device.getResourceHeap(), device.getSamplerHeap()};
        list->SetDescriptorHeaps(2, heaps);
        list->SetGraphicsRootSignature(device.getRootSignature());
        list->SetComputeRootSignature(device.getRootSignature());
        constexpr uint32_t ZEROS[PUSH_CONSTANTS_SIZE / 4] = {};
        list->SetGraphicsRoot32BitConstants(PUSH_CONSTANTS_ROOT, PUSH_CONSTANTS_SIZE / 4, ZEROS, 0);
        list->SetGraphicsRoot32BitConstants(DRAW_CONSTANTS_ROOT, DRAW_CONSTANTS_WORDS, ZEROS, 0);
        list->SetComputeRoot32BitConstants(PUSH_CONSTANTS_ROOT, PUSH_CONSTANTS_SIZE / 4, ZEROS, 0);
        list->SetComputeRoot32BitConstants(DRAW_CONSTANTS_ROOT, DRAW_CONSTANTS_WORDS, ZEROS, 0);
        pipeline = nullptr;
        cullMode = CullMode::NONE;
        firstInstance = 0;
        timestamps.clear();
        return true;
    }

    // The timestamps are resolved into their pools' readback buffers last, so the copies fall between none of them.
    bool D3D12CommandBuffer::end()
    {
        for (const auto &[pool, index] : timestamps)
            list->ResolveQueryData(pool->heap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, index, 1, pool->readback.Get(), static_cast<uint64_t>(index) * sizeof(uint64_t));
        timestamps.clear();
        const HRESULT result = list->Close();
        if (FAILED(result))
        {
            spdlog::error("D3D12: failed to close a command list: {}.", toHresultString(result));
            device.checkDeviceRemoved(result);
            return false;
        }
        return true;
    }

    bool D3D12CommandBuffer::transitionTexture(Texture *texture, TextureUsage oldUsage, TextureUsage newUsage)
    {
        D3D12TextureState before;
        D3D12TextureState after;
        if (newUsage == TextureUsage::UNKNOWN || !getTextureState(oldUsage, before) || !getTextureState(newUsage, after))
            return false;
        const D3D12_TEXTURE_BARRIER barrier = textureBarrier(static_cast<D3D12Texture *>(texture)->resource.Get(), before, after, ALL_SUBRESOURCES);
        const D3D12_BARRIER_GROUP group = {.Type = D3D12_BARRIER_TYPE_TEXTURE, .NumBarriers = 1, .pTextureBarriers = &barrier};
        list->Barrier(1, &group);
        return true;
    }

    // A render pass with the load and store ops of Vulkan's dynamic rendering. Every color shares the load op and the
    // clear color; through the UNORM view a clear stores the encoded color, as the blend there works on sRGB numbers.
    // The depth clears to 0 (reversed-Z, the far plane), and a stencil is cleared and stored like it.
    void D3D12CommandBuffer::beginRendering(Texture *const *colorAttachments, uint32_t colorCount, Texture *depthAttachment, const glm::vec4 &clearColor, const AttachmentOps &ops, uint32_t face)
    {
        D3D12_RENDER_PASS_RENDER_TARGET_DESC colors[MAX_COLOR_ATTACHMENTS] = {};
        for (uint32_t i = 0; i < colorCount; ++i)
        {
            const auto *color = static_cast<D3D12Texture *>(colorAttachments[i]);
            const bool encoded = ops.encodedColor && i == 0 && color->encodedRtv != NO_DESCRIPTOR;
            const glm::vec4 clear = encoded ? glm::vec4(encodeSrgb(clearColor.r), encodeSrgb(clearColor.g), encodeSrgb(clearColor.b), clearColor.a) : clearColor;
            D3D12_RENDER_PASS_BEGINNING_ACCESS beginning = {.Type = ops.loadColor ? D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_PRESERVE : D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR};
            beginning.Clear.ClearValue.Format = encoded ? getEncodedFormat(color->viewFormat) : color->viewFormat;
            beginning.Clear.ClearValue.Color[0] = clear.r;
            beginning.Clear.ClearValue.Color[1] = clear.g;
            beginning.Clear.ClearValue.Color[2] = clear.b;
            beginning.Clear.ClearValue.Color[3] = clear.a;
            colors[i] = {.cpuDescriptor = device.getRtv(encoded ? color->encodedRtv : color->rtv),
                         .BeginningAccess = beginning,
                         .EndingAccess = {.Type = D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_PRESERVE}};
        }

        D3D12_RENDER_PASS_DEPTH_STENCIL_DESC depth = {};
        auto *depthTexture = static_cast<D3D12Texture *>(depthAttachment);
        if (depthTexture != nullptr)
        {
            D3D12_RENDER_PASS_BEGINNING_ACCESS beginning = {.Type = ops.loadDepth ? D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_PRESERVE : D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR};
            beginning.Clear.ClearValue.Format = depthTexture->viewFormat;
            beginning.Clear.ClearValue.DepthStencil = {.Depth = 0.0f, .Stencil = 0};
            // Stored only when a later pass loads or samples it (RenderGraph::assignAttachmentOps).
            const D3D12_RENDER_PASS_ENDING_ACCESS ending = {.Type = ops.storeDepth ? D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_PRESERVE : D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_DISCARD};
            const bool stencil = hasStencilFormat(depthTexture->desc.format);
            depth = {.cpuDescriptor = device.getDsv(depthTexture->dsvs[depthTexture->desc.cube ? face : 0]),
                     .DepthBeginningAccess = beginning,
                     .StencilBeginningAccess = stencil ? beginning : D3D12_RENDER_PASS_BEGINNING_ACCESS{.Type = D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_NO_ACCESS},
                     .DepthEndingAccess = ending,
                     .StencilEndingAccess = stencil ? ending : D3D12_RENDER_PASS_ENDING_ACCESS{.Type = D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_NO_ACCESS}};
        }
        list->BeginRenderPass(colorCount, colors, depthTexture != nullptr ? &depth : nullptr, D3D12_RENDER_PASS_FLAG_NONE);
    }

    void D3D12CommandBuffer::endRendering()
    {
        list->EndRenderPass();
    }

    // RASM's clip space is Y-up, as D3D12's is: no flip (Vulkan's viewport has a negative height, D8).
    void D3D12CommandBuffer::setViewport(float x, float y, float width, float height, float minDepth, float maxDepth)
    {
        const D3D12_VIEWPORT viewport = {.TopLeftX = x, .TopLeftY = y, .Width = width, .Height = height, .MinDepth = minDepth, .MaxDepth = maxDepth};
        list->RSSetViewports(1, &viewport);
    }

    void D3D12CommandBuffer::setScissor(int32_t x, int32_t y, uint32_t width, uint32_t height)
    {
        const D3D12_RECT rect = {.left = x, .top = y, .right = x + static_cast<LONG>(width), .bottom = y + static_cast<LONG>(height)};
        list->RSSetScissorRects(1, &rect);
    }

    void D3D12CommandBuffer::setCullMode(CullMode mode)
    {
        cullMode = mode;
        if (pipeline != nullptr)
            setPipelineState();
    }

    void D3D12CommandBuffer::bindPipeline(Pipeline *newPipeline)
    {
        pipeline = static_cast<D3D12Pipeline *>(newPipeline);
        list->IASetPrimitiveTopology(pipeline->topology);
        setPipelineState();
    }

    void D3D12CommandBuffer::setPipelineState()
    {
        list->SetPipelineState(pipeline->states[static_cast<uint32_t>(cullMode)].Get());
    }

    void D3D12CommandBuffer::bindIndexBuffer(Buffer *buffer, uint64_t offset, Format indexType)
    {
        auto *d3d12Buffer = static_cast<D3D12Buffer *>(buffer);
        const D3D12_INDEX_BUFFER_VIEW view = {.BufferLocation = d3d12Buffer->resource->GetGPUVirtualAddress() + offset,
                                              .SizeInBytes = static_cast<UINT>(buffer->desc.size - offset),
                                              .Format = toDxgiFormat(indexType)};
        list->IASetIndexBuffer(&view);
    }

    // The heaps were set in begin(): every shader indexes them directly.
    void D3D12CommandBuffer::bindDescriptorSet(Pipeline * /*pipeline*/, DescriptorSet * /*descriptorSet*/, uint32_t /*setIndex*/) {}

    void D3D12CommandBuffer::pushConstants(Pipeline * /*pipeline*/, const void *data, uint32_t size, uint32_t offset)
    {
        list->SetGraphicsRoot32BitConstants(PUSH_CONSTANTS_ROOT, size / 4, data, offset / 4);
    }

    // SV_InstanceID starts at 0 whatever the first instance is, so getInstanceIndex adds the draw constants' second word.
    // A direct draw is the only draw of its call: index 0, as Vulkan's DrawIndex.
    void D3D12CommandBuffer::setDrawConstants(uint32_t first)
    {
        if (first == firstInstance)
            return;
        const uint32_t words[DRAW_CONSTANTS_WORDS] = {0, first};
        list->SetGraphicsRoot32BitConstants(DRAW_CONSTANTS_ROOT, DRAW_CONSTANTS_WORDS, words, 0);
        firstInstance = first;
    }

    void D3D12CommandBuffer::draw(uint32_t vertexCount, uint32_t instanceCount)
    {
        setDrawConstants(0);
        list->DrawInstanced(vertexCount, instanceCount, 0, 0);
    }

    void D3D12CommandBuffer::drawIndexed(uint32_t indexCount, uint32_t instanceCount, uint32_t vertexOffset, uint32_t firstIndex, uint32_t first)
    {
        setDrawConstants(first);
        list->DrawIndexedInstanced(indexCount, instanceCount, firstIndex, static_cast<INT>(vertexOffset), first);
    }

    void D3D12CommandBuffer::drawIndexedIndirect(Buffer * /*buffer*/, uint64_t /*offset*/, uint32_t /*drawCount*/, uint32_t /*stride*/)
    {
        logNotYet("drawIndexedIndirect (ExecuteIndirect)", 7);
    }

    void D3D12CommandBuffer::drawIndexedIndirectCount(Buffer * /*buffer*/, uint64_t /*offset*/, Buffer * /*countBuffer*/, uint64_t /*countOffset*/, uint32_t /*maxDrawCount*/, uint32_t /*stride*/)
    {
        logNotYet("drawIndexedIndirectCount (ExecuteIndirect with a count)", 7);
    }

    void D3D12CommandBuffer::drawMeshTasksIndirect(Buffer * /*buffer*/, uint64_t /*offset*/, uint32_t /*drawCount*/, uint32_t /*stride*/)
    {
        logNotYet("drawMeshTasksIndirect (mesh shaders)", 8);
    }

    void D3D12CommandBuffer::dispatch(uint32_t /*groupCountX*/, uint32_t /*groupCountY*/, uint32_t /*groupCountZ*/)
    {
        logNotYet("dispatch (compute pipelines)", 6);
    }

    void D3D12CommandBuffer::dispatchIndirect(Buffer * /*buffer*/, uint64_t /*offset*/)
    {
        logNotYet("dispatchIndirect", 7);
    }

    void D3D12CommandBuffer::memoryBarrier(PipelineStage /*before*/, PipelineStage /*after*/)
    {
        logNotYet("memoryBarrier (the global barrier for storage buffers)", 6);
    }

    void D3D12CommandBuffer::aliasingBarrier()
    {
        logNotYet("aliasingBarrier (placed textures)", 6);
    }

    void D3D12CommandBuffer::copyBuffers(Buffer * /*src*/, const BufferCopy * /*copies*/, uint32_t /*copyCount*/)
    {
        logNotYet("copyBuffers (buffer uploads)", 6);
    }

    void D3D12CommandBuffer::copyToTextures(Buffer * /*src*/, const TextureCopy * /*copies*/, uint32_t /*copyCount*/)
    {
        logNotYet("copyToTextures (texture uploads)", 6);
    }

    // The texture leaves its state for COPY_SOURCE only around the copy, as on Vulkan. The rows are packed: a pitch that
    // D3D12 takes only with unrestricted copy pitches, or when it is a multiple of 256 bytes at a 512-byte offset. A depth
    // texture gives its depth plane, 4 bytes a texel, and only whole: D3D12 copies no part of a depth texture. The host
    // reads the buffer after the submit's fence, and the end of the submit makes the copy visible to it.
    void D3D12CommandBuffer::copyFromTexture(Texture *src, TextureUsage state, uint32_t layer, uint32_t mip, Buffer *dst, uint64_t dstOffset, uint32_t width, uint32_t height)
    {
        auto *texture = static_cast<D3D12Texture *>(src);
        const bool depth = isDepthFormat(src->desc.format);
        const uint64_t rowPitch = depth ? uint64_t{4} * width : getTextureLevelSize(src->desc.format, width, 1);
        if (depth && (width != std::max(1u, src->desc.width >> mip) || height != std::max(1u, src->desc.height >> mip)))
        {
            logNotYet("a readback of part of a depth texture", 6);
            return;
        }
        if (!device.hasUnrestrictedCopyPitch() && (rowPitch % D3D12_TEXTURE_DATA_PITCH_ALIGNMENT != 0 || dstOffset % D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT != 0))
        {
            logNotYet("a readback whose rows are not a multiple of 256 bytes, on a device without unrestricted copy pitches,", 6);
            return;
        }
        D3D12TextureState before;
        D3D12TextureState copy;
        if (state == TextureUsage::UNKNOWN || !getTextureState(state, before) || !getTextureState(TextureUsage::TRANSFER_SRC, copy))
            return;
        const D3D12_BARRIER_SUBRESOURCE_RANGE range = {.IndexOrFirstMipLevel = mip,
                                                       .NumMipLevels = 1,
                                                       .FirstArraySlice = layer,
                                                       .NumArraySlices = 1,
                                                       .FirstPlane = 0,
                                                       .NumPlanes = hasStencilFormat(src->desc.format) ? 2u : 1u};
        D3D12_TEXTURE_BARRIER barrier = textureBarrier(texture->resource.Get(), before, copy, range);
        D3D12_BARRIER_GROUP group = {.Type = D3D12_BARRIER_TYPE_TEXTURE, .NumBarriers = 1, .pTextureBarriers = &barrier};
        list->Barrier(1, &group);

        // The footprint's format is the copied plane's (a depth texture gives its depth).
        const D3D12_RESOURCE_DESC desc = texture->resource->GetDesc();
        const uint32_t subresource = mip + layer * desc.MipLevels;
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = {};
        device.getD3D12Device()->GetCopyableFootprints(&desc, subresource, 1, 0, &footprint, nullptr, nullptr, nullptr);
        footprint.Offset = dstOffset;
        footprint.Footprint.Width = width;
        footprint.Footprint.Height = height;
        footprint.Footprint.RowPitch = static_cast<UINT>(rowPitch);
        const D3D12_TEXTURE_COPY_LOCATION to = {.pResource = static_cast<D3D12Buffer *>(dst)->resource.Get(), .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, .PlacedFootprint = footprint};
        const D3D12_TEXTURE_COPY_LOCATION from = {.pResource = texture->resource.Get(), .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, .SubresourceIndex = subresource};
        const D3D12_BOX box = {.left = 0, .top = 0, .front = 0, .right = width, .bottom = height, .back = 1};
        list->CopyTextureRegion(&to, 0, 0, 0, &from, depth ? nullptr : &box);

        barrier = textureBarrier(texture->resource.Get(), copy, before, range);
        list->Barrier(1, &group);
    }

    // getTimestamps reads the timestamp after the fence, once end() resolved it.
    void D3D12CommandBuffer::writeTimestamp(QueryPool *pool, uint32_t index)
    {
        auto *d3d12Pool = static_cast<D3D12QueryPool *>(pool);
        list->EndQuery(d3d12Pool->heap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, index);
        timestamps.push_back({d3d12Pool, index});
    }

    ID3D12CommandList *D3D12CommandBuffer::getCommandList() const
    {
        return list.Get();
    }
}
