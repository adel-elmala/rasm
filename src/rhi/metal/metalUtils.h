// clang-format off
#pragma once

#include "rhi/metal/metalTypes.h"

#include <string>

namespace rasm::rhi
{
    // Metal returns many objects autoreleased (an error, an encoder, a drawable): a call that makes them drains them in
    // a pool of its own, and keeps what it needs longer with retain().
    class AutoreleaseScope
    {
    public:
                                    AutoreleaseScope();
                                    ~AutoreleaseScope();
                                    AutoreleaseScope(const AutoreleaseScope&) = delete;
        AutoreleaseScope&           operator=(const AutoreleaseScope&) = delete;

    private:
        NS::AutoreleasePool*        pool                    = nullptr;
    };

    NS::String*                     toNSString(const std::string& text);   // autoreleased
    std::string                     getErrorText(const NS::Error* error);
    const void*                     getDataBytes(const NS::Data* data);    // NSData's bytes, which metal-cpp leaves out (mutableBytes is NSMutableData's)
    MTL::PixelFormat                toMTLPixelFormat(Format format);
    MTL::PixelFormat                getEncodedPixelFormat(MTL::PixelFormat format);    // UNORM for an sRGB format, or Invalid
    // One error for a part of the RHI that a later phase 6 PR brings to Metal, so a caller stops at the first one.
    void                            logNotYet(const char* what, uint32_t pr);
}
// clang-format on
