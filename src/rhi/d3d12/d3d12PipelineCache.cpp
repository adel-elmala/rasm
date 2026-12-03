#include "rhi/d3d12/d3d12PipelineCache.h"
#include "platform/paths.h"
#include "rhi/d3d12/d3d12Utils.h"

#include <directx/d3dx12_pipeline_state_stream.h>

#include "spdlog/spdlog.h"
#include "tracy/Tracy.hpp"

#include <cstring>
#include <system_error>

namespace rasm::rhi
{
    namespace
    {
        constexpr uint32_t PIPELINE_LIBRARY_MAGIC = 0x4C504452; // "RDPL"
        constexpr uint32_t PIPELINE_LIBRARY_VERSION = 1;
        // A library keeps the states of pipelines no run makes any more, so past this it starts over, as Vulkan's does.
        constexpr uint64_t MAX_PIPELINE_LIBRARY_BYTES = 256ull << 20;
    }

    namespace
    {
        void hashFloat(CacheKey &key, float value)
        {
            uint32_t bits = 0;
            std::memcpy(&bits, &value, sizeof(bits));
            hashNumber(key, bits);
        }

        void hashShader(CacheKey &key, const D3D12_SHADER_BYTECODE &code)
        {
            hashNumber(key, code.BytecodeLength);
            if (code.BytecodeLength > 0)
                hashBytes(key, code.pShaderBytecode, code.BytecodeLength);
        }

        void hashStencilOp(CacheKey &key, const D3D12_DEPTH_STENCILOP_DESC &op)
        {
            hashNumber(key, op.StencilFailOp);
            hashNumber(key, op.StencilDepthFailOp);
            hashNumber(key, op.StencilPassOp);
            hashNumber(key, op.StencilFunc);
        }

        // Field by field: the structs' padding bytes are not set.
        void hashGraphicsState(CacheKey &key, const D3D12_GRAPHICS_PIPELINE_STATE_DESC &desc)
        {
            hashShader(key, desc.VS);
            hashShader(key, desc.PS);
            hashNumber(key, desc.BlendState.AlphaToCoverageEnable);
            hashNumber(key, desc.BlendState.IndependentBlendEnable);
            for (const D3D12_RENDER_TARGET_BLEND_DESC &target : desc.BlendState.RenderTarget)
            {
                hashNumber(key, target.BlendEnable);
                hashNumber(key, target.LogicOpEnable);
                hashNumber(key, target.SrcBlend);
                hashNumber(key, target.DestBlend);
                hashNumber(key, target.BlendOp);
                hashNumber(key, target.SrcBlendAlpha);
                hashNumber(key, target.DestBlendAlpha);
                hashNumber(key, target.BlendOpAlpha);
                hashNumber(key, target.LogicOp);
                hashNumber(key, target.RenderTargetWriteMask);
            }
            hashNumber(key, desc.SampleMask);
            const D3D12_RASTERIZER_DESC &raster = desc.RasterizerState;
            hashNumber(key, raster.FillMode);
            hashNumber(key, raster.CullMode);
            hashNumber(key, raster.FrontCounterClockwise);
            hashNumber(key, static_cast<uint32_t>(raster.DepthBias));
            hashFloat(key, raster.DepthBiasClamp);
            hashFloat(key, raster.SlopeScaledDepthBias);
            hashNumber(key, raster.DepthClipEnable);
            hashNumber(key, raster.MultisampleEnable);
            hashNumber(key, raster.AntialiasedLineEnable);
            hashNumber(key, raster.ForcedSampleCount);
            hashNumber(key, raster.ConservativeRaster);
            const D3D12_DEPTH_STENCIL_DESC &depth = desc.DepthStencilState;
            hashNumber(key, depth.DepthEnable);
            hashNumber(key, depth.DepthWriteMask);
            hashNumber(key, depth.DepthFunc);
            hashNumber(key, depth.StencilEnable);
            hashNumber(key, depth.StencilReadMask);
            hashNumber(key, depth.StencilWriteMask);
            hashStencilOp(key, depth.FrontFace);
            hashStencilOp(key, depth.BackFace);
            hashNumber(key, desc.IBStripCutValue);
            hashNumber(key, desc.PrimitiveTopologyType);
            hashNumber(key, desc.NumRenderTargets);
            for (const DXGI_FORMAT format : desc.RTVFormats)
                hashNumber(key, format);
            hashNumber(key, desc.DSVFormat);
            hashNumber(key, desc.SampleDesc.Count);
            hashNumber(key, desc.SampleDesc.Quality);
        }

