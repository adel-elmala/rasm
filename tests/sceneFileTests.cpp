#include "rasm/sceneFile.h"
#include "assets/cookedMesh.h"
#include "assets/meshBuild.h"
#include "assets/sceneFormat.h"

#include "doctest/doctest.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

using namespace rasm;

namespace
{
    float floatFromBits(uint32_t bits)
    {
        float value = 0.0f;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    }

    uint32_t bitsOf(float value)
    {
        uint32_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        return bits;
    }

    uint64_t bitsOf(double value)
    {
        uint64_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        return bits;
    }

    // Every kind of record, with numbers that need all their digits: a long double, the two floats whose shortest form
    // reads back wrong through a double, a subnormal, -0 and big and small exponents.
    SceneFileData makeScene()
    {
        SceneFileData data;
        data.animationTime = 12345.678901234567;
        data.environmentPath = "environments/venice_sunset_2k.hdr";
        data.environment.intensity = 0.7f;
        data.environment.rotation = 1.15f;
        data.environment.sky = false;
        data.environment.orientation = glm::quat(0.9f, 0.1f, 0.3f, -0.2f);
        data.meshes = {"models/gltf/Fox/Fox.glb", "levels/ground.rmesh"};
        data.textures = {{.path = "models/obj/rubber_duck/rubber_duck.jpg", .format = Format::R8G8B8A8_SRGB}, {.path = "textures/n.png", .format = Format::R8G8B8A8_UNORM}};

        ImportMaterial material;
        material.material.type = MaterialType::PBR;
        for (uint32_t i = 0; i < MAX_PARAM_SLOTS; ++i)
            material.material.params[i] = 0.1f * static_cast<float>(i + 1);
        material.material.params[0] = floatFromBits(0x15ae43fd);
        material.material.params[1] = floatFromBits(0x95ae43fd);
        material.material.params[2] = floatFromBits(0x00000001);
        material.material.params[3] = -0.0f;
        material.material.alphaMode = AlphaMode::MASK;
        material.material.alphaCutoff = 0.33f;
        material.material.blendMethod = BlendMethod::WEIGHTED;
        material.material.clipped = false;
        material.material.doubleSided = true;
        material.textures[0] = 0;
        material.textures[3] = 1;
        material.material.texCoords[3] = 1;
        material.material.textureTransforms[3] = {.offset = glm::vec2(0.25f, 0.5f), .rotation = 0.3f, .scale = glm::vec2(2.0f, 3.0f)};
        material.material.textureTransforms[4].rotation = 1e-30f;
        data.materials.push_back(material);
        ImportMaterial unlit;
        unlit.material.type = MaterialType::UNLIT;
        unlit.material.params[0] = 3.4028235e38f;
        data.materials.push_back(unlit);

        SceneFileEntity fox = {.name = "fox \"quoted\" \\ \n tab\t é", .mesh = 0, .material = 0};
        fox.transform.position = glm::dvec3(6378137.123456789, -0.1, 1e-300);
        fox.transform.rotation = glm::quat(0.70710677f, 0.0f, 0.70710677f, 0.0f);
        fox.transform.scale = glm::vec3(0.009f);
        AnimationTrack run = {.play = {.clip = 2, .startTime = 1.0 / 3.0, .clipTime = 0.25f, .speed = -1.5f, .loop = AnimationLoop::PING_PONG, .layer = 1, .fadeTime = 0.3f},
                              .weightFrom = 0.25f,
                              .weightTo = 0.75f,
                              .fadeStart = 1.0 / 7.0,
                              .fadeEnd = 2.5,
                              .fadingOut = true};
        fox.tracks.push_back({.track = run, .clip = "Run"});
        fox.hasLayers = true;
        fox.layers[1] = {.state = {.desc = {.weight = 0.5f, .fadeTime = 0.2f, .blend = AnimationBlend::ADDITIVE, .maskNode = 7}, .weightFrom = 0.125f, .fadeStart = 3.0, .fadeEnd = 3.25},
                         .maskNode = "b_Neck_04"};
        fox.rootNode = 3;
        fox.rootNodeName = "b_Root_00";
        fox.rootTurns = true;
        data.entities.push_back(fox);
        SceneFileEntity cube = {.name = "cube", .mesh = 1};
        cube.tracks.push_back({.track = {.play = {.clip = ALL_ANIMATION_CLIPS}, .weightFrom = 1.0f, .weightTo = 1.0f}});
        cube.morphed = true;
        cube.morphWeights = {0.5f, 1.0f / 3.0f};
        data.entities.push_back(cube);
        data.entities.push_back({.name = "empty"});
        SceneFileEntity unweighted = {.name = "no weights", .mesh = 1, .morphed = true};
        data.entities.push_back(unweighted);
        data.entities.push_back({.name = "sword", .mesh = 1, .parent = 0, .parentNode = 11, .parentNodeName = "b_RightHand_08"});

        SceneFileCamera perspective;
        perspective.transform.position = glm::dvec3(1.0 / 7.0, 2.0, 3.0);
        perspective.hasController = true;
        perspective.controller = {.type = CameraController::Type::TRACK_BALL,
                                  .trackBall = {.radius = 3.5f, .center = glm::dvec3(0.1, 0.2, 0.3), .orbitSensitivity = 1.0f, .style = CameraController::OrbitStyle::ARCBALL, .up = glm::vec3(0.0f, 1.0f, 0.0f)},
                                  .easingSpeed = 6.0f};
        perspective.exposure = 1.5f;
        perspective.autoExposure = {.enabled = true, .minimum = 0.25f, .maximum = 4.0f, .brightenSeconds = 2.0f, .darkenSeconds = 0.5f};
        perspective.bloomStrength = 0.1f;
        perspective.ambientOcclusion = {.radius = 1.25f, .strength = 0.75f};
        perspective.environmentShadows = {.distance = 20.0f, .strength = 0.5f};
        perspective.grid.enabled = true;
        perspective.grid.cellSize = 0.125;
        perspective.grid.subdivisions = 4;
        perspective.clipPlanes = makeClipBox(glm::dvec3(6370000.25, 0.1, -3.0), glm::dvec3(1.0, 2.0, 3.0));
        perspective.sectionFill = {.enabled = true, .hatchColor = glm::vec4(0.1f, 0.2f, 0.3f, 0.5f), .hatchSpacing = 12.0f, .hatchWidth = 2.0f};
        data.cameras.push_back(perspective);
        SceneFileCamera orthographic;
        orthographic.projection = {.type = CameraProjection::Type::ORTHOGRAPHIC, .orthographic = {.left = -2.0f, .right = 2.0f, .bottom = -1.0f, .top = 1.0f, .nearZ = 0.5f, .farZ = 50.0f}};
        orthographic.hasController = true;
        orthographic.controller = {.type = CameraController::Type::FREE_FLY, .freeFly = {.yaw = 0.5f, .pitch = -0.25f, .speed = 4.0f, .lookSensitivity = 2.0f, .up = glm::vec3(0.0f)}};
        data.cameras.push_back(orthographic);

        data.lights.push_back({.type = LightType::DIRECTIONAL, .intensity = 2.0f, .range = 0.0f, .color = glm::vec3(1.0f, 0.85f, 0.7f), .direction = glm::vec3(0.4f, -0.6f, -0.7f)});
        data.lights.push_back({.type = LightType::SPOT, .intensity = 30.0f, .range = 12.0f, .position = glm::dvec3(1e7 + 0.5, 3.0, -4.0), .innerConeAngle = 0.2f, .outerConeAngle = 0.6f});
        return data;
    }

