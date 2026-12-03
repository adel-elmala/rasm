#include "rhi/d3d12/d3d12Utils.h"

#include "spdlog/spdlog.h"

#include <atomic>
#include <cstdio>

namespace rasm::rhi
{
    DXGI_FORMAT toDxgiFormat(Format format)
    {
        switch (format)
        {
        case Format::R8G8B8A8_UNORM:
            return DXGI_FORMAT_R8G8B8A8_UNORM;
        case Format::R8G8B8A8_SRGB:
            return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        case Format::B8G8R8A8_SRGB:
            return DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        case Format::B8G8R8A8_UNORM:
            return DXGI_FORMAT_B8G8R8A8_UNORM;
        case Format::R16G16B16A16_SFLOAT:
            return DXGI_FORMAT_R16G16B16A16_FLOAT;
        case Format::R32G32B32_SFLOAT:
            return DXGI_FORMAT_R32G32B32_FLOAT;
        case Format::R32G32B32A32_SFLOAT:
            return DXGI_FORMAT_R32G32B32A32_FLOAT;
        case Format::D24_UNORM_S8_UINT:
            return DXGI_FORMAT_D24_UNORM_S8_UINT;
        case Format::D32_SFLOAT:
            return DXGI_FORMAT_D32_FLOAT;
        case Format::D32_SFLOAT_S8_UINT:
            return DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
        case Format::R32G32_SFLOAT:
            return DXGI_FORMAT_R32G32_FLOAT;
        case Format::U16_UINT:
            return DXGI_FORMAT_R16_UINT;
        case Format::U32_UINT:
            return DXGI_FORMAT_R32_UINT;
        case Format::BC4_UNORM:
            return DXGI_FORMAT_BC4_UNORM;
        case Format::BC5_UNORM:
            return DXGI_FORMAT_BC5_UNORM;
        case Format::BC7_UNORM:
            return DXGI_FORMAT_BC7_UNORM;
        case Format::BC7_SRGB:
            return DXGI_FORMAT_BC7_UNORM_SRGB;
        case Format::R16G16_SFLOAT:
            return DXGI_FORMAT_R16G16_FLOAT;
        case Format::R16_UNORM:
            return DXGI_FORMAT_R16_UNORM;
        case Format::R32_SFLOAT:
            return DXGI_FORMAT_R32_FLOAT;
        case Format::R8_UNORM:
            return DXGI_FORMAT_R8_UNORM;
        case Format::R32G32B32A32_UINT:
            return DXGI_FORMAT_R32G32B32A32_UINT;
        // D3D12 has no 3-byte texel, ASTC, ETC2 or EAC.
        default:
            return DXGI_FORMAT_UNKNOWN;
        }
    }

    DXGI_FORMAT getEncodedFormat(DXGI_FORMAT format)
    {
        if (format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB)
            return DXGI_FORMAT_R8G8B8A8_UNORM;
        if (format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB)
            return DXGI_FORMAT_B8G8R8A8_UNORM;
        return DXGI_FORMAT_UNKNOWN;
    }

    bool isDepthFormat(Format format)
    {
        return format == Format::D24_UNORM_S8_UINT || format == Format::D32_SFLOAT || format == Format::D32_SFLOAT_S8_UINT;
    }

    bool hasStencilFormat(Format format)
    {
        return format == Format::D24_UNORM_S8_UINT || format == Format::D32_SFLOAT_S8_UINT;
    }

