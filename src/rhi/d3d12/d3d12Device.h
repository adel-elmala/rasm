// clang-format off
#pragma once

#include "rhi/device.h"
#include "rhi/d3d12/d3d12Types.h"
#include "rhi/d3d12/d3d12DescriptorHeap.h"
#include "rhi/d3d12/d3d12PipelineCache.h"
#include "rhi/d3d12/d3d12Queue.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace rasm::rhi
{
    // The D3D12 device (development plan, phase 6, "D3D12 (tier A)"): Agility SDK 1.619 made through a device factory, so
    // no executable needs a D3D12SDKVersion export; shader model 6.6, enhanced barriers, resource binding tier 3 and
    // ExecuteIndirect tier 1.1 (incrementing constants), or one error. It has buffers with their views in the
    // shader-visible heap, sampled and storage textures, placed textures, uploads, readbacks, graphics, compute and mesh
    // pipelines with a pipeline library, indirect draws, dispatches and mesh dispatches, timestamps and the DXGI
    // swapchain. A direct queue, and when asked a compute queue (async compute) and a copy queue (the loads' uploads).
    // Mesh shaders and 64-bit atomics on the heap's buffers where the device has them.
    class D3D12Device final : public Device
    {
    public:
                                    D3D12Device() = default;
                                    ~D3D12Device() override;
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
        ID3D12Device10*             getD3D12Device() const;
        D3D12MA::Allocator*         getAllocator() const;
        ID3D12RootSignature*        getRootSignature() const;
        D3D12_GPU_VIRTUAL_ADDRESS   getBufferAddress(uint64_t reference) const;
        D3D12_GPU_VIRTUAL_ADDRESS   getZeroConstantsAddress() const;
        ID3D12DescriptorHeap*       getResourceHeap() const;
        ID3D12DescriptorHeap*       getSamplerHeap() const;
        D3D12_CPU_DESCRIPTOR_HANDLE getRtv(uint32_t slot) const;
        D3D12_CPU_DESCRIPTOR_HANDLE getDsv(uint32_t slot) const;
        D3D12Queue*                 getGraphicsQueue() const;
        D3D12_COMMAND_LIST_TYPE     getListType(QueueType queueType) const;
        IDXGIFactory6*              getDxgiFactory() const;
        ID3D12CommandSignature*     getDrawSignature(uint32_t stride);
        ID3D12CommandSignature*     getDispatchSignature() const;
        ID3D12CommandSignature*     getMeshSignature() const;
        bool                        hasUnrestrictedCopyPitch() const;
        void                        checkDeviceRemoved(HRESULT result);
        bool                        createRenderTargetViews(D3D12Texture& texture);
        void                        freeViews(D3D12Texture& texture);

    private:
        bool                        createFactory(const DeviceDesc& desc);
        bool                        createQueues(const DeviceDesc& desc);
        bool                        createDeviceOnAdapter(std::string& reason);
        bool                        createRootSignature(ComPtr<ID3DBlob>& blob);
        bool                        createPools();
        bool                        createZeroConstants();
        ComPtr<ID3D12CommandSignature> createDrawSignature(uint32_t stride);
        void                        createBufferViews(D3D12Buffer& buffer, uint64_t width);
        bool                        finishTexture(D3D12Texture& texture);
        static void                 onDebugMessage(D3D12_MESSAGE_CATEGORY category, D3D12_MESSAGE_SEVERITY severity, D3D12_MESSAGE_ID id, LPCSTR description, void* context);

        HMODULE                         warpLibrary             = nullptr;  // RASM_D3D12_WARP's d3d10warp.dll, loaded before the device
        ComPtr<ID3D12DeviceFactory>     deviceFactory;
        ComPtr<IDXGIFactory6>           dxgiFactory;
        ComPtr<IDXGIAdapter1>           adapter;
        ComPtr<ID3D12Device10>          device;
        ComPtr<ID3D12InfoQueue1>        infoQueue;
        DWORD                           messageCookie           = 0;
        ComPtr<D3D12MA::Allocator>      allocator;
        std::chrono::steady_clock::time_point budgetFetched = {};   // when D3D12MA last asked for its budget (queryVRAMStats)
        uint32_t                        budgetFetches           = 0;
        ComPtr<ID3D12RootSignature>     rootSignature;
        ComPtr<D3D12MA::Pool>           hostWritePool;                      // buffers the CPU writes and shaders read and write, and counters (gpuAtomics)
        ComPtr<D3D12MA::Pool>           hostReadPool;                       // buffers shaders write and the CPU reads
        ComPtr<ID3D12Resource>          zeroConstants;                      // b2 until push constants name a scene data (ZERO_CONSTANTS_BYTES)
        ComPtr<ID3D12CommandSignature>  drawSignature;                      // an indexed draw of DeviceFacts::indirectDrawStride bytes
        ComPtr<ID3D12CommandSignature>  dispatchSignature;
        ComPtr<ID3D12CommandSignature>  meshSignature;                      // DispatchMesh's group counts; null without mesh shaders
        std::vector<std::pair<uint32_t, ComPtr<ID3D12CommandSignature>>> otherDrawSignatures;   // other strides, made when first drawn
        std::mutex                      signatureMutex;
        D3D12PipelineCache              pipelineCache;
        std::unique_ptr<D3D12Queue>     graphicsQueue;
        std::unique_ptr<D3D12Queue>     computeQueue;                       // DeviceDesc::asyncCompute; null without
        std::unique_ptr<D3D12Queue>     copyQueue;                          // DeviceDesc::transferQueue, the loads' uploads; null without
        ComPtr<ID3D12Fence>             idleFence;
        uint64_t                        idleValue               = 0;
        D3D12DescriptorHeap             resourceHeap;                       // CBV_SRV_UAV, shader-visible: ResourceDescriptorHeap (d3d12Types.h)
        std::unique_ptr<std::atomic<uint64_t>[]> viewAddresses;            // per buffer view pair, its buffer's GPU address (getBufferAddress)
        D3D12DescriptorHeap             samplerHeap;                        // shader-visible: SamplerDescriptorHeap
        D3D12DescriptorHeap             rtvHeap;
        D3D12DescriptorHeap             dsvHeap;
        NativeWindow                    window                  = {};       // the main window's (DeviceDesc::window); type NONE headless
        double                          nanosecondsPerTick      = 0.0;
        uint32_t                        sampleCounts            = 1;
        bool                            heapTier2               = false;    // any textures share a heap; tier 1 keeps render targets apart
        bool                            unalignedBlockTextures  = false;    // a block-compressed texture's first mip may end in partial blocks
        bool                            unrestrictedCopyPitch   = false;    // copies between buffers and textures take any row pitch and offset
        bool                            gpuUploadHeap           = false;    // D3D12_HEAP_TYPE_GPU_UPLOAD: video memory the CPU writes (P38)
        bool                            meshShaders             = false;    // mesh shader tier 1 (SM 6.5 amplification and mesh shaders)
        bool                            int64Atomics            = false;    // 64-bit atomics on the heap's buffers (SM 6.6)
        std::atomic<bool>               gpuUploadFull           = false;    // a buffer did not fit it: said once
        bool                            validation              = false;
        bool                            removedReported         = false;
    };

    std::unique_ptr<Device>         createD3D12Device(const DeviceDesc& desc);
}
// clang-format on