    std::string writeText(const SceneFileData &data)
    {
        std::string text;
        std::string error;
        REQUIRE(writeSceneFile(data, text, error));
        return text;
    }

    bool parses(const std::string &text, std::string &error)
    {
        SceneFileData data;
        return parseSceneFile(text, data, error);
    }

    constexpr const char *MINIMAL = R"({"format": "rasm-scene", "version": 1})";
}

TEST_CASE("scene file: write, parse and write again gives the same bytes and the same numbers")
{
    const SceneFileData data = makeScene();
    const std::string text = writeText(data);
    SceneFileData parsed;
    std::string error;
    REQUIRE_MESSAGE(parseSceneFile(text, parsed, error), error);
    CHECK(writeText(parsed) == text);

    CHECK(bitsOf(parsed.animationTime) == bitsOf(data.animationTime));
    for (uint32_t i = 0; i < MAX_PARAM_SLOTS; ++i)
        CHECK(bitsOf(parsed.materials[0].material.params[i]) == bitsOf(data.materials[0].material.params[i]));
    const Transform &transform = parsed.entities[0].transform;
    CHECK(bitsOf(transform.position.x) == bitsOf(6378137.123456789));
    CHECK(bitsOf(transform.position.z) == bitsOf(1e-300));
    CHECK(bitsOf(transform.scale.x) == bitsOf(0.009f));
    CHECK(parsed.entities[0].name == data.entities[0].name);
    REQUIRE(parsed.entities[0].tracks.size() == 1);
    const SceneFileTrack &track = parsed.entities[0].tracks[0];
    CHECK(track.clip == "Run");
    CHECK(track.track.play.clip == 2);
    CHECK(bitsOf(track.track.play.startTime) == bitsOf(1.0 / 3.0));
    CHECK(track.track.play.loop == AnimationLoop::PING_PONG);
    CHECK(track.track.play.layer == 1);
    CHECK(track.track.play.fadeTime == 0.3f);
    CHECK(track.track.weightFrom == 0.25f);
    CHECK(track.track.weightTo == 0.75f);
    CHECK(bitsOf(track.track.fadeStart) == bitsOf(1.0 / 7.0));
    CHECK(track.track.fadingOut);
    REQUIRE(parsed.entities[0].hasLayers);
    const SceneFileLayer &layer = parsed.entities[0].layers[1];
    CHECK(layer.maskNode == "b_Neck_04");
    CHECK(layer.state.desc.maskNode == 7);
    CHECK(layer.state.desc.blend == AnimationBlend::ADDITIVE);
    CHECK(layer.state.desc.weight == 0.5f);
    CHECK(layer.state.weightFrom == 0.125f);
    CHECK(bitsOf(layer.state.fadeEnd) == bitsOf(3.25));
    CHECK(parsed.entities[0].layers[0].state.desc.maskNode == -1);
    REQUIRE(parsed.entities[1].tracks.size() == 1);
    CHECK(parsed.entities[1].tracks[0].track.play.clip == ALL_ANIMATION_CLIPS);
    CHECK(parsed.entities[1].morphWeights.size() == 2);
    CHECK(parsed.entities[2].mesh == -1);
    CHECK(parsed.entities[2].tracks.empty());
    CHECK(parsed.entities[3].morphed);
    CHECK(parsed.entities[3].morphWeights.empty());
    CHECK(parsed.entities[0].rootNode == 3);
    CHECK(parsed.entities[0].rootNodeName == "b_Root_00");
    CHECK(parsed.entities[0].parent == -1);
    CHECK(parsed.entities[4].parent == 0);
    CHECK(parsed.entities[4].parentNode == 11);
    CHECK(parsed.entities[4].parentNodeName == "b_RightHand_08");
    CHECK(parsed.entities[0].rootTurns);
    CHECK(parsed.entities[4].rootNode == -1);
    CHECK(parsed.materials[0].textures[3] == 1);
    CHECK(parsed.materials[0].material.texCoords[3] == 1);
    CHECK(parsed.materials[0].material.blendMethod == BlendMethod::WEIGHTED);
    CHECK(parsed.textures[1].format == Format::R8G8B8A8_UNORM);
    CHECK(parsed.cameras[0].controller.trackBall.style == CameraController::OrbitStyle::ARCBALL);
    CHECK(parsed.cameras[0].grid.cellSize == 0.125);
    CHECK(parsed.cameras[0].ambientOcclusion == AmbientOcclusion{.radius = 1.25f, .strength = 0.75f});
    CHECK(parsed.cameras[1].ambientOcclusion == AmbientOcclusion{});
    CHECK(parsed.cameras[0].environmentShadows == EnvironmentShadows{.distance = 20.0f, .strength = 0.5f});
    CHECK(parsed.cameras[1].environmentShadows == EnvironmentShadows{});
    CHECK(parsed.cameras[0].autoExposure == AutoExposure{.enabled = true, .minimum = 0.25f, .maximum = 4.0f, .brightenSeconds = 2.0f, .darkenSeconds = 0.5f});
    CHECK(parsed.cameras[1].autoExposure == AutoExposure{});
    CHECK(parsed.cameras[0].clipPlanes == makeClipBox(glm::dvec3(6370000.25, 0.1, -3.0), glm::dvec3(1.0, 2.0, 3.0)));
    CHECK(parsed.cameras[1].clipPlanes.count == 0);
    CHECK(parsed.cameras[0].sectionFill == SectionFill{.enabled = true, .hatchColor = glm::vec4(0.1f, 0.2f, 0.3f, 0.5f), .hatchSpacing = 12.0f, .hatchWidth = 2.0f});
    CHECK(parsed.cameras[1].sectionFill == SectionFill{});
    CHECK_FALSE(parsed.materials[0].material.clipped);
    CHECK(parsed.cameras[1].projection.type == CameraProjection::Type::ORTHOGRAPHIC);
    CHECK(parsed.cameras[1].controller.type == CameraController::Type::FREE_FLY);
    CHECK(parsed.lights[1].type == LightType::SPOT);
    CHECK(bitsOf(parsed.lights[1].position.x) == bitsOf(1e7 + 0.5));
    CHECK(parsed.environmentPath == data.environmentPath);
    CHECK(parsed.environment.sky == false);
}

