// The renderer's translation unit for the implementations of header-only third-party libraries: stb (images for
// readPng, writePng and the mip chains), with RASM_VULKAN VMA, and with RASM_METAL Apple's metal-cpp (its selectors and classes). Every other file includes these headers without the *_IMPLEMENTATION
// macro. thirdparty_loaders_impl.cpp holds the loaders' (tinygltf, tinyobjloader), in the rasm library.

// stb_image's buffers hold whole images, so they come from PageBuffer's pages, each with its size in front of it.
#include "core/pageBuffer.h"

#include <algorithm>
#include <cstddef>
#include <cstring>

namespace
{
    constexpr size_t IMAGE_HEADER_BYTES = alignof(std::max_align_t);
    static_assert(IMAGE_HEADER_BYTES >= sizeof(size_t));

    void *allocateImage(size_t size)
    {
        auto *block = static_cast<unsigned char *>(rasm::allocatePages(size + IMAGE_HEADER_BYTES));
        if (block == nullptr)
            return nullptr;
        std::memcpy(block, &size, sizeof(size));
        return block + IMAGE_HEADER_BYTES;
    }

    void freeImage(void *image)
    {
        if (image == nullptr)
            return;
        unsigned char *block = static_cast<unsigned char *>(image) - IMAGE_HEADER_BYTES;
        size_t size = 0;
        std::memcpy(&size, block, sizeof(size));
        rasm::freePages(block, size + IMAGE_HEADER_BYTES);
    }

    void *reallocateImage(void *image, size_t oldSize, size_t newSize)
    {
        void *moved = allocateImage(newSize);
        if (moved == nullptr)
            return nullptr;
        if (image != nullptr)
            std::memcpy(moved, image, std::min(oldSize, newSize));
        freeImage(image);
        return moved;
    }
}

#define STBI_MALLOC(size) allocateImage(size)
#define STBI_REALLOC_SIZED(image, oldSize, newSize) reallocateImage(image, oldSize, newSize)
#define STBI_FREE(image) freeImage(image)
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#define STB_IMAGE_RESIZE_IMPLEMENTATION
#include "stb_image_resize2.h"

#if defined(RASM_VULKAN)
// Before VMA: vk_mem_alloc.h declares vmaImportVulkanFunctionsFromVolk only after volk.h.
#include "volk.h"

// VMA_VULKAN_VERSION is deliberately left to VMA's default (derived from the Vulkan headers) so it
// matches every other translation unit that includes vk_mem_alloc.h.
#define VMA_IMPLEMENTATION
#include "vk_mem_alloc.h"
#endif

#if defined(RASM_METAL)
#define NS_PRIVATE_IMPLEMENTATION
#define MTL_PRIVATE_IMPLEMENTATION
#define CA_PRIVATE_IMPLEMENTATION
#include "Foundation/Foundation.hpp"
#include "Metal/Metal.hpp"
#include "QuartzCore/QuartzCore.hpp"
#endif
