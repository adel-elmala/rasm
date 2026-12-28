// clang-format off
#pragma once

#include "rhi/device.h"
#include "rhi/webgpu/webgpuBindings.h"
#include "rhi/webgpu/webgpuTypes.h"
#include "rhi/webgpu/webgpuQueue.h"

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace rasm::rhi
{
    // The WebGPU device through Dawn (development plan, phase 6, "WebGPU (tier B)"): Dawn's D3D12, Vulkan or Metal
    // backend underneath (RASM_WEBGPU_BACKEND), one queue, futures for the fences, a uniform ring for the push constants, and tier
    // B's bindings (WebGPUBindings): storage pools for the buffers shaders reach, a bind group of each pass's textures.
    // Placed textures and indirect draws with a count fail with an error that names the PR that brings them.
    class WebGPUDevice final : public Device
    {
    public:
                                    WebGPUDevice() = default;
                                    ~WebGPUDevice() override;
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
        WGPUInstance                getInstance() const;
        WGPUAdapter                 getAdapter() const;
        WGPUDevice                  getWGPUDevice() const;
        WGPUQueue                   getWGPUQueue() const;
        WebGPUBindings&             getBindings();
        uint32_t                    getUniformAlignment() const;
        bool                        hasMultiDraw() const;
        bool                        hasTimestampsInPasses() const;
        WGPUBackendType             getBackendType() const;                                         // the API under Dawn
        bool                        wait(WGPUFuture future, uint64_t timeout);
        void                        beginMapping(WGPUBuffer buffer, ReadMapping& mapping);
        void                        endMapping(WGPUBuffer buffer, ReadMapping& mapping);
        const void*                 getMapped(WGPUBuffer buffer, ReadMapping& mapping);             // null when it failed
        void                        pushErrorScope(WGPUErrorFilter filter = WGPUErrorFilter_Validation);
        bool                        popErrorScope(const char* what, const std::string& name);
        WGPUTextureView             createView(WGPUTexture texture, WGPUTextureFormat format, WGPUTextureViewDimension dimension, uint32_t layer, const std::string& name);

    private:
        bool                        createInstance(const DeviceDesc& desc);
        bool                        requestAdapter(WGPUBackendType backend, bool fallback);
        bool                        requestDevice(const std::string& cacheDir);
        bool                        createViews(WebGPUTexture& texture);
#if !defined(__EMSCRIPTEN__)
        static void                 onLog(WGPULoggingType type, WGPUStringView message, void* userdata1, void* userdata2);
#endif
        static void                 onError(const WGPUDevice* device, WGPUErrorType type, WGPUStringView message, void* userdata1, void* userdata2);
        static void                 onLost(const WGPUDevice* device, WGPUDeviceLostReason reason, WGPUStringView message, void* userdata1, void* userdata2);

        WGPUInstance                    instance                = nullptr;
        WGPUAdapter                     adapter                 = nullptr;
        WGPUDevice                      device                  = nullptr;
        WGPUQueue                       queue                   = nullptr;
        std::unique_ptr<WebGPUBindings> bindings;
        std::vector<WebGPUDescriptorSet*> descriptorSets;                   // their storage images go with their textures
        std::unique_ptr<WebGPUQueue>    graphicsQueue;
        WGPULimits                      limits                  = {};
        NativeWindow                    window                  = {};       // the main window's (DeviceDesc::window); type NONE headless
        bool                            timestamps              = false;    // timestamp-query
        bool                            float32Filterable       = false;
        bool                            multiDraw               = false;    // Dawn's MultiDrawIndirect (experimental; not with RASM_WEBGPU_CORE=1)
        bool                            timestampsInPasses      = false;    // Dawn's timestamps inside passes (experimental, D82)
        WGPUBackendType                 backendType             = WGPUBackendType_Undefined;
        bool                            lost                    = false;
        std::filesystem::path           blobFolder;                         // Dawn's blob cache (loadBlob, storeBlob); empty: none
    };

    std::unique_ptr<Device>         createWebGPUDevice(const DeviceDesc& desc);
}
// clang-format on