TEST_CASE("scene file: a sky round-trips as the environment's atmosphere, without a path")
{
    SceneFileData data = makeScene();
    data.environmentPath.clear();
    data.atmosphere = SkyDesc{.sunDirection = glm::vec3(0.1f, 0.3f, -0.7f), .sunIntensity = 4.5f, .altitude = 1200.0f, .haze = 2.5f, .groundColor = glm::vec3(0.1f, 0.2f, 0.3f), .sunDisk = false};
    SceneFileData parsed;
    std::string error;
    std::string text;
    REQUIRE(writeSceneFile(data, text, error));
    REQUIRE(parseSceneFile(text, parsed, error));
    REQUIRE(parsed.atmosphere.has_value());
    CHECK(*parsed.atmosphere == *data.atmosphere);
    CHECK(parsed.environmentPath.empty());
}

TEST_CASE("scene file: fog round-trips, and a scene without it has no key")
{
    SceneFileData data = makeScene();
    SceneFileData parsed;
    std::string error;
    std::string text;
    REQUIRE(writeSceneFile(data, text, error));
    CHECK(text.find("\"fog\"") == std::string::npos);
    data.fog = {.enabled = true, .visibility = 320.0f, .scaleHeight = 25.0f, .baseHeight = 6378137.1, .color = glm::vec3(0.9f, 0.8f, 0.7f), .fromSky = false, .skyAmount = 0.25f};
    REQUIRE(writeSceneFile(data, text, error));
    REQUIRE(parseSceneFile(text, parsed, error));
    CHECK(parsed.fog == data.fog);
    data.fog.visibility = 0.0f;
    CHECK_FALSE(writeSceneFile(data, text, error));
}

