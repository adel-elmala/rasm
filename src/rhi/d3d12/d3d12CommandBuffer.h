// clang-format off
#pragma once

#include "rhi/device.h"
#include "rhi/d3d12/d3d12Types.h"

#include <string>
#include <utility>
#include <vector>

namespace rasm::rhi
{
    class D3D12Device;

    // A command allocator and a command list of its own, reset as a whole in begin(): like a Vulkan command buffer of
    // RASM's, it is recorded again each time it is used, once the GPU is done with its last submit. A D3D12 command list
    // has one pipeline state for draws and dispatches alike, so the graphics state is set again before a draw that
    // follows a dispatch. A list of the compute or the copy queue keeps its barriers to the stages and accesses that
    // queue has (fitSync, fitAccess).
    class D3D12CommandBuffer final : public CommandBuffer
    {
    public:
                                    D3D12CommandBuffer(D3D12Device& device, D3D12_COMMAND_LIST_TYPE type);
        bool                        initialize(const std::string& name);
        bool                        begin() override;
        bool                        end() override;
        bool                        transitionTexture(Texture* texture, TextureUsage oldUsage, TextureUsage newUsage) override;
        void                        beginRendering(Texture* const* colorAttachments, uint32_t colorCount, Texture* depthAttachment, const glm::vec4& clearColor, const AttachmentOps& ops, uint32_t face) override;
        void                        endRendering() override;
        void                        setViewport(float x, float y, float width, float height, float minDepth, float maxDepth) override;
        void                        setScissor(int32_t x, int32_t y, uint32_t width, uint32_t height) override;
        void                        setCullMode(CullMode cullMode) override;
        void                        bindPipeline(Pipeline* pipeline) override;
        void                        bindIndexBuffer(Buffer* buffer, uint64_t offset, Format indexType) override;
        void                        bindDescriptorSet(Pipeline* pipeline, DescriptorSet* descriptorSet, uint32_t setIndex) override;
        void                        pushConstants(Pipeline* pipeline, const void* data, uint32_t size, uint32_t offset) override;
        void                        draw(uint32_t vertexCount, uint32_t instanceCount) override;
        void                        drawIndexed(uint32_t indexCount, uint32_t instanceCount, uint32_t vertexOffset, uint32_t firstIndex, uint32_t firstInstance) override;
        void                        drawIndexedIndirect(Buffer* buffer, uint64_t offset, uint32_t drawCount, uint32_t stride) override;
        void                        drawIndexedIndirectCount(Buffer* buffer, uint64_t offset, Buffer* countBuffer, uint64_t countOffset, uint32_t maxDrawCount, uint32_t stride) override;
        void                        drawMeshTasksIndirect(Buffer* buffer, uint64_t offset, uint32_t drawCount, uint32_t stride) override;
        void                        dispatch(uint32_t groupCountX, uint32_t groupCountY, uint32_t groupCountZ) override;
        void                        dispatchIndirect(Buffer* buffer, uint64_t offset) override;
        void                        memoryBarrier(PipelineStage before, PipelineStage after) override;
        void                        aliasingBarrier() override;
        void                        copyBuffers(Buffer* src, const BufferCopy* copies, uint32_t copyCount) override;
        void                        copyToTextures(Buffer* src, const TextureCopy* copies, uint32_t copyCount) override;
        void                        acquireTextures(Texture* const* textures, uint32_t count) override;
        void                        copyFromTexture(Texture* src, TextureUsage state, uint32_t layer, uint32_t mip, Buffer* dst, uint64_t dstOffset, uint32_t width, uint32_t height) override;
        void                        writeTimestamp(QueryPool* pool, uint32_t index) override;
        ID3D12CommandList*          getCommandList() const;

    private:
        void                        setState(ID3D12PipelineState* state);
        void                        setGraphicsState();
        void                        setDrawConstants(uint32_t firstInstance);
        D3D12_BARRIER_SYNC          fitSync(D3D12_BARRIER_SYNC sync) const;
        D3D12_BARRIER_ACCESS        fitAccess(D3D12_BARRIER_ACCESS access, D3D12_BARRIER_SYNC fittedSync) const;
        void                        globalBarrier(D3D12_BARRIER_SYNC syncBefore, D3D12_BARRIER_ACCESS accessBefore, D3D12_BARRIER_SYNC syncAfter, D3D12_BARRIER_ACCESS accessAfter);
        void                        textureBarriers(D3D12_TEXTURE_BARRIER* barriers, uint32_t count);

        D3D12Device&                            device;
        D3D12_COMMAND_LIST_TYPE                 type;
        ComPtr<ID3D12CommandAllocator>          allocator;
        ComPtr<ID3D12GraphicsCommandList7>      list;
        D3D12Pipeline*                          pipeline            = nullptr;  // the bound graphics pipeline, whose state follows the cull mode
        ID3D12PipelineState*                    computeState        = nullptr;  // the bound compute pipeline's
        ID3D12PipelineState*                    boundState          = nullptr;  // the list's pipeline state, graphics or compute
        CullMode                                cullMode            = CullMode::NONE;
        uint32_t                                firstInstance       = 0;        // the draw constants' second word, as last set
        bool                                    drawConstantsSet    = false;    // false after an indirect draw, which counted the first word up
        std::vector<std::pair<D3D12QueryPool*, uint32_t>> timestamps;          // written since begin(), resolved in end()
        std::vector<ComPtr<D3D12MA::Allocation>> readbackRows;                  // copyFromTexture's padded rows, kept until the next begin()
    };
}
// clang-format on
