#include "rhi/webgpu/webgpuUtils.h"

#include "spdlog/spdlog.h"

namespace rasm::rhi
{
    WGPUStringView toStringView(const char *text)
    {
        return {.data = text, .length = WGPU_STRLEN};
    }

    WGPUStringView toStringView(const std::string &text)
    {
        return {.data = text.c_str(), .length = text.size()};
    }

    std::string fromStringView(WGPUStringView view)
    {
        if (view.data == nullptr)
            return {};
        return view.length == WGPU_STRLEN ? std::string(view.data) : std::string(view.data, view.length);
    }

    // RGB formats with no alpha and 3-channel floats have no WebGPU texture format; ASTC, ETC2 and BC need the adapter's
    // compression features (supportsTextureFormat).
    WGPUTextureFormat toWGPUFormat(Format format)
    {
        switch (format)
        {
        case Format::R8G8B8A8_UNORM:
            return WGPUTextureFormat_RGBA8Unorm;
        case Format::R8G8B8A8_SRGB:
            return WGPUTextureFormat_RGBA8UnormSrgb;
        case Format::B8G8R8A8_SRGB:
            return WGPUTextureFormat_BGRA8UnormSrgb;
        case Format::B8G8R8A8_UNORM:
            return WGPUTextureFormat_BGRA8Unorm;
        case Format::R16G16B16A16_SFLOAT:
            return WGPUTextureFormat_RGBA16Float;
        case Format::R32G32B32A32_SFLOAT:
            return WGPUTextureFormat_RGBA32Float;
        case Format::D24_UNORM_S8_UINT:
            return WGPUTextureFormat_Depth24PlusStencil8;
        case Format::D32_SFLOAT:
            return WGPUTextureFormat_Depth32Float;
        case Format::D32_SFLOAT_S8_UINT:
            return WGPUTextureFormat_Depth32FloatStencil8;
        case Format::R32G32_SFLOAT:
            return WGPUTextureFormat_RG32Float;
        case Format::BC4_UNORM:
            return WGPUTextureFormat_BC4RUnorm;
        case Format::BC5_UNORM:
            return WGPUTextureFormat_BC5RGUnorm;
        case Format::BC7_UNORM:
            return WGPUTextureFormat_BC7RGBAUnorm;
        case Format::BC7_SRGB:
            return WGPUTextureFormat_BC7RGBAUnormSrgb;
        case Format::ASTC_4x4_UNORM:
            return WGPUTextureFormat_ASTC4x4Unorm;
        case Format::ASTC_4x4_SRGB:
            return WGPUTextureFormat_ASTC4x4UnormSrgb;
        case Format::ETC2_R8G8B8A8_UNORM:
            return WGPUTextureFormat_ETC2RGBA8Unorm;
        case Format::ETC2_R8G8B8A8_SRGB:
            return WGPUTextureFormat_ETC2RGBA8UnormSrgb;
        case Format::EAC_R11_UNORM:
            return WGPUTextureFormat_EACR11Unorm;
        case Format::EAC_R11G11_UNORM:
            return WGPUTextureFormat_EACRG11Unorm;
        case Format::R16G16_SFLOAT:
            return WGPUTextureFormat_RG16Float;
        case Format::R16_UNORM:
            return WGPUTextureFormat_R16Unorm;
        case Format::R32_SFLOAT:
            return WGPUTextureFormat_R32Float;
        case Format::R8_UNORM:
            return WGPUTextureFormat_R8Unorm;
        case Format::R32G32B32A32_UINT:
            return WGPUTextureFormat_RGBA32Uint;
        default:
            return WGPUTextureFormat_Undefined;
        }
    }

    WGPUTextureFormat getEncodedFormat(WGPUTextureFormat format)
    {
        switch (format)
        {
        case WGPUTextureFormat_RGBA8UnormSrgb:
            return WGPUTextureFormat_RGBA8Unorm;
        case WGPUTextureFormat_BGRA8UnormSrgb:
            return WGPUTextureFormat_BGRA8Unorm;
        default:
            return WGPUTextureFormat_Undefined;
        }
    }

    const char *getBackendName(WGPUBackendType backend)
    {
        switch (backend)
        {
        case WGPUBackendType_D3D12:
            return "D3D12";
        case WGPUBackendType_Vulkan:
            return "Vulkan";
        case WGPUBackendType_Metal:
            return "Metal";
        case WGPUBackendType_D3D11:
            return "D3D11";
        case WGPUBackendType_Null:
            return "Null";
        default:
            return "other";
        }
    }

    void logNotYet(const char *what, uint32_t pr)
    {
        spdlog::error("WebGPU: {} is not supported yet: it comes with phase 6 PR {} (docs/development_plan.md).", what, pr);
    }
}