        std::wstring getName(const D3D12_GRAPHICS_PIPELINE_STATE_DESC &desc)
        {
            CacheKey key;
            hashNumber(key, 1);
            hashGraphicsState(key, desc);
            const std::string hex = toHex(key);
            return {hex.begin(), hex.end()};
        }

        std::wstring getName(const D3D12_GRAPHICS_PIPELINE_STATE_DESC &desc, const D3D12_SHADER_BYTECODE &task, const D3D12_SHADER_BYTECODE &mesh)
        {
            CacheKey key;
            hashNumber(key, 3);
            hashShader(key, task);
            hashShader(key, mesh);
            hashGraphicsState(key, desc);
            const std::string hex = toHex(key);
            return {hex.begin(), hex.end()};
        }

        std::wstring getName(const D3D12_COMPUTE_PIPELINE_STATE_DESC &desc)
        {
            CacheKey key;
            hashNumber(key, 2);
            hashShader(key, desc.CS);
            const std::string hex = toHex(key);
            return {hex.begin(), hex.end()};
        }
    }

    // One file per GPU and driver: a library from another driver does not load (D3D12_ERROR_DRIVER_VERSION_MISMATCH), and
    // a damaged or stale one is replaced by an empty one. Every pipeline state has the one root signature, which is not in
    // the states' names: a new one makes the file stale.
    void D3D12PipelineCache::load(ID3D12Device10 *device, IDXGIAdapter1 *adapter, ID3DBlob *rootSignature, const std::string &cacheDir)
    {
        ZoneScoped;

        if (cacheDir.empty())
            return;
        DXGI_ADAPTER_DESC1 adapterDesc = {};
        adapter->GetDesc1(&adapterDesc);
        LARGE_INTEGER driverVersion = {};
        adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &driverVersion);
        hashNumber(identity, adapterDesc.VendorId);
        hashNumber(identity, adapterDesc.DeviceId);
        hashNumber(identity, adapterDesc.SubSysId);
        hashNumber(identity, adapterDesc.Revision);
        hashNumber(identity, static_cast<uint64_t>(driverVersion.QuadPart));
        hashNumber(identity, D3D12_SDK_VERSION);
        hashBytes(identity, rootSignature->GetBufferPointer(), rootSignature->GetBufferSize());
        path = pathFromUtf8(cacheDir) / fmt::format("d3d12-{:04x}-{:04x}.pipelines", adapterDesc.VendorId, adapterDesc.DeviceId);

        const CacheFileStatus status = readCacheFile(path, PIPELINE_LIBRARY_MAGIC, PIPELINE_LIBRARY_VERSION, identity, data);
        if (status == CacheFileStatus::STALE)
            spdlog::info("Pipeline cache {} is from another driver or version; starting a new one.", pathToUtf8(path));
        else if (status == CacheFileStatus::CORRUPT)
            spdlog::warn("Pipeline cache {} is damaged; starting a new one.", pathToUtf8(path));
        if (status != CacheFileStatus::OK)
            data.clear();

