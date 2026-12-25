#include "rhi/webgpu/webgpuSwapchain.h"
#include "rhi/webgpu/webgpuDevice.h"
#include "rhi/webgpu/webgpuUtils.h"

#include "spdlog/spdlog.h"

#include <string>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__EMSCRIPTEN__)
#include <emscripten/em_js.h>
#include <emscripten/html5.h>

// The browser shows the canvas once the page gives the thread back. So present suspends the program (JSPI or Asyncify)
// until the browser asks for the next frame, which also paces the loop to the display, as FIFO does.
EM_ASYNC_JS(void, waitForNextFrame, (), {
    await new Promise(requestAnimationFrame);
});
#endif

namespace rasm::rhi
{
    namespace
    {
        // The window's surface: a HWND on Windows, a CAMetalLayer on macOS, as D3D12's and Metal's swapchains take them, and a
        // canvas in a page.
        WGPUSurface createSurface(WGPUInstance instance, const NativeWindow &window)
        {
            WGPUSurfaceDescriptor surfaceDesc = {.label = toStringView("RASM Surface")};
#if defined(_WIN32)
            if (window.type != NativeWindowType::WINDOWS || window.window == nullptr)
            {
                spdlog::error("WebGPU: a surface needs a Windows window (NativeWindowType::WINDOWS).");
                return nullptr;
            }
            // A null display is the executable's own instance (NativeWindow), as the Vulkan surface takes it.
            void *module = window.display != nullptr ? window.display : static_cast<void *>(GetModuleHandleW(nullptr));
            WGPUSurfaceSourceWindowsHWND source = {.chain = {.sType = WGPUSType_SurfaceSourceWindowsHWND}, .hinstance = module, .hwnd = window.window};
#elif defined(__EMSCRIPTEN__)
            if (window.type != NativeWindowType::CANVAS || window.window == nullptr)
            {
                spdlog::error("WebGPU: a surface needs the page's canvas (NativeWindowType::CANVAS), named by a CSS selector.");
                return nullptr;
            }
            // The port would call a method of the canvas that is not there.
            int width = 0;
            int height = 0;
            if (emscripten_get_canvas_element_size(static_cast<const char *>(window.window), &width, &height) != EMSCRIPTEN_RESULT_SUCCESS)
            {
                spdlog::error("WebGPU: the page has no canvas '{}'.", static_cast<const char *>(window.window));
                return nullptr;
            }
            WGPUEmscriptenSurfaceSourceCanvasHTMLSelector source = {.chain = {.sType = WGPUSType_EmscriptenSurfaceSourceCanvasHTMLSelector},
                                                                    .selector = {.data = static_cast<const char *>(window.window), .length = WGPU_STRLEN}};
#else
            if (window.type != NativeWindowType::METAL || window.window == nullptr)
            {
                spdlog::error("WebGPU: a surface needs a window's CAMetalLayer (NativeWindowType::METAL).");
                return nullptr;
            }
            WGPUSurfaceSourceMetalLayer source = {.chain = {.sType = WGPUSType_SurfaceSourceMetalLayer}, .layer = window.window};
#endif
            surfaceDesc.nextInChain = &source.chain;
            WGPUSurface surface = wgpuInstanceCreateSurface(instance, &surfaceDesc);
            if (surface == nullptr)
                spdlog::error("WebGPU: failed to create the window's surface.");
            return surface;
        }
    }

    WebGPUSwapchain::WebGPUSwapchain(WebGPUDevice &device, const NativeWindow &window) : device(device), window(window) {}

    WebGPUSwapchain::~WebGPUSwapchain()
    {
        for (WebGPUTexture &image : images)
            releaseImage(image);
        if (surface != nullptr)
        {
            wgpuSurfaceUnconfigure(surface);
            wgpuSurfaceRelease(surface);
        }
    }

