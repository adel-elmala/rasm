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
        // The shader-visible heaps: the CBV/SRV/UAV one holds the bindless textures' slots and, from phase 6 PR 6, each
        // storage buffer's two views; a sampler heap holds at most 2048 samplers. The CPU heaps hold the attachments' views.
        constexpr uint32_t RESOURCE_HEAP_CAPACITY = 1u << 18;
        constexpr uint32_t SAMPLER_HEAP_CAPACITY = D3D12_MAX_SHADER_VISIBLE_SAMPLER_HEAP_SIZE;
        constexpr uint32_t RTV_HEAP_CAPACITY = 4096;
        constexpr uint32_t DSV_HEAP_CAPACITY = 4096;
        // The environment variable that picks WARP, Microsoft's CPU rasterizer, in place of a GPU: a path to a
        // d3d10warp.dll (the Microsoft.Direct3D.WARP NuGet package's), which is loaded first, or any other value for the
        // WARP that Windows has.
        constexpr const wchar_t *WARP_VARIABLE = L"RASM_D3D12_WARP";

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
                spdlog::error("D3D12: no GPU can run RASM's D3D12 backend.{} Update the driver, use --backend vulkan, or set RASM_D3D12_WARP to run on WARP.",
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

        const D3D12_COMMAND_QUEUE_DESC queueDesc = {.Type = D3D12_COMMAND_LIST_TYPE_DIRECT, .Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL};
        ComPtr<ID3D12CommandQueue> queue;
        HRESULT result = device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&queue));
        if (FAILED(result))
        {
            spdlog::error("D3D12: failed to create the graphics queue: {}.", toHresultString(result));
            return false;
        }
        queue->SetName(L"Graphics Queue");
        UINT64 frequency = 0;
        if (SUCCEEDED(queue->GetTimestampFrequency(&frequency)) && frequency > 0)
            nanosecondsPerTick = 1.0e9 / static_cast<double>(frequency);
        graphicsQueue = std::make_unique<D3D12Queue>(*this, queue);

        result = device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&idleFence));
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

        if (!resourceHeap.initialize(device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, RESOURCE_HEAP_CAPACITY, true, "Resource Heap") ||
            !samplerHeap.initialize(device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, SAMPLER_HEAP_CAPACITY, true, "Sampler Heap") ||
            !rtvHeap.initialize(device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_RTV, RTV_HEAP_CAPACITY, false, "Render Target Views") ||
            !dsvHeap.initialize(device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_DSV, DSV_HEAP_CAPACITY, false, "Depth Stencil Views"))
            return false;
        if (!createRootSignature())
            return false;

        // Copies between buffers and textures put each row at a multiple of 256 bytes, from an offset that is a multiple
        // of 512; an indexed indirect draw's record starts with the ExecuteIndirect command's two root constants.
        facts = {.copyOffsetAlignment = D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT,
                 .copyRowAlignment = D3D12_TEXTURE_DATA_PITCH_ALIGNMENT,
                 .indirectDrawStride = static_cast<uint32_t>(DRAW_CONSTANTS_WORDS * sizeof(uint32_t) + sizeof(D3D12_DRAW_INDEXED_ARGUMENTS))};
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
                debug->SetEnableGPUBasedValidation(TRUE);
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

        D3D12_FEATURE_DATA_SHADER_MODEL shaderModel = {.HighestShaderModel = D3D_SHADER_MODEL_6_6};
        D3D12_FEATURE_DATA_D3D12_OPTIONS options = {};
        D3D12_FEATURE_DATA_D3D12_OPTIONS12 options12 = {};
        D3D12_FEATURE_DATA_D3D12_OPTIONS13 options13 = {};
        const bool sm66 = SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &shaderModel, sizeof(shaderModel))) && shaderModel.HighestShaderModel >= D3D_SHADER_MODEL_6_6;
        const bool tier3 = SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &options, sizeof(options))) && options.ResourceBindingTier >= D3D12_RESOURCE_BINDING_TIER_3;
        const bool enhancedBarriers = SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS12, &options12, sizeof(options12))) && options12.EnhancedBarriersSupported;
        unrestrictedCopyPitch = SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS13, &options13, sizeof(options13))) && options13.UnrestrictedBufferTextureCopyPitchSupported;
        if (!sm66 || !tier3 || !enhancedBarriers)
        {
            reason = "'" + name + "' lacks what RASM's D3D12 backend needs: shader model 6.6 (" + (sm66 ? "yes" : "no") + "), resource binding tier 3 (" +
                     (tier3 ? "yes" : "no") + ") and enhanced barriers (" + (enhancedBarriers ? "yes" : "no") + ").";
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
        spdlog::info("D3D12 adapter: {}{} (Agility SDK {}, unrestricted copy pitch {}, validation {}).", name, warpFile, D3D12_SDK_VERSION, unrestrictedCopyPitch ? "yes" : "no",
                     validation ? "debug layer and GPU-based" : "off");
        device->SetName(L"RASM Device");
        return true;
    }

    // The one root signature every pipeline shares (development plan, phase 6, "Binding"): 4 root constants for the 16
    // bytes of push constants (b0, which Slang gives [[vk::push_constant]] on DXIL), 2 for the ExecuteIndirect
    // command's draw constants (b1), and both heaps indexed directly by the shaders.
    bool D3D12Device::createRootSignature()
    {
        const D3D12_ROOT_PARAMETER1 parameters[2] = {
            {.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS,
             .Constants = {.ShaderRegister = 0, .RegisterSpace = 0, .Num32BitValues = PUSH_CONSTANTS_SIZE / 4},
             .ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL},
            {.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS,
             .Constants = {.ShaderRegister = 1, .RegisterSpace = 0, .Num32BitValues = DRAW_CONSTANTS_WORDS},
             .ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL},
        };
        D3D12_VERSIONED_ROOT_SIGNATURE_DESC desc = {.Version = D3D_ROOT_SIGNATURE_VERSION_1_1};
        desc.Desc_1_1 = {.NumParameters = 2,
                         .pParameters = parameters,
                         .Flags = D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED | D3D12_ROOT_SIGNATURE_FLAG_SAMPLER_HEAP_DIRECTLY_INDEXED};
        ComPtr<ID3D12DeviceConfiguration> configuration;
        ComPtr<ID3DBlob> blob;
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

    // So far only staging and readback buffers: a buffer that shaders read through a GpuPtr needs its views in the
    // heap, which phase 6 PR 6 brings.
    Buffer *D3D12Device::createBuffer(const BufferDesc &desc)
    {
        if (desc.usage != BufferUsage::TRANSFER)
        {
            logNotYet(("A buffer that shaders reach ('" + desc.name + "')").c_str(), 6);
            return nullptr;
        }
        const D3D12_HEAP_TYPE heapType = desc.hostReadable ? D3D12_HEAP_TYPE_READBACK : desc.hostVisible ? D3D12_HEAP_TYPE_UPLOAD
                                                                                                         : D3D12_HEAP_TYPE_DEFAULT;
        const D3D12MA::ALLOCATION_DESC allocationDesc = {.HeapType = heapType};
        const D3D12_RESOURCE_DESC1 resourceDesc = {.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER,
                                                   .Width = std::max<uint64_t>(desc.size, 1),
                                                   .Height = 1,
                                                   .DepthOrArraySize = 1,
                                                   .MipLevels = 1,
                                                   .SampleDesc = {.Count = 1},
                                                   .Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR};
        auto *buffer = new D3D12Buffer();
        buffer->desc = desc;
        HRESULT result = allocator->CreateResource3(&allocationDesc, &resourceDesc, D3D12_BARRIER_LAYOUT_UNDEFINED, nullptr, 0, nullptr, &buffer->allocation, IID_PPV_ARGS(&buffer->resource));
        if (SUCCEEDED(result) && heapType != D3D12_HEAP_TYPE_DEFAULT)
        {
            // Mapped for its whole life. The CPU writes an upload buffer and never reads it.
            const D3D12_RANGE noRead = {};
            result = buffer->resource->Map(0, heapType == D3D12_HEAP_TYPE_UPLOAD ? &noRead : nullptr, &buffer->mappedData);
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
        return buffer;
    }

    // So far only attachments: sampled and storage textures need views in the heap and uploads (phase 6 PR 6). An sRGB
    // texture with an encoded view is made typeless, so it can have the sRGB and the UNORM views.
    Texture *D3D12Device::createTexture(const TextureDesc &desc)
    {
        if (desc.usage != TextureUsage::COLOR_ATTACHMENT && desc.usage != TextureUsage::DEPTH_STENCIL_ATTACHMENT)
        {
            logNotYet(("A sampled or storage texture ('" + desc.name + "')").c_str(), 6);
            return nullptr;
        }
        const DXGI_FORMAT viewFormat = toDxgiFormat(desc.format);
        if (viewFormat == DXGI_FORMAT_UNKNOWN)
        {
            spdlog::error("D3D12: texture '{}' has a format D3D12 lacks ({}).", desc.name, static_cast<uint32_t>(desc.format));
            return nullptr;
        }
        const bool depth = desc.usage == TextureUsage::DEPTH_STENCIL_ATTACHMENT;
        const bool encoded = desc.encodedView && desc.format == Format::R8G8B8A8_SRGB && !desc.cube;
        const D3D12_RESOURCE_DESC1 resourceDesc = {.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D,
                                                   .Width = desc.width,
                                                   .Height = desc.height,
                                                   .DepthOrArraySize = static_cast<UINT16>(desc.cube ? CUBE_FACES : 1),
                                                   .MipLevels = 1,
                                                   .Format = encoded ? DXGI_FORMAT_R8G8B8A8_TYPELESS : viewFormat,
                                                   .SampleDesc = {.Count = std::max(desc.samples, 1u)},
                                                   .Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN,
                                                   .Flags = depth ? D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL | D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE
                                                                  : D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET};
        // Attachments are few and often large: each gets its own memory, like Vulkan's dedicated allocations.
        const D3D12MA::ALLOCATION_DESC allocationDesc = {.Flags = D3D12MA::ALLOCATION_FLAG_COMMITTED, .HeapType = D3D12_HEAP_TYPE_DEFAULT};
        auto *texture = new D3D12Texture();
        texture->desc = desc;
        texture->viewFormat = viewFormat;
        const HRESULT result = allocator->CreateResource3(&allocationDesc, &resourceDesc, D3D12_BARRIER_LAYOUT_COMMON, nullptr, 0, nullptr, &texture->allocation, IID_PPV_ARGS(&texture->resource));
        if (FAILED(result))
        {
            spdlog::error("D3D12: failed to create the texture '{}' ({} x {}): {}.", desc.name, desc.width, desc.height, toHresultString(result));
            checkDeviceRemoved(result);
            destroyTexture(texture);
            return nullptr;
        }
        texture->memoryBytes = texture->allocation->GetSize();
        texture->resource->SetName(toWide(desc.name).c_str());
        if (!createRenderTargetViews(*texture))
        {
            destroyTexture(texture);
            return nullptr;
        }
        return texture;
    }

    // A color texture's render target view, and its UNORM view when it is sRGB with an encoded one; a depth texture's
    // depth view of each face.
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

    // Placed textures (the transient render targets) come with phase 6 PR 6: createHeap reports it.
    MemoryRequirements D3D12Device::getTextureMemoryRequirements(const TextureDesc & /*desc*/)
    {
        return {};
    }

    Heap *D3D12Device::createHeap(uint64_t /*size*/, uint64_t /*alignment*/, uint32_t /*heapKind*/, const std::string &name)
    {
        logNotYet(("A heap of placed textures ('" + name + "')").c_str(), 6);
        return nullptr;
    }

    Texture *D3D12Device::createPlacedTexture(const TextureDesc &desc, Heap * /*heap*/, uint64_t /*offset*/)
    {
        logNotYet(("A placed texture ('" + desc.name + "')").c_str(), 6);
        return nullptr;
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
            .AddressU = toAddressMode(desc.addressMode),
            .AddressV = toAddressMode(desc.addressMode),
            .AddressW = toAddressMode(desc.addressMode),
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

    // Vulkan's pipeline state (VulkanDevice::createRasterPipeline): no vertex input (the shaders pull their vertices),
    // reversed-Z (GREATER_EQUAL), counter-clockwise front faces in the Y-up clip space. D3D12 has no dynamic cull mode,
    // so each cull mode gets a pipeline state of its own, all made here.
    Pipeline *D3D12Device::createGraphicsPipeline(const PipelineDesc &desc, Shader *vertexShader, Shader *fragmentShader, DescriptorSetLayout * /*layout*/)
    {
        const bool hasDepth = desc.depthStencilAttachmentFormat != Format::UNKNOWN;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC stateDesc = {
            .pRootSignature = rootSignature.Get(),
            .VS = {.pShaderBytecode = vertexShader->desc.code.data(), .BytecodeLength = vertexShader->desc.code.size()},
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
        if (fragmentShader != nullptr)
            stateDesc.PS = {.pShaderBytecode = fragmentShader->desc.code.data(), .BytecodeLength = fragmentShader->desc.code.size()};
        for (uint32_t i = 0; i < stateDesc.NumRenderTargets; ++i)
            stateDesc.RTVFormats[i] = toDxgiFormat(desc.colorAttachmentFormats[i]);

        auto *pipeline = new D3D12Pipeline();
        pipeline->desc = desc;
        pipeline->topology = toTopology(desc.topology);
        const D3D12_CULL_MODE cullModes[3] = {D3D12_CULL_MODE_NONE, D3D12_CULL_MODE_FRONT, D3D12_CULL_MODE_BACK}; // CullMode's order
        for (uint32_t i = 0; i < 3; ++i)
        {
            stateDesc.RasterizerState.CullMode = cullModes[i];
            const HRESULT result = device->CreateGraphicsPipelineState(&stateDesc, IID_PPV_ARGS(&pipeline->states[i]));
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

    Pipeline *D3D12Device::createComputePipeline(const PipelineDesc &desc, Shader * /*computeShader*/, DescriptorSetLayout * /*layout*/)
    {
        logNotYet(("A compute pipeline ('" + desc.name + "')").c_str(), 6);
        return nullptr;
    }

    Pipeline *D3D12Device::createMeshPipeline(const PipelineDesc &desc, Shader * /*taskShader*/, Shader * /*meshShader*/, Shader * /*fragmentShader*/, DescriptorSetLayout * /*layout*/)
    {
        logNotYet(("A mesh shader pipeline ('" + desc.name + "')").c_str(), 8);
        return nullptr;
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

    // One queue so far: every command buffer records for it, as getQueue gives it for every queue type.
    CommandBuffer *D3D12Device::createCommandBuffer(QueueType /*queueType*/, const std::string &name)
    {
        auto *commandBuffer = new D3D12CommandBuffer(*this);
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
        delete heap;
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

    Queue *D3D12Device::getQueue(QueueType /*queueType*/)
    {
        return graphicsQueue.get();
    }

    // The compute and copy queues come with phase 6 PR 8.
    bool D3D12Device::hasAsyncCompute() const
    {
        return false;
    }

    bool D3D12Device::hasTransferQueue() const
    {
        return false;
    }

    bool D3D12Device::hasMeshShaders() const
    {
        return false;
    }

    bool D3D12Device::hasBufferInt64Atomics() const
    {
        return false;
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

    bool D3D12Device::hasTimestamps(QueueType /*queueType*/) const
    {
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

    bool D3D12Device::fillTexture(Texture * /*texture*/, const TextureLevel * /*levels*/, uint32_t /*levelCount*/)
    {
        logNotYet("fillTexture", 6);
        return false;
    }

    void D3D12Device::updateBindlessTexture(DescriptorSet * /*descriptorSet*/, uint32_t /*slot*/, Texture *texture, Sampler * /*sampler*/)
    {
        logNotYet(("A bindless texture ('" + texture->desc.name + "')").c_str(), 6);
    }

    void D3D12Device::updateBindlessStorageImage(DescriptorSet * /*descriptorSet*/, uint32_t /*slot*/, Texture *texture, uint32_t /*mip*/)
    {
        logNotYet(("A bindless storage image ('" + texture->desc.name + "')").c_str(), 6);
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

    VRAMStats D3D12Device::queryVRAMStats()
    {
        D3D12MA::Budget local = {};
        D3D12MA::Budget system = {};
        allocator->GetBudget(&local, &system);
        return {.vramBudget = local.BudgetBytes,
                .vramUsage = local.UsageBytes,
                .vramAllocated = local.Stats.AllocationBytes,
                .hostBudget = system.BudgetBytes,
                .hostUsage = system.UsageBytes};
    }

    void D3D12Device::waitIdle()
    {
        if (!graphicsQueue || !idleFence)
            return;
        ++idleValue;
        if (SUCCEEDED(graphicsQueue->getCommandQueue()->Signal(idleFence.Get(), idleValue)))
            idleFence->SetEventOnCompletion(idleValue, nullptr);
    }

    ID3D12Device10 *D3D12Device::getD3D12Device() const
    {
        return device.Get();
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
        if (severity == D3D12_MESSAGE_SEVERITY_CORRUPTION || severity == D3D12_MESSAGE_SEVERITY_ERROR)
            spdlog::error("[D3D12 validation] {} (id {})", description, static_cast<int>(id));
        else if (severity == D3D12_MESSAGE_SEVERITY_WARNING)
            spdlog::warn("[D3D12 validation] {} (id {})", description, static_cast<int>(id));
        else
            spdlog::debug("[D3D12] {}", description);
    }
}
