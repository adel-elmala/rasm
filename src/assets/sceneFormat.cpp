#include "assets/sceneFormat.h"
#include "rasm/sceneFile.h"
#include "platform/paths.h"
#include "renderer/fog.h"

#include "nlohmann/json.hpp"
#include "spdlog/spdlog.h"

#include <algorithm>
#include <charconv>
#include <cfloat>
#include <cstdint>
#include <clocale>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iterator>

namespace rasm
{
    namespace
    {
        using Json = nlohmann::json;

        // Where a parse is, for its error: section[index].group.key. Built only when it fails.
        struct Reader
        {
            const char *section = "";
            size_t index = SIZE_MAX;
            const char *group = nullptr;
            std::string error;
        };

        struct EnumName
        {
            const char *name;
            uint32_t value;
        };

        constexpr EnumName MATERIAL_TYPES[] = {{"PBR", static_cast<uint32_t>(MaterialType::PBR)}, {"UNLIT", static_cast<uint32_t>(MaterialType::UNLIT)}};
        constexpr EnumName ALPHA_MODES[] = {{"NONE", static_cast<uint32_t>(AlphaMode::NONE)}, {"MASK", static_cast<uint32_t>(AlphaMode::MASK)}, {"BLEND", static_cast<uint32_t>(AlphaMode::BLEND)}};
        constexpr EnumName BLEND_METHODS[] = {{"SORTED", static_cast<uint32_t>(BlendMethod::SORTED)},
                                              {"WEIGHTED", static_cast<uint32_t>(BlendMethod::WEIGHTED)},
                                              {"ADDITIVE", static_cast<uint32_t>(BlendMethod::ADDITIVE)}};
        constexpr EnumName TEXTURE_FORMATS[] = {{"R8G8B8A8_SRGB", static_cast<uint32_t>(Format::R8G8B8A8_SRGB)}, {"R8G8B8A8_UNORM", static_cast<uint32_t>(Format::R8G8B8A8_UNORM)}};
        constexpr EnumName LIGHT_TYPES[] = {{"DIRECTIONAL", static_cast<uint32_t>(LightType::DIRECTIONAL)},
                                            {"POINT", static_cast<uint32_t>(LightType::POINT)},
                                            {"SPOT", static_cast<uint32_t>(LightType::SPOT)}};
        constexpr EnumName PROJECTION_TYPES[] = {{"PERSPECTIVE", static_cast<uint32_t>(CameraProjection::Type::PERSPECTIVE)},
                                                 {"ORTHOGRAPHIC", static_cast<uint32_t>(CameraProjection::Type::ORTHOGRAPHIC)}};
        constexpr EnumName CONTROLLER_TYPES[] = {{"TRACK_BALL", static_cast<uint32_t>(CameraController::Type::TRACK_BALL)},
                                                 {"FREE_FLY", static_cast<uint32_t>(CameraController::Type::FREE_FLY)},
                                                 {"NONE", static_cast<uint32_t>(CameraController::Type::NONE)}};
        constexpr EnumName ORBIT_STYLES[] = {{"TURNTABLE", static_cast<uint32_t>(CameraController::OrbitStyle::TURNTABLE)},
                                             {"ARCBALL", static_cast<uint32_t>(CameraController::OrbitStyle::ARCBALL)}};
        constexpr EnumName ANIMATION_LOOPS[] = {{"REPEAT", static_cast<uint32_t>(AnimationLoop::REPEAT)},
                                                {"CLAMP", static_cast<uint32_t>(AnimationLoop::CLAMP)},
                                                {"ONCE", static_cast<uint32_t>(AnimationLoop::ONCE)},
                                                {"PING_PONG", static_cast<uint32_t>(AnimationLoop::PING_PONG)}};
        constexpr EnumName PARTICLE_SHAPES[] = {{"POINT", static_cast<uint32_t>(ParticleShape::POINT)}, {"SPHERE", static_cast<uint32_t>(ParticleShape::SPHERE)}, {"BOX", static_cast<uint32_t>(ParticleShape::BOX)}, {"CONE", static_cast<uint32_t>(ParticleShape::CONE)}, {"MESH", static_cast<uint32_t>(ParticleShape::MESH)}};
        constexpr EnumName PARTICLE_BLENDS[] = {{"ADDITIVE", static_cast<uint32_t>(ParticleBlend::ADDITIVE)},
                                                {"WEIGHTED", static_cast<uint32_t>(ParticleBlend::WEIGHTED)},
                                                {"SORTED", static_cast<uint32_t>(ParticleBlend::SORTED)}};
        constexpr EnumName DECAL_RECEIVES[] = {{"AUTO", static_cast<uint32_t>(DecalReceive::AUTO)}, {"ON", static_cast<uint32_t>(DecalReceive::ON)}, {"OFF", static_cast<uint32_t>(DecalReceive::OFF)}};
        constexpr EnumName PARTICLE_COLLISIONS[] = {{"NONE", static_cast<uint32_t>(ParticleCollision::NONE)},
                                                    {"BOUNCE", static_cast<uint32_t>(ParticleCollision::BOUNCE)},
                                                    {"DIE", static_cast<uint32_t>(ParticleCollision::DIE)}};
        constexpr EnumName ANIMATION_BLENDS[] = {{"OVERRIDE", static_cast<uint32_t>(AnimationBlend::OVERRIDE)},
                                                 {"ADDITIVE", static_cast<uint32_t>(AnimationBlend::ADDITIVE)}};
        // PbrSlot's order.
        constexpr const char *TEXTURE_SLOTS[MAX_TEXTURE_SLOTS] = {"albedo", "metallic", "roughness", "normal", "occlusion", "emissive"};
    }

    namespace
    {
        // ---- writing ----

        const char *getEnumName(const EnumName *names, size_t count, uint32_t value)
        {
            for (size_t i = 0; i < count; ++i)
            {
                if (names[i].value == value)
                    return names[i].name;
            }
            return names[0].name;
        }

        // The number as JSON's parser reads it back, a double: from_chars where the library has it, otherwise strtod with
        // the locale's decimal point, as nlohmann does.
        double readBack(const char *begin, const char *end)
        {
#if defined(__cpp_lib_to_chars)
            double value = 0.0;
            std::from_chars(begin, end, value);
            return value;
#else
            std::string local(begin, end);
            const char point = std::localeconv()->decimal_point[0];
            std::replace(local.begin(), local.end(), '.', point);
            return std::strtod(local.c_str(), nullptr);
#endif
        }

        // The shortest text that reads back to the same double. JSON reads "-0" as the integer 0, so -0 is written "-0.0".
        void putDouble(std::string &out, double value)
        {
            if (value == 0.0 && std::signbit(value))
                out += "-0.0";
            else
                fmt::format_to(std::back_inserter(out), "{}", value);
        }

        // The shortest text that reads back to the same float. Read as a double and then rounded to a float, two floats
        // (+-7.038531e-26) of the shortest form land on another float; those take the double's form, which is exact.
        void putFloat(std::string &out, float value)
        {
            if (value == 0.0f && std::signbit(value))
            {
                out += "-0.0";
                return;
            }
            char text[32];
            char *end = fmt::format_to_n(text, sizeof(text), "{}", value).out;
            if (static_cast<float>(readBack(text, end)) != value)
                end = fmt::format_to_n(text, sizeof(text), "{}", static_cast<double>(value)).out;
            out.append(text, static_cast<size_t>(end - text));
        }

        // The length of the valid UTF-8 sequence at text, or 0.
        size_t getUtf8Length(const unsigned char *text, size_t size)
        {
            const unsigned char c = text[0];
            if (c < 0x80)
                return 1;
            size_t length = 0;
            unsigned char low = 0x80;
            unsigned char high = 0xBF;
            if (c >= 0xC2 && c <= 0xDF)
                length = 2;
            else if (c >= 0xE0 && c <= 0xEF)
            {
                length = 3;
                low = c == 0xE0 ? 0xA0 : 0x80;
                high = c == 0xED ? 0x9F : 0xBF;
            }
            else if (c >= 0xF0 && c <= 0xF4)
            {
                length = 4;
                low = c == 0xF0 ? 0x90 : 0x80;
                high = c == 0xF4 ? 0x8F : 0xBF;
            }
            if (length == 0 || length > size || text[1] < low || text[1] > high)
                return 0;
            for (size_t i = 2; i < length; ++i)
            {
                if (text[i] < 0x80 || text[i] > 0xBF)
                    return 0;
            }
            return length;
        }

        // Escaped as JSON wants; a byte that is not UTF-8 becomes U+FFFD, which JSON can hold.
        void putString(std::string &out, const std::string &text)
        {
            out += '"';
            const auto *bytes = reinterpret_cast<const unsigned char *>(text.data());
            for (size_t i = 0; i < text.size();)
            {
                const unsigned char c = bytes[i];
                const size_t length = getUtf8Length(bytes + i, text.size() - i);
                if (length == 0)
                {
                    out += "\xEF\xBF\xBD";
                    ++i;
                    continue;
                }
                if (c == '"' || c == '\\')
                {
                    out += '\\';
                    out += static_cast<char>(c);
                }
                else if (c < 0x20)
                    fmt::format_to(std::back_inserter(out), "\\u{:04x}", c);
                else
                    out.append(text, i, length);
                i += length;
            }
            out += '"';
        }

        void putKey(std::string &out, bool &first, const char *key)
        {
            out += first ? "" : ", ";
            first = false;
            out += '"';
            out += key;
            out += "\": ";
        }

        void putFloatKey(std::string &out, bool &first, const char *key, float value)
        {
            putKey(out, first, key);
            putFloat(out, value);
        }

        void putDoubleKey(std::string &out, bool &first, const char *key, double value)
        {
            putKey(out, first, key);
            putDouble(out, value);
        }

        void putBoolKey(std::string &out, bool &first, const char *key, bool value)
        {
            putKey(out, first, key);
            out += value ? "true" : "false";
        }

        void putUintKey(std::string &out, bool &first, const char *key, uint64_t value)
        {
            putKey(out, first, key);
            fmt::format_to(std::back_inserter(out), "{}", value);
        }

        void putStringKey(std::string &out, bool &first, const char *key, const std::string &value)
        {
            putKey(out, first, key);
            putString(out, value);
        }

        void putEnumKey(std::string &out, bool &first, const char *key, const EnumName *names, size_t count, uint32_t value)
        {
            putKey(out, first, key);
            out += '"';
            out += getEnumName(names, count, value);
            out += '"';
        }

        void putFloatsKey(std::string &out, bool &first, const char *key, const float *values, size_t count)
        {
            putKey(out, first, key);
            out += '[';
            for (size_t i = 0; i < count; ++i)
            {
                out += i == 0 ? "" : ", ";
                putFloat(out, values[i]);
            }
            out += ']';
        }

        void putVec2Key(std::string &out, bool &first, const char *key, const glm::vec2 &value)
        {
            const float values[] = {value.x, value.y};
            putFloatsKey(out, first, key, values, 2);
        }

        void putVec3Key(std::string &out, bool &first, const char *key, const glm::vec3 &value)
        {
            const float values[] = {value.x, value.y, value.z};
            putFloatsKey(out, first, key, values, 3);
        }

        void putVec4Key(std::string &out, bool &first, const char *key, const glm::vec4 &value)
        {
            const float values[] = {value.x, value.y, value.z, value.w};
            putFloatsKey(out, first, key, values, 4);
        }

        // x, y, z, w.
        void putQuatKey(std::string &out, bool &first, const char *key, const glm::quat &value)
        {
            const float values[] = {value.x, value.y, value.z, value.w};
            putFloatsKey(out, first, key, values, 4);
        }

        void putDvec3Key(std::string &out, bool &first, const char *key, const glm::dvec3 &value)
        {
            putKey(out, first, key);
            out += '[';
            putDouble(out, value.x);
            out += ", ";
            putDouble(out, value.y);
            out += ", ";
            putDouble(out, value.z);
            out += ']';
        }

        void putTransform(std::string &out, bool &first, const Transform &transform)
        {
            putDvec3Key(out, first, "position", transform.position);
            putQuatKey(out, first, "rotation", transform.rotation);
            putVec3Key(out, first, "scale", transform.scale);
        }

        void putAtmosphere(std::string &out, bool &first, const SkyDesc &sky)
        {
            putKey(out, first, "atmosphere");
            bool firstField = true;
            out += '{';
            putVec3Key(out, firstField, "sunDirection", sky.sunDirection);
            putFloatKey(out, firstField, "sunIntensity", sky.sunIntensity);
            putFloatKey(out, firstField, "altitude", sky.altitude);
            putFloatKey(out, firstField, "haze", sky.haze);
            putVec3Key(out, firstField, "groundColor", sky.groundColor);
            putBoolKey(out, firstField, "sunDisk", sky.sunDisk);
            out += '}';
        }

