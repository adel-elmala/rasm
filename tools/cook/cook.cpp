#include "cook.h"

#include "assets/closedMesh.h"
#include "assets/cookedMesh.h"
#include "assets/environmentImage.h"
#include "assets/ktxImage.h"
#include "assets/meshImport.h"
#include "assets/meshLod.h"
#include "assets/meshlets.h"
#include "core/cacheFile.h"
#include "platform/paths.h"
#include "rhi/mipChain.h"

#include "ktx.h"
#include "meshoptimizer.h"
#include "nlohmann/json.hpp"
#include "spdlog/spdlog.h"
#include "stb_image.h"
#include "tiny_gltf.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <numeric>
#include <set>
#include <string>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <vector>

namespace rasm
{
    namespace
    {
        // Bumped whenever the cook makes other bytes from the same input: every package is cooked again.
        constexpr uint32_t COOK_VERSION = 5; // 2: a mesh without normals keeps them 0 (B26). 3: a sampler per pair of wrap modes (B29). 4: a cut-out's mips keep its coverage (D25). 5: sockets are kept (D66)
        // zstd's level for BC and UASTC files. Part of the options hash, like every encoder setting below.
        constexpr uint32_t ZSTD_LEVEL = 18;
        constexpr uint32_t VK_FORMAT_R8_UNORM = 9;
        constexpr uint32_t VK_FORMAT_R8G8_UNORM = 16;
        constexpr uint32_t VK_FORMAT_R8G8B8A8_UNORM = 37;
        constexpr uint32_t VK_FORMAT_R8G8B8A8_SRGB = 43;
        constexpr uint32_t VK_FORMAT_R16G16B16A16_SFLOAT = 97;
        constexpr uint32_t ETC1S_COMPRESSION_LEVELS[] = {1, 2, 4};
        constexpr uint32_t ETC1S_QUALITY_LEVELS[] = {128, 192, 255};
        constexpr uint32_t UASTC_LEVELS[] = {KTX_PACK_UASTC_LEVEL_FASTER, KTX_PACK_UASTC_LEVEL_DEFAULT, KTX_PACK_UASTC_LEVEL_SLOWER};

        constexpr const char *TEXTURE_NAMES[] = {"bc", "uastc", "etc1s"};
        constexpr const char *QUALITY_NAMES[] = {"fast", "default", "best"};
        constexpr const char *SLOT_NAMES[] = {"color", "data", "normal", "occlusion", "channels"};

        // One model or lone texture of this run.
        struct CookJob
        {
            std::string source;            // relative to the source root, with '/'
            std::string cooked;            // relative to the out folder
            KtxSlot slot = KtxSlot::COLOR; // a lone texture's
            bool model = false;
            bool environment = false;
            std::vector<std::string> inputs; // every file it reads, relative to the source root: itself first
            CacheKey hash;
        };

        // The encoded texture cache: an image's bytes, its kind of slot, a cut-out's cutoff and the options give its
        // KTX2 file, so a model whose geometry changed encodes nothing again.
        struct TextureCache
        {
            std::filesystem::path folder;
            CacheKey options;
        };

        // A texture of a cooked model: one image read in one kind of slot (or a KTX2 image kept as it is).
        struct ModelTexture
        {
            int source = -1;
            KtxSlot slot = KtxSlot::COLOR;
            bool ktx = false;
        };
    }

    namespace
    {
        std::filesystem::path toPath(const std::string &text)
        {
            return pathFromUtf8(text);
        }

        std::string toGeneric(const std::filesystem::path &path)
        {
            std::string text = pathToUtf8(path);
            std::replace(text.begin(), text.end(), '\\', '/');
            return text;
        }

        bool readFile(const std::filesystem::path &path, std::vector<unsigned char> &bytes)
        {
            std::FILE *file = openFileForReading(pathToUtf8(path));
            if (file == nullptr)
                return false;
            bytes.clear();
            unsigned char buffer[1 << 16];
            for (size_t read = 0; (read = std::fread(buffer, 1, sizeof(buffer), file)) > 0;)
                bytes.insert(bytes.end(), buffer, buffer + read);
            const bool ok = std::ferror(file) == 0;
            std::fclose(file);
            return ok;
        }

        // A temporary file renamed over the output, so a stopped cook never leaves half a file.
        bool writeFile(const std::filesystem::path &path, const void *data, size_t size)
        {
            std::error_code error;
            std::filesystem::create_directories(path.parent_path(), error);
            const std::filesystem::path temporary = path.string() + ".tmp";
            {
                std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
                file.write(static_cast<const char *>(data), static_cast<std::streamsize>(size));
                file.close();
                if (!file)
                    return false;
            }
            std::filesystem::rename(temporary, path, error);
            return !error;
        }

