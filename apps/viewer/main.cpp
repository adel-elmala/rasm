#include "mapView.h"
#include "scan.h"
#include "scanReader.h"
#include "scanView.h"
#include "web/page.h"

#include "rasm/rasm.h"

#include "exampleArgs.h"

#include "glm/glm.hpp"
#include "glm/gtc/quaternion.hpp"
#include "imgui.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <utility>

// The RASM viewer (apps/viewer/README.md): open a LAS or LAZ file by dropping it on the window, or by naming it on the
// command line, and look around in it. A COPC file also opens from a web address.
//   rasm_viewer [file]     the file, or the web address of a COPC file, first, then the run flags of the examples (examples/exampleArgs.h). With --wait-for-loads the frames
//                          are counted from the moment the scan's first view is complete. A headless run fails when the
//                          file could not be opened
//   --heights              color by height, also a file with colors
//   --map <address>        the map's service: https://.../{z}/{x}/{y}.png. A headless run has no map without it
//   --terrain <address>    the service of the ground's heights under the map, as Terrarium images. A headless run's map is
//                          flat without it

namespace
{
    constexpr uint32_t WIDTH = 1280;
    constexpr uint32_t HEIGHT = 800;
    constexpr float FIELD_OF_VIEW = 50.0f;
    // The scan's nodes in GPU memory: about 20 million points. The point pool is a quarter larger, for the ones the GPU
    // still reads after they were dropped. A device with smaller buffers gets a smaller pool, and holds fewer nodes.
    constexpr uint64_t MEMORY_BUDGET = 256ull << 20;
    constexpr uint64_t POINT_UNIT = 8;
    // A run without a window ends when the scan's server is away for this long.
    constexpr double SERVER_SECONDS = 30.0;
    // A zone that is only passed on the way to another asks the map's server for nothing.
    constexpr std::chrono::milliseconds ZONE_CHOICE(700);

    // A service that comes with the viewer.
    struct KnownService
    {
        const char *name;
        const char *address;
        const char *credit;
        const char *creditPage;
    };

    constexpr KnownService OPEN_STREET_MAP = {"OpenStreetMap", "https://tile.openstreetmap.org/{z}/{x}/{y}.png", "\u00A9 OpenStreetMap contributors", "https://www.openstreetmap.org/copyright"};
    constexpr KnownService TERRAIN_TILES = {"Terrain Tiles on AWS", "https://s3.amazonaws.com/elevation-tiles-prod/terrarium/{z}/{x}/{y}.png", "Ground: Terrain Tiles, its sources",
                                            "https://github.com/tilezen/joerd/blob/master/docs/attribution.md"};

    // The service of the map or of the ground's heights: the known one, or the user's.
    struct Service
    {
        const KnownService &known;
        bool shown = true;
        std::string address = known.address;
        viewer::ServicePause pause = {}; // of this address
        char other[2048] = {};           // the text fields'
        char otherCredit[256] = {};      // what the other service wants to be named
        bool otherWrong = false;
    };

    struct Viewer
    {
        rasm::Engine &engine;
        rasm::SceneHandle scene;
        rasm::CameraHandle camera;
        rasm::MaterialHandle material;
        std::unique_ptr<viewer::ScanView> view;
        std::unique_ptr<viewer::MapView> map;               // while it is shown
        std::chrono::steady_clock::time_point mapFrom = {}; // no map before: the user may still be choosing a zone
        Service mapService = {.known = OPEN_STREET_MAP};
        Service terrainService = {.known = TERRAIN_TILES};
        std::string error;
        viewer::CoordinateSystem system; // the scan's own, or the UTM zone the user chose
        int utmZone = 0;                 // 0 for none
        bool utmSouth = false;
        char address[2048] = {}; // the text field's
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
        viewer.map.reset();
        viewer.view.reset();
        viewer.byHeight = byHeight || !scan->hasColors;
        viewer.system = scan->system;
        viewer.utmZone = 0;
        const uint64_t poolBytes = viewer.engine.getConfig().geometryPoolPoints * POINT_UNIT;
        viewer.view = std::make_unique<viewer::ScanView>(viewer.engine, viewer.scene, viewer.material, std::move(scan), std::min(MEMORY_BUDGET, poolBytes / 5 * 4));
        applyColors(viewer);
        showAll(viewer);
    }

    bool isPlaced(const Viewer &viewer)
    {
        return viewer.view && viewer::isOnEarth(viewer.system, viewer.view->getScan().viewCenter);
    }

