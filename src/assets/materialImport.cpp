#include "assets/assetLoaderImpl.h"
#include "assets/cookedMesh.h"
#include "assets/ktxImage.h"
#include "assets/meshImport.h"

#include "spdlog/spdlog.h"

#include "tiny_gltf.h"

namespace rasm
{
    namespace
    {
        constexpr uint32_t PLACEHOLDER_TEXTURE_SIZE = 4; // one block of any block format

        float getNumber(const tinygltf::Value &object, const char *name, float fallback)
        {
            const tinygltf::Value &value = object.Get(name);
            return value.IsNumber() ? static_cast<float>(value.GetNumberAsDouble()) : fallback;
        }

        glm::vec2 getVec2(const tinygltf::Value &object, const char *name, glm::vec2 fallback)
        {
            const tinygltf::Value &value = object.Get(name);
            if (!value.IsArray() || value.ArrayLen() < 2 || !value.Get(0).IsNumber() || !value.Get(1).IsNumber())
                return fallback;
            return glm::vec2(static_cast<float>(value.Get(0).GetNumberAsDouble()), static_cast<float>(value.Get(1).GetNumberAsDouble()));
        }

        // KHR_texture_transform on a texture reference. Its texCoord, when present, replaces the reference's.
        TextureTransform getTextureTransform(const tinygltf::ExtensionMap &extensions, int &texCoord)
        {
            auto it = extensions.find("KHR_texture_transform");
            if (it == extensions.end() || !it->second.IsObject())
                return {};
            const tinygltf::Value &transform = it->second;
            const tinygltf::Value &transformTexCoord = transform.Get("texCoord");
            if (transformTexCoord.IsInt())
                texCoord = transformTexCoord.GetNumberAsInt();
            return {.offset = getVec2(transform, "offset", glm::vec2(0.0f)), .rotation = getNumber(transform, "rotation", 0.0f), .scale = getVec2(transform, "scale", glm::vec2(1.0f))};
        }

        // The row or column of getGltfSamplerType's tables.
        size_t toWrapIndex(int wrap)
        {
            if (wrap == TINYGLTF_TEXTURE_WRAP_MIRRORED_REPEAT)
                return 1;
            return wrap == TINYGLTF_TEXTURE_WRAP_CLAMP_TO_EDGE ? 2 : 0;
        }

        AlphaMode toAlphaMode(const std::string &alphaMode)
        {
            if (alphaMode == "MASK")
                return AlphaMode::MASK;
            if (alphaMode == "BLEND")
                return AlphaMode::BLEND;
            return AlphaMode::NONE;
        }
    }

    // Maps a glTF sampler onto the shared set: its two wrap modes, and one filter for near and far. magFilter picks it, or
    // minFilter when a file gives only that. Nearest up close and linear far away has no sampler, so it is nearest.
    SamplerType getGltfSamplerType(const tinygltf::Model &model, int samplerIndex)
    {
        if (samplerIndex < 0 || samplerIndex >= static_cast<int>(model.samplers.size()))
            return SamplerType::LINEAR_REPEAT;

        // By u's mode, then v's: repeat, mirrored repeat, clamp.
        static const SamplerType LINEAR[3][3] = {{SamplerType::LINEAR_REPEAT, SamplerType::LINEAR_REPEAT_MIRROR, SamplerType::LINEAR_REPEAT_CLAMP},
                                                 {SamplerType::LINEAR_MIRROR_REPEAT, SamplerType::LINEAR_MIRRORED_REPEAT, SamplerType::LINEAR_MIRROR_CLAMP},
                                                 {SamplerType::LINEAR_CLAMP_REPEAT, SamplerType::LINEAR_CLAMP_MIRROR, SamplerType::LINEAR_CLAMP}};
        static const SamplerType NEAREST[3][3] = {{SamplerType::NEAREST_REPEAT, SamplerType::NEAREST_REPEAT_MIRROR, SamplerType::NEAREST_REPEAT_CLAMP},
                                                  {SamplerType::NEAREST_MIRROR_REPEAT, SamplerType::NEAREST_MIRRORED_REPEAT, SamplerType::NEAREST_MIRROR_CLAMP},
                                                  {SamplerType::NEAREST_CLAMP_REPEAT, SamplerType::NEAREST_CLAMP_MIRROR, SamplerType::NEAREST_CLAMP}};
        const tinygltf::Sampler &sampler = model.samplers[samplerIndex];
        const int filter = sampler.magFilter != -1 ? sampler.magFilter : sampler.minFilter;
        const bool nearest = filter == TINYGLTF_TEXTURE_FILTER_NEAREST || filter == TINYGLTF_TEXTURE_FILTER_NEAREST_MIPMAP_NEAREST || filter == TINYGLTF_TEXTURE_FILTER_NEAREST_MIPMAP_LINEAR;
        return (nearest ? NEAREST : LINEAR)[toWrapIndex(sampler.wrapS)][toWrapIndex(sampler.wrapT)];
    }

