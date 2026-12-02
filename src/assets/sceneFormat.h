// clang-format off
#pragma once

#include "assets/meshImport.h"
#include "rasm/animation.h"
#include "rasm/camera.h"
#include "rasm/light.h"
#include "rasm/scene.h"
#include "rasm/transform.h"
#include "renderer/animationPlayback.h"

#include <cstdint>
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
    };

    struct SceneFileCamera
    {
        CameraProjection            projection      = {.type = CameraProjection::Type::PERSPECTIVE, .perspective = {.fovY = 45.0f, .aspect = 16.0f / 9.0f, .nearZ = 0.1f, .farZ = 0.0f}};
        Transform                   transform       = {};
        bool                        hasController   = false;
        CameraController            controller      = {.type = CameraController::Type::NONE};
        float                       exposure        = 1.0f;
        float                       bloomStrength   = 0.04f;
        Grid                        grid            = {};
    };

    struct SceneFileData
    {
        double                          animationTime   = 0.0;
        std::string                     environmentPath;
        SceneEnvironment                environment     = {};
        std::vector<std::string>        meshes;
        std::vector<SceneFileTexture>   textures;
        std::vector<ImportMaterial>     materials;
        std::vector<SceneFileEntity>    entities;
        std::vector<SceneFileCamera>    cameras;
        std::vector<Light>              lights;
    };

    bool                        writeSceneFile(const SceneFileData& data, std::string& text, std::string& error);
    bool                        parseSceneFile(const std::string& text, SceneFileData& data, std::string& error);
    bool                        checkScenePath(const std::string& path, std::string& normalized, std::string& error);

}
// clang-format on