    // Once a frame: the map comes and goes with the scan's place and the user's choice.
    void updateMap(Viewer &viewer, const rasm::View &view)
    {
        if (!viewer.mapService.shown || !isPlaced(viewer))
            viewer.map.reset();
        else if (!viewer.map && std::chrono::steady_clock::now() >= viewer.mapFrom)
            viewer.map = std::make_unique<viewer::MapView>(viewer.engine, viewer.scene, viewer.view->getScan(), viewer.system, viewer.mapService.address, viewer.mapService.pause,
                                                           viewer.terrainService.shown ? viewer.terrainService.address : "", viewer.terrainService.pause);
        if (viewer.map)
            viewer.map->update(view);
    }

    std::string trimSpaces(const char *text)
    {
        std::string trimmed = text;
        trimmed.erase(0, trimmed.find_first_not_of(" \t\r\n"));
        trimmed.erase(trimmed.find_last_not_of(" \t\r\n") + 1);
        return trimmed;
    }

    // The field for a web address and its button.
    void drawAddress(Viewer &viewer, viewer::ScanReader &reader)
    {
        ImGui::SetNextItemWidth(300.0f * ImGui::GetStyle().FontScaleDpi);
        bool open = ImGui::InputTextWithHint("##address", "https://... of a COPC file", viewer.address, sizeof(viewer.address), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        open = ImGui::Button("Open") || open;
        const std::string address = trimSpaces(viewer.address);
        if (!open || address.empty())
            return;
        viewer.error.clear();
        if (viewer::isWebAddress(address))
            reader.open(address);
        else
            viewer.error = "A web address starts with https:// or http://.";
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

    void drawStart(Viewer &viewer, viewer::ScanReader &reader)
    {
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::Begin("##start", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
        ImGui::TextUnformatted("Drop a LAS or LAZ file here, or open a COPC file from the web:");
        drawAddress(viewer, reader);
        if (viewer::IN_PAGE && ImGui::Button("Choose a file..."))
            viewer::chooseFile();
        ImGui::End();
    }

    // Where the scan is on Earth. Without a system the viewer knows, the user can say which UTM zone it is in.
    void drawPlace(Viewer &viewer)
    {
        const viewer::Scan &scan = viewer.view->getScan();
        ImGui::TextUnformatted(scan.coordinateSystem.empty() ? "No coordinate system found" : scan.coordinateSystem.c_str());
        if (!viewer::isConverted(scan.system))
        {
            if (!scan.coordinateSystem.empty())
                ImGui::TextUnformatted("The viewer cannot place it on a map.");
            ImGui::SetNextItemWidth(90.0f * ImGui::GetStyle().FontScaleDpi);
            bool chosen = ImGui::InputInt("UTM zone", &viewer.utmZone);
            ImGui::SameLine();
            chosen = ImGui::Checkbox("South", &viewer.utmSouth) || chosen;
            if (chosen)
            {
                viewer.utmZone = std::clamp(viewer.utmZone, 0, 60);
                viewer.map.reset();
                viewer.mapFrom = std::chrono::steady_clock::now() + ZONE_CHOICE;
                viewer.system = viewer.utmZone > 0 ? viewer::makeUtmSystem(static_cast<uint32_t>(viewer.utmZone), viewer.utmSouth) : viewer::CoordinateSystem();
            }
            if (viewer.utmZone > 0 && !viewer::isOnEarth(viewer.system, scan.viewCenter))
                ImGui::TextUnformatted("Its positions are not in a UTM zone.");
        }
        if (!isPlaced(viewer))
            return;
        const glm::dvec3 earth = glm::degrees(viewer::toEarth(viewer.system, scan.viewCenter));
        ImGui::Text("%.5f %s, %.5f %s", std::abs(earth.y), earth.y < 0.0 ? "S" : "N", std::abs(earth.x), earth.x < 0.0 ? "W" : "E");
        if (viewer.system.rough)
            ImGui::TextUnformatted("An old system: this can be some hundred metres off.");
    }

    // Whose the images are. True when the user chose another service, whose address is then in chosen.
    bool drawService(Service &service, std::string &chosen)
    {
        std::string address = service.address;
        ImGui::PushID(&service);
        if (ImGui::RadioButton(service.known.name, address == service.known.address))
            address = service.known.address;
        const float width = 300.0f * ImGui::GetStyle().FontScaleDpi;
        ImGui::TextUnformatted("Another service:");
        ImGui::SetNextItemWidth(width);
        bool use = ImGui::InputTextWithHint("##address", "https://.../{z}/{x}/{y}.png", service.other, sizeof(service.other), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SetNextItemWidth(width);
        ImGui::InputTextWithHint("##credit", "The credit it asks for", service.otherCredit, sizeof(service.otherCredit));
        use = ImGui::Button("Use") || use;
        if (use)
        {
            const std::string other = trimSpaces(service.other);
            service.otherWrong = !viewer::isMapAddress(other);
            address = service.otherWrong ? address : other;
        }
        if (service.otherWrong)
            ImGui::TextWrapped("The address starts with https:// or http://, and has {z}, {x} and {y} where a tile's numbers go.");
        ImGui::PopID();
        if (address == service.address)
            return false;
        chosen = address;
        return true;
    }

    // The map goes first: its threads still use the pause.
    void changeService(Viewer &viewer, Service &service, const std::string &address)
    {
        viewer.map.reset();
        service.address = address;
        service.pause = {};
    }

    // Whether there is a map, with hills or flat, and whose. The servers learn which part of the Earth is looked at, so the
    // user can turn each off.
    void drawMapChoice(Viewer &viewer)
    {
        ImGui::Checkbox("Map", &viewer.mapService.shown);
        ImGui::SameLine();
        ImGui::BeginDisabled(!viewer.mapService.shown);
        if (ImGui::Checkbox("Terrain", &viewer.terrainService.shown))
            viewer.map.reset();
        ImGui::EndDisabled();
        if (viewer.map && !viewer.map->getProblem().empty())
            ImGui::TextWrapped("The map could not be loaded: %s.", viewer.map->getProblem().c_str());
        if (viewer.map && !viewer.map->getGroundProblem().empty())
            ImGui::TextWrapped("The ground's heights could not be loaded: %s.", viewer.map->getGroundProblem().c_str());
        std::string address;
        if (ImGui::CollapsingHeader("Map service") && drawService(viewer.mapService, address))
            changeService(viewer, viewer.mapService, address);
        if (ImGui::CollapsingHeader("Terrain service"))
        {
            ImGui::TextWrapped("Its images hold the ground's heights in the Terrarium format.");
            if (drawService(viewer.terrainService, address))
                changeService(viewer, viewer.terrainService, address);
        }
    }

    void drawCreditLine(const Service &service, const char *kind)
    {
        if (service.address != service.known.address)
            ImGui::TextUnformatted(service.otherCredit[0] != '\0' ? service.otherCredit : (kind + viewer::getServerName(service.address)).c_str());
        else if (ImGui::TextLink(service.known.credit))
            viewer::openLink(service.known.creditPage);
    }

    // Whose map it is, in the window's corner for as long as it is shown.
    void drawCredit(const Viewer &viewer)
    {
        const ImGuiViewport *window = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(ImVec2(window->Pos.x + window->Size.x, window->Pos.y + window->Size.y), ImGuiCond_Always, ImVec2(1.0f, 1.0f));
        ImGui::SetNextWindowBgAlpha(0.6f);
        ImGui::Begin("##credit", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
        drawCreditLine(viewer.mapService, "Map: ");
        if (viewer.terrainService.shown)
            drawCreditLine(viewer.terrainService, "Ground: ");
        ImGui::End();
    }

    void drawScanPanel(Viewer &viewer, viewer::ScanReader &reader)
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
        drawPlace(viewer);
        if (isPlaced(viewer))
            drawMapChoice(viewer);
        if (viewer.view->getFailedNodes() > 0)
            ImGui::Text("%u parts of this file could not be read.", viewer.view->getFailedNodes());
        if (viewer.view->isWaiting())
            ImGui::TextUnformatted("The connection was lost. Trying again...");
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
        if (viewer::IN_PAGE && ImGui::Button("Choose a file..."))
            viewer::chooseFile();
        if (ImGui::CollapsingHeader("Open from the web"))
            drawAddress(viewer, reader);
        ImGui::End();
    }

    void drawUi(Viewer &viewer, viewer::ScanReader &reader)
    {
        if (viewer.map)
            drawCredit(viewer);
        if (viewer.view)
            drawScanPanel(viewer, reader);
        float progress = 0.0f;
        if (!reader.getPath().empty() && reader.isSorting(progress))
        {
            const char *text = viewer::IN_PAGE ? "Sorting this scan. The desktop viewer keeps the result, a web page sorts it each time."
                                               : "Sorting this scan. It is done once: the next time the scan opens at once.";
            if (drawMessage(text, "Cancel", &progress))
                reader.cancel();
        }
        else if (!reader.getPath().empty())
        {
            if (drawMessage("Opening the scan...", reader.isCancellable() ? "Cancel" : nullptr))
                reader.cancel();
        }
        else if (!viewer.error.empty() && drawMessage(viewer.error.c_str(), "OK"))
            viewer.error.clear();
        else if (viewer.error.empty() && !viewer.view)
            drawStart(viewer, reader);
    }
}

int main(int argc, char **argv)
{
    ExampleArgs args = parseExampleArgs(argc, argv);
    const std::string address = viewer::startPage();
    const std::string file = argc > 1 && std::strncmp(argv[1], "--", 2) != 0 ? argv[1] : address;
    args.pageHint = "Drag to turn, drag with the right button to move, and turn the wheel to zoom.";
    bool byHeight = false;
    std::string map = args.headless ? "" : OPEN_STREET_MAP.address;
    std::string terrain = args.headless ? "" : TERRAIN_TILES.address;
    // A page draws points as triangles, WebGPU's only way. A desktop run does with --triangles, for a picture to compare.
#if defined(__EMSCRIPTEN__)
    bool triangles = true;
#else
    bool triangles = false;
#endif
    for (int i = 1; i < argc; ++i)
    {
        byHeight = byHeight || std::strcmp(argv[i], "--heights") == 0;
        triangles = triangles || std::strcmp(argv[i], "--triangles") == 0;
        if (i + 1 < argc && std::strcmp(argv[i], "--map") == 0)
            map = argv[++i];
        else if (i + 1 < argc && std::strcmp(argv[i], "--terrain") == 0)
            terrain = argv[++i];
    }
    for (const std::string &service : {map, terrain})
    {
        if (service.empty() || viewer::isMapAddress(service))
            continue;
        std::fprintf(stderr, "%s: the address needs https:// or http://, and {z}, {x} and {y} where a tile's numbers go.\n", service.c_str());
        return 1;
    }

    rasm::EngineConfig config = {.appName = "RASM Viewer",
                                 .windowWidth = WIDTH,
                                 .windowHeight = HEIGHT,
#if !defined(NDEBUG)
                                 .enableValidation = true,
#endif
                                 .shaderDir = RASM_EXAMPLE_SHADER_DIR,
                                 .ui = true};
    config.geometryPoolPoints = static_cast<uint32_t>((MEMORY_BUDGET + MEMORY_BUDGET / 4) / POINT_UNIT);
    config.computePoints = !triangles;
    // A script's run checks the frame, in every build.
    config.enableValidation = config.enableValidation || args.headless;
    applyExampleArgs(args, config);
    rasm::Engine engine(config);
    if (!engine.running())
        return 1;

    Viewer viewer = {.engine = engine, .scene = engine.createScene(), .material = engine.createMaterial(rasm::MaterialType::POINTS)};
    viewer.mapService.shown = !map.empty();
    viewer.terrainService.shown = !terrain.empty();
    if (!map.empty())
        viewer.mapService.address = map;
    if (!terrain.empty())
        viewer.terrainService.address = terrain;
    rasm::Material material = engine.getMaterial(viewer.material);
    // Three points where one would do: a surface seen from above keeps no gaps (29_point_streaming's --density). As
    // triangles that costs a browser too much, so there it is one, which grows a little more (P57).
    material.points = {.size = 2.0f, .colormap = engine.createColormap(rasm::ColormapPreset::TURBO), .density = triangles ? 1.0f : 3.0f, .sizeMode = rasm::PointSizeMode::ADAPTIVE, .maxSize = 32.0f};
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
        double awaySeconds = 0.0;
        while (waiting ? engine.running() : exampleRunning(engine, args))
        {
            viewer::addPageEvents(engine);
            engine.pollEvents();
            uint32_t eventCount = 0;
            const rasm::InputEvent *events = engine.getInputEvents(eventCount);
            for (uint32_t i = 0; i < eventCount; ++i)
            {
                if (events[i].type != rasm::InputEventType::FILE_DROP)
                    continue;
                viewer.error.clear();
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
            {
                viewer.view->update(view, engine.getDeltaTime());
                awaySeconds = viewer.view->isWaiting() ? awaySeconds + engine.getDeltaTime() : 0.0;
                if (args.headless && waiting && awaySeconds > SERVER_SECONDS)
                {
                    failed = true;
                    std::fprintf(stderr, "error: the scan's server does not answer\n");
                }
            }
            updateMap(viewer, view);
            const bool wasWaiting = waiting;
            waiting = waiting && !failed && !(viewer.view && viewer.view->isComplete() && (!viewer.map || viewer.map->isComplete()));
            // A script's picture with a part of the map missing is no picture to compare.
            if (args.headless && wasWaiting && !waiting && viewer.map && !(viewer.map->getProblem() + viewer.map->getGroundProblem()).empty())
            {
                failed = true;
                std::fprintf(stderr, "error: the map is not whole: %s%s\n", viewer.map->getProblem().c_str(), viewer.map->getGroundProblem().c_str());
            }
            engine.render(&view, 1);
        }
        engine.setUiCallback({});
    }
    viewer.map.reset();
    viewer.view.reset();
    return failed && args.headless ? 1 : exampleExit(args);
}