    ImportMaterial readGltfMaterial(const tinygltf::Model &model, int materialIndex)
    {
        ImportMaterial import;
        Material &mat = import.material;
        mat.type = MaterialType::PBR;
        const tinygltf::Material *material = &model.materials[materialIndex];

        if (material->extensions.count("KHR_materials_unlit") != 0)
            mat.type = MaterialType::UNLIT;
        mat.doubleSided = material->doubleSided;
        mat.alphaMode = toAlphaMode(material->alphaMode);
        mat.alphaCutoff = static_cast<float>(material->alphaCutoff);

        // glTF lets each texture pick its own TEXCOORD_n set. The vertex data carries
        // MAX_VERTEX_UV_SETS sets; anything beyond that is out of our support for now.
        auto resolveTexCoord = [&](int texCoord, const char *slotName) -> uint32_t
        {
            if (texCoord < 0 || texCoord >= static_cast<int>(MAX_VERTEX_UV_SETS))
            {
                spdlog::warn("Material '{}' references {} texCoord set {} but only {} sets are supported; falling back to TEXCOORD_0.",
                             material->name, slotName, texCoord, MAX_VERTEX_UV_SETS);
                return 0;
            }
            return static_cast<uint32_t>(texCoord);
        };

        // KHR_texture_transform may name another texCoord set, so the transform is read first.
        auto readTexture = [&](PbrSlot slot, int texture, int texCoord, const tinygltf::ExtensionMap &extensions, const char *slotName)
        {
            const auto index = static_cast<uint32_t>(slot);
            mat.textureTransforms[index] = getTextureTransform(extensions, texCoord);
            mat.texCoords[index] = resolveTexCoord(texCoord, slotName);
            import.textures[index] = texture >= 0 && texture < static_cast<int>(model.textures.size()) ? texture : -1;
        };
        const tinygltf::PbrMetallicRoughness &pbr = material->pbrMetallicRoughness;
        readTexture(PbrSlot::ALBEDO, pbr.baseColorTexture.index, pbr.baseColorTexture.texCoord, pbr.baseColorTexture.extensions, "baseColor");
        readTexture(PbrSlot::METALLIC, pbr.metallicRoughnessTexture.index, pbr.metallicRoughnessTexture.texCoord, pbr.metallicRoughnessTexture.extensions, "metallicRoughness");
        mat.textureTransforms[static_cast<uint32_t>(PbrSlot::ROUGHNESS)] = mat.textureTransforms[static_cast<uint32_t>(PbrSlot::METALLIC)];
        mat.texCoords[static_cast<uint32_t>(PbrSlot::ROUGHNESS)] = mat.texCoords[static_cast<uint32_t>(PbrSlot::METALLIC)];
        import.textures[static_cast<uint32_t>(PbrSlot::ROUGHNESS)] = import.textures[static_cast<uint32_t>(PbrSlot::METALLIC)];
        readTexture(PbrSlot::NORMAL, material->normalTexture.index, material->normalTexture.texCoord, material->normalTexture.extensions, "normal");
        readTexture(PbrSlot::OCCLUSION, material->occlusionTexture.index, material->occlusionTexture.texCoord, material->occlusionTexture.extensions, "occlusion");
        readTexture(PbrSlot::EMISSIVE, material->emissiveTexture.index, material->emissiveTexture.texCoord, material->emissiveTexture.extensions, "emissive");
        // Unlit shading reads only the base color; the PBR textures are a fallback for viewers without the extension.
        if (mat.type == MaterialType::UNLIT)
        {
            for (uint32_t slot = 0; slot < MAX_TEXTURE_SLOTS; ++slot)
            {
                if (slot != static_cast<uint32_t>(PbrSlot::ALBEDO))
                    import.textures[slot] = -1;
            }
        }

        // glTF defaults: metallicFactor = 1.0, roughnessFactor = 1.0. tinygltf keeps those
        // defaults even when no metallicRoughness texture exists, so always copy them over.
        mat.params[static_cast<uint32_t>(PbrParam::METALLIC)] = static_cast<float>(pbr.metallicFactor);
        mat.params[static_cast<uint32_t>(PbrParam::ROUGHNESS)] = static_cast<float>(pbr.roughnessFactor);
        // Same for the base color factor: a material may tint with it without any texture.
        for (uint32_t i = 0; i < 4; ++i)
            mat.params[static_cast<uint32_t>(PbrParam::ALBEDO) + i] = static_cast<float>(pbr.baseColorFactor[i]);
        mat.params[static_cast<uint32_t>(PbrParam::NORMAL_SCALE)] = static_cast<float>(material->normalTexture.scale);
        mat.params[static_cast<uint32_t>(PbrParam::OCCLUSION_STRENGTH)] = static_cast<float>(material->occlusionTexture.strength);
        for (uint32_t i = 0; i < 3; ++i)
            mat.params[static_cast<uint32_t>(PbrParam::EMISSIVE_FACTOR) + i] = static_cast<float>(material->emissiveFactor[i]);
        float emissiveStrength = 1.0f;
        if (auto it = material->extensions.find("KHR_materials_emissive_strength"); it != material->extensions.end())
            emissiveStrength = getNumber(it->second, "emissiveStrength", 1.0f);
        mat.params[static_cast<uint32_t>(PbrParam::EMISSIVE_STRENGTH)] = emissiveStrength;
        return import;
    }