        void runParallel(uint32_t count, uint32_t threads, const std::function<void(uint32_t)> &job)
        {
            std::atomic<uint32_t> next = 0;
            auto work = [&]()
            {
                for (uint32_t i = next++; i < count; i = next++)
                    job(i);
            };
            std::vector<std::thread> workers;
            for (uint32_t i = 1; i < std::min(threads, count); ++i)
                workers.emplace_back(work);
            work();
            for (std::thread &worker : workers)
                worker.join();
        }

        std::string percentDecode(const std::string &uri)
        {
            std::string text;
            for (size_t i = 0; i < uri.size(); ++i)
            {
                if (uri[i] == '%' && i + 2 < uri.size() && std::isxdigit(static_cast<unsigned char>(uri[i + 1])) && std::isxdigit(static_cast<unsigned char>(uri[i + 2])))
                {
                    text.push_back(static_cast<char>(std::stoi(uri.substr(i + 1, 2), nullptr, 16)));
                    i += 2;
                }
                else
                    text.push_back(uri[i]);
            }
            return text;
        }

        // The files a glTF names (buffers and images), from its JSON: a .gltf's text, or a .glb's first chunk.
        bool getGltfFiles(const std::filesystem::path &path, std::vector<std::filesystem::path> &files)
        {
            std::vector<unsigned char> bytes;
            if (!readFile(path, bytes))
                return false;
            std::string text;
            if (bytes.size() >= 20 && std::memcmp(bytes.data(), "glTF", 4) == 0)
            {
                uint32_t length = 0;
                std::memcpy(&length, bytes.data() + 12, 4);
                if (length > bytes.size() - 20)
                    return false;
                text.assign(reinterpret_cast<const char *>(bytes.data() + 20), length);
            }
            else
                text.assign(bytes.begin(), bytes.end());
            const nlohmann::json json = nlohmann::json::parse(text, nullptr, false);
            if (json.is_discarded() || !json.is_object())
                return false;
            for (const char *key : {"buffers", "images"})
            {
                if (!json.contains(key) || !json[key].is_array())
                    continue;
                for (const nlohmann::json &item : json[key])
                {
                    if (!item.is_object() || !item.contains("uri") || !item["uri"].is_string())
                        continue;
                    const std::string uri = item["uri"].get<std::string>();
                    if (uri.rfind("data:", 0) == 0)
                        continue;
                    files.push_back((path.parent_path() / toPath(percentDecode(uri))).lexically_normal());
                }
            }
            return true;
        }

        CacheKey hashOptions(const CookOptions &options, const std::string &ktxWriter)
        {
            CacheKey key;
            const uint64_t numbers[] = {COOK_VERSION, COOKED_MESH_MAJOR, COOKED_MESH_MINOR, getCookedLayoutKey(), MESHOPTIMIZER_VERSION, ZSTD_LEVEL,
                                        static_cast<uint64_t>(options.textures), static_cast<uint64_t>(options.quality),
                                        UASTC_LEVELS[static_cast<uint32_t>(options.quality)], ETC1S_COMPRESSION_LEVELS[static_cast<uint32_t>(options.quality)],
                                        ETC1S_QUALITY_LEVELS[static_cast<uint32_t>(options.quality)]};
            for (uint64_t number : numbers)
                hashNumber(key, number);
            // libktx's name and version, which every KTX2 file holds.
            hashString(key, ktxWriter);
            return key;
        }

        // What an environment's bytes depend on besides its file: not the texture target or quality.
        CacheKey hashEnvironmentOptions(const std::string &ktxWriter)
        {
            CacheKey key;
            hashNumber(key, COOK_VERSION);
            hashNumber(key, ZSTD_LEVEL);
            hashString(key, ktxWriter);
            return key;
        }

        // The input's bytes and names, then the options: equal hashes give equal outputs.
        bool hashJob(const std::filesystem::path &root, CookJob &job, const CacheKey &options, const CacheKey &environmentOptions)
        {
            CacheKey key = job.environment ? environmentOptions : options;
            hashString(key, job.source);
            hashNumber(key, static_cast<uint64_t>(job.slot));
            if (job.environment)
                hashString(key, "environment");
            for (const std::string &input : job.inputs)
            {
                std::vector<unsigned char> bytes;
                if (!readFile(root / toPath(input), bytes))
                {
                    spdlog::error("rasm-cook: can't read {} (for {}).", input, job.source);
                    return false;
                }
                hashString(key, input);
                hashNumber(key, bytes.size());
                hashBytes(key, bytes.data(), bytes.size());
            }
            job.hash = key;
            return true;
        }

        uint32_t getComponents(KtxSlot slot)
        {
            return slot == KtxSlot::NORMAL ? 2 : slot == KtxSlot::OCCLUSION ? 1
                                                                            : 4;
        }

        bool isBlockFormat(Format format)
        {
            return format == Format::BC7_SRGB || format == Format::BC7_UNORM || format == Format::BC5_UNORM || format == Format::BC4_UNORM;
        }

