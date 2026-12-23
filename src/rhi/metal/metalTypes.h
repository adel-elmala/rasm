// clang-format off
#pragma once

#include "rhi/device.h"

#include <Metal/Metal.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace rasm::rhi
{
    // What the argument table holds at each buffer index (gpuPtr.slang's Metal part): the push constants, a draw's index in
    // its call and the bindless tables' addresses. Metal 4 has no setBytes: the first two are slots of the command buffer's
    // constant ring.
    constexpr uint32_t                  PUSH_CONSTANTS_INDEX    = 0;
    constexpr uint32_t                  DRAW_CONSTANTS_INDEX    = 1;
    constexpr uint32_t                  BINDLESS_TABLES_INDEX   = 2;
    constexpr uint32_t                  ARGUMENT_BUFFERS        = 3;
    // A constant ring slot: the push constants' 16 bytes, or a draw's two words, at an offset Metal's constant address
    // space reads on Apple GPUs.
    constexpr uint32_t                  CONSTANT_SLOT_BYTES     = 16;

    // The first line of a compute, task or mesh shader's MSL names its thread group (SlangCompiler's addMslThreadgroup):
    // Metal's dispatches and mesh draws take it from the host.
    constexpr const char*               MSL_THREADGROUP         = "// rasm threadgroup ";

    // Shared memory when the host writes or reads it (one memory on Apple silicon), private otherwise. gpuReference is the
    // buffer's GPU address, which gpuPtr.slang reads as words.
    struct MetalBuffer : Buffer
    {
        MTL::Buffer*                    buffer                  = nullptr;
    };

    // encodedTexture: the UNORM view of an sRGB texture (TextureDesc::encodedView, a swapchain image), which
    // AttachmentOps::encodedColor draws through. storageViews: a mip's view as a 2D array (getStorageImage), made the
    // first time the mip is a storage image (MetalDevice::updateBindlessStorageImage).
    struct MetalTexture : Texture
    {
        MTL::Texture*                   texture                 = nullptr;
        MTL::Texture*                   encodedTexture          = nullptr;
        std::vector<MTL::Texture*>      storageViews;
        bool                            placed                  = false;    // in a MetalHeap, which is resident for it
    };

    // A placement heap: transient render targets share its memory (MetalDevice::createPlacedTexture).
    struct MetalHeap : Heap
    {
        MTL::Heap*                      heap                    = nullptr;
    };

    // slot: the sampler's place in the bindless sampler table (textureIndexBits = slot << 16).
    struct MetalSampler : Sampler
    {
        MTL::SamplerState*              sampler                 = nullptr;
        uint32_t                        slot                    = 0;
    };

    // The MSL text Slang made, compiled into a library by the device's MTL4::Compiler; the entry point keeps its name.
    struct MetalShader : Shader
    {
        MTL::Library*                   library                 = nullptr;
        MTL::Size                       threadgroup             = MTL::Size(1, 1, 1);
    };

    // A render pipeline carries its depth state, which Metal keeps apart, and the primitive type its draws name; a compute
    // pipeline its thread group, a mesh pipeline its task and mesh shaders' (Metal calls a task shader an object shader).
    struct MetalPipeline : Pipeline
    {
        MTL::RenderPipelineState*       render                  = nullptr;
        MTL::DepthStencilState*         depthStencil            = nullptr;
        MTL::PrimitiveType              primitive               = MTL::PrimitiveTypeTriangle;
        MTL::ComputePipelineState*      compute                 = nullptr;
        MTL::Size                       threadgroup             = MTL::Size(1, 1, 1);
        MTL::Size                       taskThreadgroup         = MTL::Size(1, 1, 1);
        MTL::Size                       meshThreadgroup         = MTL::Size(1, 1, 1);
    };

    // The bindless tables are the device's (MetalDevice::bindlessTables), as D3D12's heaps are, so these hold nothing.
    struct MetalDescriptorSetLayout : DescriptorSetLayout
    {
    };

    struct MetalDescriptorPool : DescriptorPool
    {
    };

    struct MetalDescriptorSet : DescriptorSet
    {
    };

    // A timeline fence: a shared event the queue signals and waits for, whose value the host reads and waits on.
    struct MetalFence : Fence
    {
        MTL::SharedEvent*               event                   = nullptr;
    };

    // GPU ticks in a counter heap, read on the host once the submit is done (MetalDevice::getTimestamps).
    struct MetalQueryPool : QueryPool
    {
        MTL4::CounterHeap*              heap                    = nullptr;
    };
}
// clang-format on
