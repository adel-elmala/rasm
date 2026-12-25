// clang-format off
#pragma once

#include "rhi/device.h"
#include "rhi/webgpu/webgpuTypes.h"

namespace rasm::rhi
{
    class WebGPUDevice;

    // A surface of sRGB images, or UNORM ones drawn through an sRGB view (and the UNORM one the UI draws through), so it
    // looks like Vulkan's B8G8R8A8_SRGB swapchain to the code above. WebGPU hands out one texture per frame; the swapchain puts it
    // into the next of its image slots, which RenderContext knows as textures. Presents as SwapchainDesc::presentMode says.
    // In a page the images are the swapchain's own, and present copies one into the canvas (OWN_IMAGES).
    class WebGPUSwapchain final : public Swapchain
    {
    public:
                                    WebGPUSwapchain(WebGPUDevice& device, const NativeWindow& window);
                                    ~WebGPUSwapchain() override;
        bool                        initialize(const SwapchainDesc& desc);
        SwapchainStatus             acquireNextImage(uint32_t& imageIndex) override;
        SwapchainStatus             present() override;
        SwapchainStatus             resize(uint32_t width, uint32_t height) override;
        uint32_t                    getImageCount() const override;
        Texture*                    getImage(uint32_t index) override;
        Format                      getFormat() const override;
        Format                      getEncodedFormat() const override;
        glm::uvec2                  getExtent() const override;
        bool                        isAcquired() const;

        static constexpr uint32_t   IMAGE_COUNT                 = MAX_FRAMES_IN_FLIGHT + 1;
        // A canvas's texture dies when the program is suspended, which a frame that makes a pipeline or a texture does
        // between its acquire and its submit. So only present takes it.
#if defined(__EMSCRIPTEN__)
        static constexpr bool       OWN_IMAGES                  = true;
#else
        static constexpr bool       OWN_IMAGES                  = false;
#endif

    private:
        bool                        configure(uint32_t width, uint32_t height);
        bool                        createImages();
        bool                        copyToSurface();
        void                        createViews(WebGPUTexture& image);
        void                        releaseImage(WebGPUTexture& image);

        WebGPUDevice&               device;
        NativeWindow                window;
        WGPUSurface                 surface                     = nullptr;
        WGPUTextureFormat           format                      = WGPUTextureFormat_Undefined;
        WGPUTextureUsage            usage                       = WGPUTextureUsage_None;
        WGPUPresentMode             presentMode                 = WGPUPresentMode_Fifo;
        WebGPUTexture               images[IMAGE_COUNT];
        glm::uvec2                  extent                      = glm::uvec2(0);
        uint32_t                    imageIndex                  = 0;
        bool                        acquired                    = false;
    };
}
// clang-format on