TEST_CASE("scene file: particle emitters round-trip by their desc, a MESH one with its triangles")
{
    SceneFileData data = makeScene();
    SceneFileEmitter sparks;
    sparks.desc.transform.position = glm::dvec3(6378137.25, 1.0 / 3.0, -2.0);
    sparks.desc.capacity = 700;
    sparks.desc.seed = 42;
    sparks.desc.rate = 33.5f;
    sparks.desc.bursts[0] = {.time = 0.5f, .count = 40, .cycles = 0, .interval = 2.5f};
    sparks.desc.burstCount = 1;
    sparks.desc.shape = ParticleShape::CONE;
    sparks.desc.coneAngle = 0.6f;
    sparks.desc.collision = ParticleCollision::BOUNCE;
    sparks.desc.blend = ParticleBlend::SORTED;
    sparks.desc.colors[0] = {.time = 0.0f, .color = glm::vec4(1.0f, 0.5f, 0.25f, 1.0f)};
    sparks.desc.colors[1] = {.time = 1.0f, .color = glm::vec4(0.0f)};
    sparks.desc.colorCount = 2;
    sparks.desc.sizes[0] = {.time = 0.5f, .size = 3.0f};
    sparks.desc.sizeCount = 1;
    sparks.desc.node = 11;
    sparks.texture = 1;
    sparks.parent = 4;
    sparks.parentNodeName = "b_RightHand_08";
    data.emitters.push_back(sparks);
    SceneFileEmitter ring;
    ring.desc.shape = ParticleShape::MESH;
    ring.meshPositions = {glm::vec3(0.0f), glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f / 3.0f, 0.0f)};
    ring.meshIndices = {0, 1, 2};
    data.emitters.push_back(ring);

    const std::string text = writeText(data);
    SceneFileData parsed;
    std::string error;
    REQUIRE_MESSAGE(parseSceneFile(text, parsed, error), error);
    CHECK(writeText(parsed) == text);
    REQUIRE(parsed.emitters.size() == 2);
    const SceneFileEmitter &read = parsed.emitters[0];
    CHECK(bitsOf(read.desc.transform.position.y) == bitsOf(1.0 / 3.0));
    CHECK(read.desc.capacity == 700);
    CHECK(read.desc.seed == 42);
    CHECK(read.desc.rate == 33.5f);
    CHECK(read.desc.burstCount == 1);
    CHECK(read.desc.bursts[0].cycles == 0);
    CHECK(read.desc.bursts[0].interval == 2.5f);
    CHECK(read.desc.shape == ParticleShape::CONE);
    CHECK(read.desc.collision == ParticleCollision::BOUNCE);
    CHECK(read.desc.blend == ParticleBlend::SORTED);
    CHECK(read.desc.colorCount == 2);
    CHECK(read.desc.colors[0].color.z == 0.25f);
    CHECK(read.desc.sizeCount == 1);
    CHECK(read.desc.sizes[0].size == 3.0f);
    CHECK(read.texture == 1);
    CHECK(read.parent == 4);
    CHECK(read.desc.node == 11);
    CHECK(read.parentNodeName == "b_RightHand_08");
    REQUIRE(parsed.emitters[1].meshPositions.size() == 3);
    CHECK(bitsOf(parsed.emitters[1].meshPositions[2].y) == bitsOf(1.0f / 3.0f));
    CHECK(parsed.emitters[1].meshIndices == std::vector<uint32_t>{0, 1, 2});

    // A scene without emitters has no key, so its file stays as it was.
    CHECK(writeText(makeScene()).find("emitters") == std::string::npos);
    // A texture or parent the file does not have is refused.
    const std::string badTexture = R"({"format": "rasm-scene", "version": 1, "emitters": [{"texture": 0}]})";
    CHECK_FALSE(parses(badTexture, error));
    CHECK(error.find("emitters[0].texture") != std::string::npos);
    const std::string badIndex = R"({"format": "rasm-scene", "version": 1, "emitters": [{"shape": "MESH", "meshPositions": [0, 0, 0], "meshIndices": [0, 0, 1]}]})";
    CHECK_FALSE(parses(badIndex, error));
}

TEST_CASE("scene file: numbers are written in their shortest exact form")
{
    SceneFileData data;
    data.entities.push_back({.name = "a"});
    data.entities[0].transform.scale = glm::vec3(0.1f, 0.009f, 1.0f);
    data.entities[0].transform.position = glm::dvec3(0.1, -0.0, 6378137.0);
    const std::string text = writeText(data);
    CHECK(text.find("\"scale\": [0.1, 0.009, 1]") != std::string::npos);
    CHECK(text.find("\"position\": [0.1, -0.0, 6378137]") != std::string::npos);
    SceneFileData parsed;
    std::string error;
    REQUIRE(parseSceneFile(text, parsed, error));
    CHECK(std::signbit(parsed.entities[0].transform.position.y));
}

TEST_CASE("scene file: an infinite far plane is written as 0, and a value that is not finite is refused")
{
    SceneFileData data;
    SceneFileCamera camera;
    camera.projection.perspective.farZ = INFINITY;
    data.cameras.push_back(camera);
    CHECK(writeText(data).find("\"farZ\": 0") != std::string::npos);

    data.entities.push_back({.name = "nan"});
    data.entities[0].transform.position.x = NAN;
    std::string text;
    std::string error;
    CHECK_FALSE(writeSceneFile(data, text, error));
    CHECK(error.find("nan") != std::string::npos);
}