    KtxSlot getKtxSlot(PbrSlot slot)
    {
        switch (slot)
        {
        case PbrSlot::METALLIC:
        case PbrSlot::ROUGHNESS:
            return KtxSlot::DATA;
        case PbrSlot::NORMAL:
            return KtxSlot::NORMAL;
        case PbrSlot::OCCLUSION:
            return KtxSlot::OCCLUSION;
        default:
            return KtxSlot::COLOR;
        }
    }

    MaterialHandle AssetLoader::Impl::allocateImportMaterial()
    {
        const HandleSlot slot = renderer->registry.materialHandles.allocate();
        if (slot.index == 0)
        {
            spdlog::error("The material table is full: {} materials are alive. RendererConfig::maxMaterials ({}) sets its size.", renderer->registry.materialHandles.liveCount(), renderer->config.maxMaterials);
            return {};
        }
        return {slot.index, slot.generation};
    }

    void AssetLoader::Impl::storeImportMaterial(MaterialHandle handle, const Material &material, int materialIndex, GltfImportCache &cache)
    {
        renderer->registry.materials.resize(renderer->registry.materialHandles.size());
        renderer->registry.materials[handle.index] = material;
        renderer->registry.materials[handle.index].handle = handle;
        renderer->writeMaterialRow(handle);
        cache.materials[materialIndex] = handle;
    }

    // Color textures are sRGB; material data is linear (glTF 2.0). The worker made every level, so the handle and its slot
    // are made here and filled by finishLoads under its budget (P2). The texture is one block until its fill starts
    // (finishTextureLoad): a model's textures never all exist beside all of its decoded levels, which would be the load's
    // peak of memory (P68). Each key is uploaded once per model.
    TextureHandle AssetLoader::Impl::createImportTexture(const std::string &name, std::shared_ptr<const TextureRaw> levels, SamplerType sampler, uint64_t cacheKey, GltfImportCache &cache)
    {
        if (auto it = cache.imageTextures.find(cacheKey); it != cache.imageTextures.end())
            return it->second;
        auto texture = renderer->createTexture({.name = name,
                                                .width = PLACEHOLDER_TEXTURE_SIZE,
                                                .height = PLACEHOLDER_TEXTURE_SIZE,
                                                .format = levels->format,
                                                .usage = TextureUsage::SAMPLED,
                                                .mipLevels = 1});
        if (!texture.isValid())
            return {};
        // Its levels take their share of the load's budget bytes with them, until the texture is filled; levels
        // two textures share are counted once.
        const uint64_t bytes = cache.countedLevels.insert(levels.get()).second ? levels->levels.size() : 0;
        cache.movedBytes += bytes;
        pendingTextures.emplace(texture, PendingTextureLoad{.handle = texture, .path = name, .levels = std::move(levels), .bytes = bytes});
        renderer->loadingTextures.insert(texture);
        renderer->ctx.addBindlessTexture(texture, sampler);
        cache.imageTextures[cacheKey] = texture;
        return texture;
    }

