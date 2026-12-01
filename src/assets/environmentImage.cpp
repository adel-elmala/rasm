#include "assets/environmentImage.h"

#include "platform/paths.h"

#include "glm/gtc/packing.hpp"
#include "ktx.h"
#include "tracy/Tracy.hpp"

#include "stb_image.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>

namespace rasm
{
    namespace
    {
        // The largest finite half float. Brighter texels (the sun's core) would become infinity.
        constexpr float MAX_HALF = 65504.0f;
        constexpr uint32_t VK_FORMAT_R16G16B16A16_SFLOAT = 97;
    }

    // RGBA16F halves the memory of the floats stb_image gives, and is what the bake reads. rasm-cook cooks the same
    // texels, so an environment looks the same from its .hdr and from its package.
    bool decodeHdrEnvironment(const std::string &path, EnvironmentRaw &raw)
    {
        ZoneScoped;

        int width, height, channels;
        float *data = stbi_loadf(path.c_str(), &width, &height, &channels, 4);
        if (!data)
            return false;
        raw = {.width = static_cast<uint32_t>(width), .height = static_cast<uint32_t>(height)};
        const size_t count = static_cast<size_t>(width) * height * 4;
        raw.pixels.resize(count);
        for (size_t i = 0; i < count; ++i)
            raw.pixels[i] = glm::packHalf1x16(std::clamp(data[i], 0.0f, MAX_HALF));
        stbi_image_free(data);
        return true;
    }

    // The KTX2 header's size, after its 12-byte identifier and the format, type size, width, height, depth, layer, face
    // and level counts: only the header is read, so a missing or wrong file fails at once.
    bool readKtxEnvironmentSize(const std::string &path, uint32_t &width, uint32_t &height, std::string &error)
    {
        constexpr unsigned char KTX2_IDENTIFIER[12] = {0xAB, 'K', 'T', 'X', ' ', '2', '0', 0xBB, 0x0D, 0x0A, 0x1A, 0x0A};
        unsigned char header[44] = {};
        std::ifstream file(pathFromUtf8(path), std::ios::binary);
        if (!file.read(reinterpret_cast<char *>(header), sizeof(header)))
        {
            error = "it cannot be read";
            return false;
        }
        uint32_t fields[8] = {};
        std::memcpy(fields, header + sizeof(KTX2_IDENTIFIER), sizeof(fields));
        const uint32_t format = fields[0];
        width = fields[2];
        height = fields[3];
        if (std::memcmp(header, KTX2_IDENTIFIER, sizeof(KTX2_IDENTIFIER)) != 0 || format != VK_FORMAT_R16G16B16A16_SFLOAT ||
            width == 0 || height == 0 || fields[4] != 0 || fields[5] != 0 || fields[6] != 1 || fields[7] != 1)
        {
            error = "it is no RGBA16F environment of one level";
            return false;
        }
        return true;
    }

    // rasm-cook's environment: one RGBA16F level, its texels as decodeHdrEnvironment makes them.
    bool decodeKtxEnvironment(const unsigned char *bytes, size_t size, EnvironmentRaw &raw, std::string &error)
    {
        ZoneScoped;

        ktxTexture2 *texture = nullptr;
        const KTX_error_code result = ktxTexture2_CreateFromMemory(bytes, size, KTX_TEXTURE_CREATE_LOAD_IMAGE_DATA_BIT | KTX_TEXTURE_CREATE_SKIP_KVDATA_BIT, &texture);
        if (result != KTX_SUCCESS)
        {
            error = ktxErrorString(result);
            return false;
        }
        const uint32_t format = texture->vkFormat;
        const uint64_t texels = static_cast<uint64_t>(texture->baseWidth) * texture->baseHeight;
        const ktx_size_t imageSize = ktxTexture_GetImageSize(ktxTexture(texture), 0);
        bool ok = texture->numDimensions == 2 && texture->numFaces == 1 && texture->numLayers == 1 && texture->numLevels == 1 && texture->baseWidth > 0 &&
                  texture->baseHeight > 0;
        ok = ok && format == VK_FORMAT_R16G16B16A16_SFLOAT && imageSize == texels * 8;
        if (ok)
        {
            raw = {.width = texture->baseWidth, .height = texture->baseHeight};
            raw.pixels.resize(texels * 4);
            std::memcpy(raw.pixels.data(), ktxTexture_GetData(ktxTexture(texture)), imageSize);
        }
        else
            error = "it is no RGBA16F environment of one level";
        ktxTexture_Destroy(ktxTexture(texture));
        return ok;
    }
}
