#include "rhi/webgpu/webgpuQueue.h"
#include "rhi/webgpu/webgpuCommandBuffer.h"
#include "rhi/webgpu/webgpuDevice.h"
#include "rhi/webgpu/webgpuSwapchain.h"

#include "spdlog/spdlog.h"

namespace rasm::rhi
{
    namespace
    {
        // The fence moves when a wait sees the future complete (WebGPUDevice::waitForFence), so the callback has nothing to do.
        void onWorkDone(WGPUQueueWorkDoneStatus /*status*/, WGPUStringView /*message*/, void * /*userdata1*/, void * /*userdata2*/) {}
    }

    WebGPUQueue::WebGPUQueue(WebGPUDevice &device) : device(device) {}

    // One queue runs every submit in order, so the fence waits of a submit are already met. A signal is a future of the
    // queue's work so far, which the fence keeps until a wait sees it complete (WebGPUDevice::waitForFence, getFenceValue).
    bool WebGPUQueue::submit(const SubmitDesc &desc)
    {
        if (desc.commandBufferCount > MAX_SUBMIT_COMMAND_BUFFERS)
        {
            spdlog::error("A submit takes at most {} command buffers.", MAX_SUBMIT_COMMAND_BUFFERS);
            return false;
        }
        for (uint32_t i = 0; i < desc.acquireCount; ++i)
        {
            if (!static_cast<WebGPUSwapchain *>(desc.acquireSwapchains[i])->isAcquired())
            {
                spdlog::error("A submit that uses the swapchain image needs one acquired since the last present.");
                return false;
            }
        }

        WGPUCommandBuffer commandBuffers[MAX_SUBMIT_COMMAND_BUFFERS] = {};
        for (uint32_t i = 0; i < desc.commandBufferCount; ++i)
        {
            commandBuffers[i] = static_cast<WebGPUCommandBuffer *>(desc.commandBuffers[i])->takeFinished();
            if (commandBuffers[i] == nullptr)
            {
                spdlog::error("WebGPU: a command buffer was submitted that was not ended since its last submit.");
                for (uint32_t j = 0; j < i; ++j)
                    wgpuCommandBufferRelease(commandBuffers[j]);
                return false;
            }
        }
        for (uint32_t i = 0; i < desc.commandBufferCount; ++i)
            static_cast<WebGPUCommandBuffer *>(desc.commandBuffers[i])->endMappings();
        if (desc.commandBufferCount > 0)
            wgpuQueueSubmit(device.getWGPUQueue(), desc.commandBufferCount, commandBuffers);
        for (uint32_t i = 0; i < desc.commandBufferCount; ++i)
        {
            wgpuCommandBufferRelease(commandBuffers[i]);
            static_cast<WebGPUCommandBuffer *>(desc.commandBuffers[i])->beginMappings();
        }

        if (desc.signalFence != nullptr)
        {
            auto *fence = static_cast<WebGPUFence *>(desc.signalFence);
            const WGPUQueueWorkDoneCallbackInfo callback = {.mode = WGPUCallbackMode_WaitAnyOnly, .callback = onWorkDone};
            fence->pending.push_back({.value = desc.signalValue, .future = wgpuQueueOnSubmittedWorkDone(device.getWGPUQueue(), callback)});
        }
        return true;
    }
}
