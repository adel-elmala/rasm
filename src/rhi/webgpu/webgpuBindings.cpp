#include "rhi/webgpu/webgpuBindings.h"
#include "rhi/webgpu/webgpuDevice.h"
#include "rhi/webgpu/webgpuUtils.h"

#include "spdlog/spdlog.h"

#include <algorithm>
#include <cstring>

namespace rasm::rhi
{
    namespace
    {
        // Group 1's bindings (gpuPtr.slang): the 2D textures, the filtering ones' samplers and the raw ones' one nearest
        // sampler, the cubes and their samplers, the raw cubes, the multisampled color and depth textures, the storage images,
        // the slots' indices and the storage image that is read. A stage has 16 samplers: 6 + 1 + 3 here and a material's 6 in group 2.
        constexpr uint32_t PASS_SAMPLER_BINDING = PASS_TEXTURES + PASS_RAW_TEXTURES;
        constexpr uint32_t PASS_RAW_SAMPLER_BINDING = PASS_SAMPLER_BINDING + PASS_SAMPLERS;
        constexpr uint32_t PASS_CUBE_BINDING = PASS_RAW_SAMPLER_BINDING + 1;
        constexpr uint32_t PASS_CUBE_SAMPLER_BINDING = PASS_CUBE_BINDING + PASS_CUBE_TEXTURES;
        constexpr uint32_t PASS_RAW_CUBE_BINDING = PASS_CUBE_SAMPLER_BINDING + PASS_CUBE_TEXTURES;
        constexpr uint32_t PASS_MS_BINDING = PASS_RAW_CUBE_BINDING + PASS_RAW_CUBE_TEXTURES;
        constexpr uint32_t PASS_MS_DEPTH_BINDING = PASS_MS_BINDING + PASS_MS_TEXTURES;
        constexpr uint32_t PASS_STORAGE_BINDING = PASS_MS_DEPTH_BINDING + 1;
        constexpr uint32_t PASS_SLOTS_BINDING = PASS_STORAGE_BINDING + PASS_STORAGE_IMAGES;
        constexpr uint32_t PASS_SOURCE_BINDING = PASS_SLOTS_BINDING + 1;
        constexpr uint32_t PASS_BINDINGS = PASS_SOURCE_BINDING + 1;
        // Group 2's: a material's textures, their samplers, the slots' indices and the raw texture, which takes no sampler.
        constexpr uint32_t MATERIAL_SAMPLER_BINDING = MATERIAL_TEXTURES;
        constexpr uint32_t MATERIAL_SLOTS_BINDING = 2 * MATERIAL_TEXTURES;
        constexpr uint32_t MATERIAL_RAW_BINDING = MATERIAL_SLOTS_BINDING + 1;
        constexpr uint32_t MATERIAL_BINDINGS = MATERIAL_RAW_BINDING + 1;
        constexpr uint32_t UNIFORM_POOL_BINDING = POOL_COUNT + 2;
        constexpr uint32_t POOL_BINDINGS = POOL_COUNT + 3;
        constexpr WGPUShaderStage ALL_STAGES = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment | WGPUShaderStage_Compute;

        uint64_t alignUp(uint64_t value, uint64_t alignment)
        {
            return (value + alignment - 1) / alignment * alignment;
        }

        WGPUBindGroupLayoutEntry textureEntry(uint32_t binding, WGPUTextureSampleType type, WGPUTextureViewDimension dimension, bool multisampled)
        {
            return {.binding = binding, .visibility = ALL_STAGES, .texture = {.sampleType = type, .viewDimension = dimension, .multisampled = multisampled}};
        }

        WGPUBindGroupLayoutEntry samplerEntry(uint32_t binding, WGPUSamplerBindingType type)
        {
            return {.binding = binding, .visibility = ALL_STAGES, .sampler = {.type = type}};
        }
    }

    WebGPUBindings::~WebGPUBindings()
    {
        for (auto *groups : {&passGroups, &materialGroups})
        {
            for (auto &[key, group] : *groups)
            {
                wgpuBindGroupRelease(group.bindGroup);
                wgpuBufferRelease(group.slots);
            }
        }
        for (StoragePool *pool : {&pools[0], &pools[1], &pools[2], &pools[3], &pools[4], &pools[5], &atomicPool, &uniformPool})
        {
            if (pool->buffer != nullptr)
            {
                wgpuBufferDestroy(pool->buffer);
                wgpuBufferRelease(pool->buffer);
            }
        }
        for (WGPUBuffer buffer : {unusedPools, drawIndices})
        {
            if (buffer != nullptr)
                wgpuBufferRelease(buffer);
        }
        if (drawGroup != nullptr)
            wgpuBindGroupRelease(drawGroup);
        for (WGPUTextureView view : {default2D, defaultCube, defaultMs, defaultStorage[0], defaultStorage[1], defaultSource})
        {
            if (view != nullptr)
                wgpuTextureViewRelease(view);
        }
        for (WGPUTexture texture : defaultTextures)
            wgpuTextureRelease(texture);
        for (WGPUSampler sampler : {linearSampler, nearestSampler})
        {
            if (sampler != nullptr)
                wgpuSamplerRelease(sampler);
        }
        for (WGPUPipelineLayout layout : pipelineLayouts)
        {
            if (layout != nullptr)
                wgpuPipelineLayoutRelease(layout);
        }
        for (WGPUBindGroupLayout layout : {poolLayouts[0], poolLayouts[1], passLayout, materialLayout, drawLayout})
        {
            if (layout != nullptr)
                wgpuBindGroupLayoutRelease(layout);
        }
    }

