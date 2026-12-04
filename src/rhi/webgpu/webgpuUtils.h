// clang-format off
#pragma once

#include "rhi/webgpu/webgpuTypes.h"

#include <string>

namespace rasm::rhi
{
    // The view points into the string: a temporary one would be gone before the call that reads the view.
    WGPUStringView                  toStringView(const char* text);
    WGPUStringView                  toStringView(const std::string& text);
    WGPUStringView                  toStringView(std::string&& text) = delete;
    std::string                     fromStringView(WGPUStringView view);
    WGPUTextureFormat               toWGPUFormat(Format format);
    WGPUTextureFormat               getEncodedFormat(WGPUTextureFormat format);    // UNORM for an sRGB format, or Undefined
    const char*                     getBackendName(WGPUBackendType backend);
    // One error for a part of the RHI that a later phase 6 PR brings to WebGPU, so a caller stops at the first one.
    void                            logNotYet(const char* what, uint32_t pr);
}
// clang-format on
