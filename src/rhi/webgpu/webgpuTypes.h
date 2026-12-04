// clang-format off
#pragma once

#include "rhi/device.h"

#include <webgpu/webgpu.h>

#include <cstdint>
#include <vector>

namespace rasm::rhi
{
    // The push constants' bind group (development plan, phase 6, "WebGPU (tier B)"): group 0, binding 0, a uniform of 16
    // bytes at a dynamic offset into the command buffer's uniform ring. WGSL has no push constants, and Slang 2026.2
    // lowers [[vk::push_constant]] to a uniform with no binding, so a shader names this binding itself on WGSL.
    constexpr uint32_t                  PUSH_CONSTANTS_GROUP    = 0;
    constexpr uint32_t                  PUSH_CONSTANTS_BYTES    = 16;

    // A buffer the host fills (a staging ring) keeps a copy of its bytes: WebGPU maps no buffer while the GPU may use
    // it, so fillBuffer writes the copy and hands the 4-byte-aligned range around it to wgpuQueueWriteBuffer, which the
    // queue runs before the next submit. A buffer the host reads is mapped for each read (readBuffer).
    struct WebGPUBuffer : Buffer
    {
        WGPUBuffer                      buffer                  = nullptr;
        std::vector<uint8_t>            hostCopy;
    };

    // view: what render passes and copies see (the sRGB view of a swapchain image); encodedView: the UNORM view of an
    // sRGB texture (TextureDesc::encodedView); faceViews: a cube's 2D view per face, made at its first pass.
    struct WebGPUTexture : Texture
    {
        WGPUTexture                     texture                 = nullptr;
        WGPUTextureView                 view                    = nullptr;
        WGPUTextureView                 encodedView             = nullptr;
        WGPUTextureView                 faceViews[CUBE_FACES]   = {};
        WGPUTextureFormat               format                  = WGPUTextureFormat_Undefined;    // the texture's own (UNORM for a surface's)
        WGPUTextureFormat               viewFormat              = WGPUTextureFormat_Undefined;
        bool                            surface                 = false;    // a surface's texture of this frame, released at present
    };

    struct WebGPUSampler : Sampler
    {
        WGPUSampler                     sampler                 = nullptr;
    };

    // The WGSL text Slang made, kept as a shader module.
    struct WebGPUShader : Shader
    {
        WGPUShaderModule                module                  = nullptr;
    };

    // WebGPU has no dynamic cull mode, so a graphics pipeline is one render pipeline per CullMode, all made with it, as on
    // D3D12.
    struct WebGPUPipeline : Pipeline
    {
        WGPURenderPipeline              render[3]               = {};       // by CullMode
    };

    // The bind groups of phase 6 PR 10 (storage pools, a pass's textures, a material's) are not made yet, so these hold
    // nothing of their own.
    struct WebGPUDescriptorSetLayout : DescriptorSetLayout
    {
    };

    struct WebGPUDescriptorPool : DescriptorPool
    {
    };

    struct WebGPUDescriptorSet : DescriptorSet
    {
    };

    struct FenceSignal
    {
        uint64_t                        value                   = 0;
        WGPUFuture                      future                  = {};
    };

    // WebGPU has no fence: a submit that signals one asks the queue for a future of its work (wgpuQueueOnSubmittedWorkDone),
    // and the fence's value is the largest whose future a wait saw complete. One queue runs everything in order, so the
    // futures complete in the order of their values.
    struct WebGPUFence : Fence
    {
        uint64_t                        completed               = 0;
        std::vector<FenceSignal>        pending;                            // by value, ascending
    };

    // Timestamps are written at pass boundaries only (core WebGPU): a timestamp outside a pass is the start of an empty
    // compute pass. A command buffer resolves its pool's queries into resolve and copies them to readback when it ends;
    // getTimestamps maps readback.
    struct WebGPUQueryPool : QueryPool
    {
        WGPUQuerySet                    querySet                = nullptr;
        WGPUBuffer                      resolve                 = nullptr;
        WGPUBuffer                      readback                = nullptr;
        std::vector<uint64_t>           nanoseconds;                        // 0 until read back
        bool                            written                 = false;    // resolved by a command buffer since the last read
    };
}
// clang-format on