    // Without layouts (Dawn's Null backend, which rasm-cook's WGSL check uses for Tint alone) the pools are made and no
    // pipeline can be.
    bool WebGPUBindings::initialize(WebGPUDevice &newOwner, WGPUDevice newDevice, WGPUQueue newQueue, const WGPULimits &newLimits, bool newFloat32Filterable, bool layouts)
    {
        owner = &newOwner;
        device = newDevice;
        queue = newQueue;
        limits = newLimits;
        float32Filterable = newFloat32Filterable;
        // Every stage sees groups 1 and 2: more sampled textures than WebGPU's default 16 (D79).
        const uint32_t sampledTextures = PASS_TEXTURES + PASS_RAW_TEXTURES + PASS_CUBE_TEXTURES + PASS_RAW_CUBE_TEXTURES + PASS_MS_TEXTURES + 2 + MATERIAL_GROUP_TEXTURES; // 2: the multisampled depth and the storage source
        const uint32_t samplers = PASS_SAMPLERS + 1 + PASS_CUBE_TEXTURES + MATERIAL_TEXTURES;
        if (layouts && (limits.maxSampledTexturesPerShaderStage < sampledTextures || limits.maxSamplersPerShaderStage < samplers))
        {
            spdlog::error("WebGPU: RASM needs {} sampled textures and {} samplers per shader stage; this device gives {} and {}.", sampledTextures, samplers,
                          limits.maxSampledTexturesPerShaderStage, limits.maxSamplersPerShaderStage);
            return false;
        }
        if ((layouts && !createLayouts()) || !createDefaults())
            return false;
        atomicPool.buffer = createAtomicBuffer(ATOMIC_POOL_BYTES);
        atomicPool.size = ATOMIC_POOL_BYTES;
        atomicPool.ranges.reset(ATOMIC_POOL_BYTES);
        // Binding 8 reads UNIFORM_BINDING_BYTES from any range's start, so the pool has that much past its last range.
        const WGPUBufferDescriptor uniformDesc = {.label = toStringView("Uniform Pool"), .usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst, .size = UNIFORM_POOL_BYTES + UNIFORM_BINDING_BYTES};
        uniformPool.buffer = wgpuDeviceCreateBuffer(device, &uniformDesc);
        uniformPool.size = UNIFORM_POOL_BYTES + UNIFORM_BINDING_BYTES;
        uniformPool.ranges.reset(UNIFORM_POOL_BYTES);
        return atomicPool.buffer != nullptr && uniformPool.buffer != nullptr && (!layouts || createDrawGroup());
    }

