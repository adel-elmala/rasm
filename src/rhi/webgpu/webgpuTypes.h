// clang-format off
#pragma once

#include "rhi/device.h"

#include <webgpu/webgpu.h>

#include <cstdint>
#include <string>
#include <vector>

namespace rasm::rhi
{
    // The push constants' bind group (development plan, phase 6, "WebGPU (tier B)"): group 0, binding 0, a uniform of 16
    // bytes at a dynamic offset into the command buffer's uniform ring. WGSL has no push constants, and Slang 2026.2
    // lowers [[vk::push_constant]] to a uniform with no binding, so a shader names this binding itself on WGSL.
    constexpr uint32_t                  PUSH_CONSTANTS_GROUP    = 0;
    constexpr uint32_t                  PUSH_CONSTANTS_BYTES    = 16;

    constexpr uint32_t                  NO_POOL                 = UINT32_MAX;
    constexpr uint64_t                  NO_UNIFORM              = UINT64_MAX;

    // The mapping of a buffer the host reads, asked for right after the submit that writes the buffer (beginMapping), and
    // ended by the read, or before the next such submit when nobody read it (endMapping).
    enum class MappingState : uint8_t { NONE, ASKED, DONE };

    struct ReadMapping
    {
        MappingState                    state                   = MappingState::NONE;
        WGPUFuture                      future                  = {};
        WGPUMapAsyncStatus              status                  = WGPUMapAsyncStatus_Error;
        std::string                     message;
    };

    // A buffer shaders reach is a range of a storage pool (WebGPUBindings): buffer is the pool's, at offset. A TRANSFER
    // buffer is a buffer of its own (pool NO_POOL, offset 0). A buffer the host fills keeps a copy of its bytes: WebGPU
    // maps no buffer while the GPU may use it, so fillBuffer writes the copy and hands the 4-byte-aligned range around it
    // to wgpuQueueWriteBuffer, which the queue runs before the next submit. A TRANSFER buffer the host reads is mapped
    // after each submit that writes it (ReadMapping); a pool's range is copied out first (readBuffer).
    struct WebGPUBuffer : Buffer
    {
        WGPUBuffer                      buffer                  = nullptr;
        uint64_t                        offset                  = 0;
        uint64_t                        rangeSize               = 0;        // the pool range's, a multiple of POOL_ALIGNMENT
        uint32_t                        pool                    = NO_POOL;  // the pool's slot, ATOMIC_POOL_SLOT for the atomic pool
        uint64_t                        uniformOffset           = NO_UNIFORM;   // a UNIFORM buffer's copy in the uniform pool, which fillBuffer also writes
        std::vector<uint8_t>            hostCopy;
        ReadMapping                     mapping;                            // a hostReadable TRANSFER buffer's
    };

    // view: what render passes and copies see (the sRGB view of a swapchain image); sampledView: every mip, as a pass's
    // texture group binds it (the depth aspect of a depth texture); encodedView: the UNORM view of an sRGB texture
    // (TextureDesc::encodedView); faceViews: a cube's 2D view per face. bindlessIndex and bindlessSampler: its slot in the
    // bindless set and the sampler it was put there with (updateBindlessTexture), which its pass slot takes.
    struct WebGPUTexture : Texture
    {
        WGPUTexture                     texture                 = nullptr;
        WGPUTextureView                 view                    = nullptr;
        WGPUTextureView                 sampledView             = nullptr;
        WGPUTextureView                 encodedView             = nullptr;
        WGPUTextureView                 faceViews[CUBE_FACES]   = {};
        WGPUTextureFormat               format                  = WGPUTextureFormat_Undefined;    // the texture's own (UNORM for a surface's)
        WGPUTextureFormat               viewFormat              = WGPUTextureFormat_Undefined;
        bool                            surface                 = false;    // a surface's texture of this frame, released at present
        uint32_t                        bindlessIndex           = UINT32_MAX;
        WGPUSampler                     bindlessSampler         = nullptr;
    };

    struct WebGPUSampler : Sampler
    {
        WGPUSampler                     sampler                 = nullptr;
    };

    // The WGSL text Slang made, kept as a shader module.
    struct WebGPUShader : Shader
    {
        WGPUShaderModule                module                  = nullptr;
        bool                            depthOrSample           = false;    // writes frag_depth or reads sample_index (B53)
    };

    // WebGPU has no dynamic cull mode, so a graphics pipeline is one render pipeline per CullMode, all made with it, as on
    // D3D12.
    struct WebGPUPipeline : Pipeline
    {
        WGPURenderPipeline              render[3]               = {};       // by CullMode
        WGPUComputePipeline             compute                 = nullptr;
        bool                            depthOrSample           = false;    // its fragment shader's (B53)
    };

    // Tier B has no bindless set: a pass's textures are a bind group the command buffer makes (setPassTextures), and a
    // texture keeps the slot and sampler it was put in the set with. A set keeps only its storage images, a view of one
    // mip each, which a pass names by slot.
    struct WebGPUDescriptorSetLayout : DescriptorSetLayout
    {
    };

    struct WebGPUDescriptorPool : DescriptorPool
    {
    };

    struct StorageImageView
    {
        const WebGPUTexture*            texture                 = nullptr;
        WGPUTextureView                 view                    = nullptr;
    };

    struct WebGPUDescriptorSet : DescriptorSet
    {
        std::vector<StorageImageView>   storageImages;                      // by slot of binding 1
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
    // getTimestamps reads it.
    struct WebGPUQueryPool : QueryPool
    {
        WGPUQuerySet                    querySet                = nullptr;
        WGPUBuffer                      resolve                 = nullptr;
        WGPUBuffer                      readback                = nullptr;
        ReadMapping                     mapping;                            // readback's
        std::vector<uint64_t>           nanoseconds;                        // 0 until read back
        bool                            written                 = false;    // resolved by a command buffer since the last read
    };
}
// clang-format on
