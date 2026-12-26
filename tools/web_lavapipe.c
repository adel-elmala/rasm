// Lets Chrome's WebGPU run on lavapipe, for tools/web_test.py --lavapipe on a machine without a GPU. Chrome takes a
// software Vulkan driver only when it is its own SwiftShader, which has too few sampled textures for RASM. This library
// goes in the place of Chrome's libvk_swiftshader.so: it passes every call on to the system's Vulkan loader (lavapipe,
// by VK_DRIVER_FILES) and gives the device SwiftShader's ids.
//
//     cc -shared -fPIC -o libvk_swiftshader.so tools/web_lavapipe.c
#include <vulkan/vulkan.h>

#include <dlfcn.h>
#include <string.h>

static PFN_vkGetPhysicalDeviceProperties  getProperties;
static PFN_vkGetPhysicalDeviceProperties2 getProperties2;

static void rename_device(VkPhysicalDeviceProperties *properties)
{
    properties->vendorID = 0x1AE0;
    properties->deviceID = 0xC0DE;
}

static VKAPI_ATTR void VKAPI_CALL properties(VkPhysicalDevice device, VkPhysicalDeviceProperties *out)
{
    getProperties(device, out);
    rename_device(out);
}

static VKAPI_ATTR void VKAPI_CALL properties2(VkPhysicalDevice device, VkPhysicalDeviceProperties2 *out)
{
    getProperties2(device, out);
    rename_device(&out->properties);
}

__attribute__((visibility("default"))) VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance instance, const char *name)
{
    static PFN_vkGetInstanceProcAddr loader;
    if (!loader)
        loader = (PFN_vkGetInstanceProcAddr)dlsym(dlopen("libvulkan.so.1", RTLD_NOW), "vkGetInstanceProcAddr");
    PFN_vkVoidFunction function = loader(instance, name);
    if (function && strcmp(name, "vkGetPhysicalDeviceProperties") == 0)
    {
        getProperties = (PFN_vkGetPhysicalDeviceProperties)function;
        return (PFN_vkVoidFunction)properties;
    }
    if (function && strncmp(name, "vkGetPhysicalDeviceProperties2", 30) == 0)
    {
        getProperties2 = (PFN_vkGetPhysicalDeviceProperties2)function;
        return (PFN_vkVoidFunction)properties2;
    }
    if (strcmp(name, "vkGetInstanceProcAddr") == 0)
        return (PFN_vkVoidFunction)vkGetInstanceProcAddr;
    return function;
}