        void putFog(std::string &out, const SceneFog &fog)
        {
            bool first = true;
            out += '{';
            putBoolKey(out, first, "enabled", fog.enabled);
            putFloatKey(out, first, "visibility", fog.visibility);
            putFloatKey(out, first, "scaleHeight", fog.scaleHeight);
            putKey(out, first, "baseHeight");
            putDouble(out, fog.baseHeight);
            putVec3Key(out, first, "color", fog.color);
            putBoolKey(out, first, "fromSky", fog.fromSky);
            putFloatKey(out, first, "skyAmount", fog.skyAmount);
            out += '}';
        }

        void putEnvironment(std::string &out, const SceneFileData &data)
        {
            const SceneEnvironment &environment = data.environment;
            bool first = true;
            out += '{';
            if (!data.environmentPath.empty())
                putStringKey(out, first, "path", data.environmentPath);
            if (data.atmosphere.has_value())
                putAtmosphere(out, first, *data.atmosphere);
            putFloatKey(out, first, "intensity", environment.intensity);
            putFloatKey(out, first, "rotation", environment.rotation);
            putBoolKey(out, first, "sky", environment.sky);
            putQuatKey(out, first, "orientation", environment.orientation);
            out += '}';
        }

        void putMaterial(std::string &out, const ImportMaterial &import)
        {
            const Material &material = import.material;
            bool first = true;
            out += '{';
            putEnumKey(out, first, "type", MATERIAL_TYPES, std::size(MATERIAL_TYPES), static_cast<uint32_t>(material.type));
            putFloatsKey(out, first, "albedo", material.params + static_cast<uint32_t>(PbrParam::ALBEDO), 4);
            putFloatKey(out, first, "metallic", material.params[static_cast<uint32_t>(PbrParam::METALLIC)]);
            putFloatKey(out, first, "roughness", material.params[static_cast<uint32_t>(PbrParam::ROUGHNESS)]);
            putFloatKey(out, first, "normalScale", material.params[static_cast<uint32_t>(PbrParam::NORMAL_SCALE)]);
            putFloatKey(out, first, "occlusionStrength", material.params[static_cast<uint32_t>(PbrParam::OCCLUSION_STRENGTH)]);
            putFloatsKey(out, first, "emissive", material.params + static_cast<uint32_t>(PbrParam::EMISSIVE_FACTOR), 3);
            putFloatKey(out, first, "emissiveStrength", material.params[static_cast<uint32_t>(PbrParam::EMISSIVE_STRENGTH)]);
            putBoolKey(out, first, "doubleSided", material.doubleSided);
            putEnumKey(out, first, "alphaMode", ALPHA_MODES, std::size(ALPHA_MODES), static_cast<uint32_t>(material.alphaMode));
            putFloatKey(out, first, "alphaCutoff", material.alphaCutoff);
            putEnumKey(out, first, "blendMethod", BLEND_METHODS, std::size(BLEND_METHODS), static_cast<uint32_t>(material.blendMethod));
            putBoolKey(out, first, "clipped", material.clipped);
            // A slot is written when it samples a texture or has a texture coordinate set or a transform of its own.
            putKey(out, first, "textures");
            out += '{';
            bool firstSlot = true;
            const TextureTransform none = {};
            for (uint32_t slot = 0; slot < MAX_TEXTURE_SLOTS; ++slot)
            {
                const TextureTransform &transform = material.textureTransforms[slot];
                const bool moved = transform.offset != none.offset || transform.rotation != none.rotation || transform.scale != none.scale;
                if (import.textures[slot] < 0 && material.texCoords[slot] == 0 && !moved)
                    continue;
                putKey(out, firstSlot, TEXTURE_SLOTS[slot]);
                bool firstField = true;
                out += '{';
                if (import.textures[slot] >= 0)
                    putUintKey(out, firstField, "texture", static_cast<uint64_t>(import.textures[slot]));
                putUintKey(out, firstField, "texCoord", material.texCoords[slot]);
                putVec2Key(out, firstField, "offset", transform.offset);
                putFloatKey(out, firstField, "rotation", transform.rotation);
                putVec2Key(out, firstField, "scale", transform.scale);
                out += '}';
            }
            out += "}}";
        }

        void putEntity(std::string &out, const SceneFileEntity &entity)
        {
            bool first = true;
            out += '{';
            putStringKey(out, first, "name", entity.name);
            if (entity.mesh >= 0)
                putUintKey(out, first, "mesh", static_cast<uint64_t>(entity.mesh));
            if (entity.material >= 0)
                putUintKey(out, first, "material", static_cast<uint64_t>(entity.material));
            putTransform(out, first, entity.transform);
            if (!entity.tracks.empty())
            {
                putKey(out, first, "tracks");
                out += '[';
                for (size_t t = 0; t < entity.tracks.size(); ++t)
                {
                    const AnimationTrack &track = entity.tracks[t].track;
                    const AnimationPlay &play = track.play;
                    bool firstField = true;
                    out += t == 0 ? "{" : ", {";
                    if (play.clip == ALL_ANIMATION_CLIPS)
                        putBoolKey(out, firstField, "allClips", true);
                    else
                    {
                        if (!entity.tracks[t].clip.empty())
                            putStringKey(out, firstField, "clip", entity.tracks[t].clip);
                        putUintKey(out, firstField, "clipIndex", play.clip);
                    }
                    putDoubleKey(out, firstField, "startTime", play.startTime);
                    putFloatKey(out, firstField, "clipTime", play.clipTime);
                    putFloatKey(out, firstField, "speed", play.speed);
                    putStringKey(out, firstField, "loop", ANIMATION_LOOPS[static_cast<uint32_t>(play.loop)].name);
                    // What a track has by default is left out: a reader takes the same defaults.
                    if (play.layer != 0)
                        putUintKey(out, firstField, "layer", play.layer);
                    if (play.fadeTime != 0.0f)
                        putFloatKey(out, firstField, "fadeTime", play.fadeTime);
                    if (play.weight != 1.0f)
                        putFloatKey(out, firstField, "weight", play.weight);
                    if (track.weightTo != play.weight)
                        putFloatKey(out, firstField, "weightTo", track.weightTo);
                    if (track.weightFrom != track.weightTo)
                    {
                        putFloatKey(out, firstField, "weightFrom", track.weightFrom);
                        putDoubleKey(out, firstField, "fadeStart", track.fadeStart);
                        putDoubleKey(out, firstField, "fadeEnd", track.fadeEnd);
                    }
                    if (track.fadingOut)
                        putBoolKey(out, firstField, "fadingOut", true);
                    out += '}';
                }
                out += ']';
            }
            if (entity.hasLayers)
            {
                putKey(out, first, "layers");
                out += '[';
                for (uint32_t l = 0; l < MAX_ANIMATION_LAYERS; ++l)
                {
                    const AnimationLayerState &layer = entity.layers[l].state;
                    bool firstField = true;
                    out += l == 0 ? "{" : ", {";
                    if (layer.desc.weight != 1.0f)
                        putFloatKey(out, firstField, "weight", layer.desc.weight);
                    if (layer.desc.fadeTime != 0.0f)
                        putFloatKey(out, firstField, "fadeTime", layer.desc.fadeTime);
                    if (layer.desc.blend != AnimationBlend::OVERRIDE)
                        putStringKey(out, firstField, "blend", ANIMATION_BLENDS[static_cast<uint32_t>(layer.desc.blend)].name);
                    if (layer.desc.maskNode >= 0)
                    {
                        if (!entity.layers[l].maskNode.empty())
                            putStringKey(out, firstField, "maskNode", entity.layers[l].maskNode);
                        putUintKey(out, firstField, "maskNodeIndex", static_cast<uint64_t>(layer.desc.maskNode));
                    }
                    if (layer.weightFrom != layer.desc.weight)
                    {
                        putFloatKey(out, firstField, "weightFrom", layer.weightFrom);
                        putDoubleKey(out, firstField, "fadeStart", layer.fadeStart);
                        putDoubleKey(out, firstField, "fadeEnd", layer.fadeEnd);
                    }
                    out += '}';
                }
                out += ']';
            }
            if (entity.morphed)
                putFloatsKey(out, first, "morphWeights", entity.morphWeights.data(), entity.morphWeights.size());
            if (entity.parent >= 0)
            {
                putUintKey(out, first, "parent", static_cast<uint64_t>(entity.parent));
                if (!entity.parentNodeName.empty())
                    putStringKey(out, first, "parentNode", entity.parentNodeName);
                putUintKey(out, first, "parentNodeIndex", static_cast<uint64_t>(entity.parentNode));
            }
            if (entity.rootNode >= 0)
            {
                if (!entity.rootNodeName.empty())
                    putStringKey(out, first, "rootMotionNode", entity.rootNodeName);
                putUintKey(out, first, "rootMotionNodeIndex", static_cast<uint64_t>(entity.rootNode));
                if (entity.rootTurns)
                    putBoolKey(out, first, "rootMotionTurns", true);
            }
            if (entity.receivesDecals != DecalReceive::AUTO)
                putEnumKey(out, first, "receivesDecals", DECAL_RECEIVES, std::size(DECAL_RECEIVES), static_cast<uint32_t>(entity.receivesDecals));
            out += '}';
        }

        // Every field, so a file reads the same whatever the defaults become.
        void putDecal(std::string &out, const SceneFileDecal &decal)
        {
            const DecalDesc &desc = decal.desc;
            bool first = true;
            out += '{';
            putDvec3Key(out, first, "position", desc.position);
            putQuatKey(out, first, "rotation", desc.rotation);
            putVec3Key(out, first, "halfExtents", desc.halfExtents);
            if (decal.albedo >= 0)
                putUintKey(out, first, "albedo", static_cast<uint64_t>(decal.albedo));
            if (decal.normal >= 0)
                putUintKey(out, first, "normal", static_cast<uint64_t>(decal.normal));
            if (decal.orm >= 0)
                putUintKey(out, first, "orm", static_cast<uint64_t>(decal.orm));
            putVec4Key(out, first, "tint", desc.tint);
            putFloatKey(out, first, "opacity", desc.opacity);
            putFloatKey(out, first, "normalStrength", desc.normalStrength);
            putFloatKey(out, first, "ormStrength", desc.ormStrength);
            putFloatKey(out, first, "angleFadeStart", desc.angleFadeStart);
            putFloatKey(out, first, "angleFadeEnd", desc.angleFadeEnd);
            putFloatKey(out, first, "fadeStart", desc.fadeStart);
            putFloatKey(out, first, "fadeEnd", desc.fadeEnd);
            putDoubleKey(out, first, "priority", desc.priority);
            out += '}';
        }

        // Every field, so a file reads the same whatever the defaults become.
        void putEmitter(std::string &out, const SceneFileEmitter &emitter)
        {
            const ParticleEmitterDesc &desc = emitter.desc;
            bool first = true;
            out += '{';
            putTransform(out, first, desc.transform);
            if (emitter.parent >= 0)
            {
                putUintKey(out, first, "parent", static_cast<uint64_t>(emitter.parent));
                if (!emitter.parentNodeName.empty())
                    putStringKey(out, first, "parentNode", emitter.parentNodeName);
                if (desc.node >= 0)
                    putUintKey(out, first, "parentNodeIndex", static_cast<uint64_t>(desc.node));
            }
            putUintKey(out, first, "capacity", desc.capacity);
            putUintKey(out, first, "seed", desc.seed);
            putFloatKey(out, first, "rate", desc.rate);
            putKey(out, first, "bursts");
            out += '[';
            for (uint32_t b = 0; b < desc.burstCount; ++b)
            {
                bool firstField = true;
                out += b == 0 ? "{" : ", {";
                putFloatKey(out, firstField, "time", desc.bursts[b].time);
                putUintKey(out, firstField, "count", desc.bursts[b].count);
                putUintKey(out, firstField, "cycles", desc.bursts[b].cycles);
                putFloatKey(out, firstField, "interval", desc.bursts[b].interval);
                out += '}';
            }
            out += ']';
            putEnumKey(out, first, "shape", PARTICLE_SHAPES, std::size(PARTICLE_SHAPES), static_cast<uint32_t>(desc.shape));
            putVec3Key(out, first, "shapeSize", desc.shapeSize);
            putFloatKey(out, first, "coneAngle", desc.coneAngle);
            if (desc.shape == ParticleShape::MESH)
            {
                putFloatsKey(out, first, "meshPositions", reinterpret_cast<const float *>(emitter.meshPositions.data()), emitter.meshPositions.size() * 3);
                putKey(out, first, "meshIndices");
                out += '[';
                for (size_t i = 0; i < emitter.meshIndices.size(); ++i)
                    fmt::format_to(std::back_inserter(out), "{}{}", i == 0 ? "" : ", ", emitter.meshIndices[i]);
                out += ']';
            }
            putVec2Key(out, first, "speed", desc.speed);
            putVec2Key(out, first, "lifetime", desc.lifetime);
            putVec2Key(out, first, "size", desc.size);
            putVec2Key(out, first, "spin", desc.spin);
            putBoolKey(out, first, "randomRotation", desc.randomRotation);
            putFloatKey(out, first, "inheritVelocity", desc.inheritVelocity);
            putVec3Key(out, first, "gravity", desc.gravity);
            putFloatKey(out, first, "drag", desc.drag);
            putFloatKey(out, first, "noiseStrength", desc.noiseStrength);
            putFloatKey(out, first, "noiseScale", desc.noiseScale);
            putFloatKey(out, first, "noiseSpeed", desc.noiseSpeed);
            putEnumKey(out, first, "collision", PARTICLE_COLLISIONS, std::size(PARTICLE_COLLISIONS), static_cast<uint32_t>(desc.collision));
            putFloatKey(out, first, "bounce", desc.bounce);
            putEnumKey(out, first, "blend", PARTICLE_BLENDS, std::size(PARTICLE_BLENDS), static_cast<uint32_t>(desc.blend));
            if (emitter.texture >= 0)
                putUintKey(out, first, "texture", static_cast<uint64_t>(emitter.texture));
            putUintKey(out, first, "flipbookColumns", desc.flipbookColumns);
            putUintKey(out, first, "flipbookRows", desc.flipbookRows);
            putUintKey(out, first, "flipbookFrames", desc.flipbookFrames);
            putFloatKey(out, first, "flipbookFps", desc.flipbookFps);
            putKey(out, first, "colors");
            out += '[';
            for (uint32_t k = 0; k < desc.colorCount; ++k)
            {
                bool firstField = true;
                out += k == 0 ? "{" : ", {";
                putFloatKey(out, firstField, "time", desc.colors[k].time);
                putVec4Key(out, firstField, "color", desc.colors[k].color);
                out += '}';
            }
            out += ']';
            putKey(out, first, "sizes");
            out += '[';
            for (uint32_t k = 0; k < desc.sizeCount; ++k)
            {
                bool firstField = true;
                out += k == 0 ? "{" : ", {";
                putFloatKey(out, firstField, "time", desc.sizes[k].time);
                putFloatKey(out, firstField, "size", desc.sizes[k].size);
                out += '}';
            }
            out += ']';
            putFloatKey(out, first, "intensity", desc.intensity);
            putFloatKey(out, first, "softness", desc.softness);
            putFloatKey(out, first, "stretch", desc.stretch);
            out += '}';
        }

