#include "rhi/vulkan/vulkanSwapchain.h"
#include "rhi/vulkan/vulkanDevice.h"
#include "rhi/vulkan/vulkanUtils.h"

#include "spdlog/spdlog.h"

#include <algorithm>
#include <string>
#include <vector>

namespace rasm::rhi
{
    namespace
    {
        SwapchainStatus toSwapchainStatus(VkResult result)
        {
            switch (result)
            {
            case VK_SUCCESS:
                return SwapchainStatus::OK;
            case VK_SUBOPTIMAL_KHR:
                return SwapchainStatus::SUBOPTIMAL;
            case VK_ERROR_OUT_OF_DATE_KHR:
                return SwapchainStatus::OUT_OF_DATE;
            default:
                return SwapchainStatus::FAILURE;
            }
        }

        // B8G8R8A8_SRGB, the format the swapchain asks for first, which vk-bootstrap takes when the surface has it.
        bool surfaceHasBgraSrgbFormat(const vkb::Device &device)
        {
            uint32_t count = 0;
            if (vkGetPhysicalDeviceSurfaceFormatsKHR(device.physical_device.physical_device, device.surface, &count, nullptr) != VK_SUCCESS)
                return false;
            std::vector<VkSurfaceFormatKHR> formats(count);
            if (vkGetPhysicalDeviceSurfaceFormatsKHR(device.physical_device.physical_device, device.surface, &count, formats.data()) != VK_SUCCESS)
                return false;
            return std::any_of(formats.begin(), formats.begin() + count, [](const VkSurfaceFormatKHR &format)
                               { return format.format == VK_FORMAT_B8G8R8A8_SRGB && format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR; });
        }

        PresentMode chooseSurfacePresentMode(const vkb::Device &device, PresentMode asked)
        {
            if (asked == PresentMode::FIFO)
                return asked;
            uint32_t count = 0;
            std::vector<VkPresentModeKHR> modes;
            if (vkGetPhysicalDeviceSurfacePresentModesKHR(device.physical_device.physical_device, device.surface, &count, nullptr) == VK_SUCCESS)
            {
                modes.resize(count);
                if (vkGetPhysicalDeviceSurfacePresentModesKHR(device.physical_device.physical_device, device.surface, &count, modes.data()) != VK_SUCCESS)
                    modes.clear();
            }
            return choosePresentMode(asked, std::count(modes.begin(), modes.end(), VK_PRESENT_MODE_MAILBOX_KHR) > 0,
                                     std::count(modes.begin(), modes.end(), VK_PRESENT_MODE_IMMEDIATE_KHR) > 0);
        }

        VkPresentModeKHR toVkPresentMode(PresentMode mode)
        {
            switch (mode)
            {
            case PresentMode::MAILBOX:
                return VK_PRESENT_MODE_MAILBOX_KHR;
            case PresentMode::IMMEDIATE:
                return VK_PRESENT_MODE_IMMEDIATE_KHR;
            default:
                return VK_PRESENT_MODE_FIFO_KHR;
            }
        }

        bool surfaceAllowsCopies(const vkb::Device &device)
        {
            VkSurfaceCapabilitiesKHR capabilities = {};
            if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device.physical_device.physical_device, device.surface, &capabilities) != VK_SUCCESS)
                return false;
            return (capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
        }

