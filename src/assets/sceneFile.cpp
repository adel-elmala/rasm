#include "rasm/sceneFile.h"
#include "rasm/engine.h"
#include "assets/assetLoaderImpl.h"
#include "assets/cookedMesh.h"
#include "assets/meshBuild.h"
#include "assets/sceneFormat.h"
#include "platform/paths.h"
#include "renderer/animation.h"
#include "renderer/decals.h"
#include "renderer/gpuScene.h"
#include "renderer/lightClusters.h"
#include "renderer/particles.h"

#include "spdlog/spdlog.h"
#include "tracy/Tracy.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <unordered_map>

namespace rasm
{
    namespace
    {
        constexpr uint64_t MAX_SCENE_FILE_BYTES = 1ull << 30;
        constexpr uint32_t MAX_NAMES_PER_PROBLEM = 8;

        // What a save could not name: one line of the error (or a warning each with SceneSaveOptions::skipUnsaved). The
        // entities of one mesh share a line, which names the first of them.
        struct Unsaved
        {
            std::string what;
            std::vector<std::string> entities;
            uint32_t entityCount = 0;
        };
    }

    namespace
    {
        // The path as a scene file holds it: relative to the asset root, with '/'.
        bool toScenePath(const std::string &assetRoot, const std::string &resolved, std::string &path, std::string &error)
        {
            std::filesystem::path relative = pathFromUtf8(resolved);
            if (!assetRoot.empty())
                relative = relative.lexically_relative(pathFromUtf8(assetRoot).lexically_normal());
            if (relative.empty())
            {
                error = fmt::format("'{}' is not inside the asset root '{}'", resolved, assetRoot);
                return false;
            }
            return checkScenePath(pathToUtf8(relative), path, error);
        }

        bool readTextFile(const std::string &path, std::string &text, std::string &error)
        {
            std::FILE *file = openFileForReading(path);
            if (file == nullptr)
            {
                error = "the file can't be opened";
                return false;
            }
            text.clear();
            char buffer[1 << 16];
            bool ok = true;
            for (size_t read = 0; ok && (read = std::fread(buffer, 1, sizeof(buffer), file)) > 0;)
            {
                text.append(buffer, read);
                ok = text.size() <= MAX_SCENE_FILE_BYTES;
            }
            const bool readError = std::ferror(file) != 0;
            std::fclose(file);
            if (!ok)
                error = fmt::format("the file is larger than {} MiB", MAX_SCENE_FILE_BYTES >> 20);
            else if (readError)
                error = "the file can't be read";
            return ok && !readError;
        }

        // A temporary file renamed over the target, so a failed write never leaves half a file.
        bool writeBinaryFile(const std::string &path, const void *data, size_t size)
        {
            const std::filesystem::path target = pathFromUtf8(path);
            std::error_code error;
            if (target.has_parent_path())
                std::filesystem::create_directories(target.parent_path(), error);
            std::filesystem::path temporary = target;
            temporary += ".tmp";
            {
                std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
                file.write(static_cast<const char *>(data), static_cast<std::streamsize>(size));
                file.close();
                if (!file)
                {
                    std::filesystem::remove(temporary, error);
                    return false;
                }
            }
            std::filesystem::rename(temporary, target, error);
            if (!error)
                return true;
            std::error_code removeError;
            std::filesystem::remove(temporary, removeError);
            return false;
        }

        void addUnsavedEntity(Unsaved &unsaved, const std::string &name)
        {
            if (unsaved.entities.size() < MAX_NAMES_PER_PROBLEM)
                unsaved.entities.push_back(name);
            ++unsaved.entityCount;
        }

        std::string describe(const Unsaved &unsaved)
        {
            std::string text = unsaved.what;
            if (unsaved.entityCount == 0)
                return text;
            text += fmt::format(", used by {} entit{}:", unsaved.entityCount, unsaved.entityCount == 1 ? "y" : "ies");
            for (size_t i = 0; i < unsaved.entities.size(); ++i)
                text += fmt::format("{} '{}'", i == 0 ? "" : ",", unsaved.entities[i]);
            if (unsaved.entityCount > unsaved.entities.size())
                text += fmt::format(" and {} more", unsaved.entityCount - unsaved.entities.size());
            return text;
        }
    }

    // saveScene and loadScene's access to the renderer's and the loader's state (both name it their friend): the scene's
    // lists, the animation state and the source path of each load.
    struct SceneFiles
    {
        static bool collect(const Renderer &renderer, const AssetLoader &loader, SceneHandle scene, const SceneSaveOptions &options, SceneFileData &data, std::string &error);
        static bool make(Renderer &renderer, AssetLoader &loader, const SceneFileData &data, LoadedScene &loaded, LoadedScene &fresh, std::string &error);
        static void destroy(Renderer &renderer, LoadedScene &loaded);
        static void destroyAssets(Renderer &renderer, const LoadedScene &fresh);
        static bool attached(const Renderer &renderer, const AssetLoader &loader);
    };