        // What libktx writes as KTXwriter (its name and version): it is in every file, so it is part of the hash.
        std::string getKtxWriter()
        {
            ktxTextureCreateInfo info = {};
            info.vkFormat = VK_FORMAT_R8G8B8A8_UNORM;
            info.baseWidth = 4;
            info.baseHeight = 4;
            info.baseDepth = 1;
            info.numDimensions = 2;
            info.numLevels = 1;
            info.numLayers = 1;
            info.numFaces = 1;
            ktxTexture2 *texture = nullptr;
            if (ktxTexture2_Create(&info, KTX_TEXTURE_CREATE_ALLOC_STORAGE, &texture) != KTX_SUCCESS)
                return {};
            ktx_uint8_t *bytes = nullptr;
            ktx_size_t size = 0;
            std::string writer;
            if (ktxTexture_WriteToMemory(ktxTexture(texture), &bytes, &size) == KTX_SUCCESS)
            {
                ktxTexture2 *read = nullptr;
                if (ktxTexture2_CreateFromMemory(bytes, size, KTX_TEXTURE_CREATE_NO_FLAGS, &read) == KTX_SUCCESS)
                {
                    char *value = nullptr;
                    unsigned int length = 0;
                    if (ktxHashList_FindValue(&read->kvDataHead, KTX_WRITER_KEY, &length, reinterpret_cast<void **>(&value)) == KTX_SUCCESS)
                        writer.assign(value, strnlen(value, length));
                    ktxTexture_Destroy(ktxTexture(read));
                }
                std::free(bytes);
            }
            ktxTexture_Destroy(ktxTexture(texture));
            return writer;
        }

        // The model's textures: every (image, kind of slot) its materials read. Occlusion shares a data texture when the
        // same image is also read as metallic-roughness (an ORM image), else it is a one-channel texture of its own.
        std::vector<ModelTexture> planModelTextures(const tinygltf::Model &model, std::vector<ImportMaterial> &materials, std::vector<SamplerType> &samplers)
        {
            std::set<int> dataImages;
            materials.clear();
            for (int i = 0; i < static_cast<int>(model.materials.size()); ++i)
            {
                materials.push_back(readGltfMaterial(model, i));
                const int data = materials.back().textures[static_cast<uint32_t>(PbrSlot::METALLIC)];
                if (data >= 0 && getBasisuSource(model, data) < 0)
                    dataImages.insert(model.textures[data].source);
            }

            std::vector<ModelTexture> textures;
            std::map<std::tuple<int, uint32_t, bool, uint32_t>, int> indices;
            for (ImportMaterial &material : materials)
            {
                for (uint32_t slot = 0; slot < MAX_TEXTURE_SLOTS; ++slot)
                {
                    const int texture = material.textures[slot];
                    if (texture < 0)
                        continue;
                    ModelTexture entry{.source = model.textures[texture].source, .slot = getKtxSlot(static_cast<PbrSlot>(slot))};
                    const int basisu = getBasisuSource(model, texture);
                    if (basisu >= 0)
                    {
                        entry.source = basisu;
                        entry.ktx = true;
                    }
                    else if (entry.slot == KtxSlot::OCCLUSION && dataImages.contains(entry.source))
                        entry.slot = KtxSlot::DATA;
                    if (entry.source < 0 || entry.source >= static_cast<int>(model.images.size()))
                    {
                        material.textures[slot] = -1;
                        continue;
                    }
                    const SamplerType sampler = getGltfSamplerType(model, model.textures[texture].sampler);
                    const auto key = std::make_tuple(entry.source, static_cast<uint32_t>(entry.slot), entry.ktx, static_cast<uint32_t>(sampler));
                    auto it = indices.find(key);
                    if (it == indices.end())
                    {
                        it = indices.emplace(key, static_cast<int>(textures.size())).first;
                        textures.push_back(entry);
                        samplers.push_back(sampler);
                    }
                    material.textures[slot] = it->second;
                }
            }
            return textures;
        }

        CacheKey getTextureKey(const TextureCache &cache, const std::vector<unsigned char> &image, KtxSlot slot, float alphaCutoff)
        {
            CacheKey key = cache.options;
            hashString(key, "texture");
            hashNumber(key, static_cast<uint64_t>(slot));
            hashNumber(key, std::bit_cast<uint32_t>(alphaCutoff));
            hashBytes(key, image.data(), image.size());
            return key;
        }

        // The image's levels as the runtime makes them for its slot (sRGB-aware mips, renormalized normals), encoded.
        bool cookImage(const std::vector<unsigned char> &image, const std::string &name, KtxSlot slot, float alphaCutoff, const CookOptions &options, uint32_t threads, std::vector<unsigned char> &ktx2,
                       std::string &error)
        {
            int width = 0, height = 0, channels = 0;
            unsigned char *rgba = stbi_load_from_memory(image.data(), static_cast<int>(image.size()), &width, &height, &channels, 4);
            if (rgba == nullptr)
            {
                error = "can't decode the image " + name;
                return false;
            }
            TextureRaw levels;
            const auto w = static_cast<uint32_t>(width);
            const auto h = static_cast<uint32_t>(height);
            const Format format = slot == KtxSlot::COLOR ? Format::R8G8B8A8_SRGB : Format::R8G8B8A8_UNORM;
            const bool built = rhi::buildTextureLevels(rgba, w, h, format, slot == KtxSlot::NORMAL, rhi::getFullMipCount(w, h), levels, alphaCutoff);
            stbi_image_free(rgba);
            if (!built)
            {
                error = "can't make the mips of " + name;
                return false;
            }
            return encodeTexture(levels, slot, options.textures, options.quality, threads, ktx2, error);
        }

