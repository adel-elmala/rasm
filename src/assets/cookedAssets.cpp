#include "assets/assetLoaderImpl.h"
#include "assets/cookedMesh.h"
#include "assets/ktxImage.h"
#include "platform/paths.h"

#include "nlohmann/json.hpp"
#include "spdlog/spdlog.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string>
#include <unordered_set>
#include <vector>

namespace rasm
{
    namespace
    {
        // What rasm-cook makes from a source: a model, or a texture. Any other path is not looked up.
        const std::unordered_set<std::string> cookableExtensions = {"gltf", "glb", "obj", "png", "jpg", "jpeg", "hdr"};

        constexpr uint64_t BLOCK_FORMATS = formatBit(Format::BC7_SRGB) | formatBit(Format::BC7_UNORM) | formatBit(Format::BC5_UNORM) | formatBit(Format::BC4_UNORM);

        std::string getExtension(const std::string &path)
        {
            const size_t dot = path.find_last_of('.');
            std::string extension = dot == std::string::npos ? std::string() : path.substr(dot + 1);
            for (char &c : extension)
                c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
            return extension;
        }

        std::string blockTexturesMessage(const std::string &what)
        {
            return what + " holds BC textures (rasm-cook --textures bc), and this device can't sample BC7, BC5 and BC4. Cook it with --textures uastc, which "
                          "every device can read.";
        }
    }

    // <cookedRoot>/rasm-cook.json: "assets" maps each source path (relative to the cook's source root, which is the
    // application's assetRoot) to its cooked file, relative to cookedRoot.
    void AssetLoader::Impl::readCookedManifest()
    {
        cookedManifestRead = true;
        const std::string path = pathToUtf8(pathFromUtf8(config.cookedRoot) / "rasm-cook.json");
        std::FILE *file = openFileForReading(path);
        if (file == nullptr)
        {
            spdlog::error("AssetLoader: cookedRoot {} has no rasm-cook.json; {}.", config.cookedRoot, config.cookedOnly ? "every cookable load fails" : "the sources are loaded");
            return;
        }
        std::string text;
        char buffer[1 << 14];
        for (size_t read = 0; (read = std::fread(buffer, 1, sizeof(buffer), file)) > 0;)
            text.append(buffer, read);
        std::fclose(file);

        const nlohmann::json manifest = nlohmann::json::parse(text, nullptr, false);
        if (manifest.is_discarded() || !manifest.is_object() || manifest.value("format", "") != "rasm-cook" || !manifest.contains("assets") || !manifest["assets"].is_object())
        {
            spdlog::error("AssetLoader: {} is not a rasm-cook manifest; {}.", path, config.cookedOnly ? "every cookable load fails" : "the sources are loaded");
            return;
        }
        for (const auto &[source, entry] : manifest["assets"].items())
        {
            if (entry.is_object() && entry.contains("cooked") && entry["cooked"].is_string())
                cookedPaths[source] = pathToUtf8((pathFromUtf8(config.cookedRoot) / pathFromUtf8(entry["cooked"].get<std::string>())).lexically_normal());
        }
        // A package of BC textures on a device without them is said at once, not at its first load.
        // The package is then not used: its sources load instead, or nothing under cookedOnly.
        if (manifest.value("textures", "") == "bc" && (getSupportedTextureFormats(renderer->ctx) & BLOCK_FORMATS) != BLOCK_FORMATS)
        {
            spdlog::error("AssetLoader: {} {}.", blockTexturesMessage("The cooked package " + config.cookedRoot),
                          config.cookedOnly ? "Every cookable load fails" : "The sources are loaded instead");
            blockTexturesLogged = true;
            cookedBlocked = true;
        }
        spdlog::info("AssetLoader: {} cooked assets in {}.", cookedPaths.size(), config.cookedRoot);
    }

    // The file a load opens: assetPath resolved, or the cooked file the manifest names for it. False (and an error) when
    // cookedOnly is set and the package does not have it.
    bool AssetLoader::Impl::findCookedPath(const std::string &assetPath, std::string &path)
    {
        path = resolveAssetPath(assetPath);
        if (config.cookedRoot.empty() || !cookableExtensions.contains(getExtension(path)))
            return true;
        if (!cookedManifestRead)
            readCookedManifest();
        const std::filesystem::path relative = config.assetRoot.empty() ? pathFromUtf8(path).lexically_normal() : pathFromUtf8(path).lexically_relative(pathFromUtf8(config.assetRoot));
        std::string key = pathToUtf8(relative);
        std::replace(key.begin(), key.end(), '\\', '/');
        // A cooked environment is RGBA16F, which every device samples.
        if (auto it = cookedPaths.find(key); it != cookedPaths.end() && (!cookedBlocked || getExtension(path) == "hdr"))
        {
            path = it->second;
            return true;
        }
        if (cookedBlocked)
        {
            spdlog::debug("AssetLoader: {}: the cooked package's BC textures can't be sampled here.", key);
            return !config.cookedOnly;
        }
        if (config.cookedOnly)
        {
            spdlog::error("AssetLoader: {} is not in the cooked package {} (cookedOnly).", key, config.cookedRoot);
            return false;
        }
        spdlog::warn("AssetLoader: {} is not in the cooked package {}; its source is loaded.", key, config.cookedRoot);
        return true;
    }

    // BC textures in a cooked file need a device that samples them. The error is said once; later files fail quietly.
    bool AssetLoader::Impl::checkCookedTextures(const std::string &path, uint32_t flags)
    {
        if ((flags & COOKED_FLAG_BLOCK_TEXTURES) == 0 || (getSupportedTextureFormats(renderer->ctx) & BLOCK_FORMATS) == BLOCK_FORMATS)
            return true;
        if (!blockTexturesLogged)
            spdlog::error("Failed to load cooked mesh {}: {}", path, blockTexturesMessage("it"));
        else
            spdlog::debug("Failed to load cooked mesh {}: BC textures on a device without them.", path);
        blockTexturesLogged = true;
        return false;
    }
}