        void putCamera(std::string &out, const SceneFileCamera &camera)
        {
            bool first = true;
            out += '{';
            putKey(out, first, "projection");
            out += '{';
            bool firstField = true;
            const CameraProjection &projection = camera.projection;
            putEnumKey(out, firstField, "type", PROJECTION_TYPES, std::size(PROJECTION_TYPES), static_cast<uint32_t>(projection.type));
            if (projection.type == CameraProjection::Type::PERSPECTIVE)
            {
                putFloatKey(out, firstField, "fovY", projection.perspective.fovY);
                putFloatKey(out, firstField, "aspect", projection.perspective.aspect);
                putFloatKey(out, firstField, "nearZ", projection.perspective.nearZ);
                // An infinite far plane is written as 0, which means the same (JSON has no infinity).
                putFloatKey(out, firstField, "farZ", std::isinf(projection.perspective.farZ) ? 0.0f : projection.perspective.farZ);
            }
            else
            {
                putFloatKey(out, firstField, "left", projection.orthographic.left);
                putFloatKey(out, firstField, "right", projection.orthographic.right);
                putFloatKey(out, firstField, "bottom", projection.orthographic.bottom);
                putFloatKey(out, firstField, "top", projection.orthographic.top);
                putFloatKey(out, firstField, "nearZ", projection.orthographic.nearZ);
                putFloatKey(out, firstField, "farZ", projection.orthographic.farZ);
            }
            out += '}';
            putTransform(out, first, camera.transform);
            if (camera.hasController)
            {
                const CameraController &controller = camera.controller;
                putKey(out, first, "controller");
                out += '{';
                firstField = true;
                putEnumKey(out, firstField, "type", CONTROLLER_TYPES, std::size(CONTROLLER_TYPES), static_cast<uint32_t>(controller.type));
                if (controller.type == CameraController::Type::TRACK_BALL)
                {
                    putFloatKey(out, firstField, "radius", controller.trackBall.radius);
                    putDvec3Key(out, firstField, "center", controller.trackBall.center);
                    putFloatKey(out, firstField, "orbitSensitivity", controller.trackBall.orbitSensitivity);
                    putEnumKey(out, firstField, "style", ORBIT_STYLES, std::size(ORBIT_STYLES), static_cast<uint32_t>(controller.trackBall.style));
                    putVec3Key(out, firstField, "up", controller.trackBall.up);
                }
                else if (controller.type == CameraController::Type::FREE_FLY)
                {
                    putFloatKey(out, firstField, "yaw", controller.freeFly.yaw);
                    putFloatKey(out, firstField, "pitch", controller.freeFly.pitch);
                    putFloatKey(out, firstField, "speed", controller.freeFly.speed);
                    putFloatKey(out, firstField, "lookSensitivity", controller.freeFly.lookSensitivity);
                    putVec3Key(out, firstField, "up", controller.freeFly.up);
                }
                putFloatKey(out, firstField, "easingSpeed", controller.easingSpeed);
                out += '}';
            }
            putFloatKey(out, first, "exposure", camera.exposure);
            if (camera.autoExposure != AutoExposure{})
            {
                putKey(out, first, "autoExposure");
                out += '{';
                firstField = true;
                putBoolKey(out, firstField, "enabled", camera.autoExposure.enabled);
                putFloatKey(out, firstField, "minimum", camera.autoExposure.minimum);
                putFloatKey(out, firstField, "maximum", camera.autoExposure.maximum);
                putFloatKey(out, firstField, "brightenSeconds", camera.autoExposure.brightenSeconds);
                putFloatKey(out, firstField, "darkenSeconds", camera.autoExposure.darkenSeconds);
                out += '}';
            }
            putFloatKey(out, first, "bloomStrength", camera.bloomStrength);
            if (camera.ambientOcclusion != AmbientOcclusion{})
            {
                putKey(out, first, "ambientOcclusion");
                out += '{';
                firstField = true;
                putFloatKey(out, firstField, "radius", camera.ambientOcclusion.radius);
                putFloatKey(out, firstField, "strength", camera.ambientOcclusion.strength);
                out += '}';
            }
            if (camera.environmentShadows != EnvironmentShadows{})
            {
                putKey(out, first, "environmentShadows");
                out += '{';
                firstField = true;
                putFloatKey(out, firstField, "distance", camera.environmentShadows.distance);
                putFloatKey(out, firstField, "strength", camera.environmentShadows.strength);
                out += '}';
            }
            if (camera.grid != Grid{})
            {
                const Grid &grid = camera.grid;
                putKey(out, first, "grid");
                out += '{';
                firstField = true;
                putBoolKey(out, firstField, "enabled", grid.enabled);
                putDvec3Key(out, firstField, "origin", grid.origin);
                putQuatKey(out, firstField, "orientation", grid.orientation);
                putDoubleKey(out, firstField, "cellSize", grid.cellSize);
                putUintKey(out, firstField, "subdivisions", grid.subdivisions);
                putVec2Key(out, firstField, "extent", grid.extent);
                putVec4Key(out, firstField, "minorColor", grid.minorColor);
                putVec4Key(out, firstField, "majorColor", grid.majorColor);
                putFloatKey(out, firstField, "lineWidth", grid.lineWidth);
                putFloatKey(out, firstField, "majorLineWidth", grid.majorLineWidth);
                putBoolKey(out, firstField, "axes", grid.axes);
                putVec4Key(out, firstField, "xAxisColor", grid.xAxisColor);
                putVec4Key(out, firstField, "zAxisColor", grid.zAxisColor);
                putFloatKey(out, firstField, "fadeDistance", grid.fadeDistance);
                out += '}';
            }
            if (camera.clipPlanes.count > 0)
            {
                putKey(out, first, "clipPlanes");
                out += '[';
                for (uint32_t i = 0; i < camera.clipPlanes.count; ++i)
                {
                    firstField = true;
                    out += i == 0 ? "{" : ", {";
                    putDvec3Key(out, firstField, "point", camera.clipPlanes.planes[i].point);
                    putVec3Key(out, firstField, "normal", camera.clipPlanes.planes[i].normal);
                    out += '}';
                }
                out += ']';
            }
            if (camera.sectionFill != SectionFill{})
            {
                const SectionFill &fill = camera.sectionFill;
                putKey(out, first, "sectionFill");
                out += '{';
                firstField = true;
                putBoolKey(out, firstField, "enabled", fill.enabled);
                putVec4Key(out, firstField, "hatchColor", fill.hatchColor);
                putFloatKey(out, firstField, "hatchSpacing", fill.hatchSpacing);
                putFloatKey(out, firstField, "hatchWidth", fill.hatchWidth);
                out += '}';
            }
            out += '}';
        }

        void putLight(std::string &out, const Light &light)
        {
            bool first = true;
            out += '{';
            putEnumKey(out, first, "type", LIGHT_TYPES, std::size(LIGHT_TYPES), static_cast<uint32_t>(light.type));
            putVec3Key(out, first, "color", light.color);
            putFloatKey(out, first, "intensity", light.intensity);
            putFloatKey(out, first, "range", light.range);
            putDvec3Key(out, first, "position", light.position);
            putVec3Key(out, first, "direction", light.direction);
            putFloatKey(out, first, "innerConeAngle", light.innerConeAngle);
            putFloatKey(out, first, "outerConeAngle", light.outerConeAngle);
            out += '}';
        }

        // ---- checking the data before it is written ----

        bool isFinite(const float *values, size_t count)
        {
            for (size_t i = 0; i < count; ++i)
            {
                if (!std::isfinite(values[i]))
                    return false;
            }
            return true;
        }

        bool isFinite(const Transform &transform)
        {
            const float values[] = {transform.rotation.x, transform.rotation.y, transform.rotation.z, transform.rotation.w, transform.scale.x, transform.scale.y, transform.scale.z};
            return std::isfinite(transform.position.x) && std::isfinite(transform.position.y) && std::isfinite(transform.position.z) && isFinite(values, std::size(values));
        }

