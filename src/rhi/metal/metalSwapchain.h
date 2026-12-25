// clang-format off
#pragma once

#include "rhi/device.h"
#include "rhi/metal/metalTypes.h"

#include <QuartzCore/QuartzCore.hpp>

namespace rasm::rhi
{
    class MetalDevice;

    // The window's CAMetalLayer, with sRGB BGRA drawables (and a UNORM view of each, which the UI draws through), so it
    // looks like Vulkan's B8G8R8A8_SRGB swapchain to the code above. The layer hands out one drawable per frame; the
    // swapchain puts it into the next of its image slots, which RenderContext knows as textures, and keeps it until the
    // slot comes round again: Metal 4's command buffers do not keep what they use alive. Presents wait for vertical blank, unless
    // SwapchainDesc::presentMode turns that off.
    class MetalSwapchain final : public Swapchain
    {
    public:
                                    MetalSwapchain(MetalDevice& device, const NativeWindow& window);
                                    ~MetalSwapchain() override;
        bool                        initialize(const SwapchainDesc& desc);
        SwapchainStatus             acquireNextImage(uint32_t& imageIndex) override;
        SwapchainStatus             present() override;
        SwapchainStatus             resize(uint32_t width, uint32_t height) override;
        uint32_t                    getImageCount() const override;
        Texture*                    getImage(uint32_t index) override;
        Format                      getFormat() const override;
        Format                      getEncodedFormat() const override;
        glm::uvec2                  getExtent() const override;
        CA::MetalDrawable*          getDrawable() const;    // the acquired one, until present; nullptr outside

        static constexpr uint32_t   IMAGE_COUNT                 = MAX_FRAMES_IN_FLIGHT + 1;

    private:
        void                        releaseImage(uint32_t index);

        MetalDevice&                device;
        CA::MetalLayer*             layer                       = nullptr;
        MetalTexture                images[IMAGE_COUNT];
        CA::MetalDrawable*          drawables[IMAGE_COUNT]      = {};
        glm::uvec2                  extent                      = glm::uvec2(0);
        uint32_t                    imageIndex                  = 0;
        bool                        acquired                    = false;
    };
}
// clang-format on
