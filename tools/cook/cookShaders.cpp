#include "cookShaders.h"

#include "cook.h"
#include "core/cacheFile.h"
#include "platform/paths.h"
#include "renderer/pipelineWarmup.h"
#include "renderer/shaderCompiler.h"
#include "renderer/shaderPack.h"
#include "rhi/device.h"

#include "spdlog/sinks/ringbuffer_sink.h"
#include "spdlog/spdlog.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <sstream>
#include <string>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <vector>

namespace rasm
{
    namespace
    {
        // The bytes as they are; the key leaves out carriage returns, so an application may read the file in text mode.
        bool readText(const std::filesystem::path &path, std::string &text)
        {
            std::ifstream file(path, std::ios::binary);
            if (!file)
                return false;
            text.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
            return true;
        }

        // Every file a shader can read: the passes, which the renderer reads as sources, and lib/, which they include.
        void addShaderFiles(const std::filesystem::path &shaderDir, std::vector<std::string> &files)
        {
            for (const char *folder : {"lib", "passes"})
            {
                std::error_code error;
                for (auto it = std::filesystem::recursive_directory_iterator(shaderDir / folder, error); !error && it != std::filesystem::recursive_directory_iterator();
                     it.increment(error))
                {
                    std::error_code fileError;
                    if (it->is_regular_file(fileError))
                        files.push_back(pathToUtf8(it->path()));
                }
            }
        }

        bool isStage(const std::string &stage)
        {
            return stage == "vert" || stage == "frag" || stage == "comp" || stage == "task" || stage == "mesh";
        }

        // A variant's #define lines (getShaderVariant puts them first), on one line, for the WGSL check's report.
        std::string getDefines(const std::string &source)
        {
            std::string defines;
            size_t start = 0;
            while (source.compare(start, 8, "#define ") == 0)
            {
                const size_t end = std::min(source.find('\n', start), source.size());
                defines += (defines.empty() ? "" : " ") + source.substr(start + 8, end - start - 8);
                start = end + 1;
            }
            return defines;
        }

        // The first error a step logged, on one line, for the WGSL check's report.
        std::string firstError(spdlog::sinks::ringbuffer_sink_mt &sink)
        {
            for (const spdlog::details::log_msg_buffer &message : sink.last_raw())
            {
                if (message.level >= spdlog::level::err)
                {
                    std::string text(message.payload.data(), message.payload.size());
                    std::replace(text.begin(), text.end(), '\n', ' ');
                    std::replace(text.begin(), text.end(), '\t', ' ');
                    return text;
                }
            }
            return {};
        }
    }

    // A line is "<name> <stage> <entry point> <file>": the name the application gives createPipeline,
    // createComputePipeline or createShader, the stage (vert, frag, comp, task or mesh), the entry point (createPipeline's
    // are vertMain and fragMain), and the file whose bytes are the source (the rest of the line, so it may hold spaces).
    // Empty lines and lines that start with # are skipped.
    bool parseShaderList(const std::string &text, std::vector<ShaderListEntry> &entries, std::string &error)
    {
        std::istringstream lines(text);
        std::string line;
        uint32_t number = 0;
        while (std::getline(lines, line))
        {
            ++number;
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            const size_t first = line.find_first_not_of(" \t");
            if (first == std::string::npos || line[first] == '#')
                continue;
            std::istringstream words(line);
            ShaderListEntry entry;
            words >> entry.name >> entry.stage >> entry.entryPoint;
            std::getline(words, entry.file);
            const size_t fileStart = entry.file.find_first_not_of(" \t");
            entry.file = fileStart == std::string::npos ? std::string() : entry.file.substr(fileStart);
            if (entry.file.empty() || !isStage(entry.stage))
            {
                error = "line " + std::to_string(number) + ": expected <name> <vert|frag|comp|task|mesh> <entry point> <file>";
                return false;
            }
            entries.push_back(entry);
        }
        return true;
    }