TEST_CASE("scene file: a save refuses what a load would refuse")
{
    SceneFileData data;
    data.entities.push_back({.name = std::string(SCENE_FILE_MAX_STRING + 1, 'a')});
    std::string text;
    std::string error;
    CHECK_FALSE(writeSceneFile(data, text, error));
    CHECK(error.find("longer than") != std::string::npos);
    data.entities[0].name.resize(SCENE_FILE_MAX_STRING);
    REQUIRE(writeSceneFile(data, text, error));
    SceneFileData parsed;
    CHECK(parseSceneFile(text, parsed, error));
    std::string normalized;
    CHECK_FALSE(checkScenePath(std::string(SCENE_FILE_MAX_STRING + 1, 'a'), normalized, error));
}

TEST_CASE("scene file: bytes that are not UTF-8 are written as U+FFFD")
{
    SceneFileData data;
    data.entities.push_back({.name = std::string("a\xff"
                                                 "b\xc3",
                                                 4)});
    const std::string text = writeText(data);
    SceneFileData parsed;
    std::string error;
    REQUIRE_MESSAGE(parseSceneFile(text, parsed, error), error);
    CHECK(parsed.entities[0].name == "a\xEF\xBF\xBD"
                                     "b\xEF\xBF\xBD");
}

TEST_CASE("scene file: missing keys take their defaults and unknown keys are ignored")
{
    SceneFileData data;
    std::string error;
    REQUIRE(parseSceneFile(MINIMAL, data, error));
    CHECK(data.entities.empty());
    CHECK(data.environment.intensity == 1.0f);

    const std::string text = R"({"format": "rasm-scene", "version": 1, "future": {"x": [1, 2]}, "meshes": [{"path": "a.glb", "lod": 3}],
        "entities": [{"mesh": 0, "glow": true}], "cameras": [{"projection": {"type": "PERSPECTIVE"}}],
        "materials": [{"sheen": 1}], "lights": [{}]})";
    REQUIRE_MESSAGE(parseSceneFile(text, data, error), error);
    CHECK(data.entities[0].name.empty());
    CHECK(data.entities[0].mesh == 0);
    CHECK(data.entities[0].transform.scale == glm::vec3(1.0f));
    CHECK(data.cameras[0].projection.perspective.nearZ == 0.1f);
    CHECK(data.cameras[0].hasController == false);
    CHECK(data.materials[0].material.type == MaterialType::PBR);
    CHECK(data.materials[0].material.params[static_cast<uint32_t>(PbrParam::ROUGHNESS)] == 1.0f);
    CHECK(data.lights[0].type == LightType::POINT);
}

