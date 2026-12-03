// clang-format off
#pragma once

#include "rhi/d3d12/d3d12Types.h"

#include <mutex>
#include <string>
#include <vector>

namespace rasm::rhi
{
    // A descriptor heap of fixed size whose slots are taken and given back a run of step slots at a time, from first on
    // (the slots below first are written by their owners directly). Only the views are made in it: a slot's descriptor
    // is written by whoever took it.
    class D3D12DescriptorHeap
    {
    public:
        bool                            initialize(ID3D12Device* device, D3D12_DESCRIPTOR_HEAP_TYPE type, uint32_t capacity, bool shaderVisible, const std::string& name, uint32_t first = 0, uint32_t slotsPerRun = 1);
        void                            destroy();
        uint32_t                        allocate();
        void                            free(uint32_t slot);
        D3D12_CPU_DESCRIPTOR_HANDLE     getCpu(uint32_t slot) const;
        ID3D12DescriptorHeap*           getHeap() const;
        uint32_t                        getCapacity() const;

    private:
        ComPtr<ID3D12DescriptorHeap>    heap;
        D3D12_CPU_DESCRIPTOR_HANDLE     cpuStart        = {};
        uint32_t                        increment       = 0;
        uint32_t                        capacity        = 0;
        uint32_t                        step            = 1;
        uint32_t                        next            = 0;    // slots below it were taken once
        std::vector<uint32_t>           freeSlots;
        std::string                     name;
        std::mutex                      mutex;
    };
}
// clang-format on
