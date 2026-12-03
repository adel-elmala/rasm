#include "rasm/material.h"
#include "rasm/renderer.h"

#include "spdlog/spdlog.h"

namespace rasm
{
    MaterialHandle Renderer::createMaterial(MaterialType type, std::vector<TextureHandle> textures, bool doubleSided)
    {
        // Refused, not drawn wrong: DXIL's glyph vertex shader reads a stale first instance in an indirect draw (D71).
        if (type == MaterialType::GLYPHS && config.preferredBackend == Backend::DX12)
        {
            spdlog::error("createMaterial: glyphs (MaterialType::GLYPHS) do not run on D3D12 yet (D71, development plan, phase 6, PR 8); use Vulkan for them.");
            return {};
        }
        const HandleSlot slot = registry.materialHandles.allocate();
        if (slot.index == 0)
        {
            spdlog::error("The material table is full: {} materials are alive. RendererConfig::maxMaterials ({}) sets its size.", registry.materialHandles.liveCount(), config.maxMaterials);
            return {};
        }
        const MaterialHandle handle{slot.index, slot.generation};

        auto material = Material{.handle = handle, .type = type, .textures = {}, .doubleSided = doubleSided};

        // Uber-material defaults for hand-made materials (loadMaterial fills these from the glTF
        // file instead): white base color so the albedo texture is not multiplied by zero,
        // non-metallic and fully rough surface.
        // clang-format off
        material.params[static_cast<uint32_t>(PbrParam::ALBEDO)]                = 1.0f;
        material.params[static_cast<uint32_t>(PbrParam::ALBEDO) + 1]            = 1.0f;
        material.params[static_cast<uint32_t>(PbrParam::ALBEDO) + 2]            = 1.0f;
        material.params[static_cast<uint32_t>(PbrParam::ALBEDO) + 3]            = 1.0f;
        material.params[static_cast<uint32_t>(PbrParam::METALLIC)]              = 0.0f;
        material.params[static_cast<uint32_t>(PbrParam::ROUGHNESS)]             = 1.0f;
        material.params[static_cast<uint32_t>(PbrParam::NORMAL_SCALE)]          = 1.0f;
        material.params[static_cast<uint32_t>(PbrParam::OCCLUSION_STRENGTH)]    = 1.0f;
        material.params[static_cast<uint32_t>(PbrParam::EMISSIVE_STRENGTH)]     = 1.0f;
        // clang-format on
        if (!textures.empty())
        {
            for (uint32_t i = 0; i < MAX_TEXTURE_SLOTS && i < textures.size(); ++i)
            {
                auto textureHandle = textures[i];
                if (!textureHandle.isValid())
                    continue;
                material.textures[i] = textureHandle;
                if (getBindlessTextureIndex(textureHandle) == UINT32_MAX)
                    addBindlessTexture(bindlessDescriptorSet, textureHandle);
            }
        }

        switch (type)
        {
        case MaterialType::PBR:
            material.name = "pbr";
            break;
        case MaterialType::UNLIT:
            material.name = "unlit";
            break;
        case MaterialType::TERRAIN:
            material.name = "terrain";
            break;
        case MaterialType::VECTOR:
            // Vector features blend their anti-aliased edges, in the Transparent pass, and have no back.
            material.name = "vector";
            material.alphaMode = AlphaMode::BLEND;
            material.doubleSided = true;
            break;
        case MaterialType::POINTS:
            material.name = "points";
            break;
        case MaterialType::GLYPHS:
            material.name = "glyphs";
            break;

        default:
            spdlog::error("Unknown material template type.");
            break;
        }

        registry.materials.resize(registry.materialHandles.size());
        registry.materials[handle.index] = material;
        writeMaterialRow(handle);

        return handle;
    }

    // Entities made with it, and the sub-meshes of the mesh whose import made it, let go of it; their rows are rewritten
    // with the entity's material or the default one, so the row can take the next material at once (each frame slot has
    // its own copy of the table). Its textures stay: they are the application's, or its mesh's.
    void Renderer::destroyMaterial(MaterialHandle material)
    {
        if (!isLive(material))
        {
            spdlog::error("destroyMaterial: material handle {{{}, {}}} is invalid or was destroyed.", material.index, material.generation);
            return;
        }
        if (material == defaultMaterial)
        {
            spdlog::error("destroyMaterial: the default material can't be destroyed.");
            return;
        }
        detachMaterial(material);
        registry.materials[material.index] = {};
        if (material.index < registry.materialUsers.size())
            registry.materialUsers[material.index] = 0;
        if (material.index < registry.materialOwners.size())
            registry.materialOwners[material.index] = {};
        registry.materialHandles.release(material.index, material.generation);
    }

