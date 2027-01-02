#include "rhi/device.h"
#include "rhi/mipChain.h"
#if defined(RASM_VULKAN)
#include "rhi/vulkan/vulkanDevice.h"
#endif
#if defined(RASM_D3D12)
#include "rhi/d3d12/d3d12Device.h"
#endif
#if defined(RASM_METAL)
#include "rhi/metal/metalDevice.h"
#endif
#if defined(RASM_WEBGPU)
#include "rhi/webgpu/webgpuDevice.h"
#endif

#include "spdlog/spdlog.h"

#include <algorithm>
#include <iterator>

namespace rasm::rhi
{
    namespace
    {
        // Backend::DEFAULT's order: Metal first, far faster on a Mac than a Vulkan driver, which is a layer over Metal there.
        constexpr Backend DEFAULT_ORDER[] = {
#if defined(RASM_METAL)
            Backend::METAL,
#endif
#if defined(RASM_VULKAN)
            Backend::VULKAN,
#endif
#if defined(RASM_D3D12)
            Backend::DX12,
#endif
#if defined(RASM_WEBGPU)
            Backend::WEBGPU,
#endif
        };

        const char *getBackendName(Backend backend)
        {
            const char *names[] = {"Vulkan", "D3D12", "Metal", "WebGPU"};
            return names[static_cast<uint32_t>(backend)];
        }

        std::unique_ptr<Device> createBackendDevice(Backend backend, const DeviceDesc &desc)
        {
            switch (backend)
            {
            case Backend::VULKAN:
#if defined(RASM_VULKAN)
                return createVulkanDevice(desc);
#else
                spdlog::error("The backend is VULKAN (EngineConfig::preferredBackend): this RASM was built without it (-DRASM_VULKAN=OFF). Set another backend.");
                return nullptr;
#endif
            case Backend::DX12:
#if defined(RASM_D3D12)
                return createD3D12Device(desc);
#else
                spdlog::error("The backend is DX12 (EngineConfig::preferredBackend): this RASM was built without it. Build with -DRASM_D3D12=ON (Windows).");
                return nullptr;
#endif
            case Backend::METAL:
#if defined(RASM_METAL)
                return createMetalDevice(desc);
#else
                spdlog::error("The backend is METAL (EngineConfig::preferredBackend): this RASM was built without it. Build with -DRASM_METAL=ON (macOS).");
                return nullptr;
#endif
            case Backend::WEBGPU:
#if defined(RASM_WEBGPU)
                return createWebGPUDevice(desc);
#else
                spdlog::error("The backend is WEBGPU (EngineConfig::preferredBackend): this RASM was built without it. Build with -DRASM_WEBGPU=ON (Windows, macOS).");
                return nullptr;
#endif
            default:
                spdlog::error("Unknown backend {}.", static_cast<uint32_t>(backend));
                return nullptr;
            }
        }
    }

    PresentMode choosePresentMode(PresentMode asked, bool hasMailbox, bool hasImmediate)
    {
        const char *names[] = {"FIFO", "MAILBOX", "IMMEDIATE"};
        PresentMode mode = asked;
        if (mode == PresentMode::IMMEDIATE && !hasImmediate)
            mode = PresentMode::MAILBOX;
        if (mode == PresentMode::MAILBOX && !hasMailbox)
            mode = PresentMode::FIFO;
        if (mode != asked)
            spdlog::warn("The window has no {} present mode: it presents with {}.", names[static_cast<uint32_t>(asked)], names[static_cast<uint32_t>(mode)]);
        return mode;
    }

