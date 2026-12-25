// clang-format off
#pragma once

#include "rhi/device.h"
#include "rhi/d3d12/d3d12Types.h"

namespace rasm::rhi
{
    class D3D12Device;

    // A DXGI flip-model swapchain of UNORM buffers, drawn through an sRGB render target view (and a UNORM one, the
    // encoded view the UI draws through), so it looks like Vulkan's B8G8R8A8_SRGB swapchain to the code above. Presents
    // as SwapchainDesc::presentMode says.
    class D3D12Swapchain final : public Swapchain
    {
    public:
                                    D3D12Swapchain(D3D12Device& device, HWND window);
                                    ~D3D12Swapchain() override;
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
        void                        onSubmitted();

        // One more than the frames in flight, so the frame being recorded never waits for an image still shown.
        static constexpr uint32_t   BUFFER_COUNT                = MAX_FRAMES_IN_FLIGHT + 1;

    private:
        bool                        createImages();
        void                        destroyImages();

        D3D12Device&                device;
        HWND                        window                      = nullptr;
        PresentMode                 presentMode                 = PresentMode::FIFO;
        UINT                        flags                       = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
        ComPtr<IDXGISwapChain3>     swapchain;
        HANDLE                      frameLatency                = nullptr;  // signaled when DXGI takes another frame
        D3D12Texture                images[BUFFER_COUNT];
        glm::uvec2                  extent                      = glm::uvec2(0);
        uint32_t                    imageIndex                  = 0;
        bool                        acquired                    = false;
        bool                        latencyTaken                = false;    // the frame-latency object's count, taken by an acquire and given back by a present
        bool                        presentPending              = false;
    };
}
// clang-format on