        // Each failure names what holds the value; the saved data comes from the renderer, so this is rare.
        bool checkFinite(const SceneFileData &data, std::string &error)
        {
            const SceneEnvironment &environment = data.environment;
            const float environmentValues[] = {environment.intensity, environment.rotation, environment.orientation.x, environment.orientation.y, environment.orientation.z, environment.orientation.w};
            if (!std::isfinite(data.animationTime) || !isFinite(environmentValues, std::size(environmentValues)))
            {
                error = "the animation time or the environment's settings are not finite";
                return false;
            }
            if (!checkFog(data.fog))
            {
                error = "the fog's settings are out of range";
                return false;
            }
            for (size_t i = 0; i < data.materials.size(); ++i)
            {
                const Material &material = data.materials[i].material;
                bool finite = isFinite(material.params, MAX_PARAM_SLOTS) && std::isfinite(material.alphaCutoff);
                for (const TextureTransform &transform : material.textureTransforms)
                {
                    const float values[] = {transform.offset.x, transform.offset.y, transform.rotation, transform.scale.x, transform.scale.y};
                    finite = finite && isFinite(values, std::size(values));
                }
                if (!finite)
                {
                    error = fmt::format("material {} has a value that is not finite", i);
                    return false;
                }
            }
            for (const SceneFileEntity &entity : data.entities)
            {
                // A reader refuses longer strings, so a save does too.
                bool longName = entity.name.size() > SCENE_FILE_MAX_STRING;
                bool playFinite = true;
                for (const SceneFileTrack &saved : entity.tracks)
                {
                    const AnimationTrack &track = saved.track;
                    const double values[] = {track.play.startTime, track.play.clipTime, track.play.speed, track.play.fadeTime, track.play.weight, track.weightFrom,
                                             track.weightTo, track.fadeStart, track.fadeEnd};
                    longName = longName || saved.clip.size() > SCENE_FILE_MAX_STRING;
                    playFinite = playFinite && std::all_of(std::begin(values), std::end(values), [](double value)
                                                           { return std::isfinite(value); });
                }
                for (const SceneFileLayer &saved : entity.layers)
                {
                    const AnimationLayerState &layer = saved.state;
                    const double values[] = {layer.desc.weight, layer.desc.fadeTime, layer.weightFrom, layer.fadeStart, layer.fadeEnd};
                    longName = longName || saved.maskNode.size() > SCENE_FILE_MAX_STRING;
                    playFinite = playFinite && std::all_of(std::begin(values), std::end(values), [](double value)
                                                           { return std::isfinite(value); });
                }
                if (longName)
                {
                    error = fmt::format("entity '{}...' has a name, clip name or node name longer than {} bytes", entity.name.substr(0, 32), SCENE_FILE_MAX_STRING);
                    return false;
                }
                if (!isFinite(entity.transform) || !playFinite || !isFinite(entity.morphWeights.data(), entity.morphWeights.size()))
                {
                    error = fmt::format("entity '{}' has a transform, animation or morph weight that is not finite", entity.name);
                    return false;
                }
            }
            for (size_t i = 0; i < data.cameras.size(); ++i)
            {
                const SceneFileCamera &camera = data.cameras[i];
                const CameraProjection &projection = camera.projection;
                const Grid &grid = camera.grid;
                float perspective[] = {projection.perspective.fovY, projection.perspective.aspect, projection.perspective.nearZ, projection.perspective.farZ};
                if (std::isinf(perspective[3]))
                    perspective[3] = 0.0f;
                const float orthographic[] = {projection.orthographic.left, projection.orthographic.right, projection.orthographic.bottom, projection.orthographic.top, projection.orthographic.nearZ, projection.orthographic.farZ};
                const bool projectionFinite = projection.type == CameraProjection::Type::PERSPECTIVE ? isFinite(perspective, std::size(perspective)) : isFinite(orthographic, std::size(orthographic));
                const CameraController &controller = camera.controller;
                bool controllerFinite = std::isfinite(controller.easingSpeed);
                if (controller.type == CameraController::Type::TRACK_BALL)
                {
                    const float values[] = {controller.trackBall.radius, controller.trackBall.orbitSensitivity, controller.trackBall.up.x, controller.trackBall.up.y, controller.trackBall.up.z};
                    const glm::dvec3 &center = controller.trackBall.center;
                    controllerFinite = controllerFinite && isFinite(values, std::size(values)) && std::isfinite(center.x) && std::isfinite(center.y) && std::isfinite(center.z);
                }
                else if (controller.type == CameraController::Type::FREE_FLY)
                {
                    const float values[] = {controller.freeFly.yaw, controller.freeFly.pitch, controller.freeFly.speed, controller.freeFly.lookSensitivity, controller.freeFly.up.x, controller.freeFly.up.y, controller.freeFly.up.z};
                    controllerFinite = controllerFinite && isFinite(values, std::size(values));
                }
                const float gridValues[] = {grid.orientation.x, grid.orientation.y, grid.orientation.z, grid.orientation.w, grid.extent.x, grid.extent.y, grid.minorColor.x, grid.minorColor.y,
                                            grid.minorColor.z, grid.minorColor.w, grid.majorColor.x, grid.majorColor.y, grid.majorColor.z, grid.majorColor.w, grid.lineWidth, grid.majorLineWidth,
                                            grid.xAxisColor.x, grid.xAxisColor.y, grid.xAxisColor.z, grid.xAxisColor.w, grid.zAxisColor.x, grid.zAxisColor.y, grid.zAxisColor.z, grid.zAxisColor.w,
                                            grid.fadeDistance};
                const bool gridFinite = isFinite(gridValues, std::size(gridValues)) && std::isfinite(grid.origin.x) && std::isfinite(grid.origin.y) && std::isfinite(grid.origin.z) && std::isfinite(grid.cellSize);
                const AutoExposure &metering = camera.autoExposure;
                const float values[] = {camera.exposure, metering.minimum, metering.maximum, metering.brightenSeconds, metering.darkenSeconds, camera.bloomStrength, camera.ambientOcclusion.radius,
                                        camera.ambientOcclusion.strength, camera.environmentShadows.distance, camera.environmentShadows.strength};
                if (!projectionFinite || !isFinite(camera.transform) || (camera.hasController && !controllerFinite) || !isFinite(values, std::size(values)) || !gridFinite)
                {
                    error = fmt::format("camera {} has a value that is not finite", i);
                    return false;
                }
            }
            for (size_t i = 0; i < data.lights.size(); ++i)
            {
                const Light &light = data.lights[i];
                const float values[] = {light.color.x, light.color.y, light.color.z, light.intensity, light.range, light.direction.x, light.direction.y, light.direction.z, light.innerConeAngle, light.outerConeAngle};
                if (!isFinite(values, std::size(values)) || !std::isfinite(light.position.x) || !std::isfinite(light.position.y) || !std::isfinite(light.position.z))
                {
                    error = fmt::format("light {} has a value that is not finite", i);
                    return false;
                }
            }
            for (size_t i = 0; i < data.emitters.size(); ++i)
            {
                const SceneFileEmitter &emitter = data.emitters[i];
                const ParticleEmitterDesc &desc = emitter.desc;
                const float values[] = {desc.rate, desc.shapeSize.x, desc.shapeSize.y, desc.shapeSize.z, desc.coneAngle, desc.speed.x, desc.speed.y,
                                        desc.lifetime.x, desc.lifetime.y, desc.size.x, desc.size.y, desc.spin.x, desc.spin.y, desc.inheritVelocity,
                                        desc.gravity.x, desc.gravity.y, desc.gravity.z, desc.drag, desc.noiseStrength, desc.noiseScale, desc.noiseSpeed,
                                        desc.bounce, desc.flipbookFps, desc.intensity, desc.softness, desc.stretch};
                bool finite = isFinite(values, std::size(values)) && isFinite(desc.transform) && isFinite(reinterpret_cast<const float *>(emitter.meshPositions.data()), emitter.meshPositions.size() * 3);
                for (uint32_t b = 0; b < desc.burstCount && b < MAX_PARTICLE_BURSTS; ++b)
                    finite = finite && std::isfinite(desc.bursts[b].time) && std::isfinite(desc.bursts[b].interval);
                for (uint32_t k = 0; k < desc.colorCount && k < MAX_PARTICLE_CURVE_KEYS; ++k)
                    finite = finite && std::isfinite(desc.colors[k].time) && isFinite(&desc.colors[k].color.x, 4);
                for (uint32_t k = 0; k < desc.sizeCount && k < MAX_PARTICLE_CURVE_KEYS; ++k)
                    finite = finite && std::isfinite(desc.sizes[k].time) && std::isfinite(desc.sizes[k].size);
                if (!finite)
                {
                    error = fmt::format("emitter {} has a value that is not finite", i);
                    return false;
                }
            }
            for (size_t i = 0; i < data.decals.size(); ++i)
            {
                const DecalDesc &desc = data.decals[i].desc;
                const float values[] = {desc.rotation.x, desc.rotation.y, desc.rotation.z, desc.rotation.w, desc.halfExtents.x, desc.halfExtents.y, desc.halfExtents.z,
                                        desc.tint.x, desc.tint.y, desc.tint.z, desc.tint.w, desc.opacity, desc.normalStrength, desc.ormStrength,
                                        desc.angleFadeStart, desc.angleFadeEnd, desc.fadeStart, desc.fadeEnd};
                if (!isFinite(values, std::size(values)) || !std::isfinite(desc.position.x) || !std::isfinite(desc.position.y) || !std::isfinite(desc.position.z))
                {
                    error = fmt::format("decal {} has a value that is not finite", i);
                    return false;
                }
            }
            return true;
        }

        // ---- reading ----

        bool fail(Reader &reader, const char *key, const std::string &message)
        {
            std::string where = reader.section;
            if (reader.index != SIZE_MAX)
                where += fmt::format("[{}]", reader.index);
            if (reader.group != nullptr)
                where += fmt::format(".{}", reader.group);
            if (key != nullptr)
                where += where.empty() ? key : fmt::format(".{}", key);
            reader.error = where.empty() ? message : fmt::format("{}: {}", where, message);
            return false;
        }

        // Null when the key is missing: the value keeps its default.
        const Json *find(const Json &object, const char *key)
        {
            const auto it = object.find(key);
            return it == object.end() ? nullptr : &*it;
        }

        bool readDouble(const Json &value, Reader &reader, const char *key, double &out)
        {
            if (!value.is_number())
                return fail(reader, key, "expected a number");
            const double number = value.get<double>();
            if (!std::isfinite(number))
                return fail(reader, key, "the number is not finite");
            out = number;
            return true;
        }

        bool readFloat(const Json &value, Reader &reader, const char *key, float &out)
        {
            double number = 0.0;
            if (!readDouble(value, reader, key, number))
                return false;
            // From FLT_MAX and half its step up, a double rounds to infinity.
            if (std::fabs(number) >= static_cast<double>(FLT_MAX) + std::ldexp(1.0, 103))
                return fail(reader, key, "the number is too large for a float");
            out = static_cast<float>(number);
            return true;
        }

        bool readFloats(const Json &value, Reader &reader, const char *key, float *out, size_t count)
        {
            if (!value.is_array() || value.size() != count)
                return fail(reader, key, fmt::format("expected an array of {} numbers", count));
            for (size_t i = 0; i < count; ++i)
            {
                if (!readFloat(value[i], reader, key, out[i]))
                    return false;
            }
            return true;
        }

        bool readUint(const Json &value, Reader &reader, const char *key, uint64_t limit, uint32_t &out)
        {
            if (!value.is_number_unsigned() && !(value.is_number_integer() && value.get<int64_t>() >= 0))
                return fail(reader, key, "expected a whole number of 0 or more");
            const uint64_t number = value.get<uint64_t>();
            if (number >= limit)
                return fail(reader, key, fmt::format("{} is out of range (less than {})", number, limit));
            out = static_cast<uint32_t>(number);
            return true;
        }

        bool readBool(const Json &value, Reader &reader, const char *key, bool &out)
        {
            if (!value.is_boolean())
                return fail(reader, key, "expected true or false");
            out = value.get<bool>();
            return true;
        }

        bool readString(const Json &value, Reader &reader, const char *key, std::string &out)
        {
            if (!value.is_string())
                return fail(reader, key, "expected a string");
            const std::string &text = value.get_ref<const std::string &>();
            if (text.size() > SCENE_FILE_MAX_STRING)
                return fail(reader, key, fmt::format("the string is longer than {} bytes", SCENE_FILE_MAX_STRING));
            out = text;
            return true;
        }

        bool readEnum(const Json &value, Reader &reader, const char *key, const EnumName *names, size_t count, uint32_t &out)
        {
            if (!value.is_string())
                return fail(reader, key, "expected a string");
            const std::string &text = value.get_ref<const std::string &>();
            for (size_t i = 0; i < count; ++i)
            {
                if (text == names[i].name)
                {
                    out = names[i].value;
                    return true;
                }
            }
            std::string known;
            for (size_t i = 0; i < count; ++i)
                known += fmt::format("{}{}", i == 0 ? "" : ", ", names[i].name);
            return fail(reader, key, fmt::format("unknown value (one of {})", known));
        }

        bool readPath(const Json &value, Reader &reader, const char *key, std::string &out)
        {
            std::string text;
            std::string error;
            if (!readString(value, reader, key, text))
                return false;
            if (!checkScenePath(text, out, error))
                return fail(reader, key, error);
            return true;
        }

        // The optional keys: a missing one keeps the value's default.
        bool readOptional(const Json &object, Reader &reader, const char *key, float &out)
        {
            const Json *value = find(object, key);
            return value == nullptr || readFloat(*value, reader, key, out);
        }

        bool readOptional(const Json &object, Reader &reader, const char *key, double &out)
        {
            const Json *value = find(object, key);
            return value == nullptr || readDouble(*value, reader, key, out);
        }

        bool readOptional(const Json &object, Reader &reader, const char *key, bool &out)
        {
            const Json *value = find(object, key);
            return value == nullptr || readBool(*value, reader, key, out);
        }

        bool readOptional(const Json &object, Reader &reader, const char *key, glm::vec2 &out)
        {
            const Json *value = find(object, key);
            float values[2] = {out.x, out.y};
            if (value == nullptr)
                return true;
            if (!readFloats(*value, reader, key, values, 2))
                return false;
            out = glm::vec2(values[0], values[1]);
            return true;
        }

        bool readOptional(const Json &object, Reader &reader, const char *key, glm::vec3 &out)
        {
            const Json *value = find(object, key);
            float values[3] = {};
            if (value == nullptr)
                return true;
            if (!readFloats(*value, reader, key, values, 3))
                return false;
            out = glm::vec3(values[0], values[1], values[2]);
            return true;
        }

        bool readOptional(const Json &object, Reader &reader, const char *key, glm::vec4 &out)
        {
            const Json *value = find(object, key);
            float values[4] = {};
            if (value == nullptr)
                return true;
            if (!readFloats(*value, reader, key, values, 4))
                return false;
            out = glm::vec4(values[0], values[1], values[2], values[3]);
            return true;
        }

        bool readOptional(const Json &object, Reader &reader, const char *key, glm::quat &out)
        {
            const Json *value = find(object, key);
            float values[4] = {};
            if (value == nullptr)
                return true;
            if (!readFloats(*value, reader, key, values, 4))
                return false;
            out = glm::quat(values[3], values[0], values[1], values[2]);
            return true;
        }

        bool readOptional(const Json &object, Reader &reader, const char *key, glm::dvec3 &out)
        {
            const Json *value = find(object, key);
            if (value == nullptr)
                return true;
            if (!value->is_array() || value->size() != 3)
                return fail(reader, key, "expected an array of 3 numbers");
            for (glm::length_t i = 0; i < 3; ++i)
            {
                if (!readDouble((*value)[static_cast<size_t>(i)], reader, key, out[i]))
                    return false;
            }
            return true;
        }

