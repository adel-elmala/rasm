#include "rhi/metal/metalQueue.h"
#include "rhi/metal/metalCommandBuffer.h"
#include "rhi/metal/metalDevice.h"
#include "rhi/metal/metalSwapchain.h"

#include "spdlog/spdlog.h"

namespace rasm::rhi
{
    MetalQueue::MetalQueue(MetalDevice &device) : device(device) {}

    // The queue waits for the drawables and the fences, runs the command buffers, then signals the drawables (they may be
    // presented after it) and the fence. The residency set's changes since the last submit come first.
    bool MetalQueue::submit(const SubmitDesc &desc)
    {
        if (desc.commandBufferCount > MAX_SUBMIT_COMMAND_BUFFERS)
        {
            spdlog::error("A submit takes at most {} command buffers.", MAX_SUBMIT_COMMAND_BUFFERS);
            return false;
        }
        for (uint32_t i = 0; i < desc.acquireCount; ++i)
        {
            if (static_cast<MetalSwapchain *>(desc.acquireSwapchains[i])->getDrawable() == nullptr)
            {
                spdlog::error("A submit that uses the swapchain image needs one acquired since the last present.");
                return false;
            }
        }

        MTL4::CommandQueue *queue = device.getMTLQueue();
        device.commitResidency();
        for (uint32_t i = 0; i < desc.acquireCount; ++i)
            queue->wait(static_cast<MetalSwapchain *>(desc.acquireSwapchains[i])->getDrawable());
        for (uint32_t i = 0; i < desc.waitCount; ++i)
            queue->wait(static_cast<MetalFence *>(desc.waits[i].fence)->event, desc.waits[i].value);

        const MTL4::CommandBuffer *commandBuffers[MAX_SUBMIT_COMMAND_BUFFERS] = {};
        for (uint32_t i = 0; i < desc.commandBufferCount; ++i)
            commandBuffers[i] = static_cast<MetalCommandBuffer *>(desc.commandBuffers[i])->getMTLCommandBuffer();
        if (desc.commandBufferCount > 0)
            queue->commit(commandBuffers, desc.commandBufferCount, device.getCommitOptions());

        for (uint32_t i = 0; i < desc.presentCount; ++i)
            queue->signalDrawable(static_cast<MetalSwapchain *>(desc.presentSwapchains[i])->getDrawable());
        if (desc.signalFence != nullptr)
            queue->signalEvent(static_cast<MetalFence *>(desc.signalFence)->event, desc.signalValue);
        return true;
    }
}
