#include "scan.h"
#include "scanView.h"

#include "rasm/rasm.h"

#include "exampleArgs.h"

#include "glm/glm.hpp"
#include "glm/gtc/quaternion.hpp"
#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <utility>

// The RASM viewer (apps/viewer/README.md): open a LAS or LAZ file by dropping it on the window, or by naming it on the
// command line, and look around in it.
//   rasm_viewer [file]     the file first, then the run flags of the examples (examples/exampleArgs.h). With --wait-for-loads the frames
//                          are counted from the moment the scan's first view is complete. A headless run fails when the
//                          file could not be opened
//   --heights              color by height, also a file with colors

namespace
{
    constexpr uint32_t WIDTH = 1280;
    constexpr uint32_t HEIGHT = 800;
    constexpr float FIELD_OF_VIEW = 50.0f;
    // The scan's nodes in GPU memory: about 20 million points. The point pool is a quarter larger, for the ones the GPU
    // still reads after they were dropped.
    constexpr uint64_t MEMORY_BUDGET = 256ull << 20;
    constexpr uint32_t POINT_UNIT = 8;

    struct Viewer
    {
        rasm::Engine &engine;
        rasm::SceneHandle scene;
        rasm::CameraHandle camera;
        rasm::MaterialHandle material;
        std::unique_ptr<viewer::ScanView> view;
        std::string error;
        bool byHeight = false;
    };
}

namespace
{
    // Looks at the whole scan from the south, 35 degrees above the horizon.
    void showAll(const Viewer &viewer)
    {
        const viewer::Scan &scan = viewer.view->getScan();
        // Seen from there a scan is wider than high: the sphere around it may pass the window's top and bottom.
        const double distance = 0.75 * scan.viewRadius / std::sin(glm::radians(0.5 * FIELD_OF_VIEW));
        const glm::dvec3 direction = std::cos(glm::radians(35.0)) * scan.north - std::sin(glm::radians(35.0)) * scan.up;
        viewer.engine.setCameraTransform(viewer.camera, {scan.viewCenter - distance * direction, glm::quatLookAt(glm::vec3(direction), glm::vec3(scan.up)), glm::vec3(1.0f)});
        viewer.engine.setCameraController(viewer.camera, {.type = rasm::CameraController::Type::TRACK_BALL,
                                                          .trackBall = {.radius = static_cast<float>(distance), .center = scan.viewCenter, .orbitSensitivity = 1.0f, .up = glm::vec3(scan.up)}});
        viewer.engine.resetCameraHistory(viewer.camera);
    }

    void applyColors(const Viewer &viewer)
    {
        rasm::Material material = viewer.engine.getMaterial(viewer.material);
        material.points.colorMode = viewer.byHeight ? rasm::PointColorMode::SCALAR : rasm::PointColorMode::COLOR;
        material.points.range = viewer.view->getScan().heights;
        viewer.engine.updateMaterial(viewer.material, material);
    }

    void showScan(Viewer &viewer, std::unique_ptr<viewer::Scan> scan, bool byHeight)
    {
        // The old scan's memory is free before the new one asks for its own.
        viewer.view.reset();
        viewer.byHeight = byHeight || !scan->hasColors;
        viewer.view = std::make_unique<viewer::ScanView>(viewer.engine, viewer.scene, viewer.material, std::move(scan), MEMORY_BUDGET);
        applyColors(viewer);
        showAll(viewer);
    }

    // A text in the middle of the window, with a bar when there is a progress, and a button when one is named: true when it
    // was clicked.
    bool drawMessage(const char *text, const char *button, const float *progress = nullptr)
    {
        ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings;
        if (button == nullptr)
            flags |= ImGuiWindowFlags_NoInputs;
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::Begin("##message", nullptr, flags);
        ImGui::PushTextWrapPos(420.0f * ImGui::GetStyle().FontScaleDpi);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        if (progress != nullptr)
            ImGui::ProgressBar(*progress, ImVec2(420.0f * ImGui::GetStyle().FontScaleDpi, 0.0f));
        const bool clicked = button != nullptr && ImGui::Button(button);
        ImGui::End();
        return clicked;
    }

