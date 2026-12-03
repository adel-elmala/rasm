// clang-format off
#pragma once

#include "rhi/d3d12/d3d12Types.h"

#include <string>

namespace rasm::rhi
{
    // How a texture in one RASM state is laid out and reached, for an enhanced barrier.
    struct D3D12TextureState
    {
        D3D12_BARRIER_LAYOUT    layout          = D3D12_BARRIER_LAYOUT_UNDEFINED;
        D3D12_BARRIER_SYNC      sync            = D3D12_BARRIER_SYNC_NONE;
        D3D12_BARRIER_ACCESS    access          = D3D12_BARRIER_ACCESS_NO_ACCESS;
    };

    DXGI_FORMAT             toDxgiFormat(Format format);
    // The UNORM format an sRGB view's encoded view has (AttachmentOps::encodedColor), or UNKNOWN.
    DXGI_FORMAT             getEncodedFormat(DXGI_FORMAT format);
    bool                    isDepthFormat(Format format);
    bool                    hasStencilFormat(Format format);
    bool                    getTextureState(TextureUsage usage, D3D12TextureState& state);
    std::string             toHresultString(HRESULT result);
    std::string             toUtf8(const wchar_t* text);
    // The error for a part of the device that a later PR of the D3D12 backend brings (development plan, phase 6): once
    // per process, the later ones at debug level.
    void                    logNotYet(const char* what, uint32_t pr);
}
// clang-format on
