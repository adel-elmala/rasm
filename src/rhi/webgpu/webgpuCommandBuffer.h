// clang-format off
#pragma once

#include "rhi/device.h"
#include "rhi/webgpu/webgpuBindings.h"
#include "rhi/webgpu/webgpuTypes.h"

#include <string>
#include <vector>

namespace rasm::rhi
{
    class WebGPUDevice;

    // A block of the push constants' uniform ring: each draw or dispatch whose push constants changed takes the next
    // slot (16 bytes at the device's uniform offset alignment, 256 on most) and binds group 0 at its offset. The CPU
    // writes the slots into bytes, and end() hands the used part to the queue, which runs that write before the submit.
    // Group 0 also holds the storage pools: the block's group of each layout is made again when a pool was added.
    struct UniformBlock
    {
        WGPUBuffer                  buffer              = nullptr;
        WGPUBindGroup               groups[2]           = {};       // by LayoutKind
        uint32_t                    generation          = 0;        // WebGPUBindings::getPoolGeneration when the groups were made
        std::vector<uint8_t>        bytes;
        uint32_t                    used                = 0;
    };

    // The bind groups bound in the open pass, so a draw sets only what changed.
    struct BoundGroups
    {
        WGPUBindGroup               groups[4]           = {};
        uint32_t                    offsets[4][2]       = {};       // a group's dynamic offsets: group 0 has two
    };

    // A command encoder of its own, made in begin() and finished in end(), as WebGPU's command buffers are used once.
    // Render passes are WebGPU's: the viewport, scissor, pipeline and bind groups are state of a pass, so a pass starts
    // with the last ones set. Dispatches go into a compute pass, open from the first dispatch to the next command that is
    // not one. Barriers and layout changes are WebGPU's own work: they record nothing.
    class WebGPUCommandBuffer final : public CommandBuffer
    {
    public:
                                    WebGPUCommandBuffer(WebGPUDevice& device, const std::string& name);
                                    ~WebGPUCommandBuffer() override;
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
        void                        copyFromTexture(Texture* src, TextureUsage state, uint32_t layer, uint32_t mip, Buffer* dst, uint64_t dstOffset, uint32_t width, uint32_t height) override;
        void                        writeTimestamp(QueryPool* pool, uint32_t index) override;
        void                        setPassTextures(const PassTextures& passTextures) override;
        void                        setMaterialTextures(Texture* const* textures, uint32_t count) override;
        WGPUCommandBuffer           takeFinished();
        void                        endMappings();              // of the buffers it writes and the host reads, around its submit
        void                        beginMappings();

    private:
        bool                        setDrawState();
        bool                        setDispatchState();
        WGPUBindGroup               takePushSlot(LayoutKind kind);
        void                        bindGroup(uint32_t index, WGPUBindGroup group, const uint32_t* offsets, uint32_t offsetCount);
        void                        endComputePass();
        void                        releaseEncoder();
        void                        addReadTarget(WebGPUBuffer* buffer);

        WebGPUDevice&               device;
        std::string                 name;
        WGPUCommandEncoder          encoder             = nullptr;
        WGPURenderPassEncoder       pass                = nullptr;
        WGPUComputePassEncoder      computePass         = nullptr;
        WGPUCommandBuffer           finished            = nullptr;  // from end() to the submit
        WebGPUPipeline*             pipeline            = nullptr;  // the graphics pipeline
        WebGPUPipeline*             computePipeline     = nullptr;
        CullMode                    cullMode            = CullMode::NONE;
        WGPURenderPipeline          passPipeline        = nullptr;  // the render pass's bound pipeline
        bool                        passDepthOrSample   = false;    // and whether it writes frag_depth or reads sample_index (B53)
        WGPUComputePipeline         passCompute         = nullptr;  // the compute pass's
        BoundGroups                 bound;                          // in the open pass
        WGPUBindGroup               passGroup           = nullptr;  // group 1: setPassTextures's, or the empty slots'
        WGPUBindGroup               materialGroup       = nullptr;  // group 2: setMaterialTextures's, or the empty slots'
        Texture*                    materialTextures[MATERIAL_GROUP_TEXTURES] = {};   // materialGroup's
        Texture*                    attachments[MAX_COLOR_ATTACHMENTS + 1] = {};    // the open render pass's, which no group may bind
        uint8_t                     pushData[PUSH_CONSTANTS_BYTES] = {};
        bool                        pushChanged         = true;     // since the last slot was taken
        uint32_t                    pushOffset          = 0;        // the last slot's, in uniforms[uniformBlock]
        uint32_t                    sceneOffset         = 0;        // binding 8's: the uniform pool's copy of the buffer the push constants' first 8 bytes name
        std::vector<UniformBlock>   uniforms;
        uint32_t                    uniformBlock        = 0;        // the block the next slot is taken from
        WebGPUBuffer*               indexBuffer         = nullptr;
        uint64_t                    indexOffset         = 0;
        WGPUIndexFormat             indexFormat         = WGPUIndexFormat_Uint32;
        bool                        indexBound          = false;    // in the open render pass
        WGPUBuffer                  indirectArguments   = nullptr;  // a dispatch's arguments copied out of a pool (dispatchIndirect)
        uint32_t                    indirectUsed        = 0;
        uint32_t                    indirectCapacity    = 0;
        WGPUBuffer                  readbackRows        = nullptr;  // a readback's padded rows (copyFromTexture), kept for the next
        uint64_t                    readbackRowsSize    = 0;
        float                       viewport[6]         = {};
        uint32_t                    scissor[4]          = {};
        bool                        viewportSet         = false;
        bool                        scissorSet          = false;
        std::vector<WebGPUQueryPool*> timestampPools;               // written since begin(), resolved in end()
        std::vector<WebGPUBuffer*>  readTargets;                    // hostReadable buffers copied into since begin()
        bool                        warnedTimestampInPass = false;
        bool                        warnedIndirectCount = false;
    };
}
// clang-format on