    FormatBlock getFormatBlock(Format format)
    {
        switch (format)
        {
        case Format::BC4_UNORM:
        case Format::EAC_R11_UNORM:
            return {.width = 4, .height = 4, .bytes = 8};
        case Format::BC5_UNORM:
        case Format::BC7_UNORM:
        case Format::BC7_SRGB:
        case Format::ASTC_4x4_UNORM:
        case Format::ASTC_4x4_SRGB:
        case Format::ETC2_R8G8B8A8_UNORM:
        case Format::ETC2_R8G8B8A8_SRGB:
        case Format::EAC_R11G11_UNORM:
            return {.width = 4, .height = 4, .bytes = 16};
        case Format::R8G8B8A8_UNORM:
        case Format::R8G8B8A8_SRGB:
        case Format::B8G8R8A8_SRGB:
        case Format::B8G8R8A8_UNORM:
        case Format::D24_UNORM_S8_UINT:
        case Format::D32_SFLOAT:
        case Format::U32_UINT:
        case Format::R16G16_SFLOAT:
        case Format::R32_SFLOAT:
            return {.bytes = 4};
        case Format::R8G8B8_UNORM:
            return {.bytes = 3};
        case Format::R8_UNORM:
            return {.bytes = 1};
        case Format::U16_UINT:
        case Format::R16_UNORM:
            return {.bytes = 2};
        case Format::R16G16B16A16_SFLOAT:
        case Format::R16G16B16A16_UNORM:
        case Format::R32G32_SFLOAT:
        case Format::D32_SFLOAT_S8_UINT:
            return {.bytes = 8};
        case Format::R32G32B32_SFLOAT:
            return {.bytes = 12};
        case Format::R32G32B32A32_SFLOAT:
        case Format::R32G32B32A32_UINT:
            return {.bytes = 16};
        case Format::UNKNOWN:
        default:
            return {.bytes = 0};
        }
    }

    // Only the D3D12, Metal and WebGPU backends use them: a Vulkan-only build leaves them out (their dead code moved the frame's
    // code, phase 6 PR 9's perf gate).
#if defined(RASM_D3D12) || defined(RASM_METAL) || defined(RASM_WEBGPU)
    bool isDepthFormat(Format format)
    {
        return format == Format::D24_UNORM_S8_UINT || format == Format::D32_SFLOAT || format == Format::D32_SFLOAT_S8_UINT;
    }

    bool hasStencilFormat(Format format)
    {
        return format == Format::D24_UNORM_S8_UINT || format == Format::D32_SFLOAT_S8_UINT;
    }
#endif

    // A partial block at the right or bottom edge is stored whole.
    uint64_t getTextureLevelSize(Format format, uint32_t width, uint32_t height)
    {
        const FormatBlock block = getFormatBlock(format);
        const uint64_t blocksX = (width + block.width - 1) / block.width;
        const uint64_t blocksY = (height + block.height - 1) / block.height;
        return blocksX * blocksY * block.bytes;
    }

    // Only sampled RGBA8 images get the full chain by default (RenderContext::fillTexture makes it). Render targets and
    // other formats keep one level, unless the desc asks for more; a count past the full chain is clamped to it.
    uint32_t getMipLevelCount(const TextureDesc &desc)
    {
        const uint32_t fullChain = std::min(getFullMipCount(desc.width, desc.height), MAX_TEXTURE_MIPS);
        if (desc.mipLevels > 0)
            return std::min(desc.mipLevels, fullChain);
        if (desc.usage == TextureUsage::SAMPLED &&
            (desc.format == Format::R8G8B8A8_UNORM || desc.format == Format::R8G8B8A8_SRGB ||
             desc.format == Format::B8G8R8A8_SRGB))
            return fullChain;
        return 1;
    }

    std::unique_ptr<Device> createDevice(Backend &backend, const DeviceDesc &desc)
    {
        if (backend != Backend::DEFAULT)
            return createBackendDevice(backend, desc);
        for (size_t i = 0; i < std::size(DEFAULT_ORDER); ++i)
        {
            if (auto device = createBackendDevice(DEFAULT_ORDER[i], desc))
            {
                backend = DEFAULT_ORDER[i];
                return device;
            }
            if (i + 1 < std::size(DEFAULT_ORDER))
                spdlog::warn("{} does not start on this machine: trying {}.", getBackendName(DEFAULT_ORDER[i]), getBackendName(DEFAULT_ORDER[i + 1]));
        }
        return nullptr;
    }
}