    bool WebGPUSwapchain::initialize(const SwapchainDesc &desc)
    {
        surface = createSurface(device.getInstance(), window);
        if (surface == nullptr)
            return false;

        // UNORM images drawn through an sRGB view, as on D3D12, so a pass can also write encoded colors (the UI's). Dawn
        // 20260219's Vulkan swapchain drops the configuration's view formats: sRGB images there, with no UNORM view (D73).
        WGPUSurfaceCapabilities capabilities = {};
        if (wgpuSurfaceGetCapabilities(surface, device.getAdapter(), &capabilities) != WGPUStatus_Success)
        {
            spdlog::error("WebGPU: the adapter can't present to the window's surface.");
            return false;
        }
        const WGPUTextureFormat unormFirst[] = {WGPUTextureFormat_BGRA8Unorm, WGPUTextureFormat_RGBA8Unorm, WGPUTextureFormat_BGRA8UnormSrgb, WGPUTextureFormat_RGBA8UnormSrgb};
        const WGPUTextureFormat srgbFirst[] = {WGPUTextureFormat_BGRA8UnormSrgb, WGPUTextureFormat_RGBA8UnormSrgb, WGPUTextureFormat_BGRA8Unorm, WGPUTextureFormat_RGBA8Unorm};
        for (WGPUTextureFormat candidate : device.getBackendType() == WGPUBackendType_Vulkan ? srgbFirst : unormFirst)
        {
            for (size_t i = 0; i < capabilities.formatCount && format == WGPUTextureFormat_Undefined; ++i)
            {
                if (capabilities.formats[i] == candidate)
                    format = candidate;
            }
        }
        // Copies out of the images read the frame back (RenderContext::copyTextureToBuffer).
        usage = WGPUTextureUsage_RenderAttachment | (OWN_IMAGES ? WGPUTextureUsage_CopySrc : capabilities.usages & WGPUTextureUsage_CopySrc);
        bool hasMailbox = false;
        bool hasImmediate = false;
        for (size_t i = 0; i < capabilities.presentModeCount; ++i)
        {
            hasMailbox = hasMailbox || capabilities.presentModes[i] == WGPUPresentMode_Mailbox;
            hasImmediate = hasImmediate || capabilities.presentModes[i] == WGPUPresentMode_Immediate;
        }
        // Dawn's Metal backend lists Mailbox but presents it with vsync, as FIFO: a CAMetalLayer has no such mode.
        hasMailbox = hasMailbox && device.getBackendType() != WGPUBackendType_Metal;
        const PresentMode mode = choosePresentMode(desc.presentMode, hasMailbox, hasImmediate);
        if (mode != PresentMode::FIFO)
            presentMode = mode == PresentMode::MAILBOX ? WGPUPresentMode_Mailbox : WGPUPresentMode_Immediate;
        wgpuSurfaceCapabilitiesFreeMembers(capabilities);
        if (format == WGPUTextureFormat_Undefined)
        {
            spdlog::error("WebGPU: the window's surface has no BGRA8 or RGBA8 images.");
            return false;
        }
        const bool bgra = format == WGPUTextureFormat_BGRA8Unorm || format == WGPUTextureFormat_BGRA8UnormSrgb;
        for (uint32_t i = 0; i < IMAGE_COUNT; ++i)
        {
            WebGPUTexture &image = images[i];
            image.desc = {.name = "Swapchain Image " + std::to_string(i),
                          .format = bgra ? Format::B8G8R8A8_SRGB : Format::R8G8B8A8_SRGB,
                          .usage = TextureUsage::COLOR_ATTACHMENT,
                          .readable = (usage & WGPUTextureUsage_CopySrc) != 0,
                          .encodedView = rhi::getEncodedFormat(format) == WGPUTextureFormat_Undefined}; // UNORM images
            image.format = format;
            image.viewFormat = toWGPUFormat(image.desc.format);
            image.surface = true;
        }
        return configure(desc.width, desc.height);
    }

