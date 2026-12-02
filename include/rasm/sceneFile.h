// clang-format off
#pragma once

#include "rasm/handle.h"
#include "rasm/mesh.h"

#include <cstdint>
#include <string>
#include <vector>

namespace rasm
{

    class AssetLoader;
    class Engine;
    class Renderer;

    constexpr uint32_t                  SCENE_FILE_VERSION      = 1;

    struct SceneMeshFile
    {
        MeshHandle                      mesh;
        std::string                     path;
    };

    struct SceneSaveOptions
    {
        const SceneMeshFile*            meshFiles               = nullptr;
        uint32_t                        meshFileCount           = 0;
        bool                            skipUnsaved             = false;
    };

    struct LoadedScene
    {
        SceneHandle                     scene;
        std::vector<EntityHandle>       entities;
        std::vector<std::string>        entityNames;
        std::vector<CameraHandle>       cameras;
        std::vector<LightHandle>        lights;
        std::vector<ParticleEmitterHandle> emitters;
        std::vector<DecalHandle>        decals;
        std::vector<MaterialHandle>     materials;
        std::vector<MeshHandle>         meshes;
        std::vector<TextureHandle>      textures;
        EnvironmentHandle               environment;
    };

    bool                                saveMeshFile(const std::string& path, const MeshBuild& build);
    bool                                saveScene(const Renderer& renderer, const AssetLoader& loader, SceneHandle scene, const std::string& path, const SceneSaveOptions& options = {});
    bool                                saveScene(Engine& engine, SceneHandle scene, const std::string& path, const SceneSaveOptions& options = {});
    bool                                loadScene(Renderer& renderer, AssetLoader& loader, const std::string& path, LoadedScene& loaded);
    bool                                loadScene(Engine& engine, const std::string& path, LoadedScene& loaded);
    EntityHandle                        findLoadedEntity(const LoadedScene& loaded, const std::string& name);
    void                                destroyLoadedScene(Renderer& renderer, LoadedScene& loaded);

}
// clang-format on
