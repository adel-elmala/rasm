#include "rhi/metal/metalSwapchain.h"
#include "rhi/metal/metalDevice.h"
#include "rhi/metal/metalUtils.h"

#include "spdlog/spdlog.h"

#include <string>

namespace rasm::rhi
{
    MetalSwapchain::MetalSwapchain(MetalDevice &device, const NativeWindow &window) : device(device), layer(static_cast<CA::MetalLayer *>(window.window))
    {
        layer->retain();
    }

    MetalSwapchain::~MetalSwapchain()
    {
        device.waitIdle();
        for (uint32_t i = 0; i < IMAGE_COUNT; ++i)
            releaseImage(i);
        device.getMTLQueue()->removeResidencySet(layer->residencySet());
        layer->release();
    }

    // Not framebuffer-only, so its images can be copied back (RenderContext::copyTextureToBuffer) and drawn through a
    // UNORM view. The layer's residency set keeps its drawables resident on the queue.
    bool MetalSwapchain::initialize(const SwapchainDesc &desc)
    {
        layer->setDevice(device.getMTLDevice());
        layer->setPixelFormat(MTL::PixelFormatBGRA8Unorm_sRGB);
        layer->setFramebufferOnly(false);
        layer->setMaximumDrawableCount(IMAGE_COUNT);
        // A layer has vsync on or off, and no mode that drops frames without tearing.
        layer->setDisplaySyncEnabled(choosePresentMode(desc.presentMode, false, true) == PresentMode::FIFO);
        device.getMTLQueue()->addResidencySet(layer->residencySet());
        for (uint32_t i = 0; i < IMAGE_COUNT; ++i)
        {
            images[i].desc = {.name = "Swapchain Image " + std::to_string(i), .format = Format::B8G8R8A8_SRGB, .usage = TextureUsage::COLOR_ATTACHMENT, .readable = true, .encodedView = true};
            images[i].state = TextureUsage::UNKNOWN;
        }
        return resize(desc.width, desc.height) != SwapchainStatus::FAILURE;
    }

    void MetalSwapchain::releaseImage(uint32_t index)
    {
        if (images[index].encodedTexture != nullptr)
            images[index].encodedTexture->release();
        if (drawables[index] != nullptr)
            drawables[index]->release();
        images[index].encodedTexture = nullptr;
        images[index].texture = nullptr;
        drawables[index] = nullptr;
    }

    // The next slot's last drawable belongs to a frame RenderContext has waited for (IMAGE_COUNT is one more than the
    // frames in flight), so it goes first: the layer reuses a drawable only once nothing holds it, and it has as many
    // drawables as there are slots.
    SwapchainStatus MetalSwapchain::acquireNextImage(uint32_t &index)
    {
        if (extent.x == 0 || extent.y == 0)
            return SwapchainStatus::OUT_OF_DATE;
        const uint32_t next = (imageIndex + 1) % IMAGE_COUNT;
        releaseImage(next);
        AutoreleaseScope scope;
        CA::MetalDrawable *drawable = layer->nextDrawable();
        if (drawable == nullptr)
        {
            spdlog::error("Metal: the layer gave no drawable.");
            return SwapchainStatus::OUT_OF_DATE;
        }
        imageIndex = next;
        drawables[imageIndex] = drawable->retain();
        MetalTexture &image = images[imageIndex];
        image.texture = drawable->texture();
        image.encodedTexture = image.texture->newTextureView(MTL::PixelFormatBGRA8Unorm);
        image.desc.width = static_cast<uint32_t>(image.texture->width());
        image.desc.height = static_cast<uint32_t>(image.texture->height());
        image.state = TextureUsage::UNKNOWN;
        acquired = true;
        index = imageIndex;
        return SwapchainStatus::OK;
    }

    // After the submit that signals the drawable (MetalQueue::submit).
    SwapchainStatus MetalSwapchain::present()
    {
        if (!acquired)
            return SwapchainStatus::FAILURE;
        drawables[imageIndex]->present();
        acquired = false;
        return SwapchainStatus::OK;
    }

    SwapchainStatus MetalSwapchain::resize(uint32_t width, uint32_t height)
    {
        extent = glm::uvec2(width, height);
        if (width == 0 || height == 0)
            return SwapchainStatus::OUT_OF_DATE;
        layer->setDrawableSize(CGSizeMake(width, height));
        for (MetalTexture &image : images)
        {
            image.desc.width = width;
            image.desc.height = height;
        }
        return SwapchainStatus::OK;
    }

    uint32_t MetalSwapchain::getImageCount() const
    {
        return IMAGE_COUNT;
    }

    Texture *MetalSwapchain::getImage(uint32_t index)
    {
        return index < IMAGE_COUNT ? &images[index] : nullptr;
    }

    Format MetalSwapchain::getFormat() const
    {
        return Format::B8G8R8A8_SRGB;
    }

    Format MetalSwapchain::getEncodedFormat() const
    {
        return Format::B8G8R8A8_UNORM;
    }

    glm::uvec2 MetalSwapchain::getExtent() const
    {
        return extent;
    }

    CA::MetalDrawable *MetalSwapchain::getDrawable() const
    {
        return acquired ? drawables[imageIndex] : nullptr;
    }
}
