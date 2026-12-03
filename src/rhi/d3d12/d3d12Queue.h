// clang-format off
#pragma once

#include "rhi/device.h"
#include "rhi/d3d12/d3d12Types.h"

namespace rasm::rhi
{
    class D3D12Device;

    class D3D12Queue final : public Queue
    {
    public:
                                    D3D12Queue(D3D12Device& device, ComPtr<ID3D12CommandQueue> queue);
        bool                        submit(const SubmitDesc& desc) override;
        ID3D12CommandQueue*         getCommandQueue() const;

    private:
        D3D12Device&                device;
        ComPtr<ID3D12CommandQueue>  queue;
    };
}
// clang-format on