        bool readOptionalEnum(const Json &object, Reader &reader, const char *key, const EnumName *names, size_t count, uint32_t &out)
        {
            const Json *value = find(object, key);
            return value == nullptr || readEnum(*value, reader, key, names, count, out);
        }

        // An array of objects, at most limit long; a missing key is an empty array.
        bool readList(const Json &root, Reader &reader, const char *key, size_t limit, const Json *&list)
        {
            list = find(root, key);
            if (list == nullptr)
                return true;
            if (!list->is_array())
                return fail(reader, key, "expected an array");
            if (list->size() > limit)
                return fail(reader, key, fmt::format("{} items, more than the {} a scene can hold", list->size(), limit));
            for (size_t i = 0; i < list->size(); ++i)
            {
                if (!(*list)[i].is_object())
                {
                    reader.section = key;
                    reader.index = i;
                    return fail(reader, nullptr, "expected an object");
                }
            }
            return true;
        }

        bool readObject(const Json &object, Reader &reader, const char *key, const Json *&out)
        {
            out = find(object, key);
            if (out != nullptr && !out->is_object())
                return fail(reader, key, "expected an object");
            return true;
        }

        bool readTransform(const Json &object, Reader &reader, Transform &transform)
        {
            return readOptional(object, reader, "position", transform.position) && readOptional(object, reader, "rotation", transform.rotation) &&
                   readOptional(object, reader, "scale", transform.scale);
        }

        bool readEnvironment(const Json &object, Reader &reader, SceneFileData &data)
        {
            reader.section = "environment";
            const Json *path = find(object, "path");
            if (path != nullptr && !readPath(*path, reader, "path", data.environmentPath))
                return false;
            const Json *atmosphere = nullptr;
            if (!readObject(object, reader, "atmosphere", atmosphere))
                return false;
            if (atmosphere != nullptr)
            {
                if (path != nullptr)
                    return fail(reader, "atmosphere", "an environment has a path or an atmosphere, not both");
                SkyDesc &sky = data.atmosphere.emplace();
                reader.section = "environment.atmosphere";
                if (!readOptional(*atmosphere, reader, "sunDirection", sky.sunDirection) || !readOptional(*atmosphere, reader, "sunIntensity", sky.sunIntensity) ||
                    !readOptional(*atmosphere, reader, "altitude", sky.altitude) || !readOptional(*atmosphere, reader, "haze", sky.haze) ||
                    !readOptional(*atmosphere, reader, "groundColor", sky.groundColor) || !readOptional(*atmosphere, reader, "sunDisk", sky.sunDisk))
                    return false;
                if (!(glm::length(sky.sunDirection) > 0.0f))
                    return fail(reader, "sunDirection", "must not be 0");
                if (!(sky.sunIntensity >= 0.0f))
                    return fail(reader, "sunIntensity", "must be 0 or more");
                if (!(sky.altitude >= 0.0f))
                    return fail(reader, "altitude", "must be 0 or more");
                if (!(sky.haze >= 0.0f))
                    return fail(reader, "haze", "must be 0 or more");
                if (!glm::all(glm::greaterThanEqual(sky.groundColor, glm::vec3(0.0f))) || !glm::all(glm::lessThanEqual(sky.groundColor, glm::vec3(1.0f))))
                    return fail(reader, "groundColor", "must be from 0 to 1");
                reader.section = "environment";
            }
            SceneEnvironment &environment = data.environment;
            if (!readOptional(object, reader, "intensity", environment.intensity) || !readOptional(object, reader, "rotation", environment.rotation) ||
                !readOptional(object, reader, "sky", environment.sky) || !readOptional(object, reader, "orientation", environment.orientation))
                return false;
            if (environment.intensity < 0.0f)
                return fail(reader, "intensity", "must be 0 or more");
            return true;
        }

        bool readFog(const Json &object, Reader &reader, SceneFog &fog)
        {
            reader = {};
            reader.section = "fog";
            if (!readOptional(object, reader, "enabled", fog.enabled) || !readOptional(object, reader, "visibility", fog.visibility) ||
                !readOptional(object, reader, "scaleHeight", fog.scaleHeight) || !readOptional(object, reader, "baseHeight", fog.baseHeight) || !readOptional(object, reader, "color", fog.color) ||
                !readOptional(object, reader, "fromSky", fog.fromSky) || !readOptional(object, reader, "skyAmount", fog.skyAmount))
                return false;
            if (!(fog.visibility > 0.0f))
                return fail(reader, "visibility", "must be over 0");
            if (fog.scaleHeight < 0.0f)
                return fail(reader, "scaleHeight", "must be 0 or more");
            if (!glm::all(glm::greaterThanEqual(fog.color, glm::vec3(0.0f))))
                return fail(reader, "color", "must be 0 or more");
            if (!(fog.skyAmount >= 0.0f && fog.skyAmount <= 1.0f))
                return fail(reader, "skyAmount", "must be from 0 to 1");
            return true;
        }

        bool readMaterial(const Json &object, Reader &reader, size_t textureCount, ImportMaterial &import)
        {
            Material &material = import.material;
            material.type = MaterialType::PBR;
            float *params = material.params;
            params[static_cast<uint32_t>(PbrParam::ALBEDO)] = 1.0f;
            params[static_cast<uint32_t>(PbrParam::ALBEDO) + 1] = 1.0f;
            params[static_cast<uint32_t>(PbrParam::ALBEDO) + 2] = 1.0f;
            params[static_cast<uint32_t>(PbrParam::ALBEDO) + 3] = 1.0f;
            params[static_cast<uint32_t>(PbrParam::ROUGHNESS)] = 1.0f;
            params[static_cast<uint32_t>(PbrParam::NORMAL_SCALE)] = 1.0f;
            params[static_cast<uint32_t>(PbrParam::OCCLUSION_STRENGTH)] = 1.0f;
            params[static_cast<uint32_t>(PbrParam::EMISSIVE_STRENGTH)] = 1.0f;

            uint32_t type = static_cast<uint32_t>(material.type);
            uint32_t alphaMode = static_cast<uint32_t>(material.alphaMode);
            uint32_t blendMethod = static_cast<uint32_t>(material.blendMethod);
            const Json *albedo = find(object, "albedo");
            const Json *emissive = find(object, "emissive");
            if (!readOptionalEnum(object, reader, "type", MATERIAL_TYPES, std::size(MATERIAL_TYPES), type) ||
                (albedo != nullptr && !readFloats(*albedo, reader, "albedo", params + static_cast<uint32_t>(PbrParam::ALBEDO), 4)) ||
                !readOptional(object, reader, "metallic", params[static_cast<uint32_t>(PbrParam::METALLIC)]) ||
                !readOptional(object, reader, "roughness", params[static_cast<uint32_t>(PbrParam::ROUGHNESS)]) ||
                !readOptional(object, reader, "normalScale", params[static_cast<uint32_t>(PbrParam::NORMAL_SCALE)]) ||
                !readOptional(object, reader, "occlusionStrength", params[static_cast<uint32_t>(PbrParam::OCCLUSION_STRENGTH)]) ||
                (emissive != nullptr && !readFloats(*emissive, reader, "emissive", params + static_cast<uint32_t>(PbrParam::EMISSIVE_FACTOR), 3)) ||
                !readOptional(object, reader, "emissiveStrength", params[static_cast<uint32_t>(PbrParam::EMISSIVE_STRENGTH)]) ||
                !readOptional(object, reader, "doubleSided", material.doubleSided) || !readOptionalEnum(object, reader, "alphaMode", ALPHA_MODES, std::size(ALPHA_MODES), alphaMode) ||
                !readOptional(object, reader, "alphaCutoff", material.alphaCutoff) ||
                !readOptionalEnum(object, reader, "blendMethod", BLEND_METHODS, std::size(BLEND_METHODS), blendMethod) || !readOptional(object, reader, "clipped", material.clipped))
                return false;
            material.type = static_cast<MaterialType>(type);
            material.alphaMode = static_cast<AlphaMode>(alphaMode);
            material.blendMethod = static_cast<BlendMethod>(blendMethod);

            const Json *textures = nullptr;
            if (!readObject(object, reader, "textures", textures))
                return false;
            if (textures == nullptr)
                return true;
            for (uint32_t slot = 0; slot < MAX_TEXTURE_SLOTS; ++slot)
            {
                const Json *texture = nullptr;
                reader.group = "textures";
                if (!readObject(*textures, reader, TEXTURE_SLOTS[slot], texture))
                    return false;
                if (texture == nullptr)
                    continue;
                reader.group = TEXTURE_SLOTS[slot];
                const Json *index = find(*texture, "texture");
                uint32_t textureIndex = 0;
                if (index != nullptr && !readUint(*index, reader, "texture", textureCount, textureIndex))
                    return false;
                import.textures[slot] = index != nullptr ? static_cast<int32_t>(textureIndex) : -1;
                const Json *texCoord = find(*texture, "texCoord");
                TextureTransform &transform = material.textureTransforms[slot];
                if ((texCoord != nullptr && !readUint(*texCoord, reader, "texCoord", MAX_VERTEX_UV_SETS, material.texCoords[slot])) ||
                    !readOptional(*texture, reader, "offset", transform.offset) || !readOptional(*texture, reader, "rotation", transform.rotation) ||
                    !readOptional(*texture, reader, "scale", transform.scale))
                    return false;
            }
            reader.group = nullptr;
            return true;
        }

        // A version 1 file of before the tracks: one clip on layer 0, at its full weight.
        bool readAnimation(const Json &object, Reader &reader, SceneFileEntity &entity)
        {
            reader.group = "animation";
            SceneFileTrack saved;
            AnimationPlay &play = saved.track.play;
            bool allClips = false;
            bool loop = true;
            const Json *clip = find(object, "clip");
            const Json *clipIndex = find(object, "clipIndex");
            if (!readOptional(object, reader, "allClips", allClips) || (clip != nullptr && !readString(*clip, reader, "clip", saved.clip)) ||
                (clipIndex != nullptr && !readUint(*clipIndex, reader, "clipIndex", ALL_ANIMATION_CLIPS, play.clip)) || !readOptional(object, reader, "startTime", play.startTime) ||
                !readOptional(object, reader, "clipTime", play.clipTime) || !readOptional(object, reader, "speed", play.speed) || !readOptional(object, reader, "loop", loop))
                return false;
            if (allClips)
                play.clip = ALL_ANIMATION_CLIPS;
            play.loop = loop ? AnimationLoop::REPEAT : AnimationLoop::CLAMP;
            saved.track.weightFrom = 1.0f;
            saved.track.weightTo = 1.0f;
            saved.track.fadeStart = play.startTime;
            saved.track.fadeEnd = play.startTime;
            entity.tracks.push_back(std::move(saved));
            reader.group = nullptr;
            return true;
        }

        bool readTrack(const Json &object, Reader &reader, SceneFileTrack &saved)
        {
            reader.group = "tracks";
            AnimationTrack &track = saved.track;
            AnimationPlay &play = track.play;
            bool allClips = false;
            uint32_t loop = static_cast<uint32_t>(AnimationLoop::REPEAT);
            const Json *clip = find(object, "clip");
            const Json *clipIndex = find(object, "clipIndex");
            const Json *layer = find(object, "layer");
            if (!readOptional(object, reader, "allClips", allClips) || (clip != nullptr && !readString(*clip, reader, "clip", saved.clip)) ||
                (clipIndex != nullptr && !readUint(*clipIndex, reader, "clipIndex", ALL_ANIMATION_CLIPS, play.clip)) || !readOptional(object, reader, "startTime", play.startTime) ||
                !readOptional(object, reader, "clipTime", play.clipTime) || !readOptional(object, reader, "speed", play.speed) ||
                !readOptionalEnum(object, reader, "loop", ANIMATION_LOOPS, std::size(ANIMATION_LOOPS), loop) ||
                (layer != nullptr && !readUint(*layer, reader, "layer", MAX_ANIMATION_LAYERS - 1, play.layer)) || !readOptional(object, reader, "fadeTime", play.fadeTime) ||
                !readOptional(object, reader, "weight", play.weight))
                return false;
            // With no fade, the track stays at weightTo, which is the play's weight unless the application changed it.
            track.weightTo = play.weight;
            if (!readOptional(object, reader, "weightTo", track.weightTo))
                return false;
            track.weightFrom = track.weightTo;
            if (!readOptional(object, reader, "weightFrom", track.weightFrom) || !readOptional(object, reader, "fadeStart", track.fadeStart) ||
                !readOptional(object, reader, "fadeEnd", track.fadeEnd) || !readOptional(object, reader, "fadingOut", track.fadingOut))
                return false;
            if (allClips)
                play.clip = ALL_ANIMATION_CLIPS;
            play.loop = static_cast<AnimationLoop>(loop);
            if (play.fadeTime < 0.0f || play.weight < 0.0f || track.weightFrom < 0.0f || track.weightTo < 0.0f)
                return fail(reader, "weight", "a fade time or weight below 0");
            reader.group = nullptr;
            return true;
        }