    // Group 0 of each kind, groups 1, 2 and 3, and the pipeline layouts of the four.
    bool WebGPUBindings::createLayouts()
    {
        for (uint32_t kind = 0; kind < 2; ++kind)
        {
            const bool render = kind == static_cast<uint32_t>(LayoutKind::RENDER);
            WGPUBindGroupLayoutEntry entries[POOL_BINDINGS] = {};
            entries[0] = {.binding = 0, .visibility = ALL_STAGES, .buffer = {.type = WGPUBufferBindingType_Uniform, .hasDynamicOffset = true, .minBindingSize = PUSH_CONSTANTS_BYTES}};
            for (uint32_t pool = 0; pool < POOL_COUNT; ++pool)
                entries[1 + pool] = {.binding = 1 + pool,
                                     .visibility = render ? WGPUShaderStage_Vertex | WGPUShaderStage_Fragment : WGPUShaderStage_Compute,
                                     .buffer = {.type = render ? WGPUBufferBindingType_ReadOnlyStorage : WGPUBufferBindingType_Storage}};
            // A vertex shader may have no read-write buffer: render pipelines reach the atomic pool from fragment shaders.
            entries[POOL_COUNT + 1] = {.binding = POOL_COUNT + 1,
                                       .visibility = render ? WGPUShaderStage_Fragment : WGPUShaderStage_Compute,
                                       .buffer = {.type = WGPUBufferBindingType_Storage}};
            entries[UNIFORM_POOL_BINDING] = {.binding = UNIFORM_POOL_BINDING, .visibility = ALL_STAGES, .buffer = {.type = WGPUBufferBindingType_Uniform, .hasDynamicOffset = true}};
            const WGPUBindGroupLayoutDescriptor desc = {.label = toStringView(render ? "Pools (render)" : "Pools (compute)"), .entryCount = POOL_BINDINGS, .entries = entries};
            poolLayouts[kind] = wgpuDeviceCreateBindGroupLayout(device, &desc);
        }

        WGPUBindGroupLayoutEntry entries[PASS_BINDINGS] = {};
        for (uint32_t i = 0; i < PASS_TEXTURES + PASS_RAW_TEXTURES; ++i)
            entries[i] = textureEntry(i, i >= PASS_TEXTURES ? WGPUTextureSampleType_UnfilterableFloat : WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D, false);
        for (uint32_t i = 0; i < PASS_SAMPLERS; ++i)
            entries[PASS_SAMPLER_BINDING + i] = samplerEntry(PASS_SAMPLER_BINDING + i, WGPUSamplerBindingType_Filtering);
        entries[PASS_RAW_SAMPLER_BINDING] = samplerEntry(PASS_RAW_SAMPLER_BINDING, WGPUSamplerBindingType_NonFiltering);
        for (uint32_t i = 0; i < PASS_CUBE_TEXTURES; ++i)
        {
            entries[PASS_CUBE_BINDING + i] = textureEntry(PASS_CUBE_BINDING + i, WGPUTextureSampleType_Float, WGPUTextureViewDimension_Cube, false);
            entries[PASS_CUBE_SAMPLER_BINDING + i] = samplerEntry(PASS_CUBE_SAMPLER_BINDING + i, WGPUSamplerBindingType_Filtering);
        }
        for (uint32_t i = 0; i < PASS_RAW_CUBE_TEXTURES; ++i)
            entries[PASS_RAW_CUBE_BINDING + i] = textureEntry(PASS_RAW_CUBE_BINDING + i, WGPUTextureSampleType_UnfilterableFloat, WGPUTextureViewDimension_Cube, false);
        for (uint32_t i = 0; i < PASS_MS_TEXTURES; ++i)
            entries[PASS_MS_BINDING + i] = textureEntry(PASS_MS_BINDING + i, WGPUTextureSampleType_UnfilterableFloat, WGPUTextureViewDimension_2D, true);
        entries[PASS_MS_DEPTH_BINDING] = textureEntry(PASS_MS_DEPTH_BINDING, WGPUTextureSampleType_UnfilterableFloat, WGPUTextureViewDimension_2D, true);
        // Core WebGPU only writes rgba16float storage images: the one a pass reads is bound as a sampled texture (D76).
        for (uint32_t i = 0; i < PASS_STORAGE_IMAGES; ++i)
            entries[PASS_STORAGE_BINDING + i] = {.binding = PASS_STORAGE_BINDING + i,
                                                 .visibility = WGPUShaderStage_Fragment | WGPUShaderStage_Compute,
                                                 .storageTexture = {.access = WGPUStorageTextureAccess_WriteOnly,
                                                                    .format = WGPUTextureFormat_RGBA16Float,
                                                                    .viewDimension = WGPUTextureViewDimension_2DArray}};
        entries[PASS_SLOTS_BINDING] = {.binding = PASS_SLOTS_BINDING, .visibility = ALL_STAGES, .buffer = {.type = WGPUBufferBindingType_Uniform, .hasDynamicOffset = true, .minBindingSize = PASS_SLOT_WORDS * 4}};
        entries[PASS_SOURCE_BINDING] = textureEntry(PASS_SOURCE_BINDING, WGPUTextureSampleType_UnfilterableFloat, WGPUTextureViewDimension_2DArray, false);
        const WGPUBindGroupLayoutDescriptor passDesc = {.label = toStringView("Pass Textures"), .entryCount = PASS_BINDINGS, .entries = entries};
        passLayout = wgpuDeviceCreateBindGroupLayout(device, &passDesc);

        WGPUBindGroupLayoutEntry materialEntries[MATERIAL_BINDINGS] = {};
        for (uint32_t i = 0; i < MATERIAL_TEXTURES; ++i)
        {
            materialEntries[i] = textureEntry(i, WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D, false);
            materialEntries[MATERIAL_SAMPLER_BINDING + i] = samplerEntry(MATERIAL_SAMPLER_BINDING + i, WGPUSamplerBindingType_Filtering);
        }
        materialEntries[MATERIAL_SLOTS_BINDING] = {.binding = MATERIAL_SLOTS_BINDING,
                                                   .visibility = ALL_STAGES,
                                                   .buffer = {.type = WGPUBufferBindingType_Uniform, .hasDynamicOffset = true, .minBindingSize = MATERIAL_SLOT_WORDS * 4}};
        materialEntries[MATERIAL_RAW_BINDING] = textureEntry(MATERIAL_RAW_BINDING, WGPUTextureSampleType_UnfilterableFloat, WGPUTextureViewDimension_2D, false);
        const WGPUBindGroupLayoutDescriptor materialDesc = {.label = toStringView("Material Textures"), .entryCount = MATERIAL_BINDINGS, .entries = materialEntries};
        materialLayout = wgpuDeviceCreateBindGroupLayout(device, &materialDesc);

        const WGPUBindGroupLayoutEntry drawEntry = {.binding = 0, .visibility = ALL_STAGES, .buffer = {.type = WGPUBufferBindingType_Uniform, .hasDynamicOffset = true, .minBindingSize = 16}};
        const WGPUBindGroupLayoutDescriptor drawDesc = {.label = toStringView("Draw Index"), .entryCount = 1, .entries = &drawEntry};
        drawLayout = wgpuDeviceCreateBindGroupLayout(device, &drawDesc);

        for (uint32_t kind = 0; kind < 2; ++kind)
        {
            const WGPUBindGroupLayout groups[4] = {poolLayouts[kind], passLayout, materialLayout, drawLayout};
            const WGPUPipelineLayoutDescriptor desc = {.label = toStringView(kind == 0 ? "RASM Render Layout" : "RASM Compute Layout"), .bindGroupLayoutCount = 4, .bindGroupLayouts = groups};
            pipelineLayouts[kind] = wgpuDeviceCreatePipelineLayout(device, &desc);
        }
        return poolLayouts[0] != nullptr && poolLayouts[1] != nullptr && passLayout != nullptr && materialLayout != nullptr && drawLayout != nullptr &&
               pipelineLayouts[0] != nullptr && pipelineLayouts[1] != nullptr;
    }

    WGPUTextureView WebGPUBindings::createDefaultView(Format format, uint32_t samples, bool cube, WGPUTextureUsage usage, const char *name)
    {
        const WGPUTextureDescriptor textureDesc = {.label = toStringView(name),
                                                   .usage = usage,
                                                   .dimension = WGPUTextureDimension_2D,
                                                   .size = {.width = 1, .height = 1, .depthOrArrayLayers = cube ? CUBE_FACES : 1u},
                                                   .format = toWGPUFormat(format),
                                                   .mipLevelCount = 1,
                                                   .sampleCount = samples};
        WGPUTexture texture = wgpuDeviceCreateTexture(device, &textureDesc);
        if (texture == nullptr)
            return nullptr;
        defaultTextures.push_back(texture);
        const bool storage = (usage & WGPUTextureUsage_StorageBinding) != 0;
        const WGPUTextureViewDescriptor viewDesc = {.label = toStringView(name),
                                                    .dimension = cube ? WGPUTextureViewDimension_Cube : storage ? WGPUTextureViewDimension_2DArray
                                                                                                                : WGPUTextureViewDimension_2D,
                                                    .mipLevelCount = 1,
                                                    .arrayLayerCount = cube ? CUBE_FACES : 1u};
        return wgpuTextureCreateView(texture, &viewDesc);
    }

