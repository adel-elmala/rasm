// clang-format off
#pragma once

#include "rhi/device.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
// The Agility SDK's headers (directx-headers), not the Windows SDK's: the device is made by Agility's D3D12Core.dll.
#include <directx/d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include "D3D12MemAlloc.h"

#include <cstdint>

namespace rasm::rhi
{
    using Microsoft::WRL::ComPtr;

    constexpr uint32_t                  NO_DESCRIPTOR           = UINT32_MAX;

    // The one root signature's parameters (D3D12Device::createRootSignature): the 16 bytes of push constants at b0, the
    // draw constants at b1 (gpuPtr.slang's DrawConstants): the draw's index in its call, which ExecuteIndirect
    // counts up itself (an incrementing constant), and the first instance of a direct draw.
    constexpr uint32_t                  PUSH_CONSTANTS_ROOT     = 0;
    constexpr uint32_t                  DRAW_CONSTANTS_ROOT     = 1;
    constexpr uint32_t                  DRAW_CONSTANTS_WORDS    = 2;
    // The view's scene data as a constant buffer at b2 (core.slang's gSceneData), from the first 8 bytes of the push
    // constants (D3D12CommandBuffer::pushConstants): read through the constant cache, where every thread reads the same
    // words (P39).
    constexpr uint32_t                  SCENE_CONSTANTS_ROOT    = 2;
    constexpr uint32_t                  ZERO_CONSTANTS_BYTES    = 4096;     // b2's zeros before a scene data is named: more than a SceneData

    // The shader-visible resource heap, which every shader indexes directly: a bindless texture's slot is its heap index
    // (getTexture reads the low 16 bits of its index), the storage images follow at STORAGE_IMAGE_HEAP_BASE
    // (gpuPtr.slang's getStorageImage adds it), and then each buffer's raw SRV and, right after it, its raw UAV. A
    // buffer's GPU reference is its SRV's heap index in the high 32 bits, so no buffer view is at index 0: a reference
    // of 0 is null.
    constexpr uint32_t                  STORAGE_IMAGE_HEAP_BASE = MAX_BINDLESS_TEXTURES;
    constexpr uint32_t                  BUFFER_VIEW_HEAP_BASE   = STORAGE_IMAGE_HEAP_BASE + MAX_BINDLESS_STORAGE_IMAGES;
    static_assert(STORAGE_IMAGE_HEAP_BASE == 65536, "gpuPtr.slang's STORAGE_IMAGE_HEAP_BASE");

    struct D3D12Buffer : Buffer
    {
        ComPtr<ID3D12Resource>          resource;
        ComPtr<D3D12MA::Allocation>     allocation;
        void*                           mappedData              = nullptr;
        uint32_t                        views                   = NO_DESCRIPTOR;    // its SRV's heap index, its UAV's after it; none for a TRANSFER buffer
    };

    // Descriptors in the device's CPU heaps: a render target view (mip 0, layer 0), the UNORM view of an sRGB texture
    // (TextureDesc::encodedView, a swapchain image), a depth view per face. Its shader views go in the shader-visible
    // heap's slots when the bindless set takes it (updateBindlessTexture, updateBindlessStorageImage).
    struct D3D12Texture : Texture
    {
        ComPtr<ID3D12Resource>          resource;
        ComPtr<D3D12MA::Allocation>     allocation;                         // null for a swapchain image or a placed texture
        DXGI_FORMAT                     viewFormat              = DXGI_FORMAT_UNKNOWN;  // what its render target, depth and storage views see
        DXGI_FORMAT                     sampledFormat           = DXGI_FORMAT_UNKNOWN;  // what its sampled view sees: a depth texture's depth as a color
        uint32_t                        rtv                     = NO_DESCRIPTOR;
        uint32_t                        encodedRtv              = NO_DESCRIPTOR;
        uint32_t                        dsvs[CUBE_FACES]        = {NO_DESCRIPTOR, NO_DESCRIPTOR, NO_DESCRIPTOR, NO_DESCRIPTOR, NO_DESCRIPTOR, NO_DESCRIPTOR};
    };

    // Memory that transient render targets are placed in (RenderContext::createAttachments).
    struct D3D12Heap : Heap
    {
        ComPtr<D3D12MA::Allocation>     allocation;
    };

    struct D3D12Sampler : Sampler
    {
        uint32_t                        slot                    = NO_DESCRIPTOR;    // in the shader-visible sampler heap
    };

    struct D3D12Shader : Shader
    {
    };

    // D3D12 has no dynamic cull mode, so a graphics pipeline is one pipeline state per CullMode, all made with it. A
    // compute pipeline has one, states[0].
    struct D3D12Pipeline : Pipeline
    {
        ComPtr<ID3D12PipelineState>     states[3];                          // by CullMode
        D3D_PRIMITIVE_TOPOLOGY          topology                = D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
        bool                            compute                 = false;
    };

    // The bindless set is the device's two shader-visible heaps, which every shader indexes directly (SM 6.6), and its
    // layout the device's one root signature, so these hold nothing of their own.
    struct D3D12DescriptorSetLayout : DescriptorSetLayout
    {
    };

    struct D3D12DescriptorPool : DescriptorPool
    {
    };

    struct D3D12DescriptorSet : DescriptorSet
    {
    };

    struct D3D12Fence : Fence
    {
        ComPtr<ID3D12Fence>             fence;
    };

    // A command buffer resolves its timestamps into the readback buffer when it ends; getTimestamps reads them there.
    struct D3D12QueryPool : QueryPool
    {
        ComPtr<ID3D12QueryHeap>         heap;
        ComPtr<ID3D12Resource>          readback;
        ComPtr<D3D12MA::Allocation>     allocation;
        uint64_t*                       ticks                   = nullptr;
    };
}
// clang-format on
