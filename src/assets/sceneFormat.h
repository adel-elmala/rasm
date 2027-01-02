// clang-format off
#pragma once

#include "assets/meshImport.h"
#include "rasm/animation.h"
#include "rasm/camera.h"
#include "rasm/decal.h"
#include "rasm/light.h"
#include "rasm/particles.h"
#include "rasm/scene.h"
#include "rasm/sky.h"
#include "rasm/transform.h"
#include "renderer/animationPlayback.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace rasm
{

    constexpr uint32_t          SCENE_FILE_MAX_STRING           = 4096;
    constexpr uint32_t          SCENE_FILE_MAX_ASSETS           = 1u << 20;
    constexpr uint32_t          SCENE_FILE_MAX_MORPH_WEIGHTS    = 1u << 16;

    struct SceneFileTexture
    {
        std::string                 path;
        Format                      format          = Format::R8G8B8A8_SRGB;
    };

    // A track as it was at the file's clock, its clip by name (empty: by its index only).
    struct SceneFileTrack
    {
        AnimationTrack              track           = {};
        std::string                 clip;
    };

    struct SceneFileLayer
    {
        AnimationLayerState         state           = {};
        std::string                 maskNode;                       // the mask node's name, found again at load
    };

    struct SceneFileEntity
    {
        std::string                 name;
        int32_t                     mesh            = -1;
        int32_t                     material        = -1;
        Transform                   transform       = {};
        std::vector<SceneFileTrack> tracks;
        bool                        hasLayers       = false;
        SceneFileLayer              layers[MAX_ANIMATION_LAYERS];
        bool                        morphed         = false;
        std::vector<float>          morphWeights;
        int32_t                     parent          = -1;           // attached to this entity of the file (attachEntity), -1: none
        int32_t                     parentNode      = -1;           // its node, by index
        std::string                 parentNodeName;                 // and by name, found again at load
        int32_t                     rootNode        = -1;           // the root motion node (setRootMotion), -1: none
        std::string                 rootNodeName;
        bool                        rootTurns       = false;        // setRootMotion's turn
        DecalReceive                receivesDecals  = DecalReceive::AUTO;
    };

    struct SceneFileCamera
    {
        CameraProjection            projection      = {.type = CameraProjection::Type::PERSPECTIVE, .perspective = {.fovY = 45.0f, .aspect = 16.0f / 9.0f, .nearZ = 0.1f, .farZ = 0.0f}};
        Transform                   transform       = {};
        bool                        hasController   = false;
        CameraController            controller      = {.type = CameraController::Type::NONE};
        float                       exposure        = 1.0f;
        AutoExposure                autoExposure    = {};
        float                       bloomStrength   = 0.04f;
        AmbientOcclusion            ambientOcclusion = {};
        EnvironmentShadows          environmentShadows = {};
        Grid                        grid            = {};
        ClipPlanes                  clipPlanes      = {};
        SectionFill                 sectionFill     = {};
    };

    // An emitter by its desc: its texture and parent by their index in the file, its MESH triangles in it. Its particles
    // are not saved: it starts over at load.
    struct SceneFileEmitter
    {
        ParticleEmitterDesc         desc            = {};           // its texture, parent and mesh pointers are not used
        int32_t                     texture         = -1;           // a texture of the file, -1: none
        int32_t                     parent          = -1;           // an entity of the file, -1: none
        std::string                 parentNodeName;                 // desc.node by name, found again at load
        std::vector<glm::vec3>      meshPositions;
        std::vector<uint32_t>       meshIndices;
    };

    // A decal by its desc: its textures by their index in the file.
    struct SceneFileDecal
    {
        DecalDesc                   desc            = {};           // its texture handles are not used
        int32_t                     albedo          = -1;           // a texture of the file, -1: none
        int32_t                     normal          = -1;
        int32_t                     orm             = -1;
    };

    struct SceneFileData
    {
        double                          animationTime   = 0.0;
        std::string                     environmentPath;
        std::optional<SkyDesc>          atmosphere;                     // the environment is a sky, and has no path
        SceneEnvironment                environment     = {};
        SceneFog                        fog             = {};
        std::vector<std::string>        meshes;
        std::vector<SceneFileTexture>   textures;
        std::vector<ImportMaterial>     materials;
        std::vector<SceneFileEntity>    entities;
        std::vector<SceneFileCamera>    cameras;
        std::vector<Light>              lights;
        std::vector<SceneFileEmitter>   emitters;
        std::vector<SceneFileDecal>     decals;
    };

    bool                        writeSceneFile(const SceneFileData& data, std::string& text, std::string& error);
    bool                        parseSceneFile(const std::string& text, SceneFileData& data, std::string& error);
    bool                        checkScenePath(const std::string& path, std::string& normalized, std::string& error);

}
// clang-format on
