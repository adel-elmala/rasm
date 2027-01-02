#include "renderer/shaderCompiler.h"
#include "core/workerPool.h"
#include "rasm/types.h"
#include "platform/paths.h"
#include "renderer/shaderCache.h"
#include "renderer/shaderPack.h"
#include "renderer/slangCompiler.h"
#include "renderer/uberMaterialTypes.h"

#include "spdlog/spdlog.h"
#include "tracy/Tracy.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <filesystem>
#include <unordered_map>

namespace rasm
{
    namespace
    {
        struct FieldOffset
        {
            const char *name;
            size_t offset;
        };

        // A new layout of the key or of the files, or new compile options in slangCompiler.cpp: every entry of the
        // disk caches and of the shader packs misses.
        constexpr uint32_t SHADER_CACHE_KEY_VERSION = 2;
    }

    namespace
    {
        std::string loadFileToString(const std::string &filePath)
        {
            std::ifstream file(filePath);
            if (!file.is_open())
            {
                spdlog::error("Failed to open file: {}", filePath);
                return "";
            }

            std::stringstream buffer;
            buffer << file.rdbuf();
            return buffer.str();
        }

        const StructMember *findMember(const StructLayout *layout, const char *name)
        {
            if (!layout)
                return nullptr;
            for (const StructMember &member : layout->members)
                if (member.name == name)
                    return &member;
            return nullptr;
        }

        // The struct a field holds, looking through a pointer or an array.
        const StructLayout *fieldStruct(const StructLayouts &layouts, const StructLayout *structLayout, const char *name)
        {
            const StructMember *member = findMember(structLayout, name);
            if (!member)
                return nullptr;
            const auto found = layouts.find(member->structName);
            return found != layouts.end() ? &found->second : nullptr;
        }

        bool validateStruct(const StructLayout *structLayout, const char *name, size_t expectedSize, const std::vector<FieldOffset> &expectedFields)
        {
            if (!structLayout)
            {
                spdlog::error("Struct {} not found in shader program.", name);
                return false;
            }

            bool valid = true;

            if (structLayout->size != expectedSize)
            {
                spdlog::error("Size mismatch for {}: C++ {}, shader {}", name, expectedSize, structLayout->size);
                valid = false;
            }

            for (const auto &expected : expectedFields)
            {
                const StructMember *member = findMember(structLayout, expected.name);
                if (!member)
                {
                    spdlog::error("Field {}.{} not found in shader program.", name, expected.name);
                    valid = false;
                    continue;
                }

                if (member->offset != expected.offset)
                {
                    spdlog::error("Offset mismatch for {}.{}: C++ {}, shader {}", name, expected.name, expected.offset, member->offset);
                    valid = false;
                }
            }

            return valid;
        }

        // Text without its carriage returns: a file checked out with CRLF line ends (Windows) and one with LF give one key,
        // and so do a source read in text mode and in binary mode. Slang makes the same SPIR-V from both.
        void hashText(CacheKey &key, const std::string &text)
        {
            if (text.find('\r') == std::string::npos)
            {
                hashString(key, text);
                return;
            }
            std::string lines = text;
            lines.erase(std::remove(lines.begin(), lines.end(), '\r'), lines.end());
            hashString(key, lines);
        }