    // What a slot without a texture binds (WebGPU binds every entry of a group), the two samplers the slots fall back to,
    // and a range of POOL_ALIGNMENT bytes for each pool not made yet: ranges of one buffer that do not overlap may be
    // bound writable at once.
    bool WebGPUBindings::createDefaults()
    {
        default2D = createDefaultView(Format::R8G8B8A8_UNORM, 1, false, WGPUTextureUsage_TextureBinding, "Empty 2D Slot");
        defaultCube = createDefaultView(Format::R8G8B8A8_UNORM, 1, true, WGPUTextureUsage_TextureBinding, "Empty Cube Slot");
        defaultMs = createDefaultView(Format::R8G8B8A8_UNORM, 4, false, WGPUTextureUsage_TextureBinding | WGPUTextureUsage_RenderAttachment, "Empty Multisampled Slot");
        defaultStorage[0] = createDefaultView(Format::R16G16B16A16_SFLOAT, 1, false, WGPUTextureUsage_StorageBinding, "Empty Storage Slot 0");
        defaultStorage[1] = createDefaultView(Format::R16G16B16A16_SFLOAT, 1, false, WGPUTextureUsage_StorageBinding, "Empty Storage Slot 1");
        defaultSource = createDefaultView(Format::R16G16B16A16_SFLOAT, 1, false, WGPUTextureUsage_StorageBinding | WGPUTextureUsage_TextureBinding, "Empty Storage Source");
        const WGPUSamplerDescriptor linearDesc = {.label = toStringView("Pass Linear Sampler"),
                                                  .addressModeU = WGPUAddressMode_Repeat,
                                                  .addressModeV = WGPUAddressMode_Repeat,
                                                  .addressModeW = WGPUAddressMode_Repeat,
                                                  .magFilter = WGPUFilterMode_Linear,
                                                  .minFilter = WGPUFilterMode_Linear,
                                                  .mipmapFilter = WGPUMipmapFilterMode_Linear,
                                                  .lodMaxClamp = 1000.0f,
                                                  .maxAnisotropy = 1};
        const WGPUSamplerDescriptor nearestDesc = {.label = toStringView("Pass Nearest Sampler"),
                                                   .addressModeU = WGPUAddressMode_ClampToEdge,
                                                   .addressModeV = WGPUAddressMode_ClampToEdge,
                                                   .addressModeW = WGPUAddressMode_ClampToEdge,
                                                   .magFilter = WGPUFilterMode_Nearest,
                                                   .minFilter = WGPUFilterMode_Nearest,
                                                   .mipmapFilter = WGPUMipmapFilterMode_Nearest,
                                                   .lodMaxClamp = 1000.0f,
                                                   .maxAnisotropy = 1};
        linearSampler = wgpuDeviceCreateSampler(device, &linearDesc);
        nearestSampler = wgpuDeviceCreateSampler(device, &nearestDesc);
        const WGPUBufferDescriptor unusedDesc = {.label = toStringView("Unused Pools"), .usage = WGPUBufferUsage_Storage, .size = POOL_COUNT * POOL_ALIGNMENT};
        unusedPools = wgpuDeviceCreateBuffer(device, &unusedDesc);
        return default2D != nullptr && defaultCube != nullptr && defaultMs != nullptr && defaultStorage[0] != nullptr && defaultStorage[1] != nullptr && defaultSource != nullptr && linearSampler != nullptr &&
               nearestSampler != nullptr && unusedPools != nullptr;
    }

    // Group 3's one draw index, 0: the uniform binding's 16 bytes, which WebGPU makes zero.
    bool WebGPUBindings::createDrawGroup()
    {
        const WGPUBufferDescriptor bufferDesc = {.label = toStringView("Draw Index"), .usage = WGPUBufferUsage_Uniform, .size = 16};
        drawIndices = wgpuDeviceCreateBuffer(device, &bufferDesc);
        if (drawIndices == nullptr)
            return false;
        const WGPUBindGroupEntry entry = {.binding = 0, .buffer = drawIndices, .offset = 0, .size = 16};
        const WGPUBindGroupDescriptor groupDesc = {.label = toStringView("Draw Index"), .layout = drawLayout, .entryCount = 1, .entries = &entry};
        drawGroup = wgpuDeviceCreateBindGroup(device, &groupDesc);
        return drawGroup != nullptr;
    }

    // Pool k holds at least FIRST_POOL_BYTES << k, so a few pools hold a big scene and a small one takes little memory,
    // and at most the adapter's largest storage binding (128 MiB on lavapipe, 2 GiB on D3D12).
    bool WebGPUBindings::createPool(uint32_t slot, uint64_t minimum)
    {
        const uint64_t largest = std::min(limits.maxStorageBufferBindingSize, limits.maxBufferSize) / POOL_ALIGNMENT * POOL_ALIGNMENT;
        const uint64_t size = std::min(std::max(minimum, FIRST_POOL_BYTES << slot), largest);
        const std::string name = "Storage Pool " + std::to_string(slot);
        const WGPUBufferDescriptor desc = {.label = toStringView(name),
                                           .usage = WGPUBufferUsage_Storage | WGPUBufferUsage_Index | WGPUBufferUsage_Indirect | WGPUBufferUsage_CopySrc | WGPUBufferUsage_CopyDst,
                                           .size = size};
        StoragePool &pool = pools[slot];
        pool.buffer = wgpuDeviceCreateBuffer(device, &desc);
        if (pool.buffer == nullptr)
            return false;
        pool.size = size;
        pool.ranges.reset(size);
        // Pool 0 never hands out its first bytes, so a reference of 0 is null.
        if (slot == 0)
        {
            uint64_t reserved = 0;
            pool.ranges.allocate(POOL_ALIGNMENT, reserved);
        }
        ++poolCount;
        ++poolGeneration;
        spdlog::info("WebGPU: storage pool {} of {} MiB.", slot, size >> 20);
        return true;
    }

    WGPUBuffer WebGPUBindings::createAtomicBuffer(uint64_t size) const
    {
        const WGPUBufferDescriptor desc = {.label = toStringView("Atomic Pool"), .usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc | WGPUBufferUsage_CopyDst, .size = size};
        return wgpuDeviceCreateBuffer(device, &desc);
    }

