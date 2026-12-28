// clang-format off
#pragma once

#include "core/rangeAllocator.h"
#include "rhi/webgpu/webgpuTypes.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace rasm::rhi
{
    // Tier B's bindings (development plan, phase 6, "WebGPU (tier B)"; docs/guides/webgpu.html), the layout
    // shaders/lib/gpuPtr.slang declares under RASM_WGSL:
    //
    //   group 0   the push constants (binding 0, a dynamic offset into a command buffer's uniform ring), the storage pools
    //             (1-6), the atomic pool (7) and the uniform pool (8, at a dynamic offset: the buffer the push constants'
    //             first 8 bytes name, core.slang's gSceneData). A render pipeline sees the pools read-only, a compute
    //             pipeline read-write.
    //   group 1   a pass's textures: a slot per texture, each sampled one with a sampler, and their bindless indices.
    //   group 2   a material's textures (setMaterialTextures): the scene binds them per draw slot, with its indirect draws.
    //   group 3   the draw's index in its indirect call (binding 0, at a dynamic offset): 0 for every draw, as tier B's
    //             shaders find a draw by its instance index, so a call's draws can be one MultiDrawIndirect.
    //
    // Every buffer shaders reach is a range of a storage pool: a few big buffers, each at most the adapter's largest
    // storage binding, made as they are needed, so a GPU reference is the pool's slot and an offset (Buffer::gpuReference).
    // A buffer the GPU's atomics write (BufferDesc::gpuAtomics) is a range of the atomic pool instead.
    constexpr uint32_t                  POOL_COUNT                  = 6;
    constexpr uint32_t                  ATOMIC_POOL_SLOT            = POOL_COUNT;
    constexpr uint64_t                  POOL_ALIGNMENT              = 256;          // a range's start: WebGPU's storage offset alignment
    constexpr uint64_t                  FIRST_POOL_BYTES            = 128ull << 20; // pool k is at least FIRST_POOL_BYTES << k, at most the largest binding
    constexpr uint64_t                  ATOMIC_POOL_BYTES           = 16ull << 20;  // the atomic pool's first size and the step it grows by: the frame's counters, the views' draw slot counts and points
    constexpr uint64_t                  UNIFORM_POOL_BYTES          = 1ull << 20;   // copies of the UNIFORM buffers: the views' scene data
    constexpr uint64_t                  UNIFORM_BINDING_BYTES       = 4096;         // binding 8's size, past the last range too: SceneData and its rows
    constexpr uint32_t                  PASS_TEXTURES               = 12;           // 2D textures a filtering sampler reads: slot k reads with sampler k % PASS_SAMPLERS
    constexpr uint32_t                  PASS_SAMPLERS               = 6;            // the 2D slots' samplers, each shared by PASS_TEXTURES / PASS_SAMPLERS slots (D77)
    constexpr uint32_t                  PASS_RAW_TEXTURES           = 8;            // 2D textures read with one nearest sampler: depth (shadow maps), 32-bit floats that do not filter
    constexpr uint32_t                  PASS_CUBE_TEXTURES          = 3;            // a scene pass's environment: specular, irradiance and sky
    constexpr uint32_t                  PASS_RAW_CUBE_TEXTURES      = 4;            // cubes read with the nearest sampler: a point light's shadow (D78)
    constexpr uint32_t                  PASS_MS_TEXTURES            = 3;            // multisampled colors: a weighted target's sums, coverage and motion; and one multisampled depth
    constexpr uint32_t                  PASS_STORAGE_IMAGES         = 2;            // written; the one a pass reads (STORAGE_SLOT_READ) is a sampled texture, PASS_SOURCE_BINDING
    constexpr uint32_t                  PASS_CUBE_SLOT              = PASS_TEXTURES + PASS_RAW_TEXTURES;            // the cubes' first word in gPassSlots
    constexpr uint32_t                  PASS_RAW_CUBE_SLOT          = PASS_CUBE_SLOT + PASS_CUBE_TEXTURES;          // the raw cubes'
    constexpr uint32_t                  PASS_MS_SLOT                = PASS_RAW_CUBE_SLOT + PASS_RAW_CUBE_TEXTURES;  // the multisampled colors'
    constexpr uint32_t                  PASS_STORAGE_SLOT           = PASS_MS_SLOT + PASS_MS_TEXTURES;              // the storage images'
    constexpr uint32_t                  PASS_SLOT_WORDS             = 32;           // gPassSlots: a bindless index per slot, 2D, raw, cubes, raw cubes, multisampled, then storage images
    constexpr uint32_t                  MATERIAL_SLOT_WORDS         = 8;            // gMaterialSlots: a bindless index per material slot (MATERIAL_TEXTURES), the raw slot's, then padding
    constexpr uint32_t                  NO_TEXTURE_SLOT             = 0xFFFFFFFF;

    class WebGPUDevice;

    enum class LayoutKind : uint32_t
    {
        RENDER,
        COMPUTE,
    };

    struct StoragePool
    {
        WGPUBuffer                      buffer                      = nullptr;
        uint64_t                        size                        = 0;
        RangeAllocator                  ranges;
    };

    struct PassGroup
    {
        WGPUBindGroup                   bindGroup                   = nullptr;
        WGPUBuffer                      slots                       = nullptr;      // gPassSlots, or a material group's gMaterialSlots
    };

    class WebGPUBindings
    {
    public:
                                        WebGPUBindings() = default;
                                        ~WebGPUBindings();
                                        WebGPUBindings(const WebGPUBindings&) = delete;
        WebGPUBindings&                 operator=(const WebGPUBindings&) = delete;
        bool                            initialize(WebGPUDevice& owner, WGPUDevice device, WGPUQueue queue, const WGPULimits& limits, bool float32Filterable, bool layouts);
        bool                            allocate(WebGPUBuffer& buffer);
        void                            free(const WebGPUBuffer& buffer);
        WGPUBuffer                      getUniformPool() const;
        uint32_t                        findUniformOffset(uint64_t reference) const;
        WGPUPipelineLayout              getPipelineLayout(LayoutKind kind) const;
        WGPUBindGroup                   createPoolGroup(WGPUBuffer uniforms, LayoutKind kind) const;
        uint32_t                        getPoolGeneration() const;
        WGPUBindGroup                   getPassGroup(const PassTextures& passTextures);
        WGPUBindGroup                   getMaterialGroup(Texture* const* textures, uint32_t count);
        WGPUBindGroup                   getDrawGroup() const;
        void                            forgetViews(const WGPUTextureView* views, uint32_t count);
        bool                            isFilterable(Format format) const;

    private:
        bool                            createLayouts();
        bool                            createDefaults();
        bool                            createDrawGroup();
        bool                            createPool(uint32_t slot, uint64_t minimum);
        WGPUBuffer                      createAtomicBuffer(uint64_t size) const;
        bool                            growAtomicPool(uint64_t bytes);
        WGPUTextureView                 createDefaultView(Format format, uint32_t samples, bool cube, WGPUTextureUsage usage, const char* name);

        WebGPUDevice*                   owner                       = nullptr;      // for its error scopes
        WGPUDevice                      device                      = nullptr;
        WGPUQueue                       queue                       = nullptr;
        WGPULimits                      limits                      = {};
        bool                            float32Filterable           = false;
        WGPUBindGroupLayout             poolLayouts[2]              = {};       // by LayoutKind
        WGPUBindGroupLayout             passLayout                  = nullptr;
        WGPUBindGroupLayout             materialLayout              = nullptr;
        WGPUBindGroupLayout             drawLayout                  = nullptr;
        WGPUPipelineLayout              pipelineLayouts[2]          = {};
        StoragePool                     pools[POOL_COUNT];
        uint32_t                        poolCount                   = 0;
        StoragePool                     atomicPool;
        std::vector<WebGPUBuffer*>      atomicBuffers;                          // its ranges, which follow it to a larger buffer
        StoragePool                     uniformPool;
        std::vector<const WebGPUBuffer*> uniformBuffers;                        // those with a copy in the uniform pool
        uint32_t                        poolGeneration              = 0;        // grows with each new pool: a pool group made before misses it
        WGPUBuffer                      unusedPools                 = nullptr;  // a POOL_ALIGNMENT range each for the pools not made yet
        std::vector<WGPUTexture>        defaultTextures;
        WGPUTextureView                 default2D                   = nullptr;  // what an empty slot binds
        WGPUTextureView                 defaultCube                 = nullptr;
        WGPUTextureView                 defaultMs                   = nullptr;
        WGPUTextureView                 defaultStorage[PASS_STORAGE_IMAGES] = {};   // a texture each: two bindings may not write one
        WGPUTextureView                 defaultSource               = nullptr;
        WGPUSampler                     linearSampler               = nullptr;
        WGPUSampler                     nearestSampler              = nullptr;
        std::map<std::vector<uintptr_t>, PassGroup> passGroups;                 // by the slots' views, samplers and indices
        std::map<std::vector<uintptr_t>, PassGroup> materialGroups;             // the same, for group 2
        std::vector<uintptr_t>          passKey;                                // getPassGroup's and getMaterialGroup's, kept for its memory
        WGPUBuffer                      drawIndices                 = nullptr;  // group 3's index, 0
        WGPUBindGroup                   drawGroup                   = nullptr;
    };
}
// clang-format on