TEST_CASE("scene file: a malformed or hostile file fails with an error that says where")
{
    struct Case
    {
        const char *text;
        const char *error;
    };
    const Case cases[] = {
        {"", "parse"},
        {"[]", "not a JSON object"},
        {R"({"version": 1})", "format"},
        {R"({"format": "rasm-scene", "version": 2})", "version 1"},
        {R"({"format": "rasm-scene", "version": "1"})", "version 1"},
        {R"({"format": "rasm-scene", "version": 1, "meshes": {}})", "meshes: expected an array"},
        {R"({"format": "rasm-scene", "version": 1, "meshes": [3]})", "meshes[0]: expected an object"},
        {R"({"format": "rasm-scene", "version": 1, "meshes": [{}]})", "meshes[0].path: missing"},
        {R"({"format": "rasm-scene", "version": 1, "meshes": [{"path": "/etc/passwd"}]})", "absolute"},
        {R"({"format": "rasm-scene", "version": 1, "meshes": [{"path": "C:/x.glb"}]})", "x.glb"},
        {R"({"format": "rasm-scene", "version": 1, "meshes": [{"path": "a/../../x.glb"}]})", "leaves the asset root"},
        {R"({"format": "rasm-scene", "version": 1, "meshes": [{"path": ".."}]})", "leaves the asset root"},
        {R"({"format": "rasm-scene", "version": 1, "meshes": [{"path": ""}]})", "empty"},
        {R"({"format": "rasm-scene", "version": 1, "meshes": [{"path": "a\u0000b.glb"}]})", "control character"},
        {R"({"format": "rasm-scene", "version": 1, "entities": [{"mesh": 0}]})", "entities[0].mesh: 0 is out of range"},
        {R"({"format": "rasm-scene", "version": 1, "meshes": [{"path": "a.glb"}], "entities": [{"mesh": -1}]})", "entities[0].mesh: expected a whole number"},
        {R"({"format": "rasm-scene", "version": 1, "meshes": [{"path": "a.glb"}], "entities": [{"mesh": 0.5}]})", "whole number"},
        {R"({"format": "rasm-scene", "version": 1, "entities": [{"position": [1, 2]}]})", "entities[0].position: expected an array of 3"},
        {R"({"format": "rasm-scene", "version": 1, "entities": [{"position": [1, "2", 3]}]})", "expected a number"},
        {R"({"format": "rasm-scene", "version": 1, "entities": [{"position": [1, 2, 1e999]}]})", ""},
        {R"({"format": "rasm-scene", "version": 1, "entities": [{"scale": [1, 2, 1e39]}]})", "too large for a float"},
        {R"({"format": "rasm-scene", "version": 1, "entities": [{"position": [NaN, 2, 3]}]})", "parse"},
        {R"({"format": "rasm-scene", "version": 1, "entities": [{"name": 7}]})", "entities[0].name: expected a string"},
        {R"({"format": "rasm-scene", "version": 1, "entities": [{"animation": {"clipIndex": 4294967295}}]})", "out of range"},
        {R"({"format": "rasm-scene", "version": 1, "entities": [{"animation": {"speed": true}}]})", "entities[0].animation.speed: expected a number"},
        {R"({"format": "rasm-scene", "version": 1, "entities": [{"tracks": [{"loop": "SOMETIMES"}]}]})", "unknown value"},
        {R"({"format": "rasm-scene", "version": 1, "entities": [{"tracks": [{"layer": 4}]}]})", "out of range"},
        {R"({"format": "rasm-scene", "version": 1, "entities": [{"tracks": [{"weight": -1}]}]})", "below 0"},
        {R"({"format": "rasm-scene", "version": 1, "entities": [{"layers": [{"weight": 2}]}]})", "outside 0 to 1"},
        {R"({"format": "rasm-scene", "version": 1, "entities": [{"layers": [{}, {}, {}, {}, {}]}]})", "more than"},
        {R"({"format": "rasm-scene", "version": 1, "entities": [{"morphWeights": 1}]})", "morphWeights"},
        {R"({"format": "rasm-scene", "version": 1, "meshes": [{"path": "a.glb"}], "entities": [{"mesh": 0, "parent": 0, "parentNodeIndex": 1}]})", "entities[0].parent"},
        {R"({"format": "rasm-scene", "version": 1, "meshes": [{"path": "a.glb"}], "entities": [{"mesh": 0, "parent": 1, "parentNodeIndex": 1}]})", "entities[0].parent"},
        {R"({"format": "rasm-scene", "version": 1, "meshes": [{"path": "a.glb"}], "entities": [{"mesh": 0}, {"parent": 0}]})", "parentNodeIndex"},
        {R"({"format": "rasm-scene", "version": 1, "entities": [{}, {"parent": 0, "parentNodeIndex": 1}]})", "entities[1].parent"},
        {R"({"format": "rasm-scene", "version": 1, "meshes": [{"path": "a.glb"}], "entities": [{"mesh": 0}, {"mesh": 0, "parent": 0, "parentNodeIndex": 1}, {"parent": 1, "parentNodeIndex": 2}]})", "entities[2].parent"},
        {R"({"format": "rasm-scene", "version": 1, "materials": [{"type": "TERRAIN"}]})", "materials[0].type: unknown value"},
        {R"({"format": "rasm-scene", "version": 1, "materials": [{"textures": {"albedo": {"texture": 0}}}]})", "materials[0].albedo.texture: 0 is out of range"},
        {R"({"format": "rasm-scene", "version": 1, "materials": [{"textures": {"normal": {"texCoord": 3}}}]})", "texCoord"},
        {R"({"format": "rasm-scene", "version": 1, "textures": [{"path": "a.png", "format": "BC7"}]})", "textures[0].format: unknown value"},
        {R"({"format": "rasm-scene", "version": 1, "cameras": [{"exposure": 0}]})", "cameras[0].exposure"},
        {R"({"format": "rasm-scene", "version": 1, "cameras": [{"bloomStrength": 2}]})", "bloomStrength"},
        {R"({"format": "rasm-scene", "version": 1, "cameras": [{"ambientOcclusion": {"radius": 0}}]})", "cameras[0].ambientOcclusion.radius"},
        {R"({"format": "rasm-scene", "version": 1, "cameras": [{"ambientOcclusion": {"strength": 1.5}}]})", "cameras[0].ambientOcclusion.strength"},
        {R"({"format": "rasm-scene", "version": 1, "cameras": [{"environmentShadows": {"distance": 0}}]})", "cameras[0].environmentShadows.distance"},
        {R"({"format": "rasm-scene", "version": 1, "cameras": [{"environmentShadows": {"strength": -0.5}}]})", "cameras[0].environmentShadows.strength"},
        {R"({"format": "rasm-scene", "version": 1, "cameras": [{"autoExposure": {"minimum": 0}}]})", "cameras[0].autoExposure.minimum"},
        {R"({"format": "rasm-scene", "version": 1, "cameras": [{"autoExposure": {"minimum": 2, "maximum": 1}}]})", "cameras[0].autoExposure.maximum"},
        {R"({"format": "rasm-scene", "version": 1, "cameras": [{"autoExposure": {"darkenSeconds": -1}}]})", "cameras[0].autoExposure.darkenSeconds"},
        {R"({"format": "rasm-scene", "version": 1, "cameras": [{"projection": {"type": "FISHEYE"}}]})", "cameras[0].projection.type"},
        {R"({"format": "rasm-scene", "version": 1, "cameras": [{"grid": {"subdivisions": -2}}]})", "cameras[0].grid.subdivisions"},
        {R"({"format": "rasm-scene", "version": 1, "cameras": [{"clipPlanes": [{"normal": [0, 0, 0]}]}]})", "cameras[0].clipPlanes.normal"},
        {R"({"format": "rasm-scene", "version": 1, "cameras": [{"clipPlanes": [{}, {}, {}, {}, {}, {}, {}, {}, {}]}]})", "cameras[0].clipPlanes"},
        {R"({"format": "rasm-scene", "version": 1, "cameras": [{"sectionFill": {"hatchColor": [0, 0, 0, 2]}}]})", "cameras[0].sectionFill.hatchColor"},
        {R"({"format": "rasm-scene", "version": 1, "cameras": [{"sectionFill": {"hatchSpacing": -1}}]})", "cameras[0].sectionFill.hatchSpacing"},
        {R"({"format": "rasm-scene", "version": 1, "cameras": [{"sectionFill": {"hatchWidth": 2000000}}]})", "cameras[0].sectionFill.hatchWidth"},
        {R"({"format": "rasm-scene", "version": 1, "lights": [{"type": "AREA"}]})", "lights[0].type"},
        {R"({"format": "rasm-scene", "version": 1, "environment": {"intensity": -1}})", "environment.intensity"},
        {R"({"format": "rasm-scene", "version": 1, "environment": {"path": "a.hdr", "atmosphere": {}}})", "environment.atmosphere"},
        {R"({"format": "rasm-scene", "version": 1, "environment": {"atmosphere": {"haze": "much"}}})", "environment.atmosphere.haze"},
        {R"({"format": "rasm-scene", "version": 1, "environment": {"atmosphere": {"haze": -1}}})", "environment.atmosphere.haze"},
        {R"({"format": "rasm-scene", "version": 1, "environment": {"atmosphere": {"sunDirection": [0, 0, 0]}}})", "environment.atmosphere.sunDirection"},
        {R"({"format": "rasm-scene", "version": 1, "environment": {"atmosphere": {"groundColor": [0.3, 2, 0.3]}}})", "environment.atmosphere.groundColor"},
        {R"({"format": "rasm-scene", "version": 1, "environment": {"path": "../sky.hdr"}})", "environment.path"},
        {R"({"format": "rasm-scene", "version": 1, "fog": {"visibility": 0}})", "fog.visibility"},
        {R"({"format": "rasm-scene", "version": 1, "fog": {"skyAmount": 2}})", "fog.skyAmount"},
    };
    for (const Case &item : cases)
    {
        std::string error;
        INFO(item.text);
        CHECK_FALSE(parses(item.text, error));
        INFO(error);
        CHECK(!error.empty());
        CHECK(error.find(item.error) != std::string::npos);
    }
}