    bool SceneFiles::attached(const Renderer &renderer, const AssetLoader &loader)
    {
        return loader.impl->renderer == &renderer;
    }

    bool SceneFiles::collect(const Renderer &renderer, const AssetLoader &loader, SceneHandle scene, const SceneSaveOptions &options, SceneFileData &data, std::string &error)
    {
        ZoneScoped;
        if (!renderer.isLive(scene))
        {
            error = fmt::format("scene {{{}, {}}} is invalid or was destroyed", scene.index, scene.generation);
            return false;
        }
        if (!attached(renderer, loader))
        {
            error = "the AssetLoader is not this renderer's";
            return false;
        }
        if (options.meshFileCount > 0 && options.meshFiles == nullptr)
        {
            error = fmt::format("{} mesh files and no pointer to them", options.meshFileCount);
            return false;
        }
        const AssetLoader::Impl &impl = *loader.impl;
        const Renderer::Registry &registry = renderer.registry;
        const std::string &assetRoot = impl.config.assetRoot;

        std::unordered_map<MeshHandle, std::string, HandleHash> meshFiles;
        for (uint32_t i = 0; i < options.meshFileCount; ++i)
        {
            std::string path;
            if (!toScenePath(assetRoot, impl.resolveAssetPath(options.meshFiles[i].path), path, error))
            {
                error = fmt::format("mesh file {}: {}", i, error);
                return false;
            }
            meshFiles[options.meshFiles[i].mesh] = path;
        }

        // Each mesh, texture and material gets its index in the file the first time an entity uses it; -1 when it has
        // no index (none, or one the file can't name, which unsaved says).
        std::unordered_map<MeshHandle, int32_t, HandleHash> meshIndices;
        std::unordered_map<TextureHandle, int32_t, HandleHash> textureIndices;
        std::unordered_map<MaterialHandle, int32_t, HandleHash> materialIndices;
        std::vector<Unsaved> unsaved;
        std::unordered_map<MeshHandle, size_t, HandleHash> unsavedMeshes;
        std::unordered_map<MaterialHandle, size_t, HandleHash> unsavedMaterials;

        auto findMesh = [&](MeshHandle mesh, const std::string &entityName, int32_t &index) -> bool
        {
            if (auto it = meshIndices.find(mesh); it != meshIndices.end())
            {
                index = it->second;
                return true;
            }
            if (auto it = unsavedMeshes.find(mesh); it != unsavedMeshes.end())
            {
                addUnsavedEntity(unsaved[it->second], entityName);
                return false;
            }
            std::string path;
            std::string pathError;
            const auto file = meshFiles.find(mesh);
            const auto source = impl.meshSources.find(mesh);
            if (file != meshFiles.end())
                path = file->second;
            else if (source != impl.meshSources.end() && !toScenePath(assetRoot, source->second, path, pathError))
                path.clear();
            if (path.empty())
            {
                const std::string reason = source != impl.meshSources.end() ? pathError : "made in code, with no file (SceneSaveOptions::meshFiles)";
                unsavedMeshes[mesh] = unsaved.size();
                unsaved.push_back({.what = fmt::format("mesh {{{}, {}}}: {}", mesh.index, mesh.generation, reason)});
                addUnsavedEntity(unsaved.back(), entityName);
                return false;
            }
            index = static_cast<int32_t>(data.meshes.size());
            meshIndices[mesh] = index;
            data.meshes.push_back(path);
            return true;
        };

        auto findTexture = [&](TextureHandle texture, const std::string &user, int32_t &index) -> bool
        {
            if (auto it = textureIndices.find(texture); it != textureIndices.end())
            {
                index = it->second;
                return index >= 0;
            }
            const auto source = impl.textureSources.find(texture);
            std::string path;
            std::string pathError = "made in code or by a model's import, with no file";
            if (source == impl.textureSources.end() || !toScenePath(assetRoot, source->second.path, path, pathError))
            {
                // One line per texture, however many materials use it.
                textureIndices[texture] = -1;
                unsaved.push_back({.what = fmt::format("texture {{{}, {}}} of {}: {}", texture.index, texture.generation, user, pathError)});
                return false;
            }
            index = static_cast<int32_t>(data.textures.size());
            textureIndices[texture] = index;
            data.textures.push_back({.path = path, .format = source->second.format});
            return true;
        };

        auto findMaterial = [&](MaterialHandle material, const std::string &entityName, int32_t &index) -> bool
        {
            if (auto it = materialIndices.find(material); it != materialIndices.end())
            {
                index = it->second;
                return true;
            }
            if (auto it = unsavedMaterials.find(material); it != unsavedMaterials.end())
            {
                addUnsavedEntity(unsaved[it->second], entityName);
                return false;
            }
            const Material &values = registry.materials[material.index];
            const MeshHandle owner = material.index < registry.materialOwners.size() ? registry.materialOwners[material.index] : MeshHandle{};
            std::string reason;
            if (renderer.isLive(owner))
                reason = fmt::format("made by the import of mesh {{{}, {}}}", owner.index, owner.generation);
            else if (values.type != MaterialType::PBR && values.type != MaterialType::UNLIT)
                reason = "a TERRAIN, VECTOR, POINTS or GLYPHS material, which scene files do not hold";
            if (!reason.empty())
            {
                unsavedMaterials[material] = unsaved.size();
                unsaved.push_back({.what = fmt::format("material {{{}, {}}}: {}", material.index, material.generation, reason)});
                addUnsavedEntity(unsaved.back(), entityName);
                return false;
            }
            ImportMaterial import = {.material = values};
            for (uint32_t slot = 0; slot < MAX_TEXTURE_SLOTS; ++slot)
            {
                const TextureHandle texture = values.textures[slot];
                if (texture.isValid() && renderer.ctx.isAlive(texture))
                {
                    int32_t textureIndex = -1;
                    if (findTexture(texture, fmt::format("material {{{}, {}}}", material.index, material.generation), textureIndex))
                        import.textures[slot] = textureIndex;
                }
            }
            index = static_cast<int32_t>(data.materials.size());
            materialIndices[material] = index;
            data.materials.push_back(import);
            return true;
        };

        const Scene &sceneRef = registry.scenes[scene.index];
        const auto bit = static_cast<uint16_t>(1u << scene.index);
        const GpuScene &gpuScene = *renderer.gpuScene;
        const GpuAnimation &animation = *renderer.gpuAnimation;
        // Removed and destroyed entities stay in Scene::entities until it is compacted, and a removed one added again may
        // be there twice.
        std::vector<uint8_t> seen(registry.entities.size(), 0);
        std::vector<int32_t> fileIndices(registry.entities.size(), -1);
        std::vector<EntityHandle> savedHandles;
        for (const EntityHandle handle : sceneRef.entities)
        {
            if (!renderer.isLive(handle) || handle.index >= gpuScene.entities.size() || (gpuScene.entities[handle.index].scenes & bit) == 0 || seen[handle.index] != 0)
                continue;
            seen[handle.index] = 1;
            const Entity &entity = registry.entities[handle.index];
            SceneFileEntity saved = {.name = entity.name, .transform = entity.transform, .receivesDecals = entity.receivesDecals};
            if (renderer.isLive(entity.mesh) && !findMesh(entity.mesh, entity.name, saved.mesh))
                continue;
            if (renderer.isLive(entity.material) && !findMaterial(entity.material, entity.name, saved.material))
                saved.material = -1;
            if (handle.index < animation.entityStates.size() && saved.mesh >= 0)
            {
                const EntityAnimation &state = animation.entityStates[handle.index];
                const Mesh &mesh = registry.meshes[entity.mesh.index];
                if (state.playing || state.pending)
                {
                    for (const AnimationTrack &track : state.tracks)
                    {
                        SceneFileTrack savedTrack = {.track = track};
                        if (track.play.clip < mesh.animations.size())
                            savedTrack.clip = mesh.animations[track.play.clip].name;
                        saved.tracks.push_back(std::move(savedTrack));
                    }
                }
                saved.hasLayers = !state.layers.empty();
                for (size_t l = 0; l < state.layers.size(); ++l)
                {
                    const int32_t node = state.layers[l].desc.maskNode;
                    saved.layers[l] = {.state = state.layers[l],
                                       .maskNode = node >= 0 && static_cast<size_t>(node) < mesh.animationNodeNames.size() ? mesh.animationNodeNames[node] : std::string()};
                }
                saved.morphed = state.morphOverride;
                saved.morphWeights = state.morphWeights;
                if (state.rootNode >= 0)
                {
                    saved.rootNode = state.rootNode;
                    saved.rootTurns = state.rootTurns;
                    if (static_cast<size_t>(state.rootNode) < mesh.animationNodeNames.size())
                        saved.rootNodeName = mesh.animationNodeNames[state.rootNode];
                }
            }
            fileIndices[handle.index] = static_cast<int32_t>(data.entities.size());
            savedHandles.push_back(handle);
            data.entities.push_back(std::move(saved));
        }
        // An attached entity names its parent in the file; one whose parent is not in it is saved where it is now.
        for (size_t i = 0; i < savedHandles.size(); ++i)
        {
            const EntityHandle handle = savedHandles[i];
            if (handle.index >= animation.attachments.size() || !animation.attachments[handle.index].parent.isValid())
                continue;
            const EntityAttachment &attachment = animation.attachments[handle.index];
            SceneFileEntity &saved = data.entities[i];
            const int32_t parent = fileIndices[attachment.parent.index];
            if (parent >= 0)
            {
                const Mesh &parentMesh = registry.meshes[registry.entities[attachment.parent.index].mesh.index];
                saved.parent = parent;
                saved.parentNode = static_cast<int32_t>(attachment.node);
                if (attachment.node < parentMesh.animationNodeNames.size())
                    saved.parentNodeName = parentMesh.animationNodeNames[attachment.node];
                continue;
            }
            glm::dmat4 node(1.0);
            if (renderer.sampleNodeTransform(attachment.parent, attachment.node, node))
                saved.transform = toTransform(node * saved.transform.toMatrix());
        }

        std::vector<uint8_t> seenCameras(registry.cameras.size(), 0);
        for (const CameraHandle handle : sceneRef.cameras)
        {
            if (!renderer.isLive(handle) || seenCameras[handle.index] != 0)
                continue;
            seenCameras[handle.index] = 1;
            const Camera &camera = registry.cameras[handle.index];
            data.cameras.push_back({.projection = camera.projection,
                                    .transform = camera.rig.transform,
                                    .hasController = true,
                                    .controller = camera.rig.controller,
                                    .exposure = camera.exposure,
                                    .autoExposure = camera.autoExposure,
                                    .bloomStrength = camera.bloomStrength,
                                    .ambientOcclusion = camera.ambientOcclusion,
                                    .environmentShadows = camera.environmentShadows,
                                    .grid = camera.grid,
                                    .clipPlanes = camera.clipPlanes,
                                    .sectionFill = camera.sectionFill});
        }

        const std::vector<uint16_t> &lightScenes = renderer.gpuLights->lightScenes;
        std::vector<uint8_t> seenLights(registry.lights.size(), 0);
        for (const LightHandle handle : sceneRef.lights)
        {
            if (!renderer.isLive(handle) || handle.index >= lightScenes.size() || (lightScenes[handle.index] & bit) == 0 || seenLights[handle.index] != 0)
                continue;
            seenLights[handle.index] = 1;
            data.lights.push_back(registry.lights[handle.index]);
        }

        // Emitters by their desc, in row order; one on an entity the file leaves out loses its parent.
        const GpuParticles &particles = *renderer.gpuParticles;
        for (const ParticleEmitterState &state : particles.emitters)
        {
            if (!state.alive || state.scene != scene)
                continue;
            SceneFileEmitter saved = {.desc = state.desc, .meshPositions = state.meshPositions, .meshIndices = state.meshIndices};
            saved.desc.texture = {};
            saved.desc.parent = {};
            saved.desc.meshPositions = nullptr;
            saved.desc.meshIndices = nullptr;
            const std::string user = fmt::format("a particle emitter of scene {{{}, {}}}", scene.index, scene.generation);
            if (state.desc.texture.isValid() && renderer.ctx.isAlive(state.desc.texture))
                findTexture(state.desc.texture, user, saved.texture);
            const EntityHandle parent = state.desc.parent;
            if (renderer.isLive(parent))
            {
                saved.parent = parent.index < fileIndices.size() ? fileIndices[parent.index] : -1;
                if (saved.parent < 0)
                    unsaved.push_back({.what = fmt::format("{}: its parent entity '{}' is not in the file", user, registry.entities[parent.index].name)});
                const MeshHandle parentMesh = registry.entities[parent.index].mesh;
                if (saved.parent >= 0 && state.desc.node >= 0 && renderer.isLive(parentMesh) &&
                    static_cast<size_t>(state.desc.node) < registry.meshes[parentMesh.index].animationNodeNames.size())
                    saved.parentNodeName = registry.meshes[parentMesh.index].animationNodeNames[static_cast<size_t>(state.desc.node)];
            }
            if (saved.parent < 0)
                saved.desc.node = -1;
            data.emitters.push_back(std::move(saved));
        }

        // Decals by their desc, in the order they were made (which orders the same priorities), their textures by path. One
        // whose albedo has no file, or was destroyed, is left out: without it the decal would paint its whole box.
        std::vector<const DecalState *> decals;
        for (const DecalState &state : renderer.gpuDecals->decals)
        {
            if (state.alive && state.scene == scene)
                decals.push_back(&state);
        }
        std::sort(decals.begin(), decals.end(), [](const DecalState *a, const DecalState *b)
                  { return a->serial < b->serial; });
        for (const DecalState *decal : decals)
        {
            const DecalState &state = *decal;
            const std::string user = fmt::format("a decal of scene {{{}, {}}}", scene.index, scene.generation);
            if (state.albedoLost)
            {
                unsaved.push_back({.what = fmt::format("{}: its albedo was destroyed", user)});
                continue;
            }
            SceneFileDecal saved = {.desc = state.desc};
            saved.desc.albedo = {};
            saved.desc.normal = {};
            saved.desc.orm = {};
            const struct
            {
                TextureHandle texture;
                int32_t *index;
            } textures[] = {{state.desc.albedo, &saved.albedo}, {state.desc.normal, &saved.normal}, {state.desc.orm, &saved.orm}};
            for (const auto &texture : textures)
            {
                if (texture.texture.isValid() && renderer.ctx.isAlive(texture.texture))
                    findTexture(texture.texture, user, *texture.index);
            }
            if (state.desc.albedo.isValid() && saved.albedo < 0)
                continue;
            data.decals.push_back(saved);
        }

        data.environment = sceneRef.environment;
        data.fog = sceneRef.fog;
        const EnvironmentHandle environment = sceneRef.environment.environment;
        data.environment.environment = {};
        SkyDesc sky;
        if (renderer.getSky(environment, sky))
        {
            data.atmosphere = sky;
        }
        else if (renderer.isLive(environment))
        {
            const auto source = impl.environmentSources.find(environment);
            std::string pathError = "made in code, with no file";
            if (source == impl.environmentSources.end() || !toScenePath(assetRoot, source->second, data.environmentPath, pathError))
            {
                data.environmentPath.clear();
                unsaved.push_back({.what = fmt::format("environment {{{}, {}}}: {}", environment.index, environment.generation, pathError)});
            }
        }
        data.animationTime = animation.clock;

        if (unsaved.empty())
            return true;
        if (options.skipUnsaved)
        {
            for (const Unsaved &item : unsaved)
                spdlog::warn("saveScene: left out {}.", describe(item));
            return true;
        }
        error = fmt::format("{} thing{} can't be named by a scene file (SceneSaveOptions::skipUnsaved leaves them out):", unsaved.size(), unsaved.size() == 1 ? "" : "s");
        for (const Unsaved &item : unsaved)
            error += "\n  " + describe(item);
        return false;
    }

