#include "rhi/d3d12/d3d12CommandBuffer.h"
#include "rhi/d3d12/d3d12Device.h"
#include "rhi/d3d12/d3d12Utils.h"

#include "spdlog/spdlog.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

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

        // Every way a stage reads or writes a buffer: through a view, as indices, as ExecuteIndirect's records.
        constexpr D3D12_BARRIER_ACCESS SHADER_ACCESS = D3D12_BARRIER_ACCESS_UNORDERED_ACCESS | D3D12_BARRIER_ACCESS_SHADER_RESOURCE | D3D12_BARRIER_ACCESS_CONSTANT_BUFFER;
        constexpr D3D12_BARRIER_ACCESS ANY_BUFFER_ACCESS = SHADER_ACCESS | D3D12_BARRIER_ACCESS_INDEX_BUFFER | D3D12_BARRIER_ACCESS_INDIRECT_ARGUMENT |
                                                           D3D12_BARRIER_ACCESS_COPY_SOURCE | D3D12_BARRIER_ACCESS_COPY_DEST;

        // An indirect dispatch reads its group counts, and a draw its records, in the indirect stage: before a barrier it
        // has to finish (a write after it may overwrite the records), after it the writes must reach it.
        D3D12_BARRIER_SYNC toSync(PipelineStage stages)
        {
            D3D12_BARRIER_SYNC sync = D3D12_BARRIER_SYNC_NONE;
            if (hasStage(stages, PipelineStage::COMPUTE))
                sync |= D3D12_BARRIER_SYNC_COMPUTE_SHADING;
            if (hasStage(stages, PipelineStage::GRAPHICS))
                sync |= D3D12_BARRIER_SYNC_DRAW;
            if (sync != D3D12_BARRIER_SYNC_NONE)
                sync |= D3D12_BARRIER_SYNC_EXECUTE_INDIRECT;
            return sync;
        }

        // D3D12_BARRIER_ACCESS_NO_ACCESS is a bit of its own, not 0, so the bits start from COMMON (0).
        D3D12_BARRIER_ACCESS toReadAccess(PipelineStage stages)
        {
            D3D12_BARRIER_ACCESS access = D3D12_BARRIER_ACCESS_COMMON;
            if (hasStage(stages, PipelineStage::COMPUTE))
                access |= SHADER_ACCESS | D3D12_BARRIER_ACCESS_INDIRECT_ARGUMENT;
            if (hasStage(stages, PipelineStage::GRAPHICS))
                access |= SHADER_ACCESS | D3D12_BARRIER_ACCESS_INDEX_BUFFER | D3D12_BARRIER_ACCESS_INDIRECT_ARGUMENT;
            return access;
        }

        D3D12_BUFFER_BARRIER bufferBarrier(ID3D12Resource *resource, D3D12_BARRIER_SYNC syncBefore, D3D12_BARRIER_ACCESS accessBefore, D3D12_BARRIER_SYNC syncAfter,
                                           D3D12_BARRIER_ACCESS accessAfter)
        {
            return {.SyncBefore = syncBefore, .SyncAfter = syncAfter, .AccessBefore = accessBefore, .AccessAfter = accessAfter, .pResource = resource, .Offset = 0, .Size = UINT64_MAX};
        }

        // What a compute queue's barriers may name: the stages and accesses of dispatches and copies. A copy queue's are
        // only the copies'.
        constexpr D3D12_BARRIER_SYNC COMPUTE_QUEUE_SYNC = D3D12_BARRIER_SYNC_ALL | D3D12_BARRIER_SYNC_COMPUTE_SHADING | D3D12_BARRIER_SYNC_EXECUTE_INDIRECT | D3D12_BARRIER_SYNC_COPY |
                                                          D3D12_BARRIER_SYNC_CLEAR_UNORDERED_ACCESS_VIEW;
        constexpr D3D12_BARRIER_ACCESS COMPUTE_QUEUE_ACCESS = SHADER_ACCESS | D3D12_BARRIER_ACCESS_INDIRECT_ARGUMENT | D3D12_BARRIER_ACCESS_COPY_SOURCE | D3D12_BARRIER_ACCESS_COPY_DEST;
        constexpr D3D12_BARRIER_SYNC COPY_QUEUE_SYNC = D3D12_BARRIER_SYNC_ALL | D3D12_BARRIER_SYNC_COPY;
        constexpr D3D12_BARRIER_ACCESS COPY_QUEUE_ACCESS = D3D12_BARRIER_ACCESS_COPY_SOURCE | D3D12_BARRIER_ACCESS_COPY_DEST;

        uint64_t alignUp(uint64_t value, uint64_t alignment)
        {
            return (value + alignment - 1) / alignment * alignment;
        }
    }

    D3D12CommandBuffer::D3D12CommandBuffer(D3D12Device &device, D3D12_COMMAND_LIST_TYPE type) : device(device), type(type) {}

    bool D3D12CommandBuffer::initialize(const std::string &name)
    {
        ID3D12Device10 *d3d12 = device.getD3D12Device();
        HRESULT result = d3d12->CreateCommandAllocator(type, IID_PPV_ARGS(&allocator));
        if (SUCCEEDED(result))
            result = d3d12->CreateCommandList1(0, type, D3D12_COMMAND_LIST_FLAG_NONE, IID_PPV_ARGS(&list));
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
    // read the draw constants of a draw that set none, and every pipeline shares the one root signature. A compute list
    // sets only the compute side, a copy list none.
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
        constexpr uint32_t ZEROS[PUSH_CONSTANTS_SIZE / 4] = {};
        if (type != D3D12_COMMAND_LIST_TYPE_COPY)
        {
            ID3D12DescriptorHeap *heaps[2] = {device.getResourceHeap(), device.getSamplerHeap()};
            list->SetDescriptorHeaps(2, heaps);
            list->SetComputeRootSignature(device.getRootSignature());
            list->SetComputeRoot32BitConstants(PUSH_CONSTANTS_ROOT, PUSH_CONSTANTS_SIZE / 4, ZEROS, 0);
            list->SetComputeRoot32BitConstants(DRAW_CONSTANTS_ROOT, DRAW_CONSTANTS_WORDS, ZEROS, 0);
            list->SetComputeRootConstantBufferView(SCENE_CONSTANTS_ROOT, device.getZeroConstantsAddress());
        }
        if (type == D3D12_COMMAND_LIST_TYPE_DIRECT)
        {
            list->SetGraphicsRootSignature(device.getRootSignature());
            list->SetGraphicsRoot32BitConstants(PUSH_CONSTANTS_ROOT, PUSH_CONSTANTS_SIZE / 4, ZEROS, 0);
            list->SetGraphicsRoot32BitConstants(DRAW_CONSTANTS_ROOT, DRAW_CONSTANTS_WORDS, ZEROS, 0);
            list->SetGraphicsRootConstantBufferView(SCENE_CONSTANTS_ROOT, device.getZeroConstantsAddress());
        }
        pipeline = nullptr;
        computeState = nullptr;
        boundState = nullptr;
        cullMode = CullMode::NONE;
        firstInstance = 0;
        drawConstantsSet = true;
        timestamps.clear();
        readbackRows.clear();
        return true;
    }

    // The timestamps are resolved into their pools' readback buffers last, so the copies fall between none of them. A run
    // of queries written one after another (a timer's begin and end, the next timer's) is one copy.
    bool D3D12CommandBuffer::end()
    {
        for (size_t first = 0; first < timestamps.size();)
        {
            const auto [pool, index] = timestamps[first];
            size_t end = first + 1;
            while (end < timestamps.size() && timestamps[end].first == pool && timestamps[end].second == index + (end - first))
                ++end;
            list->ResolveQueryData(pool->heap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, index, static_cast<UINT>(end - first), pool->readback.Get(), static_cast<uint64_t>(index) * sizeof(uint64_t));
            first = end;
        }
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

    // From UNKNOWN the contents go: a render target, depth or storage texture is discarded, which is also the first use
    // that a texture placed over others needs (RenderContext's transient targets).
    bool D3D12CommandBuffer::transitionTexture(Texture *texture, TextureUsage oldUsage, TextureUsage newUsage)
    {
        D3D12TextureState before;
        D3D12TextureState after;
        if (newUsage == TextureUsage::UNKNOWN || !getTextureState(oldUsage, before) || !getTextureState(newUsage, after))
            return false;
        ID3D12Resource *resource = static_cast<D3D12Texture *>(texture)->resource.Get();
        D3D12_TEXTURE_BARRIER barrier = textureBarrier(resource, before, after, ALL_SUBRESOURCES);
        constexpr D3D12_RESOURCE_FLAGS DISCARDABLE = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL | D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        if (oldUsage == TextureUsage::UNKNOWN && (resource->GetDesc().Flags & DISCARDABLE) != 0)
            barrier.Flags = D3D12_TEXTURE_BARRIER_FLAG_DISCARD;
        textureBarriers(&barrier, 1);
        return true;
    }

    // A direct list's barriers are as given. On the compute queue the shading of any stage is the compute shader's, and
    // the draws' stages and accesses (index buffers, render targets, depth) go; on the copy queue all but the copies'.
    // A barrier with no stage left on a side has no access on it.
    D3D12_BARRIER_SYNC D3D12CommandBuffer::fitSync(D3D12_BARRIER_SYNC sync) const
    {
        if (type == D3D12_COMMAND_LIST_TYPE_DIRECT)
            return sync;
        if (type == D3D12_COMMAND_LIST_TYPE_COPY)
            return sync & COPY_QUEUE_SYNC;
        D3D12_BARRIER_SYNC fitted = sync & COMPUTE_QUEUE_SYNC;
        if ((sync & (D3D12_BARRIER_SYNC_ALL_SHADING | D3D12_BARRIER_SYNC_NON_PIXEL_SHADING)) != 0)
            fitted |= D3D12_BARRIER_SYNC_COMPUTE_SHADING;
        return fitted;
    }

    D3D12_BARRIER_ACCESS D3D12CommandBuffer::fitAccess(D3D12_BARRIER_ACCESS access, D3D12_BARRIER_SYNC fittedSync) const
    {
        if (type == D3D12_COMMAND_LIST_TYPE_DIRECT || access == D3D12_BARRIER_ACCESS_NO_ACCESS)
            return access;
        if (fittedSync == D3D12_BARRIER_SYNC_NONE)
            return D3D12_BARRIER_ACCESS_NO_ACCESS;
        const D3D12_BARRIER_ACCESS fitted = access & (type == D3D12_COMMAND_LIST_TYPE_COPY ? COPY_QUEUE_ACCESS : COMPUTE_QUEUE_ACCESS);
        return fitted == D3D12_BARRIER_ACCESS_COMMON && access != D3D12_BARRIER_ACCESS_COMMON ? D3D12_BARRIER_ACCESS_NO_ACCESS : fitted;
    }

    void D3D12CommandBuffer::globalBarrier(D3D12_BARRIER_SYNC syncBefore, D3D12_BARRIER_ACCESS accessBefore, D3D12_BARRIER_SYNC syncAfter, D3D12_BARRIER_ACCESS accessAfter)
    {
        syncBefore = fitSync(syncBefore);
        syncAfter = fitSync(syncAfter);
        if (syncBefore == D3D12_BARRIER_SYNC_NONE && syncAfter == D3D12_BARRIER_SYNC_NONE)
            return;
        const D3D12_GLOBAL_BARRIER barrier = {.SyncBefore = syncBefore,
                                              .SyncAfter = syncAfter,
                                              .AccessBefore = fitAccess(accessBefore, syncBefore),
                                              .AccessAfter = fitAccess(accessAfter, syncAfter)};
        const D3D12_BARRIER_GROUP group = {.Type = D3D12_BARRIER_TYPE_GLOBAL, .NumBarriers = 1, .pGlobalBarriers = &barrier};
        list->Barrier(1, &group);
    }

    void D3D12CommandBuffer::textureBarriers(D3D12_TEXTURE_BARRIER *barriers, uint32_t count)
    {
        if (count == 0)
            return;
        for (uint32_t i = 0; type != D3D12_COMMAND_LIST_TYPE_DIRECT && i < count; ++i)
        {
            barriers[i].SyncBefore = fitSync(barriers[i].SyncBefore);
            barriers[i].SyncAfter = fitSync(barriers[i].SyncAfter);
            barriers[i].AccessBefore = fitAccess(barriers[i].AccessBefore, barriers[i].SyncBefore);
            barriers[i].AccessAfter = fitAccess(barriers[i].AccessAfter, barriers[i].SyncAfter);
        }
        const D3D12_BARRIER_GROUP group = {.Type = D3D12_BARRIER_TYPE_TEXTURE, .NumBarriers = count, .pTextureBarriers = barriers};
        list->Barrier(1, &group);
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

    // The next draw sets the state of the new cull mode.
    void D3D12CommandBuffer::setCullMode(CullMode mode)
    {
        cullMode = mode;
    }

    // Draws and dispatches share the list's pipeline state, which each sets before it runs (setGraphicsState, dispatch).
    void D3D12CommandBuffer::bindPipeline(Pipeline *newPipeline)
    {
        auto *bound = static_cast<D3D12Pipeline *>(newPipeline);
        if (bound->compute)
        {
            computeState = bound->states[0].Get();
            setState(computeState);
            return;
        }
        pipeline = bound;
        list->IASetPrimitiveTopology(pipeline->topology);
        setGraphicsState();
    }

    void D3D12CommandBuffer::setState(ID3D12PipelineState *state)
    {
        if (state == boundState)
            return;
        list->SetPipelineState(state);
        boundState = state;
    }

    void D3D12CommandBuffer::setGraphicsState()
    {
        setState(pipeline->states[static_cast<uint32_t>(cullMode)].Get());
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

    // Graphics and compute have root arguments of their own: the constants go to the side the pipeline is on. The first
    // 8 bytes of RASM's push constants are the view's scene data (core.slang's PushConstants::scene), which the shaders
    // read through the constant buffer at b2: a reference to a live buffer at a 256-byte aligned address (each view's,
    // SCENE_DATA_STRIDE) sets it, and any other first 8 bytes (null, push constants of another kind, whose shaders do not
    // read b2) set zeros. A push that leaves the first 8 bytes keeps b2.
    void D3D12CommandBuffer::pushConstants(Pipeline *bound, const void *data, uint32_t size, uint32_t offset)
    {
        const bool compute = static_cast<D3D12Pipeline *>(bound)->compute;
        if (compute)
            list->SetComputeRoot32BitConstants(PUSH_CONSTANTS_ROOT, size / 4, data, offset / 4);
        else
            list->SetGraphicsRoot32BitConstants(PUSH_CONSTANTS_ROOT, size / 4, data, offset / 4);
        if (offset != 0 || size < sizeof(uint64_t))
            return;
        uint64_t scene = 0;
        std::memcpy(&scene, data, sizeof(scene));
        D3D12_GPU_VIRTUAL_ADDRESS address = device.getBufferAddress(scene);
        if (address == 0 || address % D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT != 0)
            address = device.getZeroConstantsAddress();
        if (compute)
            list->SetComputeRootConstantBufferView(SCENE_CONSTANTS_ROOT, address);
        else
            list->SetGraphicsRootConstantBufferView(SCENE_CONSTANTS_ROOT, address);
    }

    // SV_InstanceID starts at 0 whatever the first instance is, so getInstanceIndex adds the draw constants' second word.
    // A direct draw is the only draw of its call: index 0, as Vulkan's DrawIndex.
    void D3D12CommandBuffer::setDrawConstants(uint32_t first)
    {
        if (drawConstantsSet && first == firstInstance)
            return;
        const uint32_t words[DRAW_CONSTANTS_WORDS] = {0, first};
        list->SetGraphicsRoot32BitConstants(DRAW_CONSTANTS_ROOT, DRAW_CONSTANTS_WORDS, words, 0);
        firstInstance = first;
        drawConstantsSet = true;
    }

    void D3D12CommandBuffer::draw(uint32_t vertexCount, uint32_t instanceCount)
    {
        setGraphicsState();
        setDrawConstants(0);
        list->DrawInstanced(vertexCount, instanceCount, 0, 0);
    }

    void D3D12CommandBuffer::drawIndexed(uint32_t indexCount, uint32_t instanceCount, uint32_t vertexOffset, uint32_t firstIndex, uint32_t first)
    {
        setGraphicsState();
        setDrawConstants(first);
        list->DrawIndexedInstanced(indexCount, instanceCount, firstIndex, static_cast<INT>(vertexOffset), first);
    }

    // ExecuteIndirect counts each draw's index in its call into the draw constants' first word (the command signature's
    // incrementing constant), which leaves the draw constants unknown after it. The records are Vulkan's. One draw's
    // stride is not used (Vulkan takes 0), so it is the device's.
    void D3D12CommandBuffer::drawIndexedIndirect(Buffer *buffer, uint64_t offset, uint32_t drawCount, uint32_t stride)
    {
        ID3D12CommandSignature *signature = device.getDrawSignature(drawCount <= 1 ? device.getFacts().indirectDrawStride : stride);
        if (signature == nullptr)
            return;
        setGraphicsState();
        list->ExecuteIndirect(signature, drawCount, static_cast<D3D12Buffer *>(buffer)->resource.Get(), offset, nullptr, 0);
        drawConstantsSet = false;
    }

    void D3D12CommandBuffer::drawIndexedIndirectCount(Buffer *buffer, uint64_t offset, Buffer *countBuffer, uint64_t countOffset, uint32_t maxDrawCount, uint32_t stride)
    {
        ID3D12CommandSignature *signature = device.getDrawSignature(maxDrawCount <= 1 ? device.getFacts().indirectDrawStride : stride);
        if (signature == nullptr)
            return;
        setGraphicsState();
        list->ExecuteIndirect(signature, maxDrawCount, static_cast<D3D12Buffer *>(buffer)->resource.Get(), offset, static_cast<D3D12Buffer *>(countBuffer)->resource.Get(),
                              countOffset);
        drawConstantsSet = false;
    }

    // Each record is three group counts, as on Vulkan. ExecuteIndirect's records are 12 bytes apart: records further
    // apart are dispatched one at a time. The mesh shaders read no draw constants.
    void D3D12CommandBuffer::drawMeshTasksIndirect(Buffer *buffer, uint64_t offset, uint32_t drawCount, uint32_t stride)
    {
        ID3D12CommandSignature *signature = device.getMeshSignature();
        if (signature == nullptr)
            return;
        setGraphicsState();
        ID3D12Resource *resource = static_cast<D3D12Buffer *>(buffer)->resource.Get();
        if (drawCount <= 1 || stride == sizeof(D3D12_DISPATCH_MESH_ARGUMENTS))
        {
            list->ExecuteIndirect(signature, drawCount, resource, offset, nullptr, 0);
            return;
        }
        for (uint32_t i = 0; i < drawCount; ++i)
            list->ExecuteIndirect(signature, 1, resource, offset + static_cast<uint64_t>(i) * stride, nullptr, 0);
    }

    void D3D12CommandBuffer::dispatch(uint32_t groupCountX, uint32_t groupCountY, uint32_t groupCountZ)
    {
        setState(computeState);
        list->Dispatch(groupCountX, groupCountY, groupCountZ);
    }

    void D3D12CommandBuffer::dispatchIndirect(Buffer *buffer, uint64_t offset)
    {
        setState(computeState);
        list->ExecuteIndirect(device.getDispatchSignature(), 1, static_cast<D3D12Buffer *>(buffer)->resource.Get(), offset, nullptr, 0);
    }

    // A global barrier, as Vulkan's memory barrier: the writes before it (shaders write buffers only through their UAVs)
    // reach every read and write after it. Reads before it only have to finish. The host needs no barrier: its writes are
    // seen by the next submit, and the GPU's by the host once the submit's fence is reached.
    void D3D12CommandBuffer::memoryBarrier(PipelineStage before, PipelineStage after)
    {
        const D3D12_BARRIER_SYNC syncBefore = toSync(before);
        const D3D12_BARRIER_SYNC syncAfter = toSync(after);
        if (syncBefore == D3D12_BARRIER_SYNC_NONE || syncAfter == D3D12_BARRIER_SYNC_NONE)
            return;
        // Each sync scope names an access it has: the indirect stage's is the records' read.
        globalBarrier(syncBefore, D3D12_BARRIER_ACCESS_UNORDERED_ACCESS | D3D12_BARRIER_ACCESS_INDIRECT_ARGUMENT, syncAfter, toReadAccess(after));
    }

    // Textures placed in the same memory: the next one's attachment and storage writes wait for every use of the ones
    // there before, as on Vulkan. A global barrier names no layout, so it covers the storage writes; each new texture's
    // first barrier comes from UNKNOWN, after all earlier work, and discards (transitionTexture), which D3D12 asks of the
    // first use of a texture placed over others.
    void D3D12CommandBuffer::aliasingBarrier()
    {
        globalBarrier(D3D12_BARRIER_SYNC_ALL_SHADING, D3D12_BARRIER_ACCESS_UNORDERED_ACCESS, D3D12_BARRIER_SYNC_ALL_SHADING,
                      D3D12_BARRIER_ACCESS_UNORDERED_ACCESS | D3D12_BARRIER_ACCESS_SHADER_RESOURCE);
    }

    // The copies may overwrite what earlier commands of this list read or write, may read what they wrote (the GPU's
    // counters, P42), and any later command may read the result. Earlier submits are done before this one starts.
    void D3D12CommandBuffer::copyBuffers(Buffer *src, const BufferCopy *copies, uint32_t copyCount)
    {
        globalBarrier(D3D12_BARRIER_SYNC_ALL, D3D12_BARRIER_ACCESS_UNORDERED_ACCESS | D3D12_BARRIER_ACCESS_COPY_DEST, D3D12_BARRIER_SYNC_COPY,
                      D3D12_BARRIER_ACCESS_COPY_SOURCE | D3D12_BARRIER_ACCESS_COPY_DEST);
        ID3D12Resource *source = static_cast<D3D12Buffer *>(src)->resource.Get();
        for (uint32_t i = 0; i < copyCount; ++i)
        {
            const BufferCopy &copy = copies[i];
            list->CopyBufferRegion(static_cast<D3D12Buffer *>(copy.dst)->resource.Get(), copy.dstOffset, source, copy.srcOffset, copy.size);
        }
        globalBarrier(D3D12_BARRIER_SYNC_COPY, D3D12_BARRIER_ACCESS_COPY_DEST, D3D12_BARRIER_SYNC_ALL, ANY_BUFFER_ACCESS);
    }

    // A texture's first copy of its fill discards it (UNDEFINED to COPY_DEST); a fill that an earlier batch began left it
    // in COPY_DEST. After its fill's last copy it goes to SHADER_RESOURCE, the layout of a sampled texture. A copy queue
    // copies only into COMMON, the one layout every queue shares, and leaves the texture there: the release half of the
    // queue ownership transfer, which acquireTextures completes on the direct queue. Each copy takes rows [y, y + height) of a mip of layer 0, their rows rowPitch bytes apart in the staging ring (256-byte
    // multiples, DeviceFacts::copyRowAlignment), from a 512-byte aligned offset. A block-compressed mip's copy covers
    // whole blocks, as D3D12 lays it out.
    void D3D12CommandBuffer::copyToTextures(Buffer *src, const TextureCopy *copies, uint32_t copyCount)
    {
        D3D12TextureState discarded;
        D3D12TextureState copyState;
        D3D12TextureState sampled;
        getTextureState(TextureUsage::UNKNOWN, discarded);
        getTextureState(TextureUsage::COPY_DESTINATION, copyState);
        getTextureState(TextureUsage::SAMPLED, sampled);
        const bool copyList = type == D3D12_COMMAND_LIST_TYPE_COPY;
        if (copyList)
            copyState.layout = D3D12_BARRIER_LAYOUT_COMMON;
        std::vector<D3D12_TEXTURE_BARRIER> barriers;
        for (uint32_t i = 0; i < copyCount; ++i)
        {
            if (copies[i].discard)
                barriers.push_back(textureBarrier(static_cast<D3D12Texture *>(copies[i].dst)->resource.Get(), discarded, copyState, ALL_SUBRESOURCES));
        }
        textureBarriers(barriers.data(), static_cast<uint32_t>(barriers.size()));

        ID3D12Resource *source = static_cast<D3D12Buffer *>(src)->resource.Get();
        barriers.clear();
        for (uint32_t i = 0; i < copyCount; ++i)
        {
            const TextureCopy &copy = copies[i];
            auto *texture = static_cast<D3D12Texture *>(copy.dst);
            const FormatBlock block = getFormatBlock(texture->desc.format);
            const uint64_t width = alignUp(std::max(1u, texture->desc.width >> copy.mip), block.width);
            const uint64_t mipHeight = alignUp(std::max(1u, texture->desc.height >> copy.mip), block.height);
            const D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = {.Offset = copy.srcOffset,
                                                                  .Footprint = {.Format = texture->resource->GetDesc().Format,
                                                                                .Width = static_cast<UINT>(width),
                                                                                .Height = static_cast<UINT>(std::min<uint64_t>(alignUp(copy.height, block.height), mipHeight - copy.y)),
                                                                                .Depth = 1,
                                                                                .RowPitch = copy.rowPitch}};
            const D3D12_TEXTURE_COPY_LOCATION to = {.pResource = texture->resource.Get(), .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, .SubresourceIndex = copy.mip};
            const D3D12_TEXTURE_COPY_LOCATION from = {.pResource = source, .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, .PlacedFootprint = footprint};
            list->CopyTextureRegion(&to, 0, copy.y, 0, &from, nullptr);
            if (copy.last && !copyList)
                barriers.push_back(textureBarrier(texture->resource.Get(), copyState, {sampled.layout, D3D12_BARRIER_SYNC_ALL, sampled.access}, ALL_SUBRESOURCES));
        }
        textureBarriers(barriers.data(), static_cast<uint32_t>(barriers.size()));
    }

    // The direct queue takes the textures a copy queue left in COMMON (copyToTextures) after its wait for that submit's
    // fence, which ordered the copies before it: the layout moves on to the sampled one for every later read.
    void D3D12CommandBuffer::acquireTextures(Texture *const *textures, uint32_t count)
    {
        D3D12TextureState sampled;
        getTextureState(TextureUsage::SAMPLED, sampled);
        const D3D12TextureState released = {D3D12_BARRIER_LAYOUT_COMMON, D3D12_BARRIER_SYNC_NONE, D3D12_BARRIER_ACCESS_NO_ACCESS};
        std::vector<D3D12_TEXTURE_BARRIER> barriers;
        for (uint32_t i = 0; i < count; ++i)
            barriers.push_back(textureBarrier(static_cast<D3D12Texture *>(textures[i])->resource.Get(), released, {sampled.layout, D3D12_BARRIER_SYNC_ALL, sampled.access}, ALL_SUBRESOURCES));
        textureBarriers(barriers.data(), static_cast<uint32_t>(barriers.size()));
    }

    // The texture leaves its state for COPY_SOURCE only around the copy, as on Vulkan. The rows land packed in dst. A
    // depth texture gives its depth plane, 4 bytes a texel, and only whole: D3D12 copies no part of a depth texture. The
    // host reads the buffer after the submit's fence, and the end of the submit makes the copy visible to it.
    void D3D12CommandBuffer::copyFromTexture(Texture *src, TextureUsage state, uint32_t layer, uint32_t mip, Buffer *dst, uint64_t dstOffset, uint32_t width, uint32_t height)
    {
        auto *texture = static_cast<D3D12Texture *>(src);
        const bool depth = isDepthFormat(src->desc.format);
        const uint64_t rowPitch = depth ? uint64_t{4} * width : getTextureLevelSize(src->desc.format, width, 1);
        if (depth && (width != std::max(1u, src->desc.width >> mip) || height != std::max(1u, src->desc.height >> mip)))
        {
            spdlog::error("D3D12 copies only a whole mip of a depth texture ('{}').", src->desc.name);
            return;
        }
        D3D12TextureState before;
        D3D12TextureState copy;
        if (state == TextureUsage::UNKNOWN || !getTextureState(state, before) || !getTextureState(TextureUsage::COPY_SOURCE, copy))
            return;

        // Without unrestricted copy pitches a texture's rows go to a buffer 256 bytes apart, from a 512-byte aligned
        // offset: they land in a buffer of their own first, and a copy per row packs them into dst.
        const bool padded = !device.hasUnrestrictedCopyPitch() && (rowPitch % D3D12_TEXTURE_DATA_PITCH_ALIGNMENT != 0 || dstOffset % D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT != 0);
        const uint64_t pitch = padded ? alignUp(rowPitch, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT) : rowPitch;
        ID3D12Resource *target = static_cast<D3D12Buffer *>(dst)->resource.Get();
        if (padded)
        {
            const D3D12MA::ALLOCATION_DESC allocationDesc = {.HeapType = D3D12_HEAP_TYPE_DEFAULT};
            const D3D12_RESOURCE_DESC1 rowsDesc = {.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER,
                                                   .Width = pitch * height,
                                                   .Height = 1,
                                                   .DepthOrArraySize = 1,
                                                   .MipLevels = 1,
                                                   .SampleDesc = {.Count = 1},
                                                   .Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR};
            ComPtr<D3D12MA::Allocation> rows;
            const HRESULT result = device.getAllocator()->CreateResource3(&allocationDesc, &rowsDesc, D3D12_BARRIER_LAYOUT_UNDEFINED, nullptr, 0, nullptr, &rows, IID_NULL, nullptr);
            if (FAILED(result))
            {
                spdlog::error("D3D12: failed to create the rows of a readback of '{}': {}.", src->desc.name, toHresultString(result));
                return;
            }
            target = rows->GetResource();
            readbackRows.push_back(rows);
        }

        const D3D12_BARRIER_SUBRESOURCE_RANGE range = {.IndexOrFirstMipLevel = mip,
                                                       .NumMipLevels = 1,
                                                       .FirstArraySlice = layer,
                                                       .NumArraySlices = 1,
                                                       .FirstPlane = 0,
                                                       .NumPlanes = hasStencilFormat(src->desc.format) ? 2u : 1u};
        D3D12_TEXTURE_BARRIER barrier = textureBarrier(texture->resource.Get(), before, copy, range);
        textureBarriers(&barrier, 1);

        // The footprint's format is the copied plane's (a depth texture gives its depth).
        const D3D12_RESOURCE_DESC desc = texture->resource->GetDesc();
        const uint32_t subresource = mip + layer * desc.MipLevels;
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = {};
        device.getD3D12Device()->GetCopyableFootprints(&desc, subresource, 1, 0, &footprint, nullptr, nullptr, nullptr);
        footprint.Offset = padded ? 0 : dstOffset;
        footprint.Footprint.Width = width;
        footprint.Footprint.Height = height;
        footprint.Footprint.RowPitch = static_cast<UINT>(pitch);
        const D3D12_TEXTURE_COPY_LOCATION to = {.pResource = target, .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, .PlacedFootprint = footprint};
        const D3D12_TEXTURE_COPY_LOCATION from = {.pResource = texture->resource.Get(), .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, .SubresourceIndex = subresource};
        const D3D12_BOX box = {.left = 0, .top = 0, .front = 0, .right = width, .bottom = height, .back = 1};
        list->CopyTextureRegion(&to, 0, 0, 0, &from, depth ? nullptr : &box);

        barrier = textureBarrier(texture->resource.Get(), copy, before, range);
        textureBarriers(&barrier, 1);
        if (!padded)
            return;
        const D3D12_BUFFER_BARRIER rowsBarrier = bufferBarrier(target, D3D12_BARRIER_SYNC_COPY, D3D12_BARRIER_ACCESS_COPY_DEST, D3D12_BARRIER_SYNC_COPY, D3D12_BARRIER_ACCESS_COPY_SOURCE);
        const D3D12_BARRIER_GROUP rowsGroup = {.Type = D3D12_BARRIER_TYPE_BUFFER, .NumBarriers = 1, .pBufferBarriers = &rowsBarrier};
        list->Barrier(1, &rowsGroup);
        // A row of blocks at a time: a block-compressed format's rows are its blocks' height of texels.
        const uint32_t blockHeight = getFormatBlock(src->desc.format).height;
        for (uint32_t row = 0; row < (height + blockHeight - 1) / blockHeight; ++row)
            list->CopyBufferRegion(static_cast<D3D12Buffer *>(dst)->resource.Get(), dstOffset + row * rowPitch, target, row * pitch, rowPitch);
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
