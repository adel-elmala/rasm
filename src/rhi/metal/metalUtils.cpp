#include "rhi/metal/metalUtils.h"

#include "spdlog/spdlog.h"

#include <objc/message.h>
#include <objc/runtime.h>

namespace rasm::rhi
{
    AutoreleaseScope::AutoreleaseScope() : pool(NS::AutoreleasePool::alloc()->init()) {}

    AutoreleaseScope::~AutoreleaseScope()
    {
        pool->release();
    }

    NS::String *toNSString(const std::string &text)
    {
        return NS::String::string(text.c_str(), NS::UTF8StringEncoding);
    }

    std::string getErrorText(const NS::Error *error)
    {
        if (error == nullptr || error->localizedDescription() == nullptr)
            return "no message";
        return error->localizedDescription()->utf8String();
    }

    const void *getDataBytes(const NS::Data *data)
    {
        static SEL bytes = sel_registerName("bytes");
        return reinterpret_cast<const void *(*)(const void *, SEL)>(objc_msgSend)(data, bytes);
    }

    // No 3-component formats and no D24S8 on Apple GPUs: those stay Invalid, as on D3D12 and WebGPU.
    MTL::PixelFormat toMTLPixelFormat(Format format)
    {
        switch (format)
        {
        case Format::R8G8B8A8_UNORM:
            return MTL::PixelFormatRGBA8Unorm;
        case Format::R8G8B8A8_SRGB:
            return MTL::PixelFormatRGBA8Unorm_sRGB;
        case Format::B8G8R8A8_SRGB:
            return MTL::PixelFormatBGRA8Unorm_sRGB;
        case Format::B8G8R8A8_UNORM:
            return MTL::PixelFormatBGRA8Unorm;
        case Format::R16G16B16A16_SFLOAT:
            return MTL::PixelFormatRGBA16Float;
        case Format::R32G32B32A32_SFLOAT:
            return MTL::PixelFormatRGBA32Float;
        case Format::D32_SFLOAT:
            return MTL::PixelFormatDepth32Float;
        case Format::D32_SFLOAT_S8_UINT:
            return MTL::PixelFormatDepth32Float_Stencil8;
        case Format::R32G32_SFLOAT:
            return MTL::PixelFormatRG32Float;
        case Format::BC4_UNORM:
            return MTL::PixelFormatBC4_RUnorm;
        case Format::BC5_UNORM:
            return MTL::PixelFormatBC5_RGUnorm;
        case Format::BC7_UNORM:
            return MTL::PixelFormatBC7_RGBAUnorm;
        case Format::BC7_SRGB:
            return MTL::PixelFormatBC7_RGBAUnorm_sRGB;
        case Format::ASTC_4x4_UNORM:
            return MTL::PixelFormatASTC_4x4_LDR;
        case Format::ASTC_4x4_SRGB:
            return MTL::PixelFormatASTC_4x4_sRGB;
        case Format::ETC2_R8G8B8A8_UNORM:
            return MTL::PixelFormatEAC_RGBA8;
        case Format::ETC2_R8G8B8A8_SRGB:
            return MTL::PixelFormatEAC_RGBA8_sRGB;
        case Format::EAC_R11_UNORM:
            return MTL::PixelFormatEAC_R11Unorm;
        case Format::EAC_R11G11_UNORM:
            return MTL::PixelFormatEAC_RG11Unorm;
        case Format::R16G16_SFLOAT:
            return MTL::PixelFormatRG16Float;
        case Format::R16_UNORM:
            return MTL::PixelFormatR16Unorm;
        case Format::R32_SFLOAT:
            return MTL::PixelFormatR32Float;
        case Format::R8_UNORM:
            return MTL::PixelFormatR8Unorm;
        case Format::R32G32B32A32_UINT:
            return MTL::PixelFormatRGBA32Uint;
        default:
            return MTL::PixelFormatInvalid;
        }
    }

    MTL::PixelFormat getEncodedPixelFormat(MTL::PixelFormat format)
    {
        switch (format)
        {
        case MTL::PixelFormatRGBA8Unorm_sRGB:
            return MTL::PixelFormatRGBA8Unorm;
        case MTL::PixelFormatBGRA8Unorm_sRGB:
            return MTL::PixelFormatBGRA8Unorm;
        default:
            return MTL::PixelFormatInvalid;
        }
    }

    void logNotYet(const char *what, uint32_t pr)
    {
        spdlog::error("Metal: {} is not supported yet: it comes with phase 6 PR {} (docs/development_plan.md).", what, pr);
    }
}