    // fresh gets the meshes and textures this load added to the loader's cache, which a failed load destroys again; a
    // path the cache held already keeps its handle.
    bool SceneFiles::make(Renderer &renderer, AssetLoader &loader, const SceneFileData &data, LoadedScene &loaded, LoadedScene &fresh, std::string &error)
    {
        ZoneScoped;
        const AssetLoader::Impl &impl = *loader.impl;
        for (const std::string &path : data.meshes)
        {
            const size_t known = impl.meshSources.size();
            const MeshHandle mesh = loader.loadMesh(path);
            if (!mesh.isValid())
            {
                error = fmt::format("mesh '{}' can't be loaded", path);
                return false;
            }
            loaded.meshes.push_back(mesh);
            if (impl.meshSources.size() > known)
                fresh.meshes.push_back(mesh);
        }
        for (const SceneFileTexture &texture : data.textures)
        {
            const size_t known = impl.textureSources.size();
            const TextureHandle handle = loader.loadTexture(texture.path, texture.format);
            if (!handle.isValid())
            {
                error = fmt::format("texture '{}' can't be loaded", texture.path);
                return false;
            }
            loaded.textures.push_back(handle);
            if (impl.textureSources.size() > known)
                fresh.textures.push_back(handle);
        }
        if (!data.environmentPath.empty())
        {
            loaded.environment = loader.loadEnvironment(data.environmentPath);
            if (!loaded.environment.isValid())
            {
                error = fmt::format("environment '{}' can't be loaded", data.environmentPath);
                return false;
            }
        }
        if (data.atmosphere.has_value())
        {
            loaded.environment = renderer.createSky(*data.atmosphere);
            if (!loaded.environment.isValid())
            {
                error = "the environment's atmosphere can't be made";
                return false;
            }
        }

        loaded.scene = renderer.createScene();
        if (!loaded.scene.isValid())
        {
            error = "no scene can be made (MAX_SCENES)";
            return false;
        }

        for (size_t i = 0; i < data.materials.size(); ++i)
        {
            const Material &values = data.materials[i].material;
            const MaterialHandle material = renderer.createMaterial(values.type, {}, values.doubleSided);
            if (!material.isValid())
            {
                error = fmt::format("material {} can't be made", i);
                return false;
            }
            loaded.materials.push_back(material);
            Material updated = renderer.getMaterial(material);
            std::copy(std::begin(values.params), std::end(values.params), std::begin(updated.params));
            std::copy(std::begin(values.texCoords), std::end(values.texCoords), std::begin(updated.texCoords));
            std::copy(std::begin(values.textureTransforms), std::end(values.textureTransforms), std::begin(updated.textureTransforms));
            for (uint32_t slot = 0; slot < MAX_TEXTURE_SLOTS; ++slot)
            {
                const int32_t texture = data.materials[i].textures[slot];
                updated.textures[slot] = texture >= 0 ? loaded.textures[static_cast<size_t>(texture)] : TextureHandle{};
            }
            updated.alphaMode = values.alphaMode;
            updated.alphaCutoff = values.alphaCutoff;
            updated.blendMethod = values.blendMethod;
            updated.clipped = values.clipped;
            renderer.updateMaterial(material, updated);
        }

        // The plays' start times move by the clocks' difference, so each goes on from the pose it was saved at.
        const double clockShift = renderer.getAnimationTime() - data.animationTime;
        loaded.entities.reserve(data.entities.size());
        loaded.entityNames.reserve(data.entities.size());
        for (const SceneFileEntity &saved : data.entities)
        {
            const MeshHandle mesh = saved.mesh >= 0 ? loaded.meshes[static_cast<size_t>(saved.mesh)] : MeshHandle{};
            const MaterialHandle material = saved.material >= 0 ? loaded.materials[static_cast<size_t>(saved.material)] : MaterialHandle{};
            const EntityHandle entity = renderer.createEntity(saved.name, mesh, material, saved.transform);
            if (!entity.isValid())
            {
                error = fmt::format("entity '{}' can't be made (MAX_ENTITIES)", saved.name);
                return false;
            }
            loaded.entities.push_back(entity);
            loaded.entityNames.push_back(saved.name);
            renderer.addEntityToScene(loaded.scene, entity);
            if (!mesh.isValid())
                continue;
            if (!saved.tracks.empty() || saved.hasLayers)
            {
                // Clips and mask nodes are found by their names once the mesh is in; until then by their indices, which
                // the same file keeps. Every time moves by the clocks' difference.
                const bool loadedMesh = renderer.isLoaded(mesh);
                AnimationTrack tracks[MAX_ANIMATION_TRACKS];
                uint32_t trackCount = 0;
                for (const SceneFileTrack &savedTrack : saved.tracks)
                {
                    AnimationTrack track = savedTrack.track;
                    track.play.startTime += clockShift;
                    track.fadeStart += clockShift;
                    track.fadeEnd += clockShift;
                    if (!savedTrack.clip.empty() && track.play.clip != ALL_ANIMATION_CLIPS && loadedMesh)
                    {
                        const int32_t clip = renderer.findAnimation(mesh, savedTrack.clip);
                        if (clip >= 0)
                            track.play.clip = static_cast<uint32_t>(clip);
                        else
                            spdlog::warn("loadScene: entity '{}': its mesh has no clip '{}'; it plays clip {}.", saved.name, savedTrack.clip, track.play.clip);
                    }
                    tracks[trackCount++] = track;
                }
                AnimationLayerState layers[MAX_ANIMATION_LAYERS];
                for (uint32_t l = 0; l < MAX_ANIMATION_LAYERS; ++l)
                {
                    layers[l] = saved.layers[l].state;
                    layers[l].fadeStart += clockShift;
                    layers[l].fadeEnd += clockShift;
                    if (!saved.layers[l].maskNode.empty() && loadedMesh)
                    {
                        const int32_t node = renderer.findAnimationNode(mesh, saved.layers[l].maskNode);
                        if (node >= 0)
                            layers[l].desc.maskNode = node;
                        else
                            spdlog::warn("loadScene: entity '{}': its mesh has no node '{}'; layer {} masks node {}.", saved.name, saved.layers[l].maskNode, l,
                                         layers[l].desc.maskNode);
                    }
                }
                renderer.restoreAnimation(entity, tracks, trackCount, saved.hasLayers ? layers : nullptr);
            }
            if (saved.morphed)
                renderer.setMorphWeights(entity, saved.morphWeights.data(), static_cast<uint32_t>(saved.morphWeights.size()));
            if (saved.rootNode >= 0)
            {
                const int32_t node = saved.rootNodeName.empty() || !renderer.isLoaded(mesh) ? -1 : renderer.findAnimationNode(mesh, saved.rootNodeName);
                renderer.setRootMotion(entity, node >= 0 ? node : saved.rootNode, saved.rootTurns);
            }
            if (saved.receivesDecals != DecalReceive::AUTO)
                renderer.setReceivesDecals(entity, saved.receivesDecals);
        }
        // Attachments once every entity is made: a parent may come later in the file. Nodes by name once the mesh is in.
        for (size_t i = 0; i < data.entities.size(); ++i)
        {
            const SceneFileEntity &saved = data.entities[i];
            if (saved.parent < 0)
                continue;
            const EntityHandle parent = loaded.entities[static_cast<size_t>(saved.parent)];
            const MeshHandle parentMesh = renderer.registry.entities[parent.index].mesh;
            int32_t node = saved.parentNodeName.empty() || !renderer.isLoaded(parentMesh) ? -1 : renderer.findAnimationNode(parentMesh, saved.parentNodeName);
            if (node < 0)
                node = saved.parentNode;
            if (!renderer.attachEntity(loaded.entities[i], parent, node))
            {
                error = fmt::format("entity '{}' can't be attached to entity '{}'", saved.name, data.entities[static_cast<size_t>(saved.parent)].name);
                return false;
            }
        }

        for (size_t i = 0; i < data.cameras.size(); ++i)
        {
            const SceneFileCamera &saved = data.cameras[i];
            const CameraHandle camera = renderer.createCamera(saved.projection, saved.transform);
            if (!camera.isValid())
            {
                error = fmt::format("camera {} can't be made", i);
                return false;
            }
            loaded.cameras.push_back(camera);
            if (saved.hasController)
                renderer.setCameraController(camera, saved.controller);
            renderer.setCameraExposure(camera, saved.exposure);
            renderer.setCameraAutoExposure(camera, saved.autoExposure);
            renderer.setCameraBloomStrength(camera, saved.bloomStrength);
            renderer.setCameraAmbientOcclusion(camera, saved.ambientOcclusion);
            renderer.setCameraEnvironmentShadows(camera, saved.environmentShadows);
            if (saved.grid != Grid{} && !renderer.setCameraGrid(camera, saved.grid))
            {
                error = fmt::format("camera {}'s grid is not valid", i);
                return false;
            }
            if (saved.clipPlanes.count > 0 && !renderer.setCameraClipPlanes(camera, saved.clipPlanes))
            {
                error = fmt::format("camera {}'s clip planes are not valid", i);
                return false;
            }
            renderer.setCameraSectionFill(camera, saved.sectionFill);
            renderer.addCameraToScene(loaded.scene, camera);
        }

        for (size_t i = 0; i < data.lights.size(); ++i)
        {
            const Light &saved = data.lights[i];
            const LightHandle light = renderer.createLight(saved.type, saved.color, saved.position, saved.direction, saved.intensity, saved.range, saved.innerConeAngle, saved.outerConeAngle);
            if (!light.isValid())
            {
                error = fmt::format("light {} can't be made", i);
                return false;
            }
            loaded.lights.push_back(light);
            renderer.addLightToScene(loaded.scene, light);
        }

        // Emitters last: their parents are made, and their nodes found by name once the parent's mesh is in.
        for (size_t i = 0; i < data.emitters.size(); ++i)
        {
            const SceneFileEmitter &saved = data.emitters[i];
            ParticleEmitterDesc desc = saved.desc;
            desc.texture = saved.texture >= 0 ? loaded.textures[static_cast<size_t>(saved.texture)] : TextureHandle{};
            desc.meshPositions = saved.meshPositions.data();
            desc.meshVertexCount = static_cast<uint32_t>(saved.meshPositions.size());
            desc.meshIndices = saved.meshIndices.data();
            desc.meshIndexCount = static_cast<uint32_t>(saved.meshIndices.size());
            if (saved.parent >= 0)
            {
                desc.parent = loaded.entities[static_cast<size_t>(saved.parent)];
                const MeshHandle parentMesh = renderer.registry.entities[desc.parent.index].mesh;
                const int32_t node = saved.parentNodeName.empty() || !renderer.isLoaded(parentMesh) ? -1 : renderer.findAnimationNode(parentMesh, saved.parentNodeName);
                if (node >= 0)
                    desc.node = node;
            }
            const ParticleEmitterHandle emitter = renderer.createParticleEmitter(loaded.scene, desc);
            if (!emitter.isValid())
            {
                error = fmt::format("particle emitter {} can't be made", i);
                return false;
            }
            loaded.emitters.push_back(emitter);
        }

        for (size_t i = 0; i < data.decals.size(); ++i)
        {
            const SceneFileDecal &saved = data.decals[i];
            DecalDesc desc = saved.desc;
            desc.albedo = saved.albedo >= 0 ? loaded.textures[static_cast<size_t>(saved.albedo)] : TextureHandle{};
            desc.normal = saved.normal >= 0 ? loaded.textures[static_cast<size_t>(saved.normal)] : TextureHandle{};
            desc.orm = saved.orm >= 0 ? loaded.textures[static_cast<size_t>(saved.orm)] : TextureHandle{};
            const DecalHandle decal = renderer.createDecal(loaded.scene, desc);
            if (!decal.isValid())
            {
                error = fmt::format("decal {} can't be made", i);
                return false;
            }
            loaded.decals.push_back(decal);
        }

        SceneEnvironment environment = data.environment;
        environment.environment = loaded.environment;
        renderer.setSceneEnvironment(loaded.scene, environment);
        if (data.fog != SceneFog{})
            renderer.setSceneFog(loaded.scene, data.fog);
        return true;
    }