TEST_CASE("scene file: too many items are refused before they are read")
{
    std::string text = R"({"format": "rasm-scene", "version": 1, "cameras": [)";
    for (uint32_t i = 0; i <= MAX_CAMERAS_PER_SCENE; ++i)
        text += i == 0 ? "{}" : ", {}";
    text += "]}";
    std::string error;
    CHECK_FALSE(parses(text, error));
    CHECK(error.find("more than") != std::string::npos);
}

TEST_CASE("scene file: deep nesting and mutated files never crash the parser")
{
    std::string error;
    const std::string deep = std::string(100000, '[') + std::string(100000, ']');
    CHECK_FALSE(parses(deep, error));

    const std::string valid = writeText(makeScene());
    std::mt19937 random(1234); // NOLINT(bugprone-random-generator-seed): the same mutations on every run
    const char tokens[] = "{}[],:\"0123456789.-+eE \\nultrafse";
    uint32_t parsed = 0;
    for (uint32_t i = 0; i < 3000; ++i)
    {
        std::string text = valid;
        const uint32_t edits = 1 + random() % 4;
        for (uint32_t edit = 0; edit < edits && !text.empty(); ++edit)
        {
            const size_t at = random() % text.size();
            switch (random() % 4)
            {
            case 0:
                text[at] = tokens[random() % (sizeof(tokens) - 1)];
                break;
            case 1:
                text.erase(at, 1 + random() % 16);
                break;
            case 2:
                text.insert(at, 1, tokens[random() % (sizeof(tokens) - 1)]);
                break;
            default:
                text.resize(at);
                break;
            }
        }
        SceneFileData data;
        if (parseSceneFile(text, data, error))
        {
            ++parsed;
            std::string again;
            CHECK(writeSceneFile(data, again, error));
        }
        else
            CHECK(!error.empty());
    }
    MESSAGE(parsed << " of 3000 mutated files still parsed");
}

TEST_CASE("scene file: paths are relative, inside the root and use '/'")
{
    std::string normalized;
    std::string error;
    CHECK(checkScenePath("models/a.glb", normalized, error));
    CHECK(normalized == "models/a.glb");
    CHECK(checkScenePath("models\\sub\\..\\a.glb", normalized, error));
    CHECK(normalized == "models/a.glb");
    CHECK(checkScenePath("./a/./b.png", normalized, error));
    CHECK(normalized == "a/b.png");
    CHECK_FALSE(checkScenePath("a/../../b.png", normalized, error));
    CHECK_FALSE(checkScenePath("/a.png", normalized, error));
    CHECK_FALSE(checkScenePath("\\\\server\\share\\a.png", normalized, error));
    CHECK_FALSE(checkScenePath("a/..", normalized, error));
    CHECK_FALSE(checkScenePath("C:/a.png", normalized, error));
    CHECK_FALSE(checkScenePath("c:a.png", normalized, error));
}

