#include "rhi/d3d12/d3d12Swapchain.h"
#include "rhi/d3d12/d3d12Device.h"
#include "rhi/d3d12/d3d12Utils.h"

#include "spdlog/spdlog.h"

#include <string>

namespace rasm::rhi
{
    namespace
    {
        constexpr DXGI_FORMAT BUFFER_FORMAT = DXGI_FORMAT_B8G8R8A8_UNORM;
        // A window the compositor does not show (minimized, hidden) may not take frames on time: the acquire goes on
        // after this, rather than wait for good.
        constexpr DWORD FRAME_LATENCY_TIMEOUT_MS = 1000;
    }

    D3D12Swapchain::D3D12Swapchain(D3D12Device &device, HWND window) : device(device), window(window) {}

    D3D12Swapchain::~D3D12Swapchain()
    {
        device.waitIdle();
        destroyImages();
        if (frameLatency != nullptr)
            CloseHandle(frameLatency);
    }

    // DXGI has no named modes: a flip-model Present with sync interval 0 replaces the frame that waits for the refresh
    // (MAILBOX), and with the tearing flag, which Windows must support, it is shown at once (IMMEDIATE).
    bool D3D12Swapchain::initialize(const SwapchainDesc &desc)
    {
        BOOL tearing = FALSE;
        if (FAILED(device.getDxgiFactory()->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof(tearing))))
            tearing = FALSE;
        presentMode = choosePresentMode(desc.presentMode, true, tearing == TRUE);
        if (presentMode == PresentMode::IMMEDIATE)
            flags |= DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
        const DXGI_SWAP_CHAIN_DESC1 swapchainDesc = {.Width = desc.width,
                                                     .Height = desc.height,
                                                     .Format = BUFFER_FORMAT,
                                                     .SampleDesc = {.Count = 1, .Quality = 0},
                                                     .BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT,
                                                     .BufferCount = BUFFER_COUNT,
                                                     .Scaling = DXGI_SCALING_STRETCH,
                                                     .SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD,
                                                     .AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED,
                                                     .Flags = flags};
        ComPtr<IDXGISwapChain1> swapchain1;
        HRESULT result = device.getDxgiFactory()->CreateSwapChainForHwnd(device.getGraphicsQueue()->getCommandQueue(), window, &swapchainDesc, nullptr, nullptr, &swapchain1);
        if (SUCCEEDED(result))
            result = swapchain1.As(&swapchain);
        if (FAILED(result))
        {
            spdlog::error("D3D12: failed to create the swapchain ({} x {}): {}.", desc.width, desc.height, toHresultString(result));
            return false;
        }
        // RASM's windows handle their own keys: no Alt+Enter full screen from DXGI.
        device.getDxgiFactory()->MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER);
        swapchain->SetMaximumFrameLatency(MAX_FRAMES_IN_FLIGHT);
        frameLatency = swapchain->GetFrameLatencyWaitableObject();
        return createImages();
    }

    bool D3D12Swapchain::createImages()
    {
        DXGI_SWAP_CHAIN_DESC1 desc = {};
        swapchain->GetDesc1(&desc);
        extent = {desc.Width, desc.Height};
        for (uint32_t i = 0; i < BUFFER_COUNT; ++i)
        {
            D3D12Texture &image = images[i];
            const HRESULT result = swapchain->GetBuffer(i, IID_PPV_ARGS(&image.resource));
            if (FAILED(result))
            {
                spdlog::error("D3D12: failed to get the swapchain's buffer {}: {}.", i, toHresultString(result));
                return false;
            }
            image.desc = {.name = "Swapchain Image " + std::to_string(i),
                          .width = desc.Width,
                          .height = desc.Height,
                          .format = Format::B8G8R8A8_SRGB,
                          .usage = TextureUsage::COLOR_ATTACHMENT,
                          .readable = true,
                          .encodedView = true};
            image.state = TextureUsage::UNKNOWN;
            image.viewFormat = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
            const std::wstring name(image.desc.name.begin(), image.desc.name.end());
            image.resource->SetName(name.c_str());
            if (!device.createRenderTargetViews(image))
                return false;
        }
        return true;
    }

    void D3D12Swapchain::destroyImages()
    {
        for (D3D12Texture &image : images)
        {
            device.freeViews(image);
            image.resource.Reset();
        }
        extent = glm::uvec2(0);
    }

    // The image DXGI shows next is drawn into once DXGI takes another frame. An image acquired and not yet submitted
    // (a failed submit) is handed out again.
    SwapchainStatus D3D12Swapchain::acquireNextImage(uint32_t &outImageIndex)
    {
        if (!swapchain || extent.x == 0)
            return SwapchainStatus::OUT_OF_DATE;
        if (acquired)
        {
            outImageIndex = imageIndex;
            return SwapchainStatus::OK;
        }
        if (presentPending)
        {
            spdlog::error("The last swapchain image was submitted but never presented.");
            return SwapchainStatus::FAILURE;
        }
        RECT client = {};
        if (GetClientRect(window, &client) && (client.right <= client.left || client.bottom <= client.top))
            return SwapchainStatus::OUT_OF_DATE;
        // An image acquired and dropped by a resize still holds the count it took.
        if (frameLatency != nullptr && !latencyTaken)
            latencyTaken = WaitForSingleObjectEx(frameLatency, FRAME_LATENCY_TIMEOUT_MS, FALSE) == WAIT_OBJECT_0;
        imageIndex = swapchain->GetCurrentBackBufferIndex();
        acquired = true;
        outImageIndex = imageIndex;
        return SwapchainStatus::OK;
    }

    bool D3D12Swapchain::isAcquired() const
    {
        return acquired;
    }

    void D3D12Swapchain::onSubmitted()
    {
        acquired = false;
        presentPending = true;
    }

    // Queued after the submit that drew the image, on the same queue. A window the compositor hides reports
    // DXGI_STATUS_OCCLUDED, which is no failure.
    SwapchainStatus D3D12Swapchain::present()
    {
        if (!swapchain)
            return SwapchainStatus::OUT_OF_DATE;
        if (!presentPending)
        {
            spdlog::error("Present needs a successful submit that names the swapchain.");
            return SwapchainStatus::FAILURE;
        }
        presentPending = false;
        latencyTaken = false;
        const HRESULT result = swapchain->Present(presentMode == PresentMode::FIFO ? 1 : 0, presentMode == PresentMode::IMMEDIATE ? DXGI_PRESENT_ALLOW_TEARING : 0);
        if (result == S_OK || result == DXGI_STATUS_OCCLUDED)
            return SwapchainStatus::OK;
        spdlog::error("D3D12: failed to present: {}.", toHresultString(result));
        device.checkDeviceRemoved(result);
        return SwapchainStatus::FAILURE;
    }

    // A minimized window has no pixels: the swapchain keeps its buffers until it has some again.
    SwapchainStatus D3D12Swapchain::resize(uint32_t width, uint32_t height)
    {
        if (width == 0 || height == 0)
            return SwapchainStatus::OUT_OF_DATE;
        device.waitIdle();
        destroyImages();
        acquired = false;
        presentPending = false;
        const HRESULT result = swapchain->ResizeBuffers(BUFFER_COUNT, width, height, BUFFER_FORMAT, flags);
        if (FAILED(result))
        {
            spdlog::error("D3D12: failed to resize the swapchain to {} x {}: {}.", width, height, toHresultString(result));
            device.checkDeviceRemoved(result);
            return SwapchainStatus::FAILURE;
        }
        return createImages() ? SwapchainStatus::OK : SwapchainStatus::FAILURE;
    }

    uint32_t D3D12Swapchain::getImageCount() const
    {
        return extent.x > 0 ? BUFFER_COUNT : 0;
    }

    Texture *D3D12Swapchain::getImage(uint32_t index)
    {
        return index < BUFFER_COUNT ? &images[index] : nullptr;
    }

    Format D3D12Swapchain::getFormat() const
    {
        return Format::B8G8R8A8_SRGB;
    }

    Format D3D12Swapchain::getEncodedFormat() const
    {
        return Format::B8G8R8A8_UNORM;
    }

    glm::uvec2 D3D12Swapchain::getExtent() const
    {
        return extent;
    }
}
