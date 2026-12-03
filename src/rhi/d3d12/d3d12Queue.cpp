#include "rhi/d3d12/d3d12Queue.h"
#include "rhi/d3d12/d3d12CommandBuffer.h"
#include "rhi/d3d12/d3d12Device.h"
#include "rhi/d3d12/d3d12Swapchain.h"
#include "rhi/d3d12/d3d12Utils.h"

#include "spdlog/spdlog.h"

namespace rasm::rhi
{
    D3D12Queue::D3D12Queue(D3D12Device &device, ComPtr<ID3D12CommandQueue> queue) : device(device), queue(std::move(queue)) {}

    // The waits come first and hold back every command list of the submit, as on Vulkan. A swapchain needs nothing here:
    // DXGI orders its images on this queue, and present() presents the one the submit drew.
    bool D3D12Queue::submit(const SubmitDesc &desc)
    {
        if (desc.commandBufferCount > MAX_SUBMIT_COMMAND_BUFFERS || desc.waitCount > MAX_SUBMIT_WAITS)
        {
            spdlog::error("A submit takes at most {} command buffers and {} fence waits.", MAX_SUBMIT_COMMAND_BUFFERS, MAX_SUBMIT_WAITS);
            return false;
        }
        for (uint32_t i = 0; i < desc.acquireCount; ++i)
        {
            if (!static_cast<D3D12Swapchain *>(desc.acquireSwapchains[i])->isAcquired())
            {
                spdlog::error("A submit that uses the swapchain image needs one acquired since the last present.");
                return false;
            }
        }
        for (uint32_t i = 0; i < desc.waitCount; ++i)
        {
            const HRESULT result = queue->Wait(static_cast<D3D12Fence *>(desc.waits[i].fence)->fence.Get(), desc.waits[i].value);
            if (FAILED(result))
            {
                spdlog::error("D3D12: failed to wait for a fence on the queue: {}.", toHresultString(result));
                device.checkDeviceRemoved(result);
                return false;
            }
        }

        ID3D12CommandList *lists[MAX_SUBMIT_COMMAND_BUFFERS] = {};
        for (uint32_t i = 0; i < desc.commandBufferCount; ++i)
            lists[i] = static_cast<D3D12CommandBuffer *>(desc.commandBuffers[i])->getCommandList();
        if (desc.commandBufferCount > 0)
            queue->ExecuteCommandLists(desc.commandBufferCount, lists);

        if (desc.signalFence != nullptr)
        {
            const HRESULT result = queue->Signal(static_cast<D3D12Fence *>(desc.signalFence)->fence.Get(), desc.signalValue);
            if (FAILED(result))
            {
                spdlog::error("D3D12: failed to signal a fence: {}.", toHresultString(result));
                device.checkDeviceRemoved(result);
                return false;
            }
        }
        for (uint32_t i = 0; i < desc.presentCount; ++i)
            static_cast<D3D12Swapchain *>(desc.presentSwapchains[i])->onSubmitted();
        return true;
    }

    ID3D12CommandQueue *D3D12Queue::getCommandQueue() const
    {
        return queue.Get();
    }
}