    // Room for bytes more in the atomic pool, or as many as the adapter allows: a larger buffer with the old one's words,
    // copied on the queue now, before what is recorded but not submitted yet. So what the frame's earlier commands wrote
    // in the old buffer is lost to its later ones: a frame that grows the pool may report too few draws.
    bool WebGPUBindings::growAtomicPool(uint64_t bytes)
    {
        const uint64_t largest = std::min(limits.maxStorageBufferBindingSize, limits.maxBufferSize) / POOL_ALIGNMENT * POOL_ALIGNMENT;
        const uint64_t size = std::min(alignUp(atomicPool.size + bytes, ATOMIC_POOL_BYTES), largest);
        if (size <= atomicPool.size)
            return false;
        // Without the memory WebGPU gives a buffer that no command may use, and an error.
        owner->pushErrorScope(WGPUErrorFilter_OutOfMemory);
        WGPUBuffer grown = createAtomicBuffer(size);
        if (!owner->popErrorScope("buffer", "Atomic Pool") || grown == nullptr)
        {
            if (grown != nullptr)
                wgpuBufferRelease(grown);
            return false;
        }
        WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(device, nullptr);
        wgpuCommandEncoderCopyBufferToBuffer(encoder, atomicPool.buffer, 0, grown, 0, atomicPool.size);
        WGPUCommandBuffer copy = wgpuCommandEncoderFinish(encoder, nullptr);
        wgpuQueueSubmit(queue, 1, &copy);
        wgpuCommandBufferRelease(copy);
        wgpuCommandEncoderRelease(encoder);
        // The commands recorded with the old buffer keep it alive.
        wgpuBufferRelease(atomicPool.buffer);
        atomicPool.buffer = grown;
        atomicPool.size = size;
        atomicPool.ranges.grow(size);
        for (WebGPUBuffer *buffer : atomicBuffers)
            buffer->buffer = grown;
        ++poolGeneration;
        spdlog::info("WebGPU: the atomic pool grows to {} MiB.", size >> 20);
        return true;
    }

    // A range of the first pool with room, or of a new pool; the atomic pool for a buffer of GPU atomics. A UNIFORM buffer
    // also gets a copy in the uniform pool, which binding 8 reads where the push constants name the buffer.
    bool WebGPUBindings::allocate(WebGPUBuffer &buffer)
    {
        const BufferDesc &desc = buffer.desc;
        buffer.rangeSize = alignUp(std::max<uint64_t>(desc.size, 4), POOL_ALIGNMENT);
        if (desc.gpuAtomics)
        {
            if (!atomicPool.ranges.allocate(buffer.rangeSize, buffer.offset) && (!growAtomicPool(buffer.rangeSize) || !atomicPool.ranges.allocate(buffer.rangeSize, buffer.offset)))
            {
                spdlog::error("WebGPU: the atomic pool's {} KiB are full: '{}' ({} bytes) does not fit.", atomicPool.size >> 10, desc.name, desc.size);
                return false;
            }
            buffer.pool = ATOMIC_POOL_SLOT;
            buffer.buffer = atomicPool.buffer;
            atomicBuffers.push_back(&buffer);
            return true;
        }
        const uint64_t largest = std::min(limits.maxStorageBufferBindingSize, limits.maxBufferSize);
        if (buffer.rangeSize > largest)
        {
            spdlog::error("WebGPU: '{}' ({} bytes) is larger than the adapter's largest storage binding ({} bytes).", desc.name, desc.size, largest);
            return false;
        }
        for (uint32_t slot = 0; slot < POOL_COUNT; ++slot)
        {
            if (slot == poolCount && !createPool(slot, buffer.rangeSize))
                break;
            if (pools[slot].ranges.allocate(buffer.rangeSize, buffer.offset))
            {
                buffer.pool = slot;
                buffer.buffer = pools[slot].buffer;
                if (desc.usage != BufferUsage::UNIFORM)
                    return true;
                // A buffer with no room there keeps only its pool range: shaders read it as storage (binding 8 is the
                // views' scene data, a few KiB each).
                if (uniformPool.ranges.allocate(buffer.rangeSize, buffer.uniformOffset))
                    uniformBuffers.push_back(&buffer);
                else
                {
                    spdlog::warn("WebGPU: the uniform pool's {} KiB are full: '{}' ({} bytes) has no copy there.", UNIFORM_POOL_BYTES >> 10, desc.name, desc.size);
                    buffer.uniformOffset = NO_UNIFORM;
                }
                return true;
            }
        }
        spdlog::error("WebGPU: the {} storage pools are full: '{}' ({} bytes) does not fit.", POOL_COUNT, desc.name, desc.size);
        return false;
    }

    void WebGPUBindings::free(const WebGPUBuffer &buffer)
    {
        if (buffer.uniformOffset != NO_UNIFORM)
        {
            uniformPool.ranges.free(buffer.uniformOffset, buffer.rangeSize);
            std::erase(uniformBuffers, &buffer);
        }
        if (buffer.pool == ATOMIC_POOL_SLOT)
            std::erase(atomicBuffers, &buffer);
        StoragePool &pool = buffer.pool == ATOMIC_POOL_SLOT ? atomicPool : pools[buffer.pool];
        pool.ranges.free(buffer.offset, buffer.rangeSize);
    }

    WGPUBuffer WebGPUBindings::getUniformPool() const
    {
        return uniformPool.buffer;
    }

    // Binding 8's offset for a GPU reference: into the copy of the UNIFORM buffer that holds it, or 0 (the push constants
    // of shaders that read no gSceneData). A few buffers have copies: the views' scene data, one per frame slot.
    uint32_t WebGPUBindings::findUniformOffset(uint64_t reference) const
    {
        const auto slot = static_cast<uint32_t>(reference >> 32);
        const auto offset = static_cast<uint32_t>(reference);
        for (const WebGPUBuffer *buffer : uniformBuffers)
        {
            const uint64_t uniform = buffer->uniformOffset + (offset - buffer->offset);
            if (buffer->pool == slot && offset >= buffer->offset && offset - buffer->offset < buffer->desc.size && uniform % POOL_ALIGNMENT == 0)
                return static_cast<uint32_t>(uniform);
        }
        return 0;
    }