    // The environment is the load's own: the loader keeps no cache of environments.
    void SceneFiles::destroy(Renderer &renderer, LoadedScene &loaded)
    {
        if (renderer.isLive(loaded.environment))
            renderer.destroyEnvironment(loaded.environment);
        for (const ParticleEmitterHandle emitter : loaded.emitters)
        {
            if (renderer.isLive(emitter))
                renderer.destroyParticleEmitter(emitter);
        }
        for (const DecalHandle decal : loaded.decals)
        {
            if (renderer.isLive(decal))
                renderer.destroyDecal(decal);
        }
        if (renderer.isLive(loaded.scene))
            renderer.destroyScene(loaded.scene);
        for (const EntityHandle entity : loaded.entities)
        {
            if (renderer.isLive(entity))
                renderer.destroyEntity(entity);
        }
        for (const CameraHandle camera : loaded.cameras)
        {
            if (renderer.isLive(camera))
                renderer.destroyCamera(camera);
        }
        for (const LightHandle light : loaded.lights)
        {
            if (renderer.isLive(light))
                renderer.destroyLight(light);
        }
        for (const MaterialHandle material : loaded.materials)
        {
            if (renderer.isLive(material))
                renderer.destroyMaterial(material);
        }
        loaded = {};
    }

    void SceneFiles::destroyAssets(Renderer &renderer, const LoadedScene &fresh)
    {
        for (const MeshHandle mesh : fresh.meshes)
        {
            if (renderer.isLive(mesh))
                renderer.destroyMesh(mesh);
        }
        for (const TextureHandle &texture : fresh.textures)
        {
            if (renderer.ctx.isAlive(texture))
                renderer.destroyTexture(texture);
        }
    }