        // With NVIDIA's overlay on, the present modes other than FIFO crashed vkDestroyDevice when the window filled the screen (B21).
        // The extent is only used when the surface leaves it to the swapchain (currentExtent == 0xFFFFFFFF, e.g. Wayland).
        // With mutable formats the images can also be viewed as UNORM, which the UI draws through. The format list must
        // hold the swapchain's format, so only a surface that has B8G8R8A8_SRGB gets them; mutableFormat says whether it did.
        // The images are copy sources for Renderer::readFrame when the surface allows it.
        vkb::Result<vkb::Swapchain> buildSwapchain(const vkb::Device &device, uint32_t width, uint32_t height, PresentMode presentMode, const vkb::Swapchain *oldSwapchain, bool &mutableFormat, bool &readable)
        {
            vkb::SwapchainBuilder swapchainBuilder{device};
            swapchainBuilder.set_desired_format({VK_FORMAT_B8G8R8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR})
                .add_fallback_format({VK_FORMAT_R8G8B8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR})
                .add_fallback_format({VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR})
                .add_fallback_format({VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR})
                .set_desired_present_mode(toVkPresentMode(presentMode))
                .set_desired_extent(width, height);
            if (oldSwapchain != nullptr)
                swapchainBuilder.set_old_swapchain(*oldSwapchain);
            const VkFormat viewFormats[2] = {VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_B8G8R8A8_UNORM};
            VkImageFormatListCreateInfo formatList = {.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO, .viewFormatCount = 2, .pViewFormats = viewFormats};
            mutableFormat = mutableFormat && surfaceHasBgraSrgbFormat(device);
            if (mutableFormat)
                swapchainBuilder.set_create_flags(VK_SWAPCHAIN_CREATE_MUTABLE_FORMAT_BIT_KHR).add_pNext(&formatList);
            readable = surfaceAllowsCopies(device);
            if (readable)
                swapchainBuilder.add_image_usage_flags(VK_IMAGE_USAGE_TRANSFER_SRC_BIT);

            auto swapRet = swapchainBuilder.build();
            if (!swapRet)
                spdlog::error("Failed to create swapchain. Error: {}", swapRet.error().message());
            return swapRet;
        }

