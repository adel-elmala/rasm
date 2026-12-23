// clang-format off
#pragma once

#include "rhi/device.h"
#include "rhi/metal/metalTypes.h"
#include "rhi/metal/metalQueue.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace rasm::rhi
{
    // The Metal 4 device (development plan, phase 6, "Metal"): Apple silicon on macOS 26 or later, one MTL4 queue, shared
    // events for the fences, a constant ring for the push constants, and one residency set that holds every buffer and
    // texture. So far it brings up buffers, textures and the bindless tables, render and compute pipelines, copies,
    // readbacks, timestamps and the layer's drawables; the rest of the RHI (indirect counts, mesh shaders, placed
    // textures) fails with an error that names the PR that brings it.
    class MetalDevice final : public Device
    {
    public:
                                    MetalDevice() = default;
                                    ~MetalDevice() override;
        bool                        initialize(const DeviceDesc& desc);
        Buffer*                     createBuffer(const BufferDesc& desc) override;
        Texture*                    createTexture(const TextureDesc& desc) override;
        MemoryRequirements          getTextureMemoryRequirements(const TextureDesc& desc) override;
        Heap*                       createHeap(uint64_t size, uint64_t alignment, uint32_t heapKind, const std::string& name) override;
        Texture*                    createPlacedTexture(const TextureDesc& desc, Heap* heap, uint64_t offset) override;
        Sampler*                    createSampler(const SamplerDesc& desc) override;
        Shader*                     createShader(const ShaderDesc& desc) override;
        Pipeline*                   createGraphicsPipeline(const PipelineDesc& desc, Shader* vertexShader, Shader* fragmentShader, DescriptorSetLayout* layout) override;
        Pipeline*                   createComputePipeline(const PipelineDesc& desc, Shader* computeShader, DescriptorSetLayout* layout) override;
        Pipeline*                   createMeshPipeline(const PipelineDesc& desc, Shader* taskShader, Shader* meshShader, Shader* fragmentShader, DescriptorSetLayout* layout) override;
        DescriptorSetLayout*        createBindlessDescriptorSetLayout(const BindlessDescriptorSetLayoutDesc& desc) override;
        DescriptorPool*             createDescriptorPool(const DescriptorPoolDesc& desc) override;
        DescriptorSet*              allocateDescriptorSet(const std::string& name, DescriptorPool* pool, DescriptorSetLayout* layout) override;
        CommandBuffer*              createCommandBuffer(QueueType queueType, const std::string& name) override;
        Fence*                      createFence(uint64_t initialValue, const std::string& name) override;
        Swapchain*                  createSwapchain(const SwapchainDesc& desc) override;
        QueryPool*                  createTimestampQueryPool(uint32_t count, const std::string& name) override;
        void                        destroyBuffer(Buffer* buffer) override;
        void                        destroyTexture(Texture* texture) override;
        void                        destroyHeap(Heap* heap) override;
        void                        destroySampler(Sampler* sampler) override;
        void                        destroyShader(Shader* shader) override;
        void                        destroyPipeline(Pipeline* pipeline) override;
        void                        destroyDescriptorSetLayout(DescriptorSetLayout* layout) override;
        void                        destroyDescriptorPool(DescriptorPool* pool) override;
        void                        destroyDescriptorSet(DescriptorSet* descriptorSet) override;
        void                        destroyCommandBuffer(CommandBuffer* commandBuffer) override;
        void                        destroyFence(Fence* fence) override;
        void                        destroySwapchain(Swapchain* swapchain) override;
        void                        destroyQueryPool(QueryPool* pool) override;
        Queue*                      getQueue(QueueType queueType) override;
        bool                        hasAsyncCompute() const override;
        bool                        hasTransferQueue() const override;
        bool                        hasMeshShaders() const override;
        bool                        hasBufferInt64Atomics() const override;
        uint32_t                    maxImageSize() const override;
        bool                        hasIndependentBlend() const override;
        bool                        hasSampleRateShading() const override;
        bool                        hasTimestamps(QueueType queueType) const override;
        bool                        fillBuffer(Buffer* buffer, const void* data, size_t size, size_t offset) override;
        bool                        readBuffer(Buffer* buffer, void* data, size_t size, size_t offset) override;
        void                        resetQueries(QueryPool* pool) override;
        bool                        getTimestamps(QueryPool* pool, uint32_t firstQuery, uint32_t count, uint64_t* nanoseconds) override;
        bool                        supportsTextureFormat(Format format) const override;
        uint32_t                    supportedSampleCounts() const override;
        uint32_t                    maxBindlessTextures() const override;
        bool                        fillTexture(Texture* texture, const TextureLevel* levels, uint32_t levelCount) override;
        void                        updateBindlessTexture(DescriptorSet* descriptorSet, uint32_t slot, Texture* texture, Sampler* sampler) override;
        void                        updateBindlessStorageImage(DescriptorSet* descriptorSet, uint32_t slot, Texture* texture, uint32_t mip) override;
        bool                        waitForFence(Fence* fence, uint64_t value, uint64_t timeout) override;
        uint64_t                    getFenceValue(Fence* fence) override;
        VRAMStats                   queryVRAMStats() override;
        void                        waitIdle() override;
        MTL::Device*                getMTLDevice() const;
        MTL4::CommandQueue*         getMTLQueue() const;
        MTL4::CommitOptions*        getCommitOptions() const;
        uint64_t                    getZeroConstants() const;
        uint64_t                    getDrawIndexConstants(uint32_t drawIndex) const;
        uint64_t                    getBindlessTables() const;
        // Resources join the residency set when they are made and leave it when they are destroyed; the queue commits
        // the set's changes before each submit.
        void                        makeResident(const MTL::Allocation* allocation);
        void                        commitResidency();

    private:
        void                        makeNonResident(const MTL::Allocation* allocation);

        MTL::Device*                        device                  = nullptr;
        MTL4::CommandQueue*                 queue                   = nullptr;
        MTL4::Compiler*                     compiler                = nullptr;
        MTL::CompileOptions*                compileOptions          = nullptr;
        MTL::ResidencySet*                  residencySet            = nullptr;
        MTL4::CommitOptions*                commitOptions           = nullptr;
        MTL::Buffer*                        zeroConstants           = nullptr;    // what the argument table holds before a draw names its own
        MTL::Buffer*                        drawIndices             = nullptr;    // DrawConstants for each draw index of an indirect call
        MTL::SharedEvent*                   idleEvent               = nullptr;    // waitIdle's
        MTL::Buffer*                        bindlessTables          = nullptr;    // gpuPtr.slang's BindlessTables, then the texture and the sampler IDs
        std::mutex                          samplerMutex;
        std::vector<uint32_t>               freeSamplerSlots;
        uint32_t                            samplerSlotCount        = 0;
        uint64_t                            idleValue               = 0;
        std::unique_ptr<MetalQueue>         graphicsQueue;
        std::mutex                          residencyMutex;
        bool                                residencyChanged        = false;
        double                              nanosecondsPerTick      = 1.0;
        NativeWindow                        window                  = {};         // the main window's (DeviceDesc::window); type NONE headless
        std::shared_ptr<std::atomic<bool>>  failed                  = std::make_shared<std::atomic<bool>>(false);    // a command buffer failed on the GPU; shared with the feedback handler
    };

    std::unique_ptr<Device>         createMetalDevice(const DeviceDesc& desc);
}
// clang-format on
