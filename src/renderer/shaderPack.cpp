#include "renderer/shaderPack.h"

#include "platform/paths.h"
#include "renderer/shaderCache.h"

#include "spdlog/spdlog.h"
#include "tracy/Tracy.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <numeric>
#include <system_error>
#include <utility>

namespace rasm
{
    namespace
    {
        constexpr uint32_t SHADER_PACK_MAGIC = 0x4b415052;   // "RPAK"
        constexpr uint32_t SHADER_RECORD_MAGIC = 0x43455252; // "RREC"
        constexpr uint32_t SHADER_RECORD_VERSION = 1;
        // The magic, the version, the target and the index's size.
        constexpr size_t PACK_HEADER_BYTES = 20;
    }

    namespace
    {
        bool keyLess(const CacheKey &a, const CacheKey &b)
        {
            return a.high != b.high ? a.high < b.high : a.low < b.low;
        }

        bool readBytes(std::ifstream &file, uint64_t offset, uint64_t size, std::vector<uint8_t> &bytes)
        {
            bytes.resize(size);
            file.seekg(static_cast<std::streamoff>(offset));
            file.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(size));
            return static_cast<uint64_t>(file.gcount()) == size;
        }
    }

    // A pack is the magic, the version, the target of its code (ShaderCompiler::Target), the index's size, the index and its
    // checksum, then each shader's bytes as a shader cache entry holds them. The index: the compiler that made it, the RASM that cooked it (getEngineVersion), the struct
    // layouts of each push constant struct (a cache entry with no code), then each shader's key, variant key, module
    // name, entry point, and its bytes' offset (from the first shader's), size and checksum, in key order. Only the index
    // is read here; a shader is read when it is found.
    bool ShaderPack::open(const std::filesystem::path &file, std::string &error)
    {
        ZoneScoped;

        path = file;
        compiler.clear();
        engine.clear();
        layouts.clear();
        entries.clear();
        variants.clear();
        std::ifstream stream(file, std::ios::binary);
        std::vector<uint8_t> header;
        if (!stream || !readBytes(stream, 0, PACK_HEADER_BYTES, header))
        {
            error = "it cannot be read";
            return false;
        }
        ByteReader reader = {.data = header.data(), .size = header.size()};
        const uint32_t magic = reader.getNumber();
        const uint32_t version = reader.getNumber();
        const uint32_t packTarget = reader.getNumber();
        const uint64_t indexSize = reader.getNumber64();
        if (magic != SHADER_PACK_MAGIC)
        {
            error = "it is not a shader pack";
            return false;
        }
        if (version != SHADER_PACK_VERSION)
        {
            error = "its version is " + std::to_string(version) + ", this RASM's " + std::to_string(SHADER_PACK_VERSION) + ": cook it again";
            return false;
        }
        target = static_cast<ShaderCompiler::Target>(packTarget);
        std::vector<uint8_t> index;
        if (indexSize > (64ull << 20) || !readBytes(stream, PACK_HEADER_BYTES, indexSize + sizeof(uint64_t), index))
        {
            error = "it is damaged";
            return false;
        }
        uint64_t storedChecksum = 0;
        std::memcpy(&storedChecksum, index.data() + indexSize, sizeof(storedChecksum));
        if (checksum(index.data(), indexSize) != storedChecksum)
        {
            error = "it is damaged";
            return false;
        }

        const uint64_t shadersStart = PACK_HEADER_BYTES + indexSize + sizeof(uint64_t);
        reader = {.data = index.data(), .size = static_cast<size_t>(indexSize)};
        compiler = reader.getString();
        engine = reader.getString();
        layouts.resize(reader.getCount(12));
        // A layout record has no code, which decodeCachedShader calls a failure; the reader says whether it was read.
        for (CachedShader &layout : layouts)
            decodeCachedShader(reader, layout);
        entries.resize(reader.getCount(64));
        for (Entry &entry : entries)
        {
            entry.key.high = reader.getNumber64();
            entry.key.low = reader.getNumber64();
            entry.variantKey.high = reader.getNumber64();
            entry.variantKey.low = reader.getNumber64();
            entry.name = reader.getString();
            entry.entryPoint = reader.getString();
            entry.offset = shadersStart + reader.getNumber64();
            entry.size = reader.getNumber64();
            entry.checksum = reader.getNumber64();
        }
        if (reader.failed || reader.position != indexSize || !std::is_sorted(entries.begin(), entries.end(), [](const Entry &a, const Entry &b)
                                                                             { return keyLess(a.key, b.key); }))
        {
            error = "it is damaged";
            entries.clear();
            return false;
        }
        variants.resize(entries.size());
        std::iota(variants.begin(), variants.end(), 0u);
        std::sort(variants.begin(), variants.end(), [this](uint32_t a, uint32_t b)
                  { return keyLess(entries[a].variantKey, entries[b].variantKey); });
        return true;
    }

    bool ShaderPack::readEntry(const Entry &entry, CachedShader &shader) const
    {
        std::ifstream stream(path, std::ios::binary);
        std::vector<uint8_t> bytes;
        if (!stream || !readBytes(stream, entry.offset, entry.size, bytes) || checksum(bytes.data(), bytes.size()) != entry.checksum)
        {
            spdlog::error("The shader pack {} is damaged at '{}'.", pathToUtf8(path), entry.name);
            return false;
        }
        ByteReader reader = {.data = bytes.data(), .size = bytes.size()};
        return decodeCachedShader(reader, shader) && reader.position == bytes.size();
    }

    bool ShaderPack::contains(const CacheKey &key) const
    {
        const auto found = std::lower_bound(entries.begin(), entries.end(), key, [](const Entry &entry, const CacheKey &value)
                                            { return keyLess(entry.key, value); });
        return found != entries.end() && found->key == key;
    }

    // Thread-safe: the index does not change once open, and each read opens the file.
    bool ShaderPack::find(const CacheKey &key, CachedShader &shader) const
    {
        ZoneScoped;

        const auto found = std::lower_bound(entries.begin(), entries.end(), key, [](const Entry &entry, const CacheKey &value)
                                            { return keyLess(entry.key, value); });
        return found != entries.end() && found->key == key && readEntry(*found, shader);
    }

    bool ShaderPack::findVariant(const CacheKey &variantKey, CachedShader &shader) const
    {
        ZoneScoped;

        const auto found = std::lower_bound(variants.begin(), variants.end(), variantKey, [this](uint32_t entry, const CacheKey &value)
                                            { return keyLess(entries[entry].variantKey, value); });
        return found != variants.end() && entries[*found].variantKey == variantKey && readEntry(entries[*found], shader);
    }

    bool ShaderPack::readAll(std::vector<PackedShader> &shaders) const
    {
        shaders.clear();
        shaders.reserve(entries.size());
        for (const Entry &entry : entries)
        {
            PackedShader &packed = shaders.emplace_back();
            packed.key = entry.key;
            packed.variantKey = entry.variantKey;
            packed.name = entry.name;
            packed.entryPoint = entry.entryPoint;
            if (!readEntry(entry, packed.shader))
                return false;
        }
        return true;
    }

    uint32_t ShaderPack::getCount() const
    {
        return static_cast<uint32_t>(entries.size());
    }

    ShaderCompiler::Target ShaderPack::getTarget() const
    {
        return target;
    }

    const std::string &ShaderPack::getCompiler() const
    {
        return compiler;
    }

    const std::string &ShaderPack::getEngine() const
    {
        return engine;
    }

    const std::vector<CachedShader> &ShaderPack::getLayouts() const
    {
        return layouts;
    }

    // In key order, with the structs of each in name order (encodeCachedShader), so the same shaders give the same bytes.
    // Written beside the file and renamed over it, so a reader never sees half a pack.
    bool writeShaderPack(const std::filesystem::path &file, ShaderCompiler::Target target, const std::string &compiler, const std::string &engine, std::vector<PackedShader> &shaders)
    {
        ZoneScoped;

        std::sort(shaders.begin(), shaders.end(), [](const PackedShader &a, const PackedShader &b)
                  { return keyLess(a.key, b.key); });
        std::vector<ByteWriter> payloads(shaders.size());
        // The layouts a pack-only renderer checks at startup, merged per push constant struct.
        std::map<std::string, CachedShader> layouts;
        for (const PackedShader &shader : shaders)
        {
            CachedShader &merged = layouts[shader.shader.pushConstants];
            merged.pushConstants = shader.shader.pushConstants;
            merged.layouts.insert(shader.shader.layouts.begin(), shader.shader.layouts.end());
        }
        ByteWriter index;
        index.putString(compiler);
        index.putString(engine);
        index.putNumber(static_cast<uint32_t>(layouts.size()));
        for (const auto &[name, layout] : layouts)
            encodeCachedShader(layout, index);
        index.putNumber(static_cast<uint32_t>(shaders.size()));
        // Equal shaders are stored once: a define that only changes the pixel shader leaves its vertex shader the same.
        std::map<uint64_t, std::pair<size_t, uint64_t>> stored; // by checksum: the first shader with it, and its offset
        uint64_t end = 0;
        for (size_t i = 0; i < shaders.size(); ++i)
        {
            encodeCachedShader(shaders[i].shader, payloads[i]);
            std::vector<uint8_t> &bytes = payloads[i].bytes;
            const uint64_t sum = checksum(bytes.data(), bytes.size());
            const auto [first, isNew] = stored.insert({sum, {i, end}});
            const bool repeated = !isNew && payloads[first->second.first].bytes == bytes;
            index.putNumber64(shaders[i].key.high);
            index.putNumber64(shaders[i].key.low);
            index.putNumber64(shaders[i].variantKey.high);
            index.putNumber64(shaders[i].variantKey.low);
            index.putString(shaders[i].name);
            index.putString(shaders[i].entryPoint);
            index.putNumber64(repeated ? first->second.second : end);
            index.putNumber64(bytes.size());
            index.putNumber64(sum);
            if (repeated)
                bytes.clear();
            end += bytes.size();
        }
        ByteWriter header;
        header.putNumber(SHADER_PACK_MAGIC);
        header.putNumber(SHADER_PACK_VERSION);
        header.putNumber(static_cast<uint32_t>(target));
        header.putNumber64(index.bytes.size());
        index.putNumber64(checksum(index.bytes.data(), index.bytes.size()));

        std::error_code error;
        std::filesystem::create_directories(file.parent_path(), error);
        std::filesystem::path temporary = file;
        temporary += ".tmp";
        {
            std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
            stream.write(reinterpret_cast<const char *>(header.bytes.data()), static_cast<std::streamsize>(header.bytes.size()));
            stream.write(reinterpret_cast<const char *>(index.bytes.data()), static_cast<std::streamsize>(index.bytes.size()));
            for (const ByteWriter &payload : payloads)
                stream.write(reinterpret_cast<const char *>(payload.bytes.data()), static_cast<std::streamsize>(payload.bytes.size()));
            if (!stream)
            {
                spdlog::error("Cannot write the shader pack {}.", pathToUtf8(temporary));
                stream.close();
                std::filesystem::remove(temporary, error);
                return false;
            }
        }
        std::filesystem::rename(temporary, file, error);
        if (error)
        {
            spdlog::error("Cannot write the shader pack {}: {}.", pathToUtf8(file), error.message());
            std::filesystem::remove(temporary, error);
            return false;
        }
        return true;
    }

    // A shader record (RendererConfig::shaderRecord): the magic, the version, then each request's module name, entry
    // point and source, for rasm-cook shaders --record.
    bool readShaderRecord(const std::filesystem::path &file, std::vector<ShaderCompiler::Request> &requests, std::string &error)
    {
        requests.clear();
        std::ifstream stream(file, std::ios::binary);
        if (!stream)
        {
            error = "it cannot be read";
            return false;
        }
        const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
        ByteReader reader = {.data = bytes.data(), .size = bytes.size()};
        if (reader.getNumber() != SHADER_RECORD_MAGIC || reader.getNumber() != SHADER_RECORD_VERSION)
        {
            error = "it is not a shader record of this RASM";
            return false;
        }
        requests.resize(reader.getCount(12));
        for (ShaderCompiler::Request &request : requests)
        {
            request.outputPath = reader.getString();
            request.entryPoint = reader.getString();
            request.source = reader.getString();
        }
        if (reader.failed || reader.position != bytes.size())
        {
            error = "it is damaged";
            requests.clear();
            return false;
        }
        return true;
    }

    // Written beside the file and renamed over it, like a pack.
    bool writeShaderRecord(const std::filesystem::path &file, const ShaderCompiler::Request *requests, uint32_t count)
    {
        ByteWriter writer;
        writer.putNumber(SHADER_RECORD_MAGIC);
        writer.putNumber(SHADER_RECORD_VERSION);
        writer.putNumber(count);
        for (uint32_t i = 0; i < count; ++i)
        {
            writer.putString(requests[i].outputPath);
            writer.putString(requests[i].entryPoint);
            writer.putString(requests[i].source);
        }
        std::error_code error;
        if (file.has_parent_path())
            std::filesystem::create_directories(file.parent_path(), error);
        std::filesystem::path temporary = file;
        temporary += ".tmp";
        {
            std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
            stream.write(reinterpret_cast<const char *>(writer.bytes.data()), static_cast<std::streamsize>(writer.bytes.size()));
            if (!stream)
            {
                spdlog::error("Cannot write the shader record {}.", pathToUtf8(temporary));
                stream.close();
                std::filesystem::remove(temporary, error);
                return false;
            }
        }
        std::filesystem::rename(temporary, file, error);
        if (error)
        {
            spdlog::error("Cannot write the shader record {}: {}.", pathToUtf8(file), error.message());
            std::filesystem::remove(temporary, error);
            return false;
        }
        return true;
    }
}