        bool cookCachedImage(const TextureCache &cache, const std::vector<unsigned char> &image, const std::string &name, KtxSlot slot, float alphaCutoff, const CookOptions &options,
                             uint32_t threads, std::vector<unsigned char> &ktx2, bool &reused, std::string &error)
        {
            const std::filesystem::path file = cache.folder / (toHex(getTextureKey(cache, image, slot, alphaCutoff)) + ".ktx2");
            reused = readFile(file, ktx2) && !ktx2.empty();
            if (reused)
                return true;
            if (!cookImage(image, name, slot, alphaCutoff, options, threads, ktx2, error))
                return false;
            writeFile(file, ktx2.data(), ktx2.size());
            return true;
        }

        void countTexture(bool reused, CookStats &stats)
        {
            if (reused)
                ++stats.texturesReused;
            else
                ++stats.texturesEncoded;
        }

        uint32_t getBlobFlags(const std::vector<unsigned char> &ktx2)
        {
            KtxInfo info;
            std::string error;
            if (!readKtxInfo(ktx2.data(), ktx2.size(), info, error))
                return 0;
            if (info.basis)
                return COOKED_FLAG_BASIS_TEXTURES;
            return isBlockFormat(info.format) ? COOKED_FLAG_BLOCK_TEXTURES : 0;
        }

        bool cookModel(const std::filesystem::path &root, const std::filesystem::path &out, const CookJob &job, const CookOptions &options, uint32_t threads,
                       const TextureCache &cache, CookStats &stats)
        {
            const std::string path = pathToUtf8(root / toPath(job.source));
            std::vector<GltfImageWork> images;
            GLTFRaw raw = parseMeshFile(path, formatBit(Format::R8G8B8A8_SRGB) | formatBit(Format::R8G8B8A8_UNORM), images);
            if (!raw.loaded)
            {
                spdlog::error("rasm-cook: can't import {}.", job.source);
                return false;
            }

            // The same builds as a load of the source: LODs, then meshlets, per sub-mesh.
            runParallel(static_cast<uint32_t>(raw.subGltfRaws.size()), threads, [&](uint32_t i)
                        {
                            buildMeshLods(raw.subGltfRaws[i].objRaw);
                            raw.subGltfRaws[i].objRaw.closed = isClosedMesh(raw.subGltfRaws[i].objRaw);
                            buildMeshlets(raw.subGltfRaws[i].objRaw); });

            CookedModel model;
            model.contentHash = job.hash;
            std::vector<ModelTexture> textures;
            std::vector<SamplerType> samplers;
            if (raw.model)
                textures = planModelTextures(*raw.model, model.materials, samplers);
            std::vector<int> blobOf(textures.size(), -1);

            // One blob per image and kind of slot; textures that differ only by sampler share it.
            std::map<std::pair<int, uint32_t>, int> blobKeys;
            std::vector<std::pair<int, uint32_t>> blobs;
            for (size_t i = 0; i < textures.size(); ++i)
            {
                const auto key = std::make_pair(textures[i].source, textures[i].ktx ? UINT32_MAX : static_cast<uint32_t>(textures[i].slot));
                auto it = blobKeys.find(key);
                if (it == blobKeys.end())
                {
                    it = blobKeys.emplace(key, static_cast<int>(blobs.size())).first;
                    blobs.push_back(key);
                }
                blobOf[i] = it->second;
            }
            std::vector<std::vector<unsigned char>> blobBytes(blobs.size());
            std::vector<std::string> errors(blobs.size());
            std::vector<uint8_t> reused(blobs.size(), 2);
            std::atomic<bool> failed = false;
            // A KTX2 image is kept as it is. Decodes run in parallel; each encode uses every thread itself.
            const uint32_t encodeThreads = std::max(1u, threads / std::max<uint32_t>(1, std::min<uint32_t>(threads, static_cast<uint32_t>(blobs.size()))));
            runParallel(static_cast<uint32_t>(blobs.size()), threads, [&](uint32_t i)
                        {
                            const tinygltf::Image &image = raw.model->images[blobs[i].first];
                            const std::string name = image.uri.empty() ? job.source + " image " + std::to_string(blobs[i].first) : image.uri;
                            if (blobs[i].second == UINT32_MAX)
                            {
                                KtxInfo info;
                                if (!readKtxInfo(image.image.data(), image.image.size(), info, errors[i]))
                                    failed = true;
                                blobBytes[i] = image.image;
                                return;
                            }
                            bool fromCache = false;
                            const auto slot = static_cast<KtxSlot>(blobs[i].second);
                            const float alphaCutoff = slot == KtxSlot::COLOR ? getImageCutoff(*raw.model, blobs[i].first) : 0.0f;
                            if (!cookCachedImage(cache, image.image, name, slot, alphaCutoff, options, encodeThreads, blobBytes[i], fromCache, errors[i]))
                                failed = true;
                            reused[i] = fromCache ? 1 : 0; });
            for (uint8_t fromCache : reused)
            {
                if (fromCache != 2)
                    countTexture(fromCache == 1, stats);
            }
            for (size_t i = 0; i < blobs.size(); ++i)
            {
                if (!errors[i].empty())
                    spdlog::error("rasm-cook: {}: {}", job.source, errors[i]);
            }
            if (failed)
                return false;

            for (size_t i = 0; i < blobs.size(); ++i)
            {
                model.blobs.push_back({.offset = model.bytes.size(), .size = blobBytes[i].size()});
                model.bytes.insert(model.bytes.end(), blobBytes[i].begin(), blobBytes[i].end());
                model.flags |= getBlobFlags(blobBytes[i]);
            }
            for (size_t i = 0; i < textures.size(); ++i)
            {
                const tinygltf::Image &image = raw.model->images[textures[i].source];
                model.textures.push_back({.name = image.uri.empty() ? "glTF image " + std::to_string(textures[i].source) : image.uri,
                                          .sampler = samplers[i],
                                          .slot = textures[i].slot,
                                          .blob = static_cast<uint32_t>(blobOf[i])});
            }

            const std::vector<unsigned char> bytes = writeCookedMesh(raw, model);
            if (!writeFile(out / toPath(job.cooked), bytes.data(), bytes.size()))
            {
                spdlog::error("rasm-cook: can't write {}.", job.cooked);
                return false;
            }
            return true;
        }