    MaterialHandle AssetLoader::Impl::loadMaterial(const tinygltf::Model &model, int materialIndex, GltfImportCache &cache)
    {
        if (materialIndex < 0 || materialIndex >= static_cast<int>(model.materials.size()))
            return {};

        // Primitives share materials and materials share images; create each of them once per model.
        if (auto it = cache.materials.find(materialIndex); it != cache.materials.end())
            return it->second;

        const MaterialHandle handle = allocateImportMaterial();
        if (!handle.isValid())
            return {};
        ImportMaterial import = readGltfMaterial(model, materialIndex);

        auto uploadTexture = [&](int textureIndex, KtxSlot slot) -> TextureHandle
        {
            if (textureIndex < 0)
                return {};
            const SamplerType sampler = getGltfSamplerType(model, model.textures[textureIndex].sampler);
            // KHR_texture_basisu first, transcoded on the worker for this kind of slot. Without it, or when its
            // image failed, the texture's own source (a PNG or JPEG fallback) is used.
            const int basisuSource = getBasisuSource(model, textureIndex);
            std::shared_ptr<const TextureRaw> levels;
            bool ktx = false;
            int source = model.textures[textureIndex].source;
            if (basisuSource >= 0 && cache.raw)
            {
                const auto format = cache.raw->ktxFormats.find(getKtxSlotKey(basisuSource, slot));
                const auto image = format != cache.raw->ktxFormats.end() ? cache.raw->ktxImages.find(getKtxImageKey(basisuSource, format->second)) : cache.raw->ktxImages.end();
                if (image != cache.raw->ktxImages.end())
                {
                    levels = image->second;
                    source = basisuSource;
                    ktx = true;
                }
            }
            if (source < 0 || source >= static_cast<int>(model.images.size()))
                return {};
            // The worker logged why an image has no levels.
            if (!levels && cache.raw)
            {
                const auto image = cache.raw->imageLevels.find(getImageLevelsKey(source, slot));
                levels = image != cache.raw->imageLevels.end() ? image->second : nullptr;
            }
            if (!levels)
                return {};

            // A texture handle has one bindless slot, so the rare image used with two samplers is uploaded twice; a
            // normal map's renormalized levels are their own texture too.
            const uint64_t cacheKey = (static_cast<uint64_t>(source) << 16) | (static_cast<uint64_t>(sampler) << 8) |
                                      (static_cast<uint64_t>(!ktx && slot == KtxSlot::NORMAL) << 7) | static_cast<uint64_t>(levels->format);
            const auto &image = model.images[source];
            return createImportTexture(image.uri.empty() ? "glTF image " + std::to_string(source) : image.uri, std::move(levels), sampler, cacheKey, cache);
        };

        for (uint32_t slot = 0; slot < MAX_TEXTURE_SLOTS; ++slot)
            import.material.textures[slot] = uploadTexture(import.textures[slot], getKtxSlot(static_cast<PbrSlot>(slot)));
        storeImportMaterial(handle, import.material, materialIndex, cache);
        return handle;
    }

    // A cooked model's material: its textures were decoded on the workers (CookedTexture::levels), one per blob and format.
    MaterialHandle AssetLoader::Impl::loadCookedMaterial(const CookedModel &model, int materialIndex, GltfImportCache &cache)
    {
        if (materialIndex < 0 || materialIndex >= static_cast<int>(model.materials.size()))
            return {};
        if (auto it = cache.materials.find(materialIndex); it != cache.materials.end())
            return it->second;

        const MaterialHandle handle = allocateImportMaterial();
        if (!handle.isValid())
            return {};
        const ImportMaterial &import = model.materials[materialIndex];
        Material material = import.material;
        for (uint32_t slot = 0; slot < MAX_TEXTURE_SLOTS; ++slot)
        {
            material.textures[slot] = {};
            if (import.textures[slot] < 0)
                continue;
            const CookedTexture &texture = model.textures[import.textures[slot]];
            if (!texture.levels || texture.levels->levelSizes.empty())
                continue;
            const uint64_t cacheKey = (static_cast<uint64_t>(texture.blob) << 16) | (static_cast<uint64_t>(texture.sampler) << 8) | static_cast<uint64_t>(texture.format);
            material.textures[slot] = createImportTexture(texture.name, texture.levels, texture.sampler, cacheKey, cache);
        }
        storeImportMaterial(handle, material, materialIndex, cache);
        return handle;
    }
}