        HRESULT result = device->CreatePipelineLibrary(data.data(), data.size(), IID_PPV_ARGS(&library));
        if (FAILED(result) && !data.empty())
        {
            spdlog::info("Pipeline cache {} does not load ({}); starting a new one.", pathToUtf8(path), toHresultString(result));
            data.clear();
            result = device->CreatePipelineLibrary(nullptr, 0, IID_PPV_ARGS(&library));
        }
        if (FAILED(result))
        {
            spdlog::warn("D3D12: no pipeline library ({}): every pipeline state is made at each run.", toHresultString(result));
            library.Reset();
            return;
        }
        if (!data.empty())
            spdlog::info("Pipeline cache: {} KiB from {}", data.size() >> 10, pathToUtf8(path));
    }

    void D3D12PipelineCache::save()
    {
        ZoneScoped;

        if (!library)
            return;
        if (stored > 0)
        {
            std::vector<uint8_t> serialized(library->GetSerializedSize());
            const HRESULT result = library->Serialize(serialized.data(), serialized.size());
            std::error_code error;
            if (FAILED(result))
                spdlog::warn("D3D12: the pipeline library does not serialize: {}.", toHresultString(result));
            else if (serialized.size() > MAX_PIPELINE_LIBRARY_BYTES)
                std::filesystem::remove(path, error);
            else if (writeCacheFile(path, PIPELINE_LIBRARY_MAGIC, PIPELINE_LIBRARY_VERSION, identity, serialized.data(), serialized.size()))
                spdlog::info("Pipeline cache: saved {} KiB", serialized.size() >> 10);
        }
        library.Reset();
        data.clear();
    }

    // Loaded under the lock: two threads may not load one pipeline state at once. The state is made outside it.
    HRESULT D3D12PipelineCache::createGraphics(ID3D12Device10 *device, const D3D12_GRAPHICS_PIPELINE_STATE_DESC &desc, ComPtr<ID3D12PipelineState> &state)
    {
        std::wstring name;
        if (library)
        {
            name = getName(desc);
            std::lock_guard lock(mutex);
            if (SUCCEEDED(library->LoadGraphicsPipeline(name.c_str(), &desc, IID_PPV_ARGS(&state))))
                return S_OK;
        }
        const HRESULT result = device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&state));
        if (SUCCEEDED(result) && library)
            store(name, state.Get());
        return result;
    }

    HRESULT D3D12PipelineCache::createCompute(ID3D12Device10 *device, const D3D12_COMPUTE_PIPELINE_STATE_DESC &desc, ComPtr<ID3D12PipelineState> &state)
    {
        std::wstring name;
        if (library)
        {
            name = getName(desc);
            std::lock_guard lock(mutex);
            if (SUCCEEDED(library->LoadComputePipeline(name.c_str(), &desc, IID_PPV_ARGS(&state))))
                return S_OK;
        }
        const HRESULT result = device->CreateComputePipelineState(&desc, IID_PPV_ARGS(&state));
        if (SUCCEEDED(result) && library)
            store(name, state.Get());
        return result;
    }

    // A mesh pipeline is a pipeline state stream: the graphics state with an amplification and a mesh shader in place of
    // the vertex shader, and no index buffer strip cut.
    HRESULT D3D12PipelineCache::createMesh(ID3D12Device10 *device, const D3D12_GRAPHICS_PIPELINE_STATE_DESC &desc, const D3D12_SHADER_BYTECODE &task, const D3D12_SHADER_BYTECODE &mesh,
                                           ComPtr<ID3D12PipelineState> &state)
    {
        D3DX12_MESH_SHADER_PIPELINE_STATE_DESC meshDesc = {};
        meshDesc.pRootSignature = desc.pRootSignature;
        meshDesc.AS = task;
        meshDesc.MS = mesh;
        meshDesc.PS = desc.PS;
        meshDesc.BlendState = desc.BlendState;
        meshDesc.SampleMask = desc.SampleMask;
        meshDesc.RasterizerState = desc.RasterizerState;
        meshDesc.DepthStencilState = desc.DepthStencilState;
        meshDesc.PrimitiveTopologyType = desc.PrimitiveTopologyType;
        meshDesc.NumRenderTargets = desc.NumRenderTargets;
        for (uint32_t i = 0; i < D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT; ++i)
            meshDesc.RTVFormats[i] = desc.RTVFormats[i];
        meshDesc.DSVFormat = desc.DSVFormat;
        meshDesc.SampleDesc = desc.SampleDesc;
        CD3DX12_PIPELINE_MESH_STATE_STREAM stream(meshDesc);
        const D3D12_PIPELINE_STATE_STREAM_DESC streamDesc = {.SizeInBytes = sizeof(stream), .pPipelineStateSubobjectStream = &stream};
        std::wstring name;
        if (library)
        {
            name = getName(desc, task, mesh);
            std::lock_guard lock(mutex);
            if (SUCCEEDED(library->LoadPipeline(name.c_str(), &streamDesc, IID_PPV_ARGS(&state))))
                return S_OK;
        }
        const HRESULT result = device->CreatePipelineState(&streamDesc, IID_PPV_ARGS(&state));
        if (SUCCEEDED(result) && library)
            store(name, state.Get());
        return result;
    }

    // Another thread may have stored the same state first (E_INVALIDARG): one copy is enough.
    void D3D12PipelineCache::store(const std::wstring &name, ID3D12PipelineState *state)
    {
        std::lock_guard lock(mutex);
        if (SUCCEEDED(library->StorePipeline(name.c_str(), state)))
            ++stored;
    }
}
