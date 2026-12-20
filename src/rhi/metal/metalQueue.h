// clang-format off
#pragma once

#include "rhi/device.h"
#include "rhi/metal/metalTypes.h"

namespace rasm::rhi
{
    class MetalDevice;

    class MetalQueue final : public Queue
    {
    public:
                                    MetalQueue(MetalDevice& device);
        bool                        submit(const SubmitDesc& desc) override;

    private:
        MetalDevice&                device;
    };
}
// clang-format on
