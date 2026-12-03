#include "rhi/d3d12/d3d12DescriptorHeap.h"
#include "rhi/d3d12/d3d12Utils.h"

#include "spdlog/spdlog.h"

#include <cassert>

namespace rasm::rhi
{
    bool D3D12DescriptorHeap::initialize(ID3D12Device *device, D3D12_DESCRIPTOR_HEAP_TYPE type, uint32_t heapCapacity, bool shaderVisible, const std::string &heapName, uint32_t first,
                                         uint32_t slotsPerRun)
    {
        const D3D12_DESCRIPTOR_HEAP_DESC desc = {.Type = type,
                                                 .NumDescriptors = heapCapacity,
                                                 .Flags = shaderVisible ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE : D3D12_DESCRIPTOR_HEAP_FLAG_NONE};
        const HRESULT result = device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&heap));
        if (FAILED(result))
        {
            spdlog::error("D3D12: failed to create the descriptor heap '{}' of {} descriptors: {}.", heapName, heapCapacity, toHresultString(result));
            return false;
        }
        const std::wstring wide(heapName.begin(), heapName.end());
        heap->SetName(wide.c_str());
        cpuStart = heap->GetCPUDescriptorHandleForHeapStart();
        increment = device->GetDescriptorHandleIncrementSize(type);
        capacity = heapCapacity;
        step = slotsPerRun;
        next = first;
        name = heapName;
        return true;
    }

    void D3D12DescriptorHeap::destroy()
    {
        heap.Reset();
    }

    uint32_t D3D12DescriptorHeap::allocate()
    {
        std::lock_guard lock(mutex);
        if (!freeSlots.empty())
        {
            const uint32_t slot = freeSlots.back();
            freeSlots.pop_back();
            return slot;
        }
        if (capacity - next < step)
        {
            spdlog::error("D3D12: the descriptor heap '{}' is full ({} descriptors).", name, capacity);
            return NO_DESCRIPTOR;
        }
        next += step;
        return next - step;
    }

    void D3D12DescriptorHeap::free(uint32_t slot)
    {
        if (slot == NO_DESCRIPTOR)
            return;
        std::lock_guard lock(mutex);
        assert(slot < next);
        freeSlots.push_back(slot);
    }

    D3D12_CPU_DESCRIPTOR_HANDLE D3D12DescriptorHeap::getCpu(uint32_t slot) const
    {
        return {cpuStart.ptr + static_cast<SIZE_T>(slot) * increment};
    }

    ID3D12DescriptorHeap *D3D12DescriptorHeap::getHeap() const
    {
        return heap.Get();
    }

    uint32_t D3D12DescriptorHeap::getCapacity() const
    {
        return capacity;
    }
}
