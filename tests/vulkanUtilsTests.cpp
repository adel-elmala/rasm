#include "rhi/vulkan/vulkanUtils.h"

#include "doctest/doctest.h"

#include <cstdint>

using namespace rasm;

namespace
{
    VkPhysicalDeviceMemoryProperties makeMemory(const VkMemoryPropertyFlags *flags, const uint32_t *heaps, uint32_t count)
    {
        VkPhysicalDeviceMemoryProperties memory = {};
        memory.memoryTypeCount = count;
        for (uint32_t i = 0; i < count; ++i)
            memory.memoryTypes[i] = {.propertyFlags = flags[i], .heapIndex = heaps[i]};
        return memory;
    }
}

TEST_CASE("host image copy uses only device-local memory types that copied images use too")
{
    constexpr VkMemoryPropertyFlags DEVICE = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    constexpr VkMemoryPropertyFlags HOST = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

    // The RTX 3060's types: host-copy images may use only the host-visible ones (3, 4, and 5 through resizable BAR),
    // copied images only 1 and 2. They share no type, so textures come from the staging ring.
    const VkMemoryPropertyFlags nvidiaFlags[] = {0, DEVICE, DEVICE, HOST, HOST | VK_MEMORY_PROPERTY_HOST_CACHED_BIT, DEVICE | HOST};
    const uint32_t nvidiaHeaps[] = {1, 0, 0, 1, 1, 0};
    const auto nvidia = makeMemory(nvidiaFlags, nvidiaHeaps, 6);
    CHECK(rhi::getHostCopyMemoryTypes(nvidia, 0x38, 0x06) == 0);

    // lavapipe and unified memory: one device-local, host-visible type for everything.
    const VkMemoryPropertyFlags unifiedFlags[] = {DEVICE | HOST | VK_MEMORY_PROPERTY_HOST_CACHED_BIT};
    const uint32_t unifiedHeaps[] = {0};
    CHECK(rhi::getHostCopyMemoryTypes(makeMemory(unifiedFlags, unifiedHeaps, 1), 0x1, 0x1) == 0x1);

    // A driver with the same types for both: the device-local ones, and never system RAM.
    const VkMemoryPropertyFlags discreteFlags[] = {DEVICE, HOST, DEVICE | HOST};
    const uint32_t discreteHeaps[] = {0, 1, 2};
    CHECK(rhi::getHostCopyMemoryTypes(makeMemory(discreteFlags, discreteHeaps, 3), 0x7, 0x7) == 0x5);
    CHECK(rhi::getHostCopyMemoryTypes(makeMemory(discreteFlags, discreteHeaps, 3), 0x2, 0x7) == 0);
}