        bool readLayer(const Json &object, Reader &reader, SceneFileLayer &saved)
        {
            reader.group = "layers";
            AnimationLayerState &layer = saved.state;
            uint32_t blend = static_cast<uint32_t>(AnimationBlend::OVERRIDE);
            uint32_t maskIndex = UINT32_MAX;
            const Json *maskNode = find(object, "maskNode");
            const Json *maskNodeIndex = find(object, "maskNodeIndex");
            if (!readOptional(object, reader, "weight", layer.desc.weight))
                return false;
            layer.weightFrom = layer.desc.weight;
            if (!readOptional(object, reader, "fadeTime", layer.desc.fadeTime) ||
                !readOptionalEnum(object, reader, "blend", ANIMATION_BLENDS, std::size(ANIMATION_BLENDS), blend) ||
                (maskNode != nullptr && !readString(*maskNode, reader, "maskNode", saved.maskNode)) ||
                (maskNodeIndex != nullptr && !readUint(*maskNodeIndex, reader, "maskNodeIndex", INT32_MAX, maskIndex)) ||
                !readOptional(object, reader, "weightFrom", layer.weightFrom) || !readOptional(object, reader, "fadeStart", layer.fadeStart) ||
                !readOptional(object, reader, "fadeEnd", layer.fadeEnd))
                return false;
            layer.desc.blend = static_cast<AnimationBlend>(blend);
            layer.desc.maskNode = maskIndex == UINT32_MAX ? -1 : static_cast<int32_t>(maskIndex);
            if (layer.desc.weight < 0.0f || layer.desc.weight > 1.0f || layer.desc.fadeTime < 0.0f || layer.weightFrom < 0.0f)
                return fail(reader, "weight", "a layer weight outside 0 to 1, or a fade time below 0");
            reader.group = nullptr;
            return true;
        }

        bool readEntity(const Json &object, Reader &reader, const SceneFileData &data, SceneFileEntity &entity)
        {
            const Json *name = find(object, "name");
            const Json *mesh = find(object, "mesh");
            const Json *material = find(object, "material");
            uint32_t index = 0;
            if (name != nullptr && !readString(*name, reader, "name", entity.name))
                return false;
            if (mesh != nullptr)
            {
                if (!readUint(*mesh, reader, "mesh", data.meshes.size(), index))
                    return false;
                entity.mesh = static_cast<int32_t>(index);
            }
            if (material != nullptr)
            {
                if (!readUint(*material, reader, "material", data.materials.size(), index))
                    return false;
                entity.material = static_cast<int32_t>(index);
            }
            if (!readTransform(object, reader, entity.transform))
                return false;
            const Json *animation = nullptr;
            if (!readObject(object, reader, "animation", animation) || (animation != nullptr && !readAnimation(*animation, reader, entity)))
                return false;
            const Json *tracks = nullptr;
            if (!readList(object, reader, "tracks", MAX_ANIMATION_TRACKS, tracks))
                return false;
            for (size_t t = 0; tracks != nullptr && t < tracks->size(); ++t)
            {
                if (entity.tracks.size() >= MAX_ANIMATION_TRACKS)
                    return fail(reader, "tracks", fmt::format("more than {} tracks with the animation key", MAX_ANIMATION_TRACKS));
                entity.tracks.emplace_back();
                if (!readTrack((*tracks)[t], reader, entity.tracks.back()))
                    return false;
            }
            const Json *layers = nullptr;
            if (!readList(object, reader, "layers", MAX_ANIMATION_LAYERS, layers))
                return false;
            for (size_t l = 0; layers != nullptr && l < layers->size(); ++l)
            {
                entity.hasLayers = true;
                if (!readLayer((*layers)[l], reader, entity.layers[l]))
                    return false;
            }
            // An attachment's parent is checked once every entity is read (readAttachments).
            uint32_t parent = UINT32_MAX;
            uint32_t parentNode = UINT32_MAX;
            uint32_t rootNode = UINT32_MAX;
            const Json *parentKey = find(object, "parent");
            const Json *parentNodeName = find(object, "parentNode");
            const Json *parentNodeIndex = find(object, "parentNodeIndex");
            const Json *rootNodeName = find(object, "rootMotionNode");
            const Json *rootNodeIndex = find(object, "rootMotionNodeIndex");
            const Json *rootTurns = find(object, "rootMotionTurns");
            if ((parentKey != nullptr && !readUint(*parentKey, reader, "parent", MAX_ENTITIES_PER_SCENE, parent)) ||
                (parentNodeName != nullptr && !readString(*parentNodeName, reader, "parentNode", entity.parentNodeName)) ||
                (parentNodeIndex != nullptr && !readUint(*parentNodeIndex, reader, "parentNodeIndex", INT32_MAX, parentNode)) ||
                (rootNodeName != nullptr && !readString(*rootNodeName, reader, "rootMotionNode", entity.rootNodeName)) ||
                (rootNodeIndex != nullptr && !readUint(*rootNodeIndex, reader, "rootMotionNodeIndex", INT32_MAX, rootNode)) ||
                (rootTurns != nullptr && !readBool(*rootTurns, reader, "rootMotionTurns", entity.rootTurns)))
                return false;
            if ((parent == UINT32_MAX) != (parentNode == UINT32_MAX))
                return fail(reader, "parent", "an attachment needs both parent and parentNodeIndex");
            entity.parent = parent == UINT32_MAX ? -1 : static_cast<int32_t>(parent);
            entity.parentNode = parentNode == UINT32_MAX ? -1 : static_cast<int32_t>(parentNode);
            entity.rootNode = rootNode == UINT32_MAX ? -1 : static_cast<int32_t>(rootNode);
            uint32_t receives = static_cast<uint32_t>(DecalReceive::AUTO);
            if (!readOptionalEnum(object, reader, "receivesDecals", DECAL_RECEIVES, std::size(DECAL_RECEIVES), receives))
                return false;
            entity.receivesDecals = static_cast<DecalReceive>(receives);
            const Json *weights = find(object, "morphWeights");
            if (weights == nullptr)
                return true;
            if (!weights->is_array() || weights->size() > SCENE_FILE_MAX_MORPH_WEIGHTS)
                return fail(reader, "morphWeights", fmt::format("expected an array of at most {} numbers", SCENE_FILE_MAX_MORPH_WEIGHTS));
            entity.morphed = true;
            entity.morphWeights.resize(weights->size());
            return weights->empty() || readFloats(*weights, reader, "morphWeights", entity.morphWeights.data(), entity.morphWeights.size());
        }

        bool readProjection(const Json &object, Reader &reader, CameraProjection &projection)
        {
            reader.group = "projection";
            uint32_t type = static_cast<uint32_t>(CameraProjection::Type::PERSPECTIVE);
            if (!readOptionalEnum(object, reader, "type", PROJECTION_TYPES, std::size(PROJECTION_TYPES), type))
                return false;
            projection.type = static_cast<CameraProjection::Type>(type);
            if (projection.type == CameraProjection::Type::PERSPECTIVE)
            {
                CameraProjection::Perspective &perspective = projection.perspective;
                perspective = {.fovY = 45.0f, .aspect = 16.0f / 9.0f, .nearZ = 0.1f, .farZ = 0.0f};
                if (!readOptional(object, reader, "fovY", perspective.fovY) || !readOptional(object, reader, "aspect", perspective.aspect) ||
                    !readOptional(object, reader, "nearZ", perspective.nearZ) || !readOptional(object, reader, "farZ", perspective.farZ))
                    return false;
            }
            else
            {
                CameraProjection::Orthographic &orthographic = projection.orthographic;
                orthographic = {.left = -1.0f, .right = 1.0f, .bottom = -1.0f, .top = 1.0f, .nearZ = 0.1f, .farZ = 100.0f};
                if (!readOptional(object, reader, "left", orthographic.left) || !readOptional(object, reader, "right", orthographic.right) ||
                    !readOptional(object, reader, "bottom", orthographic.bottom) || !readOptional(object, reader, "top", orthographic.top) ||
                    !readOptional(object, reader, "nearZ", orthographic.nearZ) || !readOptional(object, reader, "farZ", orthographic.farZ))
                    return false;
            }
            reader.group = nullptr;
            return true;
        }

        bool readController(const Json &object, Reader &reader, CameraController &controller)
        {
            reader.group = "controller";
            uint32_t type = static_cast<uint32_t>(CameraController::Type::NONE);
            if (!readOptionalEnum(object, reader, "type", CONTROLLER_TYPES, std::size(CONTROLLER_TYPES), type))
                return false;
            controller = {.type = static_cast<CameraController::Type>(type)};
            if (controller.type == CameraController::Type::TRACK_BALL)
            {
                controller.trackBall = {.radius = 1.0f, .center = glm::dvec3(0.0), .orbitSensitivity = 1.0f, .style = CameraController::OrbitStyle::TURNTABLE, .up = glm::vec3(0.0f)};
                uint32_t style = static_cast<uint32_t>(controller.trackBall.style);
                if (!readOptional(object, reader, "radius", controller.trackBall.radius) || !readOptional(object, reader, "center", controller.trackBall.center) ||
                    !readOptional(object, reader, "orbitSensitivity", controller.trackBall.orbitSensitivity) ||
                    !readOptionalEnum(object, reader, "style", ORBIT_STYLES, std::size(ORBIT_STYLES), style) || !readOptional(object, reader, "up", controller.trackBall.up))
                    return false;
                controller.trackBall.style = static_cast<CameraController::OrbitStyle>(style);
            }
            else if (controller.type == CameraController::Type::FREE_FLY)
            {
                controller.freeFly = {.yaw = 0.0f, .pitch = 0.0f, .speed = 1.0f, .lookSensitivity = 1.0f, .up = glm::vec3(0.0f)};
                if (!readOptional(object, reader, "yaw", controller.freeFly.yaw) || !readOptional(object, reader, "pitch", controller.freeFly.pitch) ||
                    !readOptional(object, reader, "speed", controller.freeFly.speed) || !readOptional(object, reader, "lookSensitivity", controller.freeFly.lookSensitivity) ||
                    !readOptional(object, reader, "up", controller.freeFly.up))
                    return false;
            }
            if (!readOptional(object, reader, "easingSpeed", controller.easingSpeed))
                return false;
            reader.group = nullptr;
            return true;
        }

        bool readGrid(const Json &object, Reader &reader, Grid &grid)
        {
            reader.group = "grid";
            const Json *subdivisions = find(object, "subdivisions");
            if (!readOptional(object, reader, "enabled", grid.enabled) || !readOptional(object, reader, "origin", grid.origin) ||
                !readOptional(object, reader, "orientation", grid.orientation) || !readOptional(object, reader, "cellSize", grid.cellSize) ||
                (subdivisions != nullptr && !readUint(*subdivisions, reader, "subdivisions", UINT32_MAX, grid.subdivisions)) || !readOptional(object, reader, "extent", grid.extent) ||
                !readOptional(object, reader, "minorColor", grid.minorColor) || !readOptional(object, reader, "majorColor", grid.majorColor) ||
                !readOptional(object, reader, "lineWidth", grid.lineWidth) || !readOptional(object, reader, "majorLineWidth", grid.majorLineWidth) ||
                !readOptional(object, reader, "axes", grid.axes) || !readOptional(object, reader, "xAxisColor", grid.xAxisColor) ||
                !readOptional(object, reader, "zAxisColor", grid.zAxisColor) || !readOptional(object, reader, "fadeDistance", grid.fadeDistance))
                return false;
            reader.group = nullptr;
            return true;
        }

        bool readClipPlanes(const Json &object, Reader &reader, ClipPlanes &clip)
        {
            const Json *list = find(object, "clipPlanes");
            if (list == nullptr)
                return true;
            if (!list->is_array() || list->size() > MAX_CLIP_PLANES)
                return fail(reader, "clipPlanes", fmt::format("expected an array of at most {} planes", MAX_CLIP_PLANES));
            reader.group = "clipPlanes";
            for (const Json &plane : *list)
            {
                ClipPlane &out = clip.planes[clip.count];
                if (!plane.is_object())
                    return fail(reader, nullptr, "expected an object");
                if (!readOptional(plane, reader, "point", out.point) || !readOptional(plane, reader, "normal", out.normal))
                    return false;
                if (out.normal == glm::vec3(0.0f))
                    return fail(reader, "normal", "must not be 0");
                ++clip.count;
            }
            reader.group = nullptr;
            return true;
        }