    bool saveMeshFile(const std::string &path, const MeshBuild &build)
    {
        ZoneScoped;
        if (!build.isValid())
        {
            spdlog::error("saveMeshFile: {}: the build is not valid (buildMesh refused it, or createMesh took it).", path);
            return false;
        }
        const MeshBuild::Data &source = *build.data;
        if (source.raw.pointCount > 0 || source.raw.glyphCount > 0 || !source.labels.empty())
        {
            spdlog::error("saveMeshFile: {}: a point cloud, glyph or label build has no .rmesh form.", path);
            return false;
        }
        GLTFRaw raw;
        raw.subGltfRaws.push_back({.objRaw = source.raw, .transform = glm::mat4(1.0f), .materialIndex = -1});
        CookedModel model;
        hashBytes(model.contentHash, source.raw.vertices.data(), source.raw.vertices.size() * sizeof(Vertex));
        hashBytes(model.contentHash, source.raw.indices.data(), source.raw.indices.size() * sizeof(uint32_t));
        hashBytes(model.contentHash, source.raw.colors.data(), source.raw.colors.size() * sizeof(uint32_t));
        const std::vector<unsigned char> bytes = writeCookedMesh(raw, model);
        if (!writeBinaryFile(path, bytes.data(), bytes.size()))
        {
            spdlog::error("saveMeshFile: {} can't be written.", path);
            return false;
        }
        return true;
    }