    // The keys are the renderer's (ShaderCompiler::getKey), so a shader is found at run time exactly when its source,
    // variant, entry point and lib/ files are the ones cooked; a pack-only renderer finds it by its variant key (name,
    // entry point and defines), which must name one shader. A shader the pack at out already holds, cooked by the same
    // compiler with the same options (getCompilerVersion), is kept as it is; when nothing changed the pack is not written
    // again.
    bool cookShaders(const ShaderCookOptions &options, ShaderCookStats &stats)
    {
        const auto start = std::chrono::steady_clock::now();
        if (options.shaderDir.empty() || options.out.empty())
        {
            spdlog::error("rasm-cook shaders: needs --shaders and --out.");
            return false;
        }
        // Without Slang there is no compiler to cook with, and no compiler version to keep a pack's shaders by.
        if (!ShaderCompiler::hasSlang())
        {
            spdlog::error("rasm-cook shaders: this rasm-cook was built without Slang (RASM_SLANG off): cook the pack with a RASM built with it.");
            return false;
        }
        const std::filesystem::path shaderDir = pathFromUtf8(options.shaderDir);
        const std::filesystem::path out = pathFromUtf8(options.out);
        const uint32_t threads = options.threads > 0 ? options.threads : std::max(1u, std::thread::hardware_concurrency());
        ShaderCompiler compiler;
        if (!compiler.initialize(options.target, options.shaderDir, "", threads))
            return false;

        std::vector<ShaderCompiler::Request> requests;
        listPackShaders(options.shaderDir, false, requests);
        std::vector<std::string> inputs;
        addShaderFiles(shaderDir, inputs);
        if (!options.list.empty())
        {
            const std::filesystem::path listPath = pathFromUtf8(options.list);
            std::string text;
            std::string error;
            std::vector<ShaderListEntry> entries;
            if (!readText(listPath, text) || !parseShaderList(text, entries, error))
            {
                spdlog::error("rasm-cook shaders: {}: {}", options.list, error.empty() ? "can't read it" : error);
                return false;
            }
            inputs.push_back(pathToUtf8(listPath));
            for (const ShaderListEntry &entry : entries)
            {
                const std::filesystem::path file = listPath.parent_path() / pathFromUtf8(entry.file);
                ShaderCompiler::Request &request = requests.emplace_back();
                if (!readText(file, request.source))
                {
                    spdlog::error("rasm-cook shaders: {}: can't read {}.", options.list, pathToUtf8(file));
                    return false;
                }
                request.outputPath = entry.name + "." + entry.stage + ".slang";
                request.entryPoint = entry.entryPoint;
                inputs.push_back(pathToUtf8(file));
            }
        }
        // Recorded shaders come last: one with the variant of a shader listed before it (an engine shader whose source
        // changed since the run that recorded it) is left out.
        const size_t recordedStart = requests.size();
        if (!options.record.empty())
        {
            std::vector<ShaderCompiler::Request> recorded;
            std::string error;
            if (!readShaderRecord(pathFromUtf8(options.record), recorded, error))
            {
                spdlog::error("rasm-cook shaders: {}: {}", options.record, error);
                return false;
            }
            requests.insert(requests.end(), recorded.begin(), recorded.end());
            inputs.push_back(options.record);
        }

        // A request listed twice (a variant the warm-up lists for several kinds of target) is one shader.
        std::vector<PackedShader> shaders;
        std::vector<ShaderCompiler::Request> missing;
        std::vector<size_t> missingShaders;
        const std::string engine = ShaderCompiler::getEngineVersion();
        bool ok = true;
        {
            std::unordered_map<std::string, size_t> seen;
            std::unordered_map<std::string, size_t> variants;
            std::unordered_map<std::string, size_t> previousIndex;
            std::vector<PackedShader> previous;
            ShaderPack pack;
            std::error_code error;
            std::string packError;
            const std::string compilerVersion = ShaderCompiler::getCompilerVersion(options.target);
            bool sameEngine = true;
            uint32_t shardSlot = 0;
            if (std::filesystem::exists(out, error) && pack.open(out, packError) && pack.getTarget() == options.target && pack.getCompiler() == compilerVersion && pack.readAll(previous))
                sameEngine = pack.getEngine() == engine;
            else
                previous.clear(); // a pack read only in part keeps none of its shaders
            const size_t outShaders = previous.size();
            bool fromOtherPack = false;
            // The --from packs' shaders are kept the same way, so a pack of the shards' shaders compiles none.
            for (const std::string &from : options.from)
            {
                ShaderPack fromPack;
                std::vector<PackedShader> fromShaders;
                packError.clear();
                if (!fromPack.open(pathFromUtf8(from), packError) || fromPack.getTarget() != options.target || fromPack.getCompiler() != compilerVersion ||
                    fromPack.getEngine() != engine || !fromPack.readAll(fromShaders))
                {
                    spdlog::warn("rasm-cook shaders: --from {}: not a pack of this RASM, target and compiler{}; its shaders are compiled again.", from,
                                 packError.empty() ? "" : " (" + packError + ")");
                    continue;
                }
                std::move(fromShaders.begin(), fromShaders.end(), std::back_inserter(previous));
            }
            for (size_t i = 0; i < previous.size(); ++i)
                previousIndex.emplace(toHex(previous[i].key), i);
            for (size_t i = 0; i < requests.size(); ++i)
            {
                const ShaderCompiler::Request &request = requests[i];
                const CacheKey key = compiler.getKey(request.source, request.outputPath, request.entryPoint);
                if (!seen.emplace(toHex(key), shaders.size()).second)
                    continue;
                const CacheKey variantKey = compiler.getVariantKey(request.source, request.outputPath, request.entryPoint);
                if (!variants.emplace(toHex(variantKey), shaders.size()).second)
                {
                    if (i >= recordedStart)
                        spdlog::warn("rasm-cook shaders: {}: '{}' (entry point {}) has the name, entry point and defines of a shader listed before it, which is "
                                     "packed instead.",
                                     options.record, request.outputPath, request.entryPoint);
                    else
                    {
                        spdlog::error("rasm-cook shaders: '{}' (entry point {}) has two sources with the same defines: a pack-only renderer could not tell them "
                                      "apart. Give one another name.",
                                      request.outputPath, request.entryPoint);
                        ok = false;
                    }
                    continue;
                }
                // A shard cooks every shardCount-th shader, so processes can share the work (tools/dxil_check.py).
                if (options.shardCount > 1 && shardSlot++ % options.shardCount != options.shardIndex)
                    continue;
                PackedShader &shader = shaders.emplace_back();
                shader.key = key;
                shader.variantKey = variantKey;
                shader.name = request.outputPath;
                shader.entryPoint = request.entryPoint;
                const auto found = previousIndex.find(toHex(key));
                if (found != previousIndex.end())
                {
                    shader.shader = std::move(previous[found->second].shader);
                    fromOtherPack = fromOtherPack || found->second >= outShaders;
                    ++stats.reused;
                }
                else
                {
                    missing.push_back(request);
                    missingShaders.push_back(shaders.size() - 1);
                }
            }
            // A shard with no shader still writes its (empty) pack, so the build sees its output and the merge reads it.
            stats.written = !missing.empty() || outShaders != shaders.size() || !sameEngine || fromOtherPack || !std::filesystem::exists(out, error);
        }

        if (ok && !missing.empty())
        {
            std::vector<CachedShader> compiled(missing.size());
            const std::unique_ptr<bool[]> packable = std::make_unique<bool[]>(missing.size());
            ok = compiler.compileShaders(missing.data(), static_cast<uint32_t>(missing.size()), compiled.data(), packable.get());
            for (size_t i = 0; i < missing.size(); ++i)
            {
                if (!packable[i])
                {
                    spdlog::error("rasm-cook shaders: '{}' includes a file outside {}/lib, which a pack's key does not cover; it cannot be packed.", missing[i].outputPath,
                                  options.shaderDir);
                    ok = false;
                }
                shaders[missingShaders[i]].shader = std::move(compiled[i]);
            }
            stats.compiled = static_cast<uint32_t>(missing.size());
        }
        compiler.shutdown();
        if (!ok)
        {
            spdlog::error("rasm-cook shaders: {} not written.", options.out);
            return false;
        }

        stats.shaders = static_cast<uint32_t>(shaders.size());
        std::error_code error;
        if (stats.written && !writeShaderPack(out, options.target, ShaderCompiler::getCompilerVersion(options.target), engine, shaders))
            return false;
        // Up to date, but newer than its inputs, so a build does not run the cook again.
        if (!stats.written)
            std::filesystem::last_write_time(out, std::filesystem::file_time_type::clock::now(), error);
        if (!options.depfile.empty() && !writeDepfile(options.depfile, out, inputs))
            return false;
        spdlog::info("rasm-cook shaders: {}: {} shaders, {} compiled, {} kept{} ({:.1f} s).", options.out, stats.shaders, stats.compiled, stats.reused,
                     stats.written ? "" : ", up to date", std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
        return true;
    }

    // Every shader of the warm-up list compiled to WGSL (phase 6, PR 9's spike) or MSL (PR 13's): Slang, the C++ structs
    // against Slang's layout of the target, and the backend's own compiler through a headless device (Dawn's Tint in a
    // build with RASM_WEBGPU, Metal's in one with RASM_METAL), each shader on its own, so one failure stops nothing.
    // options.out gets a line per shader: name, entry point, defines, then slang, structs and the backend's compiler as
    // ok, failed or skipped, and the first error. No pack is written: the device compiles the text at run time.
    bool checkTextShaders(const ShaderCookOptions &options, ShaderCookStats &stats)
    {
        const bool msl = options.target == ShaderCompiler::Target::MSL;
        const char *target = msl ? "msl" : "wgsl";
        if (!ShaderCompiler::hasSlang())
        {
            spdlog::error("rasm-cook shaders --target {}: this rasm-cook was built without Slang (RASM_SLANG off).", target);
            return false;
        }
        std::vector<ShaderCompiler::Request> requests;
        listPackShaders(options.shaderDir, !msl, requests);
        ShaderCompiler compiler;
        if (!compiler.initialize(options.target, options.shaderDir, "", 0))
            return false;
        std::unique_ptr<rhi::Device> device;
        bool built = false;
#if defined(RASM_METAL)
        if (msl)
        {
            built = true;
            device = rhi::createDevice(Backend::METAL, {.appName = "rasm-cook"});
        }
#endif
#if defined(RASM_WEBGPU)
        if (!msl)
        {
            built = true;
            device = rhi::createDevice(Backend::WEBGPU, {.appName = "rasm-cook"});
        }
#endif
        // A device this build has but could not make is an error: the check would pass with nothing checked.
        if (built && !device)
            return false;
        if (!built)
            spdlog::warn("rasm-cook shaders --target {}: no {} device (a build with {}), so only Slang checks the shaders.", target, msl ? "Metal" : "WebGPU",
                         msl ? "RASM_METAL" : "RASM_WEBGPU");
        std::ofstream report(pathFromUtf8(options.out), std::ios::binary);
        if (!report)
        {
            spdlog::error("rasm-cook shaders --target {}: can't write {}.", target, options.out);
            return false;
        }
        std::unordered_map<std::string, size_t> seen;
        uint32_t shardSlot = 0;
        uint32_t passed = 0;
        for (const ShaderCompiler::Request &request : requests)
        {
            const CacheKey key = compiler.getKey(request.source, request.outputPath, request.entryPoint);
            if (!seen.emplace(toHex(key), seen.size()).second)
                continue;
            if (options.shardCount > 1 && shardSlot++ % options.shardCount != options.shardIndex)
                continue;
            const std::string defines = getDefines(request.source);
            // WebGPU has no task or mesh shaders: their entry points are left out of WGSL modules (RASM_WGSL).
            if (!msl && (request.outputPath.find(".task.") != std::string::npos || request.outputPath.find(".mesh.") != std::string::npos))
            {
                report << request.outputPath << '\t' << request.entryPoint << '\t' << defines << "\tskipped\tskipped\tskipped\tno task or mesh shaders on WebGPU\n";
                continue;
            }
            ++stats.shaders;

            // Each step's log goes to a sink of its own as well, which gives the report its first error.
            auto slangLog = std::make_shared<spdlog::sinks::ringbuffer_sink_mt>(64);
            spdlog::default_logger()->sinks().push_back(slangLog);
            CachedShader shader;
            bool packable = true;
            const bool structsMatch = compiler.compileShaders(&request, 1, &shader, &packable);
            spdlog::default_logger()->sinks().pop_back();
            const bool compiled = !shader.code.empty();
            std::string error = firstError(*slangLog);

            const char *backend = "skipped";
            if (compiled && device)
            {
                auto backendLog = std::make_shared<spdlog::sinks::ringbuffer_sink_mt>(64);
                spdlog::default_logger()->sinks().push_back(backendLog);
                rhi::Shader *module = device->createShader({.name = request.outputPath, .entryPoint = request.entryPoint, .code = shader.code});
                spdlog::default_logger()->sinks().pop_back();
                backend = module != nullptr ? "ok" : "failed";
                if (module != nullptr)
                    device->destroyShader(module);
                else
                    error = firstError(*backendLog);
            }
            const bool ok = compiled && structsMatch && std::strcmp(backend, "ok") == 0;
            passed += ok ? 1 : 0;
            report << request.outputPath << '\t' << request.entryPoint << '\t' << defines << '\t' << (compiled ? "ok" : "failed") << '\t'
                   << (!compiled ? "skipped" : structsMatch ? "ok"
                                                            : "differ")
                   << '\t' << backend << '\t' << error << '\n';
        }
        stats.compiled = passed;
        spdlog::info("rasm-cook shaders --target {}: {} of {} shaders compile to {} that {} takes, their structs as C++'s; report in {}.", target, passed, stats.shaders,
                     msl ? "MSL" : "WGSL", msl ? "Metal" : "Tint", options.out);
        return static_cast<bool>(report);
    }
}