        // Every file of the folder, by its path in the folder and its text, in path order. The shaders include these
        // files, so an edit of any of them gives every shader a new key.
        bool hashFolder(CacheKey &key, const std::filesystem::path &folder)
        {
            std::error_code error;
            std::vector<std::filesystem::path> files;
            // increment with an error code: a file removed while the folder is read must not throw.
            for (auto it = std::filesystem::recursive_directory_iterator(folder, error); !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error))
            {
                std::error_code fileError;
                if (it->is_regular_file(fileError))
                    files.push_back(it->path());
            }
            if (error)
                return false;
            std::sort(files.begin(), files.end());
            for (const auto &file : files)
            {
                std::ifstream stream(file, std::ios::binary);
                if (!stream)
                    return false;
                const std::string bytes((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
                hashString(key, pathToUtf8(file.lexically_relative(folder)));
                hashText(key, bytes);
            }
            return true;
        }

        bool validateInstanceTransform(const StructLayout *transform)
        {
            return validateStruct(transform, "InstanceTransform", sizeof(gfx::InstanceTransform),
                                  {{"world", offsetof(gfx::InstanceTransform, world)},
                                   {"translationLow", offsetof(gfx::InstanceTransform, translationLow)},
                                   {"normalMatrix", offsetof(gfx::InstanceTransform, normalMatrix)},
                                   {"previousWorld", offsetof(gfx::InstanceTransform, previousWorld)},
                                   {"boundsCenter", offsetof(gfx::InstanceTransform, boundsCenter)},
                                   {"boundsRadius", offsetof(gfx::InstanceTransform, boundsRadius)},
                                   {"skinnedVertex", offsetof(gfx::InstanceTransform, skinnedVertex)},
                                   {"skinnedMotion", offsetof(gfx::InstanceTransform, skinnedMotion)}});
        }

        bool validateGeometryData(const StructLayout *geometry)
        {
            return validateStruct(geometry, "GeometryData", sizeof(gfx::GeometryData),
                                  {{"vertexOffset", offsetof(gfx::GeometryData, vertexOffset)},
                                   {"boundsCenter", offsetof(gfx::GeometryData, boundsCenter)},
                                   {"boundsRadius", offsetof(gfx::GeometryData, boundsRadius)},
                                   {"lodCount", offsetof(gfx::GeometryData, lodCount)},
                                   {"lods", offsetof(gfx::GeometryData, lods)},
                                   {"colorOffset", offsetof(gfx::GeometryData, colorOffset)},
                                   {"skinOffset", offsetof(gfx::GeometryData, skinOffset)},
                                   {"morphOffset", offsetof(gfx::GeometryData, morphOffset)},
                                   {"morphTargetCount", offsetof(gfx::GeometryData, morphTargetCount)}});
        }

        // The Animate and Skin passes: pc -> frame -> the table, the mesh data in the pool, the transforms and the
        // geometry pool.
        bool validateAnimationStructs(const StructLayouts &layouts, const StructLayout *pushConstants)
        {
            auto frame = fieldStruct(layouts, pushConstants, "frame");
            auto entity = fieldStruct(layouts, frame, "entities");
            auto mesh = fieldStruct(layouts, entity, "mesh");
            bool valid = validateStruct(pushConstants, "AnimatePushConstants", sizeof(gfx::AnimatePushConstants),
                                        {{"frame", offsetof(gfx::AnimatePushConstants, frame)},
                                         {"zero", offsetof(gfx::AnimatePushConstants, zero)},
                                         {"padding", offsetof(gfx::AnimatePushConstants, padding)}});
            valid &= validateStruct(frame, "AnimationFrame", sizeof(gfx::AnimationFrame),
                                    {{"entities", offsetof(gfx::AnimationFrame, entities)},
                                     {"transforms", offsetof(gfx::AnimationFrame, transforms)},
                                     {"previousTransforms", offsetof(gfx::AnimationFrame, previousTransforms)},
                                     {"pose", offsetof(gfx::AnimationFrame, pose)},
                                     {"clock", offsetof(gfx::AnimationFrame, clock)},
                                     {"sync", offsetof(gfx::AnimationFrame, sync)},
                                     {"entityCount", offsetof(gfx::AnimationFrame, entityCount)},
                                     {"previousSync", offsetof(gfx::AnimationFrame, previousSync)},
                                     {"joints", offsetof(gfx::AnimationFrame, joints)},
                                     {"vertices", offsetof(gfx::AnimationFrame, vertices)},
                                     {"skins", offsetof(gfx::AnimationFrame, skins)},
                                     {"geometry", offsetof(gfx::AnimationFrame, geometry)},
                                     {"skinnedVertices", offsetof(gfx::AnimationFrame, skinnedVertices)},
                                     {"weights", offsetof(gfx::AnimationFrame, weights)},
                                     {"weightOverrides", offsetof(gfx::AnimationFrame, weightOverrides)},
                                     {"morphs", offsetof(gfx::AnimationFrame, morphs)},
                                     {"blends", offsetof(gfx::AnimationFrame, blends)},
                                     {"blendCount", offsetof(gfx::AnimationFrame, blendCount)},
                                     {"attachmentCount", offsetof(gfx::AnimationFrame, attachmentCount)},
                                     {"attachments", offsetof(gfx::AnimationFrame, attachments)}});
            valid &= validateStruct(fieldStruct(layouts, frame, "attachments"), "AnimationAttachmentData", sizeof(gfx::AnimationAttachmentData),
                                    {{"local", offsetof(gfx::AnimationAttachmentData, local)},
                                     {"parentRow", offsetof(gfx::AnimationAttachmentData, parentRow)},
                                     {"node", offsetof(gfx::AnimationAttachmentData, node)},
                                     {"transformRow", offsetof(gfx::AnimationAttachmentData, transformRow)},
                                     {"resetSync", offsetof(gfx::AnimationAttachmentData, resetSync)}});
            valid &= validateStruct(entity, "AnimatedEntity", sizeof(gfx::AnimatedEntity),
                                    {{"entity", offsetof(gfx::AnimatedEntity, entity)},
                                     {"translationLow", offsetof(gfx::AnimatedEntity, translationLow)},
                                     {"rowPadding", offsetof(gfx::AnimatedEntity, rowPadding)},
                                     {"mesh", offsetof(gfx::AnimatedEntity, mesh)},
                                     {"phase", offsetof(gfx::AnimatedEntity, phase)},
                                     {"speed", offsetof(gfx::AnimatedEntity, speed)},
                                     {"duration", offsetof(gfx::AnimatedEntity, duration)},
                                     {"clip", offsetof(gfx::AnimatedEntity, clip)},
                                     {"loop", offsetof(gfx::AnimatedEntity, loop)},
                                     {"firstTransform", offsetof(gfx::AnimatedEntity, firstTransform)},
                                     {"firstNode", offsetof(gfx::AnimatedEntity, firstNode)},
                                     {"resetSync", offsetof(gfx::AnimatedEntity, resetSync)},
                                     {"firstJoint", offsetof(gfx::AnimatedEntity, firstJoint)},
                                     {"firstSkinnedVertex", offsetof(gfx::AnimatedEntity, firstSkinnedVertex)},
                                     {"firstWeight", offsetof(gfx::AnimatedEntity, firstWeight)},
                                     {"padding", offsetof(gfx::AnimatedEntity, padding)}});
            auto blend = fieldStruct(layouts, frame, "blends");
            valid &= validateStruct(blend, "AnimationBlendData", sizeof(gfx::AnimationBlendData),
                                    {{"entityRow", offsetof(gfx::AnimationBlendData, entityRow)},
                                     {"trackCount", offsetof(gfx::AnimationBlendData, trackCount)},
                                     {"rootNode", offsetof(gfx::AnimationBlendData, rootNode)},
                                     {"rootUp", offsetof(gfx::AnimationBlendData, rootUp)},
                                     {"layers", offsetof(gfx::AnimationBlendData, layers)},
                                     {"tracks", offsetof(gfx::AnimationBlendData, tracks)}});
            valid &= validateStruct(fieldStruct(layouts, blend, "layers"), "AnimationLayerData", sizeof(gfx::AnimationLayerData),
                                    {{"weightFrom", offsetof(gfx::AnimationLayerData, weightFrom)},
                                     {"weightTo", offsetof(gfx::AnimationLayerData, weightTo)},
                                     {"fadeStart", offsetof(gfx::AnimationLayerData, fadeStart)},
                                     {"fadeEnd", offsetof(gfx::AnimationLayerData, fadeEnd)},
                                     {"maskNode", offsetof(gfx::AnimationLayerData, maskNode)},
                                     {"blend", offsetof(gfx::AnimationLayerData, blend)}});
            valid &= validateStruct(fieldStruct(layouts, blend, "tracks"), "AnimationTrackData", sizeof(gfx::AnimationTrackData),
                                    {{"clip", offsetof(gfx::AnimationTrackData, clip)},
                                     {"loop", offsetof(gfx::AnimationTrackData, loop)},
                                     {"layer", offsetof(gfx::AnimationTrackData, layer)},
                                     {"phase", offsetof(gfx::AnimationTrackData, phase)},
                                     {"speed", offsetof(gfx::AnimationTrackData, speed)},
                                     {"duration", offsetof(gfx::AnimationTrackData, duration)},
                                     {"weightFrom", offsetof(gfx::AnimationTrackData, weightFrom)},
                                     {"weightTo", offsetof(gfx::AnimationTrackData, weightTo)},
                                     {"fadeStart", offsetof(gfx::AnimationTrackData, fadeStart)},
                                     {"fadeEnd", offsetof(gfx::AnimationTrackData, fadeEnd)},
                                     {"endClock", offsetof(gfx::AnimationTrackData, endClock)},
                                     {"endFade", offsetof(gfx::AnimationTrackData, endFade)}});
            valid &= validateStruct(mesh, "AnimationMeshData", sizeof(gfx::AnimationMeshData),
                                    {{"nodes", offsetof(gfx::AnimationMeshData, nodes)},
                                     {"samplers", offsetof(gfx::AnimationMeshData, samplers)},
                                     {"channels", offsetof(gfx::AnimationMeshData, channels)},
                                     {"subMeshes", offsetof(gfx::AnimationMeshData, subMeshes)},
                                     {"keys", offsetof(gfx::AnimationMeshData, keys)},
                                     {"joints", offsetof(gfx::AnimationMeshData, joints)},
                                     {"jointSpheres", offsetof(gfx::AnimationMeshData, jointSpheres)},
                                     {"weights", offsetof(gfx::AnimationMeshData, weights)},
                                     {"morphRadii", offsetof(gfx::AnimationMeshData, morphRadii)},
                                     {"nodeCount", offsetof(gfx::AnimationMeshData, nodeCount)},
                                     {"subMeshCount", offsetof(gfx::AnimationMeshData, subMeshCount)},
                                     {"jointCount", offsetof(gfx::AnimationMeshData, jointCount)},
                                     {"skinnedVertexCount", offsetof(gfx::AnimationMeshData, skinnedVertexCount)},
                                     {"weightCount", offsetof(gfx::AnimationMeshData, weightCount)},
                                     {"padding", offsetof(gfx::AnimationMeshData, padding)}});
            valid &= validateStruct(fieldStruct(layouts, mesh, "subMeshes"), "AnimationSubMeshData", sizeof(gfx::AnimationSubMeshData),
                                    {{"node", offsetof(gfx::AnimationSubMeshData, node)},
                                     {"jointCount", offsetof(gfx::AnimationSubMeshData, jointCount)},
                                     {"firstJoint", offsetof(gfx::AnimationSubMeshData, firstJoint)},
                                     {"firstSphere", offsetof(gfx::AnimationSubMeshData, firstSphere)},
                                     {"geometryIndex", offsetof(gfx::AnimationSubMeshData, geometryIndex)},
                                     {"vertexCount", offsetof(gfx::AnimationSubMeshData, vertexCount)},
                                     {"firstSkinnedVertex", offsetof(gfx::AnimationSubMeshData, firstSkinnedVertex)},
                                     {"firstWeight", offsetof(gfx::AnimationSubMeshData, firstWeight)},
                                     {"firstMorphRadius", offsetof(gfx::AnimationSubMeshData, firstMorphRadius)}});
            valid &= validateStruct(fieldStruct(layouts, mesh, "joints"), "AnimationJointData", sizeof(gfx::AnimationJointData),
                                    {{"inverseBind", offsetof(gfx::AnimationJointData, inverseBind)},
                                     {"node", offsetof(gfx::AnimationJointData, node)}});
            valid &= validateStruct(fieldStruct(layouts, frame, "skins"), "SkinVertex", sizeof(gfx::SkinVertex),
                                    {{"joints", offsetof(gfx::SkinVertex, joints)},
                                     {"weights", offsetof(gfx::SkinVertex, weights)}});
            valid &= validateStruct(fieldStruct(layouts, frame, "morphs"), "MorphDelta", sizeof(gfx::MorphDelta),
                                    {{"position", offsetof(gfx::MorphDelta, position)},
                                     {"normalTangent", offsetof(gfx::MorphDelta, normalTangent)}});
            valid &= validateGeometryData(fieldStruct(layouts, frame, "geometry"));
            valid &= validateStruct(fieldStruct(layouts, mesh, "nodes"), "AnimationNodeData", sizeof(gfx::AnimationNodeData),
                                    {{"rest", offsetof(gfx::AnimationNodeData, rest)},
                                     {"translation", offsetof(gfx::AnimationNodeData, translation)},
                                     {"parent", offsetof(gfx::AnimationNodeData, parent)},
                                     {"rotation", offsetof(gfx::AnimationNodeData, rotation)},
                                     {"scale", offsetof(gfx::AnimationNodeData, scale)},
                                     {"padding", offsetof(gfx::AnimationNodeData, padding)}});
            valid &= validateStruct(fieldStruct(layouts, mesh, "samplers"), "AnimationSamplerData", sizeof(gfx::AnimationSamplerData),
                                    {{"firstTime", offsetof(gfx::AnimationSamplerData, firstTime)},
                                     {"firstValue", offsetof(gfx::AnimationSamplerData, firstValue)},
                                     {"keyCount", offsetof(gfx::AnimationSamplerData, keyCount)},
                                     {"interpolation", offsetof(gfx::AnimationSamplerData, interpolation)}});
            valid &= validateInstanceTransform(fieldStruct(layouts, frame, "transforms"));
            return valid;
        }

        // The particle passes: pc -> view -> the frame, its tables and the pool (shaders/lib/particleTypes.slang).
        bool validateParticleStructs(const StructLayouts &layouts, const StructLayout *pushConstants)
        {
            auto view = fieldStruct(layouts, pushConstants, "view");
            auto frame = fieldStruct(layouts, view, "frame");
            auto emitter = fieldStruct(layouts, frame, "emitters");
            bool valid = validateStruct(pushConstants, "ParticlePushConstants", sizeof(gfx::ParticlePushConstants),
                                        {{"view", offsetof(gfx::ParticlePushConstants, view)},
                                         {"argument", offsetof(gfx::ParticlePushConstants, argument)},
                                         {"zero", offsetof(gfx::ParticlePushConstants, zero)}});
            valid &= validateStruct(view, "ParticleView", sizeof(gfx::ParticleView),
                                    {{"scene", offsetof(gfx::ParticleView, scene)},
                                     {"frame", offsetof(gfx::ParticleView, frame)},
                                     {"draws", offsetof(gfx::ParticleView, draws)},
                                     {"groupCounts", offsetof(gfx::ParticleView, groupCounts)},
                                     {"groupPlaces", offsetof(gfx::ParticleView, groupPlaces)},
                                     {"entries", offsetof(gfx::ParticleView, entries)},
                                     {"sortKeys", offsetof(gfx::ParticleView, sortKeys)},
                                     {"depth", offsetof(gfx::ParticleView, depth)},
                                     {"listFirst", offsetof(gfx::ParticleView, listFirst)},
                                     {"sortCapacity", offsetof(gfx::ParticleView, sortCapacity)},
                                     {"depthWidth", offsetof(gfx::ParticleView, depthWidth)},
                                     {"depthHeight", offsetof(gfx::ParticleView, depthHeight)},
                                     {"groupCount", offsetof(gfx::ParticleView, groupCount)},
                                     {"sceneIndex", offsetof(gfx::ParticleView, sceneIndex)}});
            valid &= validateStruct(frame, "ParticleFrame", sizeof(gfx::ParticleFrame),
                                    {{"emitters", offsetof(gfx::ParticleFrame, emitters)},
                                     {"emitterFrames", offsetof(gfx::ParticleFrame, emitterFrames)},
                                     {"groups", offsetof(gfx::ParticleFrame, groups)},
                                     {"particles", offsetof(gfx::ParticleFrame, particles)},
                                     {"previousParticles", offsetof(gfx::ParticleFrame, previousParticles)},
                                     {"bounds", offsetof(gfx::ParticleFrame, bounds)},
                                     {"groupCount", offsetof(gfx::ParticleFrame, groupCount)},
                                     {"zero", offsetof(gfx::ParticleFrame, zero)}});
            valid &= validateStruct(fieldStruct(layouts, frame, "groups"), "ParticleGroup", sizeof(gfx::ParticleGroup),
                                    {{"emitter", offsetof(gfx::ParticleGroup, emitter)},
                                     {"first", offsetof(gfx::ParticleGroup, first)}});
            valid &= validateStruct(fieldStruct(layouts, frame, "particles"), "ParticleData", sizeof(gfx::ParticleData),
                                    {{"position", offsetof(gfx::ParticleData, position)},
                                     {"index", offsetof(gfx::ParticleData, index)},
                                     {"velocity", offsetof(gfx::ParticleData, velocity)},
                                     {"age", offsetof(gfx::ParticleData, age)}});
            valid &= validateStruct(fieldStruct(layouts, frame, "bounds"), "ParticleBounds", sizeof(gfx::ParticleBounds),
                                    {{"min", offsetof(gfx::ParticleBounds, min)},
                                     {"max", offsetof(gfx::ParticleBounds, max)}});
            valid &= validateStruct(emitter, "ParticleEmitterData", sizeof(gfx::ParticleEmitterData),
                                    {{"first", offsetof(gfx::ParticleEmitterData, first)},
                                     {"capacity", offsetof(gfx::ParticleEmitterData, capacity)},
                                     {"seed", offsetof(gfx::ParticleEmitterData, seed)},
                                     {"flags", offsetof(gfx::ParticleEmitterData, flags)},
                                     {"shapeSize", offsetof(gfx::ParticleEmitterData, shapeSize)},
                                     {"coneAngle", offsetof(gfx::ParticleEmitterData, coneAngle)},
                                     {"speed", offsetof(gfx::ParticleEmitterData, speed)},
                                     {"lifetime", offsetof(gfx::ParticleEmitterData, lifetime)},
                                     {"size", offsetof(gfx::ParticleEmitterData, size)},
                                     {"spin", offsetof(gfx::ParticleEmitterData, spin)},
                                     {"gravity", offsetof(gfx::ParticleEmitterData, gravity)},
                                     {"drag", offsetof(gfx::ParticleEmitterData, drag)},
                                     {"noiseStrength", offsetof(gfx::ParticleEmitterData, noiseStrength)},
                                     {"noiseScale", offsetof(gfx::ParticleEmitterData, noiseScale)},
                                     {"noiseSpeed", offsetof(gfx::ParticleEmitterData, noiseSpeed)},
                                     {"bounce", offsetof(gfx::ParticleEmitterData, bounce)},
                                     {"inheritVelocity", offsetof(gfx::ParticleEmitterData, inheritVelocity)},
                                     {"stretch", offsetof(gfx::ParticleEmitterData, stretch)},
                                     {"softness", offsetof(gfx::ParticleEmitterData, softness)},
                                     {"intensity", offsetof(gfx::ParticleEmitterData, intensity)},
                                     {"texture", offsetof(gfx::ParticleEmitterData, texture)},
                                     {"flipbook", offsetof(gfx::ParticleEmitterData, flipbook)},
                                     {"flipbookFps", offsetof(gfx::ParticleEmitterData, flipbookFps)},
                                     {"triangleCount", offsetof(gfx::ParticleEmitterData, triangleCount)},
                                     {"triangles", offsetof(gfx::ParticleEmitterData, triangles)},
                                     {"colors", offsetof(gfx::ParticleEmitterData, colors)},
                                     {"sizes", offsetof(gfx::ParticleEmitterData, sizes)}});
            valid &= validateStruct(fieldStruct(layouts, emitter, "triangles"), "ParticleTriangle", sizeof(gfx::ParticleTriangle),
                                    {{"corners", offsetof(gfx::ParticleTriangle, corners)},
                                     {"probability", offsetof(gfx::ParticleTriangle, probability)},
                                     {"alias", offsetof(gfx::ParticleTriangle, alias)},
                                     {"padding", offsetof(gfx::ParticleTriangle, padding)}});
            valid &= validateStruct(fieldStruct(layouts, frame, "emitterFrames"), "ParticleEmitterFrame", sizeof(gfx::ParticleEmitterFrame),
                                    {{"anchorHigh", offsetof(gfx::ParticleEmitterFrame, anchorHigh)},
                                     {"anchorLow", offsetof(gfx::ParticleEmitterFrame, anchorLow)},
                                     {"shift", offsetof(gfx::ParticleEmitterFrame, shift)},
                                     {"previousPosition", offsetof(gfx::ParticleEmitterFrame, previousPosition)},
                                     {"position", offsetof(gfx::ParticleEmitterFrame, position)},
                                     {"previousOrientation", offsetof(gfx::ParticleEmitterFrame, previousOrientation)},
                                     {"orientation", offsetof(gfx::ParticleEmitterFrame, orientation)},
                                     {"scale", offsetof(gfx::ParticleEmitterFrame, scale)},
                                     {"velocity", offsetof(gfx::ParticleEmitterFrame, velocity)},
                                     {"spawnFirst", offsetof(gfx::ParticleEmitterFrame, spawnFirst)},
                                     {"spawnSlot", offsetof(gfx::ParticleEmitterFrame, spawnSlot)},
                                     {"written", offsetof(gfx::ParticleEmitterFrame, written)},
                                     {"rateCount", offsetof(gfx::ParticleEmitterFrame, rateCount)},
                                     {"rateAge", offsetof(gfx::ParticleEmitterFrame, rateAge)},
                                     {"rateSpacing", offsetof(gfx::ParticleEmitterFrame, rateSpacing)},
                                     {"dt", offsetof(gfx::ParticleEmitterFrame, dt)},
                                     {"time", offsetof(gfx::ParticleEmitterFrame, time)},
                                     {"burstCounts", offsetof(gfx::ParticleEmitterFrame, burstCounts)},
                                     {"burstAges", offsetof(gfx::ParticleEmitterFrame, burstAges)},
                                     {"depthViewProjection", offsetof(gfx::ParticleEmitterFrame, depthViewProjection)},
                                     {"depthInverse", offsetof(gfx::ParticleEmitterFrame, depthInverse)},
                                     {"depthViewRow", offsetof(gfx::ParticleEmitterFrame, depthViewRow)},
                                     {"depthAnchor", offsetof(gfx::ParticleEmitterFrame, depthAnchor)},
                                     {"depthWidth", offsetof(gfx::ParticleEmitterFrame, depthWidth)},
                                     {"depthHeight", offsetof(gfx::ParticleEmitterFrame, depthHeight)},
                                     {"depth", offsetof(gfx::ParticleEmitterFrame, depth)}});
            return valid;
        }

        // pushConstants names the struct of the program's pc, and layouts has every struct pc reaches, as Slang laid them
        // out (collectStructLayouts), from this compile or from the cache.
        bool validateRasmStructs(const std::string &pcName, const StructLayouts &layouts)
        {
            const auto found = layouts.find(pcName);
            const StructLayout *pushConstants = found != layouts.end() ? &found->second : nullptr;

            // The tone-map pass, the MSAA resolve, TAA, the bloom passes, the environment's and the sky's bake, the UI pass and the Inspect
            // pass have their own push constants.
            if (pcName == "ToneMapPushConstants")
            {
                return validateStruct(pushConstants, "ToneMapPushConstants", sizeof(gfx::ToneMapPushConstants),
                                      {{"source", offsetof(gfx::ToneMapPushConstants, source)},
                                       {"exposure", offsetof(gfx::ToneMapPushConstants, exposure)},
                                       {"bloom", offsetof(gfx::ToneMapPushConstants, bloom)},
                                       {"bloomStrength", offsetof(gfx::ToneMapPushConstants, bloomStrength)}});
            }
            if (pcName == "ResolvePushConstants")
            {
                return validateStruct(pushConstants, "ResolvePushConstants", sizeof(gfx::ResolvePushConstants),
                                      {{"source", offsetof(gfx::ResolvePushConstants, source)},
                                       {"target", offsetof(gfx::ResolvePushConstants, target)},
                                       {"samples", offsetof(gfx::ResolvePushConstants, samples)},
                                       {"exposure", offsetof(gfx::ResolvePushConstants, exposure)}});
            }
            if (pcName == "TaaPushConstants")
            {
                return validateStruct(pushConstants, "TaaPushConstants", sizeof(gfx::TaaPushConstants),
                                      {{"colorAndMotion", offsetof(gfx::TaaPushConstants, colorAndMotion)},
                                       {"depthAndTarget", offsetof(gfx::TaaPushConstants, depthAndTarget)},
                                       {"history", offsetof(gfx::TaaPushConstants, history)},
                                       {"exposure", offsetof(gfx::TaaPushConstants, exposure)}});
            }
            if (pcName == "MeterPushConstants")
            {
                return validateStruct(pushConstants, "MeterPushConstants", sizeof(gfx::MeterPushConstants),
                                      {{"tiles", offsetof(gfx::MeterPushConstants, tiles)},
                                       {"source", offsetof(gfx::MeterPushConstants, source)},
                                       {"padding", offsetof(gfx::MeterPushConstants, padding)}});
            }
            if (pcName == "BloomPushConstants")
            {
                return validateStruct(pushConstants, "BloomPushConstants", sizeof(gfx::BloomPushConstants),
                                      {{"source", offsetof(gfx::BloomPushConstants, source)},
                                       {"target", offsetof(gfx::BloomPushConstants, target)},
                                       {"base", offsetof(gfx::BloomPushConstants, base)},
                                       {"scale", offsetof(gfx::BloomPushConstants, scale)}});
            }
            if (pcName == "UiPushConstants")
            {
                return validateStruct(pushConstants, "UiPushConstants", sizeof(gfx::UiPushConstants),
                                      {{"vertices", offsetof(gfx::UiPushConstants, vertices)},
                                       {"texture", offsetof(gfx::UiPushConstants, texture)},
                                       {"displaySize", offsetof(gfx::UiPushConstants, displaySize)}});
            }
            if (pcName == "InspectPushConstants")
            {
                bool valid = validateStruct(pushConstants, "InspectPushConstants", sizeof(gfx::InspectPushConstants),
                                            {{"params", offsetof(gfx::InspectPushConstants, params)},
                                             {"padding", offsetof(gfx::InspectPushConstants, padding)}});
                return validateStruct(fieldStruct(layouts, pushConstants, "params"), "InspectParams", sizeof(gfx::InspectParams),
                                      {{"scene", offsetof(gfx::InspectParams, scene)},
                                       {"mode", offsetof(gfx::InspectParams, mode)},
                                       {"source", offsetof(gfx::InspectParams, source)},
                                       {"target", offsetof(gfx::InspectParams, target)},
                                       {"flags", offsetof(gfx::InspectParams, flags)},
                                       {"channel", offsetof(gfx::InspectParams, channel)},
                                       {"face", offsetof(gfx::InspectParams, face)},
                                       {"level", offsetof(gfx::InspectParams, level)},
                                       {"sample", offsetof(gfx::InspectParams, sample)},
                                       {"sourceWidth", offsetof(gfx::InspectParams, sourceWidth)},
                                       {"sourceHeight", offsetof(gfx::InspectParams, sourceHeight)},
                                       {"width", offsetof(gfx::InspectParams, width)},
                                       {"height", offsetof(gfx::InspectParams, height)},
                                       {"exposure", offsetof(gfx::InspectParams, exposure)},
                                       {"depthRange", offsetof(gfx::InspectParams, depthRange)}}) &&
                       valid;
            }
            if (pcName == "ExportPushConstants")
            {
                bool valid = validateStruct(pushConstants, "ExportPushConstants", sizeof(gfx::ExportPushConstants),
                                            {{"params", offsetof(gfx::ExportPushConstants, params)},
                                             {"padding", offsetof(gfx::ExportPushConstants, padding)}});
                return validateStruct(fieldStruct(layouts, pushConstants, "params"), "ExportParams", sizeof(gfx::ExportParams),
                                      {{"accumPtr", offsetof(gfx::ExportParams, accumPtr)},
                                       {"outputPtr", offsetof(gfx::ExportParams, outputPtr)},
                                       {"source", offsetof(gfx::ExportParams, source)},
                                       {"bloom", offsetof(gfx::ExportParams, bloom)},
                                       {"exposure", offsetof(gfx::ExportParams, exposure)},
                                       {"bloomStrength", offsetof(gfx::ExportParams, bloomStrength)},
                                       {"offsetX", offsetof(gfx::ExportParams, offsetX)},
                                       {"offsetY", offsetof(gfx::ExportParams, offsetY)},
                                       {"width", offsetof(gfx::ExportParams, width)},
                                       {"height", offsetof(gfx::ExportParams, height)},
                                       {"weight", offsetof(gfx::ExportParams, weight)},
                                       {"flags", offsetof(gfx::ExportParams, flags)},
                                       {"output", offsetof(gfx::ExportParams, output)},
                                       {"padding", offsetof(gfx::ExportParams, padding)}}) &&
                       valid;
            }
            if (pcName == "EnvironmentPushConstants")
            {
                return validateStruct(pushConstants, "EnvironmentPushConstants", sizeof(gfx::EnvironmentPushConstants),
                                      {{"source", offsetof(gfx::EnvironmentPushConstants, source)},
                                       {"target", offsetof(gfx::EnvironmentPushConstants, target)},
                                       {"roughness", offsetof(gfx::EnvironmentPushConstants, roughness)},
                                       {"size", offsetof(gfx::EnvironmentPushConstants, size)}});
            }
            if (pcName == "SkyPushConstants")
            {
                const bool valid = validateStruct(pushConstants, "SkyPushConstants", sizeof(gfx::SkyPushConstants),
                                                  {{"params", offsetof(gfx::SkyPushConstants, params)},
                                                   {"target", offsetof(gfx::SkyPushConstants, target)},
                                                   {"size", offsetof(gfx::SkyPushConstants, size)}});
                return validateStruct(fieldStruct(layouts, pushConstants, "params"), "SkyParams", sizeof(gfx::SkyParams),
                                      {{"sunDirection", offsetof(gfx::SkyParams, sunDirection)},
                                       {"sunIntensity", offsetof(gfx::SkyParams, sunIntensity)},
                                       {"groundColor", offsetof(gfx::SkyParams, groundColor)},
                                       {"height", offsetof(gfx::SkyParams, height)},
                                       {"haze", offsetof(gfx::SkyParams, haze)},
                                       {"transmittance", offsetof(gfx::SkyParams, transmittance)},
                                       {"scattering", offsetof(gfx::SkyParams, scattering)},
                                       {"skyView", offsetof(gfx::SkyParams, skyView)}}) &&
                       valid;
            }

            if (pcName == "AnimatePushConstants")
            {
                return validateAnimationStructs(layouts, pushConstants);
            }
            if (pcName == "ParticlePushConstants")
            {
                return validateParticleStructs(layouts, pushConstants);
            }

            // Custom pipelines bring their own push constants and do not share core.slang.
            const StructMember *sceneMember = findMember(pushConstants, "scene");
            if (!sceneMember || sceneMember->structName != "SceneData")
            {
                return true;
            }
            auto scene = fieldStruct(layouts, pushConstants, "scene");

            auto materialData = fieldStruct(layouts, scene, "materialsPtr");
            auto material = fieldStruct(layouts, materialData, "material");

            bool valid = true;

            valid &= validateStruct(pushConstants, "PushConstants", sizeof(gfx::PushConstants),
                                    {{"scene", offsetof(gfx::PushConstants, scene)},
                                     {"firstDraw", offsetof(gfx::PushConstants, firstDraw)},
                                     {"argument", offsetof(gfx::PushConstants, argument)}});

            valid &= validateStruct(scene, "SceneData", sizeof(gfx::SceneData),
                                    {{"projection", offsetof(gfx::SceneData, projection)},
                                     {"view", offsetof(gfx::SceneData, view)},
                                     {"originHigh", offsetof(gfx::SceneData, originHigh)},
                                     {"shadowedLightCount", offsetof(gfx::SceneData, shadowedLightCount)},
                                     {"vertsPtr", offsetof(gfx::SceneData, vertsPtr)},
                                     {"drawInfoPtr", offsetof(gfx::SceneData, drawInfoPtr)},
                                     {"instancesPtr", offsetof(gfx::SceneData, instancesPtr)},
                                     {"materialsPtr", offsetof(gfx::SceneData, materialsPtr)},
                                     {"geometryPtr", offsetof(gfx::SceneData, geometryPtr)},
                                     {"allDrawsPtr", offsetof(gfx::SceneData, allDrawsPtr)},
                                     {"drawCountsPtr", offsetof(gfx::SceneData, drawCountsPtr)},
                                     {"cullSlotsPtr", offsetof(gfx::SceneData, cullSlotsPtr)},
                                     {"groupCountsPtr", offsetof(gfx::SceneData, groupCountsPtr)},
                                     {"cullStatsPtr", offsetof(gfx::SceneData, cullStatsPtr)},
                                     {"visibilityPtr", offsetof(gfx::SceneData, visibilityPtr)},
                                     {"hizPtr", offsetof(gfx::SceneData, hizPtr)},
                                     {"colorsPtr", offsetof(gfx::SceneData, colorsPtr)},
                                     {"sortKeysPtr", offsetof(gfx::SceneData, sortKeysPtr)},
                                     {"sortDrawsPtr", offsetof(gfx::SceneData, sortDrawsPtr)},
                                     {"lightsPtr", offsetof(gfx::SceneData, lightsPtr)},
                                     {"sceneLightsPtr", offsetof(gfx::SceneData, sceneLightsPtr)},
                                     {"clustersPtr", offsetof(gfx::SceneData, clustersPtr)},
                                     {"frustumPlanes", offsetof(gfx::SceneData, frustumPlanes)},
                                     {"drawCount", offsetof(gfx::SceneData, drawCount)},
                                     {"runCount", offsetof(gfx::SceneData, runCount)},
                                     {"runFirst", offsetof(gfx::SceneData, runFirst)},
                                     {"blendRun", offsetof(gfx::SceneData, blendRun)},
                                     {"pointRun", offsetof(gfx::SceneData, pointRun)},
                                     {"sortCapacity", offsetof(gfx::SceneData, sortCapacity)},
                                     {"hizLevelCount", offsetof(gfx::SceneData, hizLevelCount)},
                                     {"depthTexture", offsetof(gfx::SceneData, depthTexture)},
                                     {"viewportWidth", offsetof(gfx::SceneData, viewportWidth)},
                                     {"viewportHeight", offsetof(gfx::SceneData, viewportHeight)},
                                     {"lodErrorPixels", offsetof(gfx::SceneData, lodErrorPixels)},
                                     {"forcedLod", offsetof(gfx::SceneData, forcedLod)},
                                     {"shadowMaps", offsetof(gfx::SceneData, shadowMaps)},
                                     {"lodPixelsPerUnit", offsetof(gfx::SceneData, lodPixelsPerUnit)},
                                     {"lodDepthPlane", offsetof(gfx::SceneData, lodDepthPlane)},
                                     {"environmentSpecular", offsetof(gfx::SceneData, environmentSpecular)},
                                     {"environmentSpecularMips", offsetof(gfx::SceneData, environmentSpecularMips)},
                                     {"environmentIrradiance", offsetof(gfx::SceneData, environmentIrradiance)},
                                     {"environmentSky", offsetof(gfx::SceneData, environmentSky)},
                                     {"brdfLut", offsetof(gfx::SceneData, brdfLut)},
                                     {"environmentIntensity", offsetof(gfx::SceneData, environmentIntensity)},
                                     {"environmentRotation", offsetof(gfx::SceneData, environmentRotation)},
                                     {"shadowedLights", offsetof(gfx::SceneData, shadowedLights)},
                                     {"globalLightCount", offsetof(gfx::SceneData, globalLightCount)},
                                     {"localLightCount", offsetof(gfx::SceneData, localLightCount)},
                                     {"nearZ", offsetof(gfx::SceneData, nearZ)},
                                     {"depthSamples", offsetof(gfx::SceneData, depthSamples)},
                                     {"previousViewProjection", offsetof(gfx::SceneData, previousViewProjection)},
                                     {"jitter", offsetof(gfx::SceneData, jitter)},
                                     {"textureLodBias", offsetof(gfx::SceneData, textureLodBias)},
                                     {"debugView", offsetof(gfx::SceneData, debugView)},
                                     {"animatedTransformsPtr", offsetof(gfx::SceneData, animatedTransformsPtr)},
                                     {"skinnedVertsPtr", offsetof(gfx::SceneData, skinnedVertsPtr)},
                                     {"previousSkinnedVertsPtr", offsetof(gfx::SceneData, previousSkinnedVertsPtr)},
                                     {"meshletsPtr", offsetof(gfx::SceneData, meshletsPtr)},
                                     {"meshletDrawsPtr", offsetof(gfx::SceneData, meshletDrawsPtr)},
                                     {"meshletChunksPtr", offsetof(gfx::SceneData, meshletChunksPtr)},
                                     {"chunkMasksPtr", offsetof(gfx::SceneData, chunkMasksPtr)},
                                     {"chunkSumsPtr", offsetof(gfx::SceneData, chunkSumsPtr)},
                                     {"meshletArgsPtr", offsetof(gfx::SceneData, meshletArgsPtr)},
                                     {"meshletDrawCountsPtr", offsetof(gfx::SceneData, meshletDrawCountsPtr)},
                                     {"groupMeshletsPtr", offsetof(gfx::SceneData, groupMeshletsPtr)},
                                     {"meshletVisibilityPtr", offsetof(gfx::SceneData, meshletVisibilityPtr)},
                                     {"cullViewPoint", offsetof(gfx::SceneData, cullViewPoint)},
                                     {"runChunkFirst", offsetof(gfx::SceneData, runChunkFirst)},
                                     {"runMeshletFirst", offsetof(gfx::SceneData, runMeshletFirst)},
                                     {"runMeshletBudget", offsetof(gfx::SceneData, runMeshletBudget)},
                                     {"meshletRuns", offsetof(gfx::SceneData, meshletRuns)},
                                     {"coneRuns", offsetof(gfx::SceneData, coneRuns)},
                                     {"viewFlags", offsetof(gfx::SceneData, viewFlags)},
                                     {"hiddenStats", offsetof(gfx::SceneData, hiddenStats)},
                                     {"meshletDataPtr", offsetof(gfx::SceneData, meshletDataPtr)},
                                     {"originLow", offsetof(gfx::SceneData, originLow)},
                                     {"zero", offsetof(gfx::SceneData, zero)},
                                     {"environmentOrientation", offsetof(gfx::SceneData, environmentOrientation)},
                                     {"labelsPtr", offsetof(gfx::SceneData, labelsPtr)},
                                     {"grid", offsetof(gfx::SceneData, grid)},
                                     {"labelProbesPtr", offsetof(gfx::SceneData, labelProbesPtr)},
                                     {"labelFadesPtr", offsetof(gfx::SceneData, labelFadesPtr)},
                                     {"labelFadeStep", offsetof(gfx::SceneData, labelFadeStep)},
                                     {"labelSlotCount", offsetof(gfx::SceneData, labelSlotCount)},
                                     {"pointsPtr", offsetof(gfx::SceneData, pointsPtr)},
                                     {"pointRasterPtr", offsetof(gfx::SceneData, pointRasterPtr)},
                                     {"pointBatchesPtr", offsetof(gfx::SceneData, pointBatchesPtr)},
                                     {"pointPixelsPtr", offsetof(gfx::SceneData, pointPixelsPtr)},
                                     {"pointBatchCapacity", offsetof(gfx::SceneData, pointBatchCapacity)},
                                     {"decalCount", offsetof(gfx::SceneData, decalCount)},
                                     {"glyphCullPtr", offsetof(gfx::SceneData, glyphCullPtr)},
                                     {"glyphChunksPtr", offsetof(gfx::SceneData, glyphChunksPtr)},
                                     {"glyphBatchesPtr", offsetof(gfx::SceneData, glyphBatchesPtr)},
                                     {"glyphCommandsPtr", offsetof(gfx::SceneData, glyphCommandsPtr)},
                                     {"glyphSlotsPtr", offsetof(gfx::SceneData, glyphSlotsPtr)},
                                     {"glyphListPtr", offsetof(gfx::SceneData, glyphListPtr)},
                                     {"glyphChunkCapacity", offsetof(gfx::SceneData, glyphChunkCapacity)},
                                     {"glyphBatchCapacity", offsetof(gfx::SceneData, glyphBatchCapacity)},
                                     {"weightedRun", offsetof(gfx::SceneData, weightedRun)},
                                     {"additiveRun", offsetof(gfx::SceneData, additiveRun)},
                                     {"weightedRangePtr", offsetof(gfx::SceneData, weightedRangePtr)},
                                     {"weightedDepths", offsetof(gfx::SceneData, weightedDepths)},
                                     {"weightedAccum", offsetof(gfx::SceneData, weightedAccum)},
                                     {"weightedCoverage", offsetof(gfx::SceneData, weightedCoverage)},
                                     {"weightedSamples", offsetof(gfx::SceneData, weightedSamples)},
                                     {"pixelScale", offsetof(gfx::SceneData, pixelScale)},
                                     {"decalsPtr", offsetof(gfx::SceneData, decalsPtr)},
                                     {"sceneDecalsPtr", offsetof(gfx::SceneData, sceneDecalsPtr)},
                                     {"decalClustersPtr", offsetof(gfx::SceneData, decalClustersPtr)},
                                     {"positionsPtr", offsetof(gfx::SceneData, positionsPtr)},
                                     {"drawSlotsPtr", offsetof(gfx::SceneData, drawSlotsPtr)},
                                     {"slotRangesPtr", offsetof(gfx::SceneData, slotRangesPtr)},
                                     {"slotRecordsPtr", offsetof(gfx::SceneData, slotRecordsPtr)},
                                     {"slotCountsPtr", offsetof(gfx::SceneData, slotCountsPtr)},
                                     {"slotCount", offsetof(gfx::SceneData, slotCount)},
                                     {"clipPlaneCount", offsetof(gfx::SceneData, clipPlaneCount)},
                                     {"pickRect", offsetof(gfx::SceneData, pickRect)},
                                     {"clipPlanes", offsetof(gfx::SceneData, clipPlanes)},
                                     {"occlusionTexture", offsetof(gfx::SceneData, occlusionTexture)},
                                     {"occlusionRadius", offsetof(gfx::SceneData, occlusionRadius)},
                                     {"occlusionStrength", offsetof(gfx::SceneData, occlusionStrength)},
                                     {"occlusionPixelsPerUnit", offsetof(gfx::SceneData, occlusionPixelsPerUnit)},
                                     {"occlusionDepthTexture", offsetof(gfx::SceneData, occlusionDepthTexture)},
                                     {"skyView", offsetof(gfx::SceneData, skyView)},
                                     {"skyHorizonAngle", offsetof(gfx::SceneData, skyHorizonAngle)},
                                     {"skyPadding", offsetof(gfx::SceneData, skyPadding)},
                                     {"sunDirection", offsetof(gfx::SceneData, sunDirection)},
                                     {"sunDiskColor", offsetof(gfx::SceneData, sunDiskColor)},
                                     {"skyPadding2", offsetof(gfx::SceneData, skyPadding2)},
                                     {"fogColor", offsetof(gfx::SceneData, fogColor)},
                                     {"fogDensity", offsetof(gfx::SceneData, fogDensity)},
                                     {"fogUp", offsetof(gfx::SceneData, fogUp)},
                                     {"fogFalloff", offsetof(gfx::SceneData, fogFalloff)},
                                     {"fogHeight", offsetof(gfx::SceneData, fogHeight)},
                                     {"fogSky", offsetof(gfx::SceneData, fogSky)},
                                     {"fogFromSky", offsetof(gfx::SceneData, fogFromSky)},
                                     {"fogSunDirection", offsetof(gfx::SceneData, fogSunDirection)},
                                     {"fogSunLight", offsetof(gfx::SceneData, fogSunLight)},
                                     {"shadowLightSizes", offsetof(gfx::SceneData, shadowLightSizes)},
                                     {"sectionTexture", offsetof(gfx::SceneData, sectionTexture)},
                                     {"environmentGridPtr", offsetof(gfx::SceneData, environmentGridPtr)}});

            valid &= validateStruct(fieldStruct(layouts, scene, "environmentGridPtr"), "EnvironmentGrid", sizeof(gfx::EnvironmentGrid),
                                    {{"mapX", offsetof(gfx::EnvironmentGrid, mapX)},
                                     {"mapY", offsetof(gfx::EnvironmentGrid, mapY)},
                                     {"mapDepth", offsetof(gfx::EnvironmentGrid, mapDepth)},
                                     {"corner", offsetof(gfx::EnvironmentGrid, corner)},
                                     {"cellSize", offsetof(gfx::EnvironmentGrid, cellSize)},
                                     {"firstCell", offsetof(gfx::EnvironmentGrid, firstCell)},
                                     {"map", offsetof(gfx::EnvironmentGrid, map)},
                                     {"previousFirstCell", offsetof(gfx::EnvironmentGrid, previousFirstCell)},
                                     {"direction", offsetof(gfx::EnvironmentGrid, direction)},
                                     {"answers", offsetof(gfx::EnvironmentGrid, answers)},
                                     {"cells", offsetof(gfx::EnvironmentGrid, cells)},
                                     {"directions", offsetof(gfx::EnvironmentGrid, directions)},
                                     {"strength", offsetof(gfx::EnvironmentGrid, strength)},
                                     {"padding", offsetof(gfx::EnvironmentGrid, padding)}});

            valid &= validateStruct(fieldStruct(layouts, scene, "decalsPtr"), "Decal", sizeof(gfx::Decal),
                                    {{"centerHigh", offsetof(gfx::Decal, centerHigh)},
                                     {"albedo", offsetof(gfx::Decal, albedo)},
                                     {"centerLow", offsetof(gfx::Decal, centerLow)},
                                     {"normal", offsetof(gfx::Decal, normal)},
                                     {"rows", offsetof(gfx::Decal, rows)},
                                     {"orm", offsetof(gfx::Decal, orm)},
                                     {"tint", offsetof(gfx::Decal, tint)},
                                     {"opacity", offsetof(gfx::Decal, opacity)},
                                     {"normalStrength", offsetof(gfx::Decal, normalStrength)},
                                     {"ormStrength", offsetof(gfx::Decal, ormStrength)},
                                     {"angleScale", offsetof(gfx::Decal, angleScale)},
                                     {"angleOffset", offsetof(gfx::Decal, angleOffset)},
                                     {"fadeScale", offsetof(gfx::Decal, fadeScale)},
                                     {"fadeOffset", offsetof(gfx::Decal, fadeOffset)},
                                     {"flags", offsetof(gfx::Decal, flags)}});

            valid &= validateStruct(fieldStruct(layouts, scene, "pointRasterPtr"), "PointRasterHeader", sizeof(gfx::PointRasterHeader),
                                    {{"rasterGroups", offsetof(gfx::PointRasterHeader, rasterGroups)},
                                     {"rasterY", offsetof(gfx::PointRasterHeader, rasterY)},
                                     {"rasterZ", offsetof(gfx::PointRasterHeader, rasterZ)},
                                     {"clearGroups", offsetof(gfx::PointRasterHeader, clearGroups)},
                                     {"clearY", offsetof(gfx::PointRasterHeader, clearY)},
                                     {"clearZ", offsetof(gfx::PointRasterHeader, clearZ)},
                                     {"rectMinX", offsetof(gfx::PointRasterHeader, rectMinX)},
                                     {"rectMinY", offsetof(gfx::PointRasterHeader, rectMinY)},
                                     {"rectMaxX", offsetof(gfx::PointRasterHeader, rectMaxX)},
                                     {"rectMaxY", offsetof(gfx::PointRasterHeader, rectMaxY)},
                                     {"smallPoints", offsetof(gfx::PointRasterHeader, smallPoints)},
                                     {"smallMinX", offsetof(gfx::PointRasterHeader, smallMinX)},
                                     {"smallMinY", offsetof(gfx::PointRasterHeader, smallMinY)},
                                     {"smallMaxX", offsetof(gfx::PointRasterHeader, smallMaxX)},
                                     {"smallMaxY", offsetof(gfx::PointRasterHeader, smallMaxY)},
                                     {"dense", offsetof(gfx::PointRasterHeader, dense)}});
            valid &= validateStruct(fieldStruct(layouts, scene, "glyphCullPtr"), "GlyphCullHeader", sizeof(gfx::GlyphCullHeader),
                                    {{"groups", offsetof(gfx::GlyphCullHeader, groups)},
                                     {"groupsY", offsetof(gfx::GlyphCullHeader, groupsY)},
                                     {"groupsZ", offsetof(gfx::GlyphCullHeader, groupsZ)},
                                     {"chunkCount", offsetof(gfx::GlyphCullHeader, chunkCount)},
                                     {"commandCount", offsetof(gfx::GlyphCullHeader, commandCount)},
                                     {"weightedCommandCount", offsetof(gfx::GlyphCullHeader, weightedCommandCount)},
                                     {"padding", offsetof(gfx::GlyphCullHeader, padding)}});
            valid &= validateStruct(fieldStruct(layouts, scene, "glyphChunksPtr"), "GlyphChunkSlot", sizeof(gfx::GlyphChunkSlot),
                                    {{"row", offsetof(gfx::GlyphChunkSlot, row)},
                                     {"firstBatch", offsetof(gfx::GlyphChunkSlot, firstBatch)},
                                     {"firstCommand", offsetof(gfx::GlyphChunkSlot, firstCommand)},
                                     {"lodCount", offsetof(gfx::GlyphChunkSlot, lodCount)},
                                     {"counts", offsetof(gfx::GlyphChunkSlot, counts)}});

            valid &= validateStruct(fieldStruct(layouts, scene, "meshletsPtr"), "GeometryMeshlet", sizeof(gfx::GeometryMeshlet),
                                    {{"center", offsetof(gfx::GeometryMeshlet, center)},
                                     {"radius", offsetof(gfx::GeometryMeshlet, radius)},
                                     {"coneAxis", offsetof(gfx::GeometryMeshlet, coneAxis)},
                                     {"coneCutoff", offsetof(gfx::GeometryMeshlet, coneCutoff)},
                                     {"firstIndex", offsetof(gfx::GeometryMeshlet, firstIndex)},
                                     {"indexCount", offsetof(gfx::GeometryMeshlet, indexCount)},
                                     {"firstData", offsetof(gfx::GeometryMeshlet, firstData)},
                                     {"vertexCount", offsetof(gfx::GeometryMeshlet, vertexCount)}});

            valid &= validateInstanceTransform(fieldStruct(layouts, scene, "animatedTransformsPtr"));

            valid &= validateStruct(fieldStruct(layouts, scene, "shadowedLights"), "ShadowedLight", sizeof(gfx::ShadowedLight),
                                    {{"light", offsetof(gfx::ShadowedLight, light)},
                                     {"firstMap", offsetof(gfx::ShadowedLight, firstMap)},
                                     {"mapCount", offsetof(gfx::ShadowedLight, mapCount)}});

            valid &= validateStruct(fieldStruct(layouts, scene, "lightsPtr"), "Light", sizeof(gfx::Light),
                                    {{"position", offsetof(gfx::Light, position)},
                                     {"intensity", offsetof(gfx::Light, intensity)},
                                     {"color", offsetof(gfx::Light, color)},
                                     {"range", offsetof(gfx::Light, range)},
                                     {"direction", offsetof(gfx::Light, direction)},
                                     {"type", offsetof(gfx::Light, type)},
                                     {"spotScale", offsetof(gfx::Light, spotScale)},
                                     {"spotOffset", offsetof(gfx::Light, spotOffset)},
                                     {"positionLow", offsetof(gfx::Light, positionLow)}});

            valid &= validateStruct(fieldStruct(layouts, scene, "shadowMaps"), "ShadowMap", sizeof(gfx::ShadowMap),
                                    {{"matrix", offsetof(gfx::ShadowMap, matrix)},
                                     {"texture", offsetof(gfx::ShadowMap, texture)},
                                     {"split", offsetof(gfx::ShadowMap, split)}});

            valid &= validateStruct(fieldStruct(layouts, scene, "grid"), "GridData", sizeof(gfx::GridData),
                                    {{"axisX", offsetof(gfx::GridData, axisX)},
                                     {"height", offsetof(gfx::GridData, height)},
                                     {"axisZ", offsetof(gfx::GridData, axisZ)},
                                     {"cellSize", offsetof(gfx::GridData, cellSize)},
                                     {"normal", offsetof(gfx::GridData, normal)},
                                     {"subdivisions", offsetof(gfx::GridData, subdivisions)},
                                     {"residueX", offsetof(gfx::GridData, residueX)},
                                     {"residueZ", offsetof(gfx::GridData, residueZ)},
                                     {"fractionX", offsetof(gfx::GridData, fractionX)},
                                     {"fractionZ", offsetof(gfx::GridData, fractionZ)},
                                     {"originCells", offsetof(gfx::GridData, originCells)},
                                     {"extent", offsetof(gfx::GridData, extent)},
                                     {"minorColor", offsetof(gfx::GridData, minorColor)},
                                     {"majorColor", offsetof(gfx::GridData, majorColor)},
                                     {"xAxisColor", offsetof(gfx::GridData, xAxisColor)},
                                     {"zAxisColor", offsetof(gfx::GridData, zAxisColor)},
                                     {"lineWidth", offsetof(gfx::GridData, lineWidth)},
                                     {"majorLineWidth", offsetof(gfx::GridData, majorLineWidth)},
                                     {"fadeDistance", offsetof(gfx::GridData, fadeDistance)},
                                     {"levelCount", offsetof(gfx::GridData, levelCount)},
                                     {"period", offsetof(gfx::GridData, period)},
                                     {"zero", offsetof(gfx::GridData, zero)}});

            valid &= validateStruct(fieldStruct(layouts, scene, "vertsPtr"), "VertexFull", sizeof(gfx::VertexFull),
                                    {{"pos", offsetof(gfx::VertexFull, pos)},
                                     {"normal", offsetof(gfx::VertexFull, normal)},
                                     {"uv", offsetof(gfx::VertexFull, uv)},
                                     {"tangent", offsetof(gfx::VertexFull, tangent)}});

            valid &= validateStruct(fieldStruct(layouts, scene, "drawInfoPtr"), "DrawInfo", sizeof(gfx::DrawInfo),
                                    {{"indexCount", offsetof(gfx::DrawInfo, indexCount)},
                                     {"instanceCount", offsetof(gfx::DrawInfo, instanceCount)},
                                     {"firstIndex", offsetof(gfx::DrawInfo, firstIndex)},
                                     {"vertexOffset", offsetof(gfx::DrawInfo, vertexOffset)},
                                     {"firstInstance", offsetof(gfx::DrawInfo, firstInstance)}});

            valid &= validateStruct(fieldStruct(layouts, scene, "instancesPtr"), "InstanceData", sizeof(gfx::InstanceData),
                                    {{"world", offsetof(gfx::InstanceData, world)},
                                     {"translationLow", offsetof(gfx::InstanceData, translationLow)},
                                     {"normalMatrix", offsetof(gfx::InstanceData, normalMatrix)},
                                     {"geometryIndex", offsetof(gfx::InstanceData, geometryIndex)},
                                     {"materialIndex", offsetof(gfx::InstanceData, materialIndex)},
                                     {"previousWorld", offsetof(gfx::InstanceData, previousWorld)},
                                     {"animationRow", offsetof(gfx::InstanceData, animationRow)},
                                     {"meshletVisibility", offsetof(gfx::InstanceData, meshletVisibility)},
                                     {"flags", offsetof(gfx::InstanceData, flags)}});

            valid &= validateGeometryData(fieldStruct(layouts, scene, "geometryPtr"));

            valid &= validateStruct(fieldStruct(layouts, fieldStruct(layouts, scene, "geometryPtr"), "lods"), "GeometryLod", sizeof(gfx::GeometryLod),
                                    {{"firstIndex", offsetof(gfx::GeometryLod, firstIndex)},
                                     {"indexCount", offsetof(gfx::GeometryLod, indexCount)},
                                     {"error", offsetof(gfx::GeometryLod, error)},
                                     {"firstMeshlet", offsetof(gfx::GeometryLod, firstMeshlet)},
                                     {"meshletCount", offsetof(gfx::GeometryLod, meshletCount)}});

            valid &= validateStruct(materialData, "MaterialData", sizeof(gfx::MaterialData),
                                    {{"material", offsetof(gfx::MaterialData, material)},
                                     {"materialId", offsetof(gfx::MaterialData, materialId)},
                                     {"alphaMode", offsetof(gfx::MaterialData, alphaMode)},
                                     {"alphaCutoff", offsetof(gfx::MaterialData, alphaCutoff)},
                                     {"flags", offsetof(gfx::MaterialData, flags)},
                                     {"textureTransforms", offsetof(gfx::MaterialData, textureTransforms)},
                                     {"terrain", offsetof(gfx::MaterialData, terrain)},
                                     {"vector", offsetof(gfx::MaterialData, vector)},
                                     {"points", offsetof(gfx::MaterialData, points)}});

            valid &= validateStruct(fieldStruct(layouts, materialData, "points"), "PointData", sizeof(gfx::PointData),
                                    {{"color", offsetof(gfx::PointData, color)},
                                     {"size", offsetof(gfx::PointData, size)},
                                     {"flags", offsetof(gfx::PointData, flags)},
                                     {"colormap", offsetof(gfx::PointData, colormap)},
                                     {"rangeMin", offsetof(gfx::PointData, rangeMin)},
                                     {"rangeMax", offsetof(gfx::PointData, rangeMax)},
                                     {"density", offsetof(gfx::PointData, density)}});

            valid &= validateStruct(fieldStruct(layouts, materialData, "vector"), "VectorData", sizeof(gfx::VectorData),
                                    {{"color", offsetof(gfx::VectorData, color)},
                                     {"outlineColor", offsetof(gfx::VectorData, outlineColor)},
                                     {"width", offsetof(gfx::VectorData, width)},
                                     {"outlineWidth", offsetof(gfx::VectorData, outlineWidth)},
                                     {"dashLength", offsetof(gfx::VectorData, dashLength)},
                                     {"gapLength", offsetof(gfx::VectorData, gapLength)},
                                     {"flags", offsetof(gfx::VectorData, flags)},
                                     {"drawOrder", offsetof(gfx::VectorData, drawOrder)},
                                     {"font", offsetof(gfx::VectorData, font)},
                                     {"distanceRange", offsetof(gfx::VectorData, distanceRange)}});

            valid &= validateStruct(fieldStruct(layouts, materialData, "terrain"), "TerrainData", sizeof(gfx::TerrainData),
                                    {{"heights", offsetof(gfx::TerrainData, heights)},
                                     {"heightKind", offsetof(gfx::TerrainData, heightKind)},
                                     {"heightScale", offsetof(gfx::TerrainData, heightScale)},
                                     {"heightOffset", offsetof(gfx::TerrainData, heightOffset)},
                                     {"minHeight", offsetof(gfx::TerrainData, minHeight)},
                                     {"skirt", offsetof(gfx::TerrainData, skirt)},
                                     {"sphereRadius", offsetof(gfx::TerrainData, sphereRadius)}});

            valid &= validateStruct(material, "Material", sizeof(gfx::Material),
                                    {{"metallicRoughness", offsetof(gfx::Material, pbr)},
                                     {"normal", offsetof(gfx::Material, normal)},
                                     {"occlusion", offsetof(gfx::Material, occlusion)},
                                     {"emissive", offsetof(gfx::Material, emissive)}});

            valid &= validateStruct(fieldStruct(layouts, materialData, "textureTransforms"), "TextureTransform", sizeof(gfx::TextureTransform),
                                    {{"matrix", offsetof(gfx::TextureTransform, matrix)},
                                     {"offset", offsetof(gfx::TextureTransform, offset)}});

            valid &= validateStruct(fieldStruct(layouts, material, "metallicRoughness"), "MetallicRoughnessMaterial", sizeof(gfx::MetallicRoughnessMaterial),
                                    {{"baseColorFactor", offsetof(gfx::MetallicRoughnessMaterial, baseColorFactor)},
                                     {"baseColorTextureIndex", offsetof(gfx::MetallicRoughnessMaterial, baseColorTextureIndex)},
                                     {"baseColorTextureCoordinate", offsetof(gfx::MetallicRoughnessMaterial, baseColorTextureCoordinate)},
                                     {"metallicRoughnessTextureIndex", offsetof(gfx::MetallicRoughnessMaterial, metallicRoughnessTextureIndex)},
                                     {"metallicRoughnessTextureCoordinate", offsetof(gfx::MetallicRoughnessMaterial, metallicRoughnessTextureCoordinate)},
                                     {"metallicFactor", offsetof(gfx::MetallicRoughnessMaterial, metallicFactor)},
                                     {"roughnessFactor", offsetof(gfx::MetallicRoughnessMaterial, roughnessFactor)}});

            valid &= validateStruct(fieldStruct(layouts, material, "normal"), "NormalMaterial", sizeof(gfx::NormalMaterial),
                                    {{"normalTextureIndex", offsetof(gfx::NormalMaterial, normalTextureIndex)},
                                     {"normalTextureCoordinate", offsetof(gfx::NormalMaterial, normalTextureCoordinate)},
                                     {"scale", offsetof(gfx::NormalMaterial, scale)}});

            valid &= validateStruct(fieldStruct(layouts, material, "occlusion"), "OcclusionMaterial", sizeof(gfx::OcclusionMaterial),
                                    {{"occlusionTextureIndex", offsetof(gfx::OcclusionMaterial, occlusionTextureIndex)},
                                     {"occlusionTextureCoordinate", offsetof(gfx::OcclusionMaterial, occlusionTextureCoordinate)},
                                     {"strength", offsetof(gfx::OcclusionMaterial, strength)}});

            valid &= validateStruct(fieldStruct(layouts, material, "emissive"), "EmissiveMaterial", sizeof(gfx::EmissiveMaterial),
                                    {{"emissiveTextureIndex", offsetof(gfx::EmissiveMaterial, emissiveTextureIndex)},
                                     {"emissiveTextureCoordinate", offsetof(gfx::EmissiveMaterial, emissiveTextureCoordinate)},
                                     {"emissiveFactor", offsetof(gfx::EmissiveMaterial, emissiveFactor)}});

            return valid;
        }

        const char *getTargetName(ShaderCompiler::Target target)
        {
            switch (target)
            {
            case ShaderCompiler::Target::SPIRV:
                return "SPIR-V";
            case ShaderCompiler::Target::DXIL:
                return "DXIL";
            case ShaderCompiler::Target::MSL:
                return "MSL";
            case ShaderCompiler::Target::HLSL:
                return "HLSL";
            case ShaderCompiler::Target::GLSL:
                return "GLSL";
            case ShaderCompiler::Target::WGSL:
                return "WGSL";
            }
            return "an unknown target";
        }

        // "{target}" in a pack's path is the target's name as rasm-cook's --target takes it, so one path names the pack of
        // whichever backend runs (shaders.{target}.rpak: shaders.spirv.rpak on Vulkan, shaders.dxil.rpak on D3D12).
        std::string getPackFile(const std::string &pattern, ShaderCompiler::Target target)
        {
            constexpr std::string_view TOKEN = "{target}";
            const size_t at = pattern.find(TOKEN);
            if (at == std::string::npos)
                return pattern;
            std::string name = getTargetName(target);
            name.erase(std::remove(name.begin(), name.end(), '-'), name.end());
            std::transform(name.begin(), name.end(), name.begin(), [](char c)
                           { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
            return pattern.substr(0, at) + name + pattern.substr(at + TOKEN.size());
        }

        // A pack's code is for one target: a renderer for another cannot use it.
        bool checkPackTarget(const ShaderPack &pack, ShaderCompiler::Target target, std::string &error)
        {
            if (pack.getTarget() == target)
                return true;
            error = std::string("it holds ") + getTargetName(pack.getTarget()) + " code, and this renderer needs " + getTargetName(target);
            return false;
        }

        // A source's variant: its first lines when they are #define lines, which getShaderVariant puts before a file.
        std::string getVariantDefines(const std::string &source)
        {
            size_t end = 0;
            while (source.compare(end, 8, "#define ") == 0)
            {
                const size_t line = source.find('\n', end);
                end = line == std::string::npos ? source.size() : line + 1;
            }
            return source.substr(0, end);
        }

        void removeFromQueue(std::deque<std::string> &queue, const std::string &name)
        {
            const auto it = std::find(queue.begin(), queue.end(), name);
            if (it != queue.end())
                queue.erase(it);
        }
    }

    ShaderCompiler::ShaderCompiler() = default;

    ShaderCompiler::~ShaderCompiler() = default;

    // workerThreads compile the prefetched shaders; 0 leaves every compile to compileFromString's thread. A shader is read
    // from packFile (rasm-cook's shader pack), else from the disk cache, else compiled; no Slang session is made until a
    // shader has to be compiled. With onlyPack every shader comes from the pack, found by its variant key, and shaderDir
    // is not read; recordPath (RendererConfig::shaderRecord) gets the shaders asked for that the pack lacks.
    bool ShaderCompiler::initialize(Target shaderTarget, const std::string &shaderDir, const std::string &cacheDir, uint32_t workerThreads, const std::string &packPattern,
                                    bool onlyPack, const std::string &recordPath)
    {
        const std::string packFile = getPackFile(packPattern, shaderTarget);
        if (onlyPack)
            return initializePackOnly(shaderTarget, workerThreads, packFile);
        recordFile = pathFromUtf8(recordPath);
        const std::filesystem::path libFolder = pathFromUtf8(shaderDir) / "lib";
        const std::filesystem::path uberShader = pathFromUtf8(shaderDir) / "passes/rasm.slang";
        std::error_code errorCode;
        if (!std::filesystem::is_directory(libFolder, errorCode) || !std::filesystem::is_regular_file(uberShader, errorCode))
        {
            spdlog::error("Shaders not found in {}. Copy them there, set RendererConfig::shaderDir, or start from a shader pack alone (RendererConfig::shaderPackOnly).", shaderDir);
            return false;
        }
        spdlog::info("Loading shaders from {}", shaderDir);
        libDir = std::filesystem::weakly_canonical(libFolder, errorCode);
        target = shaderTarget;
        searchPath = pathToUtf8(libFolder);
        mainContext = std::make_unique<SlangContext>();
        if (workerThreads > 0)
            workers = std::make_unique<WorkerPool>(workerThreads, UINT64_MAX, "RASM shaders");

        // A shader's key is what its SPIR-V is made from apart from the compiler: its source with the variant's #define
        // lines, its name and entry point, and the files of lib/ it can include. The pack is keyed by it, so a pack
        // works without Slang and misses a shader whose files changed; the disk cache adds the compiler (getCacheKey).
        const bool hasCache = !cacheDir.empty() && hasSlang();
        hashNumber(baseKey, SHADER_CACHE_KEY_VERSION);
        hashNumber(baseKey, static_cast<uint64_t>(target));
        if (!hashFolder(baseKey, libDir))
        {
            spdlog::warn("Shaders are compiled without the pack and the cache: cannot read {}.", pathToUtf8(libDir));
            baseKey = {};
            return hasSlang();
        }
        if (!packFile.empty())
        {
            pack = std::make_unique<ShaderPack>();
            std::string error;
            if (pack->open(pathFromUtf8(packFile), error) && checkPackTarget(*pack, target, error))
                spdlog::info("Shader pack {}: {} shaders", packFile, pack->getCount());
            else
            {
                spdlog::error("Cannot use the shader pack {}: {}; its shaders are compiled.", packFile, error);
                pack.reset();
            }
        }
        if (!pack && !hasSlang())
        {
            spdlog::error("This RASM was built without Slang (RASM_SLANG off): RendererConfig::shaderPack must name a shader pack that rasm-cook shaders made.");
            return false;
        }
        if (!hasCache)
            return true;
#if RASM_SLANG
        hashSlangCompiler(compilerKey, target);
#endif
        const std::filesystem::path folder = pathFromUtf8(cacheDir) / "shaders";
        std::filesystem::create_directories(folder, errorCode);
        if (errorCode)
        {
            spdlog::warn("Shaders are compiled without the cache: cannot make {}.", pathToUtf8(folder));
            return true;
        }
        cacheFolder = folder;
        pruneCacheFolder(cacheFolder, MAX_SHADER_CACHE_BYTES);
        return true;
    }

    // The pack is trusted to hold this RASM's shaders: it must say this RASM cooked it, and its struct layouts must be this
    // RASM's, checked here once so a mismatch fails at startup and not at the first draw.
    bool ShaderCompiler::initializePackOnly(Target shaderTarget, uint32_t workerThreads, const std::string &packFile)
    {
        target = shaderTarget;
        packOnly = true;
        // Never given a session: compileEntry only reports what the pack lacks.
        mainContext = std::make_unique<SlangContext>();
        if (packFile.empty())
        {
            spdlog::error("RendererConfig::shaderPackOnly needs RendererConfig::shaderPack, the shader pack rasm-cook shaders made.");
            return false;
        }
        pack = std::make_unique<ShaderPack>();
        std::string error;
        if (!pack->open(pathFromUtf8(packFile), error) || !checkPackTarget(*pack, target, error))
        {
            spdlog::error("Cannot use the shader pack {}: {}.", packFile, error);
            return false;
        }
        bool layoutsMatch = true;
        for (const CachedShader &layout : pack->getLayouts())
            layoutsMatch = validateRasmStructs(layout.pushConstants, layout.layouts) && layoutsMatch;
        if (pack->getEngine() != getEngineVersion() || !layoutsMatch)
        {
            spdlog::error("The shader pack {} was cooked by {}{}, and this is {}: cook it again with this RASM's rasm-cook shaders.", packFile, pack->getEngine(),
                          layoutsMatch ? "" : " with other GPU struct layouts", getEngineVersion());
            return false;
        }
        if (workerThreads > 0)
            workers = std::make_unique<WorkerPool>(workerThreads, UINT64_MAX, "RASM shaders");
        spdlog::info("Shader pack {}: {} shaders, the only source of shaders (shaderPackOnly).", packFile, pack->getCount());
        return true;
    }

    // The queued prefetches are dropped and the running ones finish, so nothing compiles once the renderer goes.
    void ShaderCompiler::shutdown()
    {
        if (workers)
            workers->shutdown();
        {
            std::lock_guard lock(mutex);
            stopped = true;
        }
        prefetchDone.notify_all();
        writeRecord();
        const Stats done = getStats();
        if (done.packHits + done.cacheHits + done.compiles > 0)
            spdlog::info("Shaders: {} from the pack, {} from the cache, {} compiled in {:.0f} ms ({} on the main thread).", done.packHits, done.cacheHits, done.compiles,
                         done.compileSeconds * 1000.0, done.mainCompiles);
    }

    ShaderCompiler::CompiledShader ShaderCompiler::compile(const std::string &sourcePath, const std::string &outputPath, const std::string &entryPointName)
    {
        auto sourceCode = loadFileToString(sourcePath);
        if (sourceCode.empty())
        {
            spdlog::error("Failed to load shader source code from file: {}", sourcePath);
            return {};
        }

        return compileFromString(sourceCode, outputPath, entryPointName);
    }

    // The source has the variant's #define lines, so with the base key this is every input of the SPIR-V but the
    // compiler: the key of a shader pack (rasm-cook computes it the same way). The disk cache adds the compiler.
    CacheKey ShaderCompiler::getKey(const std::string &sourceCode, const std::string &outputPath, const std::string &entryPointName) const
    {
        CacheKey key = baseKey;
        hashString(key, outputPath);
        hashString(key, entryPointName);
        hashText(key, sourceCode);
        return key;
    }

    // What a pack-only renderer finds a shader by: its name, entry point and variant (the #define lines before the
    // file), not its source, which a game that ships only the pack does not have.
    CacheKey ShaderCompiler::getVariantKey(const std::string &sourceCode, const std::string &outputPath, const std::string &entryPointName) const
    {
        CacheKey key;
        hashNumber(key, SHADER_CACHE_KEY_VERSION);
        hashNumber(key, static_cast<uint64_t>(target));
        hashString(key, outputPath);
        hashString(key, entryPointName);
        hashText(key, getVariantDefines(sourceCode));
        return key;
    }

    CacheKey ShaderCompiler::getRequestKey(const std::string &sourceCode, const std::string &outputPath, const std::string &entryPointName) const
    {
        return packOnly ? getVariantKey(sourceCode, outputPath, entryPointName) : getKey(sourceCode, outputPath, entryPointName);
    }

    CacheKey ShaderCompiler::getCacheKey(const CacheKey &key) const
    {
        CacheKey cacheKey = compilerKey;
        hashNumber(cacheKey, key.high);
        hashNumber(cacheKey, key.low);
        return cacheKey;
    }

    // The pack first, then the disk cache.
    bool ShaderCompiler::readStoredEntry(const CacheKey &key, CachedShader &shader)
    {
        if (pack && (packOnly ? pack->findVariant(key, shader) : pack->find(key, shader)))
        {
            std::lock_guard lock(mutex);
            ++stats.packHits;
            return true;
        }
        if (cacheFolder.empty())
            return false;
        const CacheKey cacheKey = getCacheKey(key);
        if (!readCachedShader(cacheFolder / (toHex(cacheKey) + ".shader"), cacheKey, shader))
            return false;
        std::lock_guard lock(mutex);
        ++stats.cacheHits;
        return true;
    }

    // cacheable is false for a shader that includes a file outside lib/, which its key does not cover.
    bool ShaderCompiler::compileEntry(SlangContext &context, const CacheKey &key, const std::string &sourceCode, const std::string &outputPath, const std::string &entryPointName,
                                      CachedShader &shader, bool onWorker, bool *cacheable)
    {
        if (packOnly)
        {
            shader = {};
            reportMissing(sourceCode, outputPath, entryPointName);
            return false;
        }
#if RASM_SLANG
        const auto start = std::chrono::steady_clock::now();
        // A context whose new session could not be made after a failure tries again.
        if (!context.session && !createSlangContext(context, target, searchPath))
            return false;
        // A rejected cache entry may have filled some of shader before it failed.
        shader = {};
        bool keyed = true;
        if (!compileWithSlang(context, libDir, sourceCode, outputPath, entryPointName, shader, keyed))
        {
            createSlangContext(context, target, searchPath);
            return false;
        }
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        if (cacheable != nullptr)
            *cacheable = keyed;
        if (!cacheFolder.empty() && keyed)
        {
            const CacheKey cacheKey = getCacheKey(key);
            writeCachedShader(cacheFolder / (toHex(cacheKey) + ".shader"), cacheKey, shader);
        }
        {
            std::lock_guard lock(mutex);
            stats.compileSeconds += seconds;
            ++stats.compiles;
            stats.mainCompiles += onWorker ? 0 : 1;
        }
        // A warm-up that missed a pipeline's shader shows here (and in shutdown's count); an application's own
        // pipelines and the overlay's and the UI's are compiled here on purpose.
        if (!onWorker)
            spdlog::debug("'{}' compiled on the main thread in {:.0f} ms.", outputPath, seconds * 1000.0);
        return true;
#else
        (void)context;
        (void)key;
        (void)onWorker;
        (void)cacheable;
        shader = {};
        reportMissing(sourceCode, outputPath, entryPointName);
        return false;
#endif
    }

    void ShaderCompiler::reportMissing(const std::string &sourceCode, const std::string &outputPath, const std::string &entryPointName) const
    {
        std::string defines = getVariantDefines(sourceCode);
        std::replace(defines.begin(), defines.end(), '\n', ' ');
        if (packOnly)
            spdlog::error("Shader '{}' (entry point {}{}{}) is not in the shader pack, the only source of shaders (shaderPackOnly). Cook the pack again with "
                          "rasm-cook shaders (an application's own shader through --list or --record).",
                          outputPath, entryPointName, defines.empty() ? "" : ", ", defines);
        else
            spdlog::error("Shader '{}' (entry point {}) is not in the shader pack{}, and this RASM was built without Slang (RASM_SLANG off), so it cannot be "
                          "compiled. Add it to the pack with rasm-cook shaders (an application's own shader through --list or --record).",
                          outputPath, entryPointName, pack ? "" : " (RendererConfig::shaderPack names none, or it could not be read)");
    }

    // Every build checks, since a Release build with a mismatch would read shifted data on the GPU (B23). The layouts
    // are Slang's, from this compile or the one the cache kept, so a changed C++ struct is caught either way.
    ShaderCompiler::CompiledShader ShaderCompiler::useShader(const CachedShader &shader, const std::string &outputPath)
    {
        if (!validateRasmStructs(shader.pushConstants, shader.layouts))
        {
            spdlog::error("The C++ structs do not match shaders/lib/core.slang; '{}' is not compiled.", outputPath);
            return {};
        }
        for (const auto &[name, layout] : shader.layouts)
            structLayouts.try_emplace(name, layout);
        return {.code = shader.code};
    }

    // A prefetched shader is taken as its worker left it, waited for while a worker compiles it, or compiled here when no
    // worker has started it. Without wait, a shader no worker has finished is moved first in the queue and comes back
    // pending, so the caller draws without it this frame; a cache hit is read here, as it costs less than a frame.
    ShaderCompiler::CompiledShader ShaderCompiler::compileFromString(const std::string &sourceCode, const std::string &outputPath, const std::string &entryPointName, bool wait)
    {
        ZoneScoped;

        const CacheKey key = getRequestKey(sourceCode, outputPath, entryPointName);
        if (!recordFile.empty() && !(pack && pack->contains(key)))
            record(key, sourceCode, outputPath, entryPointName);
        std::unique_lock lock(mutex);
        const auto found = prefetches.find(toHex(key));
        if (found == prefetches.end())
        {
            lock.unlock();
            CachedShader shader;
            if (readStoredEntry(key, shader))
                return useShader(shader, outputPath);
            if (!wait && workers)
            {
                const Request request = {.source = sourceCode, .outputPath = outputPath, .entryPoint = entryPointName};
                prefetch(&request, 1, true);
                return {.pending = true};
            }
            if (!compileEntry(*mainContext, key, sourceCode, outputPath, entryPointName, shader, false))
                return {};
            return useShader(shader, outputPath);
        }

        // An entry is never erased, so the reference outlives the unlocks. A failed one is queued again, first, so a
        // shader fixed on disk is picked up while the application runs; with wait, this thread then compiles it.
        Prefetch &entry = found->second;
        if (entry.state == PrefetchState::FAILED && hasSlang() && !packOnly)
        {
            entry.state = PrefetchState::QUEUED;
            ++openPrefetches;
            queue.push_front(found->first);
            workers->push({.run = [this]()
                           { runPrefetch(); }});
        }
        if (!wait && (entry.state == PrefetchState::QUEUED || entry.state == PrefetchState::RUNNING))
        {
            if (entry.state == PrefetchState::QUEUED)
            {
                removeFromQueue(queue, found->first);
                queue.push_front(found->first);
            }
            return {.pending = true};
        }
        // Taken off the queue, so no worker compiles it a second time.
        if (entry.state == PrefetchState::QUEUED)
        {
            entry.state = PrefetchState::RUNNING;
            removeFromQueue(queue, found->first);
            lock.unlock();
            CachedShader shader;
            const bool compiled = readStoredEntry(entry.key, shader) ||
                                  compileEntry(*mainContext, entry.key, entry.request.source, entry.request.outputPath, entry.request.entryPoint, shader, false, &entry.cacheable);
            lock.lock();
            entry.shader = std::move(shader);
            endPrefetch(lock, entry, compiled, false);
        }
        else if (entry.state == PrefetchState::RUNNING)
        {
            ZoneNamedN(waitZone, "waitForShader", true);
            prefetchDone.wait(lock, [&entry]()
                              { return entry.state != PrefetchState::RUNNING; });
        }
        if (entry.state == PrefetchState::FAILED)
            return {};
        // A DONE entry does not change any more.
        lock.unlock();
        return useShader(entry.shader, outputPath);
    }

    // Queues requests for the workers; first puts them before the ones queued already, in their order. A shader asked
    // for before is not queued again, but moved forward with first while no worker has it.
    void ShaderCompiler::prefetch(const Request *requests, uint32_t count, bool first)
    {
        ZoneScoped;

        if (!workers)
            return;
        std::vector<std::string> names;
        uint32_t added = 0;
        {
            std::lock_guard lock(mutex);
            for (uint32_t i = 0; i < count; ++i)
            {
                const CacheKey key = getRequestKey(requests[i].source, requests[i].outputPath, requests[i].entryPoint);
                const auto [found, inserted] = prefetches.try_emplace(toHex(key));
                if (inserted)
                {
                    found->second.key = key;
                    hashString(found->second.sourceKey, requests[i].source);
                    found->second.request = requests[i];
                    ++openPrefetches;
                    ++added;
                    names.push_back(found->first);
                }
                else if (first && found->second.state == PrefetchState::QUEUED && std::find(names.begin(), names.end(), found->first) == names.end())
                {
                    removeFromQueue(queue, found->first);
                    names.push_back(found->first);
                }
            }
            queue.insert(first ? queue.begin() : queue.end(), names.begin(), names.end());
        }
        for (uint32_t i = 0; i < added; ++i)
            workers->push({.run = [this]()
                           { runPrefetch(); }});
    }

    // For rasm-cook: each request read or compiled like a prefetch (on the workers, or here without them), with what a
    // cache entry holds of it. packable is false for a shader that includes a file outside lib/, which its key misses.
    // Its structs are checked against the C++ ones as a renderer checks them, so a pack of any target is known to match.
    bool ShaderCompiler::compileShaders(const Request *requests, uint32_t count, CachedShader *shaders, bool *packable)
    {
        prefetch(requests, count, false);
        waitForPrefetches();
        bool compiled = true;
        for (uint32_t i = 0; i < count; ++i)
        {
            const Request &request = requests[i];
            const CacheKey key = getRequestKey(request.source, request.outputPath, request.entryPoint);
            packable[i] = true;
            std::unique_lock lock(mutex);
            const auto found = prefetches.find(toHex(key));
            if (found != prefetches.end() && found->second.state == PrefetchState::FAILED)
            {
                compiled = false;
                continue;
            }
            if (found != prefetches.end() && found->second.state == PrefetchState::DONE)
            {
                shaders[i] = found->second.shader;
                packable[i] = found->second.cacheable;
            }
            else
            {
                lock.unlock();
                if (!readStoredEntry(key, shaders[i]) && !compileEntry(*mainContext, key, request.source, request.outputPath, request.entryPoint, shaders[i], false, &packable[i]))
                {
                    compiled = false;
                    continue;
                }
            }
            if (!validateRasmStructs(shaders[i].pushConstants, shaders[i].layouts))
            {
                spdlog::error("The C++ structs do not match the structs of '{}' (entry point {}).", request.outputPath, request.entryPoint);
                compiled = false;
            }
        }
        return compiled;
    }

    std::string ShaderCompiler::getEngineVersion()
    {
        return std::string("RASM ") + RASM_VERSION + " (shader key version " + std::to_string(SHADER_CACHE_KEY_VERSION) + ")";
    }

    bool ShaderCompiler::hasSlang()
    {
        return RASM_SLANG != 0;
    }

    // Slang's release and a hash of everything else of the compiler that changes the target's code (hashSlangCompiler: for
    // DXIL, DXC too), which a shader's key leaves out: rasm-cook keeps a pack's shaders only when it is the same.
    std::string ShaderCompiler::getCompilerVersion(Target target)
    {
#if RASM_SLANG
        CacheKey key;
        hashNumber(key, SHADER_CACHE_KEY_VERSION);
        hashSlangCompiler(key, target);
        return getSlangVersion() + " " + toHex(key);
#else
        (void)target;
        return {};
#endif
    }

    // Returns once every queued shader is compiled or read; at once without workers, or after shutdown dropped some.
    void ShaderCompiler::waitForPrefetches()
    {
        ZoneScoped;

        std::unique_lock lock(mutex);
        prefetchDone.wait(lock, [this]()
                          { return openPrefetches == 0 || stopped; });
    }

    // One job per queued request, but a job takes whichever is first (the main thread may have moved or taken some),
    // with the other queued shaders of its source: they reuse the module it loads.
    void ShaderCompiler::runPrefetch()
    {
        ZoneScoped;

        std::unique_lock lock(mutex);
        std::vector<Prefetch *> group;
        while (!queue.empty() && group.empty())
        {
            Prefetch &front = prefetches.at(queue.front());
            queue.pop_front();
            if (front.state == PrefetchState::QUEUED)
            {
                front.state = PrefetchState::RUNNING;
                group.push_back(&front);
            }
        }
        if (group.empty())
            return;
        for (const std::string &name : queue)
        {
            Prefetch &other = prefetches.at(name);
            if (other.state == PrefetchState::QUEUED && other.sourceKey == group[0]->sourceKey)
            {
                other.state = PrefetchState::RUNNING;
                group.push_back(&other);
            }
        }
        lock.unlock();

        // A context is made only for a miss, so a run whose cache has every shader makes none.
        std::unique_ptr<SlangContext> context;
        for (size_t i = 0; i < group.size(); ++i)
        {
            Prefetch &entry = *group[i];
            CachedShader shader;
            bool compiled = readStoredEntry(entry.key, shader);
            if (!compiled && !context && hasSlang() && !packOnly)
            {
                lock.lock();
                if (!idleContexts.empty())
                {
                    context = std::move(idleContexts.back());
                    idleContexts.pop_back();
                }
                lock.unlock();
                if (!context)
                {
#if RASM_SLANG
                    context = std::make_unique<SlangContext>();
                    if (!createSlangContext(*context, target, searchPath))
                        context.reset();
#endif
                    lock.lock();
                    stats.workerSessions += context ? 1 : 0;
                    lock.unlock();
                }
            }
            if (!compiled && context)
                compiled = compileEntry(*context, entry.key, entry.request.source, entry.request.outputPath, entry.request.entryPoint, shader, true, &entry.cacheable);
            // No compiler: only say which shader the pack lacks.
            if (!compiled && (!hasSlang() || packOnly))
                reportMissing(entry.request.source, entry.request.outputPath, entry.request.entryPoint);
            lock.lock();
            // Back before the last entry ends, so the end of the last open prefetch frees it with the others.
            if (i + 1 == group.size() && context)
            {
                idleContexts.push_back(std::move(context));
                context = nullptr;
            }
            entry.shader = std::move(shader);
            endPrefetch(lock, entry, compiled, true);
            lock.unlock();
        }
    }

    // Called with the lock held, which it leaves held. The last open prefetch frees the workers' Slang contexts, whose
    // sessions keep every module they loaded, on a worker: a session takes milliseconds to go.
    void ShaderCompiler::endPrefetch(std::unique_lock<std::mutex> &lock, Prefetch &entry, bool compiled, bool onWorker)
    {
        entry.state = compiled ? PrefetchState::DONE : PrefetchState::FAILED;
        if (compiled)
            entry.request.source = std::string();
        --openPrefetches;
        std::vector<std::unique_ptr<SlangContext>> freed;
        const bool release = openPrefetches == 0 && !idleContexts.empty();
        if (release && onWorker)
        {
            freed.swap(idleContexts);
            stats.workerSessions -= static_cast<uint32_t>(freed.size());
        }
        lock.unlock();
        prefetchDone.notify_all();
        if (release && !onWorker)
            workers->push({.run = [this]()
                           { releaseIdleContexts(); }});
        freed.clear();
        lock.lock();
    }

    void ShaderCompiler::releaseIdleContexts()
    {
        std::vector<std::unique_ptr<SlangContext>> freed;
        std::lock_guard lock(mutex);
        if (openPrefetches == 0)
        {
            freed.swap(idleContexts);
            stats.workerSessions -= static_cast<uint32_t>(freed.size());
        }
    }

    void ShaderCompiler::record(const CacheKey &key, const std::string &sourceCode, const std::string &outputPath, const std::string &entryPointName)
    {
        std::lock_guard lock(mutex);
        if (recordedKeys.insert(toHex(key)).second)
            recorded.push_back({.source = sourceCode, .outputPath = outputPath, .entryPoint = entryPointName});
    }

    // Added to what the file holds: a shader of the same name, entry point and defines takes the old one's place (an
    // application's shader that changed; within a run, the one asked for last), and they are written in variant key
    // order, so the same shaders give the same bytes.
    void ShaderCompiler::writeRecord()
    {
        std::vector<Request> requests;
        {
            std::lock_guard lock(mutex);
            if (recordFile.empty() || recorded.empty())
                return;
            requests = std::move(recorded);
            recorded.clear();
            recordedKeys.clear();
        }
        std::map<std::string, Request> merged;
        std::vector<Request> previous;
        std::string error;
        std::error_code fileError;
        if (std::filesystem::exists(recordFile, fileError) && !readShaderRecord(recordFile, previous, error))
            spdlog::warn("The shader record {} is written again: {}.", pathToUtf8(recordFile), error);
        for (const std::vector<Request> *list : {&previous, &requests})
            for (const Request &request : *list)
                merged[toHex(getVariantKey(request.source, request.outputPath, request.entryPoint))] = request;
        requests.clear();
        for (auto &[key, request] : merged)
            requests.push_back(std::move(request));
        if (writeShaderRecord(recordFile, requests.data(), static_cast<uint32_t>(requests.size())))
            spdlog::info("Shader record {}: {} shaders.", pathToUtf8(recordFile), requests.size());
    }

    ShaderCompiler::Stats ShaderCompiler::getStats() const
    {
        std::lock_guard lock(mutex);
        return stats;
    }

    const std::vector<StructField> *ShaderCompiler::findStructLayout(const std::string &name) const
    {
        const auto it = structLayouts.find(name);
        return it != structLayouts.end() ? &it->second.fields : nullptr;
    }
}