    bool WebGPUSwapchain::configure(uint32_t width, uint32_t height)
    {
        // UNORM images take their sRGB view as a view format. A surface that present only copies to needs no view.
        const WGPUTextureFormat viewFormats[] = {images[0].viewFormat};
        const bool encoded = images[0].desc.encodedView && !OWN_IMAGES;
        const WGPUSurfaceConfiguration config = {.device = device.getWGPUDevice(),
                                                 .format = format,
                                                 .usage = OWN_IMAGES ? WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopyDst : usage,
                                                 .width = width,
                                                 .height = height,
                                                 .viewFormatCount = encoded ? 1u : 0u,
                                                 .viewFormats = viewFormats,
                                                 .alphaMode = WGPUCompositeAlphaMode_Opaque,
                                                 .presentMode = presentMode};
        wgpuSurfaceConfigure(surface, &config);
        extent = {width, height};
        for (WebGPUTexture &image : images)
        {
            image.desc.width = width;
            image.desc.height = height;
        }
        return !OWN_IMAGES || createImages();
    }

    bool WebGPUSwapchain::createImages()
    {
        device.pushErrorScope();
        for (WebGPUTexture &image : images)
        {
            const WGPUTextureDescriptor textureDesc = {.label = toStringView(image.desc.name),
                                                       .usage = usage,
                                                       .dimension = WGPUTextureDimension_2D,
                                                       .size = {extent.x, extent.y, 1},
                                                       .format = format,
                                                       .mipLevelCount = 1,
                                                       .sampleCount = 1,
                                                       .viewFormatCount = image.desc.encodedView ? 1u : 0u,
                                                       .viewFormats = &image.viewFormat};
            image.texture = wgpuDeviceCreateTexture(device.getWGPUDevice(), &textureDesc);
            createViews(image);
        }
        return device.popErrorScope("images of the swapchain", std::to_string(extent.x) + " x " + std::to_string(extent.y));
    }

    // The program must not be suspended between taking the surface's texture and the submit that writes it.
    bool WebGPUSwapchain::copyToSurface()
    {
        WGPUSurfaceTexture surfaceTexture = {};
        wgpuSurfaceGetCurrentTexture(surface, &surfaceTexture);
        if (surfaceTexture.texture == nullptr)
            return false;
        const WGPUTexelCopyTextureInfo source = {.texture = images[imageIndex].texture, .aspect = WGPUTextureAspect_All};
        const WGPUTexelCopyTextureInfo destination = {.texture = surfaceTexture.texture, .aspect = WGPUTextureAspect_All};
        const WGPUExtent3D size = {extent.x, extent.y, 1};
        WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(device.getWGPUDevice(), nullptr);
        wgpuCommandEncoderCopyTextureToTexture(encoder, &source, &destination, &size);
        WGPUCommandBuffer commands = wgpuCommandEncoderFinish(encoder, nullptr);
        wgpuQueueSubmit(device.getWGPUQueue(), 1, &commands);
        wgpuCommandBufferRelease(commands);
        wgpuCommandEncoderRelease(encoder);
        wgpuTextureRelease(surfaceTexture.texture);
        return true;
    }

    void WebGPUSwapchain::createViews(WebGPUTexture &image)
    {
        image.view = device.createView(image.texture, image.viewFormat, WGPUTextureViewDimension_2D, 0, image.desc.name);
        if (image.desc.encodedView)
            image.encodedView = device.createView(image.texture, image.format, WGPUTextureViewDimension_2D, 0, image.desc.name + " (encoded)");
    }

    void WebGPUSwapchain::releaseImage(WebGPUTexture &image)
    {
        if (image.view != nullptr)
            wgpuTextureViewRelease(image.view);
        if (image.encodedView != nullptr)
            wgpuTextureViewRelease(image.encodedView);
        if (image.texture != nullptr)
            wgpuTextureRelease(image.texture);
        image.view = nullptr;
        image.encodedView = nullptr;
        image.texture = nullptr;
    }

