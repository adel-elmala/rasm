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

    // The one root signature's parameters (D3D12Device::createRootSignature): the 16 bytes of push constants at b0, and
    // the ExecuteIndirect command's two root constants at b1 (gpuPtr.slang's DrawConstants).
    constexpr uint32_t                  PUSH_CONSTANTS_ROOT     = 0;
    constexpr uint32_t                  DRAW_CONSTANTS_ROOT     = 1;
    constexpr uint32_t                  DRAW_CONSTANTS_WORDS    = 2;

    struct D3D12Buffer : Buffer
    {
        ComPtr<ID3D12Resource>          resource;
        ComPtr<D3D12MA::Allocation>     allocation;
        void*                           mappedData              = nullptr;
    };

    // Descriptors in the device's CPU heaps: a render target view per cube face or mip 0 (rtvs[0] for a 2D texture), the
    // UNORM view of an sRGB texture (TextureDesc::encodedView, a swapchain image), a depth view per face.
    struct D3D12Texture : Texture
    {
        ComPtr<ID3D12Resource>          resource;
        ComPtr<D3D12MA::Allocation>     allocation;                         // null for a swapchain image
        DXGI_FORMAT                     viewFormat              = DXGI_FORMAT_UNKNOWN;  // what its views and copies see
        uint32_t                        rtv                     = NO_DESCRIPTOR;
        uint32_t                        encodedRtv              = NO_DESCRIPTOR;
        uint32_t                        dsvs[CUBE_FACES]        = {NO_DESCRIPTOR, NO_DESCRIPTOR, NO_DESCRIPTOR, NO_DESCRIPTOR, NO_DESCRIPTOR, NO_DESCRIPTOR};
    };

    struct D3D12Sampler : Sampler
    {
        uint32_t                        slot                    = NO_DESCRIPTOR;    // in the shader-visible sampler heap
    };

    struct D3D12Shader : Shader
    {
    };

    // D3D12 has no dynamic cull mode, so a graphics pipeline is one pipeline state per CullMode, all made with it.
    struct D3D12Pipeline : Pipeline
    {
        ComPtr<ID3D12PipelineState>     states[3];                          // by CullMode
        D3D_PRIMITIVE_TOPOLOGY          topology                = D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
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
