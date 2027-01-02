#include "assets/meshImport.h"
#include "assets/gltfAccessor.h"
#include "assets/animationImport.h"
#include "assets/skinImport.h"
#include "assets/morphImport.h"
#include "assets/ktxImage.h"
#include "platform/paths.h"
#include "rhi/device.h"
#include "rhi/mipChain.h"

#include "spdlog/spdlog.h"
#include "tracy/Tracy.hpp"

#include "tiny_gltf.h"
#include "tiny_obj_loader.h"

#include "stb_image.h"

#include "glm/glm.hpp"
#include "glm/gtc/matrix_transform.hpp"
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace rasm
{
    namespace
    {
        struct PendingNode
        {
            int index;
            int parent;
        };

        // The sub-meshes of a node's mesh in the import's list: [first, end).
        struct SubMeshRange
        {
            size_t first = 0;
            size_t end = 0;
        };

        // The glTF extensions a file may require: the others change what the file means, so it fails to load.
        const char *const SUPPORTED_EXTENSIONS[] = {"KHR_materials_unlit", "KHR_materials_emissive_strength", "KHR_texture_transform", "KHR_mesh_quantization", "KHR_texture_basisu"};

        // A texture a material samples, and what its slot reads.
        struct TextureUse
        {
            int texture = -1;
            KtxSlot slot = KtxSlot::DATA;
        };
    }

    namespace
    {
        // Reads an optional vertex attribute. Returns false (with a warning) if it is missing, malformed, has fewer than
        // `minComponents` components or a count different from POSITION's.
        bool readVertexAttribute(const tinygltf::Model &model, const tinygltf::Primitive &primitive, const std::string &name, size_t vertexCount,
                                 uint32_t minComponents, std::vector<float> &out, uint32_t &components, const std::string &primitiveName)
        {
            auto it = primitive.attributes.find(name);
            if (it == primitive.attributes.end())
                return false;
            if (!readFloatAccessor(model, it->second, out, components) || components < minComponents || out.size() != vertexCount * components)
            {
                spdlog::warn("glTF {}: ignoring invalid {} attribute.", primitiveName, name);
                return false;
            }
            return true;
        }

        // tinygltf leaves mode at -1 when it is absent; the glTF default is TRIANGLES.
        bool isTriangleMode(int mode)
        {
            return mode == -1 || mode == TINYGLTF_MODE_TRIANGLES || mode == TINYGLTF_MODE_TRIANGLE_STRIP || mode == TINYGLTF_MODE_TRIANGLE_FAN;
        }

        // Converts a triangle-mode primitive to a triangle list (glTF 2.0 spec, section 3.7.2.1). A trailing
        // incomplete triangle is dropped.
        std::vector<uint32_t> toTriangleList(int mode, const std::vector<uint32_t> &in)
        {
            assert(isTriangleMode(mode));
            std::vector<uint32_t> out;
            switch (mode)
            {
            case TINYGLTF_MODE_TRIANGLE_STRIP:
                // Odd triangles swap their last two vertices so every triangle keeps the strip's winding.
                for (size_t i = 0; i + 2 < in.size(); ++i)
                    out.insert(out.end(), {in[i], in[i + 1 + i % 2], in[i + 2 - i % 2]});
                break;
            case TINYGLTF_MODE_TRIANGLE_FAN:
                for (size_t i = 0; i + 2 < in.size(); ++i)
                    out.insert(out.end(), {in[i + 1], in[i + 2], in[0]});
                break;
            default:
                out.assign(in.begin(), in.begin() + (in.size() / 3) * 3);
                break;
            }
            return out;
        }

        // Helper: Convert a glTF node's properties into a local GLM matrix
        glm::mat4 getLocalTransform(const tinygltf::Node &node)
        {
            // 1. If the node has a direct 4x4 matrix defined
            if (node.matrix.size() == 16)
            {
                return glm::mat4(glm::make_mat4(node.matrix.data())); // a node is placed in its mesh: floats hold it
            }

            // 2. Otherwise, construct it from Translation, Rotation, and Scale (TRS)
            glm::mat4 transform = glm::mat4(1.0f);

            // Translation (Default:)
            if (node.translation.size() == 3)
            {
                transform = glm::translate(transform, glm::vec3(node.translation[0], node.translation[1], node.translation[2]));
            }

            // Rotation (Quaternion: [x, y, z, w], Default:)
            if (node.rotation.size() == 4)
            {
                // Note: glm::quat constructor is glm::quat(w, x, y, z)
                glm::quat q(static_cast<float>(node.rotation[3]), static_cast<float>(node.rotation[0]), static_cast<float>(node.rotation[1]), static_cast<float>(node.rotation[2]));
                transform = transform * glm::mat4_cast(q);
            }

            // Scale (Default:)
            if (node.scale.size() == 3)
            {
                transform = glm::scale(transform, glm::vec3(node.scale[0], node.scale[1], node.scale[2]));
            }

            return transform;
        }

        // tinyobj leaves this to the reader: a corner without the attribute has index -1, and a face can name
        // elements the file never defines ("f 1/1/1" without any vn lines).
        bool hasObjAttribute(const std::vector<tinyobj::real_t> &values, int index, size_t components)
        {
            return index >= 0 && (static_cast<size_t>(index) + 1) * components <= values.size();
        }

        std::vector<SubGLTFRaw> extractGLTFRaws(const tinygltf::Model &model, uint32_t meshIndex, int nodeIndex, const glm::mat4 &globalTransform)
        {
            std::vector<SubGLTFRaw> subGltfs;

            if (meshIndex >= model.meshes.size())
            {
                spdlog::warn("glTF: skipping out-of-range mesh {} ({} meshes).", meshIndex, model.meshes.size());
                return subGltfs;
            }

            const auto &mesh = model.meshes[meshIndex];
            for (size_t primitiveIndex = 0; primitiveIndex < mesh.primitives.size(); ++primitiveIndex)
            {
                const auto &primitive = mesh.primitives[primitiveIndex];
                const std::string primitiveName = "mesh " + std::to_string(meshIndex) + " ('" + mesh.name + "') primitive " + std::to_string(primitiveIndex);

                if (!isTriangleMode(primitive.mode))
                {
                    spdlog::warn("glTF {}: skipping unsupported primitive mode {} (only triangle modes are drawn).", primitiveName, primitive.mode);
                    continue;
                }

                // --- 1. EXTRACT VERTEX ATTRIBUTES ---
                // Positions are required.
                std::vector<float> positions;
                uint32_t posComponents = 0;
                auto posIt = primitive.attributes.find("POSITION");
                if (posIt == primitive.attributes.end() || !readFloatAccessor(model, posIt->second, positions, posComponents) || posComponents < 3)
                {
                    spdlog::warn("glTF {}: skipping primitive with a missing or invalid POSITION attribute.", primitiveName);
                    continue;
                }
                const size_t vertexCount = positions.size() / posComponents;
                if (vertexCount == 0 || vertexCount > UINT32_MAX)
                {
                    spdlog::warn("glTF {}: skipping primitive with {} vertices.", primitiveName, vertexCount);
                    continue;
                }

                // Without NORMAL the normals stay 0, which the fragment shader draws flat, as glTF asks.
                std::vector<float> normals;
                uint32_t normComponents = 0;
                const bool hasNormals = readVertexAttribute(model, primitive, "NORMAL", vertexCount, 3, normals, normComponents, primitiveName);

                // Texture Coordinates / UVs (OPTIONAL). glTF materials reference a set per texture
                // (baseColor may use TEXCOORD_0 while the normal map uses TEXCOORD_2), so load every
                // supported set. Missing sets stay (0, 0).
                std::vector<float> uvs[MAX_VERTEX_UV_SETS];
                uint32_t uvComponents[MAX_VERTEX_UV_SETS] = {};
                bool hasUvs[MAX_VERTEX_UV_SETS] = {};
                for (uint32_t set = 0; set < MAX_VERTEX_UV_SETS; ++set)
                    hasUvs[set] = readVertexAttribute(model, primitive, "TEXCOORD_" + std::to_string(set), vertexCount, 2, uvs[set], uvComponents[set], primitiveName);

                // Tangents (OPTIONAL, VEC4). The glTF spec requires ignoring them when normals are generated.
                // Without them tangent.w stays 0 and the shader reconstructs a frame from UV derivatives.
                std::vector<float> tangents;
                uint32_t tangentComponents = 0;
                const bool hasTangents = hasNormals && readVertexAttribute(model, primitive, "TANGENT", vertexCount, 4, tangents, tangentComponents, primitiveName);

                // COLOR_0 (OPTIONAL, VEC3 or VEC4, float or normalized), linear. It goes into its own stream: a mesh
                // without it gets none.
                std::vector<float> colorValues;
                uint32_t colorComponents = 0;
                const bool hasColors = readVertexAttribute(model, primitive, "COLOR_0", vertexCount, 3, colorValues, colorComponents, primitiveName);
                std::vector<uint32_t> colors;
                if (hasColors)
                {
                    colors.resize(vertexCount);
                    for (size_t i = 0; i < vertexCount; ++i)
                    {
                        const float *c = &colorValues[i * colorComponents];
                        colors[i] = packVertexColor(glm::vec4(c[0], c[1], c[2], colorComponents >= 4 ? c[3] : 1.0f));
                    }
                }

                // JOINTS_0 / WEIGHTS_0 of a node with a skin, into the skin stream. A skinned primitive ignores its
                // node's matrix (glTF): its joints place it.
                std::vector<SkinVertex> skin;
                const int skinIndex = getNodeSkin(model, nodeIndex);
                if (skinIndex >= 0)
                    readSkinVertices(model, primitive, vertexCount, static_cast<uint32_t>(model.skins[skinIndex].joints.size()), primitiveName, skin);

                // The morph targets' deltas, into the morph stream.
                std::vector<MorphDelta> morphs;
                const uint32_t morphTargetCount = readMorphTargets(model, primitive, vertexCount, hasNormals, primitiveName, morphs);

                // Interleave the data into our standard Vertex struct
                std::vector<Vertex> vertices(vertexCount);
                for (size_t i = 0; i < vertexCount; ++i)
                {
                    Vertex &v = vertices[i];
                    v.pos = glm::make_vec3(&positions[i * posComponents]);
                    if (hasNormals)
                        v.normal = glm::make_vec3(&normals[i * normComponents]);
                    for (uint32_t set = 0; set < MAX_VERTEX_UV_SETS; ++set)
                        if (hasUvs[set])
                            v.uv[set] = glm::make_vec2(&uvs[set][i * uvComponents[set]]);
                    if (hasTangents)
                    {
                        v.tangent = glm::make_vec4(&tangents[i * tangentComponents]);
                        // w must be ±1; snapping it keeps 0 free to mean "no tangent" (quantized w can round off 1).
                        v.tangent.w = v.tangent.w < 0.0f ? -1.0f : 1.0f;
                    }
                }

                // --- 2. EXTRACT INDEX BUFFER ---
                // Non-indexed primitives draw their vertices in order, so generate the identity index list.
                std::vector<uint32_t> sourceIndices;
                if (primitive.indices > -1)
                {
                    if (!readIndexAccessor(model, primitive.indices, sourceIndices))
                    {
                        spdlog::warn("glTF {}: skipping primitive with an invalid index accessor.", primitiveName);
                        continue;
                    }
                }
                else
                {
                    sourceIndices.resize(vertexCount);
                    for (size_t i = 0; i < vertexCount; ++i)
                        sourceIndices[i] = static_cast<uint32_t>(i);
                }

                auto outOfRange = std::find_if(sourceIndices.begin(), sourceIndices.end(), [vertexCount](uint32_t index)
                                               { return index >= vertexCount; });
                if (outOfRange != sourceIndices.end())
                {
                    spdlog::warn("glTF {}: skipping primitive with index {} out of range for {} vertices.", primitiveName, *outOfRange, vertexCount);
                    continue;
                }

                std::vector<uint32_t> indices = toTriangleList(primitive.mode, sourceIndices);
                if (indices.empty())
                {
                    spdlog::warn("glTF {}: skipping primitive without a complete triangle.", primitiveName);
                    continue;
                }

                // Materials create textures, so the main thread turns the index into a handle (finishMeshLoad).
                SubGLTFRaw sub{{.vertices = std::move(vertices), .indices = std::move(indices), .colors = std::move(colors), .morphs = std::move(morphs), .morphTargetCount = morphTargetCount},
                               globalTransform,
                               primitive.material,
                               nodeIndex};
                if (!skin.empty())
                {
                    sub.transform = glm::mat4(1.0f);
                    sub.skin = skinIndex;
                    sub.jointSpheres = getJointSpheres(sub.objRaw.vertices, skin, static_cast<uint32_t>(model.skins[skinIndex].joints.size()));
                    sub.objRaw.skin = std::move(skin);
                }
                subGltfs.push_back(std::move(sub));
            }

            return subGltfs;
        }

        // Nodes that place one mesh can draw one copy of its geometry. A pose belongs to one node, so a skinned or morphed
        // mesh keeps a copy per node.
        bool canShareMesh(const tinygltf::Model &model, const tinygltf::Node &node)
        {
            if (node.skin >= 0 || static_cast<size_t>(node.mesh) >= model.meshes.size())
                return false;
            const std::vector<tinygltf::Primitive> &primitives = model.meshes[node.mesh].primitives;
            return std::all_of(primitives.begin(), primitives.end(), [](const tinygltf::Primitive &primitive)
                               { return primitive.targets.empty(); });
        }

        // Depth-first walk of the node tree. glTF requires a strict tree, but nothing enforces it: an explicit stack
        // survives arbitrarily deep files, and a node that already has a parent is not visited again, which stops cycles.
        // The walk keeps each visited node's parent and matrices, which the animation import needs. A mesh is read at the
        // first node that places it; the sub-meshes of the others share that geometry (P17).
        std::vector<SubGLTFRaw> traverseNodes(const tinygltf::Model &model, const std::vector<int> &rootNodes, GltfNodeWalk &walk)
        {
            std::vector<SubGLTFRaw> subGltfs;
            std::unordered_map<int, SubMeshRange> sharedMeshes;
            walk.parents.assign(model.nodes.size(), GLTF_NODE_NOT_VISITED);
            walk.locals.assign(model.nodes.size(), glm::mat4(1.0f));
            walk.globals.assign(model.nodes.size(), glm::mat4(1.0f));

            // Pushed in reverse so nodes pop in file order.
            std::vector<PendingNode> pending;
            for (auto root = rootNodes.rbegin(); root != rootNodes.rend(); ++root)
                pending.push_back({*root, -1});

            while (!pending.empty())
            {
                const PendingNode current = pending.back();
                pending.pop_back();

                if (current.index < 0 || static_cast<size_t>(current.index) >= model.nodes.size())
                {
                    spdlog::warn("glTF: skipping out-of-range node {} ({} nodes).", current.index, model.nodes.size());
                    continue;
                }
                if (walk.parents[current.index] != GLTF_NODE_NOT_VISITED)
                {
                    spdlog::warn("glTF: skipping node {}, it has more than one parent or is part of a cycle.", current.index);
                    continue;
                }
                walk.parents[current.index] = current.parent;
                walk.order.push_back(current.index);

                const tinygltf::Node &node = model.nodes[current.index];

                // Compute this node's local matrix, then combine with its parent's world matrix
                walk.locals[current.index] = getLocalTransform(node);
                const glm::mat4 globalTransform = (current.parent < 0 ? glm::mat4(1.0f) : walk.globals[current.parent]) * walk.locals[current.index];
                walk.globals[current.index] = globalTransform;

                // If this node instantiates a mesh, we now have its world transform!
                const auto shared = sharedMeshes.find(node.mesh);
                if (shared != sharedMeshes.end() && node.skin < 0)
                {
                    for (size_t i = shared->second.first; i < shared->second.end; ++i)
                        subGltfs.push_back({.transform = globalTransform, .materialIndex = subGltfs[i].materialIndex, .node = current.index, .sharedWith = static_cast<int32_t>(i)});
                }
                else if (node.mesh >= 0)
                {
                    const size_t first = subGltfs.size();
                    auto extractedRaws = extractGLTFRaws(model, node.mesh, current.index, globalTransform);
                    subGltfs.insert(subGltfs.end(), std::make_move_iterator(extractedRaws.begin()), std::make_move_iterator(extractedRaws.end()));
                    if (canShareMesh(model, node))
                        sharedMeshes[node.mesh] = {first, subGltfs.size()};
                }

                for (auto child = node.children.rbegin(); child != node.children.rend(); ++child)
                    pending.push_back({*child, current.index});
            }

            return subGltfs;
        }

        // Entry point: Start traversal from the root nodes of the active scene
        std::vector<SubGLTFRaw> processGLTF(const tinygltf::Model &model, GltfNodeWalk &walk)
        {
            if (model.scenes.empty())
                return {};

            // Default to the first scene if model.defaultScene is not specified
            int sceneIndex = model.defaultScene >= 0 ? model.defaultScene : 0;
            if (static_cast<size_t>(sceneIndex) >= model.scenes.size())
            {
                spdlog::warn("glTF: default scene {} is out of range ({} scenes), using scene 0.", sceneIndex, model.scenes.size());
                sceneIndex = 0;
            }

            const tinygltf::Scene &scene = model.scenes[sceneIndex];

            // glTF is right-handed Y-up like the engine, so the hierarchy needs no root transform (D8).
            return traverseNodes(model, scene.nodes, walk);
        }

        // Every image's bytes stay as they are in the file: the image jobs decode them (runImageWork), each on its own
        // worker, and only the images a material reads.
        bool loadImage(tinygltf::Image *image, int, std::string *, std::string *, int, int, const unsigned char *bytes, int size, void *)
        {
            image->image.assign(bytes, bytes + size);
            image->as_is = true;
            image->width = image->height = image->component = image->bits = image->pixel_type = -1;
            return true;
        }

        bool isKtxImage(const tinygltf::Image &image)
        {
            return isKtx2(image.image.data(), image.image.size());
        }

        std::string getImageName(const tinygltf::Image &image, int source)
        {
            return image.uri.empty() ? "glTF image " + std::to_string(source) : image.uri;
        }

        GltfImageWork &findImageWork(std::vector<GltfImageWork> &images, int source, bool ktx, const std::string &name, uint64_t fileBytes)
        {
            for (GltfImageWork &work : images)
            {
                if (work.source == source && work.ktx == ktx)
                    return work;
            }
            images.push_back({.source = source, .ktx = ktx, .name = name, .fileBytes = fileBytes});
            return images.back();
        }

        uint64_t getLevelBytes(Format format, uint32_t width, uint32_t height, uint32_t levelCount)
        {
            uint64_t bytes = 0;
            for (uint32_t level = 0; level < levelCount; ++level)
                bytes += rhi::getTextureLevelSize(format, std::max(1u, width >> level), std::max(1u, height >> level));
            return bytes;
        }

        // The slots loadMaterial fills, with the same KtxSlot it passes. Unlit reads base color only.
        uint32_t getTextureUses(const tinygltf::Material &material, TextureUse *uses)
        {
            uint32_t count = 0;
            uses[count++] = {material.pbrMetallicRoughness.baseColorTexture.index, KtxSlot::COLOR};
            if (material.extensions.count("KHR_materials_unlit") != 0)
                return count;
            uses[count++] = {material.pbrMetallicRoughness.metallicRoughnessTexture.index, KtxSlot::DATA};
            uses[count++] = {material.normalTexture.index, KtxSlot::NORMAL};
            uses[count++] = {material.occlusionTexture.index, KtxSlot::OCCLUSION};
            uses[count++] = {material.emissiveTexture.index, KtxSlot::COLOR};
            return count;
        }

        // Each KTX2 image gets the best format the device has for each kind of slot that uses it, and is transcoded once
        // per format: an ORM image read as occlusion and as metallic-roughness is one BC7 texture. Only the header is
        // read here; the transcode is the image's job.
        void planKtxImages(const tinygltf::Model &model, uint64_t supportedTextureFormats, GLTFRaw &raw, std::vector<GltfImageWork> &images)
        {
            for (const tinygltf::Material &material : model.materials)
            {
                TextureUse uses[5];
                const uint32_t useCount = getTextureUses(material, uses);
                for (uint32_t i = 0; i < useCount; ++i)
                {
                    const int source = getBasisuSource(model, uses[i].texture);
                    if (source < 0)
                        continue;
                    const uint64_t slotKey = getKtxSlotKey(source, uses[i].slot);
                    const tinygltf::Image &image = model.images[source];
                    if (raw.ktxFormats.contains(slotKey) || !isKtxImage(image))
                        continue;

                    const std::string name = getImageName(image, source);
                    KtxInfo info;
                    std::string error;
                    if (!readKtxInfo(image.image.data(), image.image.size(), info, error))
                    {
                        spdlog::error("Failed to read KTX2 image {}: {}", name, error);
                        continue;
                    }
                    const Format format = chooseKtxFormat(info, uses[i].slot, supportedTextureFormats);
                    if (format == Format::UNKNOWN)
                    {
                        spdlog::error("KTX2 image {} is in a format the device can't sample.", name);
                        continue;
                    }
                    const uint64_t imageKey = getKtxImageKey(source, format);
                    if (!raw.ktxImages.contains(imageKey))
                    {
                        warnAboutKtxFormat(name, info, format);
                        auto levels = std::make_shared<TextureRaw>();
                        GltfImageWork &work = findImageWork(images, source, true, name, image.image.size());
                        work.targets.push_back({.format = format, .levels = levels});
                        work.bytes += getLevelBytes(format, info.width, info.height, getKtxMipCount(info, format));
                        raw.ktxImages[imageKey] = std::move(levels);
                    }
                    raw.ktxFormats[slotKey] = format;
                }
            }
        }

        // Each PNG or JPEG image a material reads gets its mips in its job, so the main thread only copies them (P2): once
        // per kind of slot that reads it, sRGB-aware with alpha weighting for color, as it is for data, and renormalized
        // for normal maps. An image that a KHR_texture_basisu transcode replaces in that slot is left out. Only the
        // header is read here. With onlySlots, only those KHR_texture_basisu slots (getKtxSlotKey) are planned: the
        // fallbacks of failed transcodes, whose other slots were checked, and logged, the first time.
        void planImageLevels(const tinygltf::Model &model, GLTFRaw &raw, std::vector<GltfImageWork> &images, const std::unordered_set<uint64_t> *onlySlots)
        {
            for (const tinygltf::Material &material : model.materials)
            {
                TextureUse uses[5];
                const uint32_t useCount = getTextureUses(material, uses);
                for (uint32_t i = 0; i < useCount; ++i)
                {
                    if (uses[i].texture < 0 || uses[i].texture >= static_cast<int>(model.textures.size()))
                        continue;
                    const int basisuSource = getBasisuSource(model, uses[i].texture);
                    if (basisuSource >= 0 && raw.ktxFormats.contains(getKtxSlotKey(basisuSource, uses[i].slot)))
                        continue;
                    if (onlySlots && (basisuSource < 0 || !onlySlots->contains(getKtxSlotKey(basisuSource, uses[i].slot))))
                        continue;
                    const int source = model.textures[uses[i].texture].source;
                    if (source < 0 || source >= static_cast<int>(model.images.size()))
                    {
                        spdlog::error("glTF texture {} has no image RASM can read: its source is {}.", uses[i].texture, source);
                        continue;
                    }
                    const tinygltf::Image &image = model.images[source];
                    if (isKtxImage(image))
                    {
                        spdlog::error("glTF image {} is KTX2, but texture {} names it without KHR_texture_basisu; it is not loaded.", source, uses[i].texture);
                        continue;
                    }
                    const uint64_t key = getImageLevelsKey(source, uses[i].slot);
                    if (raw.imageLevels.contains(key))
                        continue;

                    const std::string name = getImageName(image, source);
                    const unsigned char *bytes = image.image.data();
                    const int size = static_cast<int>(image.image.size());
                    int width = 0, height = 0, channels = 0;
                    if (!stbi_info_from_memory(bytes, size, &width, &height, &channels) || width <= 0 || height <= 0)
                    {
                        spdlog::error("Unsupported glTF image '{}': it is not an image RASM can read.", name);
                        continue;
                    }
                    const auto w = static_cast<uint32_t>(width);
                    const auto h = static_cast<uint32_t>(height);
                    Format format = uses[i].slot == KtxSlot::COLOR ? Format::R8G8B8A8_SRGB : Format::R8G8B8A8_UNORM;
                    // A 16-bit image keeps its bits as data (D36). Color has no 16-bit sRGB format, and 8 bits of sRGB hold it.
                    if (format == Format::R8G8B8A8_UNORM && stbi_is_16_bit_from_memory(bytes, size))
                    {
                        if ((raw.supportedTextureFormats & formatBit(Format::R16G16B16A16_UNORM)) != 0)
                            format = Format::R16G16B16A16_UNORM;
                        else
                            spdlog::info("glTF image '{}' has 16 bits per channel; it is loaded with 8.", name);
                    }
                    auto levels = std::make_shared<TextureRaw>();
                    GltfImageWork &work = findImageWork(images, source, false, name, image.image.size());
                    // The decoded pixels, one set of 8 bits and one of 16, live in the job while it makes the levels.
                    const bool wide = format == Format::R16G16B16A16_UNORM;
                    const bool firstOfKind = std::none_of(work.targets.begin(), work.targets.end(), [wide](const GltfImageTarget &target)
                                                          { return (target.format == Format::R16G16B16A16_UNORM) == wide; });
                    work.targets.push_back({.format = format, .normals = uses[i].slot == KtxSlot::NORMAL, .alphaCutoff = uses[i].slot == KtxSlot::COLOR ? getImageCutoff(model, source) : 0.0f, .levels = levels});
                    work.bytes += getLevelBytes(format, w, h, rhi::getFullMipCount(w, h)) + (firstOfKind ? rhi::getTextureLevelSize(format, w, h) : 0);
                    raw.imageLevels[key] = std::move(levels);
                }
            }
        }

        GLTFRaw importGltf(const std::string &path, bool binary, uint64_t supportedTextureFormats, std::vector<GltfImageWork> &images)
        {
            auto model = std::make_shared<tinygltf::Model>();
            tinygltf::TinyGLTF loader;
            loader.SetImageLoader(loadImage, nullptr);

            std::string err;
            std::string warn;
            const bool ret = binary ? loader.LoadBinaryFromFile(model.get(), &err, &warn, path)
                                    : loader.LoadASCIIFromFile(model.get(), &err, &warn, path);

            if (!warn.empty())
            {
                spdlog::warn("GLTF loader warning: {}", warn);
            }
            if (!err.empty())
            {
                spdlog::error("GLTF loader error: {}", err);
            }
            if (!ret)
            {
                spdlog::error("Failed to load GLTF model: {}", path);
                return {};
            }

            bool supported = true;
            for (const std::string &extension : model->extensionsRequired)
            {
                if (std::find(std::begin(SUPPORTED_EXTENSIONS), std::end(SUPPORTED_EXTENSIONS), extension) == std::end(SUPPORTED_EXTENSIONS))
                {
                    spdlog::error("glTF {} requires the extension {}, which RASM does not support.", path, extension);
                    supported = false;
                }
            }
            if (!supported)
                return {};
            for (const std::string &extension : model->extensionsUsed)
            {
                if (std::find(std::begin(SUPPORTED_EXTENSIONS), std::end(SUPPORTED_EXTENSIONS), extension) == std::end(SUPPORTED_EXTENSIONS))
                    spdlog::debug("glTF {} uses the extension {}, which RASM ignores.", path, extension);
            }

            GLTFRaw raw;
            GltfNodeWalk walk;
            raw.subGltfRaws = processGLTF(*model, walk);
            raw.animation = importAnimations(*model, walk, raw.subGltfRaws);
            // A primitive whose skin did not import draws its bind pose and needs no skin stream. One whose morph targets
            // have no weights, or that nothing places as it is posed, draws its base shape.
            for (SubGLTFRaw &sub : raw.subGltfRaws)
            {
                if (sub.jointCount == 0)
                {
                    sub.objRaw.skin.clear();
                    sub.jointSpheres.clear();
                }
                if (sub.firstWeight < 0 || (sub.jointCount == 0 && sub.animatedNode < 0))
                {
                    sub.objRaw.morphs.clear();
                    sub.objRaw.morphTargetCount = 0;
                    sub.firstWeight = -1;
                }
            }
            // Every accessor has been read. Materials need only the decoded images, so the raw buffers go now (P6).
            model->buffers.clear();
            raw.supportedTextureFormats = supportedTextureFormats;
            planKtxImages(*model, supportedTextureFormats, raw, images);
            planImageLevels(*model, raw, images, nullptr);
            raw.model = std::move(model);
            raw.loaded = true;
            return raw;
        }

        GLTFRaw importObj(const std::string &path)
        {
            tinyobj::attrib_t attrib;
            std::vector<tinyobj::shape_t> shapes;
            std::vector<tinyobj::material_t> materials;

            // tinyobj opens a file name with the ANSI code page, so it gets a stream instead.
            std::ifstream file(pathFromUtf8(path));
            if (!file.is_open() || !tinyobj::LoadObj(&attrib, &shapes, &materials, nullptr, nullptr, &file))
            {
                spdlog::error("Failed to load OBJ model: {}", path);
                return {};
            }
            if (shapes.empty())
            {
                spdlog::error("OBJ model contains no shapes: {}", path);
                return {};
            }

            // Load vertex and index data
            ObjRaw objRaw{};

            for (const auto &shape : shapes)
            {
                for (auto &index : shape.mesh.indices)
                {
                    Vertex v = {};

                    const size_t p = 3 * static_cast<size_t>(index.vertex_index);
                    v.pos = {attrib.vertices[p], attrib.vertices[p + 1], attrib.vertices[p + 2]};
                    if (hasObjAttribute(attrib.normals, index.normal_index, 3))
                    {
                        const size_t n = 3 * static_cast<size_t>(index.normal_index);
                        v.normal = {attrib.normals[n], attrib.normals[n + 1], attrib.normals[n + 2]};
                    }
                    // OBJ puts the UV origin at the image's bottom-left; textures start at the top-left.
                    if (hasObjAttribute(attrib.texcoords, index.texcoord_index, 2))
                    {
                        const size_t t = 2 * static_cast<size_t>(index.texcoord_index);
                        v.uv[0] = {attrib.texcoords[t], 1.0f - attrib.texcoords[t + 1]};
                    }

                    objRaw.vertices.push_back(v);
                    objRaw.indices.push_back(static_cast<uint32_t>(objRaw.indices.size()));
                }
            }

            GLTFRaw raw;
            raw.subGltfRaws.push_back({std::move(objRaw), glm::mat4(1.0f), -1, -1});
            raw.loaded = true;
            return raw;
        }
    }

    // Runs on a worker thread: it must not touch the engine. A glTF's images are only planned (images), so each can be
    // its own job; finishImageWork then completes raw.
    GLTFRaw parseMeshFile(const std::string &path, uint64_t supportedTextureFormats, std::vector<GltfImageWork> &images)
    {
        ZoneScoped;

        const auto extension = path.substr(path.find_last_of('.') + 1);
        if (extension == "gltf" || extension == "glb")
            return importGltf(path, extension == "glb", supportedTextureFormats, images);
        return importObj(path);
    }

    // The whole import on this thread.
    GLTFRaw importMeshFile(const std::string &path, uint64_t supportedTextureFormats)
    {
        std::vector<GltfImageWork> images;
        GLTFRaw raw = parseMeshFile(path, supportedTextureFormats, images);
        if (raw.model)
        {
            for (GltfImageWork &work : images)
                runImageWork(*raw.model, work);
        }
        finishImageWork(raw);
        return raw;
    }

    // Runs on any worker, next to the other images of the model: it reads only its own image's bytes and writes only its
    // own targets, so the levels are the same in whatever order the jobs run.
    void runImageWork(const tinygltf::Model &model, GltfImageWork &work)
    {
        ZoneScoped;

        const tinygltf::Image &image = model.images[work.source];
        if (work.ktx)
        {
            for (GltfImageTarget &target : work.targets)
            {
                std::string error;
                if (!decodeKtx(image.image.data(), image.image.size(), target.format, *target.levels, error))
                {
                    spdlog::error("Failed to decode KTX2 image {}: {}", work.name, error);
                    *target.levels = {};
                }
            }
            return;
        }

        // Always 4 channels: gray becomes (g, g, g, 1), gray and alpha (g, g, g, a), RGB gets alpha 1. The targets share one
        // decode for each kind of texel, 8 or 16 bits.
        const unsigned char *bytes = image.image.data();
        const int size = static_cast<int>(image.image.size());
        int width = 0, height = 0, channels = 0;
        void *rgba8 = nullptr;
        void *rgba16 = nullptr;
        for (GltfImageTarget &target : work.targets)
        {
            const bool wide = target.format == Format::R16G16B16A16_UNORM;
            if (wide && !rgba16)
                rgba16 = stbi_load_16_from_memory(bytes, size, &width, &height, &channels, 4);
            else if (!wide && !rgba8)
                rgba8 = stbi_load_from_memory(bytes, size, &width, &height, &channels, 4);
            const void *pixels = wide ? rgba16 : rgba8;
            if (!pixels)
            {
                spdlog::error("Failed to decode glTF image '{}'.", work.name);
                continue;
            }
            const auto w = static_cast<uint32_t>(width);
            const auto h = static_cast<uint32_t>(height);
            if (!rhi::buildTextureLevels(pixels, w, h, target.format, target.normals, rhi::getFullMipCount(w, h), *target.levels, target.alphaCutoff))
            {
                spdlog::error("Failed to make the mips of glTF image '{}'.", work.name);
                *target.levels = {};
            }
        }
        stbi_image_free(rgba8);
        stbi_image_free(rgba16);
    }

    // Runs once every image job of the model is done. A KTX2 image that failed gives its slots back to the texture's own
    // source (a PNG or JPEG fallback), whose levels are made here; levels that failed are taken out. Then the file bytes
    // go, like the glTF buffers (P6).
    void finishImageWork(GLTFRaw &raw)
    {
        ZoneScoped;

        if (!raw.model)
            return;
        tinygltf::Model &model = *raw.model;
        std::unordered_set<uint64_t> failedSlots;
        for (auto it = raw.ktxFormats.begin(); it != raw.ktxFormats.end();)
        {
            const auto levels = raw.ktxImages.find(getKtxImageKey(static_cast<int>(it->first >> 3), it->second));
            if (levels == raw.ktxImages.end() || levels->second->levelSizes.empty())
            {
                failedSlots.insert(it->first);
                it = raw.ktxFormats.erase(it);
            }
            else
                ++it;
        }
        std::erase_if(raw.ktxImages, [](const std::pair<const uint64_t, std::shared_ptr<const TextureRaw>> &entry)
                      { return entry.second->levelSizes.empty(); });
        if (!failedSlots.empty())
        {
            std::vector<GltfImageWork> fallbacks;
            planImageLevels(model, raw, fallbacks, &failedSlots);
            for (GltfImageWork &work : fallbacks)
                runImageWork(model, work);
        }
        std::erase_if(raw.imageLevels, [](const std::pair<const uint64_t, std::shared_ptr<const TextureRaw>> &entry)
                      { return entry.second->levelSizes.empty(); });

        for (tinygltf::Image &image : model.images)
            std::vector<unsigned char>().swap(image.image);
    }

    uint64_t getKtxSlotKey(int image, KtxSlot slot)
    {
        return (static_cast<uint64_t>(image) << 3) | static_cast<uint64_t>(slot);
    }

    uint64_t getKtxImageKey(int image, Format format)
    {
        return (static_cast<uint64_t>(image) << 8) | static_cast<uint64_t>(format);
    }

    // Occlusion and metallic-roughness read the same plain levels.
    uint64_t getImageLevelsKey(int image, KtxSlot slot)
    {
        return getKtxSlotKey(image, slot == KtxSlot::OCCLUSION ? KtxSlot::DATA : slot);
    }

    // Of two materials with other cutoffs, the first counts.
    float getImageCutoff(const tinygltf::Model &model, int image)
    {
        float cutoff = 0.0f;
        for (const tinygltf::Material &material : model.materials)
        {
            const int texture = material.pbrMetallicRoughness.baseColorTexture.index;
            if (texture < 0 || texture >= static_cast<int>(model.textures.size()) || model.textures[texture].source != image)
                continue;
            if (material.alphaMode == "BLEND")
                return 0.0f;
            // The material's own alpha is multiplied in before the test.
            const std::vector<double> &factor = material.pbrMetallicRoughness.baseColorFactor;
            const double alpha = factor.size() == 4 ? factor[3] : 1.0;
            if (material.alphaMode == "MASK" && cutoff == 0.0f && alpha > 0.0)
                cutoff = static_cast<float>(material.alphaCutoff / alpha);
        }
        return cutoff;
    }

    int getBasisuSource(const tinygltf::Model &model, int textureIndex)
    {
        if (textureIndex < 0 || textureIndex >= static_cast<int>(model.textures.size()))
            return -1;
        const auto it = model.textures[textureIndex].extensions.find("KHR_texture_basisu");
        if (it == model.textures[textureIndex].extensions.end() || !it->second.Get("source").IsInt())
            return -1;
        const int source = it->second.Get("source").GetNumberAsInt();
        return source >= 0 && source < static_cast<int>(model.images.size()) ? source : -1;
    }
}