TEST_CASE("saveMeshFile writes a .rmesh that reads back to the same geometry")
{
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    const uint32_t cells = 40;
    for (uint32_t y = 0; y <= cells; ++y)
    {
        for (uint32_t x = 0; x <= cells; ++x)
        {
            Vertex vertex = {};
            vertex.pos = glm::vec3(static_cast<float>(x), std::sin(static_cast<float>(x + y) * 0.3f), static_cast<float>(y));
            vertex.normal = glm::vec3(0.0f, 1.0f, 0.0f);
            vertices.push_back(vertex);
        }
    }
    for (uint32_t y = 0; y < cells; ++y)
    {
        for (uint32_t x = 0; x < cells; ++x)
        {
            const uint32_t corner = y * (cells + 1) + x;
            indices.insert(indices.end(), {corner, corner + cells + 1, corner + 1, corner + 1, corner + cells + 1, corner + cells + 2});
        }
    }
    const MeshBuild build = buildMesh(vertices, indices);
    REQUIRE(build.isValid());
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "rasm_scene_file_test.rmesh";
    REQUIRE(saveMeshFile(path.string(), build));

    CookedModel model;
    std::ifstream file(path, std::ios::binary);
    model.bytes.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    file.close();
    std::filesystem::remove(path);
    GLTFRaw raw;
    std::string error;
    REQUIRE_MESSAGE(readCookedMesh(model, raw, error), error);
    REQUIRE(raw.subGltfRaws.size() == 1);
    const ObjRaw &read = raw.subGltfRaws[0].objRaw;
    CHECK(raw.subGltfRaws[0].materialIndex == -1);
    CHECK(model.materials.empty());
    CHECK(read.vertices.size() == build.data->raw.vertices.size());
    CHECK(read.indices == build.data->raw.indices);
    CHECK(read.lods.size() == build.data->raw.lods.size());
    CHECK(read.meshlets.size() == build.data->raw.meshlets.size());
    CHECK(std::memcmp(read.vertices.data(), build.data->raw.vertices.data(), read.vertices.size() * sizeof(Vertex)) == 0);

    MeshBuild empty;
    CHECK_FALSE(saveMeshFile(path.string(), empty));
}

TEST_CASE("scene file: decals round-trip by their desc, their textures by index, and an entity's receivesDecals")
{
    SceneFileData data = makeScene();
    SceneFileDecal decal;
    decal.desc.position = glm::dvec3(6378137.25, 1.0 / 3.0, -2.0);
    decal.desc.rotation = glm::quat(0.5f, 0.5f, -0.5f, 0.5f);
    decal.desc.halfExtents = glm::vec3(0.25f, 2.0f, 1.0f / 3.0f);
    decal.desc.tint = glm::vec4(1.0f, 0.5f, 0.25f, 0.75f);
    decal.desc.opacity = 0.5f;
    decal.desc.normalStrength = 2.0f;
    decal.desc.ormStrength = 0.25f;
    decal.desc.angleFadeStart = 0.5f;
    decal.desc.angleFadeEnd = 1.0f;
    decal.desc.fadeStart = 10.0f;
    decal.desc.fadeEnd = 20.0f;
    decal.desc.priority = -7;
    decal.albedo = 1;
    decal.orm = 0;
    data.decals.push_back(decal);
    data.decals.push_back(SceneFileDecal{});
    data.entities[0].receivesDecals = DecalReceive::OFF;

    const std::string text = writeText(data);
    SceneFileData parsed;
    std::string error;
    REQUIRE_MESSAGE(parseSceneFile(text, parsed, error), error);
    CHECK(writeText(parsed) == text);
    REQUIRE(parsed.decals.size() == 2);
    const SceneFileDecal &read = parsed.decals[0];
    CHECK(bitsOf(read.desc.position.y) == bitsOf(1.0 / 3.0));
    CHECK(read.desc.rotation.x == 0.5f);
    CHECK(read.desc.rotation.y == -0.5f);
    CHECK(bitsOf(read.desc.halfExtents.z) == bitsOf(1.0f / 3.0f));
    CHECK(read.desc.tint.w == 0.75f);
    CHECK(read.desc.opacity == 0.5f);
    CHECK(read.desc.normalStrength == 2.0f);
    CHECK(read.desc.ormStrength == 0.25f);
    CHECK(read.desc.angleFadeEnd == 1.0f);
    CHECK(read.desc.fadeEnd == 20.0f);
    CHECK(read.desc.priority == -7);
    CHECK(read.albedo == 1);
    CHECK(read.normal == -1);
    CHECK(read.orm == 0);
    CHECK(parsed.decals[1].desc.priority == 0);
    CHECK(parsed.entities[0].receivesDecals == DecalReceive::OFF);
    CHECK(parsed.entities[1].receivesDecals == DecalReceive::AUTO);

    // A scene without decals has no key, so its file stays as it was.
    CHECK(writeText(makeScene()).find("decals") == std::string::npos);
    // A texture the file does not have, or a priority that is not a whole number, is refused.
    CHECK_FALSE(parses(R"({"format": "rasm-scene", "version": 1, "decals": [{"albedo": 0}]})", error));
    CHECK(error.find("decals[0].albedo") != std::string::npos);
    CHECK_FALSE(parses(R"({"format": "rasm-scene", "version": 1, "decals": [{"priority": 1.5}]})", error));
    CHECK_FALSE(parses(R"({"format": "rasm-scene", "version": 1, "entities": [{"receivesDecals": "MAYBE"}]})", error));
}