    WGPUPipelineLayout WebGPUBindings::getPipelineLayout(LayoutKind kind) const
    {
        return pipelineLayouts[static_cast<uint32_t>(kind)];
    }

    // Group 0 for a block of the uniform ring: its push constants, every pool made so far and the atomic pool.
    WGPUBindGroup WebGPUBindings::createPoolGroup(WGPUBuffer uniforms, LayoutKind kind) const
    {
        WGPUBindGroupEntry entries[POOL_BINDINGS] = {};
        entries[0] = {.binding = 0, .buffer = uniforms, .offset = 0, .size = PUSH_CONSTANTS_BYTES};
        for (uint32_t slot = 0; slot < POOL_COUNT; ++slot)
        {
            if (slot < poolCount)
                entries[1 + slot] = {.binding = 1 + slot, .buffer = pools[slot].buffer, .offset = 0, .size = pools[slot].size};
            else
                entries[1 + slot] = {.binding = 1 + slot, .buffer = unusedPools, .offset = slot * POOL_ALIGNMENT, .size = POOL_ALIGNMENT};
        }
        entries[POOL_COUNT + 1] = {.binding = POOL_COUNT + 1, .buffer = atomicPool.buffer, .offset = 0, .size = atomicPool.size};
        entries[UNIFORM_POOL_BINDING] = {.binding = UNIFORM_POOL_BINDING, .buffer = uniformPool.buffer, .offset = 0, .size = UNIFORM_BINDING_BYTES};
        const WGPUBindGroupDescriptor desc = {.label = toStringView("Pools"), .layout = poolLayouts[static_cast<uint32_t>(kind)], .entryCount = POOL_BINDINGS, .entries = entries};
        return wgpuDeviceCreateBindGroup(device, &desc);
    }

    uint32_t WebGPUBindings::getPoolGeneration() const
    {
        return poolGeneration;
    }

    // A depth texture, one of 32-bit floats without float32-filterable, or of 16-bit UNORM (Dawn's r16unorm filters only
    // with an extension), takes a raw slot, which a nearest sampler reads.
    bool WebGPUBindings::isFilterable(Format format) const
    {
        if (isDepthFormat(format) || format == Format::R16_UNORM)
            return false;
        if (format == Format::R32_SFLOAT || format == Format::R32G32_SFLOAT || format == Format::R32G32B32A32_SFLOAT)
            return float32Filterable;
        return true;
    }

