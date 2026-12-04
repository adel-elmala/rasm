// clang-format off
#pragma once

#include "rhi/device.h"
#include "rhi/webgpu/webgpuTypes.h"

namespace rasm::rhi
{
    class WebGPUDevice;

    class WebGPUQueue final : public Queue
    {
    public:
                                    WebGPUQueue(WebGPUDevice& device);
        bool                        submit(const SubmitDesc& desc) override;

    private:
        WebGPUDevice&               device;
    };
}
// clang-format on
