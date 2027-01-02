#include "rhi/d3d12/d3d12Device.h"
#include "rhi/d3d12/d3d12CommandBuffer.h"
#include "rhi/d3d12/d3d12Swapchain.h"
#include "rhi/d3d12/d3d12Utils.h"

#include "spdlog/spdlog.h"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace rasm::rhi
{
    namespace
    {
        // The shader-visible heaps: the CBV/SRV/UAV one holds the bindless textures' slots, the storage images and each
        // buffer's two views (d3d12Types.h), about 97,000 buffers; a sampler heap holds at most 2048 samplers. The CPU
        // heaps hold the attachments' views.
        constexpr uint32_t RESOURCE_HEAP_CAPACITY = 1u << 18;
        // A raw view counts 4-byte words, at most 2^27 of them.
        constexpr uint64_t MAX_VIEWED_BUFFER_BYTES = uint64_t{4} << D3D12_REQ_BUFFER_RESOURCE_TEXEL_COUNT_2_TO_EXP;
        constexpr uint32_t SAMPLER_HEAP_CAPACITY = D3D12_MAX_SHADER_VISIBLE_SAMPLER_HEAP_SIZE;
        constexpr uint32_t RTV_HEAP_CAPACITY = 4096;
        constexpr uint32_t DSV_HEAP_CAPACITY = 4096;
        // The environment variable that picks WARP, Microsoft's CPU rasterizer, in place of a GPU: a path to a
        // d3d10warp.dll (the Microsoft.Direct3D.WARP NuGet package's), which is loaded first, or any other value for the
        // WARP that Windows has.
        constexpr const wchar_t *WARP_VARIABLE = L"RASM_D3D12_WARP";
        // The environment variable that makes enableValidation's GPU-based part lighter: at "states" it checks the resources'
        // states and layouts alone, at 0 it is off and the debug layer stays. With all its checks in the shaders, WARP loses the
        // device on a heavy frame (B71).
        constexpr const wchar_t *GPU_VALIDATION_VARIABLE = L"RASM_D3D12_GPU_VALIDATION";

        // The formats of a texture's resource and its views. A sampled depth is made typeless, so it can have its depth
        // view and a view that samples the depth as a color; so is an sRGB texture with an encoded view, for its sRGB and
        // UNORM views.
        struct TextureFormats
        {
            DXGI_FORMAT resource = DXGI_FORMAT_UNKNOWN;
            DXGI_FORMAT view = DXGI_FORMAT_UNKNOWN;
            DXGI_FORMAT sampled = DXGI_FORMAT_UNKNOWN;
        };

        std::wstring getEnvironment(const wchar_t *name)
        {
            std::wstring value(GetEnvironmentVariableW(name, nullptr, 0), L' ');
            if (value.empty())
                return value;
            value.resize(GetEnvironmentVariableW(name, value.data(), static_cast<DWORD>(value.size())));
            return value;
        }

        // The folder of the module RASM is linked into: the executable, or the C API's DLL under a binding.
        std::filesystem::path getModuleFolder()
        {
            HMODULE module = nullptr;
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&getModuleFolder), &module);
            std::wstring path(MAX_PATH, L'\0');
            for (;;)
            {
                const DWORD length = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
                if (length < path.size())
                {
                    path.resize(length);
                    break;
                }
                path.resize(path.size() * 2);
            }
            return std::filesystem::path(path).parent_path();
        }

        std::wstring toWide(const std::string &text)
        {
            return {text.begin(), text.end()};
        }

        D3D12_TEXTURE_ADDRESS_MODE toAddressMode(AddressMode mode)
        {
            switch (mode)
            {
            case AddressMode::MIRRORED_REPEAT:
                return D3D12_TEXTURE_ADDRESS_MODE_MIRROR;
            case AddressMode::CLAMP_TO_EDGE:
                return D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            default:
                return D3D12_TEXTURE_ADDRESS_MODE_WRAP;
            }
        }

        D3D12_FILTER_TYPE toFilterType(Filter filter)
        {
            return filter == Filter::NEAREST ? D3D12_FILTER_TYPE_POINT : D3D12_FILTER_TYPE_LINEAR;
        }

        D3D_PRIMITIVE_TOPOLOGY toTopology(PrimitiveTopology topology)
        {
            switch (topology)
            {
            case PrimitiveTopology::LINE_LIST:
                return D3D_PRIMITIVE_TOPOLOGY_LINELIST;
            case PrimitiveTopology::POINT_LIST:
                return D3D_PRIMITIVE_TOPOLOGY_POINTLIST;
            case PrimitiveTopology::TRIANGLE_STRIP:
                return D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP;
            case PrimitiveTopology::LINE_STRIP:
                return D3D_PRIMITIVE_TOPOLOGY_LINESTRIP;
            default:
                return D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
            }
        }

        D3D12_PRIMITIVE_TOPOLOGY_TYPE toTopologyType(PrimitiveTopology topology)
        {
            switch (topology)
            {
            case PrimitiveTopology::LINE_LIST:
            case PrimitiveTopology::LINE_STRIP:
                return D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
            case PrimitiveTopology::POINT_LIST:
                return D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
            default:
                return D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            }
        }

        // Vulkan's blend modes (VulkanDevice::createRasterPipeline): premultiplied alpha keeps (1 - alpha) of the target,
        // additive all of it; WEIGHTED, WEIGHTED_MOTION and ADDITIVE_COLOR blend their colors differently.
        D3D12_BLEND_DESC toBlendDesc(const PipelineDesc &desc)
        {
            D3D12_BLEND_DESC blendDesc = {.AlphaToCoverageEnable = desc.alphaToCoverage ? TRUE : FALSE, .IndependentBlendEnable = TRUE};
            const bool blend = desc.blendMode != BlendMode::NONE;
            for (uint32_t i = 0; i < MAX_COLOR_ATTACHMENTS; ++i)
            {
                bool additive = desc.blendMode == BlendMode::ADDITIVE;
                if (desc.blendMode == BlendMode::WEIGHTED || desc.blendMode == BlendMode::WEIGHTED_MOTION)
                    additive = i != 1;
                if (desc.blendMode == BlendMode::ADDITIVE_COLOR)
                    additive = i == 0;
                const bool additiveColor = additive || (desc.blendMode == BlendMode::WEIGHTED_MOTION && i == 1);
                blendDesc.RenderTarget[i] = {.BlendEnable = blend ? TRUE : FALSE,
                                             .LogicOpEnable = FALSE,
                                             .SrcBlend = D3D12_BLEND_ONE,
                                             .DestBlend = additiveColor ? D3D12_BLEND_ONE : D3D12_BLEND_INV_SRC_ALPHA,
                                             .BlendOp = D3D12_BLEND_OP_ADD,
                                             .SrcBlendAlpha = D3D12_BLEND_ONE,
                                             .DestBlendAlpha = blend ? (additive ? D3D12_BLEND_ONE : D3D12_BLEND_INV_SRC_ALPHA) : D3D12_BLEND_ZERO,
                                             .BlendOpAlpha = D3D12_BLEND_OP_ADD,
                                             .LogicOp = D3D12_LOGIC_OP_NOOP,
                                             .RenderTargetWriteMask = static_cast<UINT8>(D3D12_COLOR_WRITE_ENABLE_ALL)};
            }
            return blendDesc;
        }

        bool isColorAttachment(TextureUsage usage)
        {
            return usage == TextureUsage::COLOR_ATTACHMENT || usage == TextureUsage::SAMPLED_COLOR_ATTACHMENT;
        }

        TextureFormats getTextureFormats(const TextureDesc &desc)
        {
            const DXGI_FORMAT view = toDxgiFormat(desc.format);
            TextureFormats formats = {.resource = view, .view = view, .sampled = view};
            if (isDepthFormat(desc.format))
            {
                formats.sampled = DXGI_FORMAT_UNKNOWN;
                if (desc.usage != TextureUsage::SAMPLED_DEPTH_ATTACHMENT)
                    return formats;
                if (view == DXGI_FORMAT_D32_FLOAT)
                    formats = {.resource = DXGI_FORMAT_R32_TYPELESS, .view = view, .sampled = DXGI_FORMAT_R32_FLOAT};
                else if (view == DXGI_FORMAT_D24_UNORM_S8_UINT)
                    formats = {.resource = DXGI_FORMAT_R24G8_TYPELESS, .view = view, .sampled = DXGI_FORMAT_R24_UNORM_X8_TYPELESS};
                else if (view == DXGI_FORMAT_D32_FLOAT_S8X24_UINT)
                    formats = {.resource = DXGI_FORMAT_R32G8X24_TYPELESS, .view = view, .sampled = DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS};
            }
            else if (desc.encodedView && desc.format == Format::R8G8B8A8_SRGB && !desc.cube)
            {
                formats.resource = DXGI_FORMAT_R8G8B8A8_TYPELESS;
            }
            return formats;
        }

        // A depth texture that is never sampled denies shader views, which lets the GPU keep it compressed.
        D3D12_RESOURCE_FLAGS getTextureFlags(const TextureDesc &desc)
        {
            if (isDepthFormat(desc.format))
                return D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL | (desc.usage == TextureUsage::SAMPLED_DEPTH_ATTACHMENT ? D3D12_RESOURCE_FLAG_NONE : D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE);
            if (isColorAttachment(desc.usage))
                return D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            if (desc.usage == TextureUsage::STORAGE || desc.usage == TextureUsage::SAMPLED_STORAGE)
                return D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            return D3D12_RESOURCE_FLAG_NONE;
        }

        D3D12_RESOURCE_DESC1 getTextureResourceDesc(const TextureDesc &desc, DXGI_FORMAT format)
        {
            return {.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D,
                    .Width = desc.width,
                    .Height = desc.height,
                    .DepthOrArraySize = static_cast<UINT16>(desc.cube ? CUBE_FACES : 1),
                    .MipLevels = static_cast<UINT16>(getMipLevelCount(desc)),
                    .Format = format,
                    .SampleDesc = {.Count = std::max(desc.samples, 1u)},
                    .Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN,
                    .Flags = getTextureFlags(desc)};
        }

        // Vulkan's pipeline state (VulkanDevice::createRasterPipeline): no vertex input (the shaders pull their vertices),
        // reversed-Z (GREATER_EQUAL), counter-clockwise front faces in the Y-up clip space. No shaders and no cull mode.
        D3D12_GRAPHICS_PIPELINE_STATE_DESC getGraphicsStateDesc(const PipelineDesc &desc, ID3D12RootSignature *rootSignature)
        {
            const bool hasDepth = desc.depthStencilAttachmentFormat != Format::UNKNOWN;
            D3D12_GRAPHICS_PIPELINE_STATE_DESC stateDesc = {
                .pRootSignature = rootSignature,
                .BlendState = toBlendDesc(desc),
                .SampleMask = UINT_MAX,
                .RasterizerState = {.FillMode = D3D12_FILL_MODE_SOLID,
                                    .CullMode = D3D12_CULL_MODE_NONE,
                                    .FrontCounterClockwise = TRUE,
                                    .DepthClipEnable = TRUE},
                .DepthStencilState = {.DepthEnable = hasDepth && desc.depthTest ? TRUE : FALSE,
                                      .DepthWriteMask = hasDepth && desc.depthWrite ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO,
                                      .DepthFunc = D3D12_COMPARISON_FUNC_GREATER_EQUAL},
                .IBStripCutValue = D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED,
                .PrimitiveTopologyType = toTopologyType(desc.topology),
                .NumRenderTargets = colorAttachmentCount(desc.colorAttachmentFormats),
                .DSVFormat = toDxgiFormat(desc.depthStencilAttachmentFormat),
                .SampleDesc = {.Count = std::max(desc.samples, 1u)}};
            for (uint32_t i = 0; i < stateDesc.NumRenderTargets; ++i)
                stateDesc.RTVFormats[i] = toDxgiFormat(desc.colorAttachmentFormats[i]);
            return stateDesc;
        }

        D3D12_SHADER_BYTECODE toBytecode(const Shader *shader)
        {
            if (shader == nullptr)
                return {};
            return {.pShaderBytecode = shader->desc.code.data(), .BytecodeLength = shader->desc.code.size()};
        }

        // D3D12 may make an oversized texture instead of failing, so it is checked here. A cube's faces are square, and a
        // block-compressed texture's first mip is whole blocks unless the device takes partial ones.
        bool fitsDevice(const TextureDesc &desc, bool unalignedBlocks)
        {
            const FormatBlock block = getFormatBlock(desc.format);
            if (!unalignedBlocks && (desc.width % block.width != 0 || desc.height % block.height != 0))
            {
                spdlog::error("Texture '{}' is {}x{}, and this D3D12 device takes a block-compressed texture only in whole {}x{} blocks "
                              "(D3D12_FEATURE_DATA_D3D12_OPTIONS8::UnalignedBlockTexturesSupported).",
                              desc.name, desc.width, desc.height, block.width, block.height);
                return false;
            }
            if (desc.cube && desc.width != desc.height)
            {
                spdlog::error("Cube texture '{}' is {}x{}, and a cube's faces must be square.", desc.name, desc.width, desc.height);
                return false;
            }
            const uint32_t maxExtent = desc.cube ? D3D12_REQ_TEXTURECUBE_DIMENSION : D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION;
            if (desc.width > 0 && desc.height > 0 && desc.width <= maxExtent && desc.height <= maxExtent)
                return true;
            spdlog::error("Texture '{}' is {}x{}, the device limit is {}.", desc.name, desc.width, desc.height, maxExtent);
            return false;
        }
    }

    std::unique_ptr<Device> createD3D12Device(const DeviceDesc &desc)
    {
        auto device = std::make_unique<D3D12Device>();
        if (!device->initialize(desc))
            return nullptr;
        return device;
    }

    // Everything that holds the device goes before it, so a reference left at the end is a leak, which validation reports.
    D3D12Device::~D3D12Device()
    {
        if (device)
            waitIdle();
        if (infoQueue && messageCookie != 0)
            infoQueue->UnregisterMessageCallback(messageCookie);
        idleFence.Reset();
        graphicsQueue.reset();
        computeQueue.reset();
        copyQueue.reset();
        pipelineCache.save();
        drawSignature.Reset();
        dispatchSignature.Reset();
        meshSignature.Reset();
        otherDrawSignatures.clear();
        hostWritePool.Reset();
        hostReadPool.Reset();
        zeroConstants.Reset();
        rootSignature.Reset();
        resourceHeap.destroy();
        samplerHeap.destroy();
        rtvHeap.destroy();
        dsvHeap.destroy();
        allocator.Reset();
        infoQueue.Reset();
        if (device)
        {
            const ULONG remaining = device.Detach()->Release();
            if (remaining != 0 && validation)
                spdlog::error("D3D12: {} references to the device are left when it is destroyed: a D3D12 object leaked.", remaining);
        }
        adapter.Reset();
        dxgiFactory.Reset();
        deviceFactory.Reset();
        if (warpLibrary != nullptr)
            FreeLibrary(warpLibrary);
    }

    bool D3D12Device::initialize(const DeviceDesc &desc)
    {
        validation = desc.enableValidation;
        if (desc.window != nullptr)
            window = *desc.window;
        if (!createFactory(desc))
            return false;

        // WARP when the environment asks for it, otherwise the first GPU, fastest first, that has what RASM needs.
        const std::wstring warp = getEnvironment(WARP_VARIABLE);
        if (!warp.empty())
        {
            std::error_code error;
            if (std::filesystem::is_regular_file(warp, error))
            {
                // Loaded by its path before the device is made, so D3D12 finds it loaded instead of the system's.
                warpLibrary = LoadLibraryW(warp.c_str());
                if (warpLibrary == nullptr)
                {
                    spdlog::error("D3D12: RASM_D3D12_WARP names {}, which does not load (error {}).", toUtf8(warp.c_str()), GetLastError());
                    return false;
                }
            }
            const HRESULT result = dxgiFactory->EnumWarpAdapter(IID_PPV_ARGS(&adapter));
            if (FAILED(result))
            {
                spdlog::error("D3D12: no WARP adapter (RASM_D3D12_WARP): {}.", toHresultString(result));
                return false;
            }
            std::string reason;
            if (!createDeviceOnAdapter(reason))
            {
                spdlog::error("D3D12: {} Set RASM_D3D12_WARP to the d3d10warp.dll of the Microsoft.Direct3D.WARP NuGet package, 1.0.11 or newer.", reason);
                return false;
            }
        }
        else
        {
            // A GPU passed over is no error when a later one works.
            std::string reasons;
            for (UINT i = 0; !device; ++i)
            {
                ComPtr<IDXGIAdapter1> candidate;
                if (FAILED(dxgiFactory->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&candidate))))
                    break;
                DXGI_ADAPTER_DESC1 adapterDesc = {};
                candidate->GetDesc1(&adapterDesc);
                if ((adapterDesc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0)
                    continue;
                adapter = candidate;
                std::string reason;
                if (!createDeviceOnAdapter(reason))
                {
                    adapter.Reset();
                    reasons += " " + reason;
                }
            }
            if (!device)
            {
                spdlog::error("D3D12: no GPU can run RASM's D3D12 backend.{} Update the driver, use another backend, such as Vulkan, or set RASM_D3D12_WARP to run on WARP.",
                              reasons.empty() ? std::string(" There is none.") : reasons);
                return false;
            }
            if (!reasons.empty())
                spdlog::info("D3D12: passed over:{}", reasons);
        }

        if (validation && SUCCEEDED(device.As(&infoQueue)))
        {
            const HRESULT result = infoQueue->RegisterMessageCallback(onDebugMessage, D3D12_MESSAGE_CALLBACK_FLAG_NONE, this, &messageCookie);
            if (FAILED(result))
                spdlog::warn("D3D12: the debug layer's messages can't be read ({}); they go to the debugger only.", toHresultString(result));
        }

        if (!createQueues(desc))
            return false;
        HRESULT result = device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&idleFence));
        if (FAILED(result))
        {
            spdlog::error("D3D12: failed to create a fence: {}.", toHresultString(result));
            return false;
        }

        const D3D12MA::ALLOCATOR_DESC allocatorDesc = {.Flags = static_cast<D3D12MA::ALLOCATOR_FLAGS>(D3D12MA_RECOMMENDED_ALLOCATOR_FLAGS), .pDevice = device.Get(), .pAdapter = adapter.Get()};
        result = D3D12MA::CreateAllocator(&allocatorDesc, &allocator);
        if (FAILED(result))
        {
            spdlog::error("D3D12: failed to create the memory allocator: {}.", toHresultString(result));
            return false;
        }

        if (!resourceHeap.initialize(device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, RESOURCE_HEAP_CAPACITY, true, "Resource Heap", BUFFER_VIEW_HEAP_BASE, 2) ||
            !samplerHeap.initialize(device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, SAMPLER_HEAP_CAPACITY, true, "Sampler Heap") ||
            !rtvHeap.initialize(device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_RTV, RTV_HEAP_CAPACITY, false, "Render Target Views") ||
            !dsvHeap.initialize(device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_DSV, DSV_HEAP_CAPACITY, false, "Depth Stencil Views"))
            return false;
        viewAddresses = std::make_unique<std::atomic<uint64_t>[]>((RESOURCE_HEAP_CAPACITY - BUFFER_VIEW_HEAP_BASE) / 2);
        ComPtr<ID3DBlob> rootSignatureBlob;
        if (!createRootSignature(rootSignatureBlob) || !createPools() || !createZeroConstants())
            return false;

        // Copies between buffers and textures put each row at a multiple of 256 bytes, from an offset that is a multiple
        // of 512. An indexed indirect draw's record is Vulkan's: ExecuteIndirect counts the draw's index in its call up
        // itself (an incrementing constant), so the record holds no root constants.
        facts = {.copyOffsetAlignment = D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT,
                 .copyRowAlignment = D3D12_TEXTURE_DATA_PITCH_ALIGNMENT,
                 .indirectDrawStride = static_cast<uint32_t>(sizeof(D3D12_DRAW_INDEXED_ARGUMENTS)),
                 .maxStorageBufferBytes = MAX_VIEWED_BUFFER_BYTES};
        drawSignature = createDrawSignature(facts.indirectDrawStride);
        const D3D12_INDIRECT_ARGUMENT_DESC dispatch = {.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH};
        const D3D12_COMMAND_SIGNATURE_DESC dispatchDesc = {.ByteStride = sizeof(D3D12_DISPATCH_ARGUMENTS), .NumArgumentDescs = 1, .pArgumentDescs = &dispatch};
        result = device->CreateCommandSignature(&dispatchDesc, nullptr, IID_PPV_ARGS(&dispatchSignature));
        // A task draw's three group counts, Vulkan's VkDrawMeshTasksIndirectCommandEXT.
        if (SUCCEEDED(result) && meshShaders)
        {
            const D3D12_INDIRECT_ARGUMENT_DESC mesh = {.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH_MESH};
            const D3D12_COMMAND_SIGNATURE_DESC meshDesc = {.ByteStride = sizeof(D3D12_DISPATCH_MESH_ARGUMENTS), .NumArgumentDescs = 1, .pArgumentDescs = &mesh};
            result = device->CreateCommandSignature(&meshDesc, nullptr, IID_PPV_ARGS(&meshSignature));
        }
        if (!drawSignature || FAILED(result))
        {
            spdlog::error("D3D12: failed to create the indirect command signatures: {}.", toHresultString(result));
            return false;
        }
        pipelineCache.load(device.Get(), adapter.Get(), rootSignatureBlob.Get(), desc.cacheDir);
        for (const uint32_t samples : {2u, 4u, 8u})
        {
            bool supported = true;
            for (const DXGI_FORMAT format : {DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_D32_FLOAT})
            {
                D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS levels = {.Format = format, .SampleCount = samples};
                supported = supported && SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &levels, sizeof(levels))) && levels.NumQualityLevels > 0;
            }
            if (supported)
                sampleCounts |= samples;
        }
        return true;
    }

    // The direct queue, and the ones asked for: a compute queue for async compute and a copy queue (the GPU's copy
    // engine) for the loads' uploads, as Vulkan takes them. Every D3D12 device has both kinds. The compute queue is kept
    // only when its ticks are the direct queue's, as the frame's timers on it are read with the direct queue's period
    // (Vulkan takes it only with the same valid bits). The copy queue has no timestamps here: they need a query heap of
    // their own (D3D12_QUERY_HEAP_TYPE_COPY_QUEUE_TIMESTAMP).
    bool D3D12Device::createQueues(const DeviceDesc &desc)
    {
        const D3D12_COMMAND_LIST_TYPE types[3] = {D3D12_COMMAND_LIST_TYPE_DIRECT, D3D12_COMMAND_LIST_TYPE_COMPUTE, D3D12_COMMAND_LIST_TYPE_COPY};
        const wchar_t *names[3] = {L"Graphics Queue", L"Compute Queue", L"Copy Queue"};
        const bool wanted[3] = {true, desc.asyncCompute, desc.transferQueue};
        std::unique_ptr<D3D12Queue> *queues[3] = {&graphicsQueue, &computeQueue, &copyQueue};
        UINT64 frequencies[3] = {};
        for (uint32_t i = 0; i < 3; ++i)
        {
            if (!wanted[i])
                continue;
            const D3D12_COMMAND_QUEUE_DESC queueDesc = {.Type = types[i], .Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL};
            ComPtr<ID3D12CommandQueue> queue;
            const HRESULT result = device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&queue));
            if (FAILED(result))
            {
                // Only the direct queue is needed: the others' work goes to it.
                spdlog::log(i == 0 ? spdlog::level::err : spdlog::level::warn, "D3D12: failed to create the {}: {}.", toUtf8(names[i]), toHresultString(result));
                if (i == 0)
                    return false;
                continue;
            }
            queue->SetName(names[i]);
            if (i < 2 && FAILED(queue->GetTimestampFrequency(&frequencies[i])))
                frequencies[i] = 0;
            *queues[i] = std::make_unique<D3D12Queue>(*this, queue);
        }
        if (frequencies[0] > 0)
            nanosecondsPerTick = 1.0e9 / static_cast<double>(frequencies[0]);
        if (computeQueue && frequencies[1] != frequencies[0])
        {
            spdlog::info("D3D12: the compute queue's timestamps tick at another rate than the graphics queue's; compute passes run on the graphics queue.");
            computeQueue.reset();
        }
        if (computeQueue)
            spdlog::info("D3D12: async compute on a compute queue.");
        if (copyQueue)
            spdlog::info("D3D12: load uploads on the copy queue.");
        return true;
    }

    // Agility's D3D12Core.dll comes from the D3D12 folder beside the module, through a device factory: no executable has
    // to export D3D12SDKVersion. The debug layer and GPU-based validation are the factory's, set before the device.
    bool D3D12Device::createFactory(const DeviceDesc &desc)
    {
        const std::filesystem::path folder = getModuleFolder() / "D3D12";
        const std::string folderText = toUtf8(folder.c_str());
        std::error_code error;
        if (!std::filesystem::is_regular_file(folder / "D3D12Core.dll", error))
        {
            spdlog::error("D3D12: no D3D12Core.dll in {}. The D3D12 backend loads the Agility SDK {} from there; a RASM_D3D12 build copies it beside each "
                          "executable (rasm_copy_runtime_dlls), and an application copies it from the directx12-agility package.",
                          folderText, D3D12_SDK_VERSION);
            return false;
        }
        // The factory takes the folder in the ANSI code page, which may lack a character of it.
        const std::wstring wideFolder = folder.wstring() + L"\\";
        BOOL lossy = FALSE;
        std::string path(static_cast<size_t>(WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, wideFolder.c_str(), -1, nullptr, 0, nullptr, &lossy)), '\0');
        if (path.empty() || lossy || WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, wideFolder.c_str(), -1, path.data(), static_cast<int>(path.size()), nullptr, &lossy) == 0 || lossy)
        {
            spdlog::error("D3D12: the folder {} has a character outside this Windows' code page, so the Agility SDK can't be loaded from it.", folderText);
            return false;
        }
        ComPtr<ID3D12SDKConfiguration1> configuration;
        HRESULT result = D3D12GetInterface(CLSID_D3D12SDKConfiguration, IID_PPV_ARGS(&configuration));
        if (FAILED(result))
        {
            spdlog::error("D3D12: this Windows can't load an Agility SDK by itself (D3D12GetInterface: {}). RASM's D3D12 backend needs Windows 11, or Windows 10 "
                          "with its 2023 updates.",
                          toHresultString(result));
            return false;
        }
        result = configuration->CreateDeviceFactory(D3D12_SDK_VERSION, path.c_str(), IID_PPV_ARGS(&deviceFactory));
        if (FAILED(result))
        {
            spdlog::error("D3D12: the Agility SDK {} in {} does not load: {}.", D3D12_SDK_VERSION, folderText, toHresultString(result));
            return false;
        }
        // Each device of RASM's is its own, never the adapter's shared one: two render contexts at once get two devices.
        deviceFactory->SetFlags(D3D12_DEVICE_FACTORY_FLAG_DISALLOW_STORING_NEW_DEVICE_AS_SINGLETON);

        if (desc.enableValidation)
        {
            ComPtr<ID3D12Debug1> debug;
            if (SUCCEEDED(deviceFactory->GetConfigurationInterface(CLSID_D3D12Debug, IID_PPV_ARGS(&debug))))
            {
                debug->EnableDebugLayer();
                debug->SetEnableGPUBasedValidation(getEnvironment(GPU_VALIDATION_VARIABLE) != L"0");
            }
            else
            {
                validation = false;
                spdlog::warn("D3D12: the debug layer (d3d12SDKLayers.dll in {}) is missing, validation is off.", folderText);
            }
        }

        // DXGI's own debug layer needs Windows' Graphics Tools; without them the factory is made without it.
        result = E_FAIL;
        if (validation)
            result = CreateDXGIFactory2(DXGI_CREATE_FACTORY_DEBUG, IID_PPV_ARGS(&dxgiFactory));
        if (FAILED(result))
            result = CreateDXGIFactory2(0, IID_PPV_ARGS(&dxgiFactory));
        if (FAILED(result))
        {
            spdlog::error("D3D12: failed to create the DXGI factory: {}.", toHresultString(result));
            return false;
        }
        return true;
    }

    // RASM's shaders are DXIL of shader model 6.6 that index the descriptor heaps directly (resource binding tier 3), and
    // its barriers are enhanced barriers. A GPU without one of them is named with what it lacks.
    bool D3D12Device::createDeviceOnAdapter(std::string &reason)
    {
        DXGI_ADAPTER_DESC1 adapterDesc = {};
        adapter->GetDesc1(&adapterDesc);
        const std::string name = toUtf8(adapterDesc.Description);
        HRESULT result = deviceFactory->CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&device));
        if (FAILED(result))
        {
            reason = "'" + name + "' makes no feature level 12.0 device with the Agility SDK: " + toHresultString(result) + ".";
            return false;
        }
        const std::wstring gpuValidation = getEnvironment(GPU_VALIDATION_VARIABLE);
        ComPtr<ID3D12DebugDevice1> debugDevice;
        if (validation && gpuValidation == L"states" && SUCCEEDED(device.As(&debugDevice)))
        {
            const D3D12_DEBUG_DEVICE_GPU_BASED_VALIDATION_SETTINGS settings = {.MaxMessagesPerCommandList = 256,
                                                                               .DefaultShaderPatchMode = D3D12_GPU_BASED_VALIDATION_SHADER_PATCH_MODE_STATE_TRACKING_ONLY,
                                                                               .PipelineStateCreateFlags = D3D12_GPU_BASED_VALIDATION_PIPELINE_STATE_CREATE_FLAG_NONE};
            result = debugDevice->SetDebugParameter(D3D12_DEBUG_DEVICE_PARAMETER_GPU_BASED_VALIDATION_SETTINGS, &settings, sizeof(settings));
            if (FAILED(result))
                spdlog::warn("D3D12: GPU-based validation keeps all its checks: {}.", toHresultString(result));
        }

        D3D12_FEATURE_DATA_SHADER_MODEL shaderModel = {.HighestShaderModel = D3D_SHADER_MODEL_6_6};
        D3D12_FEATURE_DATA_D3D12_OPTIONS options = {};
        D3D12_FEATURE_DATA_D3D12_OPTIONS12 options12 = {};
        D3D12_FEATURE_DATA_D3D12_OPTIONS13 options13 = {};
        D3D12_FEATURE_DATA_D3D12_OPTIONS8 options8 = {};
        D3D12_FEATURE_DATA_D3D12_OPTIONS16 options16 = {};
        D3D12_FEATURE_DATA_D3D12_OPTIONS21 options21 = {};
        D3D12_FEATURE_DATA_D3D12_OPTIONS1 options1 = {};
        D3D12_FEATURE_DATA_D3D12_OPTIONS7 options7 = {};
        D3D12_FEATURE_DATA_D3D12_OPTIONS11 options11 = {};
        const bool sm66 = SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &shaderModel, sizeof(shaderModel))) && shaderModel.HighestShaderModel >= D3D_SHADER_MODEL_6_6;
        const bool tier3 = SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &options, sizeof(options))) && options.ResourceBindingTier >= D3D12_RESOURCE_BINDING_TIER_3;
        const bool enhancedBarriers = SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS12, &options12, sizeof(options12))) && options12.EnhancedBarriersSupported;
        // ExecuteIndirect tier 1.1 counts each draw's index in its call (D3D12_INDIRECT_ARGUMENT_TYPE_INCREMENTING_CONSTANT).
        const bool indirectTier = SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS21, &options21, sizeof(options21))) &&
                                  options21.ExecuteIndirectTier >= D3D12_EXECUTE_INDIRECT_TIER_1_1;
        unrestrictedCopyPitch = SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS13, &options13, sizeof(options13))) && options13.UnrestrictedBufferTextureCopyPitchSupported;
        heapTier2 = options.ResourceHeapTier >= D3D12_RESOURCE_HEAP_TIER_2;
        unalignedBlockTextures = SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS8, &options8, sizeof(options8))) && options8.UnalignedBlockTexturesSupported;
        // Video memory the CPU writes through the bus (resizable BAR): where the host's buffers go when it is there (P38).
        gpuUploadHeap = SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS16, &options16, sizeof(options16))) && options16.GPUUploadHeapSupported;
        // Amplification and mesh shaders (SM 6.5), drawn by ExecuteIndirect's DispatchMesh: the meshlets' mesh-shader path.
        meshShaders = SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS7, &options7, sizeof(options7))) && options7.MeshShaderTier >= D3D12_MESH_SHADER_TIER_1;
        // InterlockedMax64 on a buffer the shader takes from the heap (ResourceDescriptorHeap): the compute point rasterizer.
        int64Atomics = SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS1, &options1, sizeof(options1))) && options1.Int64ShaderOps &&
                       SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS11, &options11, sizeof(options11))) && options11.AtomicInt64OnDescriptorHeapResourceSupported;
        if (!sm66 || !tier3 || !enhancedBarriers || !indirectTier)
        {
            reason = "'" + name + "' lacks what RASM's D3D12 backend needs: shader model 6.6 (" + (sm66 ? "yes" : "no") + "), resource binding tier 3 (" +
                     (tier3 ? "yes" : "no") + "), enhanced barriers (" + (enhancedBarriers ? "yes" : "no") + ") and ExecuteIndirect tier 1.1 (" +
                     (indirectTier ? "yes" : "no") + ").";
            device.Reset();
            return false;
        }
        // WARP is named with its file, so a run shows whether it took the NuGet package's or the system's.
        std::string warpFile;
        if ((adapterDesc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0)
        {
            wchar_t path[MAX_PATH] = {};
            const HMODULE warpModule = GetModuleHandleW(L"d3d10warp.dll");
            if (warpModule != nullptr && GetModuleFileNameW(warpModule, path, MAX_PATH) > 0)
                warpFile = ", " + toUtf8(path);
        }
        spdlog::info("D3D12 adapter: {}{} (Agility SDK {}, unrestricted copy pitch {}, GPU upload heap {}, mesh shaders {}, 64-bit atomics {}, validation {}).", name,
                     warpFile, D3D12_SDK_VERSION, unrestrictedCopyPitch ? "yes" : "no", gpuUploadHeap ? "yes" : "no", meshShaders ? "yes" : "no", int64Atomics ? "yes" : "no",
                     !validation ? "off" : gpuValidation == L"0"    ? "debug layer only"
                                       : gpuValidation == L"states" ? "debug layer and GPU-based, states only"
                                                                    : "debug layer and GPU-based");
        device->SetName(L"RASM Device");
        return true;
    }

    // The one root signature every pipeline shares (development plan, phase 6, "Binding"): 4 root constants for the 16
    // bytes of push constants (b0, which Slang gives [[vk::push_constant]] on DXIL), 2 for the ExecuteIndirect
    // command's draw constants (b1), the scene data's constant buffer (b2), and both heaps indexed directly by the
    // shaders.
    bool D3D12Device::createRootSignature(ComPtr<ID3DBlob> &blob)
    {
        const D3D12_ROOT_PARAMETER1 parameters[3] = {
            {.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS,
             .Constants = {.ShaderRegister = 0, .RegisterSpace = 0, .Num32BitValues = PUSH_CONSTANTS_SIZE / 4},
             .ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL},
            {.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS,
             .Constants = {.ShaderRegister = 1, .RegisterSpace = 0, .Num32BitValues = DRAW_CONSTANTS_WORDS},
             .ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL},
            {.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV,
             .Descriptor = {.ShaderRegister = 2, .RegisterSpace = 0, .Flags = D3D12_ROOT_DESCRIPTOR_FLAG_NONE},
             .ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL},
        };
        D3D12_VERSIONED_ROOT_SIGNATURE_DESC desc = {.Version = D3D_ROOT_SIGNATURE_VERSION_1_1};
        desc.Desc_1_1 = {.NumParameters = 3,
                         .pParameters = parameters,
                         .Flags = D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED | D3D12_ROOT_SIGNATURE_FLAG_SAMPLER_HEAP_DIRECTLY_INDEXED};
        ComPtr<ID3D12DeviceConfiguration> configuration;
        ComPtr<ID3DBlob> errors;
        HRESULT result = device.As(&configuration);
        if (SUCCEEDED(result))
            result = configuration->SerializeVersionedRootSignature(&desc, &blob, &errors);
        if (SUCCEEDED(result))
            result = device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&rootSignature));
        if (FAILED(result))
        {
            spdlog::error("D3D12: failed to create the root signature: {}{}.", toHresultString(result),
                          errors ? std::string(": ") + static_cast<const char *>(errors->GetBufferPointer()) : std::string());
            return false;
        }
        rootSignature->SetName(L"RASM Root Signature");
        return true;
    }

    // Shaders write the host's buffers too (a readback that a compute pass fills, a pick's results), so they are in
    // custom heaps, which allow unordered access: write-combined system memory for what the CPU writes and for counters
    // the GPU's atomics add to (BufferDesc::gpuAtomics, where those atomics are fast), cached for what the CPU reads, as
    // the upload and readback heaps are. A device with a GPU upload heap puts what the CPU writes there instead
    // (createBuffer).
    bool D3D12Device::createPools()
    {
        for (const bool read : {false, true})
        {
            D3D12MA::POOL_DESC poolDesc = {};
            poolDesc.HeapProperties = {.Type = D3D12_HEAP_TYPE_CUSTOM,
                                       .CPUPageProperty = read ? D3D12_CPU_PAGE_PROPERTY_WRITE_BACK : D3D12_CPU_PAGE_PROPERTY_WRITE_COMBINE,
                                       .MemoryPoolPreference = D3D12_MEMORY_POOL_L0};
            poolDesc.HeapFlags = D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS;
            const HRESULT result = allocator->CreatePool(&poolDesc, read ? &hostReadPool : &hostWritePool);
            if (FAILED(result))
            {
                spdlog::error("D3D12: failed to create the memory pool of host-{} buffers: {}.", read ? "readable" : "visible", toHresultString(result));
                return false;
            }
        }
        return true;
    }

    // What b2 holds until push constants name a scene data (D3D12CommandBuffer::begin, pushConstants): zeros, as a
    // committed resource starts, so a shader that reads (*scene) with no scene reads zeros, never an unbound root view.
    bool D3D12Device::createZeroConstants()
    {
        // Not through D3D12MA, whose default pools skip the zeroing (D3D12MA_RECOMMENDED_ALLOCATOR_FLAGS).
        const D3D12_HEAP_PROPERTIES heap = {.Type = D3D12_HEAP_TYPE_DEFAULT};
        const D3D12_RESOURCE_DESC1 resourceDesc = {.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER,
                                                   .Width = ZERO_CONSTANTS_BYTES,
                                                   .Height = 1,
                                                   .DepthOrArraySize = 1,
                                                   .MipLevels = 1,
                                                   .SampleDesc = {.Count = 1},
                                                   .Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR};
        const HRESULT result = device->CreateCommittedResource3(&heap, D3D12_HEAP_FLAG_NONE, &resourceDesc, D3D12_BARRIER_LAYOUT_UNDEFINED, nullptr, nullptr, 0, nullptr, IID_PPV_ARGS(&zeroConstants));
        if (FAILED(result))
        {
            spdlog::error("D3D12: failed to create the zero constants: {}.", toHresultString(result));
            return false;
        }
        zeroConstants->SetName(L"Zero Constants");
        return true;
    }

    D3D12_GPU_VIRTUAL_ADDRESS D3D12Device::getZeroConstantsAddress() const
    {
        return zeroConstants->GetGPUVirtualAddress();
    }

    // An indexed draw whose draw constants' first word (getCallDrawIndex) ExecuteIndirect counts from 0 in each call.
    ComPtr<ID3D12CommandSignature> D3D12Device::createDrawSignature(uint32_t stride)
    {
        D3D12_INDIRECT_ARGUMENT_DESC arguments[2] = {};
        arguments[0].Type = D3D12_INDIRECT_ARGUMENT_TYPE_INCREMENTING_CONSTANT;
        arguments[0].IncrementingConstant = {.RootParameterIndex = DRAW_CONSTANTS_ROOT, .DestOffsetIn32BitValues = 0};
        arguments[1].Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED;
        const D3D12_COMMAND_SIGNATURE_DESC desc = {.ByteStride = stride, .NumArgumentDescs = 2, .pArgumentDescs = arguments};
        ComPtr<ID3D12CommandSignature> signature;
        const HRESULT result = device->CreateCommandSignature(&desc, rootSignature.Get(), IID_PPV_ARGS(&signature));
        if (FAILED(result))
            spdlog::error("D3D12: failed to create the command signature of indirect draws {} bytes apart: {}.", stride, toHresultString(result));
        return signature;
    }

    // RASM's draws are DeviceFacts::indirectDrawStride bytes apart; an application's own may be further. A stride D3D12
    // takes no signature for (under 20 bytes, or not a multiple of 4) gives null, and the draw is not made.
    ID3D12CommandSignature *D3D12Device::getDrawSignature(uint32_t stride)
    {
        if (stride == facts.indirectDrawStride)
            return drawSignature.Get();
        std::lock_guard lock(signatureMutex);
        for (const auto &[otherStride, signature] : otherDrawSignatures)
        {
            if (otherStride == stride)
                return signature.Get();
        }
        ComPtr<ID3D12CommandSignature> signature = createDrawSignature(stride);
        if (signature)
            otherDrawSignatures.emplace_back(stride, signature);
        return signature.Get();
    }

    ID3D12CommandSignature *D3D12Device::getDispatchSignature() const
    {
        return dispatchSignature.Get();
    }

    ID3D12CommandSignature *D3D12Device::getMeshSignature() const
    {
        return meshSignature.Get();
    }

    // A staging or readback buffer (TRANSFER) is only copied, in an upload or readback heap. Any other is read and
    // written by shaders through its raw views: its GPU reference is its SRV's heap index in the high 32 bits and a byte
    // offset of 0 (gpuPtr.slang). The host's buffers stay mapped for their whole life. Where the device has a GPU upload
    // heap (resizable BAR), the buffers the CPU writes are mapped video memory, as Vulkan's are in its host-visible video
    // memory; otherwise a host-visible buffer is in system memory, which shaders read across the bus, and a GPU table is
    // filled through the staging ring (P38).
    Buffer *D3D12Device::createBuffer(const BufferDesc &desc)
    {
        const bool views = desc.usage != BufferUsage::TRANSFER;
        // Raw views count 4-byte words.
        const uint64_t width = std::max<uint64_t>((desc.size + 3) & ~uint64_t{3}, 4);
        if (views && width > MAX_VIEWED_BUFFER_BYTES)
        {
            spdlog::error("Buffer '{}' is {} bytes, and D3D12's views of a buffer reach {} bytes.", desc.name, desc.size, MAX_VIEWED_BUFFER_BYTES);
            return nullptr;
        }
        // Vulkan's choice (VulkanDevice::createBuffer, P1, P35): a buffer the CPU may write, every one but a staged one,
        // is mapped video memory where the GPU has it; the CPU then writes the per-frame tables straight into it.
        // Counters the GPU's atomics add to and the CPU reads (gpuAtomics) are write-combined memory, which the CPU
        // reads slowly, as it reads them once a frame: atomics on the cached memory of a readback made example 05's
        // culling (Cull 1 and Cull 2) take 5.3 ms instead of 0.31 (P39).
        const bool counters = views && desc.hostReadable && desc.gpuAtomics;
        const bool gpuUpload = views && gpuUploadHeap && (!desc.hostReadable || counters) && (desc.hostVisible || !desc.staged);
        D3D12MA::ALLOCATION_DESC allocationDesc = {.HeapType = D3D12_HEAP_TYPE_DEFAULT};
        if (!views && (desc.hostReadable || desc.hostVisible))
            allocationDesc.HeapType = desc.hostReadable ? D3D12_HEAP_TYPE_READBACK : D3D12_HEAP_TYPE_UPLOAD;
        else if (gpuUpload)
            allocationDesc.HeapType = D3D12_HEAP_TYPE_GPU_UPLOAD;
        else if (desc.hostReadable || desc.hostVisible)
            allocationDesc.CustomPool = desc.hostReadable && !counters ? hostReadPool.Get() : hostWritePool.Get();
        const D3D12_RESOURCE_DESC1 resourceDesc = {.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER,
                                                   .Width = width,
                                                   .Height = 1,
                                                   .DepthOrArraySize = 1,
                                                   .MipLevels = 1,
                                                   .SampleDesc = {.Count = 1},
                                                   .Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR,
                                                   .Flags = views ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS : D3D12_RESOURCE_FLAG_NONE};
        auto *buffer = new D3D12Buffer();
        buffer->desc = desc;
        HRESULT result = allocator->CreateResource3(&allocationDesc, &resourceDesc, D3D12_BARRIER_LAYOUT_UNDEFINED, nullptr, 0, nullptr, &buffer->allocation, IID_PPV_ARGS(&buffer->resource));
        // The GPU upload heap may be full: a host-visible buffer or counters go to system memory then, another to the
        // default heap, unmapped (filled through the staging ring).
        if (FAILED(result) && gpuUpload)
        {
            // Once: the next ones that do not fit follow the same way.
            if (!gpuUploadFull.exchange(true))
                spdlog::warn("D3D12: buffer '{}' does not fit the GPU upload heap ({}); it and the next ones that do not go to system memory, or unmapped "
                             "video memory where the CPU does not write them.",
                             desc.name, toHresultString(result));
            allocationDesc = {.HeapType = D3D12_HEAP_TYPE_DEFAULT, .CustomPool = desc.hostVisible || counters ? hostWritePool.Get() : nullptr};
            result = allocator->CreateResource3(&allocationDesc, &resourceDesc, D3D12_BARRIER_LAYOUT_UNDEFINED, nullptr, 0, nullptr, &buffer->allocation, IID_PPV_ARGS(&buffer->resource));
        }
        const bool mapped = desc.hostReadable || desc.hostVisible || allocationDesc.HeapType == D3D12_HEAP_TYPE_GPU_UPLOAD;
        if (SUCCEEDED(result) && mapped)
        {
            // The CPU writes a write-combined buffer and never reads it.
            const D3D12_RANGE noRead = {};
            result = buffer->resource->Map(0, desc.hostReadable ? nullptr : &noRead, &buffer->mappedData);
        }
        if (SUCCEEDED(result) && views)
        {
            buffer->views = resourceHeap.allocate();
            result = buffer->views == NO_DESCRIPTOR ? E_OUTOFMEMORY : S_OK;
        }
        if (FAILED(result))
        {
            spdlog::error("D3D12: failed to create the buffer '{}' of {} bytes: {}.", desc.name, desc.size, toHresultString(result));
            checkDeviceRemoved(result);
            destroyBuffer(buffer);
            return nullptr;
        }
        buffer->mapped = buffer->mappedData != nullptr;
        buffer->resource->SetName(toWide(desc.name).c_str());
        if (views)
            createBufferViews(*buffer, width);
        return buffer;
    }

    // The reference names the raw SRV; gpuPtr.slang's loads, stores and atomics all go through the raw UAV right after
    // it (the SRV's index + 1), which sees what the same dispatch wrote (P39). Its GPU address is kept for the scene
    // data's constant buffer (getBufferAddress).
    void D3D12Device::createBufferViews(D3D12Buffer &buffer, uint64_t width)
    {
        const auto words = static_cast<UINT>(width / 4);
        const D3D12_SHADER_RESOURCE_VIEW_DESC srv = {.Format = DXGI_FORMAT_R32_TYPELESS,
                                                     .ViewDimension = D3D12_SRV_DIMENSION_BUFFER,
                                                     .Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING,
                                                     .Buffer = {.FirstElement = 0, .NumElements = words, .Flags = D3D12_BUFFER_SRV_FLAG_RAW}};
        device->CreateShaderResourceView(buffer.resource.Get(), &srv, resourceHeap.getCpu(buffer.views));
        const D3D12_UNORDERED_ACCESS_VIEW_DESC uav = {.Format = DXGI_FORMAT_R32_TYPELESS,
                                                      .ViewDimension = D3D12_UAV_DIMENSION_BUFFER,
                                                      .Buffer = {.FirstElement = 0, .NumElements = words, .Flags = D3D12_BUFFER_UAV_FLAG_RAW}};
        device->CreateUnorderedAccessView(buffer.resource.Get(), nullptr, &uav, resourceHeap.getCpu(buffer.views + 1));
        buffer.gpuReference = static_cast<uint64_t>(buffer.views) << 32;
        viewAddresses[(buffer.views - BUFFER_VIEW_HEAP_BASE) / 2].store(buffer.resource->GetGPUVirtualAddress(), std::memory_order_relaxed);
    }

    // Sampled textures share D3D12MA's heaps; attachments and storage textures, few and often large, get their own, like
    // Vulkan's dedicated allocations. No texture is filled on the host: each goes through the staging ring.
    Texture *D3D12Device::createTexture(const TextureDesc &desc)
    {
        const TextureFormats formats = getTextureFormats(desc);
        if (formats.view == DXGI_FORMAT_UNKNOWN)
        {
            spdlog::error("D3D12: texture '{}' has a format D3D12 lacks ({}).", desc.name, static_cast<uint32_t>(desc.format));
            return nullptr;
        }
        if (!fitsDevice(desc, unalignedBlockTextures))
            return nullptr;
        const D3D12_RESOURCE_DESC1 resourceDesc = getTextureResourceDesc(desc, formats.resource);
        const D3D12MA::ALLOCATION_DESC allocationDesc = {.Flags = desc.usage == TextureUsage::SAMPLED ? D3D12MA::ALLOCATION_FLAG_NONE : D3D12MA::ALLOCATION_FLAG_COMMITTED,
                                                         .HeapType = D3D12_HEAP_TYPE_DEFAULT};
        auto *texture = new D3D12Texture();
        texture->desc = desc;
        texture->mipLevels = resourceDesc.MipLevels;
        texture->viewFormat = formats.view;
        texture->sampledFormat = formats.sampled;
        const HRESULT result = allocator->CreateResource3(&allocationDesc, &resourceDesc, D3D12_BARRIER_LAYOUT_COMMON, nullptr, 0, nullptr, &texture->allocation, IID_PPV_ARGS(&texture->resource));
        if (FAILED(result))
        {
            spdlog::error("D3D12: failed to create the texture '{}' ({} x {}): {}.", desc.name, desc.width, desc.height, toHresultString(result));
            checkDeviceRemoved(result);
            destroyTexture(texture);
            return nullptr;
        }
        texture->memoryBytes = texture->allocation->GetSize();
        // A copy queue leaves a texture it filled in COMMON, the layout every queue may take it from, and the direct
        // queue moves it on (CommandBuffer::acquireTextures): the queue ownership transfer of enhanced barriers.
        texture->ownershipTransfer = copyQueue != nullptr;
        return finishTexture(*texture) ? texture : nullptr;
    }

    // Names the texture and makes its attachment views.
    bool D3D12Device::finishTexture(D3D12Texture &texture)
    {
        texture.resource->SetName(toWide(texture.desc.name).c_str());
        if (!createRenderTargetViews(texture))
        {
            destroyTexture(&texture);
            return false;
        }
        return true;
    }

    // A color attachment's render target view, and its UNORM view when it is sRGB with an encoded one; a depth texture's
    // depth view of each face. Other textures have none.
    bool D3D12Device::createRenderTargetViews(D3D12Texture &texture)
    {
        const bool multisampled = texture.desc.samples > 1;
        if (isDepthFormat(texture.desc.format))
        {
            const uint32_t faces = texture.desc.cube ? CUBE_FACES : 1;
            for (uint32_t face = 0; face < faces; ++face)
            {
                texture.dsvs[face] = dsvHeap.allocate();
                if (texture.dsvs[face] == NO_DESCRIPTOR)
                    return false;
                D3D12_DEPTH_STENCIL_VIEW_DESC view = {.Format = texture.viewFormat};
                if (texture.desc.cube)
                {
                    view.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
                    view.Texture2DArray = {.MipSlice = 0, .FirstArraySlice = face, .ArraySize = 1};
                }
                else
                {
                    view.ViewDimension = multisampled ? D3D12_DSV_DIMENSION_TEXTURE2DMS : D3D12_DSV_DIMENSION_TEXTURE2D;
                }
                device->CreateDepthStencilView(texture.resource.Get(), &view, dsvHeap.getCpu(texture.dsvs[face]));
            }
            return true;
        }
        if (!isColorAttachment(texture.desc.usage))
            return true;

        // Only a resource made in another format than its view (typeless, or a swapchain's UNORM buffer) takes a UNORM view.
        const bool castable = texture.resource->GetDesc().Format != texture.viewFormat;
        const DXGI_FORMAT encodedFormat = texture.desc.encodedView && castable ? getEncodedFormat(texture.viewFormat) : DXGI_FORMAT_UNKNOWN;
        for (const DXGI_FORMAT format : {texture.viewFormat, encodedFormat})
        {
            if (format == DXGI_FORMAT_UNKNOWN)
                continue;
            const uint32_t slot = rtvHeap.allocate();
            if (slot == NO_DESCRIPTOR)
                return false;
            (format == texture.viewFormat ? texture.rtv : texture.encodedRtv) = slot;
            const D3D12_RENDER_TARGET_VIEW_DESC view = {.Format = format, .ViewDimension = multisampled ? D3D12_RTV_DIMENSION_TEXTURE2DMS : D3D12_RTV_DIMENSION_TEXTURE2D};
            device->CreateRenderTargetView(texture.resource.Get(), &view, rtvHeap.getCpu(slot));
        }
        return true;
    }

    void D3D12Device::freeViews(D3D12Texture &texture)
    {
        rtvHeap.free(texture.rtv);
        rtvHeap.free(texture.encodedRtv);
        texture.rtv = texture.encodedRtv = NO_DESCRIPTOR;
        for (uint32_t &dsv : texture.dsvs)
        {
            dsvHeap.free(dsv);
            dsv = NO_DESCRIPTOR;
        }
    }

    // With resource heap tier 2 any textures share a heap (kind 0); tier 1 keeps render targets and depths (kind 1) apart
    // from the others (kind 2).
    MemoryRequirements D3D12Device::getTextureMemoryRequirements(const TextureDesc &desc)
    {
        const D3D12_RESOURCE_DESC1 resourceDesc = getTextureResourceDesc(desc, getTextureFormats(desc).resource);
        const D3D12_RESOURCE_ALLOCATION_INFO info = device->GetResourceAllocationInfo2(0, 1, &resourceDesc, nullptr);
        const bool attachment = (resourceDesc.Flags & (D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)) != 0;
        return {.size = info.SizeInBytes, .alignment = info.Alignment, .heapKind = heapTier2 ? 0u : (attachment ? 1u : 2u)};
    }

    // A heap of its own (committed), like Vulkan's dedicated memory, made with the alignment asked for: a multisampled
    // texture needs 4 MiB, more than D3D12MA's shared blocks have.
    Heap *D3D12Device::createHeap(uint64_t size, uint64_t alignment, uint32_t heapKind, const std::string &name)
    {
        const D3D12_HEAP_FLAGS kindFlags[3] = {D3D12_HEAP_FLAG_ALLOW_ALL_BUFFERS_AND_TEXTURES, D3D12_HEAP_FLAG_ALLOW_ONLY_RT_DS_TEXTURES, D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES};
        const D3D12MA::ALLOCATION_DESC allocationDesc = {.Flags = D3D12MA::ALLOCATION_FLAG_COMMITTED, .HeapType = D3D12_HEAP_TYPE_DEFAULT, .ExtraHeapFlags = kindFlags[std::min(heapKind, 2u)]};
        const D3D12_RESOURCE_ALLOCATION_INFO info = {.SizeInBytes = size, .Alignment = alignment};
        auto *heap = new D3D12Heap();
        heap->size = size;
        heap->heapKind = heapKind;
        const HRESULT result = allocator->AllocateMemory(&allocationDesc, &info, &heap->allocation);
        if (FAILED(result))
        {
            spdlog::error("D3D12: failed to allocate the heap '{}' of {} bytes: {}.", name, size, toHresultString(result));
            checkDeviceRemoved(result);
            delete heap;
            return nullptr;
        }
        heap->allocation->SetName(toWide(name).c_str());
        return heap;
    }

    // The texture does not own its memory: destroyTexture releases only the resource, and the heap outlives it. Its first
    // barrier (from UNKNOWN) discards what the textures placed there before left.
    Texture *D3D12Device::createPlacedTexture(const TextureDesc &desc, Heap *heap, uint64_t offset)
    {
        const TextureFormats formats = getTextureFormats(desc);
        if (formats.view == DXGI_FORMAT_UNKNOWN || !fitsDevice(desc, unalignedBlockTextures))
        {
            spdlog::error("D3D12: texture '{}' can't be placed: its format or size does not fit.", desc.name);
            return nullptr;
        }
        const D3D12_RESOURCE_DESC1 resourceDesc = getTextureResourceDesc(desc, formats.resource);
        auto *texture = new D3D12Texture();
        texture->desc = desc;
        texture->mipLevels = resourceDesc.MipLevels;
        texture->viewFormat = formats.view;
        texture->sampledFormat = formats.sampled;
        const HRESULT result = allocator->CreateAliasingResource2(static_cast<D3D12Heap *>(heap)->allocation.Get(), offset, &resourceDesc, D3D12_BARRIER_LAYOUT_UNDEFINED, nullptr, 0, nullptr,
                                                                  IID_PPV_ARGS(&texture->resource));
        if (FAILED(result))
        {
            spdlog::error("D3D12: failed to place the texture '{}' at offset {}: {}.", desc.name, offset, toHresultString(result));
            checkDeviceRemoved(result);
            destroyTexture(texture);
            return nullptr;
        }
        return finishTexture(*texture) ? texture : nullptr;
    }

    // A sampler is a slot of the shader-visible sampler heap. Its slot goes in the high 16 bits of the bindless index of
    // a texture sampled with it, where DXIL's getTexture reads it (gpuPtr.slang).
    Sampler *D3D12Device::createSampler(const SamplerDesc &desc)
    {
        const uint32_t slot = samplerHeap.allocate();
        if (slot == NO_DESCRIPTOR)
            return nullptr;
        const bool anisotropic = desc.maxAnisotropy > 1.0f;
        const D3D12_SAMPLER_DESC samplerDesc = {
            .Filter = anisotropic ? D3D12_FILTER_ANISOTROPIC
                                  : D3D12_ENCODE_BASIC_FILTER(toFilterType(desc.minFilter), toFilterType(desc.magFilter), toFilterType(desc.mipFilter), D3D12_FILTER_REDUCTION_TYPE_STANDARD),
            .AddressU = toAddressMode(desc.addressU),
            .AddressV = toAddressMode(desc.addressV),
            .AddressW = toAddressMode(desc.addressU),
            .MaxAnisotropy = anisotropic ? std::min(static_cast<UINT>(desc.maxAnisotropy), static_cast<UINT>(D3D12_MAX_MAXANISOTROPY)) : 1u,
            .ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER,
            .MaxLOD = D3D12_FLOAT32_MAX};
        device->CreateSampler(&samplerDesc, samplerHeap.getCpu(slot));
        auto *sampler = new D3D12Sampler();
        sampler->desc = desc;
        sampler->slot = slot;
        sampler->textureIndexBits = slot << 16;
        return sampler;
    }

    // A shader is its DXIL; the pipelines take it from the desc.
    Shader *D3D12Device::createShader(const ShaderDesc &desc)
    {
        if (desc.code.empty())
        {
            spdlog::error("D3D12: shader '{}' has no code.", desc.name);
            return nullptr;
        }
        auto *shader = new D3D12Shader();
        shader->desc = desc;
        return shader;
    }

    // getGraphicsStateDesc's state. D3D12 has no dynamic cull mode, so each cull mode gets a pipeline state of its own, all
    // made here, from the pipeline library when it has them.
    Pipeline *D3D12Device::createGraphicsPipeline(const PipelineDesc &desc, Shader *vertexShader, Shader *fragmentShader, DescriptorSetLayout * /*layout*/)
    {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC stateDesc = getGraphicsStateDesc(desc, rootSignature.Get());
        stateDesc.VS = toBytecode(vertexShader);
        stateDesc.PS = toBytecode(fragmentShader);
        auto *pipeline = new D3D12Pipeline();
        pipeline->desc = desc;
        pipeline->topology = toTopology(desc.topology);
        const D3D12_CULL_MODE cullModes[3] = {D3D12_CULL_MODE_NONE, D3D12_CULL_MODE_FRONT, D3D12_CULL_MODE_BACK}; // CullMode's order
        for (uint32_t i = 0; i < 3; ++i)
        {
            stateDesc.RasterizerState.CullMode = cullModes[i];
            const HRESULT result = pipelineCache.createGraphics(device.Get(), stateDesc, pipeline->states[i]);
            if (FAILED(result))
            {
                spdlog::error("D3D12: failed to create the graphics pipeline '{}': {}.", desc.name, toHresultString(result));
                checkDeviceRemoved(result);
                delete pipeline;
                return nullptr;
            }
            pipeline->states[i]->SetName(toWide(desc.name).c_str());
        }
        return pipeline;
    }

    Pipeline *D3D12Device::createComputePipeline(const PipelineDesc &desc, Shader *computeShader, DescriptorSetLayout * /*layout*/)
    {
        const D3D12_COMPUTE_PIPELINE_STATE_DESC stateDesc = {.pRootSignature = rootSignature.Get(),
                                                             .CS = {.pShaderBytecode = computeShader->desc.code.data(), .BytecodeLength = computeShader->desc.code.size()}};
        auto *pipeline = new D3D12Pipeline();
        pipeline->desc = desc;
        pipeline->compute = true;
        const HRESULT result = pipelineCache.createCompute(device.Get(), stateDesc, pipeline->states[0]);
        if (FAILED(result))
        {
            spdlog::error("D3D12: failed to create the compute pipeline '{}': {}.", desc.name, toHresultString(result));
            checkDeviceRemoved(result);
            delete pipeline;
            return nullptr;
        }
        pipeline->states[0]->SetName(toWide(desc.name).c_str());
        return pipeline;
    }

    // An amplification (task) shader, a mesh shader and a pixel shader with a graphics pipeline's state, one pipeline state
    // per cull mode as there.
    Pipeline *D3D12Device::createMeshPipeline(const PipelineDesc &desc, Shader *taskShader, Shader *meshShader, Shader *fragmentShader, DescriptorSetLayout * /*layout*/)
    {
        if (!meshShaders)
        {
            spdlog::error("D3D12: mesh pipeline '{}' on a device without mesh shaders (hasMeshShaders).", desc.name);
            return nullptr;
        }
        D3D12_GRAPHICS_PIPELINE_STATE_DESC stateDesc = getGraphicsStateDesc(desc, rootSignature.Get());
        stateDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        stateDesc.PS = toBytecode(fragmentShader);
        auto *pipeline = new D3D12Pipeline();
        pipeline->desc = desc;
        const D3D12_CULL_MODE cullModes[3] = {D3D12_CULL_MODE_NONE, D3D12_CULL_MODE_FRONT, D3D12_CULL_MODE_BACK}; // CullMode's order
        for (uint32_t i = 0; i < 3; ++i)
        {
            stateDesc.RasterizerState.CullMode = cullModes[i];
            const HRESULT result = pipelineCache.createMesh(device.Get(), stateDesc, toBytecode(taskShader), toBytecode(meshShader), pipeline->states[i]);
            if (FAILED(result))
            {
                spdlog::error("D3D12: failed to create the mesh pipeline '{}': {}.", desc.name, toHresultString(result));
                checkDeviceRemoved(result);
                delete pipeline;
                return nullptr;
            }
            pipeline->states[i]->SetName(toWide(desc.name).c_str());
        }
        return pipeline;
    }

    DescriptorSetLayout *D3D12Device::createBindlessDescriptorSetLayout(const BindlessDescriptorSetLayoutDesc &desc)
    {
        auto *layout = new D3D12DescriptorSetLayout();
        layout->desc = desc;
        return layout;
    }

    DescriptorPool *D3D12Device::createDescriptorPool(const DescriptorPoolDesc &desc)
    {
        auto *pool = new D3D12DescriptorPool();
        pool->desc = desc;
        return pool;
    }

    DescriptorSet *D3D12Device::allocateDescriptorSet(const std::string &name, DescriptorPool * /*pool*/, DescriptorSetLayout *layout)
    {
        auto *descriptorSet = new D3D12DescriptorSet();
        descriptorSet->name = name;
        descriptorSet->storageImageCount = layout->desc.storageImageCount;
        return descriptorSet;
    }

    // A queue the device does not have is the direct queue, as in getQueue.
    CommandBuffer *D3D12Device::createCommandBuffer(QueueType queueType, const std::string &name)
    {
        auto *commandBuffer = new D3D12CommandBuffer(*this, getListType(queueType));
        if (!commandBuffer->initialize(name))
        {
            delete commandBuffer;
            return nullptr;
        }
        return commandBuffer;
    }

    // A D3D12 fence is a timeline, like Vulkan's timeline semaphore.
    Fence *D3D12Device::createFence(uint64_t initialValue, const std::string &name)
    {
        auto *fence = new D3D12Fence();
        const HRESULT result = device->CreateFence(initialValue, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence->fence));
        if (FAILED(result))
        {
            spdlog::error("D3D12: failed to create the fence '{}': {}.", name, toHresultString(result));
            delete fence;
            return nullptr;
        }
        fence->fence->SetName(toWide(name).c_str());
        return fence;
    }

    Swapchain *D3D12Device::createSwapchain(const SwapchainDesc &desc)
    {
        const NativeWindow &target = desc.window != nullptr ? *desc.window : window;
        if (target.type != NativeWindowType::WINDOWS || target.window == nullptr)
        {
            spdlog::error(target.type == NativeWindowType::NONE ? "A headless device has no window to make a swapchain for."
                                                                : "D3D12 draws only into Windows windows (NativeWindowType::WINDOWS).");
            return nullptr;
        }
        auto *swapchain = new D3D12Swapchain(*this, static_cast<HWND>(target.window));
        if (!swapchain->initialize(desc))
        {
            delete swapchain;
            return nullptr;
        }
        return swapchain;
    }

    QueryPool *D3D12Device::createTimestampQueryPool(uint32_t count, const std::string &name)
    {
        auto *pool = new D3D12QueryPool();
        pool->count = count;
        const D3D12_QUERY_HEAP_DESC heapDesc = {.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP, .Count = count};
        HRESULT result = device->CreateQueryHeap(&heapDesc, IID_PPV_ARGS(&pool->heap));
        if (SUCCEEDED(result))
        {
            const D3D12MA::ALLOCATION_DESC allocationDesc = {.HeapType = D3D12_HEAP_TYPE_READBACK};
            const D3D12_RESOURCE_DESC1 resourceDesc = {.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER,
                                                       .Width = static_cast<uint64_t>(count) * sizeof(uint64_t),
                                                       .Height = 1,
                                                       .DepthOrArraySize = 1,
                                                       .MipLevels = 1,
                                                       .SampleDesc = {.Count = 1},
                                                       .Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR};
            result = allocator->CreateResource3(&allocationDesc, &resourceDesc, D3D12_BARRIER_LAYOUT_UNDEFINED, nullptr, 0, nullptr, &pool->allocation, IID_PPV_ARGS(&pool->readback));
        }
        if (SUCCEEDED(result))
            result = pool->readback->Map(0, nullptr, reinterpret_cast<void **>(&pool->ticks));
        if (FAILED(result))
        {
            spdlog::error("D3D12: failed to create the query pool '{}': {}.", name, toHresultString(result));
            destroyQueryPool(pool);
            return nullptr;
        }
        pool->heap->SetName(toWide(name).c_str());
        resetQueries(pool);
        return pool;
    }

    // D3D12MA: a resource is released before its allocation.
    void D3D12Device::destroyBuffer(Buffer *buffer)
    {
        auto *d3d12Buffer = static_cast<D3D12Buffer *>(buffer);
        if (d3d12Buffer->views != NO_DESCRIPTOR)
            viewAddresses[(d3d12Buffer->views - BUFFER_VIEW_HEAP_BASE) / 2].store(0, std::memory_order_relaxed);
        resourceHeap.free(d3d12Buffer->views);
        d3d12Buffer->resource.Reset();
        d3d12Buffer->allocation.Reset();
        delete d3d12Buffer;
    }

    void D3D12Device::destroyTexture(Texture *texture)
    {
        auto *d3d12Texture = static_cast<D3D12Texture *>(texture);
        freeViews(*d3d12Texture);
        d3d12Texture->resource.Reset();
        d3d12Texture->allocation.Reset();
        delete d3d12Texture;
    }

    void D3D12Device::destroyHeap(Heap *heap)
    {
        delete static_cast<D3D12Heap *>(heap);
    }

    void D3D12Device::destroySampler(Sampler *sampler)
    {
        auto *d3d12Sampler = static_cast<D3D12Sampler *>(sampler);
        samplerHeap.free(d3d12Sampler->slot);
        delete d3d12Sampler;
    }

    void D3D12Device::destroyShader(Shader *shader)
    {
        delete static_cast<D3D12Shader *>(shader);
    }

    void D3D12Device::destroyPipeline(Pipeline *pipeline)
    {
        delete static_cast<D3D12Pipeline *>(pipeline);
    }

    void D3D12Device::destroyDescriptorSetLayout(DescriptorSetLayout *layout)
    {
        delete static_cast<D3D12DescriptorSetLayout *>(layout);
    }

    void D3D12Device::destroyDescriptorPool(DescriptorPool *pool)
    {
        delete static_cast<D3D12DescriptorPool *>(pool);
    }

    void D3D12Device::destroyDescriptorSet(DescriptorSet *descriptorSet)
    {
        delete static_cast<D3D12DescriptorSet *>(descriptorSet);
    }

    void D3D12Device::destroyCommandBuffer(CommandBuffer *commandBuffer)
    {
        delete static_cast<D3D12CommandBuffer *>(commandBuffer);
    }

    void D3D12Device::destroyFence(Fence *fence)
    {
        delete static_cast<D3D12Fence *>(fence);
    }

    void D3D12Device::destroySwapchain(Swapchain *swapchain)
    {
        delete static_cast<D3D12Swapchain *>(swapchain);
    }

    void D3D12Device::destroyQueryPool(QueryPool *pool)
    {
        auto *d3d12Pool = static_cast<D3D12QueryPool *>(pool);
        d3d12Pool->readback.Reset();
        d3d12Pool->allocation.Reset();
        delete d3d12Pool;
    }

    Queue *D3D12Device::getQueue(QueueType queueType)
    {
        if (queueType == QueueType::COMPUTE && computeQueue)
            return computeQueue.get();
        if (queueType == QueueType::TRANSFER && copyQueue)
            return copyQueue.get();
        return graphicsQueue.get();
    }

    D3D12_COMMAND_LIST_TYPE D3D12Device::getListType(QueueType queueType) const
    {
        if (queueType == QueueType::COMPUTE && computeQueue)
            return D3D12_COMMAND_LIST_TYPE_COMPUTE;
        if (queueType == QueueType::TRANSFER && copyQueue)
            return D3D12_COMMAND_LIST_TYPE_COPY;
        return D3D12_COMMAND_LIST_TYPE_DIRECT;
    }

    bool D3D12Device::hasAsyncCompute() const
    {
        return computeQueue != nullptr;
    }

    bool D3D12Device::hasTransferQueue() const
    {
        return copyQueue != nullptr;
    }

    bool D3D12Device::hasMeshShaders() const
    {
        return meshShaders;
    }

    bool D3D12Device::hasBufferInt64Atomics() const
    {
        return int64Atomics;
    }

    uint32_t D3D12Device::maxImageSize() const
    {
        return D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION;
    }

    // Every D3D12 device blends each render target its own way and runs pixel shaders per sample.
    bool D3D12Device::hasIndependentBlend() const
    {
        return true;
    }

    bool D3D12Device::hasSampleRateShading() const
    {
        return true;
    }

    bool D3D12Device::hasTimestamps(QueueType queueType) const
    {
        if (getListType(queueType) == D3D12_COMMAND_LIST_TYPE_COPY)
            return false;
        return nanosecondsPerTick > 0.0;
    }

    // Upload buffers are write-combined and readback buffers cached, both coherent: no flush or invalidate.
    bool D3D12Device::fillBuffer(Buffer *buffer, const void *data, size_t size, size_t offset)
    {
        auto *d3d12Buffer = static_cast<D3D12Buffer *>(buffer);
        assert(offset + size <= d3d12Buffer->desc.size);
        assert(d3d12Buffer->mappedData != nullptr);
        std::memcpy(static_cast<uint8_t *>(d3d12Buffer->mappedData) + offset, data, size);
        return true;
    }

    bool D3D12Device::readBuffer(Buffer *buffer, void *data, size_t size, size_t offset)
    {
        auto *d3d12Buffer = static_cast<D3D12Buffer *>(buffer);
        assert(offset + size <= d3d12Buffer->desc.size);
        assert(d3d12Buffer->mappedData != nullptr);
        std::memcpy(data, static_cast<const uint8_t *>(d3d12Buffer->mappedData) + offset, size);
        return true;
    }

    // A query reads 0 until its timestamp is resolved: no GPU counter is ever 0.
    void D3D12Device::resetQueries(QueryPool *pool)
    {
        auto *d3d12Pool = static_cast<D3D12QueryPool *>(pool);
        std::memset(d3d12Pool->ticks, 0, static_cast<size_t>(pool->count) * sizeof(uint64_t));
    }

    // Nanoseconds since the first of the queries, as on Vulkan; one before it reads 0. False when one is not written.
    bool D3D12Device::getTimestamps(QueryPool *pool, uint32_t firstQuery, uint32_t count, uint64_t *nanoseconds)
    {
        assert(firstQuery + count <= pool->count);
        if (count == 0)
            return true;
        const uint64_t *ticks = static_cast<D3D12QueryPool *>(pool)->ticks + firstQuery;
        for (uint32_t i = 0; i < count; ++i)
        {
            if (ticks[i] == 0)
                return false;
        }
        for (uint32_t i = 0; i < count; ++i)
            nanoseconds[i] = ticks[i] < ticks[0] ? 0 : static_cast<uint64_t>(static_cast<double>(ticks[i] - ticks[0]) * nanosecondsPerTick);
        return true;
    }

    bool D3D12Device::supportsTextureFormat(Format format) const
    {
        const DXGI_FORMAT dxgiFormat = toDxgiFormat(format);
        if (dxgiFormat == DXGI_FORMAT_UNKNOWN)
            return false;
        D3D12_FEATURE_DATA_FORMAT_SUPPORT support = {.Format = dxgiFormat};
        constexpr D3D12_FORMAT_SUPPORT1 SAMPLED = D3D12_FORMAT_SUPPORT1_TEXTURE2D | D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE;
        return SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &support, sizeof(support))) && (support.Support1 & SAMPLED) == SAMPLED;
    }

    uint32_t D3D12Device::supportedSampleCounts() const
    {
        return sampleCounts;
    }

    uint32_t D3D12Device::maxBindlessTextures() const
    {
        return MAX_BINDLESS_TEXTURES;
    }

    // D3D12 copies no texture on the host: every texture is made with hostCopy false and filled from the staging ring.
    bool D3D12Device::fillTexture(Texture *texture, const TextureLevel * /*levels*/, uint32_t /*levelCount*/)
    {
        spdlog::error("D3D12: texture '{}' is filled through the staging ring, not on the host.", texture->desc.name);
        return false;
    }

    // The slot is the texture's heap index; its sampler is in the high bits of its bindless index (getTexture), so the
    // view holds none. A frame in flight never samples the slot (RenderContext keeps a freed slot until the GPU is done).
    void D3D12Device::updateBindlessTexture(DescriptorSet * /*descriptorSet*/, uint32_t slot, Texture *texture, Sampler * /*sampler*/)
    {
        auto *d3d12Texture = static_cast<D3D12Texture *>(texture);
        assert(slot < STORAGE_IMAGE_HEAP_BASE && d3d12Texture->sampledFormat != DXGI_FORMAT_UNKNOWN);
        D3D12_SHADER_RESOURCE_VIEW_DESC view = {.Format = d3d12Texture->sampledFormat, .Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING};
        if (texture->desc.cube)
        {
            view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
            view.TextureCube = {.MostDetailedMip = 0, .MipLevels = texture->mipLevels};
        }
        else if (texture->desc.samples > 1)
        {
            view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMS;
        }
        else
        {
            view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            view.Texture2D = {.MostDetailedMip = 0, .MipLevels = texture->mipLevels};
        }
        device->CreateShaderResourceView(d3d12Texture->resource.Get(), &view, resourceHeap.getCpu(slot));
    }

    // One mip of every layer, as a 2D array (getStorageImage's RWTexture2DArray), after the textures' slots.
    void D3D12Device::updateBindlessStorageImage(DescriptorSet * /*descriptorSet*/, uint32_t slot, Texture *texture, uint32_t mip)
    {
        auto *d3d12Texture = static_cast<D3D12Texture *>(texture);
        assert(texture->desc.usage == TextureUsage::SAMPLED_STORAGE && mip < texture->mipLevels && slot < MAX_BINDLESS_STORAGE_IMAGES);
        const D3D12_UNORDERED_ACCESS_VIEW_DESC view = {.Format = d3d12Texture->viewFormat,
                                                       .ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY,
                                                       .Texture2DArray = {.MipSlice = mip, .FirstArraySlice = 0, .ArraySize = texture->desc.cube ? CUBE_FACES : 1}};
        device->CreateUnorderedAccessView(d3d12Texture->resource.Get(), nullptr, &view, resourceHeap.getCpu(STORAGE_IMAGE_HEAP_BASE + slot));
    }

    // No event waits for good; a finite wait takes an event of its own.
    bool D3D12Device::waitForFence(Fence *fence, uint64_t value, uint64_t timeout)
    {
        ID3D12Fence *d3d12Fence = static_cast<D3D12Fence *>(fence)->fence.Get();
        if (d3d12Fence->GetCompletedValue() >= value)
            return true;
        HRESULT result = S_OK;
        if (timeout == UINT64_MAX)
        {
            result = d3d12Fence->SetEventOnCompletion(value, nullptr);
        }
        else
        {
            HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            result = event != nullptr ? d3d12Fence->SetEventOnCompletion(value, event) : E_FAIL;
            const DWORD milliseconds = static_cast<DWORD>(std::min<uint64_t>((timeout + 999999) / 1000000, INFINITE - 1));
            if (SUCCEEDED(result) && WaitForSingleObject(event, milliseconds) != WAIT_OBJECT_0)
                result = HRESULT_FROM_WIN32(WAIT_TIMEOUT);
            if (event != nullptr)
                CloseHandle(event);
        }
        if (FAILED(result))
        {
            if (result != HRESULT_FROM_WIN32(WAIT_TIMEOUT))
                spdlog::error("D3D12: failed to wait for a fence: {}.", toHresultString(result));
            return false;
        }
        // A removed device completes every fence with UINT64_MAX.
        if (d3d12Fence->GetCompletedValue() == UINT64_MAX)
        {
            checkDeviceRemoved(device->GetDeviceRemovedReason());
            return false;
        }
        return true;
    }

    uint64_t D3D12Device::getFenceValue(Fence *fence)
    {
        return static_cast<D3D12Fence *>(fence)->fence->GetCompletedValue();
    }

    // D3D12MA's budget: DXGI's usage and budget as D3D12MA last asked for them, plus what it allocated or freed since. It
    // asks again after 30 allocations and frees or, here, MEMORY_BUDGET_REFRESH_MS, so memory made outside it shows (P42).
    VRAMStats D3D12Device::queryVRAMStats()
    {
        const auto now = std::chrono::steady_clock::now();
        if (now - budgetFetched >= std::chrono::milliseconds(MEMORY_BUDGET_REFRESH_MS))
        {
            allocator->SetCurrentFrameIndex(++budgetFetches);
            budgetFetched = now;
        }
        D3D12MA::Budget local = {};
        D3D12MA::Budget system = {};
        allocator->GetBudget(&local, &system);
        return {.vramBudget = local.BudgetBytes,
                .vramUsage = local.UsageBytes,
                .vramAllocated = local.Stats.AllocationBytes,
                .hostBudget = system.BudgetBytes,
                .hostUsage = system.UsageBytes};
    }

    // Each queue in turn, so the fence's values only grow.
    void D3D12Device::waitIdle()
    {
        if (!idleFence)
            return;
        for (const std::unique_ptr<D3D12Queue> *queue : {&graphicsQueue, &computeQueue, &copyQueue})
        {
            if (!*queue)
                continue;
            ++idleValue;
            if (SUCCEEDED((*queue)->getCommandQueue()->Signal(idleFence.Get(), idleValue)))
                idleFence->SetEventOnCompletion(idleValue, nullptr);
        }
    }

    ID3D12Device10 *D3D12Device::getD3D12Device() const
    {
        return device.Get();
    }

    D3D12MA::Allocator *D3D12Device::getAllocator() const
    {
        return allocator.Get();
    }

    // The GPU address a buffer reference points to (its SRV's heap index in the high 32 bits, a byte offset in the low),
    // or 0 for one that names no live buffer.
    D3D12_GPU_VIRTUAL_ADDRESS D3D12Device::getBufferAddress(uint64_t reference) const
    {
        const auto view = static_cast<uint32_t>(reference >> 32);
        if (view < BUFFER_VIEW_HEAP_BASE || view >= RESOURCE_HEAP_CAPACITY)
            return 0;
        const D3D12_GPU_VIRTUAL_ADDRESS base = viewAddresses[(view - BUFFER_VIEW_HEAP_BASE) / 2].load(std::memory_order_relaxed);
        return base != 0 ? base + static_cast<uint32_t>(reference) : 0;
    }

    ID3D12RootSignature *D3D12Device::getRootSignature() const
    {
        return rootSignature.Get();
    }

    ID3D12DescriptorHeap *D3D12Device::getResourceHeap() const
    {
        return resourceHeap.getHeap();
    }

    ID3D12DescriptorHeap *D3D12Device::getSamplerHeap() const
    {
        return samplerHeap.getHeap();
    }

    D3D12_CPU_DESCRIPTOR_HANDLE D3D12Device::getRtv(uint32_t slot) const
    {
        return rtvHeap.getCpu(slot);
    }

    D3D12_CPU_DESCRIPTOR_HANDLE D3D12Device::getDsv(uint32_t slot) const
    {
        return dsvHeap.getCpu(slot);
    }

    D3D12Queue *D3D12Device::getGraphicsQueue() const
    {
        return graphicsQueue.get();
    }

    IDXGIFactory6 *D3D12Device::getDxgiFactory() const
    {
        return dxgiFactory.Get();
    }

    bool D3D12Device::hasUnrestrictedCopyPitch() const
    {
        return unrestrictedCopyPitch;
    }

    // A removed device fails every later call; its reason is reported once.
    void D3D12Device::checkDeviceRemoved(HRESULT result)
    {
        if (result != DXGI_ERROR_DEVICE_REMOVED && result != DXGI_ERROR_DEVICE_RESET && result != DXGI_ERROR_DEVICE_HUNG)
            return;
        if (removedReported || !device)
            return;
        removedReported = true;
        spdlog::error("D3D12: the device was removed: {}.", toHresultString(device->GetDeviceRemovedReason()));
    }

    // The debug layer's errors and warnings, GPU-based validation's among them, go to the log like Vulkan's validation.
    void D3D12Device::onDebugMessage(D3D12_MESSAGE_CATEGORY /*category*/, D3D12_MESSAGE_SEVERITY severity, D3D12_MESSAGE_ID id, LPCSTR description, void * /*context*/)
    {
        // A pipeline state the pipeline library lacks is made and stored (D3D12PipelineCache): no warning. A submit of a
        // list with only barriers is a hint: with async compute a culling pass with nothing to cull this frame still has
        // its pass's barriers, which Vulkan's queues take as they are.
        if (id == D3D12_MESSAGE_ID_LOADPIPELINE_NAMENOTFOUND || id == D3D12_MESSAGE_ID_NON_OPTIMAL_BARRIER_ONLY_EXECUTE_COMMAND_LISTS)
            return;
        if (severity == D3D12_MESSAGE_SEVERITY_CORRUPTION || severity == D3D12_MESSAGE_SEVERITY_ERROR)
            spdlog::error("[D3D12 validation] {} (id {})", description, static_cast<int>(id));
        else if (severity == D3D12_MESSAGE_SEVERITY_WARNING)
            spdlog::warn("[D3D12 validation] {} (id {})", description, static_cast<int>(id));
        else
            spdlog::debug("[D3D12] {}", description);
    }
}