        VkSemaphore createSemaphore(VulkanDevice &device, VkSemaphoreType type, const std::string &name)
        {
            VkSemaphoreTypeCreateInfo typeInfo = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO, .semaphoreType = type, .initialValue = 0};
            VkSemaphoreCreateInfo semaphoreInfo = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, .pNext = &typeInfo};
            VkSemaphore semaphore = VK_NULL_HANDLE;
            auto result = device.getVkTable().vkCreateSemaphore(device.getVkDevice(), &semaphoreInfo, nullptr, &semaphore);
            if (result != VK_SUCCESS)
            {
                spdlog::error("Failed to create semaphore. Error: {}", toVkResultString(result));
                return VK_NULL_HANDLE;
            }
            device.setObjectName(VK_OBJECT_TYPE_SEMAPHORE, reinterpret_cast<uint64_t>(semaphore), name);
            return semaphore;
        }
    }

    VulkanSwapchain::VulkanSwapchain(VulkanDevice &device, VkSurfaceKHR surface, bool ownsSurface) : device(device), vk(device.getVkTable()), surface(surface), ownsSurface(ownsSurface) {}

    // The device's vk-bootstrap state, with this swapchain's surface: a second window has its own.
    vkb::Device VulkanSwapchain::getSurfaceDevice() const
    {
        vkb::Device surfaceDevice = device.getVkbDevice();
        surfaceDevice.surface = surface;
        return surfaceDevice;
    }

    VulkanSwapchain::~VulkanSwapchain()
    {
        releasePendingSemaphores();
        device.waitIdle();
        destroySwapchain();

        for (auto semaphore : presentSemaphores)
            vk.vkDestroySemaphore(device.getVkDevice(), semaphore, nullptr);
        for (auto semaphore : acquireSemaphores)
        {
            if (semaphore != VK_NULL_HANDLE)
                vk.vkDestroySemaphore(device.getVkDevice(), semaphore, nullptr);
        }
        if (releaseTimeline != VK_NULL_HANDLE)
            vk.vkDestroySemaphore(device.getVkDevice(), releaseTimeline, nullptr);
        if (ownsSurface && surface != VK_NULL_HANDLE)
            vkDestroySurfaceKHR(device.getVkInstance(), surface, nullptr);
    }

    bool VulkanSwapchain::initialize(const SwapchainDesc &desc)
    {
        for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i)
        {
            acquireSemaphores[i] = createSemaphore(device, VK_SEMAPHORE_TYPE_BINARY, "Swapchain Acquire " + std::to_string(i));
            if (acquireSemaphores[i] == VK_NULL_HANDLE)
                return false;
        }
        releaseTimeline = createSemaphore(device, VK_SEMAPHORE_TYPE_TIMELINE, "Swapchain Release");
        if (releaseTimeline == VK_NULL_HANDLE)
            return false;

        mutableFormat = device.hasMutableSwapchainFormat();
        presentMode = chooseSurfacePresentMode(getSurfaceDevice(), desc.presentMode);
        auto swapRet = buildSwapchain(getSurfaceDevice(), desc.width, desc.height, presentMode, nullptr, mutableFormat, readable);
        if (!swapRet)
            return false;

        swapchain = swapRet.value();
        // A surface with none of the formats asked for gives its first one, which RASM may have no name for.
        if (toFormat(swapchain.image_format) == Format::UNKNOWN)
        {
            spdlog::error("The window has no 8-bit color format: RASM cannot draw to its VkFormat {}.", static_cast<int>(swapchain.image_format));
            return false;
        }
        if (swapchain.image_format != VK_FORMAT_B8G8R8A8_SRGB && swapchain.image_format != VK_FORMAT_R8G8B8A8_SRGB)
            spdlog::warn("The window has no 8-bit sRGB format and gets VkFormat {}: RASM writes linear color, so its image will be too dark.", static_cast<int>(swapchain.image_format));
        return createImages();
    }

    bool VulkanSwapchain::createImages()
    {
        auto imagesResult = swapchain.get_images();
        if (!imagesResult)
        {
            spdlog::error("Failed to get swapchain images: {}", imagesResult.error().message());
            return false;
        }
        auto viewsResult = swapchain.get_image_views();
        if (!viewsResult)
        {
            spdlog::error("Failed to get swapchain image views: {}", viewsResult.error().message());
            return false;
        }
        const auto &vkImages = imagesResult.value();
        const auto &vkViews = viewsResult.value();

        images.resize(vkImages.size());
        for (size_t i = 0; i < vkImages.size(); ++i)
        {
            auto &image = images[i];
            image.image = vkImages[i];
            image.view = vkViews[i];
            image.desc.name = "Swapchain Image " + std::to_string(i);
            image.desc.width = swapchain.extent.width;
            image.desc.height = swapchain.extent.height;
            image.desc.format = toFormat(swapchain.image_format);
            image.desc.usage = TextureUsage::COLOR_ATTACHMENT;
            image.desc.readable = readable;
            device.setObjectName(VK_OBJECT_TYPE_IMAGE_VIEW, reinterpret_cast<uint64_t>(image.view), image.desc.name);
        }
        // After every image holds its view, so a failure here leaves destroyImages all of them to destroy.
        for (auto &image : images)
        {
            if (getEncodedFormat() == Format::UNKNOWN)
                break;
            const VkImageViewCreateInfo viewInfo = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                                    .image = image.image,
                                                    .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                                    .format = VK_FORMAT_B8G8R8A8_UNORM,
                                                    .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1}};
            const VkResult result = vk.vkCreateImageView(device.getVkDevice(), &viewInfo, nullptr, &image.encodedView);
            if (result != VK_SUCCESS)
            {
                spdlog::error("Failed to create the swapchain's UNORM view. Error: {}", toVkResultString(result));
                return false;
            }
            device.setObjectName(VK_OBJECT_TYPE_IMAGE_VIEW, reinterpret_cast<uint64_t>(image.encodedView), image.desc.name + " UNORM");
        }

        // One per image rather than per frame: an image is only acquired again after its present finished, so
        // its semaphore is free by then. They outlive a resize, because a present can still be waiting on one
        // after the device is idle; only images beyond the old count need a new semaphore.
        for (size_t i = presentSemaphores.size(); i < images.size(); ++i)
        {
            auto semaphore = createSemaphore(device, VK_SEMAPHORE_TYPE_BINARY, "Swapchain Present " + std::to_string(i));
            if (semaphore == VK_NULL_HANDLE)
                return false;
            presentSemaphores.push_back(semaphore);
        }
        return true;
    }

    void VulkanSwapchain::destroyImages()
    {
        for (const auto &image : images)
        {
            if (image.view != VK_NULL_HANDLE)
                vk.vkDestroyImageView(device.getVkDevice(), image.view, nullptr);
            if (image.encodedView != VK_NULL_HANDLE)
                vk.vkDestroyImageView(device.getVkDevice(), image.encodedView, nullptr);
        }
        images.clear();
    }

    void VulkanSwapchain::destroySwapchain()
    {
        destroyImages();
        if (swapchain.swapchain != VK_NULL_HANDLE)
            vkb::destroy_swapchain(swapchain);
        swapchain = {};
    }

    // A binary semaphore that is signaled but never waited on can't be signaled again. When the swapchain is
    // replaced between acquire and present, a wait-only submit consumes those signals; the caller then idles the device.
    void VulkanSwapchain::releasePendingSemaphores()
    {
        VkSemaphoreSubmitInfo waits[2] = {};
        uint32_t waitCount = 0;
        if (acquiredSlot != NO_ACQUIRE && !acquireWaited)
        {
            waits[waitCount++] = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
                                  .semaphore = acquireSemaphores[acquiredSlot],
                                  .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT};
        }
        if (presentPending)
        {
            waits[waitCount++] = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
                                  .semaphore = presentSemaphores[imageIndex],
                                  .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT};
        }
        acquiredSlot = NO_ACQUIRE;
        acquireWaited = false;
        presentPending = false;
        if (waitCount == 0)
            return;

        VkSubmitInfo2 submitInfo = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2, .waitSemaphoreInfoCount = waitCount, .pWaitSemaphoreInfos = waits};
        auto result = vk.vkQueueSubmit2(device.getGraphicsQueue()->getVkQueue(), 1, &submitInfo, VK_NULL_HANDLE);
        if (result != VK_SUCCESS)
            spdlog::error("Failed to release the swapchain semaphores. Error: {}", toVkResultString(result));
    }

    SwapchainStatus VulkanSwapchain::acquireNextImage(uint32_t &outImageIndex)
    {
        if (swapchain.swapchain == VK_NULL_HANDLE)
            return SwapchainStatus::OUT_OF_DATE;

        // The last acquired image was never submitted, e.g. because the submit failed. It is still ours and its
        // semaphore is still signaled, so hand it out again rather than acquiring another.
        if (acquiredSlot != NO_ACQUIRE)
        {
            outImageIndex = imageIndex;
            return SwapchainStatus::OK;
        }
        if (presentPending)
        {
            spdlog::error("The last swapchain image was submitted but never presented.");
            return SwapchainStatus::FAILURE;
        }

        // An acquire semaphore is free again once the submit that waited on it has finished. Tracking that here
        // keeps the swapchain correct whatever cadence the caller acquires at.
        const uint32_t slot = nextAcquireSlot;
        if (acquireReleaseValues[slot] > 0)
        {
            VkSemaphoreWaitInfo waitInfo = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO,
                                            .semaphoreCount = 1,
                                            .pSemaphores = &releaseTimeline,
                                            .pValues = &acquireReleaseValues[slot]};
            auto waitResult = vk.vkWaitSemaphores(device.getVkDevice(), &waitInfo, UINT64_MAX);
            if (waitResult != VK_SUCCESS)
            {
                spdlog::error("Failed to wait for a swapchain acquire semaphore. Error: {}", toVkResultString(waitResult));
                return SwapchainStatus::FAILURE;
            }
        }

        uint32_t acquiredIndex = 0;
        auto result = vk.vkAcquireNextImageKHR(device.getVkDevice(), swapchain.swapchain, UINT64_MAX, acquireSemaphores[slot], VK_NULL_HANDLE, &acquiredIndex);
        auto status = toSwapchainStatus(result);
        if (status == SwapchainStatus::FAILURE)
            spdlog::error("Failed to acquire next image. Error: {}", toVkResultString(result));

        // On OUT_OF_DATE the semaphore was not signaled, so it stays free for the next attempt.
        if (status == SwapchainStatus::OK || status == SwapchainStatus::SUBOPTIMAL)
        {
            acquiredSlot = slot;
            nextAcquireSlot = (slot + 1) % MAX_FRAMES_IN_FLIGHT;
            imageIndex = acquiredIndex;
            outImageIndex = acquiredIndex;
        }
        return status;
    }

    // The first submit of a frame that touches the image waits for it. A frame split into several submits
    // waits only once: the semaphore is binary, so a second wait would never end.
    bool VulkanSwapchain::getAcquireWait(VkSemaphoreSubmitInfo &acquireWait, uint32_t &waitCount) const
    {
        waitCount = 0;
        if (acquiredSlot == NO_ACQUIRE)
        {
            spdlog::error("A submit that uses the swapchain image needs one acquired since the last present.");
            return false;
        }
        if (acquireWaited)
            return true;

        // Writing the image starts at color output, which the barrier out of UNKNOWN also waits for, so the
        // layout transition happens after the acquire.
        acquireWait = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
                       .semaphore = acquireSemaphores[acquiredSlot],
                       .stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT};
        waitCount = 1;
        return true;
    }

    void VulkanSwapchain::onAcquireWaited()
    {
        acquireWaited = true;
    }

    bool VulkanSwapchain::getPresentSignals(VkSemaphoreSubmitInfo &presentSignal, VkSemaphoreSubmitInfo &releaseSignal) const
    {
        if (acquiredSlot == NO_ACQUIRE)
        {
            spdlog::error("A submit that presents needs a swapchain image acquired since the last such submit.");
            return false;
        }

        presentSignal = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
                         .semaphore = presentSemaphores[imageIndex],
                         .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT};
        releaseSignal = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
                         .semaphore = releaseTimeline,
                         .value = releaseValue + 1,
                         .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT};
        return true;
    }

    void VulkanSwapchain::onSubmitted()
    {
        ++releaseValue;
        acquireReleaseValues[acquiredSlot] = releaseValue;
        acquiredSlot = NO_ACQUIRE;
        acquireWaited = false;
        presentPending = true;
    }

    SwapchainStatus VulkanSwapchain::present()
    {
        if (swapchain.swapchain == VK_NULL_HANDLE)
            return SwapchainStatus::OUT_OF_DATE;
        if (!presentPending)
        {
            spdlog::error("Present needs a successful submit that names the swapchain.");
            return SwapchainStatus::FAILURE;
        }

        // Even a present the engine rejects with OUT_OF_DATE still waits on the semaphore.
        presentPending = false;

        VkPresentInfoKHR presentInfo = {
            .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
            .waitSemaphoreCount = 1,
            .pWaitSemaphores = &presentSemaphores[imageIndex],
            .swapchainCount = 1,
            .pSwapchains = &swapchain.swapchain,
            .pImageIndices = &imageIndex};

        auto result = vk.vkQueuePresentKHR(device.getGraphicsQueue()->getVkQueue(), &presentInfo);
        auto status = toSwapchainStatus(result);
        if (status == SwapchainStatus::FAILURE)
            spdlog::error("Failed to present swapchain image. Error: {}", toVkResultString(result));
        return status;
    }

    SwapchainStatus VulkanSwapchain::resize(uint32_t width, uint32_t height)
    {
        // A minimized window has a 0x0 surface, and no swapchain can be created for it. Keep the
        // old swapchain until the surface has pixels again (B5). Both early returns leave it untouched.
        VkSurfaceCapabilitiesKHR capabilities{};
        auto capsResult = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device.getVkPhysicalDevice(), surface, &capabilities);
        if (capsResult != VK_SUCCESS)
        {
            spdlog::error("Failed to query surface capabilities. Error: {}", toVkResultString(capsResult));
            return SwapchainStatus::FAILURE;
        }
        if (capabilities.currentExtent.width == 0 || capabilities.currentExtent.height == 0)
            return SwapchainStatus::OUT_OF_DATE;

        releasePendingSemaphores();
        device.waitIdle();

        destroyImages();
        mutableFormat = device.hasMutableSwapchainFormat();
        auto swapRet = buildSwapchain(getSurfaceDevice(), width, height, presentMode, swapchain.swapchain != VK_NULL_HANDLE ? &swapchain : nullptr, mutableFormat, readable);

        // Passing it as oldSwapchain retired the old swapchain, even if creation failed, so it is destroyed
        // either way. Without a swapchain, acquire reports OUT_OF_DATE so the caller keeps trying to recreate it.
        if (swapchain.swapchain != VK_NULL_HANDLE)
            vkb::destroy_swapchain(swapchain);
        swapchain = {};
        if (!swapRet)
            return SwapchainStatus::FAILURE;

        swapchain = swapRet.value();
        if (!createImages())
        {
            destroySwapchain();
            return SwapchainStatus::FAILURE;
        }
        return SwapchainStatus::OK;
    }

    uint32_t VulkanSwapchain::getImageCount() const
    {
        return static_cast<uint32_t>(images.size());
    }

    Texture *VulkanSwapchain::getImage(uint32_t index)
    {
        return &images[index];
    }

    Format VulkanSwapchain::getFormat() const
    {
        return toFormat(swapchain.image_format);
    }

    // Only a B8G8R8A8_SRGB swapchain has a UNORM view, and only where formats are mutable.
    Format VulkanSwapchain::getEncodedFormat() const
    {
        return mutableFormat && swapchain.image_format == VK_FORMAT_B8G8R8A8_SRGB ? Format::B8G8R8A8_UNORM : Format::UNKNOWN;
    }

    glm::uvec2 VulkanSwapchain::getExtent() const
    {
        return {swapchain.extent.width, swapchain.extent.height};
    }
}