    // Nothing is searched when nothing uses the material, the usual case when a mesh and its entities go first.
    void Renderer::detachMaterial(MaterialHandle material)
    {
        const uint32_t users = material.index < registry.materialUsers.size() ? registry.materialUsers[material.index] : 0;
        const MeshHandle owner = material.index < registry.materialOwners.size() ? registry.materialOwners[material.index] : MeshHandle{};
        bool ownerUsed = false;
        if (isLive(owner))
        {
            for (SubMesh &subMesh : registry.meshes[owner.index].subMeshes)
            {
                if (subMesh.material == material)
                    subMesh.material = {};
            }
            ownerUsed = registry.meshes[owner.index].users > 0;
        }
        if (users == 0 && !ownerUsed)
            return;
        for (size_t i = 1; i < registry.entities.size(); ++i)
        {
            Entity &entity = registry.entities[i];
            if (!isLive(entity.handle))
                continue;
            const bool user = entity.material == material;
            if (user)
                entity.material = {};
            if (user || (ownerUsed && entity.mesh == owner))
                writeInstanceRows(entity.handle, false);
        }
        refreshEntitiesAfterMaterialChange();
    }

    void Renderer::updateMaterial(MaterialHandle material, const Material &values)
    {
        if (!isLive(material))
        {
            spdlog::error("Invalid material handle for updating material.");
            return;
        }
        if (values.type == MaterialType::GLYPHS && registry.materials[material.index].type != MaterialType::GLYPHS && config.preferredBackend == Backend::DX12)
        {
            spdlog::error("updateMaterial: glyphs (MaterialType::GLYPHS) do not run on D3D12 yet (D71, development plan, phase 6, PR 8); the material is left as it was.");
            return;
        }

        bool texturesLoading = false;
        for (auto texture : values.textures)
        {
            if (texture.isValid() && getBindlessTextureIndex(texture) == UINT32_MAX)
                addBindlessTexture(bindlessDescriptorSet, texture);
            texturesLoading = texturesLoading || (texture.isValid() && !isLoaded(texture));
        }
        TextureHandle heights = values.terrain.heights;
        if (heights.isValid())
        {
            const Format format = ctx.isAlive(heights) ? ctx.getTextureDesc(heights).format : Format::UNKNOWN;
            if (format != Format::R16_UNORM && format != Format::R32_SFLOAT)
            {
                spdlog::error("updateMaterial: terrain heights {{{}, {}}} are not a live R16_UNORM or R32_SFLOAT texture; the material has none.", heights.index, heights.generation);
                heights = {};
            }
        }
        if (heights.isValid() && getBindlessTextureIndex(heights) == UINT32_MAX)
            addBindlessTexture(bindlessDescriptorSet, heights, SamplerType::NEAREST_CLAMP);
        texturesLoading = texturesLoading || (heights.isValid() && !isLoaded(heights));

        Material &materialRef = registry.materials[material.index];
        Material updated = values;
        if (updated.type == MaterialType::VECTOR)
        {
            updated.alphaMode = AlphaMode::BLEND;
            updated.doubleSided = true;
        }
        // The type decides whether a point cloud or glyph chunk is drawn by the point run, the blend method which BLEND run.
        const bool runChanged = materialRef.doubleSided != updated.doubleSided || materialRef.alphaMode != updated.alphaMode || materialRef.type != updated.type ||
                                materialRef.blendMethod != updated.blendMethod;
        materialRef = updated;
        materialRef.handle = material;
        materialRef.terrain.heights = heights;
        writeMaterialRow(material);

        // doubleSided and alphaMode pick the draw run of the material's instances, and an entity with a texture that
        // still loads is not drawn. All are rare, so every entity is checked instead of tracking who uses the material.
        if (runChanged || texturesLoading)
            refreshEntitiesAfterMaterialChange();
    }

    const Material &Renderer::getMaterial(const MaterialHandle &handle)
    {
        if (isLive(handle))
            return registry.materials[handle.index];

        if (handle.isValid())
            spdlog::error("Invalid material handle {}; using the default material.", handle.index);
        if (defaultMaterial.isValid())
            return registry.materials[defaultMaterial.index];

        // Only reachable when engine construction failed before creating the default material.
        static const Material noMaterial{};
        spdlog::error("No default material; the engine did not initialize.");
        return noMaterial;
    }

}