    // The group of the pass's textures, made once for each set of views, samplers and indices. Each texture takes the
    // next slot of its kind; one past the slots of its kind is left out with an error, and samples as 0. The storage
    // images are the set's views of the named slots.
    WGPUBindGroup WebGPUBindings::getPassGroup(const PassTextures &passTextures)
    {
        Texture *const *textures = passTextures.textures;
        const uint32_t count = passTextures.textureCount;
        WGPUTextureView views[PASS_BINDINGS] = {};
        WGPUSampler samplers[PASS_BINDINGS] = {};
        uint32_t indices[PASS_SLOT_WORDS];
        std::fill(std::begin(indices), std::end(indices), NO_TEXTURE_SLOT);
        const WebGPUTexture *leftOut = nullptr;
        uint32_t nextRaw = 0;
        uint32_t nextCube = 0;
        uint32_t nextRawCube = 0;
        uint32_t nextMs = 0;
        for (uint32_t i = 0; i < count; ++i)
        {
            const auto *texture = static_cast<const WebGPUTexture *>(textures[i]);
            if (texture == nullptr || texture->bindlessIndex == UINT32_MAX || texture->sampledView == nullptr)
                continue;
            const TextureDesc &desc = texture->desc;
            const bool filterable = isFilterable(desc.format);
            WGPUSampler sampler = texture->bindlessSampler != nullptr ? texture->bindlessSampler : linearSampler;
            uint32_t binding = PASS_BINDINGS;
            uint32_t slot = PASS_SLOT_WORDS;
            if (desc.samples > 1)
            {
                // One multisampled depth, which a pass reads without a slot, and PASS_MS_TEXTURES colors.
                if (isDepthFormat(desc.format))
                    binding = PASS_MS_DEPTH_BINDING;
                else if (nextMs < PASS_MS_TEXTURES)
                {
                    slot = PASS_MS_SLOT + nextMs;
                    binding = PASS_MS_BINDING + nextMs++;
                }
            }
            else if (desc.cube && filterable && nextCube < PASS_CUBE_TEXTURES)
            {
                slot = PASS_CUBE_SLOT + nextCube;
                binding = PASS_CUBE_BINDING + nextCube++;
                samplers[PASS_CUBE_SAMPLER_BINDING + (binding - PASS_CUBE_BINDING)] = sampler;
            }
            else if (desc.cube && !filterable && nextRawCube < PASS_RAW_CUBE_TEXTURES)
            {
                slot = PASS_RAW_CUBE_SLOT + nextRawCube;
                binding = PASS_RAW_CUBE_BINDING + nextRawCube++;
            }
            else if (!desc.cube && !filterable && nextRaw < PASS_RAW_TEXTURES)
            {
                slot = PASS_TEXTURES + nextRaw++;
                binding = slot;
            }
            else if (!desc.cube && filterable)
            {
                // A 2D slot k reads with sampler k % PASS_SAMPLERS: the first free slot whose sampler is unset or this one's.
                for (uint32_t k = 0; k < PASS_TEXTURES && binding == PASS_BINDINGS; ++k)
                {
                    WGPUSampler &shared = samplers[PASS_SAMPLER_BINDING + k % PASS_SAMPLERS];
                    if (views[k] == nullptr && (shared == nullptr || shared == sampler))
                    {
                        shared = sampler;
                        slot = k;
                        binding = k;
                    }
                }
            }
            if (binding == PASS_BINDINGS)
            {
                leftOut = leftOut != nullptr ? leftOut : texture;
                continue;
            }
            views[binding] = texture->sampledView;
            if (slot < PASS_SLOT_WORDS)
                indices[slot] = texture->bindlessIndex;
        }

        const auto *storageSet = static_cast<const WebGPUDescriptorSet *>(passTextures.storageSet);
        uint32_t written = 0;
        for (uint32_t i = 0; i < passTextures.storageCount && storageSet != nullptr; ++i)
        {
            const bool source = (passTextures.storageSlots[i] & STORAGE_SLOT_READ) != 0;
            const uint32_t slot = passTextures.storageSlots[i] & ~STORAGE_SLOT_READ;
            const bool room = source ? views[PASS_SOURCE_BINDING] == nullptr : written < PASS_STORAGE_IMAGES;
            if (!room || slot >= storageSet->storageImages.size() || storageSet->storageImages[slot].view == nullptr)
            {
                spdlog::error("WebGPU: a pass names storage image {} of {} (the set has {}, a pass writes {} and reads 1).", slot, passTextures.storageCount, storageSet->storageImages.size(),
                              PASS_STORAGE_IMAGES);
                continue;
            }
            if (source)
            {
                views[PASS_SOURCE_BINDING] = storageSet->storageImages[slot].view;
                continue;
            }
            views[PASS_STORAGE_BINDING + written] = storageSet->storageImages[slot].view;
            indices[PASS_STORAGE_SLOT + written++] = slot;
        }

        std::vector<uintptr_t> &key = passKey;
        key.clear();
        for (uint32_t binding = 0; binding < PASS_BINDINGS; ++binding)
        {
            key.push_back(reinterpret_cast<uintptr_t>(views[binding]));
            key.push_back(reinterpret_cast<uintptr_t>(samplers[binding]));
        }
        key.insert(key.end(), std::begin(indices), std::end(indices));
        auto found = passGroups.find(key);
        if (found != passGroups.end())
            return found->second.bindGroup;

        // Once per set of textures: the group is found in the map after.
        if (leftOut != nullptr)
            spdlog::error("WebGPU: a pass samples more textures of the kind of '{}' than tier B binds ({} 2D with at most {} samplers, {} raw, {} cubes, {} raw cubes, {} multisampled): it samples "
                          "as 0.",
                          leftOut->desc.name, PASS_TEXTURES, PASS_SAMPLERS, PASS_RAW_TEXTURES, PASS_CUBE_TEXTURES, PASS_RAW_CUBE_TEXTURES, PASS_MS_TEXTURES);
        PassGroup group;
        const WGPUBufferDescriptor slotsDesc = {.label = toStringView("Pass Texture Slots"), .usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst, .size = sizeof(indices)};
        group.slots = wgpuDeviceCreateBuffer(device, &slotsDesc);
        wgpuQueueWriteBuffer(queue, group.slots, 0, indices, sizeof(indices));
        WGPUBindGroupEntry entries[PASS_BINDINGS] = {};
        for (uint32_t i = 0; i < PASS_TEXTURES + PASS_RAW_TEXTURES; ++i)
            entries[i] = {.binding = i, .textureView = views[i] != nullptr ? views[i] : default2D};
        for (uint32_t i = 0; i < PASS_SAMPLERS; ++i)
            entries[PASS_SAMPLER_BINDING + i] = {.binding = PASS_SAMPLER_BINDING + i, .sampler = samplers[PASS_SAMPLER_BINDING + i] != nullptr ? samplers[PASS_SAMPLER_BINDING + i] : linearSampler};
        entries[PASS_RAW_SAMPLER_BINDING] = {.binding = PASS_RAW_SAMPLER_BINDING, .sampler = nearestSampler};
        for (uint32_t i = 0; i < PASS_CUBE_TEXTURES; ++i)
        {
            entries[PASS_CUBE_BINDING + i] = {.binding = PASS_CUBE_BINDING + i, .textureView = views[PASS_CUBE_BINDING + i] != nullptr ? views[PASS_CUBE_BINDING + i] : defaultCube};
            entries[PASS_CUBE_SAMPLER_BINDING + i] = {.binding = PASS_CUBE_SAMPLER_BINDING + i,
                                                      .sampler = samplers[PASS_CUBE_SAMPLER_BINDING + i] != nullptr ? samplers[PASS_CUBE_SAMPLER_BINDING + i] : linearSampler};
        }
        for (uint32_t i = 0; i < PASS_RAW_CUBE_TEXTURES; ++i)
            entries[PASS_RAW_CUBE_BINDING + i] = {.binding = PASS_RAW_CUBE_BINDING + i, .textureView = views[PASS_RAW_CUBE_BINDING + i] != nullptr ? views[PASS_RAW_CUBE_BINDING + i] : defaultCube};
        for (uint32_t i = 0; i < PASS_MS_TEXTURES; ++i)
            entries[PASS_MS_BINDING + i] = {.binding = PASS_MS_BINDING + i, .textureView = views[PASS_MS_BINDING + i] != nullptr ? views[PASS_MS_BINDING + i] : defaultMs};
        entries[PASS_MS_DEPTH_BINDING] = {.binding = PASS_MS_DEPTH_BINDING, .textureView = views[PASS_MS_DEPTH_BINDING] != nullptr ? views[PASS_MS_DEPTH_BINDING] : defaultMs};
        for (uint32_t i = 0; i < PASS_STORAGE_IMAGES; ++i)
            entries[PASS_STORAGE_BINDING + i] = {.binding = PASS_STORAGE_BINDING + i, .textureView = views[PASS_STORAGE_BINDING + i] != nullptr ? views[PASS_STORAGE_BINDING + i] : defaultStorage[i]};
        entries[PASS_SOURCE_BINDING] = {.binding = PASS_SOURCE_BINDING, .textureView = views[PASS_SOURCE_BINDING] != nullptr ? views[PASS_SOURCE_BINDING] : defaultSource};
        entries[PASS_SLOTS_BINDING] = {.binding = PASS_SLOTS_BINDING, .buffer = group.slots, .offset = 0, .size = sizeof(indices)};
        const WGPUBindGroupDescriptor desc = {.label = toStringView("Pass Textures"), .layout = passLayout, .entryCount = PASS_BINDINGS, .entries = entries};
        group.bindGroup = wgpuDeviceCreateBindGroup(device, &desc);
        passGroups.emplace(key, group);
        return group.bindGroup;
    }