        bool cookTexture(const std::filesystem::path &root, const std::filesystem::path &out, const CookJob &job, const CookOptions &options, uint32_t threads,
                         const TextureCache &cache, CookStats &stats)
        {
            std::vector<unsigned char> image;
            std::vector<unsigned char> ktx2;
            std::string error;
            bool reused = false;
            if (!readFile(root / toPath(job.source), image) || !cookCachedImage(cache, image, job.source, job.slot, 0.0f, options, threads, ktx2, reused, error))
            {
                spdlog::error("rasm-cook: {}: {}", job.source, error.empty() ? "can't read it" : error);
                return false;
            }
            countTexture(reused, stats);
            if (!writeFile(out / toPath(job.cooked), ktx2.data(), ktx2.size()))
            {
                spdlog::error("rasm-cook: can't write {}.", job.cooked);
                return false;
            }
            return true;
        }

        // The texels loadEnvironment makes of the .hdr (decodeHdrEnvironment), so the package looks the same as the source,
        // in one RGBA16F level with zstd: the bake makes the cubes from it as it does from a .hdr.
        bool cookEnvironment(const std::filesystem::path &root, const std::filesystem::path &out, const CookJob &job)
        {
            EnvironmentRaw raw;
            if (!decodeHdrEnvironment(pathToUtf8(root / toPath(job.source)), raw))
            {
                spdlog::error("rasm-cook: {}: can't read it as a Radiance .hdr image.", job.source);
                return false;
            }
            ktxTextureCreateInfo info = {};
            info.vkFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
            info.baseWidth = raw.width;
            info.baseHeight = raw.height;
            info.baseDepth = 1;
            info.numDimensions = 2;
            info.numLevels = 1;
            info.numLayers = 1;
            info.numFaces = 1;
            ktxTexture2 *texture = nullptr;
            bool ok = ktxTexture2_Create(&info, KTX_TEXTURE_CREATE_ALLOC_STORAGE, &texture) == KTX_SUCCESS;
            ok = ok && ktxTexture_SetImageFromMemory(ktxTexture(texture), 0, 0, 0, reinterpret_cast<const ktx_uint8_t *>(raw.pixels.data()), raw.pixels.size() * sizeof(uint16_t)) ==
                           KTX_SUCCESS;
            ok = ok && ktxTexture2_DeflateZstd(texture, ZSTD_LEVEL) == KTX_SUCCESS;
            ktx_uint8_t *bytes = nullptr;
            ktx_size_t size = 0;
            ok = ok && ktxTexture_WriteToMemory(ktxTexture(texture), &bytes, &size) == KTX_SUCCESS;
            if (texture)
                ktxTexture_Destroy(ktxTexture(texture));
            ok = ok && writeFile(out / toPath(job.cooked), bytes, size);
            std::free(bytes);
            if (!ok)
                spdlog::error("rasm-cook: can't write {}.", job.cooked);
            return ok;
        }

