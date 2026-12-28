#include "imageSaver.h"

#include "web/page.h"

#if !defined(__EMSCRIPTEN__)
#include "cacheFolder.h"

#include <exception>
#include <filesystem>
#include <system_error>
#endif

#include "imgui.h"

namespace viewer
{
    namespace
    {
        // The scan's name without its ending, .copc.laz too, as a file's name on every system.
        std::string getImageName(const std::string &scan)
        {
            std::string name = scan.substr(0, scan.rfind('.'));
            if (name.size() > 5 && name.compare(name.size() - 5, 5, ".copc") == 0)
                name.resize(name.size() - 5);
            for (char &c : name)
                c = static_cast<unsigned char>(c) < 32 || std::string("<>:\"/\\|?*").find(c) != std::string::npos ? '_' : c;
            return name.empty() ? "scan" : name;
        }

#if !defined(__EMSCRIPTEN__)
        // "scan.png" in the pictures folder, or "scan 2.png" when there is one. Empty without a folder.
        std::string findFreePath(const std::string &name)
        {
            const std::filesystem::path folder = getPicturesFolder();
            if (folder.empty())
                return {};
            try
            {
                std::error_code error;
                std::filesystem::path path = folder / fromUtf8(name + ".png");
                for (int i = 2; std::filesystem::exists(path, error); ++i)
                    path = folder / fromUtf8(name + " " + std::to_string(i) + ".png");
                return toUtf8(path);
            }
            catch (const std::exception &) // on Windows, for a name that is not UTF-8
            {
                return name == "scan" ? "" : findFreePath("scan");
            }
        }
#endif
    }

    void ImageSaver::save(const std::string &scan)
    {
        name = getImageName(scan);
        path.clear();
        asked = true;
    }

    void ImageSaver::saveTo(const std::string &file)
    {
        path = file;
        asked = true;
    }

    void ImageSaver::beginFrame(rasm::Engine &engine)
    {
        if (!asked || readback.isValid())
            return;
        asked = false;
        saved.clear();
        readback = engine.readFrame();
        failed = !readback.isValid();
    }

    void ImageSaver::endFrame(rasm::Engine &engine)
    {
        if (!readback.isValid() || !engine.isReadbackReady(readback))
            return;
        rasm::ReadbackImage image;
        const bool taken = engine.takeReadback(readback, image);
        readback = {};
#if defined(__EMSCRIPTEN__)
        // Into the program's memory first, from where the browser takes it.
        const std::string file = path.empty() ? "/image.png" : path;
        failed = !taken || !rasm::writePng(file, image);
        saved = name + ".png";
        if (!failed && path.empty())
            downloadFile(file.c_str(), saved.c_str());
#else
        saved = path.empty() ? findFreePath(name) : path;
        failed = !taken || saved.empty() || !rasm::writePng(saved, image);
#endif
    }

    void ImageSaver::drawResult() const
    {
        if (failed)
            ImGui::TextWrapped("The image could not be saved.");
        else if (!saved.empty() && IN_PAGE)
            ImGui::TextWrapped("Saved as %s in your downloads.", saved.c_str());
        else if (!saved.empty())
        {
            ImGui::TextWrapped("Saved as %s", saved.c_str());
            if (ImGui::Button("Show the image"))
                openLink(saved.c_str());
        }
    }
}
