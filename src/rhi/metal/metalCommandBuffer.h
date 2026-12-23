// clang-format off
#pragma once

#include "rhi/device.h"
#include "rhi/metal/metalTypes.h"

#include <string>
#include <vector>

namespace rasm::rhi
{
    class MetalDevice;

    // A command buffer and its allocator, reset in begin() (the frame's fence wait comes first). Render passes are render
    // encoders; copies, dispatches and timestamps outside a pass share one compute encoder until the next pass. Metal 4
    // tracks no hazards: each encoder starts after all earlier work of the queue (a queue barrier), and each copy or
    // dispatch after the encoder's earlier ones (phase 6 PR 17 narrows both to the barriers RASM asks for). Bindings are
    // argument tables of buffer addresses: the push constants and a draw's index are slots of a constant ring, 64 KiB
    // blocks of shared memory that begin() starts over.
    class MetalCommandBuffer final : public CommandBuffer
    {
    public:
                                      MetalCommandBuffer(MetalDevice& device, const std::string& name);
                                      ~MetalCommandBuffer() override;
        bool                          initialize();
        bool                          begin() override;
        bool                          end() override;
        bool                          transitionTexture(Texture* texture, TextureUsage oldUsage, TextureUsage newUsage) override;
        void                          beginRendering(Texture* const* colorAttachments, uint32_t colorCount, Texture* depthAttachment, const glm::vec4& clearColor, const AttachmentOps& ops, uint32_t face) override;
        void                          endRendering() override;
        void                          setViewport(float x, float y, float width, float height, float minDepth, float maxDepth) override;
        void                          setScissor(int32_t x, int32_t y, uint32_t width, uint32_t height) override;
        void                          setCullMode(CullMode cullMode) override;
        void                          bindPipeline(Pipeline* pipeline) override;
        void                          bindIndexBuffer(Buffer* buffer, uint64_t offset, Format indexType) override;
        void                          bindDescriptorSet(Pipeline* pipeline, DescriptorSet* descriptorSet, uint32_t setIndex) override;
        void                          pushConstants(Pipeline* pipeline, const void* data, uint32_t size, uint32_t offset) override;
        void                          draw(uint32_t vertexCount, uint32_t instanceCount) override;
        void                          drawIndexed(uint32_t indexCount, uint32_t instanceCount, uint32_t vertexOffset, uint32_t firstIndex, uint32_t firstInstance) override;
        void                          drawIndexedIndirect(Buffer* buffer, uint64_t offset, uint32_t drawCount, uint32_t stride) override;
        void                          drawIndexedIndirectCount(Buffer* buffer, uint64_t offset, Buffer* countBuffer, uint64_t countOffset, uint32_t maxDrawCount, uint32_t stride) override;
        void                          drawMeshTasksIndirect(Buffer* buffer, uint64_t offset, uint32_t drawCount, uint32_t stride) override;
        void                          dispatch(uint32_t groupCountX, uint32_t groupCountY, uint32_t groupCountZ) override;
        void                          dispatchIndirect(Buffer* buffer, uint64_t offset) override;
        void                          memoryBarrier(PipelineStage before, PipelineStage after) override;
        void                          aliasingBarrier() override;
        void                          copyBuffers(Buffer* src, const BufferCopy* copies, uint32_t copyCount) override;
        void                          copyToTextures(Buffer* src, const TextureCopy* copies, uint32_t copyCount) override;
        void                          copyFromTexture(Texture* src, TextureUsage state, uint32_t layer, uint32_t mip, Buffer* dst, uint64_t dstOffset, uint32_t width, uint32_t height) override;
        void                          writeTimestamp(QueryPool* pool, uint32_t index) override;
        MTL4::CommandBuffer*          getMTLCommandBuffer() const;

    private:
        uint64_t                      takeConstantSlot(const void* data, uint32_t size);
        void                          bindPushConstants(MTL4::ArgumentTable* table, uint64_t& boundAddress);
        void                          setDrawIndex(uint32_t drawIndex);
        bool                          beginDraw();
        MTL4::ComputeCommandEncoder*  beginComputeWork();
        void                          endCompute();
        MTL4::VisibilityOptions       takeQueueVisibility();
        bool                          isRecording(const char* what) const;

        MetalDevice&                  device;
        std::string                   name;
        MTL4::CommandBuffer*          commandBuffer       = nullptr;
        MTL4::CommandAllocator*       allocator           = nullptr;
        MTL4::ArgumentTable*          renderTable         = nullptr;
        MTL4::ArgumentTable*          computeTable        = nullptr;
        MTL4::RenderCommandEncoder*   renderEncoder       = nullptr;
        MTL4::ComputeCommandEncoder*  computeEncoder      = nullptr;
        bool                          recording           = false;
        bool                          computeWorked       = false;    // the compute encoder has a copy or dispatch the next one waits for
        MetalPipeline*                renderPipeline      = nullptr;
        MetalPipeline*                encoderPipeline     = nullptr;  // the render encoder's
        MetalPipeline*                computePipeline     = nullptr;
        CullMode                      cullMode            = CullMode::NONE;
        MTL::Viewport                 viewport            = {};
        MTL::ScissorRect              scissor             = {};
        bool                          viewportSet         = false;
        bool                          scissorSet          = false;
        bool                          aliased             = false;    // an aliasing barrier the next encoder's barrier carries
        bool                          warnedIndirectCount = false;
        uint32_t                      targetWidth         = 0;        // the pass's attachments, which the scissor stays inside
        uint32_t                      targetHeight        = 0;
        MetalBuffer*                  indexBuffer         = nullptr;
        uint64_t                      indexOffset         = 0;
        MTL::IndexType                indexType           = MTL::IndexTypeUInt32;
        uint8_t                       pushData[PUSH_CONSTANTS_SIZE] = {};
        bool                          pushChanged         = true;     // since the last slot was taken
        uint64_t                      pushAddress         = 0;        // the last slot's
        uint64_t                      renderPushAddress   = 0;        // what each table holds at PUSH_CONSTANTS_INDEX
        uint64_t                      computePushAddress  = 0;
        std::vector<MTL::Buffer*>     constantBlocks;
        uint32_t                      constantBlock       = 0;        // the block the next slot is taken from
        uint32_t                      constantUsed        = 0;        // bytes of it taken
    };
}
// clang-format on
