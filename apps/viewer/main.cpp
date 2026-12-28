#include "cut.h"
#include "cutControls.h"
#include "httpFile.h"
#include "imageSaver.h"
#include "mapView.h"
#include "measure.h"
#include "measureControls.h"
#include "scan.h"
#include "scanColors.h"
#include "scanReader.h"
#include "scanView.h"
#include "shareLink.h"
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
#include <optional>
#include <string>
#include <utility>
#include <vector>

// The RASM viewer (apps/viewer/README.md): open a LAS or LAZ file by dropping it on the window, or by naming it on the
// command line, and look around in it. A COPC file also opens from a web address.
//   rasm_viewer [file]     the file, or the web address of a COPC file, first, then the run flags of the examples (examples/exampleArgs.h). With --wait-for-loads the frames
//                          are counted from the moment the scan's first view is complete. A headless run fails when the
//                          file could not be opened
//                          Instead of a file, a link that the viewer made opens its scan and its view
//   --link <link>          the view of a link, on the file given before
//   --print-link           prints a link to the first view, once it is complete. It waits like --wait-for-loads, as --image does
//   --image <file.png>     saves the first view as the panel's button does, once it is complete
//   --color <how>          height, intensity or class, when the scan has it: else its own colors, or its heights without
//   --cut <what>           box or plane: starts with the scan cut by it, as the panel's switch does
//   --count                counts the points that the cut keeps, by class, and prints them. It waits like --wait-for-loads,
//                          and a headless run fails when a part of the scan could not be read
//   --measure <points>     x,y,z/x,y,z in the file's coordinates measures their distance, and three or more an area. More than once for more
//   --map <address>        the map's service: https://.../{z}/{x}/{y}.png. A headless run has no map without it
//   --terrain <address>    the service of the ground's heights under the map, as Terrarium images. A headless run's map is
//                          flat without it

namespace
{
    constexpr uint32_t WIDTH = 1280;
    constexpr uint32_t HEIGHT = 800;
    constexpr float FIELD_OF_VIEW = 50.0f;
    // The scan's nodes in GPU memory: 17 million points with colors, intensities and classes, 34 million with none of them. The point pool is a quarter larger, for the ones the GPU
    // still reads after they were dropped. A device with smaller buffers gets a smaller pool, and holds fewer nodes.
    constexpr uint64_t MEMORY_BUDGET = 256ull << 20;
    constexpr uint64_t POINT_UNIT = 8;
    // A run without a window ends when the scan's server is away for this long.
    constexpr double SERVER_SECONDS = 30.0;
    // A zone that is only passed on the way to another asks the map's server for nothing.
    constexpr std::chrono::milliseconds ZONE_CHOICE(700);