    // The surface's texture of this frame goes into the next slot, with its views. Images of its own stay in their slots.
    SwapchainStatus WebGPUSwapchain::acquireNextImage(uint32_t &outImageIndex)
    {
        if (surface == nullptr || extent.x == 0)
            return SwapchainStatus::OUT_OF_DATE;
        if (acquired)
        {
            outImageIndex = imageIndex;
            return SwapchainStatus::OK;
        }
        if (OWN_IMAGES)
        {
            imageIndex = (imageIndex + 1) % IMAGE_COUNT;
            acquired = true;
            outImageIndex = imageIndex;
            return SwapchainStatus::OK;
        }
        WGPUSurfaceTexture surfaceTexture = {};
        wgpuSurfaceGetCurrentTexture(surface, &surfaceTexture);
        switch (surfaceTexture.status)
        {
        case WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal:
        case WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal:
            break;
        case WGPUSurfaceGetCurrentTextureStatus_Outdated:
        case WGPUSurfaceGetCurrentTextureStatus_Lost:
            if (surfaceTexture.texture != nullptr)
                wgpuTextureRelease(surfaceTexture.texture);
            return SwapchainStatus::OUT_OF_DATE;
        default:
            if (surfaceTexture.texture != nullptr)
                wgpuTextureRelease(surfaceTexture.texture);
            spdlog::error("WebGPU: failed to get the surface's texture (status {}).", static_cast<uint32_t>(surfaceTexture.status));
            return SwapchainStatus::FAILURE;
        }
        imageIndex = (imageIndex + 1) % IMAGE_COUNT;
        WebGPUTexture &image = images[imageIndex];
        releaseImage(image);
        image.texture = surfaceTexture.texture;
        createViews(image);
        acquired = true;
        outImageIndex = imageIndex;
        return surfaceTexture.status == WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal ? SwapchainStatus::SUBOPTIMAL : SwapchainStatus::OK;
    }

    bool WebGPUSwapchain::isAcquired() const
    {
        return acquired;
    }

    // After the submit that drew the image: WebGPU orders the present after it on the one queue.
    SwapchainStatus WebGPUSwapchain::present()
    {
        if (surface == nullptr)
            return SwapchainStatus::OUT_OF_DATE;
        if (!acquired)
        {
            spdlog::error("Present needs an acquired swapchain image.");
            return SwapchainStatus::FAILURE;
        }
        acquired = false;
        if (OWN_IMAGES && !copyToSurface())
        {
            spdlog::error("WebGPU: failed to get the surface's texture to present.");
            return SwapchainStatus::FAILURE;
        }
#if defined(__EMSCRIPTEN__)
        waitForNextFrame();
#else
        if (wgpuSurfacePresent(surface) != WGPUStatus_Success)
        {
            spdlog::error("WebGPU: failed to present.");
            return SwapchainStatus::FAILURE;
        }
#endif
        return SwapchainStatus::OK;
    }

    // A minimized window has no pixels: the surface keeps its configuration until it has some again.
    SwapchainStatus WebGPUSwapchain::resize(uint32_t width, uint32_t height)
    {
        if (width == 0 || height == 0)
            return SwapchainStatus::OUT_OF_DATE;
        device.waitIdle();
        for (WebGPUTexture &image : images)
            releaseImage(image);
        acquired = false;
        return configure(width, height) ? SwapchainStatus::OK : SwapchainStatus::FAILURE;
    }

    uint32_t WebGPUSwapchain::getImageCount() const
    {
        return extent.x > 0 ? IMAGE_COUNT : 0;
    }

    Texture *WebGPUSwapchain::getImage(uint32_t index)
    {
        return index < IMAGE_COUNT ? &images[index] : nullptr;
    }

    Format WebGPUSwapchain::getFormat() const
    {
        return images[0].desc.format;
    }

    Format WebGPUSwapchain::getEncodedFormat() const
    {
        if (!images[0].desc.encodedView)
            return Format::UNKNOWN;
        return images[0].desc.format == Format::B8G8R8A8_SRGB ? Format::B8G8R8A8_UNORM : Format::R8G8B8A8_UNORM;
    }

    glm::uvec2 WebGPUSwapchain::getExtent() const
    {
        return extent;
    }
}
