// clang-format off
#pragma once

#include "core/cacheFile.h"
#include "rhi/d3d12/d3d12Types.h"

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace rasm::rhi
{
    // The pipeline states of earlier runs, in a pipeline library saved to the cache folder: a pipeline state is looked up by
    // a name made from its shaders' code and its state, and made and stored when the library lacks it. Without a cache
    // folder every pipeline state is made.
    class D3D12PipelineCache
    {
    public:
        void                            load(ID3D12Device10* device, IDXGIAdapter1* adapter, ID3DBlob* rootSignature, const std::string& cacheDir);
        void                            save();
        HRESULT                         createGraphics(ID3D12Device10* device, const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc, ComPtr<ID3D12PipelineState>& state);
        HRESULT                         createCompute(ID3D12Device10* device, const D3D12_COMPUTE_PIPELINE_STATE_DESC& desc, ComPtr<ID3D12PipelineState>& state);
        HRESULT                         createMesh(ID3D12Device10* device, const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc, const D3D12_SHADER_BYTECODE& task, const D3D12_SHADER_BYTECODE& mesh, ComPtr<ID3D12PipelineState>& state);

    private:
        void                            store(const std::wstring& name, ID3D12PipelineState* state);

        ComPtr<ID3D12PipelineLibrary1>  library;
        std::vector<uint8_t>            data;                       // what the library was made from: it reads it while it lives
        std::filesystem::path           path;
        CacheKey                        identity;
        uint32_t                        stored              = 0;    // pipeline states this run added
        std::mutex                      mutex;
    };
}
// clang-format on