    constexpr rasm::ColormapPreset HEIGHT_COLORS = rasm::ColormapPreset::TURBO;
    constexpr rasm::ColormapPreset INTENSITY_COLORS = rasm::ColormapPreset::GRAY;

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
        std::string asked;                        // the file or address that was opened last,
        std::string source;                       // and the shown scan's
        std::optional<viewer::SharedView> shared; // a link's, until its scan is there
        std::string linkNote;                     // how the last copied link went
        viewer::ImageSaver image;
        char address[viewer::MAX_LINK_LENGTH + 1] = {}; // the text field's
        viewer::Cut cut;                                // of this scan
        viewer::MeasureTool measure;
        viewer::ColorMode colorMode = viewer::ColorMode::OWN;
        rasm::TextureHandle colormaps[static_cast<uint32_t>(viewer::ColorMode::COUNT)] = {}; // by mode, none for OWN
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
        const viewer::Scan &scan = viewer.view->getScan();
        const rasm::ScalarRange ranges[] = {{}, scan.heights, scan.intensities, {.min = 0.0f, .max = 255.0f}};
        constexpr uint32_t SCALARS[] = {0, viewer::HEIGHT_SCALAR, viewer::INTENSITY_SCALAR, viewer::CLASS_SCALAR};
        const auto mode = static_cast<uint32_t>(viewer.colorMode);
        material.points.colorMode = viewer.colorMode == viewer::ColorMode::OWN ? rasm::PointColorMode::COLOR : rasm::PointColorMode::SCALAR;
        material.points.colormap = viewer.colormaps[mode];
        material.points.range = ranges[mode];
        material.points.scalar = SCALARS[mode];
        viewer.engine.updateMaterial(viewer.material, material);
    }

    void showScan(Viewer &viewer, std::unique_ptr<viewer::Scan> scan, viewer::ColorMode colorMode, const std::string &cutWith, const std::vector<viewer::Measurement> &measurements)
    {
        // The old scan's memory is free before the new one asks for its own.
        viewer.map.reset();
        viewer.view.reset();
        viewer.colorMode = viewer::hasColorMode(*scan, colorMode) ? colorMode : viewer::getFirstColorMode(*scan);
        viewer.system = scan->system;
        viewer.utmZone = 0;
        viewer.cut = viewer::makeCut(*scan);
        viewer.cut.box = cutWith == "box";
        viewer.cut.plane = cutWith == "plane";
        viewer.measure.clear();
        for (const viewer::Measurement &measurement : measurements)
            viewer.measure.add(measurement);
        viewer.linkNote.clear();
        const uint64_t poolBytes = viewer.engine.getConfig().geometryPoolPoints * POINT_UNIT;
        viewer.view = std::make_unique<viewer::ScanView>(viewer.engine, viewer.scene, viewer.material, std::move(scan), std::min(MEMORY_BUDGET, poolBytes / 5 * 4));
        applyColors(viewer);
        showAll(viewer);
    }

    bool isPlaced(const Viewer &viewer)
    {
        return viewer.view && viewer::isOnEarth(viewer.system, viewer.view->getScan().viewCenter);
    }

    // What the user sees now, for a link.
    viewer::SharedView getSharedView(const Viewer &viewer)
    {
        const viewer::Scan &scan = viewer.view->getScan();
        viewer::SharedView view;
        if (viewer::isWebAddress(viewer.source))
            view.scan = viewer.source;
        view.file = scan.name;
        const rasm::CameraController::TrackBall orbit = viewer.engine.getCameraController(viewer.camera).trackBall;
        const glm::dvec3 back = glm::dquat(viewer.engine.getCameraTransform(viewer.camera).rotation) * glm::dvec3(0.0, 0.0, 1.0);
        view.hasCamera = true;
        view.eye = orbit.center + static_cast<double>(orbit.radius) * back;
        // Not nearer than this: a link's digits would not say the direction.
        view.center = view.eye - std::max(static_cast<double>(orbit.radius), 1.0) * back;
        view.color = viewer.colorMode;
        viewer::shareCut(viewer.cut, scan, view);
        view.measurements = viewer.measure.getMeasurements();
        view.utmZone = viewer::isConverted(scan.system) ? 0 : viewer.utmZone;
        view.utmSouth = viewer.utmSouth;
        view.map = viewer.mapService.shown;
        view.terrain = viewer.terrainService.shown;
        return view;
    }

    // Shows the scan as a link says. False for a view of another scan: then nothing changes.
    bool applyView(Viewer &viewer, const viewer::SharedView &view)
    {
        const viewer::Scan &scan = viewer.view->getScan();
        if (!viewer::isViewOf(view, scan, !view.scan.empty() && view.scan == viewer.source))
            return false;
        if (view.color != viewer::ColorMode::COUNT && viewer::hasColorMode(scan, view.color))
        {
            viewer.colorMode = view.color;
            applyColors(viewer);
        }
        if (view.utmZone > 0 && !viewer::isConverted(scan.system))
        {
            // The sender's zone puts the reader's own file on Earth, and the map would tell its server where: only the
            // reader turns it on then.
            viewer.mapService.shown = viewer.mapService.shown && (!view.scan.empty() || isPlaced(viewer));
            viewer.utmZone = view.utmZone;
            viewer.utmSouth = view.utmSouth;
            viewer.system = viewer::makeUtmSystem(static_cast<uint32_t>(view.utmZone), view.utmSouth);
        }
        // Only off: a link does not ask a map's server for what the user wants to keep from it.
        viewer.mapService.shown = viewer.mapService.shown && view.map;
        viewer.terrainService.shown = viewer.terrainService.shown && view.terrain;
        viewer.map.reset();
        viewer.cut = viewer::getSharedCut(view, scan);
        viewer.measure.clear();
        for (const viewer::Measurement &measurement : view.measurements)
            viewer.measure.add(measurement);
        if (!view.hasCamera)
            return true;
        const double distance = glm::length(view.center - view.eye);
        const glm::dvec3 direction = (view.center - view.eye) / distance;
        const glm::dvec3 up = std::abs(glm::dot(direction, scan.up)) > 0.999999 ? scan.north : scan.up;
        viewer.engine.setCameraTransform(viewer.camera, {view.eye, glm::quat(glm::quatLookAt(direction, up)), glm::vec3(1.0f)});
        viewer.engine.setCameraController(viewer.camera, {.type = rasm::CameraController::Type::TRACK_BALL,
                                                          .trackBall = {.radius = static_cast<float>(distance), .center = view.center, .orbitSensitivity = 1.0f, .up = glm::vec3(scan.up)}});
        viewer.engine.resetCameraHistory(viewer.camera);
        return true;
    }

    // The link's view, once its scan is shown. False with the viewer's error for a view of another one.
    bool applyShared(Viewer &viewer)
    {
        const viewer::SharedView view = *std::exchange(viewer.shared, std::nullopt);
        if (applyView(viewer, view))
            return true;
        viewer.error = "This link shows a part of another scan" + (view.file.empty() ? "" : ", " + view.file) + ". Open that one, then the link again.";
        return false;
    }

    // A link's scan and view. One without a scan's address shows its view on the open scan, or on the next one.
    void openShared(Viewer &viewer, viewer::ScanReader &reader, const viewer::SharedView &view)
    {
        if (view.scan.empty() && view.file.empty())
            return; // the page's own address, with no view in it
        viewer.shared = view;
        // While another scan is read, the view is for that one.
        if (viewer.view && reader.getPath().empty() && (view.scan.empty() || view.scan == viewer.source))
        {
            applyShared(viewer);
            return;
        }
        if (view.scan.empty())
            return;
        viewer.asked = view.scan;
        reader.open(view.scan);
    }

    // A file, a scan's web address, or a link.
    void openSource(Viewer &viewer, viewer::ScanReader &reader, const std::string &source)
    {
        viewer.error.clear();
        if (viewer::isViewerLink(source))
        {
            const viewer::SharedView view = viewer::readLink(source);
            if (view.scan.empty() && view.file.empty())
                viewer.error = "This link names no scan.";
            openShared(viewer, reader, view);
            return;
        }
        // A link to a file waits for it. One with a scan of its own was for that scan.
        if (viewer.shared && !viewer.shared->scan.empty())
            viewer.shared.reset();
        viewer.asked = source;
        reader.open(source);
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
        bool open = ImGui::InputTextWithHint("##address", "https://... of a COPC file, or a link", viewer.address, sizeof(viewer.address), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        open = ImGui::Button("Open") || open;
        const std::string address = trimSpaces(viewer.address);
        if (!open || address.empty())
            return;
        if (viewer::isWebAddress(address))
            openSource(viewer, reader, address);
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
        if (viewer.shared && viewer.shared->scan.empty())
        {
            ImGui::PushTextWrapPos(420.0f * ImGui::GetStyle().FontScaleDpi);
            ImGui::Text("This link shows a part of %s. Open your own copy of that file to see it.", viewer.shared->file.c_str());
            ImGui::PopTextWrapPos();
        }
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

    // The ways to color the scan, when there is more than one.
    void drawColorChoice(Viewer &viewer)
    {
        const viewer::Scan &scan = viewer.view->getScan();
        std::vector<viewer::ColorMode> modes;
        for (const viewer::ColorMode mode : {viewer::ColorMode::OWN, viewer::ColorMode::HEIGHT, viewer::ColorMode::INTENSITY, viewer::ColorMode::CLASS})
        {
            if (viewer::hasColorMode(scan, mode))
                modes.push_back(mode);
        }
        for (size_t i = 0; i < modes.size() && modes.size() > 1; ++i)
        {
            if (i % 2 != 0)
                ImGui::SameLine(140.0f * ImGui::GetStyle().FontScaleDpi);
            if (!ImGui::RadioButton(viewer::getColorModeName(modes[i]), viewer.colorMode == modes[i]) || viewer.colorMode == modes[i])
                continue;
            viewer.colorMode = modes[i];
            applyColors(viewer);
        }
    }

    // A range's colors from its low end to its high end, with three of its values below.
    void drawColorBar(rasm::ColormapPreset colors, const rasm::ScalarRange &range, const char *format)
    {
        constexpr int STEPS = 64;
        constexpr float WIDTH_UNITS = 240.0f;
        const float scale = ImGui::GetStyle().FontScaleDpi;
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const ImVec2 size = ImVec2(WIDTH_UNITS * scale, 14.0f * scale);
        for (int i = 0; i < STEPS; ++i)
        {
            const float left = at.x + size.x * static_cast<float>(i) / STEPS;
            const float right = at.x + size.x * static_cast<float>(i + 1) / STEPS;
            ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(left, at.y), ImVec2(right, at.y + size.y), rasm::packVertexColor(viewer::getShownColor(rasm::getColormapColor(colors, (static_cast<float>(i) + 0.5f) / STEPS))));
        }
        ImGui::Dummy(size);
        const float start = ImGui::GetCursorPosX();
        for (int i = 0; i < 3; ++i)
        {
            char text[32];
            std::snprintf(text, sizeof(text), format, static_cast<double>(range.min + 0.5f * static_cast<float>(i) * (range.max - range.min)));
            if (i > 0)
                ImGui::SameLine();
            ImGui::SetCursorPosX(start + 0.5f * static_cast<float>(i) * (size.x - ImGui::CalcTextSize(text).x));
            ImGui::TextUnformatted(text);
        }
    }

    // A class's color and name, in a line.
    void drawClass(uint32_t pointClass)
    {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float side = ImGui::GetTextLineHeight();
        ImGui::GetWindowDrawList()->AddRectFilled(at, ImVec2(at.x + side, at.y + side), rasm::packVertexColor(viewer::getShownColor(viewer::getClassColor(pointClass))));
        ImGui::Dummy(ImVec2(side, side));
        ImGui::SameLine();
        ImGui::TextUnformatted(viewer::getClassName(pointClass).c_str());
    }

    // What the colors mean, in the window's other lower corner.
    void drawLegend(const Viewer &viewer)
    {
        const viewer::Scan &scan = viewer.view->getScan();
        const ImGuiViewport *window = ImGui::GetMainViewport();
        const float scale = ImGui::GetStyle().FontScaleDpi;
        ImGui::SetNextWindowPos(ImVec2(window->Pos.x + 12.0f * scale, window->Pos.y + window->Size.y - 12.0f * scale), ImGuiCond_Always, ImVec2(0.0f, 1.0f));
        ImGui::SetNextWindowBgAlpha(0.8f);
        ImGui::Begin("##legend", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
        const std::string unit = viewer::getHeightUnitName(scan);
        std::string title = viewer::getColorModeName(viewer.colorMode);
        if (viewer.colorMode == viewer::ColorMode::HEIGHT)
            title += (scan.earthCentered ? " over the scan's middle" : "") + (unit.empty() ? "" : " (" + unit + ")");
        ImGui::TextUnformatted(title.c_str());
        if (viewer.colorMode == viewer::ColorMode::HEIGHT)
            drawColorBar(HEIGHT_COLORS, scan.heights, "%.1f");
        else if (viewer.colorMode == viewer::ColorMode::INTENSITY)
            drawColorBar(INTENSITY_COLORS, scan.intensities, "%.0f");
        for (uint32_t c = 0; c < viewer.view->getClasses().size() && viewer.colorMode == viewer::ColorMode::CLASS; ++c)
        {
            if (viewer.view->getClasses().test(c))
                drawClass(c);
        }
        ImGui::End();
    }

    // How many points the cut keeps, by class. The count reads them all, so it waits for a click.
    void drawCount(const Viewer &viewer)
    {
        const viewer::PointCounter &counter = viewer.view->getCounter();
        if (counter.isRunning())
        {
            const auto read = static_cast<double>(counter.getReadPoints());
            const auto all = static_cast<double>(counter.getAllPoints());
            char text[64];
            std::snprintf(text, sizeof(text), "%.1f of %.1f million", read / 1e6, all / 1e6);
            ImGui::ProgressBar(static_cast<float>(read / all), ImVec2(180.0f * ImGui::GetStyle().FontScaleDpi, 0.0f), text);
            ImGui::SameLine();
            if (ImGui::Button("Stop"))
                viewer.view->stopCounting();
            return;
        }
        if (!counter.isDone())
        {
            if (ImGui::Button("Count the points"))
                viewer.view->countPoints(viewer::getClipPlanes(viewer.cut, viewer.view->getScan()));
            return;
        }
        const viewer::PointCounts &counts = counter.getCounts();
        ImGui::Text("%s points", viewer::formatNumber(static_cast<double>(counts.total), 0).c_str());
        if (counts.missingNodes > 0)
            ImGui::TextWrapped("And more: %u parts could not be read.", counts.missingNodes);
        // The scan's facts come from some of its points: the count may find a class that they missed.
        const bool classified = viewer.view->getScan().hasClasses || counts.classes[0] + counts.classes[1] < counts.total;
        for (uint32_t c = 0; c < counts.classes.size() && classified; ++c)
        {
            if (counts.classes[c] == 0)
                continue;
            drawClass(c);
            const auto count = static_cast<double>(counts.classes[c]);
            ImGui::SameLine(180.0f * ImGui::GetStyle().FontScaleDpi);
            ImGui::Text("%s (%.1f %%)", viewer::formatNumber(count, 0).c_str(), 100.0 * count / static_cast<double>(counts.total));
        }
    }

    // What the user can send to someone else.
    void drawShare(Viewer &viewer)
    {
        if (ImGui::Button("Copy a link"))
        {
            const viewer::SharedView view = getSharedView(viewer);
            const std::string link = viewer::writeLink(viewer::IN_PAGE ? viewer::getPageAddress() : viewer::VIEWER_PAGE, view);
            const bool fits = link.size() <= viewer::MAX_LINK_LENGTH;
            if (fits)
                viewer::copyText(link.c_str());
            viewer.linkNote = !fits               ? "This view has too many measurements for a link."
                              : view.scan.empty() ? "Copied. The link has the view, not the file: whoever opens it needs a copy of the file."
                                                  : "Copied. The link opens this scan as it looked just then.";
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(viewer.image.isBusy());
        if (ImGui::Button("Save an image"))
            viewer.image.save(viewer.view->getScan().name);
        ImGui::EndDisabled();
        if (!viewer.linkNote.empty())
            ImGui::TextWrapped("%s", viewer.linkNote.c_str());
        viewer.image.drawResult();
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
        drawColorChoice(viewer);
        // Open when the scan came with a count.
        ImGui::SetNextItemOpen(viewer.view->getCounter().isRunning(), ImGuiCond_Appearing);
        if (ImGui::CollapsingHeader("Cut"))
        {
            viewer::drawCutPanel(viewer.cut, scan);
            drawCount(viewer);
        }
        // Open when the scan came with measurements.
        ImGui::SetNextItemOpen(!viewer.measure.isEmpty(), ImGuiCond_Appearing);
        if (ImGui::CollapsingHeader("Measure"))
            viewer.measure.drawPanel(viewer.system);
        if (ImGui::Button("Show all"))
            showAll(viewer);
        if (viewer::IN_PAGE && ImGui::Button("Choose a file..."))
            viewer::chooseFile();
        if (ImGui::CollapsingHeader("Open from the web"))
            drawAddress(viewer, reader);
        ImGui::Separator();
        ImGui::PushTextWrapPos(300.0f * scale);
        drawShare(viewer);
        ImGui::PopTextWrapPos();
        ImGui::End();
    }

    void drawUi(Viewer &viewer, viewer::ScanReader &reader)
    {
        if (viewer.map)
            drawCredit(viewer);
        if (viewer.view)
        {
            if (!viewer.image.isDrawing())
                viewer::drawCutHandles(viewer.cut, viewer.view->getScan(), viewer.engine, viewer.camera);
            viewer.measure.drawPicture(viewer.system, viewer.engine, viewer.camera);
            // Unseen in a saved image, but there: a panel that comes back would forget which of its parts were open.
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, viewer.image.isDrawing() ? 0.0f : ImGui::GetStyle().Alpha);
            drawScanPanel(viewer, reader);
            ImGui::PopStyleVar();
        }
        if (viewer.view && viewer.colorMode != viewer::ColorMode::OWN)
            drawLegend(viewer);
        if (viewer.image.isDrawing())
            return;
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
    const std::string file = argc > 1 && std::strncmp(argv[1], "--", 2) != 0 ? argv[1] : "";
    args.pageHint = "Drag to move, drag with the right button or two fingers to turn, and turn the wheel to zoom.";
    viewer::ColorMode colorMode = viewer::ColorMode::OWN;
    std::string cutWith;
    std::vector<viewer::Measurement> measurements;
    bool count = false;
    std::string link;
    bool printLink = false;
    std::string image;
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
        count = count || std::strcmp(argv[i], "--count") == 0;
        triangles = triangles || std::strcmp(argv[i], "--triangles") == 0;
        printLink = printLink || std::strcmp(argv[i], "--print-link") == 0;
        if (i + 1 < argc && std::strcmp(argv[i], "--map") == 0)
            map = argv[++i];
        else if (i + 1 < argc && std::strcmp(argv[i], "--terrain") == 0)
            terrain = argv[++i];
        else if (i + 1 < argc && std::strcmp(argv[i], "--link") == 0)
        {
            link = argv[++i];
            const viewer::SharedView view = viewer::readLink(link);
            if (view.scan.empty() && view.file.empty())
            {
                std::fprintf(stderr, "--link: this link names no scan, or is too long.\n");
                return 1;
            }
        }
        else if (i + 1 < argc && std::strcmp(argv[i], "--image") == 0)
            image = argv[++i];
        else if (i + 1 < argc && std::strcmp(argv[i], "--measure") == 0)
        {
            measurements.emplace_back();
            if (!viewer::parseMeasurement(argv[++i], measurements.back()))
            {
                std::fprintf(stderr, "--measure %s: two points or more, as x,y,z/x,y,z.\n", argv[i]);
                return 1;
            }
        }
        else if (i + 1 < argc && std::strcmp(argv[i], "--cut") == 0)
        {
            cutWith = argv[++i];
            if (cutWith != "box" && cutWith != "plane")
            {
                std::fprintf(stderr, "--cut %s: box or plane.\n", cutWith.c_str());
                return 1;
            }
        }
        else if (i + 1 < argc && std::strcmp(argv[i], "--color") == 0)
        {
            const std::string how = argv[++i];
            colorMode = how == "height" ? viewer::ColorMode::HEIGHT : how == "intensity" ? viewer::ColorMode::INTENSITY
                                                                  : how == "class"       ? viewer::ColorMode::CLASS
                                                                                         : viewer::ColorMode::COUNT;
            if (colorMode == viewer::ColorMode::COUNT)
            {
                std::fprintf(stderr, "--color %s: height, intensity or class.\n", how.c_str());
                return 1;
            }
        }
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
    material.points = {.size = 2.0f, .density = triangles ? 1.0f : 3.0f, .sizeMode = rasm::PointSizeMode::ADAPTIVE, .maxSize = 32.0f};
    engine.updateMaterial(viewer.material, material);
    viewer.colormaps[static_cast<uint32_t>(viewer::ColorMode::HEIGHT)] = engine.createColormap(HEIGHT_COLORS);
    viewer.colormaps[static_cast<uint32_t>(viewer::ColorMode::INTENSITY)] = engine.createColormap(INTENSITY_COLORS);
    glm::vec4 classColors[rasm::COLORMAP_SIZE];
    for (uint32_t c = 0; c < rasm::COLORMAP_SIZE; ++c)
        classColors[c] = viewer::getClassColor(c);
    viewer.colormaps[static_cast<uint32_t>(viewer::ColorMode::CLASS)] = engine.createColormap(classColors, rasm::COLORMAP_SIZE);
    viewer.camera = engine.createCamera({.type = rasm::CameraProjection::Type::PERSPECTIVE,
                                         .perspective{.fovY = FIELD_OF_VIEW, .aspect = static_cast<float>(WIDTH) / static_cast<float>(HEIGHT), .nearZ = 0.1f}},
                                        {});
    engine.addCameraToScene(viewer.scene, viewer.camera);
    const rasm::View view = {.scene = viewer.scene, .camera = viewer.camera, .antiAliasing = rasm::AntiAliasing::TAA};

    bool failed = false;
    {
        viewer::ScanReader reader(engine);
        if (!file.empty() || !link.empty())
            openSource(viewer, reader, file.empty() ? link : file);
        else
            openShared(viewer, reader, viewer::readLink(address)); // the page's
        if (address.size() > viewer::MAX_LINK_LENGTH)
            viewer.error = "This link is too long to be read.";
        if (!file.empty() && !link.empty())
        {
            viewer.shared = viewer::readLink(link);
            viewer.shared->scan.clear(); // on this file, wherever the link's is
        }
        engine.setUiCallback([&viewer, &reader]()
                             { drawUi(viewer, reader); });
        bool waiting = (args.waitForLoads || count || printLink || !image.empty()) && !reader.getPath().empty();
        if (args.headless && !waiting && (count || printLink || !image.empty()))
        {
            failed = true;
            std::fprintf(stderr, "error: --count, --print-link and --image need a scan\n");
        }
        bool printCount = false;
        double awaySeconds = 0.0;
        while (waiting || viewer.image.isBusy() ? engine.running() : exampleRunning(engine, args))
        {
            viewer::addPageEvents(engine);
            engine.pollEvents();
            uint32_t eventCount = 0;
            const rasm::InputEvent *events = engine.getInputEvents(eventCount);
            for (uint32_t i = 0; i < eventCount; ++i)
            {
                if (events[i].type != rasm::InputEventType::FILE_DROP)
                    continue;
                openSource(viewer, reader, events[i].path);
            }
            std::unique_ptr<viewer::Scan> scan;
            if (reader.update(scan, viewer.error))
            {
                failed = scan == nullptr;
                if (scan)
                {
                    showScan(viewer, std::move(scan), colorMode, cutWith, measurements);
                    measurements.clear(); // their points are this scan's
                    viewer.source = viewer.asked;
                    failed = viewer.shared && !applyShared(viewer);
                }
                if (failed)
                    std::fprintf(stderr, "error: %s\n", viewer.error.c_str());
            }
            // A link to a file that came while another one was read, which was cancelled or failed.
            if (viewer.view && viewer.shared && viewer.shared->scan.empty() && reader.getPath().empty())
                applyShared(viewer);
            if (viewer.view)
            {
                const rasm::ClipPlanes planes = viewer::getClipPlanes(viewer.cut, viewer.view->getScan());
                engine.setCameraClipPlanes(viewer.camera, planes);
                // Another cut has other points.
                const viewer::PointCounter &counter = viewer.view->getCounter();
                if ((counter.isRunning() || counter.isDone()) && counter.getPlanes() != planes)
                    viewer.view->stopCounting();
                if (std::exchange(count, false))
                {
                    viewer.view->countPoints(planes);
                    printCount = true;
                }
                viewer.view->update(view, engine.getDeltaTime());
                viewer.measure.update(engine, view, *viewer.view);
                if (printCount && viewer.view->getCounter().isDone())
                {
                    printCount = false;
                    const viewer::PointCounts &counts = viewer.view->getCounter().getCounts();
                    std::printf("%llu points\n", static_cast<unsigned long long>(counts.total));
                    for (uint32_t c = 0; c < counts.classes.size(); ++c)
                    {
                        if (counts.classes[c] > 0)
                            std::printf("class %u: %llu\n", c, static_cast<unsigned long long>(counts.classes[c]));
                    }
                    if (counts.missingNodes > 0)
                    {
                        failed = true;
                        std::fprintf(stderr, "error: there are more points: %u parts of the scan could not be read\n", counts.missingNodes);
                    }
                }
                awaySeconds = viewer.view->isWaiting() ? awaySeconds + engine.getDeltaTime() : 0.0;
                if (args.headless && waiting && awaySeconds > SERVER_SECONDS)
                {
                    failed = true;
                    std::fprintf(stderr, "error: the scan's server does not answer\n");
                }
            }
            updateMap(viewer, view);
            const bool wasWaiting = waiting;
            waiting = waiting && !failed && !(viewer.view && viewer.view->isComplete() && !viewer.view->getCounter().isRunning() && (!viewer.map || viewer.map->isComplete()));
            // A script's picture with a part of the map missing is no picture to compare.
            if (args.headless && wasWaiting && !waiting && viewer.map && !(viewer.map->getProblem() + viewer.map->getGroundProblem()).empty())
            {
                failed = true;
                std::fprintf(stderr, "error: the map is not whole: %s%s\n", viewer.map->getProblem().c_str(), viewer.map->getGroundProblem().c_str());
            }
            if (wasWaiting && !waiting && !failed && std::exchange(printLink, false))
            {
                viewer::SharedView shown = getSharedView(viewer);
                // A headless run has no map unless it is given one: that is not for the link's readers.
                shown.map = shown.map || map.empty();
                shown.terrain = shown.terrain || terrain.empty();
                const std::string text = viewer::writeLink(viewer::VIEWER_PAGE, shown);
                failed = text.size() > viewer::MAX_LINK_LENGTH;
                if (failed)
                    std::fprintf(stderr, "error: this view has too many measurements for a link\n");
                else
                    std::printf("%s\n", text.c_str());
            }
            if (wasWaiting && !waiting && !failed && !image.empty())
                viewer.image.saveTo(image);
            viewer.image.beginFrame(engine);
            engine.render(&view, 1);
            viewer.image.endFrame(engine);
        }
        if (!image.empty() && viewer.image.hasFailed())
        {
            failed = true;
            std::fprintf(stderr, "error: the image could not be written to %s\n", image.c_str());
        }
        engine.setUiCallback({});
    }
    viewer.map.reset();
    viewer.view.reset();
    return failed && args.headless ? 1 : exampleExit(args);
}
