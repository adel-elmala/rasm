#include "assets/cookedMesh.h"
#include "assets/meshlets.h"

#include "tracy/Tracy.hpp"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace rasm
{
    namespace
    {
        constexpr size_t SECTION_ALIGNMENT = 16;
        constexpr uint32_t MAX_STRING_BYTES = 1u << 16;

        struct ByteWriter
        {
            std::vector<unsigned char> bytes;
        };

        // Reads stop at the first error: ok stays false, and every later read gives zeros.
        struct ByteReader
        {
            const unsigned char *data = nullptr;
            size_t size = 0;
            size_t at = 0;
            bool ok = true;
        };

        static_assert(sizeof(CookedHeader) == 64);
        static_assert(sizeof(CookedSectionEntry) == 24);
        // Arrays are written as they are in memory, so a struct with padding would write bytes that change from run to run.
        static_assert(sizeof(Vertex) == 64);
        static_assert(sizeof(Meshlet) == 48);
        static_assert(sizeof(SkinVertex) == 16);
        static_assert(sizeof(MorphDelta) == 24);
        static_assert(sizeof(AnimationNode) == 108);
        static_assert(sizeof(AnimationChannel) == 12);
        static_assert(sizeof(AnimationJoint) == 68);
    }

    namespace
    {
        void pad(ByteWriter &writer)
        {
            writer.bytes.resize((writer.bytes.size() + SECTION_ALIGNMENT - 1) / SECTION_ALIGNMENT * SECTION_ALIGNMENT, 0);
        }

        void putBytes(ByteWriter &writer, const void *data, size_t size)
        {
            const auto *bytes = static_cast<const unsigned char *>(data);
            writer.bytes.insert(writer.bytes.end(), bytes, bytes + size);
        }

        void putU32(ByteWriter &writer, uint32_t value)
        {
            putBytes(writer, &value, sizeof(value));
        }

        void putI32(ByteWriter &writer, int32_t value)
        {
            putBytes(writer, &value, sizeof(value));
        }

        void putF32(ByteWriter &writer, float value)
        {
            putBytes(writer, &value, sizeof(value));
        }

        void putU64(ByteWriter &writer, uint64_t value)
        {
            putBytes(writer, &value, sizeof(value));
        }

        void putString(ByteWriter &writer, const std::string &text)
        {
            const auto size = static_cast<uint32_t>(std::min<size_t>(text.size(), MAX_STRING_BYTES));
            putU32(writer, size);
            putBytes(writer, text.data(), size);
        }

        // The count, then the elements from the next 16 B boundary.
        void putArray(ByteWriter &writer, const void *data, size_t count, size_t elementSize)
        {
            putU64(writer, count);
            pad(writer);
            if (count > 0)
                putBytes(writer, data, count * elementSize);
        }

        void getBytes(ByteReader &reader, void *out, size_t size)
        {
            if (size == 0)
                return;
            if (!reader.ok || size > reader.size - reader.at)
            {
                reader.ok = false;
                std::memset(out, 0, size);
                return;
            }
            std::memcpy(out, reader.data + reader.at, size);
            reader.at += size;
        }

        uint32_t getU32(ByteReader &reader)
        {
            uint32_t value = 0;
            getBytes(reader, &value, sizeof(value));
            return value;
        }

        int32_t getI32(ByteReader &reader)
        {
            int32_t value = 0;
            getBytes(reader, &value, sizeof(value));
            return value;
        }

        float getF32(ByteReader &reader)
        {
            float value = 0.0f;
            getBytes(reader, &value, sizeof(value));
            return value;
        }

        uint64_t getU64(ByteReader &reader)
        {
            uint64_t value = 0;
            getBytes(reader, &value, sizeof(value));
            return value;
        }

        std::string getString(ByteReader &reader)
        {
            const uint32_t size = getU32(reader);
            if (!reader.ok || size > MAX_STRING_BYTES || size > reader.size - reader.at)
            {
                reader.ok = false;
                return {};
            }
            std::string text(reinterpret_cast<const char *>(reader.data + reader.at), size);
            reader.at += size;
            return text;
        }

        // An array's count, checked against the bytes left, and the reader moved to its elements: the caller sizes its
        // vector with it and reads them with getBytes.
        size_t getCount(ByteReader &reader, size_t elementSize)
        {
            const uint64_t count = getU64(reader);
            const size_t aligned = (reader.at + SECTION_ALIGNMENT - 1) / SECTION_ALIGNMENT * SECTION_ALIGNMENT;
            if (!reader.ok || aligned > reader.size || count > (reader.size - aligned) / elementSize)
            {
                reader.ok = false;
                return 0;
            }
            reader.at = aligned;
            return static_cast<size_t>(count);
        }

        void putSubMeshes(ByteWriter &writer, const GLTFRaw &raw)
        {
            putU32(writer, static_cast<uint32_t>(raw.subGltfRaws.size()));
            for (const SubGLTFRaw &sub : raw.subGltfRaws)
            {
                const ObjRaw &obj = sub.objRaw;
                putBytes(writer, &sub.transform, sizeof(glm::mat4));
                putI32(writer, sub.materialIndex);
                putI32(writer, sub.node);
                putI32(writer, sub.animatedNode);
                putI32(writer, sub.skin);
                putU32(writer, sub.firstJoint);
                putU32(writer, sub.jointCount);
                putI32(writer, sub.firstWeight);
                putI32(writer, sub.sharedWith);
                putU32(writer, obj.morphTargetCount);
                putU32(writer, obj.closed ? 1u : 0u);
                putArray(writer, obj.vertices.data(), obj.vertices.size(), sizeof(Vertex));
                putArray(writer, obj.indices.data(), obj.indices.size(), sizeof(uint32_t));
                putU32(writer, static_cast<uint32_t>(obj.lods.size()));
                for (const MeshLod &lod : obj.lods)
                {
                    putF32(writer, lod.error);
                    putArray(writer, lod.indices.data(), lod.indices.size(), sizeof(uint32_t));
                }
                putArray(writer, obj.meshlets.data(), obj.meshlets.size(), sizeof(Meshlet));
                putArray(writer, obj.lodMeshletCounts.data(), obj.lodMeshletCounts.size(), sizeof(uint32_t));
                putArray(writer, obj.meshletData.data(), obj.meshletData.size(), sizeof(uint32_t));
                putArray(writer, obj.colors.data(), obj.colors.size(), sizeof(uint32_t));
                putArray(writer, obj.skin.data(), obj.skin.size(), sizeof(SkinVertex));
                putArray(writer, obj.morphs.data(), obj.morphs.size(), sizeof(MorphDelta));
                putArray(writer, sub.jointSpheres.data(), sub.jointSpheres.size(), sizeof(glm::vec4));
            }
        }

        void getSubMeshes(ByteReader &reader, GLTFRaw &raw)
        {
            const uint32_t count = getU32(reader);
            // Each record is more than 64 B, so a count past that is a bad file rather than a huge allocation.
            if (count > (reader.size - reader.at) / 64)
            {
                reader.ok = false;
                return;
            }
            raw.subGltfRaws.resize(count);
            for (SubGLTFRaw &sub : raw.subGltfRaws)
            {
                ObjRaw &obj = sub.objRaw;
                getBytes(reader, &sub.transform, sizeof(glm::mat4));
                sub.materialIndex = getI32(reader);
                sub.node = getI32(reader);
                sub.animatedNode = getI32(reader);
                sub.skin = getI32(reader);
                sub.firstJoint = getU32(reader);
                sub.jointCount = getU32(reader);
                sub.firstWeight = getI32(reader);
                sub.sharedWith = getI32(reader);
                obj.morphTargetCount = getU32(reader);
                obj.closed = getU32(reader) != 0;
                obj.vertices.resize(getCount(reader, sizeof(Vertex)));
                getBytes(reader, obj.vertices.data(), obj.vertices.size() * sizeof(Vertex));
                obj.indices.resize(getCount(reader, sizeof(uint32_t)));
                getBytes(reader, obj.indices.data(), obj.indices.size() * sizeof(uint32_t));
                const uint32_t lodCount = getU32(reader);
                if (!reader.ok || lodCount >= MAX_MESH_LODS)
                {
                    reader.ok = false;
                    return;
                }
                obj.lods.resize(lodCount);
                for (MeshLod &lod : obj.lods)
                {
                    lod.error = getF32(reader);
                    lod.indices.resize(getCount(reader, sizeof(uint32_t)));
                    getBytes(reader, lod.indices.data(), lod.indices.size() * sizeof(uint32_t));
                }
                obj.meshlets.resize(getCount(reader, sizeof(Meshlet)));
                getBytes(reader, obj.meshlets.data(), obj.meshlets.size() * sizeof(Meshlet));
                obj.lodMeshletCounts.resize(getCount(reader, sizeof(uint32_t)));
                getBytes(reader, obj.lodMeshletCounts.data(), obj.lodMeshletCounts.size() * sizeof(uint32_t));
                obj.meshletData.resize(getCount(reader, sizeof(uint32_t)));
                getBytes(reader, obj.meshletData.data(), obj.meshletData.size() * sizeof(uint32_t));
                obj.colors.resize(getCount(reader, sizeof(uint32_t)));
                getBytes(reader, obj.colors.data(), obj.colors.size() * sizeof(uint32_t));
                obj.skin.resize(getCount(reader, sizeof(SkinVertex)));
                getBytes(reader, obj.skin.data(), obj.skin.size() * sizeof(SkinVertex));
                obj.morphs.resize(getCount(reader, sizeof(MorphDelta)));
                getBytes(reader, obj.morphs.data(), obj.morphs.size() * sizeof(MorphDelta));
                sub.jointSpheres.resize(getCount(reader, sizeof(glm::vec4)));
                getBytes(reader, sub.jointSpheres.data(), sub.jointSpheres.size() * sizeof(glm::vec4));
                if (!reader.ok)
                    return;
            }
        }

        void putAnimation(ByteWriter &writer, const AnimationRaw &animation)
        {
            putArray(writer, animation.nodes.data(), animation.nodes.size(), sizeof(AnimationNode));
            putU32(writer, static_cast<uint32_t>(animation.clips.size()));
            for (const AnimationClipRaw &clip : animation.clips)
            {
                putString(writer, clip.info.name);
                putF32(writer, clip.info.duration);
                putU32(writer, static_cast<uint32_t>(clip.samplers.size()));
                for (const AnimationSampler &sampler : clip.samplers)
                {
                    putU32(writer, static_cast<uint32_t>(sampler.interpolation));
                    putArray(writer, sampler.times.data(), sampler.times.size(), sizeof(float));
                    putArray(writer, sampler.values.data(), sampler.values.size(), sizeof(glm::vec4));
                }
                putArray(writer, clip.channels.data(), clip.channels.size(), sizeof(AnimationChannel));
            }
            putArray(writer, animation.joints.data(), animation.joints.size(), sizeof(AnimationJoint));
            putArray(writer, animation.morphWeights.data(), animation.morphWeights.size(), sizeof(float));
            putU32(writer, static_cast<uint32_t>(animation.morphTargetNames.size()));
            for (const std::string &name : animation.morphTargetNames)
                putString(writer, name);
        }

        void getAnimation(ByteReader &reader, AnimationRaw &animation)
        {
            animation.nodes.resize(getCount(reader, sizeof(AnimationNode)));
            getBytes(reader, animation.nodes.data(), animation.nodes.size() * sizeof(AnimationNode));
            const uint32_t clipCount = getU32(reader);
            if (!reader.ok || clipCount > (reader.size - reader.at) / 8)
            {
                reader.ok = false;
                return;
            }
            animation.clips.resize(clipCount);
            for (AnimationClipRaw &clip : animation.clips)
            {
                clip.info.name = getString(reader);
                clip.info.duration = getF32(reader);
                const uint32_t samplerCount = getU32(reader);
                if (!reader.ok || samplerCount > (reader.size - reader.at) / 20)
                {
                    reader.ok = false;
                    return;
                }
                clip.samplers.resize(samplerCount);
                for (AnimationSampler &sampler : clip.samplers)
                {
                    sampler.interpolation = static_cast<AnimationInterpolation>(getU32(reader));
                    sampler.times.resize(getCount(reader, sizeof(float)));
                    getBytes(reader, sampler.times.data(), sampler.times.size() * sizeof(float));
                    sampler.values.resize(getCount(reader, sizeof(glm::vec4)));
                    getBytes(reader, sampler.values.data(), sampler.values.size() * sizeof(glm::vec4));
                }
                clip.channels.resize(getCount(reader, sizeof(AnimationChannel)));
                getBytes(reader, clip.channels.data(), clip.channels.size() * sizeof(AnimationChannel));
                if (!reader.ok)
                    return;
            }
            animation.joints.resize(getCount(reader, sizeof(AnimationJoint)));
            getBytes(reader, animation.joints.data(), animation.joints.size() * sizeof(AnimationJoint));
            animation.morphWeights.resize(getCount(reader, sizeof(float)));
            getBytes(reader, animation.morphWeights.data(), animation.morphWeights.size() * sizeof(float));
            const uint32_t nameCount = getU32(reader);
            if (!reader.ok || nameCount > (reader.size - reader.at) / 4)
            {
                reader.ok = false;
                return;
            }
            animation.morphTargetNames.resize(nameCount);
            for (std::string &name : animation.morphTargetNames)
                name = getString(reader);
        }

        void putNodeNames(ByteWriter &writer, const AnimationRaw &animation)
        {
            putU32(writer, static_cast<uint32_t>(animation.nodeNames.size()));
            for (const std::string &name : animation.nodeNames)
                putString(writer, name);
        }

        void getNodeNames(ByteReader &reader, AnimationRaw &animation)
        {
            const uint32_t nameCount = getU32(reader);
            if (!reader.ok || nameCount > (reader.size - reader.at) / 4)
            {
                reader.ok = false;
                return;
            }
            animation.nodeNames.resize(nameCount);
            for (std::string &name : animation.nodeNames)
                name = getString(reader);
        }

        void putMaterials(ByteWriter &writer, const CookedModel &model)
        {
            putU32(writer, static_cast<uint32_t>(model.materials.size()));
            for (const ImportMaterial &import : model.materials)
            {
                const Material &material = import.material;
                putU32(writer, static_cast<uint32_t>(material.type));
                putU32(writer, material.doubleSided ? 1u : 0u);
                putU32(writer, static_cast<uint32_t>(material.alphaMode));
                putF32(writer, material.alphaCutoff);
                putU32(writer, static_cast<uint32_t>(material.blendMethod));
                for (float param : material.params)
                    putF32(writer, param);
                for (uint32_t slot = 0; slot < MAX_TEXTURE_SLOTS; ++slot)
                {
                    const TextureTransform &transform = material.textureTransforms[slot];
                    putI32(writer, import.textures[slot]);
                    putU32(writer, material.texCoords[slot]);
                    putF32(writer, transform.offset.x);
                    putF32(writer, transform.offset.y);
                    putF32(writer, transform.rotation);
                    putF32(writer, transform.scale.x);
                    putF32(writer, transform.scale.y);
                }
            }
        }

        void getMaterials(ByteReader &reader, CookedModel &model)
        {
            const uint32_t count = getU32(reader);
            if (!reader.ok || count > (reader.size - reader.at) / 64)
            {
                reader.ok = false;
                return;
            }
            model.materials.resize(count);
            for (ImportMaterial &import : model.materials)
            {
                Material &material = import.material;
                material.type = static_cast<MaterialType>(getU32(reader));
                material.doubleSided = getU32(reader) != 0;
                material.alphaMode = static_cast<AlphaMode>(getU32(reader));
                material.alphaCutoff = getF32(reader);
                material.blendMethod = static_cast<BlendMethod>(getU32(reader));
                for (float &param : material.params)
                    param = getF32(reader);
                for (uint32_t slot = 0; slot < MAX_TEXTURE_SLOTS; ++slot)
                {
                    TextureTransform &transform = material.textureTransforms[slot];
                    import.textures[slot] = getI32(reader);
                    material.texCoords[slot] = getU32(reader);
                    transform.offset.x = getF32(reader);
                    transform.offset.y = getF32(reader);
                    transform.rotation = getF32(reader);
                    transform.scale.x = getF32(reader);
                    transform.scale.y = getF32(reader);
                }
            }
        }

        void putTextures(ByteWriter &writer, const CookedModel &model)
        {
            putU32(writer, static_cast<uint32_t>(model.textures.size()));
            for (const CookedTexture &texture : model.textures)
            {
                putString(writer, texture.name);
                putU32(writer, static_cast<uint32_t>(texture.sampler));
                putU32(writer, static_cast<uint32_t>(texture.slot));
                putU32(writer, texture.blob);
            }
        }

        void getTextures(ByteReader &reader, CookedModel &model)
        {
            const uint32_t count = getU32(reader);
            if (!reader.ok || count > (reader.size - reader.at) / 16)
            {
                reader.ok = false;
                return;
            }
            model.textures.resize(count);
            for (CookedTexture &texture : model.textures)
            {
                texture.name = getString(reader);
                texture.sampler = static_cast<SamplerType>(getU32(reader));
                texture.slot = static_cast<KtxSlot>(getU32(reader));
                texture.blob = getU32(reader);
            }
        }

        // The table of offsets (from the first blob) and sizes, then the KTX2 files, each from a 16 B boundary.
        void putBlobs(ByteWriter &writer, const CookedModel &model)
        {
            putU32(writer, static_cast<uint32_t>(model.blobs.size()));
            uint64_t offset = 0;
            for (const CookedBlob &blob : model.blobs)
            {
                putU64(writer, offset);
                putU64(writer, blob.size);
                offset += (blob.size + SECTION_ALIGNMENT - 1) / SECTION_ALIGNMENT * SECTION_ALIGNMENT;
            }
            pad(writer);
            for (const CookedBlob &blob : model.blobs)
            {
                putBytes(writer, model.bytes.data() + blob.offset, blob.size);
                pad(writer);
            }
        }

        // The blobs' offsets become offsets in the file (model.bytes), past the section's start.
        void getBlobs(ByteReader &reader, CookedModel &model, uint64_t sectionOffset)
        {
            const uint32_t count = getU32(reader);
            if (!reader.ok || count > (reader.size - reader.at) / 16)
            {
                reader.ok = false;
                return;
            }
            model.blobs.resize(count);
            for (CookedBlob &blob : model.blobs)
            {
                blob.offset = getU64(reader);
                blob.size = getU64(reader);
            }
            const size_t first = (reader.at + SECTION_ALIGNMENT - 1) / SECTION_ALIGNMENT * SECTION_ALIGNMENT;
            for (CookedBlob &blob : model.blobs)
            {
                if (!reader.ok || first > reader.size || blob.offset > reader.size - first || blob.size > reader.size - first - blob.offset)
                {
                    reader.ok = false;
                    return;
                }
                blob.offset += sectionOffset + first;
            }
        }

        bool indicesBelow(const std::vector<uint32_t> &indices, size_t limit)
        {
            return indices.size() % 3 == 0 && std::all_of(indices.begin(), indices.end(), [limit](uint32_t index)
                                                          { return index < limit; });
        }

        // Whether a sub-mesh with sharedWith draws an earlier one that has its geometry and no pose, and has no geometry, joints
        // or weights itself.
        bool sharesGeometry(size_t index, const GLTFRaw &raw)
        {
            const SubGLTFRaw &sub = raw.subGltfRaws[index];
            if (sub.sharedWith < 0 || static_cast<size_t>(sub.sharedWith) >= index)
                return false;
            const SubGLTFRaw &owner = raw.subGltfRaws[sub.sharedWith];
            if (owner.sharedWith != -1 || owner.jointCount > 0 || owner.objRaw.morphTargetCount > 0)
                return false;
            const ObjRaw &obj = sub.objRaw;
            return obj.vertices.empty() && obj.indices.empty() && obj.lods.empty() && obj.meshlets.empty() && obj.lodMeshletCounts.empty() && obj.meshletData.empty() && obj.colors.empty() &&
                   obj.skin.empty() && obj.morphs.empty() && obj.morphTargetCount == 0 && sub.jointCount == 0 && sub.jointSpheres.empty() && sub.firstWeight == -1;
        }

        // Every index a shader, the pool or the animation reads, so a bad file fails here instead of reading past a range.
        const char *checkSubMesh(size_t index, const GLTFRaw &raw, const CookedModel &model)
        {
            const SubGLTFRaw &sub = raw.subGltfRaws[index];
            const ObjRaw &obj = sub.objRaw;
            if (sub.materialIndex < -1 || sub.materialIndex >= static_cast<int32_t>(model.materials.size()))
                return "a sub-mesh's material";
            const AnimationRaw &animation = raw.animation;
            if (sub.animatedNode < -1 || sub.animatedNode >= static_cast<int32_t>(animation.nodes.size()))
                return "a sub-mesh's node";
            // A shared sub-mesh has nothing of its own, and the one it draws was checked before it.
            if (sub.sharedWith != -1)
                return sharesGeometry(index, raw) ? nullptr : "a shared sub-mesh";
            const size_t vertexCount = obj.vertices.size();
            if (vertexCount == 0 || obj.indices.empty() || !indicesBelow(obj.indices, vertexCount))
                return "a sub-mesh's indices";
            for (const MeshLod &lod : obj.lods)
            {
                if (!indicesBelow(lod.indices, vertexCount))
                    return "a LOD's indices";
            }
            if ((!obj.colors.empty() && obj.colors.size() != vertexCount) || (!obj.skin.empty() && obj.skin.size() != vertexCount) ||
                obj.morphs.size() != vertexCount * obj.morphTargetCount)
                return "a sub-mesh's streams";

            if (!obj.lodMeshletCounts.empty() || !obj.meshlets.empty())
            {
                if (obj.lodMeshletCounts.size() != obj.lods.size() + 1)
                    return "the meshlets' LODs";
                // Each meshlet's data follows the one before, LOD after LOD (buildMeshlets), which dropCookedLods relies on.
                size_t meshlet = 0;
                uint64_t nextData = 0;
                for (size_t lod = 0; lod < obj.lodMeshletCounts.size(); ++lod)
                {
                    const size_t lodIndices = lod == 0 ? obj.indices.size() : obj.lods[lod - 1].indices.size();
                    for (uint32_t m = 0; m < obj.lodMeshletCounts[lod]; ++m, ++meshlet)
                    {
                        if (meshlet >= obj.meshlets.size())
                            return "the meshlet counts";
                        const Meshlet &mesh = obj.meshlets[meshlet];
                        const uint64_t triangles = mesh.indexCount / 3;
                        if (mesh.firstData != nextData || mesh.indexCount % 3 != 0 || mesh.vertexCount > MESHLET_MAX_VERTICES || triangles > MESHLET_MAX_TRIANGLES ||
                            static_cast<uint64_t>(mesh.firstIndex) + mesh.indexCount > lodIndices ||
                            static_cast<uint64_t>(mesh.firstData) + mesh.vertexCount + triangles > obj.meshletData.size())
                            return "a meshlet";
                        nextData += mesh.vertexCount + triangles;
                        for (uint32_t v = 0; v < mesh.vertexCount; ++v)
                        {
                            if (obj.meshletData[mesh.firstData + v] >= vertexCount)
                                return "a meshlet's vertices";
                        }
                        for (uint64_t t = 0; t < triangles; ++t)
                        {
                            const uint32_t word = obj.meshletData[mesh.firstData + mesh.vertexCount + t];
                            if ((word & 0xFF) >= mesh.vertexCount || ((word >> 8) & 0xFF) >= mesh.vertexCount || ((word >> 16) & 0xFF) >= mesh.vertexCount || (word >> 24) != 0)
                                return "a meshlet's triangles";
                        }
                    }
                }
                if (meshlet != obj.meshlets.size() || nextData != obj.meshletData.size())
                    return "the meshlet counts";
            }

            if (static_cast<uint64_t>(sub.firstJoint) + sub.jointCount > animation.joints.size() || (sub.jointCount == 0 && !obj.skin.empty()) ||
                sub.jointSpheres.size() != sub.jointCount)
                return "a sub-mesh's joints";
            for (const SkinVertex &skin : obj.skin)
            {
                for (uint16_t joint : skin.joints)
                {
                    if (joint >= sub.jointCount)
                        return "a vertex's joints";
                }
            }
            if (sub.firstWeight < -1 || (sub.firstWeight < 0 && obj.morphTargetCount > 0) ||
                (sub.firstWeight >= 0 && static_cast<uint64_t>(sub.firstWeight) + obj.morphTargetCount > animation.morphWeights.size()))
                return "a sub-mesh's morph weights";
            return nullptr;
        }

        const char *checkAnimation(const AnimationRaw &animation)
        {
            for (size_t i = 0; i < animation.nodes.size(); ++i)
            {
                if (animation.nodes[i].parent < -1 || animation.nodes[i].parent >= static_cast<int32_t>(i))
                    return "a node's parent";
            }
            for (const AnimationJoint &joint : animation.joints)
            {
                if (joint.node >= animation.nodes.size())
                    return "a joint's node";
            }
            if (animation.morphTargetNames.size() > animation.morphWeights.size())
                return "the morph target names";
            if (animation.nodeNames.size() > animation.nodes.size())
                return "the node names";
            for (const AnimationClipRaw &clip : animation.clips)
            {
                for (const AnimationSampler &sampler : clip.samplers)
                {
                    const size_t keys = sampler.interpolation == AnimationInterpolation::CUBICSPLINE ? 3 : 1;
                    if (sampler.interpolation > AnimationInterpolation::CUBICSPLINE || sampler.times.empty() || sampler.values.size() != sampler.times.size() * keys)
                        return "an animation sampler";
                }
                for (const AnimationChannel &channel : clip.channels)
                {
                    const size_t targets = channel.path == AnimationPath::WEIGHTS ? animation.morphWeights.size() : animation.nodes.size();
                    if (channel.path > AnimationPath::WEIGHTS || channel.node >= targets || channel.sampler >= clip.samplers.size())
                        return "an animation channel";
                }
            }
            return nullptr;
        }

        const char *checkModel(const CookedModel &model)
        {
            for (const ImportMaterial &import : model.materials)
            {
                const Material &material = import.material;
                if ((material.type != MaterialType::PBR && material.type != MaterialType::UNLIT) || material.alphaMode > AlphaMode::BLEND ||
                    material.blendMethod > BlendMethod::ADDITIVE)
                    return "a material";
                for (uint32_t slot = 0; slot < MAX_TEXTURE_SLOTS; ++slot)
                {
                    if (import.textures[slot] < -1 || import.textures[slot] >= static_cast<int32_t>(model.textures.size()) || material.texCoords[slot] >= MAX_VERTEX_UV_SETS)
                        return "a material's textures";
                }
            }
            for (const CookedTexture &texture : model.textures)
            {
                if (texture.sampler >= SamplerType::COUNT || texture.slot > KtxSlot::CHANNELS || texture.blob >= model.blobs.size())
                    return "a texture";
            }
            return nullptr;
        }
    }

    uint32_t getCookedLayoutKey()
    {
        CacheKey key;
        const uint64_t values[] = {COOKED_LAYOUT_VERSION, sizeof(Vertex), sizeof(SkinVertex), sizeof(MorphDelta), sizeof(Meshlet), sizeof(AnimationNode),
                                   sizeof(AnimationJoint), sizeof(AnimationChannel), MAX_MESH_LODS, MAX_VERTEX_UV_SETS, MESHLET_MAX_VERTICES, MESHLET_MAX_TRIANGLES,
                                   MIN_MESHLET_TRIANGLES};
        for (uint64_t value : values)
            hashNumber(key, value);
        return static_cast<uint32_t>(key.low ^ (key.low >> 32));
    }

    bool isCookedMesh(const unsigned char *bytes, size_t size)
    {
        return size >= sizeof(COOKED_MESH_MAGIC) && std::memcmp(bytes, COOKED_MESH_MAGIC, sizeof(COOKED_MESH_MAGIC)) == 0;
    }

    bool checkCookedHeader(const unsigned char *bytes, size_t size, CookedHeader &header, std::string &error)
    {
        if (size < sizeof(header) || !isCookedMesh(bytes, size))
        {
            error = "it is not a cooked mesh (no RASMMESH header)";
            return false;
        }
        std::memcpy(&header, bytes, sizeof(header));
        if (header.major != COOKED_MESH_MAJOR)
        {
            error = "it was cooked in format " + std::to_string(header.major) + "." + std::to_string(header.minor) + ", and this RASM reads format " +
                    std::to_string(COOKED_MESH_MAJOR) + ".x: cook it again with this RASM's rasm-cook";
            return false;
        }
        if (header.layoutKey != getCookedLayoutKey())
        {
            error = "its geometry layout (key " + std::to_string(header.layoutKey) + ") is not this RASM's (" + std::to_string(getCookedLayoutKey()) +
                    "): cook it again with this RASM's rasm-cook";
            return false;
        }
        return true;
    }

    // Header, section table, then the sections in a fixed order: the same model and options give the same bytes.
    std::vector<unsigned char> writeCookedMesh(const GLTFRaw &raw, const CookedModel &model)
    {
        ZoneScoped;

        ByteWriter sections[6];
        const CookedSection types[6] = {CookedSection::SUB_MESHES, CookedSection::ANIMATION, CookedSection::MATERIALS, CookedSection::TEXTURES, CookedSection::BLOBS,
                                        CookedSection::NODE_NAMES};
        putSubMeshes(sections[0], raw);
        putAnimation(sections[1], raw.animation);
        putMaterials(sections[2], model);
        putTextures(sections[3], model);
        putBlobs(sections[4], model);
        putNodeNames(sections[5], raw.animation);

        ByteWriter file;
        file.bytes.resize(sizeof(CookedHeader) + std::size(sections) * sizeof(CookedSectionEntry), 0);
        pad(file);
        CookedSectionEntry entries[6] = {};
        for (size_t i = 0; i < std::size(sections); ++i)
        {
            pad(sections[i]);
            entries[i] = {.type = static_cast<uint32_t>(types[i]), .reserved = 0, .offset = file.bytes.size(), .size = sections[i].bytes.size()};
            putBytes(file, sections[i].bytes.data(), sections[i].bytes.size());
        }

        CookedHeader header = {};
        std::memcpy(header.magic, COOKED_MESH_MAGIC, sizeof(header.magic));
        header.major = COOKED_MESH_MAJOR;
        header.minor = COOKED_MESH_MINOR;
        header.layoutKey = getCookedLayoutKey();
        header.fileSize = file.bytes.size();
        header.contentHigh = model.contentHash.high;
        header.contentLow = model.contentHash.low;
        header.sectionCount = static_cast<uint32_t>(std::size(sections));
        header.flags = model.flags;
        std::memcpy(file.bytes.data(), &header, sizeof(header));
        std::memcpy(file.bytes.data() + sizeof(header), entries, sizeof(entries));
        return std::move(file.bytes);
    }

    bool readCookedMesh(CookedModel &model, GLTFRaw &raw, std::string &error)
    {
        ZoneScoped;

        const std::vector<unsigned char> &bytes = model.bytes;
        CookedHeader header = {};
        if (!checkCookedHeader(bytes.data(), bytes.size(), header, error))
            return false;
        if (header.fileSize != bytes.size())
        {
            error = "the file has " + std::to_string(bytes.size()) + " bytes and its header says " + std::to_string(header.fileSize) + ": it is cut short or damaged";
            return false;
        }
        if (header.sectionCount > (bytes.size() - sizeof(header)) / sizeof(CookedSectionEntry))
        {
            error = "its section table is damaged";
            return false;
        }

        model.contentHash = {.high = header.contentHigh, .low = header.contentLow};
        model.flags = header.flags;
        uint32_t found = 0;
        for (uint32_t i = 0; i < header.sectionCount; ++i)
        {
            CookedSectionEntry entry = {};
            std::memcpy(&entry, bytes.data() + sizeof(header) + i * sizeof(entry), sizeof(entry));
            if (entry.offset > bytes.size() || entry.size > bytes.size() - entry.offset || entry.offset % SECTION_ALIGNMENT != 0)
            {
                error = "a section is out of the file";
                return false;
            }
            ByteReader reader{.data = bytes.data() + entry.offset, .size = static_cast<size_t>(entry.size)};
            // A section of a newer minor version is skipped.
            switch (static_cast<CookedSection>(entry.type))
            {
            case CookedSection::SUB_MESHES:
                getSubMeshes(reader, raw);
                break;
            case CookedSection::ANIMATION:
                getAnimation(reader, raw.animation);
                break;
            case CookedSection::MATERIALS:
                getMaterials(reader, model);
                break;
            case CookedSection::TEXTURES:
                getTextures(reader, model);
                break;
            case CookedSection::BLOBS:
                getBlobs(reader, model, entry.offset);
                break;
            case CookedSection::NODE_NAMES:
                getNodeNames(reader, raw.animation);
                break;
            default:
                continue;
            }
            if (!reader.ok)
            {
                error = "section " + std::to_string(entry.type) + " is cut short or damaged";
                return false;
            }
            found |= 1u << entry.type;
        }
        const uint32_t needed = (1u << static_cast<uint32_t>(CookedSection::SUB_MESHES)) | (1u << static_cast<uint32_t>(CookedSection::ANIMATION)) |
                                (1u << static_cast<uint32_t>(CookedSection::MATERIALS)) | (1u << static_cast<uint32_t>(CookedSection::TEXTURES)) |
                                (1u << static_cast<uint32_t>(CookedSection::BLOBS));
        if ((found & needed) != needed)
        {
            error = "a section is missing";
            return false;
        }

        const char *bad = checkAnimation(raw.animation);
        if (bad == nullptr)
            bad = checkModel(model);
        for (size_t i = 0; bad == nullptr && i < raw.subGltfRaws.size(); ++i)
            bad = checkSubMesh(i, raw, model);
        if (bad != nullptr)
        {
            error = std::string(bad) + " is out of range: the file is damaged";
            return false;
        }
        if (raw.subGltfRaws.empty())
        {
            error = "it has no sub-mesh";
            return false;
        }
        return true;
    }

    // LOD 0's meshlets come first, and so does their data.
    void dropCookedLods(ObjRaw &raw)
    {
        if (!raw.lodMeshletCounts.empty())
        {
            const uint32_t lod0 = raw.lodMeshletCounts[0];
            const size_t dataEnd = lod0 < raw.meshlets.size() ? raw.meshlets[lod0].firstData : raw.meshletData.size();
            raw.meshlets.resize(lod0);
            raw.meshletData.resize(dataEnd);
            raw.lodMeshletCounts.resize(1);
        }
        raw.lods.clear();
    }
}