    bool saveScene(const Renderer &renderer, const AssetLoader &loader, SceneHandle scene, const std::string &path, const SceneSaveOptions &options)
    {
        ZoneScoped;
        SceneFileData data;
        std::string text;
        std::string error;
        if (!SceneFiles::collect(renderer, loader, scene, options, data, error) || !writeSceneFile(data, text, error))
        {
            spdlog::error("saveScene: {}: {}", path, error);
            return false;
        }
        const std::string file = loader.resolveAssetPath(path);
        if (!writeBinaryFile(file, text.data(), text.size()))
        {
            spdlog::error("saveScene: {} can't be written.", file);
            return false;
        }
        return true;
    }

    bool saveScene(Engine &engine, SceneHandle scene, const std::string &path, const SceneSaveOptions &options)
    {
        return saveScene(engine, engine.getAssetLoader(), scene, path, options);
    }

    bool loadScene(Renderer &renderer, AssetLoader &loader, const std::string &path, LoadedScene &loaded)
    {
        ZoneScoped;
        loaded = {};
        if (!SceneFiles::attached(renderer, loader))
        {
            spdlog::error("loadScene: {}: the AssetLoader is not this renderer's.", path);
            return false;
        }
        const std::string file = loader.resolveAssetPath(path);
        std::string text;
        std::string error;
        SceneFileData data;
        if (!readTextFile(file, text, error) || !parseSceneFile(text, data, error))
        {
            spdlog::error("loadScene: {}: {}", file, error);
            return false;
        }
        text = {};
        LoadedScene fresh;
        if (!SceneFiles::make(renderer, loader, data, loaded, fresh, error))
        {
            spdlog::error("loadScene: {}: {}; nothing of it was kept.", file, error);
            SceneFiles::destroy(renderer, loaded);
            SceneFiles::destroyAssets(renderer, fresh);
            return false;
        }
        return true;
    }

    bool loadScene(Engine &engine, const std::string &path, LoadedScene &loaded)
    {
        return loadScene(engine, engine.getAssetLoader(), path, loaded);
    }

    EntityHandle findLoadedEntity(const LoadedScene &loaded, const std::string &name)
    {
        for (size_t i = 0; i < loaded.entityNames.size() && i < loaded.entities.size(); ++i)
        {
            if (loaded.entityNames[i] == name)
                return loaded.entities[i];
        }
        return {};
    }

    void destroyLoadedScene(Renderer &renderer, LoadedScene &loaded)
    {
        SceneFiles::destroy(renderer, loaded);
    }

}
