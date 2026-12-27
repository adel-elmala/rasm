#include "rhi/webgpu/webgpuDevice.h"
#include "core/cacheFile.h"
#include "rhi/offscreenSwapchain.h"
#include "rhi/webgpu/webgpuCommandBuffer.h"
#include "rhi/webgpu/webgpuSwapchain.h"
#include "rhi/webgpu/webgpuUtils.h"

#if !defined(__EMSCRIPTEN__)
#include "dawn/native/DawnNative.h"
#endif
#include "platform/paths.h"
#include "spdlog/spdlog.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include <algorithm>
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace rasm::rhi
{
    namespace
    {
#if !defined(__EMSCRIPTEN__)
        // The environment variable that picks Dawn's backend: d3d12 or vulkan on Windows (Dawn on lavapipe: vulkan, with the
        // Vulkan loader's VK_DRIVER_FILES naming lavapipe), metal on macOS, or null, which draws nothing and checks shaders
        // with no GPU (tools/wgsl_check.py). Unset: Dawn's choice, D3D12 on Windows and Metal on macOS.
        constexpr const char *BACKEND_VARIABLE = "RASM_WEBGPU_BACKEND";
        // Set to 1: WebGPU as a browser has it: Tint's robustness on, and none of Dawn's experimental features
        // (MultiDrawIndirect, timestamps inside passes), which a native device otherwise takes where the adapter has them.
        constexpr const char *CORE_VARIABLE = "RASM_WEBGPU_CORE";
        constexpr uint32_t BLOB_CACHE_MAGIC = 0x42475752; // "RWGB"
        constexpr uint32_t BLOB_CACHE_VERSION = 1;
        constexpr uint64_t MAX_BLOB_CACHE_BYTES = 1ull << 30;
#endif
        constexpr uint64_t NO_TIMEOUT = UINT64_MAX;
        constexpr size_t PENDING_SIGNALS = 8; // at most 2 are pending (two frames in flight, two upload batches); the rest is margin

        struct AdapterRequest
        {
            WGPUAdapter adapter = nullptr;
            std::string message;
        };

        struct DeviceRequest
        {
            WGPUDevice device = nullptr;
            std::string message;
        };

        struct ErrorScope
        {
            WGPUErrorType type = WGPUErrorType_NoError;
            std::string message;
        };
    }

    namespace
    {
        void onAdapter(WGPURequestAdapterStatus status, WGPUAdapter adapter, WGPUStringView message, void *userdata1, void * /*userdata2*/)
        {
            auto *request = static_cast<AdapterRequest *>(userdata1);
            request->adapter = status == WGPURequestAdapterStatus_Success ? adapter : nullptr;
            request->message = fromStringView(message);
        }

        void onDevice(WGPURequestDeviceStatus status, WGPUDevice device, WGPUStringView message, void *userdata1, void * /*userdata2*/)
        {
            auto *request = static_cast<DeviceRequest *>(userdata1);
            request->device = status == WGPURequestDeviceStatus_Success ? device : nullptr;
            request->message = fromStringView(message);
        }

        void onMapped(WGPUMapAsyncStatus status, WGPUStringView message, void *userdata1, void * /*userdata2*/)
        {
            auto *mapping = static_cast<ReadMapping *>(userdata1);
            mapping->status = status;
            mapping->message = fromStringView(message);
        }

        void onErrorScope(WGPUPopErrorScopeStatus /*status*/, WGPUErrorType type, WGPUStringView message, void *userdata1, void * /*userdata2*/)
        {
            auto *scope = static_cast<ErrorScope *>(userdata1);
            scope->type = type;
            scope->message = fromStringView(message);
        }

        void onIdle(WGPUQueueWorkDoneStatus /*status*/, WGPUStringView /*message*/, void * /*userdata1*/, void * /*userdata2*/) {}

#if !defined(__EMSCRIPTEN__) // a native Dawn's: a browser keeps its own cache and picks its own API
        // Dawn's blob cache (P46): a file per key in the device's cache folder (userdata), named by the key's hash, which
        // the file also holds. Dawn asks for the size first (value null), then for the bytes, and keeps what Tint and the
        // backend's compiler made from the WGSL (HLSL and DXIL, SPIR-V, the Vulkan pipeline cache), so a later run makes its
        // pipelines without compiling. Dawn may call from several threads: each write renames a whole file.
        // The first call keeps the bytes it read for the second (Dawn makes both on one thread), so a file another process
        // writes in between cannot change the size Dawn asked for.
        size_t loadBlob(const void *key, size_t keySize, void *value, size_t valueSize, void *userdata)
        {
            thread_local CacheKey loadedKey;
            thread_local std::vector<uint8_t> loaded;
            CacheKey hash;
            hashBytes(hash, key, keySize);
            if (value == nullptr || hash != loadedKey)
            {
                loaded.clear();
                loadedKey = hash;
                if (readCacheFile(*static_cast<const std::filesystem::path *>(userdata) / toHex(hash), BLOB_CACHE_MAGIC, BLOB_CACHE_VERSION, hash, loaded) != CacheFileStatus::OK)
                    loaded.clear();
            }
            if (value == nullptr)
                return loaded.size();
            if (valueSize != loaded.size())
                return 0;
            std::memcpy(value, loaded.data(), loaded.size());
            loadedKey = {};
            loaded = std::vector<uint8_t>();
            return valueSize;
        }

        void storeBlob(const void *key, size_t keySize, const void *value, size_t valueSize, void *userdata)
        {
            CacheKey hash;
            hashBytes(hash, key, keySize);
            writeCacheFile(*static_cast<const std::filesystem::path *>(userdata) / toHex(hash), BLOB_CACHE_MAGIC, BLOB_CACHE_VERSION, hash, value, valueSize);
        }

        // Where Dawn looks for the Vulkan loader (vulkan-1.dll), DXC and the D3D12 debug layer besides its own and the
        // executable's folder: the system's. Its last fallback, a bare name, fails on Windows (LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR
        // takes full paths only), so without this Dawn finds no Vulkan.
        std::string getSystemFolder()
        {
#if defined(_WIN32)
            char folder[MAX_PATH] = {};
            const UINT length = GetSystemDirectoryA(folder, MAX_PATH);
            return length > 0 && length < MAX_PATH ? std::string(folder, length) + "\\" : std::string();
#else
            return {};
#endif
        }

        std::string getEnvironment(const char *name)
        {
#if defined(_WIN32)
            char *value = nullptr;
            size_t length = 0;
            if (_dupenv_s(&value, &length, name) != 0 || value == nullptr)
                return {};
            std::string result(value);
            std::free(value); // NOLINT(cppcoreguidelines-no-malloc): _dupenv_s allocates with malloc
            return result;
#else
            const char *value = std::getenv(name); // NOLINT(concurrency-mt-unsafe): read once, when the device is made
            return value != nullptr ? value : "";
#endif
        }

        WGPUBackendType getRequestedBackend()
        {
            const std::string value = getEnvironment(BACKEND_VARIABLE);
            if (value.empty())
                return WGPUBackendType_Undefined;
            if (value == "d3d12")
                return WGPUBackendType_D3D12;
            if (value == "vulkan")
                return WGPUBackendType_Vulkan;
            if (value == "metal")
                return WGPUBackendType_Metal;
            if (value == "null")
                return WGPUBackendType_Null;
            spdlog::warn("{}={}: expected d3d12, vulkan, metal or null; Dawn picks its backend.", BACKEND_VARIABLE, value);
            return WGPUBackendType_Undefined;
        }

#endif

        WGPUTextureUsage getTextureUsage(const TextureDesc &desc)
        {
            WGPUTextureUsage usage = WGPUTextureUsage_CopyDst;
            switch (desc.usage)
            {
            case TextureUsage::COLOR_ATTACHMENT:
            case TextureUsage::DEPTH_STENCIL_ATTACHMENT:
            case TextureUsage::TRANSIENT_ATTACHMENT:
            case TextureUsage::INPUT_ATTACHMENT:
                usage |= WGPUTextureUsage_RenderAttachment;
                break;
            case TextureUsage::SAMPLED_COLOR_ATTACHMENT:
            case TextureUsage::SAMPLED_DEPTH_ATTACHMENT:
                usage |= WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding;
                break;
            case TextureUsage::STORAGE:
            case TextureUsage::SAMPLED_STORAGE:
                usage |= WGPUTextureUsage_StorageBinding | WGPUTextureUsage_TextureBinding;
                break;
            default:
                usage |= WGPUTextureUsage_TextureBinding;
                break;
            }
            if (desc.readable)
                usage |= WGPUTextureUsage_CopySrc;
            return usage;
        }

        WGPUAddressMode toAddressMode(AddressMode mode)
        {
            switch (mode)
            {
            case AddressMode::MIRRORED_REPEAT:
                return WGPUAddressMode_MirrorRepeat;
            case AddressMode::CLAMP_TO_EDGE:
                return WGPUAddressMode_ClampToEdge;
            default:
                return WGPUAddressMode_Repeat;
            }
        }

        WGPUPrimitiveTopology toTopology(PrimitiveTopology topology)
        {
            switch (topology)
            {
            case PrimitiveTopology::LINE_LIST:
                return WGPUPrimitiveTopology_LineList;
            case PrimitiveTopology::POINT_LIST:
                return WGPUPrimitiveTopology_PointList;
            case PrimitiveTopology::TRIANGLE_STRIP:
                return WGPUPrimitiveTopology_TriangleStrip;
            case PrimitiveTopology::LINE_STRIP:
                return WGPUPrimitiveTopology_LineStrip;
            default:
                return WGPUPrimitiveTopology_TriangleList;
            }
        }

        // As D3D12's toBlendDesc: premultiplied colors, the modes that mix adding and blending per color.
        WGPUBlendState getBlendState(BlendMode mode, uint32_t color)
        {
            bool additive = mode == BlendMode::ADDITIVE;
            if (mode == BlendMode::WEIGHTED || mode == BlendMode::WEIGHTED_MOTION)
                additive = color != 1;
            if (mode == BlendMode::ADDITIVE_COLOR)
                additive = color == 0;
            const bool additiveColor = additive || (mode == BlendMode::WEIGHTED_MOTION && color == 1);
            return {.color = {.operation = WGPUBlendOperation_Add, .srcFactor = WGPUBlendFactor_One, .dstFactor = additiveColor ? WGPUBlendFactor_One : WGPUBlendFactor_OneMinusSrcAlpha},
                    .alpha = {.operation = WGPUBlendOperation_Add, .srcFactor = WGPUBlendFactor_One, .dstFactor = additive ? WGPUBlendFactor_One : WGPUBlendFactor_OneMinusSrcAlpha}};
        }

        // Every limit the adapter has, so the device gets the adapter's largest buffers and bindings, not WebGPU's defaults.
        void logAdapter(WGPUAdapter adapter, const WGPULimits &limits, bool timestamps)
        {
            WGPUAdapterInfo info = {};
            wgpuAdapterGetInfo(adapter, &info);
#if defined(__EMSCRIPTEN__)
            spdlog::info("WebGPU adapter: {} {} {} (the browser's), GPU timers {}, indirect-first-instance {}", fromStringView(info.vendor), fromStringView(info.architecture),
                         fromStringView(info.description), timestamps ? "yes" : "no", wgpuAdapterHasFeature(adapter, WGPUFeatureName_IndirectFirstInstance) ? "yes" : "no");
#else
            spdlog::info("WebGPU adapter: {} (Dawn on {}, {}), GPU timers {}, indirect-first-instance {}, MultiDrawIndirect {} (Dawn, experimental)",
                         fromStringView(info.device), getBackendName(info.backendType), fromStringView(info.description), timestamps ? "yes" : "no",
                         wgpuAdapterHasFeature(adapter, WGPUFeatureName_IndirectFirstInstance) ? "yes" : "no",
                         wgpuAdapterHasFeature(adapter, WGPUFeatureName_MultiDrawIndirect) ? "yes" : "no");
#endif
            spdlog::info("WebGPU limits: {} storage buffers, {} sampled textures, {} samplers and {} storage textures per stage, {} bytes per storage binding, {} "
                         "bytes per buffer, {} bind groups, {} dynamic uniform buffers, uniform offsets at {} bytes, {} immediate bytes",
                         limits.maxStorageBuffersPerShaderStage, limits.maxSampledTexturesPerShaderStage, limits.maxSamplersPerShaderStage,
                         limits.maxStorageTexturesPerShaderStage, limits.maxStorageBufferBindingSize, limits.maxBufferSize, limits.maxBindGroups,
                         limits.maxDynamicUniformBuffersPerPipelineLayout, limits.minUniformBufferOffsetAlignment, limits.maxImmediateSize);
            wgpuAdapterInfoFreeMembers(info);
        }
    }

    WebGPUDevice::~WebGPUDevice()
    {
        waitIdle();
        graphicsQueue.reset();
        bindings.reset();
        if (queue != nullptr)
            wgpuQueueRelease(queue);
        if (device != nullptr)
        {
            wgpuDeviceDestroy(device);
            wgpuDeviceRelease(device);
        }
        if (adapter != nullptr)
            wgpuAdapterRelease(adapter);
        // The device's last callbacks (its loss, on destroy) run here, while their userdata still exists.
        if (instance != nullptr)
        {
            wgpuInstanceProcessEvents(instance);
            wgpuInstanceRelease(instance);
        }
    }

    std::unique_ptr<Device> createWebGPUDevice(const DeviceDesc &desc)
    {
        auto device = std::make_unique<WebGPUDevice>();
        if (!device->initialize(desc))
            return nullptr;
        return device;
    }

    bool WebGPUDevice::initialize(const DeviceDesc &desc)
    {
        if (desc.window != nullptr)
            window = *desc.window;
        if (!createInstance(desc))
            return false;
#if defined(__EMSCRIPTEN__)
        const WGPUBackendType backend = WGPUBackendType_Undefined;
#else
        const WGPUBackendType backend = getRequestedBackend();
#endif
        // A CPU driver (lavapipe) is a fallback adapter, which Dawn gives only when asked for one.
        if (!requestAdapter(backend, false) && !requestAdapter(backend, true))
        {
            spdlog::error("WebGPU: no adapter{}{}.", backend == WGPUBackendType_Undefined ? "" : " on ", backend == WGPUBackendType_Undefined ? "" : getBackendName(backend));
            return false;
        }
        if (!requestDevice(desc.cacheDir))
            return false;
        queue = wgpuDeviceGetQueue(device);
        graphicsQueue = std::make_unique<WebGPUQueue>(*this);
        // Each indirect draw names its instance row in its first instance (D6), which WebGPU ignores, drawing nothing,
        // without indirect-first-instance.
        if (!wgpuDeviceHasFeature(device, WGPUFeatureName_IndirectFirstInstance))
        {
            spdlog::error("WebGPU: the adapter lacks indirect-first-instance, which tier B's indirect draws need.");
            return false;
        }
        bindings = std::make_unique<WebGPUBindings>();
        // Dawn's Null backend runs Tint for rasm-cook's WGSL check: its 16 sampled textures are fewer than tier B's layouts take.
        if (!bindings->initialize(device, queue, limits, float32Filterable, backend != WGPUBackendType_Null))
        {
            spdlog::error("WebGPU: failed to create tier B's bind group layouts.");
            return false;
        }

        // A copy's rows start at multiples of 256 bytes; a buffer shaders reach is at most a pool, the largest storage
        // binding in whole pool ranges. Tier B binds each pass's textures and has no indirect draw count.
        facts.copyOffsetAlignment = 16;
        facts.copyRowAlignment = 256;
        facts.indirectDrawStride = 20;
        facts.maxStorageBufferBytes = std::min(limits.maxStorageBufferBindingSize, limits.maxBufferSize) / POOL_ALIGNMENT * POOL_ALIGNMENT;
        facts.passTextures = true;
        facts.indirectDrawCount = false;
        facts.placedTextures = false;
        return true;
    }

    // TimedWaitAny lets a wait take a timeout (fences, maps). enableValidation turns on the backend's own validation under
    // Dawn (the Vulkan layers, the D3D12 debug layer); Dawn's log lines reach spdlog.
    // In a page a wait with a timeout, or for a future not yet complete, suspends the program and gives the thread back to the
    // browser, which needs Emscripten's JSPI or Asyncify at link time.
    bool WebGPUDevice::createInstance([[maybe_unused]] const DeviceDesc &desc)
    {
        const WGPUInstanceFeatureName features[] = {WGPUInstanceFeatureName_TimedWaitAny};
        WGPUInstanceDescriptor instanceDesc = {.requiredFeatureCount = 1, .requiredFeatures = features};
#if !defined(__EMSCRIPTEN__)
        dawn::native::DawnInstanceDescriptor dawnDesc;
        const std::string systemFolder = getSystemFolder();
        const char *searchPaths[] = {systemFolder.c_str()};
        dawnDesc.additionalRuntimeSearchPathsCount = systemFolder.empty() ? 0 : 1;
        dawnDesc.additionalRuntimeSearchPaths = searchPaths;
        dawnDesc.backendValidationLevel = desc.enableValidation ? dawn::native::BackendValidationLevel::Full : dawn::native::BackendValidationLevel::Disabled;
        dawnDesc.loggingCallbackInfo = {.callback = onLog, .userdata1 = this};
        instanceDesc.nextInChain = reinterpret_cast<WGPUChainedStruct *>(&dawnDesc);
#endif
        instance = wgpuCreateInstance(&instanceDesc);
        if (instance == nullptr)
        {
            spdlog::error("WebGPU: failed to create the instance.");
            return false;
        }
        return true;
    }

    // Dawn compiles HLSL with DXC on D3D12 when dxcompiler.dll is beside the executable (use_dxc), FXC otherwise.
    bool WebGPUDevice::requestAdapter(WGPUBackendType backend, bool fallback)
    {
        WGPURequestAdapterOptions options = {.featureLevel = WGPUFeatureLevel_Core,
                                             .powerPreference = WGPUPowerPreference_HighPerformance,
                                             .forceFallbackAdapter = fallback,
                                             .backendType = backend};
#if !defined(__EMSCRIPTEN__)
        // allow_unsafe_apis lists Dawn's experimental features, which requestDevice takes where they help (not with
        // RASM_WEBGPU_CORE=1).
        const char *adapterToggles[] = {"use_dxc", "allow_unsafe_apis"};
        const bool core = getEnvironment(CORE_VARIABLE) == "1";
        WGPUDawnTogglesDescriptor toggles = {.chain = {.sType = WGPUSType_DawnTogglesDescriptor}, .enabledToggleCount = core ? 1u : 2u, .enabledToggles = adapterToggles};
        options.nextInChain = &toggles.chain;
#endif
        AdapterRequest request;
        const WGPURequestAdapterCallbackInfo callback = {.mode = WGPUCallbackMode_WaitAnyOnly, .callback = onAdapter, .userdata1 = &request};
        if (!wait(wgpuInstanceRequestAdapter(instance, &options, callback), NO_TIMEOUT) || request.adapter == nullptr)
            return false;
        adapter = request.adapter;
        return true;
    }

    // The optional features tier B uses when the adapter has them (development plan, phase 6), and the adapter's limits.
    // Timestamps are not quantized: they measure frames. The device's errors are logged as validation errors, which the
    // scripts count.
    bool WebGPUDevice::requestDevice([[maybe_unused]] const std::string &cacheDir)
    {
        WGPULimits adapterLimits = WGPU_LIMITS_INIT;
        wgpuAdapterGetLimits(adapter, &adapterLimits);
        std::vector<WGPUFeatureName> features;
        const WGPUFeatureName optional[] = {WGPUFeatureName_TimestampQuery, WGPUFeatureName_IndirectFirstInstance, WGPUFeatureName_Depth32FloatStencil8,
                                            WGPUFeatureName_TextureCompressionBC, WGPUFeatureName_TextureCompressionETC2, WGPUFeatureName_TextureCompressionASTC,
                                            WGPUFeatureName_Float32Filterable, WGPUFeatureName_TextureFormatsTier1,
#if !defined(__EMSCRIPTEN__) // Dawn's experimental ones, which no browser gives a page
                                            WGPUFeatureName_MultiDrawIndirect, WGPUFeatureName_ChromiumExperimentalTimestampQueryInsidePasses
#endif
        };
        WGPUAdapterInfo info = {};
        wgpuAdapterGetInfo(adapter, &info);
        backendType = info.backendType;
        [[maybe_unused]] const uint32_t vendorID = info.vendorID;
        [[maybe_unused]] const uint32_t deviceID = info.deviceID;
        wgpuAdapterInfoFreeMembers(info);
        // No GPU timers on Metal: an Apple GPU skips the empty passes that write the timestamps (D82). Nor in a page, which
        // cannot tell what the browser runs on.
#if !defined(__EMSCRIPTEN__)
        timestamps = wgpuAdapterHasFeature(adapter, WGPUFeatureName_TimestampQuery) && backendType != WGPUBackendType_Metal;
#endif
        logAdapter(adapter, adapterLimits, timestamps);
        // MultiDrawIndirect only on Dawn's Vulkan backend: on its D3D12 backend Dawn checks each multi-draw's records in a
        // compute pass first, which cost 09's GPU frame 0.2 ms (every scene and shadow pass longer) for 0.5 ms less CPU work.
        for (WGPUFeatureName feature : optional)
        {
            if (wgpuAdapterHasFeature(adapter, feature) && (feature != WGPUFeatureName_MultiDrawIndirect || backendType != WGPUBackendType_D3D12))
                features.push_back(feature);
        }
        WGPUDeviceDescriptor deviceDesc = {.label = toStringView("RASM Device"), .requiredFeatureCount = features.size(), .requiredFeatures = features.data(), .requiredLimits = &adapterLimits};
#if !defined(__EMSCRIPTEN__)
        // Without Tint's robustness every buffer and texture read is the shader's own, as on Vulkan and D3D12: its bounds
        // checks on each pool word cost the scene passes about a third (05's Scene 1 3.4 ms with them, 2.3 without, Dawn on
        // D3D12), and make DXC's input larger. Only on Dawn's D3D12 backend: on its Vulkan backend Dawn then gives each
        // pipeline a VkPipelineRobustnessCreateInfo without the pipelineRobustness feature, which Vulkan's validation
        // reports (B55), and on its Metal backend they cost little (05 13 %, 11 7 %, 09 none). A browser always keeps them:
        // RASM_WEBGPU_CORE=1 does too.
        const char *disabledToggles[] = {"timestamp_quantization"};
        const char *enabledToggles[] = {"disable_robustness"};
        const bool robust = getEnvironment(CORE_VARIABLE) == "1" || backendType != WGPUBackendType_D3D12;
        WGPUDawnTogglesDescriptor toggles = {.chain = {.sType = WGPUSType_DawnTogglesDescriptor},
                                             .enabledToggleCount = robust ? 0u : 1u,
                                             .enabledToggles = enabledToggles,
                                             .disabledToggleCount = 1,
                                             .disabledToggles = disabledToggles};
        // Dawn's blob cache in a folder per adapter of the renderer's cache folder (P46).
        WGPUDawnCacheDeviceDescriptor cacheDesc = {.chain = {.sType = WGPUSType_DawnCacheDeviceDescriptor}, .loadDataFunction = loadBlob, .storeDataFunction = storeBlob, .functionUserdata = &blobFolder};
        if (!cacheDir.empty())
        {
            blobFolder = pathFromUtf8(cacheDir) / fmt::format("webgpu-{}-{:04x}-{:04x}", backendType == WGPUBackendType_D3D12 ? "d3d12" : backendType == WGPUBackendType_Metal ? "metal"
                                                                                                                                                                               : "vulkan",
                                                              vendorID, deviceID);
            std::error_code error;
            std::filesystem::create_directories(blobFolder, error);
            if (error)
                blobFolder.clear();
            else
            {
                pruneCacheFolder(blobFolder, MAX_BLOB_CACHE_BYTES);
                toggles.chain.next = &cacheDesc.chain;
            }
        }
        deviceDesc.nextInChain = &toggles.chain;
#endif
        deviceDesc.defaultQueue.label = toStringView("RASM Queue");
        deviceDesc.deviceLostCallbackInfo = {.mode = WGPUCallbackMode_AllowSpontaneous, .callback = onLost, .userdata1 = this};
        deviceDesc.uncapturedErrorCallbackInfo = {.callback = onError, .userdata1 = this};
        DeviceRequest request;
        const WGPURequestDeviceCallbackInfo callback = {.mode = WGPUCallbackMode_WaitAnyOnly, .callback = onDevice, .userdata1 = &request};
        if (!wait(wgpuAdapterRequestDevice(adapter, &deviceDesc, callback), NO_TIMEOUT) || request.device == nullptr)
        {
            spdlog::error("WebGPU: failed to create the device: {}", request.message);
            return false;
        }
        device = request.device;
        limits = WGPU_LIMITS_INIT;
        wgpuDeviceGetLimits(device, &limits);
        float32Filterable = wgpuDeviceHasFeature(device, WGPUFeatureName_Float32Filterable);
#if !defined(__EMSCRIPTEN__)
        multiDraw = wgpuDeviceHasFeature(device, WGPUFeatureName_MultiDrawIndirect);
        timestampsInPasses = timestamps && wgpuDeviceHasFeature(device, WGPUFeatureName_ChromiumExperimentalTimestampQueryInsidePasses);
#endif
        return true;
    }

#if !defined(__EMSCRIPTEN__)
    void WebGPUDevice::onLog(WGPULoggingType type, WGPUStringView message, void * /*userdata1*/, void * /*userdata2*/)
    {
        if (type == WGPULoggingType_Error)
            spdlog::error("[WebGPU] {}", fromStringView(message));
        else if (type == WGPULoggingType_Warning)
            spdlog::warn("[WebGPU] {}", fromStringView(message));
        else
            spdlog::debug("[WebGPU] {}", fromStringView(message));
    }

#endif

    void WebGPUDevice::onError(const WGPUDevice * /*device*/, WGPUErrorType type, WGPUStringView message, void * /*userdata1*/, void * /*userdata2*/)
    {
        spdlog::error("[WebGPU validation] {}: {}", type == WGPUErrorType_Validation ? "validation" : type == WGPUErrorType_OutOfMemory ? "out of memory"
                                                                                                                                        : "internal",
                      fromStringView(message));
    }

    void WebGPUDevice::onLost(const WGPUDevice * /*device*/, WGPUDeviceLostReason reason, WGPUStringView message, void *userdata1, void * /*userdata2*/)
    {
        auto *self = static_cast<WebGPUDevice *>(userdata1);
        self->lost = true;
        if (reason != WGPUDeviceLostReason_Destroyed && reason != WGPUDeviceLostReason_CallbackCancelled)
            spdlog::error("WebGPU: the device was lost: {}", fromStringView(message));
    }

    bool WebGPUDevice::wait(WGPUFuture future, uint64_t timeout)
    {
        WGPUFutureWaitInfo info = {.future = future};
        const WGPUWaitStatus status = wgpuInstanceWaitAny(instance, 1, &info, timeout);
        if (status == WGPUWaitStatus_Error)
            spdlog::error("WebGPU: a wait for a future failed.");
#if defined(__EMSCRIPTEN__)
        // Emscripten's port keeps a future until a wait with a timeout sees it, so a poll that found it done waits once more.
        if (timeout == 0 && status == WGPUWaitStatus_Success && info.completed)
            wgpuInstanceWaitAny(instance, 1, &info, NO_TIMEOUT);
#endif
        return status == WGPUWaitStatus_Success && info.completed;
    }

    // The validation errors of what was made since the scope was pushed: one error naming the object, and false.
    bool WebGPUDevice::popErrorScope(const char *what, const std::string &name)
    {
        ErrorScope scope;
        const WGPUPopErrorScopeCallbackInfo callback = {.mode = WGPUCallbackMode_WaitAnyOnly, .callback = onErrorScope, .userdata1 = &scope};
        if (!wait(wgpuDevicePopErrorScope(device, callback), NO_TIMEOUT))
            return false;
        if (scope.type == WGPUErrorType_NoError)
            return true;
        spdlog::error("WebGPU: failed to create the {} '{}': {}", what, name, scope.message);
        return false;
    }

    WGPUTextureView WebGPUDevice::createView(WGPUTexture texture, WGPUTextureFormat format, WGPUTextureViewDimension dimension, uint32_t layer, const std::string &name)
    {
        const WGPUTextureViewDescriptor viewDesc = {.label = toStringView(name),
                                                    .format = format,
                                                    .dimension = dimension,
                                                    .baseMipLevel = 0,
                                                    .mipLevelCount = dimension == WGPUTextureViewDimension_2D ? 1u : WGPU_MIP_LEVEL_COUNT_UNDEFINED,
                                                    .baseArrayLayer = layer,
                                                    .arrayLayerCount = dimension == WGPUTextureViewDimension_Cube ? CUBE_FACES : 1u,
                                                    .aspect = WGPUTextureAspect_All};
        return wgpuTextureCreateView(texture, &viewDesc);
    }

    // A buffer shaders reach is a range of a storage pool, its GPU reference the pool's slot and the range's offset. A
    // TRANSFER buffer is a buffer of its own: a copy source the queue writes (WebGPUBuffer::hostCopy), or one the host
    // maps to read.
    Buffer *WebGPUDevice::createBuffer(const BufferDesc &desc)
    {
        if (desc.usage != BufferUsage::TRANSFER)
        {
            auto *buffer = new WebGPUBuffer();
            buffer->desc = desc;
            if (!bindings->allocate(*buffer))
            {
                delete buffer;
                return nullptr;
            }
            buffer->gpuReference = (static_cast<uint64_t>(buffer->pool) << 32) | buffer->offset;
            if (desc.hostVisible)
                buffer->hostCopy.resize(buffer->rangeSize);
            buffer->mapped = desc.hostVisible || desc.hostReadable;
            return buffer;
        }
        WGPUBufferUsage usage = WGPUBufferUsage_CopySrc | WGPUBufferUsage_CopyDst;
        if (desc.hostReadable)
            usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
        // Sizes are multiples of 4 bytes, as WebGPU's copies and writes are.
        const uint64_t size = std::max<uint64_t>((desc.size + 3) & ~uint64_t{3}, 4);
        const WGPUBufferDescriptor bufferDesc = {.label = toStringView(desc.name), .usage = usage, .size = size};
        pushErrorScope();
        auto *buffer = new WebGPUBuffer();
        buffer->desc = desc;
        buffer->buffer = wgpuDeviceCreateBuffer(device, &bufferDesc);
        if (!popErrorScope("buffer", desc.name) || buffer->buffer == nullptr)
        {
            destroyBuffer(buffer);
            return nullptr;
        }
        if (desc.hostVisible && !desc.hostReadable)
            buffer->hostCopy.resize(size);
        buffer->mapped = desc.hostVisible || desc.hostReadable;
        return buffer;
    }

    // Attachments, and textures copied into; sampling and storage come with the bind groups (phase 6 PR 10). An sRGB
    // texture with an encoded view also has a UNORM view of its bytes.
    Texture *WebGPUDevice::createTexture(const TextureDesc &desc)
    {
        const WGPUTextureFormat format = toWGPUFormat(desc.format);
        if (format == WGPUTextureFormat_Undefined)
        {
            spdlog::error("WebGPU: the texture '{}' has a format WebGPU has no texture of ({}).", desc.name, static_cast<uint32_t>(desc.format));
            return nullptr;
        }
        auto *texture = new WebGPUTexture();
        texture->desc = desc;
        texture->mipLevels = getMipLevelCount(desc);
        texture->format = format;
        texture->viewFormat = format;
        const WGPUTextureFormat encoded = desc.encodedView && !desc.cube ? getEncodedFormat(format) : WGPUTextureFormat_Undefined;
        const WGPUTextureDescriptor textureDesc = {.label = toStringView(desc.name),
                                                   .usage = getTextureUsage(desc),
                                                   .dimension = WGPUTextureDimension_2D,
                                                   .size = {.width = desc.width, .height = desc.height, .depthOrArrayLayers = desc.cube ? CUBE_FACES : 1u},
                                                   .format = format,
                                                   .mipLevelCount = texture->mipLevels,
                                                   .sampleCount = std::max(desc.samples, 1u),
                                                   .viewFormatCount = encoded != WGPUTextureFormat_Undefined ? 1u : 0u,
                                                   .viewFormats = &encoded};
        pushErrorScope();
        texture->texture = wgpuDeviceCreateTexture(device, &textureDesc);
        if (!popErrorScope("texture", desc.name) || texture->texture == nullptr || !createViews(*texture))
        {
            destroyTexture(texture);
            return nullptr;
        }
        // WebGPU tells no allocation size: the texels', without the driver's padding or compression (D86).
        for (uint32_t mip = 0; mip < texture->mipLevels; ++mip)
            texture->memoryBytes += getTextureLevelSize(desc.format, std::max(desc.width >> mip, 1u), std::max(desc.height >> mip, 1u));
        texture->memoryBytes *= uint64_t{textureDesc.size.depthOrArrayLayers} * textureDesc.sampleCount;
        return texture;
    }

    bool WebGPUDevice::createViews(WebGPUTexture &texture)
    {
        const TextureDesc &desc = texture.desc;
        texture.view = createView(texture.texture, texture.viewFormat, desc.cube ? WGPUTextureViewDimension_Cube : WGPUTextureViewDimension_2D, 0, desc.name);
        // What a pass's texture group binds: every mip, and only the depth of a depth texture.
        if ((getTextureUsage(desc) & WGPUTextureUsage_TextureBinding) != 0)
        {
            const WGPUTextureViewDescriptor sampledDesc = {.label = toStringView(desc.name),
                                                           .format = texture.viewFormat,
                                                           .dimension = desc.cube ? WGPUTextureViewDimension_Cube : WGPUTextureViewDimension_2D,
                                                           .mipLevelCount = WGPU_MIP_LEVEL_COUNT_UNDEFINED,
                                                           .arrayLayerCount = desc.cube ? CUBE_FACES : 1u,
                                                           .aspect = isDepthFormat(desc.format) ? WGPUTextureAspect_DepthOnly : WGPUTextureAspect_All};
            texture.sampledView = wgpuTextureCreateView(texture.texture, &sampledDesc);
        }
        if (desc.encodedView && !desc.cube && getEncodedFormat(texture.format) != WGPUTextureFormat_Undefined)
            texture.encodedView = createView(texture.texture, getEncodedFormat(texture.format), WGPUTextureViewDimension_2D, 0, desc.name + " (encoded)");
        if (desc.cube)
        {
            for (uint32_t face = 0; face < CUBE_FACES; ++face)
                texture.faceViews[face] = createView(texture.texture, texture.viewFormat, WGPUTextureViewDimension_2D, face, desc.name + " face " + std::to_string(face));
        }
        return texture.view != nullptr;
    }

    MemoryRequirements WebGPUDevice::getTextureMemoryRequirements(const TextureDesc & /*desc*/)
    {
        return {};
    }

    // WebGPU has no placed resources (DeviceFacts::placedTextures): the render graph's transient targets get textures of
    // their own, and alias nothing.
    Heap *WebGPUDevice::createHeap(uint64_t /*size*/, uint64_t /*alignment*/, uint32_t /*heapKind*/, const std::string &name)
    {
        spdlog::error("WebGPU has no heaps of placed textures ('{}').", name);
        return nullptr;
    }

    Texture *WebGPUDevice::createPlacedTexture(const TextureDesc &desc, Heap * /*heap*/, uint64_t /*offset*/)
    {
        spdlog::error("WebGPU has no placed textures ('{}').", desc.name);
        return nullptr;
    }

    Sampler *WebGPUDevice::createSampler(const SamplerDesc &desc)
    {
        const WGPUSamplerDescriptor samplerDesc = {.label = toStringView(desc.name),
                                                   .addressModeU = toAddressMode(desc.addressU),
                                                   .addressModeV = toAddressMode(desc.addressV),
                                                   .addressModeW = toAddressMode(desc.addressU),
                                                   .magFilter = desc.magFilter == Filter::LINEAR ? WGPUFilterMode_Linear : WGPUFilterMode_Nearest,
                                                   .minFilter = desc.minFilter == Filter::LINEAR ? WGPUFilterMode_Linear : WGPUFilterMode_Nearest,
                                                   .mipmapFilter = desc.mipFilter == Filter::LINEAR ? WGPUMipmapFilterMode_Linear : WGPUMipmapFilterMode_Nearest,
                                                   .lodMinClamp = 0.0f,
                                                   .lodMaxClamp = 1000.0f,
                                                   .maxAnisotropy = static_cast<uint16_t>(std::clamp(desc.maxAnisotropy, 1.0f, 16.0f))};
        auto *sampler = new WebGPUSampler();
        sampler->desc = desc;
        sampler->sampler = wgpuDeviceCreateSampler(device, &samplerDesc);
        if (sampler->sampler == nullptr)
        {
            spdlog::error("WebGPU: failed to create the sampler '{}'.", desc.name);
            delete sampler;
            return nullptr;
        }
        return sampler;
    }

    // The code is WGSL text (ShaderCompiler::Target::WGSL); Dawn's Tint checks it here, and its messages name the line.
    Shader *WebGPUDevice::createShader(const ShaderDesc &desc)
    {
        const std::string code(desc.code.begin(), desc.code.end());
        WGPUShaderSourceWGSL source = {.chain = {.sType = WGPUSType_ShaderSourceWGSL}, .code = toStringView(code)};
        const WGPUShaderModuleDescriptor moduleDesc = {.nextInChain = &source.chain, .label = toStringView(desc.name)};
        pushErrorScope();
        auto *shader = new WebGPUShader();
        shader->desc = desc;
        shader->depthOrSample = code.find("frag_depth") != std::string::npos || code.find("sample_index") != std::string::npos;
        shader->module = wgpuDeviceCreateShaderModule(device, &moduleDesc);
        if (!popErrorScope("shader", desc.name) || shader->module == nullptr)
        {
            destroyShader(shader);
            return nullptr;
        }
        return shader;
    }

    // One render pipeline per CullMode. Front faces turn counter-clockwise, as on Vulkan and D3D12; depth tests GREATER_EQUAL
    // (reversed depth).
    Pipeline *WebGPUDevice::createGraphicsPipeline(const PipelineDesc &desc, Shader *vertexShader, Shader *fragmentShader, DescriptorSetLayout * /*layout*/)
    {
        const uint32_t colorCount = colorAttachmentCount(desc.colorAttachmentFormats);
        WGPUBlendState blends[MAX_COLOR_ATTACHMENTS] = {};
        WGPUColorTargetState targets[MAX_COLOR_ATTACHMENTS] = {};
        for (uint32_t i = 0; i < colorCount; ++i)
        {
            blends[i] = getBlendState(desc.blendMode, i);
            targets[i] = {.format = toWGPUFormat(desc.colorAttachmentFormats[i]), .blend = desc.blendMode != BlendMode::NONE ? &blends[i] : nullptr, .writeMask = WGPUColorWriteMask_All};
        }
        const bool hasDepth = desc.depthStencilAttachmentFormat != Format::UNKNOWN;
        const WGPUDepthStencilState depthStencil = {.format = toWGPUFormat(desc.depthStencilAttachmentFormat),
                                                    .depthWriteEnabled = desc.depthWrite ? WGPUOptionalBool_True : WGPUOptionalBool_False,
                                                    .depthCompare = desc.depthTest ? WGPUCompareFunction_GreaterEqual : WGPUCompareFunction_Always};
        const std::string vertexEntry = vertexShader->desc.entryPoint;
        const std::string fragmentEntry = fragmentShader != nullptr ? fragmentShader->desc.entryPoint : std::string();
        const WGPUFragmentState fragment = {.module = fragmentShader != nullptr ? static_cast<WebGPUShader *>(fragmentShader)->module : nullptr,
                                            .entryPoint = toStringView(fragmentEntry),
                                            .targetCount = colorCount,
                                            .targets = targets};
        const PrimitiveTopology topology = desc.topology;
        const bool strip = topology == PrimitiveTopology::TRIANGLE_STRIP || topology == PrimitiveTopology::LINE_STRIP;
        WGPURenderPipelineDescriptor pipelineDesc = {.label = toStringView(desc.name),
                                                     .layout = bindings->getPipelineLayout(LayoutKind::RENDER),
                                                     .vertex = {.module = static_cast<WebGPUShader *>(vertexShader)->module, .entryPoint = toStringView(vertexEntry)},
                                                     .primitive = {.topology = toTopology(topology),
                                                                   .stripIndexFormat = strip ? WGPUIndexFormat_Uint32 : WGPUIndexFormat_Undefined,
                                                                   .frontFace = WGPUFrontFace_CCW},
                                                     .depthStencil = hasDepth ? &depthStencil : nullptr,
                                                     .multisample = {.count = std::max(desc.samples, 1u), .mask = 0xFFFFFFFF, .alphaToCoverageEnabled = desc.alphaToCoverage},
                                                     .fragment = fragmentShader != nullptr ? &fragment : nullptr};
        auto *pipeline = new WebGPUPipeline();
        pipeline->desc = desc;
        pipeline->depthOrSample = fragmentShader != nullptr && static_cast<WebGPUShader *>(fragmentShader)->depthOrSample;
        const WGPUCullMode cullModes[3] = {WGPUCullMode_None, WGPUCullMode_Front, WGPUCullMode_Back}; // CullMode's order
        pushErrorScope();
        for (uint32_t i = 0; i < 3; ++i)
        {
            pipelineDesc.primitive.cullMode = cullModes[i];
            pipeline->render[i] = wgpuDeviceCreateRenderPipeline(device, &pipelineDesc);
        }
        if (!popErrorScope("graphics pipeline", desc.name))
        {
            destroyPipeline(pipeline);
            return nullptr;
        }
        return pipeline;
    }

    // The compute layout: the pools read-write.
    Pipeline *WebGPUDevice::createComputePipeline(const PipelineDesc &desc, Shader *computeShader, DescriptorSetLayout * /*layout*/)
    {
        const std::string entry = computeShader->desc.entryPoint;
        const WGPUComputePipelineDescriptor pipelineDesc = {.label = toStringView(desc.name),
                                                            .layout = bindings->getPipelineLayout(LayoutKind::COMPUTE),
                                                            .compute = {.module = static_cast<WebGPUShader *>(computeShader)->module, .entryPoint = toStringView(entry)}};
        auto *pipeline = new WebGPUPipeline();
        pipeline->desc = desc;
        pushErrorScope();
        pipeline->compute = wgpuDeviceCreateComputePipeline(device, &pipelineDesc);
        if (!popErrorScope("compute pipeline", desc.name) || pipeline->compute == nullptr)
        {
            destroyPipeline(pipeline);
            return nullptr;
        }
        return pipeline;
    }

    Pipeline *WebGPUDevice::createMeshPipeline(const PipelineDesc &desc, Shader * /*taskShader*/, Shader * /*meshShader*/, Shader * /*fragmentShader*/, DescriptorSetLayout * /*layout*/)
    {
        spdlog::error("WebGPU has no mesh shaders (Device::hasMeshShaders): the mesh pipeline '{}' is not made.", desc.name);
        return nullptr;
    }

    DescriptorSetLayout *WebGPUDevice::createBindlessDescriptorSetLayout(const BindlessDescriptorSetLayoutDesc &desc)
    {
        auto *layout = new WebGPUDescriptorSetLayout();
        layout->desc = desc;
        return layout;
    }

    DescriptorPool *WebGPUDevice::createDescriptorPool(const DescriptorPoolDesc &desc)
    {
        auto *pool = new WebGPUDescriptorPool();
        pool->desc = desc;
        return pool;
    }

    DescriptorSet *WebGPUDevice::allocateDescriptorSet(const std::string &name, DescriptorPool * /*pool*/, DescriptorSetLayout *layout)
    {
        auto *descriptorSet = new WebGPUDescriptorSet();
        descriptorSet->name = name;
        descriptorSet->storageImageCount = layout->desc.storageImageCount;
        descriptorSet->storageImages.resize(layout->desc.storageImageCount);
        descriptorSets.push_back(descriptorSet);
        return descriptorSet;
    }

    // One queue: every command buffer records for it, as getQueue gives it for every queue type.
    CommandBuffer *WebGPUDevice::createCommandBuffer(QueueType /*queueType*/, const std::string &name)
    {
        return new WebGPUCommandBuffer(*this, name);
    }

    Fence *WebGPUDevice::createFence(uint64_t initialValue, const std::string & /*name*/)
    {
        auto *fence = new WebGPUFence();
        fence->completed = initialValue;
        // A late GPU leaves a second signal pending: it fits without an allocation in the middle of a frame (C30).
        fence->pending.reserve(PENDING_SIGNALS);
        return fence;
    }

    Swapchain *WebGPUDevice::createSwapchain(const SwapchainDesc &desc)
    {
        const NativeWindow *target = desc.window != nullptr ? desc.window : &window;
        if (target->type == NativeWindowType::NONE)
        {
            auto *swapchain = new OffscreenSwapchain(*this);
            if (!swapchain->initialize(desc))
            {
                delete swapchain;
                return nullptr;
            }
            return swapchain;
        }
        auto *swapchain = new WebGPUSwapchain(*this, *target);
        if (!swapchain->initialize(desc))
        {
            delete swapchain;
            return nullptr;
        }
        return swapchain;
    }

    // Without GPU timers there is no pool, as on Vulkan (hasTimestamps is false), and the stats only lack the GPU's times.
    QueryPool *WebGPUDevice::createTimestampQueryPool(uint32_t count, const std::string &name)
    {
        if (!timestamps)
        {
            spdlog::info("WebGPU: no GPU timers on this adapter ('{}').", name);
            return nullptr;
        }
        auto *pool = new WebGPUQueryPool();
        pool->count = count;
        pool->nanoseconds.assign(count, 0);
        const WGPUQuerySetDescriptor querySetDesc = {.label = toStringView(name), .type = WGPUQueryType_Timestamp, .count = count};
        const std::string resolveName = name + " Resolve";
        const std::string readbackName = name + " Readback";
        const WGPUBufferDescriptor resolveDesc = {.label = toStringView(resolveName), .usage = WGPUBufferUsage_QueryResolve | WGPUBufferUsage_CopySrc, .size = uint64_t{count} * sizeof(uint64_t)};
        const WGPUBufferDescriptor readbackDesc = {.label = toStringView(readbackName), .usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst, .size = uint64_t{count} * sizeof(uint64_t)};
        pool->querySet = wgpuDeviceCreateQuerySet(device, &querySetDesc);
        pool->resolve = wgpuDeviceCreateBuffer(device, &resolveDesc);
        pool->readback = wgpuDeviceCreateBuffer(device, &readbackDesc);
        return pool;
    }

    void WebGPUDevice::destroyBuffer(Buffer *buffer)
    {
        auto *webgpuBuffer = static_cast<WebGPUBuffer *>(buffer);
        if (webgpuBuffer->pool != NO_POOL)
            bindings->free(*webgpuBuffer);
        else if (webgpuBuffer->buffer != nullptr)
        {
            endMapping(webgpuBuffer->buffer, webgpuBuffer->mapping);
            wgpuBufferDestroy(webgpuBuffer->buffer);
            wgpuBufferRelease(webgpuBuffer->buffer);
        }
        delete webgpuBuffer;
    }

    void WebGPUDevice::destroyTexture(Texture *texture)
    {
        auto *webgpuTexture = static_cast<WebGPUTexture *>(texture);
        // The pass groups and storage images that hold its views go with it.
        std::vector<WGPUTextureView> views = {webgpuTexture->sampledView};
        for (WebGPUDescriptorSet *descriptorSet : descriptorSets)
        {
            for (StorageImageView &image : descriptorSet->storageImages)
            {
                if (image.texture == webgpuTexture)
                {
                    views.push_back(image.view);
                    image = {};
                }
            }
        }
        bindings->forgetViews(views.data(), static_cast<uint32_t>(views.size()));
        for (WGPUTextureView view : views)
        {
            if (view != nullptr)
                wgpuTextureViewRelease(view);
        }
        for (WGPUTextureView view : webgpuTexture->faceViews)
        {
            if (view != nullptr)
                wgpuTextureViewRelease(view);
        }
        if (webgpuTexture->view != nullptr)
            wgpuTextureViewRelease(webgpuTexture->view);
        if (webgpuTexture->encodedView != nullptr)
            wgpuTextureViewRelease(webgpuTexture->encodedView);
        if (webgpuTexture->texture != nullptr)
        {
            wgpuTextureDestroy(webgpuTexture->texture);
            wgpuTextureRelease(webgpuTexture->texture);
        }
        delete webgpuTexture;
    }

    void WebGPUDevice::destroyHeap(Heap *heap)
    {
        delete heap;
    }

    void WebGPUDevice::destroySampler(Sampler *sampler)
    {
        auto *webgpuSampler = static_cast<WebGPUSampler *>(sampler);
        wgpuSamplerRelease(webgpuSampler->sampler);
        delete webgpuSampler;
    }

    void WebGPUDevice::destroyShader(Shader *shader)
    {
        auto *webgpuShader = static_cast<WebGPUShader *>(shader);
        if (webgpuShader->module != nullptr)
            wgpuShaderModuleRelease(webgpuShader->module);
        delete webgpuShader;
    }

    void WebGPUDevice::destroyPipeline(Pipeline *pipeline)
    {
        auto *webgpuPipeline = static_cast<WebGPUPipeline *>(pipeline);
        for (WGPURenderPipeline render : webgpuPipeline->render)
        {
            if (render != nullptr)
                wgpuRenderPipelineRelease(render);
        }
        if (webgpuPipeline->compute != nullptr)
            wgpuComputePipelineRelease(webgpuPipeline->compute);
        delete webgpuPipeline;
    }

    void WebGPUDevice::destroyDescriptorSetLayout(DescriptorSetLayout *layout)
    {
        delete static_cast<WebGPUDescriptorSetLayout *>(layout);
    }

    void WebGPUDevice::destroyDescriptorPool(DescriptorPool *pool)
    {
        delete static_cast<WebGPUDescriptorPool *>(pool);
    }

    void WebGPUDevice::destroyDescriptorSet(DescriptorSet *descriptorSet)
    {
        auto *webgpuSet = static_cast<WebGPUDescriptorSet *>(descriptorSet);
        std::vector<WGPUTextureView> views;
        for (const StorageImageView &image : webgpuSet->storageImages)
            views.push_back(image.view);
        bindings->forgetViews(views.data(), static_cast<uint32_t>(views.size()));
        for (WGPUTextureView view : views)
        {
            if (view != nullptr)
                wgpuTextureViewRelease(view);
        }
        std::erase(descriptorSets, webgpuSet);
        delete webgpuSet;
    }

    void WebGPUDevice::destroyCommandBuffer(CommandBuffer *commandBuffer)
    {
        delete static_cast<WebGPUCommandBuffer *>(commandBuffer);
    }

    // The fence's last futures are waited for, so none is left in the instance.
    void WebGPUDevice::destroyFence(Fence *fence)
    {
        auto *webgpuFence = static_cast<WebGPUFence *>(fence);
        if (!webgpuFence->pending.empty())
            waitForFence(fence, webgpuFence->pending.back().value, NO_TIMEOUT);
        delete webgpuFence;
    }

    void WebGPUDevice::destroySwapchain(Swapchain *swapchain)
    {
        delete swapchain;
    }

    void WebGPUDevice::destroyQueryPool(QueryPool *pool)
    {
        auto *webgpuPool = static_cast<WebGPUQueryPool *>(pool);
        if (webgpuPool->querySet != nullptr)
            wgpuQuerySetRelease(webgpuPool->querySet);
        if (webgpuPool->resolve != nullptr)
            wgpuBufferRelease(webgpuPool->resolve);
        if (webgpuPool->readback != nullptr)
        {
            endMapping(webgpuPool->readback, webgpuPool->mapping);
            wgpuBufferRelease(webgpuPool->readback);
        }
        delete webgpuPool;
    }

    Queue *WebGPUDevice::getQueue(QueueType /*queueType*/)
    {
        return graphicsQueue.get();
    }

    bool WebGPUDevice::hasAsyncCompute() const
    {
        return false;
    }

    bool WebGPUDevice::hasTransferQueue() const
    {
        return false;
    }

    bool WebGPUDevice::hasMeshShaders() const
    {
        return false;
    }

    bool WebGPUDevice::hasBufferInt64Atomics() const
    {
        return false;
    }

    uint32_t WebGPUDevice::maxImageSize() const
    {
        return limits.maxTextureDimension2D;
    }

    // Every color target of a render pipeline has a blend state of its own in core WebGPU.
    bool WebGPUDevice::hasIndependentBlend() const
    {
        return true;
    }

    // A fragment shader that reads its sample index (SV_SampleIndex, WGSL's @builtin(sample_index), core WebGPU) runs once
    // per sample: the weighted composite's per-sample variant.
    bool WebGPUDevice::hasSampleRateShading() const
    {
        return true;
    }

    bool WebGPUDevice::hasTimestamps(QueueType /*queueType*/) const
    {
        return timestamps;
    }

    // The host's copy keeps every byte, so the 4-byte-aligned range around the write carries its neighbours unchanged.
    bool WebGPUDevice::fillBuffer(Buffer *buffer, const void *data, size_t size, size_t offset)
    {
        auto *webgpuBuffer = static_cast<WebGPUBuffer *>(buffer);
        assert(offset + size <= webgpuBuffer->desc.size);
        if (webgpuBuffer->hostCopy.empty())
        {
            spdlog::error("WebGPU: fillBuffer on '{}', which the host does not fill (BufferDesc::hostVisible).", webgpuBuffer->desc.name);
            return false;
        }
        if (size == 0)
            return true;
        std::memcpy(webgpuBuffer->hostCopy.data() + offset, data, size);
        const size_t start = offset & ~size_t{3};
        const size_t end = std::min((offset + size + 3) & ~size_t{3}, webgpuBuffer->hostCopy.size());
        wgpuQueueWriteBuffer(queue, webgpuBuffer->buffer, webgpuBuffer->offset + start, webgpuBuffer->hostCopy.data() + start, end - start);
        if (webgpuBuffer->uniformOffset != NO_UNIFORM)
            wgpuQueueWriteBuffer(queue, bindings->getUniformPool(), webgpuBuffer->uniformOffset + start, webgpuBuffer->hostCopy.data() + start, end - start);
        return true;
    }

    // Asked for right after the submit that writes the buffer, so the mapping is there once that submit's fence is: a read
    // then waits for no round trip (P43). The read ends it (endMapping): a page keeps a copy of the mapped bytes until then,
    // and gives them out once a mapping. One nobody read ends before the next submit that writes the buffer.
    void WebGPUDevice::beginMapping(WGPUBuffer buffer, ReadMapping &mapping)
    {
        if (mapping.state != MappingState::NONE)
            return;
        const WGPUBufferMapCallbackInfo callback = {.mode = WGPUCallbackMode_WaitAnyOnly, .callback = onMapped, .userdata1 = &mapping};
        mapping.status = WGPUMapAsyncStatus_Error;
        mapping.future = wgpuBufferMapAsync(buffer, WGPUMapMode_Read, 0, WGPU_WHOLE_MAP_SIZE, callback);
        mapping.state = MappingState::ASKED;
    }

    void WebGPUDevice::endMapping(WGPUBuffer buffer, ReadMapping &mapping)
    {
        if (mapping.state == MappingState::NONE)
            return;
        wgpuBufferUnmap(buffer);
        // A mapping nobody read: the unmap ends it, and the wait takes its future out of the instance.
        if (mapping.state == MappingState::ASKED)
            wait(mapping.future, NO_TIMEOUT);
        mapping.state = MappingState::NONE;
    }

    const void *WebGPUDevice::getMapped(WGPUBuffer buffer, ReadMapping &mapping)
    {
        beginMapping(buffer, mapping);
        if (mapping.state == MappingState::ASKED)
        {
            wait(mapping.future, NO_TIMEOUT);
            mapping.state = MappingState::DONE;
        }
        return mapping.status == WGPUMapAsyncStatus_Success ? wgpuBufferGetConstMappedRange(buffer, 0, WGPU_WHOLE_MAP_SIZE) : nullptr;
    }

    // After the fence of the submit that wrote it. A pool's range is copied to a buffer of its own first, in a submit the
    // read waits for.
    bool WebGPUDevice::readBuffer(Buffer *buffer, void *data, size_t size, size_t offset)
    {
        auto *webgpuBuffer = static_cast<WebGPUBuffer *>(buffer);
        assert(offset + size <= webgpuBuffer->desc.size);
        if (!webgpuBuffer->desc.hostReadable)
        {
            spdlog::error("WebGPU: readBuffer on '{}', which the host does not read (BufferDesc::hostReadable).", webgpuBuffer->desc.name);
            return false;
        }
        WGPUBuffer source = webgpuBuffer->buffer;
        ReadMapping copyMapping;
        ReadMapping *mapping = &webgpuBuffer->mapping;
        uint64_t sourceOffset = offset;
        const uint64_t start = offset & ~uint64_t{3};
        const uint64_t bytes = ((offset + size + 3) & ~uint64_t{3}) - start;
        if (webgpuBuffer->pool != NO_POOL)
        {
            // The buffer's own name: a read each frame (a pick's) makes no string.
            const WGPUBufferDescriptor copyDesc = {.label = toStringView(webgpuBuffer->desc.name), .usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst, .size = bytes};
            source = wgpuDeviceCreateBuffer(device, &copyDesc);
            WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(device, nullptr);
            wgpuCommandEncoderCopyBufferToBuffer(encoder, webgpuBuffer->buffer, webgpuBuffer->offset + start, source, 0, bytes);
            WGPUCommandBuffer commands = wgpuCommandEncoderFinish(encoder, nullptr);
            wgpuQueueSubmit(queue, 1, &commands);
            wgpuCommandBufferRelease(commands);
            wgpuCommandEncoderRelease(encoder);
            sourceOffset = offset - start;
            mapping = &copyMapping;
        }
        const auto *mapped = static_cast<const uint8_t *>(getMapped(source, *mapping));
        if (mapped != nullptr)
            std::memcpy(data, mapped + sourceOffset, size);
        else
            spdlog::error("WebGPU: failed to map '{}' to read it: {}", webgpuBuffer->desc.name, mapping->message);
        endMapping(source, *mapping);
        if (source != webgpuBuffer->buffer)
            wgpuBufferRelease(source);
        return mapped != nullptr;
    }

    void WebGPUDevice::resetQueries(QueryPool *pool)
    {
        auto *webgpuPool = static_cast<WebGPUQueryPool *>(pool);
        std::fill(webgpuPool->nanoseconds.begin(), webgpuPool->nanoseconds.end(), 0);
    }

    // Nanoseconds since the first of the queries, as on Vulkan; false while one is not written. The resolved queries are
    // read back once after the command buffer that wrote them; an unwritten query resolves to 0.
    bool WebGPUDevice::getTimestamps(QueryPool *pool, uint32_t firstQuery, uint32_t count, uint64_t *nanoseconds)
    {
        auto *webgpuPool = static_cast<WebGPUQueryPool *>(pool);
        assert(firstQuery + count <= pool->count);
        if (count == 0)
            return true;
        if (webgpuPool->written && webgpuPool->readback != nullptr)
        {
            webgpuPool->written = false;
            const void *mapped = getMapped(webgpuPool->readback, webgpuPool->mapping);
            if (mapped != nullptr)
                std::memcpy(webgpuPool->nanoseconds.data(), mapped, webgpuPool->nanoseconds.size() * sizeof(uint64_t));
            endMapping(webgpuPool->readback, webgpuPool->mapping);
        }
        // An unwritten query resolves to 0: none yet, or a timer inside a render pass, left out (writeTimestamp). Such a
        // timer takes the time of the query before it, so it reads 0 and the frame's other timers still count (D82).
        const uint64_t *ticks = webgpuPool->nanoseconds.data() + firstQuery;
        if (ticks[0] == 0)
            return false;
        uint64_t last = ticks[0];
        for (uint32_t i = 0; i < count; ++i)
        {
            last = ticks[i] != 0 ? ticks[i] : last;
            nanoseconds[i] = last < ticks[0] ? 0 : last - ticks[0];
        }
        return true;
    }

    // Sampled as a 2D texture with a linear filter, which RenderContext asks of a loaded texture's format.
    bool WebGPUDevice::supportsTextureFormat(Format format) const
    {
        switch (format)
        {
        case Format::BC4_UNORM:
        case Format::BC5_UNORM:
        case Format::BC7_UNORM:
        case Format::BC7_SRGB:
            return wgpuDeviceHasFeature(device, WGPUFeatureName_TextureCompressionBC);
        case Format::ASTC_4x4_UNORM:
        case Format::ASTC_4x4_SRGB:
            return wgpuDeviceHasFeature(device, WGPUFeatureName_TextureCompressionASTC);
        case Format::ETC2_R8G8B8A8_UNORM:
        case Format::ETC2_R8G8B8A8_SRGB:
        case Format::EAC_R11_UNORM:
        case Format::EAC_R11G11_UNORM:
            return wgpuDeviceHasFeature(device, WGPUFeatureName_TextureCompressionETC2);
        case Format::R16_UNORM:
            return wgpuDeviceHasFeature(device, WGPUFeatureName_TextureFormatsTier1);
        case Format::R32_SFLOAT:
        case Format::R32G32_SFLOAT:
        case Format::R32G32B32A32_SFLOAT:
            return wgpuDeviceHasFeature(device, WGPUFeatureName_Float32Filterable);
        default:
            return toWGPUFormat(format) != WGPUTextureFormat_Undefined;
        }
    }

    // Core WebGPU has 1 and 4 samples.
    uint32_t WebGPUDevice::supportedSampleCounts() const
    {
        return 1u | 4u;
    }

    uint32_t WebGPUDevice::maxBindlessTextures() const
    {
        return MAX_BINDLESS_TEXTURES;
    }

    // Textures are filled through the staging ring (Texture::hostCopy is never set).
    bool WebGPUDevice::fillTexture(Texture * /*texture*/, const TextureLevel * /*levels*/, uint32_t /*levelCount*/)
    {
        spdlog::error("WebGPU: fillTexture: textures are filled through the staging ring on WebGPU.");
        return false;
    }

    // The texture keeps its bindless index and sampler: a pass that samples it binds it in a slot of its texture group,
    // with that index in gPassSlots (gpuPtr.slang).
    void WebGPUDevice::updateBindlessTexture(DescriptorSet * /*descriptorSet*/, uint32_t slot, Texture *texture, Sampler *sampler)
    {
        auto *webgpuTexture = static_cast<WebGPUTexture *>(texture);
        webgpuTexture->bindlessIndex = slot | (sampler != nullptr ? sampler->textureIndexBits : 0);
        webgpuTexture->bindlessSampler = sampler != nullptr ? static_cast<WebGPUSampler *>(sampler)->sampler : nullptr;
    }

    // A view of the mip, every layer, as WGSL's texture_storage_2d_array<rgba16float> sees it (gpuPtr.slang), which a pass
    // binds by its slot (RenderContext::addPassStorageImages).
    void WebGPUDevice::updateBindlessStorageImage(DescriptorSet *descriptorSet, uint32_t slot, Texture *texture, uint32_t mip)
    {
        auto *webgpuSet = static_cast<WebGPUDescriptorSet *>(descriptorSet);
        auto *webgpuTexture = static_cast<WebGPUTexture *>(texture);
        if (slot >= webgpuSet->storageImages.size() || webgpuTexture->format != WGPUTextureFormat_RGBA16Float)
        {
            spdlog::error("WebGPU: the storage image '{}' needs a slot below {} and the R16G16B16A16_SFLOAT format, which tier B's storage images have.", texture->desc.name,
                          webgpuSet->storageImages.size());
            return;
        }
        StorageImageView &image = webgpuSet->storageImages[slot];
        if (image.view != nullptr)
        {
            bindings->forgetViews(&image.view, 1);
            wgpuTextureViewRelease(image.view);
        }
        const WGPUTextureViewDescriptor viewDesc = {.label = toStringView(texture->desc.name),
                                                    .format = webgpuTexture->format,
                                                    .dimension = WGPUTextureViewDimension_2DArray,
                                                    .baseMipLevel = mip,
                                                    .mipLevelCount = 1,
                                                    .baseArrayLayer = 0,
                                                    .arrayLayerCount = texture->desc.cube ? CUBE_FACES : 1u,
                                                    .aspect = WGPUTextureAspect_All};
        image = {.texture = webgpuTexture, .view = wgpuTextureCreateView(webgpuTexture->texture, &viewDesc)};
    }

    // The fence's futures in order: each one a wait sees complete moves the fence to its value and is dropped.
    bool WebGPUDevice::waitForFence(Fence *fence, uint64_t value, uint64_t timeout)
    {
        auto *webgpuFence = static_cast<WebGPUFence *>(fence);
        while (webgpuFence->completed < value)
        {
            if (webgpuFence->pending.empty())
            {
                spdlog::error("WebGPU: a wait for fence value {}, which no submit signals.", value);
                return false;
            }
            const FenceSignal signal = webgpuFence->pending.front();
            if (!wait(signal.future, timeout))
                return false;
            webgpuFence->completed = signal.value;
            webgpuFence->pending.erase(webgpuFence->pending.begin());
        }
        return !lost;
    }

    uint64_t WebGPUDevice::getFenceValue(Fence *fence)
    {
        auto *webgpuFence = static_cast<WebGPUFence *>(fence);
        while (!webgpuFence->pending.empty() && wait(webgpuFence->pending.front().future, 0))
        {
            webgpuFence->completed = webgpuFence->pending.front().value;
            webgpuFence->pending.erase(webgpuFence->pending.begin());
        }
        return webgpuFence->completed;
    }

    // WebGPU reports no memory budget (Dawn's adapter memory heaps are an experimental feature).
    VRAMStats WebGPUDevice::queryVRAMStats()
    {
        return {};
    }

    void WebGPUDevice::waitIdle()
    {
        if (queue == nullptr)
            return;
        const WGPUQueueWorkDoneCallbackInfo callback = {.mode = WGPUCallbackMode_WaitAnyOnly, .callback = onIdle};
        wait(wgpuQueueOnSubmittedWorkDone(queue, callback), NO_TIMEOUT);
    }

    void WebGPUDevice::pushErrorScope()
    {
        wgpuDevicePushErrorScope(device, WGPUErrorFilter_Validation);
    }

    WGPUInstance WebGPUDevice::getInstance() const
    {
        return instance;
    }

    WGPUAdapter WebGPUDevice::getAdapter() const
    {
        return adapter;
    }

    WGPUDevice WebGPUDevice::getWGPUDevice() const
    {
        return device;
    }

    WGPUQueue WebGPUDevice::getWGPUQueue() const
    {
        return queue;
    }

    WebGPUBindings &WebGPUDevice::getBindings()
    {
        return *bindings;
    }

    bool WebGPUDevice::hasMultiDraw() const
    {
        return multiDraw;
    }

    bool WebGPUDevice::hasTimestampsInPasses() const
    {
        return timestampsInPasses;
    }

    WGPUBackendType WebGPUDevice::getBackendType() const
    {
        return backendType;
    }

    uint32_t WebGPUDevice::getUniformAlignment() const
    {
        return limits.minUniformBufferOffsetAlignment;
    }
}