        bool readSectionFill(const Json &object, Reader &reader, SectionFill &fill)
        {
            reader.group = "sectionFill";
            if (!readOptional(object, reader, "enabled", fill.enabled) || !readOptional(object, reader, "hatchColor", fill.hatchColor) ||
                !readOptional(object, reader, "hatchSpacing", fill.hatchSpacing) || !readOptional(object, reader, "hatchWidth", fill.hatchWidth))
                return false;
            if (!(fill.hatchColor.r >= 0.0f && fill.hatchColor.g >= 0.0f && fill.hatchColor.b >= 0.0f && fill.hatchColor.a >= 0.0f && fill.hatchColor.a <= 1.0f))
                return fail(reader, "hatchColor", "must not be negative, and its alpha must be from 0 to 1");
            if (!(fill.hatchSpacing >= 0.0f && fill.hatchSpacing <= 1e6f))
                return fail(reader, "hatchSpacing", "must be from 0 to 1000000");
            if (!(fill.hatchWidth >= 0.0f && fill.hatchWidth <= 1e6f))
                return fail(reader, "hatchWidth", "must be from 0 to 1000000");
            reader.group = nullptr;
            return true;
        }

        bool readAmbientOcclusion(const Json &object, Reader &reader, AmbientOcclusion &occlusion)
        {
            reader.group = "ambientOcclusion";
            if (!readOptional(object, reader, "radius", occlusion.radius) || !readOptional(object, reader, "strength", occlusion.strength))
                return false;
            if (!(occlusion.radius > 0.0f))
                return fail(reader, "radius", "must be greater than 0");
            if (!(occlusion.strength >= 0.0f && occlusion.strength <= 1.0f))
                return fail(reader, "strength", "must be from 0 to 1");
            reader.group = nullptr;
            return true;
        }

        bool readEnvironmentShadows(const Json &object, Reader &reader, EnvironmentShadows &shadows)
        {
            reader.group = "environmentShadows";
            if (!readOptional(object, reader, "distance", shadows.distance) || !readOptional(object, reader, "strength", shadows.strength))
                return false;
            if (!(shadows.distance > 0.0f))
                return fail(reader, "distance", "must be greater than 0");
            if (!(shadows.strength >= 0.0f && shadows.strength <= 1.0f))
                return fail(reader, "strength", "must be from 0 to 1");
            reader.group = nullptr;
            return true;
        }

        bool readAutoExposure(const Json &object, Reader &reader, AutoExposure &settings)
        {
            reader.group = "autoExposure";
            if (!readOptional(object, reader, "enabled", settings.enabled) || !readOptional(object, reader, "minimum", settings.minimum) ||
                !readOptional(object, reader, "maximum", settings.maximum) || !readOptional(object, reader, "brightenSeconds", settings.brightenSeconds) ||
                !readOptional(object, reader, "darkenSeconds", settings.darkenSeconds))
                return false;
            if (!(settings.minimum > 0.0f))
                return fail(reader, "minimum", "must be greater than 0");
            if (!(settings.maximum >= settings.minimum))
                return fail(reader, "maximum", "must not be below the minimum");
            if (!(settings.brightenSeconds >= 0.0f))
                return fail(reader, "brightenSeconds", "must not be negative");
            if (!(settings.darkenSeconds >= 0.0f))
                return fail(reader, "darkenSeconds", "must not be negative");
            reader.group = nullptr;
            return true;
        }

        bool readCamera(const Json &object, Reader &reader, SceneFileCamera &camera)
        {
            const Json *projection = nullptr;
            const Json *controller = nullptr;
            const Json *metering = nullptr;
            const Json *occlusion = nullptr;
            const Json *shadows = nullptr;
            const Json *grid = nullptr;
            const Json *fill = nullptr;
            if (!readObject(object, reader, "projection", projection) || (projection != nullptr && !readProjection(*projection, reader, camera.projection)) ||
                !readTransform(object, reader, camera.transform) || !readObject(object, reader, "controller", controller) ||
                (controller != nullptr && !readController(*controller, reader, camera.controller)) || !readOptional(object, reader, "exposure", camera.exposure) ||
                !readObject(object, reader, "autoExposure", metering) || (metering != nullptr && !readAutoExposure(*metering, reader, camera.autoExposure)) ||
                !readOptional(object, reader, "bloomStrength", camera.bloomStrength) || !readObject(object, reader, "ambientOcclusion", occlusion) ||
                (occlusion != nullptr && !readAmbientOcclusion(*occlusion, reader, camera.ambientOcclusion)) || !readObject(object, reader, "environmentShadows", shadows) ||
                (shadows != nullptr && !readEnvironmentShadows(*shadows, reader, camera.environmentShadows)) || !readObject(object, reader, "grid", grid) ||
                (grid != nullptr && !readGrid(*grid, reader, camera.grid)) || !readClipPlanes(object, reader, camera.clipPlanes) ||
                !readObject(object, reader, "sectionFill", fill) || (fill != nullptr && !readSectionFill(*fill, reader, camera.sectionFill)))
                return false;
            camera.hasController = controller != nullptr;
            if (!(camera.exposure > 0.0f))
                return fail(reader, "exposure", "must be greater than 0");
            if (!(camera.bloomStrength >= 0.0f && camera.bloomStrength <= 1.0f))
                return fail(reader, "bloomStrength", "must be from 0 to 1");
            return true;
        }

        bool readLight(const Json &object, Reader &reader, Light &light)
        {
            light = {.type = LightType::POINT};
            uint32_t type = static_cast<uint32_t>(light.type);
            if (!readOptionalEnum(object, reader, "type", LIGHT_TYPES, std::size(LIGHT_TYPES), type) || !readOptional(object, reader, "color", light.color) ||
                !readOptional(object, reader, "intensity", light.intensity) || !readOptional(object, reader, "range", light.range) ||
                !readOptional(object, reader, "position", light.position) || !readOptional(object, reader, "direction", light.direction) ||
                !readOptional(object, reader, "innerConeAngle", light.innerConeAngle) || !readOptional(object, reader, "outerConeAngle", light.outerConeAngle))
                return false;
            light.type = static_cast<LightType>(type);
            return true;
        }

        // An array of up to limit objects inside an object; a missing key is an empty array.
        bool readObjects(const Json &object, Reader &reader, const char *key, size_t limit, const Json *&list)
        {
            list = find(object, key);
            if (list == nullptr)
                return true;
            if (!list->is_array() || list->size() > limit)
                return fail(reader, key, fmt::format("expected an array of at most {} objects", limit));
            for (const Json &item : *list)
            {
                if (!item.is_object())
                    return fail(reader, key, "expected an array of objects");
            }
            return true;
        }

        bool readDecal(const Json &object, Reader &reader, const SceneFileData &data, SceneFileDecal &decal)
        {
            DecalDesc &desc = decal.desc;
            desc = {};
            const struct
            {
                const char *key;
                int32_t *out;
            } textures[] = {{"albedo", &decal.albedo}, {"normal", &decal.normal}, {"orm", &decal.orm}};
            for (const auto &texture : textures)
            {
                uint32_t value = 0;
                if (const Json *item = find(object, texture.key))
                {
                    if (!readUint(*item, reader, texture.key, data.textures.size(), value))
                        return false;
                    *texture.out = static_cast<int32_t>(value);
                }
            }
            double priority = 0.0;
            if (!readOptional(object, reader, "position", desc.position) || !readOptional(object, reader, "rotation", desc.rotation) ||
                !readOptional(object, reader, "halfExtents", desc.halfExtents) || !readOptional(object, reader, "tint", desc.tint) ||
                !readOptional(object, reader, "opacity", desc.opacity) || !readOptional(object, reader, "normalStrength", desc.normalStrength) ||
                !readOptional(object, reader, "ormStrength", desc.ormStrength) || !readOptional(object, reader, "angleFadeStart", desc.angleFadeStart) ||
                !readOptional(object, reader, "angleFadeEnd", desc.angleFadeEnd) || !readOptional(object, reader, "fadeStart", desc.fadeStart) ||
                !readOptional(object, reader, "fadeEnd", desc.fadeEnd) || !readOptional(object, reader, "priority", priority))
                return false;
            if (priority != std::floor(priority) || priority < static_cast<double>(INT32_MIN) || priority > static_cast<double>(INT32_MAX))
                return fail(reader, "priority", "expected a whole number of 32 bits");
            desc.priority = static_cast<int32_t>(priority);
            return true;
        }

        bool readEmitter(const Json &object, Reader &reader, const SceneFileData &data, SceneFileEmitter &emitter)
        {
            ParticleEmitterDesc &desc = emitter.desc;
            desc = {};
            uint32_t value = 0;
            if (!readTransform(object, reader, desc.transform))
                return false;
            if (const Json *parent = find(object, "parent"))
            {
                if (!readUint(*parent, reader, "parent", data.entities.size(), value))
                    return false;
                emitter.parent = static_cast<int32_t>(value);
                if (const Json *name = find(object, "parentNode"); name != nullptr && !readString(*name, reader, "parentNode", emitter.parentNodeName))
                    return false;
                if (const Json *node = find(object, "parentNodeIndex"))
                {
                    if (!readUint(*node, reader, "parentNodeIndex", INT32_MAX, value))
                        return false;
                    desc.node = static_cast<int32_t>(value);
                }
            }
            const struct
            {
                const char *key;
                uint32_t *out;
                uint64_t limit;
            } counts[] = {{"capacity", &desc.capacity, UINT32_MAX}, {"seed", &desc.seed, uint64_t(UINT32_MAX) + 1}, {"flipbookColumns", &desc.flipbookColumns, 256}, {"flipbookRows", &desc.flipbookRows, 256}, {"flipbookFrames", &desc.flipbookFrames, 65536}};
            for (const auto &count : counts)
            {
                if (const Json *item = find(object, count.key); item != nullptr && !readUint(*item, reader, count.key, count.limit, *count.out))
                    return false;
            }
            uint32_t shape = static_cast<uint32_t>(desc.shape);
            uint32_t blend = static_cast<uint32_t>(desc.blend);
            uint32_t collision = static_cast<uint32_t>(desc.collision);
            if (!readOptional(object, reader, "rate", desc.rate) || !readOptionalEnum(object, reader, "shape", PARTICLE_SHAPES, std::size(PARTICLE_SHAPES), shape) ||
                !readOptional(object, reader, "shapeSize", desc.shapeSize) || !readOptional(object, reader, "coneAngle", desc.coneAngle) || !readOptional(object, reader, "speed", desc.speed) ||
                !readOptional(object, reader, "lifetime", desc.lifetime) || !readOptional(object, reader, "size", desc.size) || !readOptional(object, reader, "spin", desc.spin) ||
                !readOptional(object, reader, "randomRotation", desc.randomRotation) || !readOptional(object, reader, "inheritVelocity", desc.inheritVelocity) ||
                !readOptional(object, reader, "gravity", desc.gravity) || !readOptional(object, reader, "drag", desc.drag) || !readOptional(object, reader, "noiseStrength", desc.noiseStrength) ||
                !readOptional(object, reader, "noiseScale", desc.noiseScale) || !readOptional(object, reader, "noiseSpeed", desc.noiseSpeed) ||
                !readOptionalEnum(object, reader, "collision", PARTICLE_COLLISIONS, std::size(PARTICLE_COLLISIONS), collision) || !readOptional(object, reader, "bounce", desc.bounce) ||
                !readOptionalEnum(object, reader, "blend", PARTICLE_BLENDS, std::size(PARTICLE_BLENDS), blend) || !readOptional(object, reader, "flipbookFps", desc.flipbookFps) ||
                !readOptional(object, reader, "intensity", desc.intensity) || !readOptional(object, reader, "softness", desc.softness) || !readOptional(object, reader, "stretch", desc.stretch))
                return false;
            desc.shape = static_cast<ParticleShape>(shape);
            desc.blend = static_cast<ParticleBlend>(blend);
            desc.collision = static_cast<ParticleCollision>(collision);
            if (const Json *texture = find(object, "texture"))
            {
                if (!readUint(*texture, reader, "texture", data.textures.size(), value))
                    return false;
                emitter.texture = static_cast<int32_t>(value);
            }

            const Json *list = nullptr;
            if (!readObjects(object, reader, "bursts", MAX_PARTICLE_BURSTS, list))
                return false;
            for (size_t b = 0; list != nullptr && b < list->size(); ++b)
            {
                ParticleBurst &burst = desc.bursts[b];
                const Json &item = (*list)[b];
                if (!readOptional(item, reader, "time", burst.time) || !readOptional(item, reader, "interval", burst.interval))
                    return false;
                if (const Json *count = find(item, "count"); count != nullptr && !readUint(*count, reader, "count", UINT32_MAX, burst.count))
                    return false;
                if (const Json *cycles = find(item, "cycles"); cycles != nullptr && !readUint(*cycles, reader, "cycles", UINT32_MAX, burst.cycles))
                    return false;
                desc.burstCount = static_cast<uint32_t>(b + 1);
            }
            if (!readObjects(object, reader, "colors", MAX_PARTICLE_CURVE_KEYS, list))
                return false;
            for (size_t k = 0; list != nullptr && k < list->size(); ++k)
            {
                if (!readOptional((*list)[k], reader, "time", desc.colors[k].time) || !readOptional((*list)[k], reader, "color", desc.colors[k].color))
                    return false;
                desc.colorCount = static_cast<uint32_t>(k + 1);
            }
            if (!readObjects(object, reader, "sizes", MAX_PARTICLE_CURVE_KEYS, list))
                return false;
            for (size_t k = 0; list != nullptr && k < list->size(); ++k)
            {
                if (!readOptional((*list)[k], reader, "time", desc.sizes[k].time) || !readOptional((*list)[k], reader, "size", desc.sizes[k].size))
                    return false;
                desc.sizeCount = static_cast<uint32_t>(k + 1);
            }

            if (desc.shape == ParticleShape::MESH)
            {
                const Json *positions = find(object, "meshPositions");
                const Json *indices = find(object, "meshIndices");
                if (positions == nullptr || indices == nullptr || !positions->is_array() || !indices->is_array() || positions->size() % 3 != 0 || indices->size() % 3 != 0 ||
                    positions->size() > 3 * SCENE_FILE_MAX_ASSETS || indices->size() > 3 * SCENE_FILE_MAX_ASSETS)
                    return fail(reader, "meshPositions", "a MESH emitter needs meshPositions (3 numbers a vertex) and meshIndices (3 a triangle)");
                emitter.meshPositions.resize(positions->size() / 3);
                for (size_t v = 0; v < emitter.meshPositions.size(); ++v)
                {
                    for (uint32_t c = 0; c < 3; ++c)
                    {
                        if (!readFloat((*positions)[3 * v + c], reader, "meshPositions", emitter.meshPositions[v][static_cast<glm::length_t>(c)]))
                            return false;
                    }
                }
                emitter.meshIndices.resize(indices->size());
                for (size_t i = 0; i < emitter.meshIndices.size(); ++i)
                {
                    if (!readUint((*indices)[i], reader, "meshIndices", emitter.meshPositions.size(), emitter.meshIndices[i]))
                        return false;
                }
            }
            return true;
        }