    void drawScanPanel(Viewer &viewer)
    {
        const viewer::Scan &scan = viewer.view->getScan();
        const float scale = ImGui::GetStyle().FontScaleDpi;
        ImGui::SetNextWindowPos(ImVec2(12.0f * scale, 12.0f * scale), ImGuiCond_FirstUseEver);
        ImGui::Begin("Scan", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
        ImGui::PushTextWrapPos(300.0f * scale);
        ImGui::TextUnformatted(scan.name.c_str());
        ImGui::TextDisabled("%s", scan.format.c_str());
        ImGui::Text("%.2f million points", static_cast<double>(scan.pointCount) / 1e6);
        ImGui::Text("%.1f x %.1f x %.1f", scan.size.x, scan.size.y, scan.size.z);
        ImGui::TextUnformatted(scan.coordinateSystem.empty() ? "No coordinate system found" : scan.coordinateSystem.c_str());
        if (viewer.view->getFailedNodes() > 0)
            ImGui::Text("This file is damaged: %u of its parts could not be read.", viewer.view->getFailedNodes());
        ImGui::PopTextWrapPos();
        ImGui::Separator();
        if (scan.hasColors)
        {
            int mode = viewer.byHeight ? 1 : 0;
            ImGui::RadioButton("Its colors", &mode, 0);
            ImGui::SameLine();
            ImGui::RadioButton("Height", &mode, 1);
            if ((mode == 1) != viewer.byHeight)
            {
                viewer.byHeight = mode == 1;
                applyColors(viewer);
            }
        }
        if (ImGui::Button("Show all"))
            showAll(viewer);
        ImGui::End();
    }

    void drawUi(Viewer &viewer, viewer::ScanReader &reader)
    {
        if (viewer.view)
            drawScanPanel(viewer);
        if (!reader.getPath().empty() && reader.getState().sorting)
        {
            const float progress = reader.getState().progress;
            if (drawMessage("Sorting this scan. It is done once: the next time the scan opens at once.", "Cancel", &progress))
                reader.cancel();
        }
        else if (!reader.getPath().empty())
            drawMessage("Opening the scan...", nullptr);
        else if (!viewer.error.empty() && drawMessage(viewer.error.c_str(), "OK"))
            viewer.error.clear();
        else if (viewer.error.empty() && !viewer.view)
            drawMessage("Drop a LAS or LAZ file here.", nullptr);
    }
}

int main(int argc, char **argv)
{
    ExampleArgs args = parseExampleArgs(argc, argv);
    const std::string file = argc > 1 && std::strncmp(argv[1], "--", 2) != 0 ? argv[1] : "";
    bool byHeight = false;
    for (int i = 1; i < argc; ++i)
        byHeight = byHeight || std::strcmp(argv[i], "--heights") == 0;

    rasm::EngineConfig config = {.appName = "RASM Viewer",
                                 .windowWidth = WIDTH,
                                 .windowHeight = HEIGHT,
#if !defined(NDEBUG)
                                 .enableValidation = true,
#endif
                                 .shaderDir = RASM_EXAMPLE_SHADER_DIR,
                                 .ui = true};
    config.geometryPoolPoints = static_cast<uint32_t>((MEMORY_BUDGET + MEMORY_BUDGET / 4) / POINT_UNIT);
    // A script's run checks the frame, in every build.
    config.enableValidation = config.enableValidation || args.headless;
    applyExampleArgs(args, config);
    rasm::Engine engine(config);
    if (!engine.running())
        return 1;

    Viewer viewer = {.engine = engine, .scene = engine.createScene(), .material = engine.createMaterial(rasm::MaterialType::POINTS)};
    rasm::Material material = engine.getMaterial(viewer.material);
    // Three points where one would do: a surface seen from above keeps no gaps (29_point_streaming's --density).
    material.points = {.size = 2.0f, .colormap = engine.createColormap(rasm::ColormapPreset::TURBO), .density = 3.0f, .sizeMode = rasm::PointSizeMode::ADAPTIVE, .maxSize = 32.0f};
    engine.updateMaterial(viewer.material, material);
    viewer.camera = engine.createCamera({.type = rasm::CameraProjection::Type::PERSPECTIVE,
                                         .perspective{.fovY = FIELD_OF_VIEW, .aspect = static_cast<float>(WIDTH) / static_cast<float>(HEIGHT), .nearZ = 0.1f}},
                                        {});
    engine.addCameraToScene(viewer.scene, viewer.camera);
    const rasm::View view = {.scene = viewer.scene, .camera = viewer.camera, .antiAliasing = rasm::AntiAliasing::TAA};

    bool failed = false;
    {
        viewer::ScanReader reader(engine);
        if (!file.empty())
            reader.open(file);
        engine.setUiCallback([&viewer, &reader]()
                             { drawUi(viewer, reader); });
        bool waiting = args.waitForLoads && !file.empty();
        while (waiting ? engine.running() : exampleRunning(engine, args))
        {
            engine.pollEvents();
            uint32_t eventCount = 0;
            const rasm::InputEvent *events = engine.getInputEvents(eventCount);
            for (uint32_t i = 0; i < eventCount; ++i)
            {
                if (events[i].type == rasm::InputEventType::FILE_DROP)
                    reader.open(events[i].path);
            }
            std::unique_ptr<viewer::Scan> scan;
            if (reader.update(scan, viewer.error))
            {
                failed = scan == nullptr;
                if (scan)
                    showScan(viewer, std::move(scan), byHeight);
                else
                    std::fprintf(stderr, "error: %s\n", viewer.error.c_str());
            }
            if (viewer.view)
                viewer.view->update(view, engine.getDeltaTime());
            waiting = waiting && !failed && !(viewer.view && viewer.view->isComplete());
            engine.render(&view, 1);
        }
        engine.setUiCallback({});
    }
    viewer.view.reset();
    return failed && args.headless ? 1 : exampleExit(args);
}