    // UNKNOWN is a source only: the contents go (UNDEFINED), after every earlier use of the texture is done. Reads need
    // no flush, but a layout change still names them. A present needs nothing waited for after it: the swapchain orders
    // it on the queue.
    bool getTextureState(TextureUsage usage, D3D12TextureState &state)
    {
        switch (usage)
        {
        case TextureUsage::UNKNOWN:
            state = {D3D12_BARRIER_LAYOUT_UNDEFINED, D3D12_BARRIER_SYNC_ALL, D3D12_BARRIER_ACCESS_NO_ACCESS};
            return true;
        case TextureUsage::COLOR_ATTACHMENT:
            state = {D3D12_BARRIER_LAYOUT_RENDER_TARGET, D3D12_BARRIER_SYNC_RENDER_TARGET, D3D12_BARRIER_ACCESS_RENDER_TARGET};
            return true;
        case TextureUsage::DEPTH_STENCIL_ATTACHMENT:
            state = {D3D12_BARRIER_LAYOUT_DEPTH_STENCIL_WRITE, D3D12_BARRIER_SYNC_DEPTH_STENCIL, D3D12_BARRIER_ACCESS_DEPTH_STENCIL_WRITE};
            return true;
        case TextureUsage::SAMPLED:
            state = {D3D12_BARRIER_LAYOUT_SHADER_RESOURCE, D3D12_BARRIER_SYNC_ALL_SHADING, D3D12_BARRIER_ACCESS_SHADER_RESOURCE};
            return true;
        case TextureUsage::STORAGE:
            state = {D3D12_BARRIER_LAYOUT_UNORDERED_ACCESS, D3D12_BARRIER_SYNC_ALL_SHADING, D3D12_BARRIER_ACCESS_UNORDERED_ACCESS};
            return true;
        case TextureUsage::PRESENT_SRC:
            state = {D3D12_BARRIER_LAYOUT_PRESENT, D3D12_BARRIER_SYNC_NONE, D3D12_BARRIER_ACCESS_NO_ACCESS};
            return true;
        case TextureUsage::TRANSFER_SRC:
            state = {D3D12_BARRIER_LAYOUT_COPY_SOURCE, D3D12_BARRIER_SYNC_COPY, D3D12_BARRIER_ACCESS_COPY_SOURCE};
            return true;
        case TextureUsage::TRANSFER_DST:
            state = {D3D12_BARRIER_LAYOUT_COPY_DEST, D3D12_BARRIER_SYNC_COPY, D3D12_BARRIER_ACCESS_COPY_DEST};
            return true;
        default:
            spdlog::error("D3D12: no texture layout for usage {}.", static_cast<uint32_t>(usage));
            return false;
        }
    }

    std::string toHresultString(HRESULT result)
    {
        const char *name = nullptr;
        switch (result)
        {
        case E_OUTOFMEMORY:
            name = "E_OUTOFMEMORY";
            break;
        case E_INVALIDARG:
            name = "E_INVALIDARG";
            break;
        case E_NOINTERFACE:
            name = "E_NOINTERFACE";
            break;
        case E_FAIL:
            name = "E_FAIL";
            break;
        case DXGI_ERROR_DEVICE_REMOVED:
            name = "DXGI_ERROR_DEVICE_REMOVED";
            break;
        case DXGI_ERROR_DEVICE_HUNG:
            name = "DXGI_ERROR_DEVICE_HUNG";
            break;
        case DXGI_ERROR_DEVICE_RESET:
            name = "DXGI_ERROR_DEVICE_RESET";
            break;
        case DXGI_ERROR_INVALID_CALL:
            name = "DXGI_ERROR_INVALID_CALL";
            break;
        case DXGI_ERROR_UNSUPPORTED:
            name = "DXGI_ERROR_UNSUPPORTED";
            break;
        case DXGI_ERROR_SDK_COMPONENT_MISSING:
            name = "DXGI_ERROR_SDK_COMPONENT_MISSING";
            break;
        default:
            break;
        }
        char hex[16] = {};
        std::snprintf(hex, sizeof(hex), "0x%08X", static_cast<unsigned>(result));
        return name != nullptr ? std::string(name) + " (" + hex + ")" : std::string(hex);
    }

    std::string toUtf8(const wchar_t *text)
    {
        const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
        if (size <= 1)
            return {};
        std::string result(static_cast<size_t>(size - 1), '\0');
        WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), size, nullptr, nullptr);
        return result;
    }

    // An application stops at its first missing part, and the others it tries on the way out add nothing: only the first
    // is an error.
    void logNotYet(const char *what, uint32_t pr)
    {
        static std::atomic<bool> reported = false;
        if (reported.exchange(true))
        {
            spdlog::debug("D3D12: {} is not in the backend yet (phase 6, PR {}).", what, pr);
            return;
        }
        spdlog::error("D3D12: {} is not in RASM's D3D12 backend yet (development plan, phase 6, PR {}). Today it brings up the device, clears, draws "
                      "full-screen passes, reads frames back and presents; the renderer does not run on it yet. Use --backend vulkan.",
                      what, pr);
    }
}