        std::string escapeDepfilePath(const std::string &path)
        {
            std::string text;
            for (char c : path)
            {
                if (c == ' ' || c == '#')
                    text.push_back('\\');
                if (c == '$')
                    text.push_back('$');
                text.push_back(c);
            }
            return text;
        }

        bool isModel(const std::string &extension)
        {
            return extension == ".gltf" || extension == ".glb" || extension == ".obj";
        }

        std::string lowerExtension(const std::filesystem::path &path)
        {
            std::string extension = pathToUtf8(path.extension());
            std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c)
                           { return static_cast<char>(std::tolower(c)); });
            return extension;
        }

        // Every input as a path relative to the root, folders expanded to their models in name order.
        bool collectJobs(const std::filesystem::path &root, const CookOptions &options, std::vector<CookJob> &jobs)
        {
            auto relativeTo = [&](const std::string &input, std::string &relative) -> bool
            {
                const std::filesystem::path path = toPath(input).is_absolute() ? toPath(input).lexically_normal() : (root / toPath(input)).lexically_normal();
                const std::filesystem::path rel = path.lexically_relative(root);
                relative = toGeneric(rel);
                if (rel.empty() || relative.rfind("..", 0) == 0)
                {
                    spdlog::error("rasm-cook: {} is not under the source root {}.", input, pathToUtf8(root));
                    return false;
                }
                return true;
            };
            auto add = [&](const std::string &relative, KtxSlot slot, bool model, bool environment = false)
            {
                std::filesystem::path cooked = toPath(relative);
                cooked.replace_extension(model ? ".rmesh" : ".ktx2");
                jobs.push_back({.source = relative, .cooked = toGeneric(cooked), .slot = slot, .model = model, .environment = environment});
            };

            for (const CookInput &input : options.models)
            {
                std::string relative;
                if (!relativeTo(input.path, relative))
                    return false;
                std::error_code error;
                const std::filesystem::path path = root / toPath(relative);
                if (std::filesystem::is_directory(path, error))
                {
                    std::vector<std::string> found;
                    for (const auto &entry : std::filesystem::recursive_directory_iterator(path, error))
                    {
                        if (entry.is_regular_file() && isModel(lowerExtension(entry.path())))
                            found.push_back(toGeneric(entry.path().lexically_relative(root)));
                    }
                    std::sort(found.begin(), found.end());
                    for (const std::string &model : found)
                        add(model, KtxSlot::COLOR, true);
                }
                else if (isModel(lowerExtension(path)))
                    add(relative, KtxSlot::COLOR, true);
                else
                {
                    spdlog::error("rasm-cook: {} is no .gltf, .glb or .obj model.", input.path);
                    return false;
                }
            }
            for (const CookInput &input : options.textureFiles)
            {
                std::string relative;
                if (!relativeTo(input.path, relative))
                    return false;
                const std::string extension = lowerExtension(toPath(relative));
                if (extension != ".png" && extension != ".jpg" && extension != ".jpeg")
                {
                    spdlog::error("rasm-cook: {} is no .png or .jpg texture.", input.path);
                    return false;
                }
                add(relative, input.slot, false);
            }
            for (const std::string &input : options.environments)
            {
                std::string relative;
                if (!relativeTo(input, relative))
                    return false;
                if (lowerExtension(toPath(relative)) != ".hdr")
                {
                    spdlog::error("rasm-cook: {} is no .hdr environment.", input);
                    return false;
                }
                add(relative, KtxSlot::COLOR, false, true);
            }

            std::stable_sort(jobs.begin(), jobs.end(), [](const CookJob &a, const CookJob &b)
                             { return a.source < b.source; });
            for (size_t i = 1; i < jobs.size(); ++i)
            {
                if (jobs[i].source == jobs[i - 1].source && (jobs[i].slot != jobs[i - 1].slot || jobs[i].model != jobs[i - 1].model || jobs[i].environment != jobs[i - 1].environment))
                {
                    spdlog::error("rasm-cook: {} is listed for two slots; a texture is cooked for one.", jobs[i].source);
                    return false;
                }
            }
            jobs.erase(std::unique(jobs.begin(), jobs.end(), [](const CookJob &a, const CookJob &b)
                                   { return a.source == b.source; }),
                       jobs.end());
            std::map<std::string, std::string> outputs;
            for (const CookJob &job : jobs)
            {
                if (auto [it, added] = outputs.emplace(job.cooked, job.source); !added)
                {
                    spdlog::error("rasm-cook: {} and {} would both be cooked to {}.", it->second, job.source, job.cooked);
                    return false;
                }
            }
            return true;
        }
    }

    bool encodeTexture(const TextureRaw &levels, KtxSlot slot, CookTextures textures, CookQuality quality, uint32_t threads, std::vector<unsigned char> &ktx2, std::string &error)
    {
        const uint32_t components = getComponents(slot);
        ktxTextureCreateInfo info = {};
        info.vkFormat = components == 1 ? VK_FORMAT_R8_UNORM : components == 2      ? VK_FORMAT_R8G8_UNORM
                                                           : slot == KtxSlot::COLOR ? VK_FORMAT_R8G8B8A8_SRGB
                                                                                    : VK_FORMAT_R8G8B8A8_UNORM;
        info.baseWidth = levels.width;
        info.baseHeight = levels.height;
        info.baseDepth = 1;
        info.numDimensions = 2;
        info.numLevels = static_cast<uint32_t>(levels.levelSizes.size());
        info.numLayers = 1;
        info.numFaces = 1;
        ktxTexture2 *texture = nullptr;
        if (info.numLevels == 0 || levels.levels.size() != std::accumulate(levels.levelSizes.begin(), levels.levelSizes.end(), uint64_t{0}) ||
            ktxTexture2_Create(&info, KTX_TEXTURE_CREATE_ALLOC_STORAGE, &texture) != KTX_SUCCESS)
        {
            error = "can't make a KTX2 texture of its levels";
            return false;
        }

        // Each level as the slot keeps it: RGBA, x and y of a normal, or R.
        uint64_t offset = 0;
        std::vector<unsigned char> packed;
        bool ok = true;
        for (uint32_t level = 0; level < info.numLevels && ok; ++level)
        {
            const unsigned char *rgba = levels.levels.data() + offset;
            const size_t texels = static_cast<size_t>(levels.levelSizes[level] / 4);
            offset += levels.levelSizes[level];
            packed.resize(texels * components);
            for (size_t i = 0; i < texels; ++i)
                std::memcpy(packed.data() + i * components, rgba + i * 4, components);
            ok = ktxTexture_SetImageFromMemory(ktxTexture(texture), level, 0, 0, packed.data(), packed.size()) == KTX_SUCCESS;
        }

        ktxBasisParams params = {};
        params.structSize = sizeof(params);
        params.uastc = textures != CookTextures::ETC1S;
        params.threadCount = std::max(1u, threads);
        params.normalMap = slot == KtxSlot::NORMAL;
        params.uastcFlags = UASTC_LEVELS[static_cast<uint32_t>(quality)];
        params.compressionLevel = ETC1S_COMPRESSION_LEVELS[static_cast<uint32_t>(quality)];
        params.qualityLevel = ETC1S_QUALITY_LEVELS[static_cast<uint32_t>(quality)];
        ok = ok && ktxTexture2_CompressBasisEx(texture, &params) == KTX_SUCCESS;
        // BC: transcoded once here, so a load only inflates it.
        if (ok && textures == CookTextures::BC)
        {
            const ktx_transcode_fmt_e target = components == 1 ? KTX_TTF_BC4_R : components == 2 ? KTX_TTF_BC5_RG
                                                                                                 : KTX_TTF_BC7_RGBA;
            ok = ktxTexture2_TranscodeBasis(texture, target, 0) == KTX_SUCCESS;
        }
        if (ok && textures != CookTextures::ETC1S)
            ok = ktxTexture2_DeflateZstd(texture, ZSTD_LEVEL) == KTX_SUCCESS;
        ktx_uint8_t *bytes = nullptr;
        ktx_size_t size = 0;
        ok = ok && ktxTexture_WriteToMemory(ktxTexture(texture), &bytes, &size) == KTX_SUCCESS;
        ktxTexture_Destroy(ktxTexture(texture));
        if (!ok)
        {
            error = "libktx failed to encode it";
            return false;
        }
        ktx2.assign(bytes, bytes + size);
        std::free(bytes);
        return true;
    }

    // Make syntax, which CMake's DEPFILE reads: the output, then the files it was made from.
    bool writeDepfile(const std::string &depfile, const std::filesystem::path &output, const std::vector<std::string> &inputs)
    {
        std::string text = escapeDepfilePath(toGeneric(output)) + ":";
        for (const std::string &input : inputs)
        {
            std::string generic = input;
            std::replace(generic.begin(), generic.end(), '\\', '/');
            text += " \\\n  " + escapeDepfilePath(generic);
        }
        text += "\n";
        return writeFile(toPath(depfile), text.data(), text.size());
    }

    bool cookAssets(const CookOptions &options, CookStats &stats)
    {
        const auto start = std::chrono::steady_clock::now();
        const std::filesystem::path root = std::filesystem::absolute(toPath(options.sourceRoot)).lexically_normal();
        const std::filesystem::path out = std::filesystem::absolute(toPath(options.outDir)).lexically_normal();
        const uint32_t threads = options.threads > 0 ? options.threads : std::max(1u, std::thread::hardware_concurrency());
        std::vector<CookJob> jobs;
        if (!collectJobs(root, options, jobs))
            return false;

        const std::filesystem::path manifestPath = out / "rasm-cook.json";
        nlohmann::json previous;
        std::vector<unsigned char> manifestBytes;
        if (readFile(manifestPath, manifestBytes))
            previous = nlohmann::json::parse(manifestBytes.begin(), manifestBytes.end(), nullptr, false);
        if (!previous.is_object() || !previous.contains("assets") || !previous["assets"].is_object())
            previous = nlohmann::json::object({{"assets", nlohmann::json::object()}});

        const std::string ktxWriter = getKtxWriter();
        const TextureCache cache{.folder = out / ".cache", .options = hashOptions(options, ktxWriter)};
        const CacheKey environmentOptions = hashEnvironmentOptions(ktxWriter);
        nlohmann::json assets = nlohmann::json::object();
        std::set<std::string> depfileInputs;
        std::set<std::string> outputs;
        bool ok = true;
        // A job that fails keeps its last good output and entry, whose old hash makes the next run try again.
        auto fail = [&](const CookJob &job)
        {
            ++stats.failed;
            ok = false;
            if (previous["assets"].contains(job.source))
                assets[job.source] = previous["assets"][job.source];
        };
        for (const CookJob &job : jobs)
            outputs.insert(job.cooked);
        for (CookJob &job : jobs)
        {
            const auto jobStart = std::chrono::steady_clock::now();
            const std::filesystem::path sourcePath = root / toPath(job.source);
            job.inputs = {job.source};
            std::vector<std::filesystem::path> files;
            if (job.model && lowerExtension(sourcePath) != ".obj" && !getGltfFiles(sourcePath, files))
            {
                spdlog::error("rasm-cook: can't read {}.", job.source);
                fail(job);
                continue;
            }
            for (const std::filesystem::path &file : files)
                job.inputs.push_back(toGeneric(file.lexically_relative(root)));
            std::sort(job.inputs.begin() + 1, job.inputs.end());
            job.inputs.erase(std::unique(job.inputs.begin() + 1, job.inputs.end()), job.inputs.end());
            for (const std::string &input : job.inputs)
                depfileInputs.insert(pathToUtf8(root / toPath(input)));
            if (!hashJob(root, job, cache.options, environmentOptions))
            {
                fail(job);
                continue;
            }

            const std::string hash = toHex(job.hash);
            nlohmann::json entry = {{"cooked", job.cooked}, {"hash", hash}, {"inputs", job.inputs}};
            if (job.environment)
                entry["kind"] = "environment";
            else if (!job.model)
                entry["slot"] = SLOT_NAMES[static_cast<uint32_t>(job.slot)];
            const nlohmann::json &old = previous["assets"].contains(job.source) ? previous["assets"][job.source] : nlohmann::json();
            std::error_code error;
            if (old.is_object() && old.value("hash", "") == hash && old.value("cooked", "") == job.cooked && std::filesystem::is_regular_file(out / toPath(job.cooked), error))
            {
                ++stats.upToDate;
                assets[job.source] = entry;
                continue;
            }
            const bool cooked = job.environment ? cookEnvironment(root, out, job)
                                : job.model     ? cookModel(root, out, job, options, threads, cache, stats)
                                                : cookTexture(root, out, job, options, threads, cache, stats);
            if (!cooked)
            {
                fail(job);
                continue;
            }
            ++stats.cooked;
            assets[job.source] = entry;
            spdlog::info("rasm-cook: {} -> {} ({:.0f} ms)", job.source, job.cooked, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - jobStart).count());
        }

        // The outputs of inputs that are gone go too, unless an input of this run writes the same file (a.gltf replaced
        // by a.glb); one out folder belongs to one input list.
        for (const auto &[source, entry] : previous["assets"].items())
        {
            if (!assets.contains(source) && entry.is_object() && entry.contains("cooked") && entry["cooked"].is_string() &&
                !outputs.contains(entry["cooked"].get<std::string>()))
            {
                std::error_code error;
                std::filesystem::remove(out / toPath(entry["cooked"].get<std::string>()), error);
            }
        }

        const nlohmann::json manifest = {{"format", "rasm-cook"},
                                         {"version", COOK_VERSION},
                                         {"meshFormat", std::to_string(COOKED_MESH_MAJOR) + "." + std::to_string(COOKED_MESH_MINOR)},
                                         {"layoutKey", getCookedLayoutKey()},
                                         {"textures", TEXTURE_NAMES[static_cast<uint32_t>(options.textures)]},
                                         {"quality", QUALITY_NAMES[static_cast<uint32_t>(options.quality)]},
                                         {"assets", assets}};
        const std::string text = manifest.dump(2) + "\n";
        if (!writeFile(manifestPath, text.data(), text.size()))
        {
            spdlog::error("rasm-cook: can't write {}.", pathToUtf8(manifestPath));
            return false;
        }
        if (!options.depfile.empty())
            writeDepfile(options.depfile, manifestPath, std::vector<std::string>(depfileInputs.begin(), depfileInputs.end()));
        spdlog::info("rasm-cook: {} cooked, {} up to date, {} failed; {} textures encoded, {} from the cache ({:.1f} s).", stats.cooked, stats.upToDate, stats.failed,
                     stats.texturesEncoded, stats.texturesReused, std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
        return ok;
    }
}