    // A material's group: its textures in their slots (a material's PbrSlot order), each with its sampler, and its raw slot,
    // made once for each set of views, samplers and indices. A slot without a texture binds the empty 2D texture and samples
    // as 0. A 2D texture that does not filter (a terrain's heights, textures[MATERIAL_TEXTURES]; a 32-bit float one without
    // float32-filterable) takes the raw slot, which the pass's nearest sampler reads (D79); a second one, a cube or a
    // multisampled texture is left out with an error.
    WGPUBindGroup WebGPUBindings::getMaterialGroup(Texture *const *textures, uint32_t count)
    {
        WGPUTextureView views[MATERIAL_GROUP_TEXTURES] = {};
        WGPUSampler samplers[MATERIAL_TEXTURES] = {};
        uint32_t indices[MATERIAL_SLOT_WORDS];
        std::fill(std::begin(indices), std::end(indices), NO_TEXTURE_SLOT);
        const WebGPUTexture *leftOut = nullptr;
        for (uint32_t i = 0; i < std::min(count, MATERIAL_GROUP_TEXTURES); ++i)
        {
            const auto *texture = static_cast<const WebGPUTexture *>(textures[i]);
            if (texture == nullptr || texture->bindlessIndex == UINT32_MAX || texture->sampledView == nullptr)
                continue;
            const bool flat = !texture->desc.cube && texture->desc.samples <= 1;
            const bool raw = !isFilterable(texture->desc.format) || i == MATERIAL_TEXTURES;
            if (!flat || (raw && views[MATERIAL_TEXTURES] != nullptr))
            {
                leftOut = texture;
                continue;
            }
            const uint32_t slot = raw ? MATERIAL_TEXTURES : i;
            views[slot] = texture->sampledView;
            indices[slot] = texture->bindlessIndex;
            if (!raw)
                samplers[slot] = texture->bindlessSampler != nullptr ? texture->bindlessSampler : linearSampler;
        }

        std::vector<uintptr_t> &key = passKey;
        key.clear();
        for (uint32_t i = 0; i < MATERIAL_GROUP_TEXTURES; ++i)
        {
            key.push_back(reinterpret_cast<uintptr_t>(views[i]));
            key.push_back(i < MATERIAL_TEXTURES ? reinterpret_cast<uintptr_t>(samplers[i]) : 0);
            key.push_back(indices[i]);
        }
        auto found = materialGroups.find(key);
        if (found != materialGroups.end())
            return found->second.bindGroup;

        if (leftOut != nullptr)
            spdlog::error("WebGPU: a material's texture '{}' is not a 2D texture, or a second one that does not filter, which tier B's material group binds: it samples as 0.",
                          leftOut->desc.name);
        PassGroup group;
        const WGPUBufferDescriptor slotsDesc = {.label = toStringView("Material Texture Slots"), .usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst, .size = sizeof(indices)};
        group.slots = wgpuDeviceCreateBuffer(device, &slotsDesc);
        wgpuQueueWriteBuffer(queue, group.slots, 0, indices, sizeof(indices));
        WGPUBindGroupEntry entries[MATERIAL_BINDINGS] = {};
        for (uint32_t i = 0; i < MATERIAL_TEXTURES; ++i)
        {
            entries[i] = {.binding = i, .textureView = views[i] != nullptr ? views[i] : default2D};
            entries[MATERIAL_SAMPLER_BINDING + i] = {.binding = MATERIAL_SAMPLER_BINDING + i, .sampler = samplers[i] != nullptr ? samplers[i] : linearSampler};
        }
        entries[MATERIAL_SLOTS_BINDING] = {.binding = MATERIAL_SLOTS_BINDING, .buffer = group.slots, .offset = 0, .size = sizeof(indices)};
        entries[MATERIAL_RAW_BINDING] = {.binding = MATERIAL_RAW_BINDING, .textureView = views[MATERIAL_TEXTURES] != nullptr ? views[MATERIAL_TEXTURES] : default2D};
        const WGPUBindGroupDescriptor desc = {.label = toStringView("Material Textures"), .layout = materialLayout, .entryCount = MATERIAL_BINDINGS, .entries = entries};
        group.bindGroup = wgpuDeviceCreateBindGroup(device, &desc);
        materialGroups.emplace(key, group);
        return group.bindGroup;
    }

    // Group 3: the draw's index in its call, 0 for every draw (tier B's shaders find a draw by its instance index).
    WGPUBindGroup WebGPUBindings::getDrawGroup() const
    {
        return drawGroup;
    }

    // The pass and material groups that hold one of the views go: they would keep the texture's memory, and a bind group
    // of a destroyed texture fails its submit.
    void WebGPUBindings::forgetViews(const WGPUTextureView *views, uint32_t count)
    {
        for (auto *groups : {&passGroups, &materialGroups})
        {
            for (auto group = groups->begin(); group != groups->end();)
            {
                const std::vector<uintptr_t> &key = group->first;
                bool holds = false;
                for (uint32_t i = 0; i < count && !holds; ++i)
                    holds = views[i] != nullptr && std::find(key.begin(), key.end(), reinterpret_cast<uintptr_t>(views[i])) != key.end();
                if (holds)
                {
                    wgpuBindGroupRelease(group->second.bindGroup);
                    wgpuBufferRelease(group->second.slots);
                    group = groups->erase(group);
                }
                else
                    ++group;
            }
        }
    }
}