        bool readScene(const Json &root, SceneFileData &data, Reader &reader)
        {
            if (!root.is_object())
                return fail(reader, nullptr, "the file is not a JSON object");
            const Json *format = find(root, "format");
            if (format == nullptr || !format->is_string() || format->get_ref<const std::string &>() != "rasm-scene")
                return fail(reader, "format", "not a RASM scene file (\"format\": \"rasm-scene\" is missing)");
            const Json *version = find(root, "version");
            if (version == nullptr || !version->is_number_integer() || version->get<int64_t>() != SCENE_FILE_VERSION)
                return fail(reader, "version", fmt::format("this RASM reads version {} scene files only", SCENE_FILE_VERSION));
            if (!readOptional(root, reader, "animationTime", data.animationTime))
                return false;

            const Json *environment = nullptr;
            if (!readObject(root, reader, "environment", environment) || (environment != nullptr && !readEnvironment(*environment, reader, data)))
                return false;
            const Json *fog = nullptr;
            reader = {};
            if (!readObject(root, reader, "fog", fog) || (fog != nullptr && !readFog(*fog, reader, data.fog)))
                return false;

            const Json *list = nullptr;
            reader = {};
            if (!readList(root, reader, "meshes", SCENE_FILE_MAX_ASSETS, list))
                return false;
            reader.section = "meshes";
            for (size_t i = 0; list != nullptr && i < list->size(); ++i)
            {
                reader.index = i;
                const Json *path = find((*list)[i], "path");
                std::string normalized;
                if (path == nullptr)
                    return fail(reader, "path", "missing");
                if (!readPath(*path, reader, "path", normalized))
                    return false;
                data.meshes.push_back(std::move(normalized));
            }

            reader = {};
            if (!readList(root, reader, "textures", SCENE_FILE_MAX_ASSETS, list))
                return false;
            reader.section = "textures";
            for (size_t i = 0; list != nullptr && i < list->size(); ++i)
            {
                reader.index = i;
                SceneFileTexture texture;
                const Json *path = find((*list)[i], "path");
                uint32_t textureFormat = static_cast<uint32_t>(texture.format);
                if (path == nullptr)
                    return fail(reader, "path", "missing");
                if (!readPath(*path, reader, "path", texture.path) || !readOptionalEnum((*list)[i], reader, "format", TEXTURE_FORMATS, std::size(TEXTURE_FORMATS), textureFormat))
                    return false;
                texture.format = static_cast<Format>(textureFormat);
                data.textures.push_back(std::move(texture));
            }

            reader = {};
            if (!readList(root, reader, "materials", SCENE_FILE_MAX_ASSETS, list))
                return false;
            reader.section = "materials";
            data.materials.resize(list != nullptr ? list->size() : 0);
            for (size_t i = 0; i < data.materials.size(); ++i)
            {
                reader.index = i;
                if (!readMaterial((*list)[i], reader, data.textures.size(), data.materials[i]))
                    return false;
            }

            reader = {};
            if (!readList(root, reader, "entities", MAX_ENTITIES_PER_SCENE, list))
                return false;
            reader.section = "entities";
            data.entities.resize(list != nullptr ? list->size() : 0);
            for (size_t i = 0; i < data.entities.size(); ++i)
            {
                reader.index = i;
                if (!readEntity((*list)[i], reader, data, data.entities[i]))
                    return false;
            }
            // A parent is another entity of the file, with a mesh, attached to none.
            for (size_t i = 0; i < data.entities.size(); ++i)
            {
                reader.index = i;
                const int32_t parent = data.entities[i].parent;
                if (parent >= 0 && (static_cast<size_t>(parent) >= data.entities.size() || static_cast<size_t>(parent) == i || data.entities[parent].parent >= 0 ||
                                    data.entities[parent].mesh < 0))
                    return fail(reader, "parent", "not another entity of the file with a mesh, or one that is attached itself");
            }

            reader = {};
            if (!readList(root, reader, "cameras", MAX_CAMERAS_PER_SCENE, list))
                return false;
            reader.section = "cameras";
            data.cameras.resize(list != nullptr ? list->size() : 0);
            for (size_t i = 0; i < data.cameras.size(); ++i)
            {
                reader.index = i;
                if (!readCamera((*list)[i], reader, data.cameras[i]))
                    return false;
            }

            reader = {};
            if (!readList(root, reader, "lights", SCENE_FILE_MAX_ASSETS, list))
                return false;
            reader.section = "lights";
            data.lights.resize(list != nullptr ? list->size() : 0);
            for (size_t i = 0; i < data.lights.size(); ++i)
            {
                reader.index = i;
                if (!readLight((*list)[i], reader, data.lights[i]))
                    return false;
            }

            reader = {};
            if (!readList(root, reader, "emitters", SCENE_FILE_MAX_ASSETS, list))
                return false;
            reader.section = "emitters";
            data.emitters.resize(list != nullptr ? list->size() : 0);
            for (size_t i = 0; i < data.emitters.size(); ++i)
            {
                reader.index = i;
                if (!readEmitter((*list)[i], reader, data, data.emitters[i]))
                    return false;
            }

            reader = {};
            if (!readList(root, reader, "decals", SCENE_FILE_MAX_ASSETS, list))
                return false;
            reader.section = "decals";
            data.decals.resize(list != nullptr ? list->size() : 0);
            for (size_t i = 0; i < data.decals.size(); ++i)
            {
                reader.index = i;
                if (!readDecal((*list)[i], reader, data, data.decals[i]))
                    return false;
            }
            return true;
        }
    }

    bool checkScenePath(const std::string &path, std::string &normalized, std::string &error)
    {
        if (path.empty() || path.size() > SCENE_FILE_MAX_STRING)
        {
            error = path.empty() ? "the path is empty" : fmt::format("the path is longer than {} bytes", SCENE_FILE_MAX_STRING);
            return false;
        }
        for (const char c : path)
        {
            if (static_cast<unsigned char>(c) < 0x20)
            {
                error = fmt::format("the path '{}' holds a control character", path);
                return false;
            }
            // A drive (C:) or a stream (a:b) on Windows: refused everywhere, so a file means the same on every system.
            if (c == ':')
            {
                error = fmt::format("the path '{}' holds a ':', which names a drive", path);
                return false;
            }
        }
        std::string text = path;
        std::replace(text.begin(), text.end(), '\\', '/');
        const std::filesystem::path relative = pathFromUtf8(text);
        if (relative.has_root_name() || relative.has_root_directory())
        {
            error = fmt::format("the path '{}' is absolute; a scene file names assets relative to the asset root", path);
            return false;
        }
        const std::filesystem::path clean = relative.lexically_normal();
        const std::string first = clean.empty() ? std::string() : pathToUtf8(*clean.begin());
        if (clean.empty() || first == ".." || clean == ".")
        {
            error = fmt::format("the path '{}' leaves the asset root", path);
            return false;
        }
        normalized = pathToUtf8(clean);
        std::replace(normalized.begin(), normalized.end(), '\\', '/');
        return true;
    }

    bool writeSceneFile(const SceneFileData &data, std::string &text, std::string &error)
    {
        if (!checkFinite(data, error))
            return false;
        text.clear();
        text.reserve(256 + data.entities.size() * 200);
        fmt::format_to(std::back_inserter(text), "{{\n  \"format\": \"rasm-scene\",\n  \"version\": {},\n  \"animationTime\": ", SCENE_FILE_VERSION);
        putDouble(text, data.animationTime);
        text += ",\n  \"environment\": ";
        putEnvironment(text, data);
        // Most scenes have none, and a file without the key reads as the default.
        if (data.fog != SceneFog{})
        {
            text += ",\n  \"fog\": ";
            putFog(text, data.fog);
        }
        text += ",\n  \"meshes\": [";
        for (size_t i = 0; i < data.meshes.size(); ++i)
        {
            text += i == 0 ? "\n    {\"path\": " : ",\n    {\"path\": ";
            putString(text, data.meshes[i]);
            text += '}';
        }
        text += data.meshes.empty() ? "],\n  \"textures\": [" : "\n  ],\n  \"textures\": [";
        for (size_t i = 0; i < data.textures.size(); ++i)
        {
            bool first = true;
            text += i == 0 ? "\n    {" : ",\n    {";
            putStringKey(text, first, "path", data.textures[i].path);
            putEnumKey(text, first, "format", TEXTURE_FORMATS, std::size(TEXTURE_FORMATS), static_cast<uint32_t>(data.textures[i].format));
            text += '}';
        }
        text += data.textures.empty() ? "],\n  \"materials\": [" : "\n  ],\n  \"materials\": [";
        for (size_t i = 0; i < data.materials.size(); ++i)
        {
            text += i == 0 ? "\n    " : ",\n    ";
            putMaterial(text, data.materials[i]);
        }
        text += data.materials.empty() ? "],\n  \"entities\": [" : "\n  ],\n  \"entities\": [";
        for (size_t i = 0; i < data.entities.size(); ++i)
        {
            text += i == 0 ? "\n    " : ",\n    ";
            putEntity(text, data.entities[i]);
        }
        text += data.entities.empty() ? "],\n  \"cameras\": [" : "\n  ],\n  \"cameras\": [";
        for (size_t i = 0; i < data.cameras.size(); ++i)
        {
            text += i == 0 ? "\n    " : ",\n    ";
            putCamera(text, data.cameras[i]);
        }
        text += data.cameras.empty() ? "],\n  \"lights\": [" : "\n  ],\n  \"lights\": [";
        for (size_t i = 0; i < data.lights.size(); ++i)
        {
            text += i == 0 ? "\n    " : ",\n    ";
            putLight(text, data.lights[i]);
        }
        text += data.lights.empty() ? "]" : "\n  ]";
        // Only a scene with emitters has the key, so the files of the others stay as they were.
        if (!data.emitters.empty())
        {
            text += ",\n  \"emitters\": [";
            for (size_t i = 0; i < data.emitters.size(); ++i)
            {
                text += i == 0 ? "\n    " : ",\n    ";
                putEmitter(text, data.emitters[i]);
            }
            text += "\n  ]";
        }
        if (!data.decals.empty())
        {
            text += ",\n  \"decals\": [";
            for (size_t i = 0; i < data.decals.size(); ++i)
            {
                text += i == 0 ? "\n    " : ",\n    ";
                putDecal(text, data.decals[i]);
            }
            text += "\n  ]";
        }
        text += "\n}\n";
        return true;
    }

    bool parseSceneFile(const std::string &text, SceneFileData &data, std::string &error)
    {
        data = {};
        Reader reader;
        try
        {
#if defined(__EMSCRIPTEN__) // a page's program ends at a throw
            const Json root = Json::parse(text, nullptr, false);
#else
            const Json root = Json::parse(text);
#endif
            if (!root.is_discarded() && readScene(root, data, reader))
                return true;
            error = root.is_discarded() ? "it is not valid JSON" : reader.error;
        }
        catch (const std::exception &exception)
        {
            error = exception.what();
        }
        data = {};
        return false;
    }

}
