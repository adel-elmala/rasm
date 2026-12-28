#include "renderer/slangCompiler.h"
#include "renderer/wgslPrune.h"

#include "platform/paths.h"

#include "slang-com-helper.h"

#include "spdlog/spdlog.h"
#include "tracy/Tracy.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace rasm
{
    namespace
    {
        constexpr uint32_t SESSION_OPTION_COUNT = 3;
        // The path a module is loaded under, for the diagnostics: no file is read or written there.
        constexpr const char *BUILD_PATH = "./build/shaders/";
        constexpr const char *SPIRV_PROFILE = "spirv_1_4";
        // DXIL: shader model 6.6 for ResourceDescriptorHeap and 64-bit atomics on raw buffers. RASM_DXIL picks gpuPtr.slang's
        // forms for it.
        constexpr const char *DXIL_PROFILE = "sm_6_6";
        constexpr const char *DXIL_DEFINE = "RASM_DXIL";
        // WGSL (WebGPU): RASM_WGSL picks gpuPtr.slang's forms for it.
        constexpr const char *WGSL_DEFINE = "RASM_WGSL";
        // MSL (Metal): RASM_METAL picks gpuPtr.slang's forms for it. The Metal framework compiles the MSL text at run time.
        constexpr const char *METAL_DEFINE = "RASM_METAL";
        // Slang 2026.7 loads a whole float array field from words as one as_type of one word, which Apple's compiler
        // refuses: finishMsl writes the loads out.
        constexpr const char *MSL_ARRAY_LOAD = "as_type<array<float";
        constexpr const char *MSL_ARRAY_LOAD_END = ")>>2])";
        constexpr const char *MSL_USER_NAME = "[[user("; // a varying's name, which joins two stages
        constexpr const char *MSL_THREADGROUP = "// rasm threadgroup ";
        constexpr const char *MSL_FINISH_VERSION = "finishMsl 5"; // a change to the MSL finishing rules below changes it, so cached MSL is made again; see WGSL_PRUNE_VERSION for packs
        // WGSL has no push constants: Slang 2026.2 lowers [[vk::push_constant]] to a uniform with no binding, which Tint
        // refuses, so the compiler gives it the one the WebGPU device binds the push constants' uniform ring at.
        constexpr const char *WGSL_UNIFORM = "var<uniform>";
        constexpr const char *WGSL_PUSH_CONSTANTS = "@binding(0) @group(0) ";
        // A texture sample's derivatives in control flow that WGSL cannot prove uniform (a material's texture, picked in a
        // switch around the sample) are as defined as on SPIR-V and DXIL: the same rule, no error (gpuPtr.slang).
        constexpr const char *WGSL_DIAGNOSTICS = "diagnostic(off, derivative_uniformity); ";
        // A render pipeline's stages see the storage pools read-only (a vertex shader may have no read-write buffer).
        constexpr const char *WGSL_READ_WRITE_POOL = "var<storage, read_write> gPool";
        constexpr const char *WGSL_READ_ONLY_POOL = "var<storage, read> gPool";
        constexpr const char *WGSL_INTERPOLATE = "@interpolate(";
        // A change to the rules of wgslPrune.h changes it, so cached WGSL is made again. A pack's key leaves the compiler out: a
        // change here, in finishWgsl, finishMsl or bindPushConstants that old code cannot run with also raises
        // SHADER_CACHE_KEY_VERSION (shaderCompiler.cpp), so packs already shipped are refused.
        constexpr const char *WGSL_PRUNE_VERSION = "pruneWgsl 6";
        constexpr const char *SPIRV_CAPABILITIES[] = {"spvImageGatherExtended", "spvDemoteToHelperInvocation", "spvShaderNonUniformEXT", "SPV_KHR_non_semantic_info", "SPV_GOOGLE_user_type",
                                                      "spvDerivativeControl", "spvImageQuery", "spvSparseResidency", "spvMinLod", "spvFragmentFullyCoveredEXT"};
    }

    namespace
    {
        // The push constants' declaration: a line "var<uniform> <name> : <struct>_<layout>;" of the push constants'
        // struct (Slang names the WGSL struct after it) with no binding, which Slang puts at a line's start. Any other
        // uniform keeps its own binding, or Tint names it.
        void bindPushConstants(std::vector<uint8_t> &code, const std::string &pushConstants)
        {
            if (pushConstants.empty())
                return;
            std::string text(code.begin(), code.end());
            size_t line = 0;
            while (line < text.size())
            {
                const size_t end = std::min(text.find('\n', line), text.size());
                if (text.compare(line, std::strlen(WGSL_UNIFORM), WGSL_UNIFORM) == 0 && text.find(": " + pushConstants + "_", line) < end)
                {
                    text.insert(line, WGSL_PUSH_CONSTANTS);
                    break;
                }
                line = end + 1;
            }
            code.assign(text.begin(), text.end());
        }

        // The derivatives' diagnostic first, then the pools read-only in a vertex or fragment shader. Slang 2026.2 also
        // copies a varying's @interpolate onto the field of a struct that is no stage's input, where Tint refuses it
        // ("@interpolate can only be used with @location"): a line with no @location loses it. Last, the loads nothing
        // reads go (pruneWgsl), and what is slow and what Safari refuses are written another way (wgslPrune.h).
        void finishWgsl(std::vector<uint8_t> &code, SlangStage stage)
        {
            std::string text = WGSL_DIAGNOSTICS + std::string(code.begin(), code.end());
            if (stage == SLANG_STAGE_VERTEX || stage == SLANG_STAGE_FRAGMENT)
            {
                for (size_t at = text.find(WGSL_READ_WRITE_POOL); at != std::string::npos; at = text.find(WGSL_READ_WRITE_POOL, at))
                    text.replace(at, std::strlen(WGSL_READ_WRITE_POOL), WGSL_READ_ONLY_POOL);
            }
            for (size_t at = text.find(WGSL_INTERPOLATE); at != std::string::npos; at = text.find(WGSL_INTERPOLATE, at))
            {
                const size_t lineStart = text.rfind('\n', at) + 1;
                const size_t lineEnd = std::min(text.find('\n', at), text.size());
                const size_t close = text.find(')', at);
                if (text.substr(lineStart, lineEnd - lineStart).find("@location(") == std::string::npos && close < lineEnd)
                    text.erase(at, close + 1 - at);
                else
                    ++at;
            }
            pruneWgsl(text);
            mergeWgslReads(text);
            simplifyWgslVariables(text);
            unwrapWgslUniformPointers(text);
            code.assign(text.begin(), text.end());
        }

        // "as_type<array<floatK, int(N)>>(words[(offset)>>2])" becomes the array of its N elements, each its K words from
        // offset on, in C++'s scalar layout (the GpuPtr's, gpuPtr.slang). Text of another shape is left as it is.
        void finishMsl(std::vector<uint8_t> &code)
        {
            std::string text(code.begin(), code.end());
            for (size_t at = text.find(MSL_ARRAY_LOAD); at != std::string::npos; at = text.find(MSL_ARRAY_LOAD, at + 1))
            {
                // The type: "array<float" then an optional K of 2 to 4, ", int(", N, ")>".
                const size_t typeStart = at + std::strlen("as_type<");
                size_t cursor = at + std::strlen(MSL_ARRAY_LOAD);
                uint32_t components = 1;
                if (cursor < text.size() && text[cursor] >= '2' && text[cursor] <= '4')
                    components = uint32_t(text[cursor++] - '0');
                if (text.compare(cursor, std::strlen(", int("), ", int(") != 0)
                    continue;
                cursor += std::strlen(", int(");
                uint32_t count = 0;
                const size_t countStart = cursor;
                while (cursor < text.size() && text[cursor] >= '0' && text[cursor] <= '9' && cursor - countStart < 6)
                    count = count * 10 + uint32_t(text[cursor++] - '0');
                if (cursor == countStart || text.compare(cursor, std::strlen(")>>("), ")>>(") != 0)
                    continue;
                const size_t typeEnd = cursor + 2;
                const size_t wordsStart = cursor + 4;
                const size_t wordsEnd = text.find("[(", wordsStart);
                if (wordsEnd == std::string::npos || text.find(';', wordsStart) < wordsEnd)
                    continue;
                // The offset is the bracketed expression after "[(": its parentheses are matched, as it may hold loads.
                size_t offsetEnd = wordsEnd + 1;
                for (int depth = 0; offsetEnd < text.size(); ++offsetEnd)
                {
                    depth += text[offsetEnd] == '(' ? 1 : text[offsetEnd] == ')' ? -1
                                                                                 : 0;
                    if (depth == 0)
                        break;
                }
                if (offsetEnd >= text.size() || text.compare(offsetEnd, std::strlen(MSL_ARRAY_LOAD_END), MSL_ARRAY_LOAD_END) != 0)
                    continue;
                const std::string words = text.substr(wordsStart, wordsEnd - wordsStart);
                const std::string offset = text.substr(wordsEnd + 2, offsetEnd - wordsEnd - 2);
                const std::string elementType = components == 1 ? "float" : "float" + std::to_string(components);

                std::string loads = text.substr(typeStart, typeEnd - typeStart) + "{";
                for (uint32_t element = 0; element < count; ++element)
                {
                    loads += element == 0 ? "" : ", ";
                    loads += elementType + "(";
                    for (uint32_t component = 0; component < components; ++component)
                    {
                        const uint32_t byte = (element * components + component) * 4;
                        loads += (component == 0 ? "" : ", ") + std::string("as_type<float>(") + words + "[((" + offset + ") + " + std::to_string(byte) + "U)>>2])";
                    }
                    loads += ")";
                }
                loads += "}";
                text.replace(at, offsetEnd + std::strlen(MSL_ARRAY_LOAD_END) - at, loads);
                at += loads.size() - 1;
            }
            code.assign(text.begin(), text.end());
        }

        // Slang names a mesh shader's output [[user(TEXCOORD1)]] and the same input of the fragment shader
        // [[user(TEXCOORD_1)]] (index 0: TEXCOORD0 and TEXCOORD), so Metal finds no match (D84): a mesh shader's names
        // become the fragment shader's.
        void nameMslMeshOutputs(std::vector<uint8_t> &code, slang::EntryPointReflection *entryPoint)
        {
            if (entryPoint->getStage() != SLANG_STAGE_MESH)
                return;
            std::string text(code.begin(), code.end());
            for (size_t at = text.find(MSL_USER_NAME); at != std::string::npos; at = text.find(MSL_USER_NAME, at + 1))
            {
                const size_t end = text.find(')', at);
                if (end == std::string::npos)
                    break;
                size_t digits = end;
                while (text[digits - 1] >= '0' && text[digits - 1] <= '9')
                    --digits;
                const std::string index = text.substr(digits, end - digits);
                if (!index.empty())
                    text.replace(digits, end - digits, index == "0" ? "" : "_" + index);
            }
            code.assign(text.begin(), text.end());
        }

        // Metal's dispatches and mesh draws take the threads of a group from the host: a compute, task or mesh shader's MSL
        // starts with a line that names them (MSL_THREADGROUP, rhi/metal/metalTypes.h reads it).
        void addMslThreadgroup(std::vector<uint8_t> &code, slang::EntryPointReflection *entryPoint)
        {
            const SlangStage stage = entryPoint->getStage();
            if (stage != SLANG_STAGE_COMPUTE && stage != SLANG_STAGE_AMPLIFICATION && stage != SLANG_STAGE_MESH)
                return;
            SlangUInt sizes[3] = {1, 1, 1};
            entryPoint->getComputeThreadGroupSize(3, sizes);
            const std::string line = std::string(MSL_THREADGROUP) + std::to_string(sizes[0]) + " " + std::to_string(sizes[1]) + " " + std::to_string(sizes[2]) + "\n";
            code.insert(code.begin(), line.begin(), line.end());
        }

        void diagnoseIfNeeded(slang::IBlob *diagnosticsBlob)
        {
            if (diagnosticsBlob != nullptr)
            {
                spdlog::error("Shader compilation diagnostics: {}", (const char *)diagnosticsBlob->getBufferPointer());
            }
        }

        // A vector's or a matrix's scalar type, through its element types.
        FieldType getFieldType(slang::TypeReflection *type)
        {
            while (type && type->getKind() != slang::TypeReflection::Kind::Scalar && type->getElementType())
                type = type->getElementType();
            switch (type ? type->getScalarType() : slang::TypeReflection::ScalarType::None)
            {
            case slang::TypeReflection::ScalarType::Float32:
                return FieldType::FLOAT;
            case slang::TypeReflection::ScalarType::Int32:
                return FieldType::INT;
            case slang::TypeReflection::ScalarType::UInt32:
                return FieldType::UINT;
            case slang::TypeReflection::ScalarType::UInt64:
                return FieldType::UINT64;
            default:
                return FieldType::OTHER;
            }
        }

        std::string getScalarName(FieldType type)
        {
            switch (type)
            {
            case FieldType::FLOAT:
                return "float";
            case FieldType::INT:
                return "int";
            case FieldType::UINT:
                return "uint";
            case FieldType::UINT64:
                return "uint64_t";
            default:
                return "?";
            }
        }

        // DXIL's GpuPtr<T> (gpuPtr.slang): a struct of 64 bits that stands for a pointer to T.
        bool isGpuPtr(slang::TypeLayoutReflection *layout)
        {
            const char *name = layout->getName();
            return layout->getKind() == slang::TypeReflection::Kind::Struct && name && std::strcmp(name, "GpuPtr") == 0;
        }

        // The layout of what a pointer, or DXIL's GpuPtr<T>, points to: T, as a raw buffer's Load<T> reads it.
        slang::TypeLayoutReflection *getPointee(slang::ProgramLayout *program, slang::TypeLayoutReflection *layout)
        {
            if (layout->getKind() == slang::TypeReflection::Kind::Pointer)
                return layout->getElementTypeLayout();
            slang::GenericReflection *generic = layout->getType()->getGenericContainer();
            if (!generic || generic->getTypeParameterCount() != 1)
                return nullptr;
            slang::TypeReflection *pointee = generic->getConcreteType(generic->getTypeParameter(0));
            return pointee ? program->getTypeLayout(pointee, slang::LayoutRules::DefaultStructuredBuffer) : nullptr;
        }

        void flattenFields(slang::TypeLayoutReflection *layout, const std::string &name, uint32_t offset, std::vector<StructField> &fields)
        {
            using Kind = slang::TypeReflection::Kind;
            const char *typeName = layout->getName();
            StructField field = {.name = name, .typeName = typeName ? typeName : "", .offset = offset, .size = static_cast<uint32_t>(layout->getSize())};
            if (isGpuPtr(layout))
            {
                field.type = FieldType::POINTER;
                field.typeName = "pointer";
                fields.push_back(field);
                return;
            }
            switch (layout->getKind())
            {
            case Kind::Struct:
                for (unsigned int i = 0; i < layout->getFieldCount(); ++i)
                {
                    auto member = layout->getFieldByIndex(i);
                    flattenFields(member->getTypeLayout(), name.empty() ? member->getName() : name + "." + member->getName(),
                                  offset + static_cast<uint32_t>(member->getOffset(slang::ParameterCategory::Uniform)), fields);
                }
                return;
            case Kind::Array:
                for (size_t i = 0; i < layout->getElementCount(); ++i)
                    flattenFields(layout->getElementTypeLayout(), name + "[" + std::to_string(i) + "]",
                                  offset + static_cast<uint32_t>(i * layout->getElementStride(SLANG_PARAMETER_CATEGORY_UNIFORM)), fields);
                return;
            case Kind::Pointer:
                field.type = FieldType::POINTER;
                field.typeName = "pointer";
                break;
            case Kind::Enum:
                field.type = FieldType::UINT;
                break;
            case Kind::Scalar:
                field.type = getFieldType(layout->getType());
                break;
            case Kind::Vector:
                field.type = getFieldType(layout->getType());
                field.count = static_cast<uint32_t>(layout->getElementCount());
                field.columns = field.count;
                field.typeName = getScalarName(field.type) + std::to_string(field.count);
                break;
            case Kind::Matrix:
                field.type = getFieldType(layout->getType());
                field.count = layout->getRowCount() * layout->getColumnCount();
                field.columns = layout->getColumnCount();
                field.typeName = getScalarName(field.type) + std::to_string(layout->getRowCount()) + "x" + std::to_string(layout->getColumnCount());
                break;
            default:
                break;
            }
            fields.push_back(field);
        }

        // A struct's name with its namespaces and generic arguments, so two structs a program reaches never share one.
        // A struct at global scope, like every RASM struct, keeps its plain name.
        std::string getTypeName(slang::TypeReflection *type)
        {
            Slang::ComPtr<slang::IBlob> fullName;
            if (SLANG_SUCCEEDED(type->getFullName(fullName.writeRef())) && fullName && fullName->getBufferSize() > 0)
                return std::string(static_cast<const char *>(fullName->getBufferPointer()), strnlen(static_cast<const char *>(fullName->getBufferPointer()), fullName->getBufferSize()));
            const char *name = type->getName();
            return name ? name : "";
        }

        std::string getStructName(slang::TypeLayoutReflection *layout)
        {
            if (layout->getType())
                return getTypeName(layout->getType());
            const char *name = layout->getName();
            return name ? name : "";
        }

        // The struct a member holds, directly or through a pointer (GpuPtr on DXIL) or an array, like the checks look it up.
        std::string memberStructName(slang::ProgramLayout *program, slang::TypeLayoutReflection *type)
        {
            using Kind = slang::TypeReflection::Kind;
            slang::TypeLayoutReflection *held = nullptr;
            if (isGpuPtr(type) || type->getKind() == Kind::Pointer)
                held = getPointee(program, type);
            else
                held = type->getKind() == Kind::Struct ? type : type->getElementTypeLayout();
            return held && held->getKind() == Kind::Struct ? getStructName(held) : "";
        }

        struct ScalarLayout
        {
            uint32_t size = 0;
            uint32_t alignment = 1;
        };

        uint32_t getScalarBytes(slang::TypeReflection::ScalarType type)
        {
            using Scalar = slang::TypeReflection::ScalarType;
            switch (type)
            {
            case Scalar::Float16:
            case Scalar::Int16:
            case Scalar::UInt16:
                return 2;
            case Scalar::Float64:
            case Scalar::Int64:
            case Scalar::UInt64:
                return 8;
            default:
                return 4;
            }
        }

        bool isGpuPtrType(slang::TypeReflection *type)
        {
            const char *name = type->getName();
            return type->getKind() == slang::TypeReflection::Kind::Struct && name && std::strcmp(name, "GpuPtr") == 0;
        }

        slang::TypeReflection *getPointeeType(slang::TypeReflection *type)
        {
            slang::GenericReflection *generic = type->getGenericContainer();
            return generic && generic->getTypeParameterCount() == 1 ? generic->getConcreteType(generic->getTypeParameter(0)) : nullptr;
        }

        // What WGSL's GpuPtr<T> reads (gpuPtr.slang): Slang's Load<T> from a pool's words, which lays T out like C++'s
        // scalar layout, each value at a multiple of its scalar's size, not with WGSL's own struct rules.
        ScalarLayout getScalarLayout(slang::TypeReflection *type)
        {
            using Kind = slang::TypeReflection::Kind;
            switch (type->getKind())
            {
            case Kind::Scalar:
            case Kind::Vector:
            case Kind::Matrix:
            {
                const uint32_t bytes = getScalarBytes(type->getScalarType());
                const uint32_t count = type->getKind() == Kind::Scalar ? 1 : type->getKind() == Kind::Vector ? static_cast<uint32_t>(type->getElementCount())
                                                                                                             : type->getRowCount() * type->getColumnCount();
                return {.size = bytes * count, .alignment = bytes};
            }
            case Kind::Enum:
                return {.size = 4, .alignment = 4};
            case Kind::Array:
            {
                const ScalarLayout element = getScalarLayout(type->getElementType());
                return {.size = element.size * static_cast<uint32_t>(type->getElementCount()), .alignment = element.alignment};
            }
            case Kind::Struct:
            {
                ScalarLayout layout;
                for (unsigned int i = 0; i < type->getFieldCount(); ++i)
                {
                    const ScalarLayout field = getScalarLayout(type->getFieldByIndex(i)->getType());
                    layout.size = (layout.size + field.alignment - 1) / field.alignment * field.alignment + field.size;
                    layout.alignment = std::max(layout.alignment, field.alignment);
                }
                layout.size = (layout.size + layout.alignment - 1) / layout.alignment * layout.alignment;
                return layout;
            }
            default:
                return {};
            }
        }

        uint32_t getScalarFieldOffset(slang::TypeReflection *type, unsigned int index)
        {
            uint32_t offset = 0;
            for (unsigned int i = 0; i <= index; ++i)
            {
                const ScalarLayout field = getScalarLayout(type->getFieldByIndex(i)->getType());
                offset = (offset + field.alignment - 1) / field.alignment * field.alignment;
                if (i < index)
                    offset += field.size;
            }
            return offset;
        }

        // flattenFields for a scalar layout.
        void flattenScalarFields(slang::TypeReflection *type, const std::string &name, uint32_t offset, std::vector<StructField> &fields)
        {
            using Kind = slang::TypeReflection::Kind;
            const char *typeName = type->getName();
            StructField field = {.name = name, .typeName = typeName ? typeName : "", .offset = offset, .size = getScalarLayout(type).size};
            if (isGpuPtrType(type))
            {
                field.type = FieldType::POINTER;
                field.typeName = "pointer";
                fields.push_back(field);
                return;
            }
            switch (type->getKind())
            {
            case Kind::Struct:
                for (unsigned int i = 0; i < type->getFieldCount(); ++i)
                {
                    auto member = type->getFieldByIndex(i);
                    flattenScalarFields(member->getType(), name.empty() ? member->getName() : name + "." + member->getName(), offset + getScalarFieldOffset(type, i), fields);
                }
                return;
            case Kind::Array:
                for (size_t i = 0; i < type->getElementCount(); ++i)
                    flattenScalarFields(type->getElementType(), name + "[" + std::to_string(i) + "]", offset + static_cast<uint32_t>(i) * getScalarLayout(type->getElementType()).size, fields);
                return;
            case Kind::Enum:
                field.type = FieldType::UINT;
                break;
            case Kind::Scalar:
                field.type = getFieldType(type);
                break;
            case Kind::Vector:
                field.type = getFieldType(type);
                field.count = static_cast<uint32_t>(type->getElementCount());
                field.columns = field.count;
                field.typeName = getScalarName(field.type) + std::to_string(field.count);
                break;
            case Kind::Matrix:
                field.type = getFieldType(type);
                field.count = type->getRowCount() * type->getColumnCount();
                field.columns = type->getColumnCount();
                field.typeName = getScalarName(field.type) + std::to_string(type->getRowCount()) + "x" + std::to_string(type->getColumnCount());
                break;
            default:
                break;
            }
            fields.push_back(field);
        }

        std::string scalarMemberStructName(slang::TypeReflection *type)
        {
            using Kind = slang::TypeReflection::Kind;
            slang::TypeReflection *held = isGpuPtrType(type) ? getPointeeType(type) : type->getKind() == Kind::Struct ? type
                                                                                                                      : type->getElementType();
            return held && held->getKind() == Kind::Struct ? getTypeName(held) : "";
        }

        // collectStructLayouts for what WGSL's and MSL's GpuPtr reaches, in the scalar layout.
        void collectScalarStructLayouts(slang::TypeReflection *type, StructLayouts &layouts)
        {
            using Kind = slang::TypeReflection::Kind;
            if (!type)
                return;
            if (isGpuPtrType(type))
            {
                collectScalarStructLayouts(getPointeeType(type), layouts);
                return;
            }
            if (type->getKind() == Kind::Array)
            {
                collectScalarStructLayouts(type->getElementType(), layouts);
                return;
            }
            if (type->getKind() != Kind::Struct)
                return;
            const std::string name = getTypeName(type);
            if (name.empty() || layouts.count(name) > 0)
                return;
            StructLayout &structLayout = layouts[name];
            structLayout.size = getScalarLayout(type).size;
            for (unsigned int i = 0; i < type->getFieldCount(); ++i)
            {
                auto member = type->getFieldByIndex(i);
                structLayout.members.push_back({.name = member->getName(), .offset = getScalarFieldOffset(type, i), .structName = scalarMemberStructName(member->getType())});
            }
            flattenScalarFields(type, "", 0, structLayout.fields);
            for (unsigned int i = 0; i < type->getFieldCount(); ++i)
                collectScalarStructLayouts(type->getFieldByIndex(i)->getType(), layouts);
        }

        // Every struct the layout reaches, through fields, arrays and pointers (GpuPtr on DXIL, WGSL and MSL), by name. A
        // struct seen before is skipped, which also ends pointer cycles. On WGSL and MSL what a GpuPtr reaches has the scalar
        // layout (scalar): their GpuPtr reads words, where their own structs align a 3-vector to 16 bytes.
        void collectStructLayouts(slang::ProgramLayout *program, slang::TypeLayoutReflection *layout, StructLayouts &layouts, bool scalar)
        {
            using Kind = slang::TypeReflection::Kind;
            if (!layout)
                return;
            if (scalar && isGpuPtr(layout))
            {
                collectScalarStructLayouts(getPointeeType(layout->getType()), layouts);
                return;
            }
            if (isGpuPtr(layout) || layout->getKind() == Kind::Pointer)
            {
                collectStructLayouts(program, getPointee(program, layout), layouts, scalar);
                return;
            }
            if (layout->getKind() == Kind::Array)
            {
                collectStructLayouts(program, layout->getElementTypeLayout(), layouts, scalar);
                return;
            }
            if (layout->getKind() != Kind::Struct)
                return;
            const std::string name = getStructName(layout);
            if (name.empty() || layouts.count(name) > 0)
                return;
            StructLayout &structLayout = layouts[name];
            structLayout.size = static_cast<uint32_t>(layout->getSize());
            for (unsigned int i = 0; i < layout->getFieldCount(); ++i)
            {
                auto member = layout->getFieldByIndex(i);
                structLayout.members.push_back({.name = member->getName(),
                                                .offset = static_cast<uint32_t>(member->getOffset(slang::ParameterCategory::Uniform)),
                                                .structName = memberStructName(program, member->getTypeLayout())});
            }
            flattenFields(layout, "", 0, structLayout.fields);
            for (unsigned int i = 0; i < layout->getFieldCount(); ++i)
                collectStructLayouts(program, layout->getFieldByIndex(i)->getTypeLayout(), layouts, scalar);
        }

        void hashOptions(CacheKey &key, const slang::CompilerOptionEntry *options, uint32_t count)
        {
            hashNumber(key, count);
            for (uint32_t i = 0; i < count; ++i)
            {
                const slang::CompilerOptionEntry &option = options[i];
                hashNumber(key, static_cast<uint64_t>(option.name));
                hashNumber(key, static_cast<uint64_t>(option.value.kind));
                hashNumber(key, static_cast<uint64_t>(static_cast<int64_t>(option.value.intValue0)));
                hashNumber(key, static_cast<uint64_t>(static_cast<int64_t>(option.value.intValue1)));
                hashString(key, option.value.stringValue0 ? option.value.stringValue0 : "");
                hashString(key, option.value.stringValue1 ? option.value.stringValue1 : "");
            }
        }

        // A library file by its name, size and time, which a new build of it changes.
        void hashFile(CacheKey &key, const std::filesystem::path &file)
        {
            std::error_code error;
            hashString(key, pathToUtf8(file.filename()));
            hashNumber(key, static_cast<uint64_t>(std::filesystem::file_size(file, error)));
            hashNumber(key, static_cast<uint64_t>(std::filesystem::last_write_time(file, error).time_since_epoch().count()));
        }

        bool isInside(const std::filesystem::path &path, const std::filesystem::path &folder)
        {
            std::error_code error;
            const std::filesystem::path relative = std::filesystem::weakly_canonical(path, error).lexically_relative(folder);
            return !error && !relative.empty() && *relative.begin() != "..";
        }

        // The returned desc points into options, which must outlive its use. Slang counts any texture gather
        // (shadow.slang) as spvImageGatherExtended and warns when the profile lacks it; plain gathers emit no such
        // SPIR-V capability, so naming it changes no code. With spvDemoteToHelperInvocation, discard becomes
        // OpDemoteToHelperInvocation instead of OpKill: the lane stays in its 2x2 quad as a helper, so the derivatives
        // of the samples after a cut-out's discard stay defined (B33). A NonUniformResourceIndex sample (pointRaster.slang's
        // resolve, which reads many materials' colormaps in one draw) makes Slang ask for the other capabilities below
        // and warn without them; they only allow what a shader uses, so the other shaders' code is the same.
        slang::TargetDesc getTargetDesc(slang::IGlobalSession *globalSession, ShaderCompiler::Target target, std::vector<slang::CompilerOptionEntry> &options)
        {
            slang::TargetDesc targetDesc = {};
            options.clear();
            switch (target)
            {
            case ShaderCompiler::Target::SPIRV:
                options.push_back({slang::CompilerOptionName::EmitSpirvDirectly, {slang::CompilerOptionValueKind::Int, 1, 0, nullptr, nullptr}});
                for (const char *capability : SPIRV_CAPABILITIES)
                    options.push_back({slang::CompilerOptionName::Capability, {slang::CompilerOptionValueKind::Int, static_cast<int32_t>(globalSession->findCapability(capability)), 0, nullptr, nullptr}});
                targetDesc.format = SLANG_SPIRV;
                targetDesc.profile = globalSession->findProfile(SPIRV_PROFILE);
                targetDesc.compilerOptionEntryCount = static_cast<uint32_t>(options.size());
                targetDesc.compilerOptionEntries = options.data();
                break;
            case ShaderCompiler::Target::MSL:
                targetDesc.format = SLANG_METAL;
                break;
            case ShaderCompiler::Target::HLSL:
                targetDesc.format = SLANG_HLSL;
                targetDesc.profile = globalSession->findProfile("sm_6_0");
                break;
            case ShaderCompiler::Target::DXIL:
                targetDesc.format = SLANG_DXIL;
                targetDesc.profile = globalSession->findProfile(DXIL_PROFILE);
                break;
            case ShaderCompiler::Target::GLSL:
                targetDesc.format = SLANG_GLSL;
                targetDesc.profile = globalSession->findProfile("glsl_4_5");
                break;
            case ShaderCompiler::Target::WGSL:
                targetDesc.format = SLANG_WGSL;
                break;
            default:
                spdlog::error("Unsupported shader target.");
                break;
            }
            return targetDesc;
        }

        void getSessionOptions(slang::CompilerOptionEntry (&options)[SESSION_OPTION_COUNT])
        {
            options[0] = {slang::CompilerOptionName::VulkanUseEntryPointName, {slang::CompilerOptionValueKind::Int, 1, 0, nullptr, nullptr}};
            options[1] = {slang::CompilerOptionName::MatrixLayoutColumn, {slang::CompilerOptionValueKind::Int, 1, 0, nullptr, nullptr}};
            options[2] = {slang::CompilerOptionName::GLSLForceScalarLayout, {slang::CompilerOptionValueKind::Int, 1, 0, nullptr, nullptr}};
        }
    }

    // Slang's global session is not thread-safe, and the objects made from one are used by one thread at a time
    // (slang.h, IGlobalSession), so each thread that compiles has a context of its own.
    bool createSlangContext(SlangContext &context, ShaderCompiler::Target target, const std::string &searchPath)
    {
        ZoneScoped;

        // A context whose compile failed keeps its global session and takes a new session: the old one keeps the
        // files it read, so a fix on disk, of a lib/ file too, would not be seen.
        context.modules.clear();
        context.session = nullptr;
        context.target = target;
        if (!context.globalSession)
        {
            const SlangResult result = createGlobalSession(context.globalSession.writeRef());
            if (SLANG_FAILED(result))
            {
                spdlog::error("Failed to create Slang global session. Error code: {}", result);
                return false;
            }
        }

        if (target == ShaderCompiler::Target::DXIL)
        {
            // The DXC beside Slang's library, the one hashSlangCompiler hashes, and not one on PATH.
            const std::filesystem::path slangFolder = pathFromUtf8(getModulePath(reinterpret_cast<const void *>(&slang_createGlobalSession))).parent_path();
            context.globalSession->setDownstreamCompilerPath(SLANG_PASS_THROUGH_DXC, pathToUtf8(slangFolder).c_str());
            if (SLANG_FAILED(context.globalSession->checkPassThroughSupport(SLANG_PASS_THROUGH_DXC)))
            {
                spdlog::error("DXIL needs DXC: dxcompiler.dll and dxil.dll in {}, where a build with RASM_D3D12 puts them.", pathToUtf8(slangFolder));
                return false;
            }
        }

        std::vector<slang::CompilerOptionEntry> targetOptions;
        slang::TargetDesc targetDesc = getTargetDesc(context.globalSession, target, targetOptions);
        const char *searchPaths[] = {searchPath.c_str()};
        const slang::PreprocessorMacroDesc dxilMacro = {DXIL_DEFINE, "1"};
        const slang::PreprocessorMacroDesc wgslMacro = {WGSL_DEFINE, "1"};
        const slang::PreprocessorMacroDesc metalMacro = {METAL_DEFINE, "1"};
        slang::CompilerOptionEntry options[SESSION_OPTION_COUNT] = {};
        getSessionOptions(options);

        slang::SessionDesc sessionDesc = {};
        sessionDesc.targets = &targetDesc;
        sessionDesc.targetCount = 1;
        sessionDesc.searchPaths = searchPaths;
        sessionDesc.searchPathCount = static_cast<uint32_t>(sizeof(searchPaths) / sizeof(searchPaths[0]));
        sessionDesc.compilerOptionEntries = options;
        sessionDesc.compilerOptionEntryCount = SESSION_OPTION_COUNT;
        if (target == ShaderCompiler::Target::DXIL || target == ShaderCompiler::Target::WGSL || target == ShaderCompiler::Target::MSL)
        {
            sessionDesc.preprocessorMacros = target == ShaderCompiler::Target::DXIL   ? &dxilMacro
                                             : target == ShaderCompiler::Target::WGSL ? &wgslMacro
                                                                                      : &metalMacro;
            sessionDesc.preprocessorMacroCount = 1;
        }

        const SlangResult sessionResult = context.globalSession->createSession(sessionDesc, context.session.writeRef());
        if (SLANG_FAILED(sessionResult))
        {
            spdlog::error("Failed to create Slang session. Error code: {}", sessionResult);
            return false;
        }
        return true;
    }

    bool compileWithSlang(SlangContext &context, const std::filesystem::path &libDir, const std::string &sourceCode, const std::string &outputPath, const std::string &entryPointName,
                          CachedShader &shader, bool &cacheable)
    {
        ZoneScoped;

        // A module is loaded once per context and source: the stages of a pipeline and the entry points of one file
        // share it, and only its parse and check, the larger part of a compile, are skipped. The session keeps every
        // module and rejects a second one with the same name and different source, so the name is the source's hash;
        // the path names the first shader that loaded it, for the diagnostics.
        CacheKey sourceKey;
        hashString(sourceKey, sourceCode);
        const std::string moduleName = toHex(sourceKey);
        auto [loaded, inserted] = context.modules.try_emplace(moduleName);
        if (inserted)
        {
            ZoneNamedN(loadZone, "loadModule", true);
            loaded->second.path = BUILD_PATH + outputPath + "." + moduleName;
            Slang::ComPtr<slang::IBlob> diagnosticsBlob;
            loaded->second.module = context.session->loadModuleFromSourceString(moduleName.c_str(), loaded->second.path.c_str(), sourceCode.c_str(), diagnosticsBlob.writeRef());
            diagnoseIfNeeded(diagnosticsBlob);
        }
        slang::IModule *slangModule = loaded->second.module;
        if (!slangModule)
            return false;
        const std::string &modulePath = loaded->second.path;

        // The key holds the files of lib/ only, so a module that read any other file is not cached.
        for (SlangInt32 i = 0; i < slangModule->getDependencyFileCount(); ++i)
        {
            const char *dependency = slangModule->getDependencyFilePath(i);
            if (dependency && modulePath != dependency && !isInside(pathFromUtf8(dependency), libDir))
            {
                spdlog::info("'{}' includes {}, outside {}, so it is not cached.", outputPath, dependency, pathToUtf8(libDir));
                cacheable = false;
            }
        }

        // Query Entry Points
        Slang::ComPtr<slang::IEntryPoint> entryPoint;
        {
            slangModule->findEntryPointByName(entryPointName.c_str(), entryPoint.writeRef());
            if (!entryPoint)
            {
                spdlog::error("Error getting entry point: {}", entryPointName);
                return false;
            }
        }

        // Compose Modules + Entry Points
        std::array<slang::IComponentType *, 2> componentTypes = {slangModule,
                                                                 entryPoint};

        Slang::ComPtr<slang::IComponentType> composedProgram;
        {
            Slang::ComPtr<slang::IBlob> diagnosticsBlob;
            auto result = context.session->createCompositeComponentType(componentTypes.data(),
                                                                        componentTypes.size(),
                                                                        composedProgram.writeRef(),
                                                                        diagnosticsBlob.writeRef());

            diagnoseIfNeeded(diagnosticsBlob);
            if (SLANG_FAILED(result))
            {
                spdlog::error("Error creating composite component type");
                return false;
            }
        }

        // Link
        Slang::ComPtr<slang::IComponentType> linkedProgram;
        {
            Slang::ComPtr<slang::IBlob> diagnosticsBlob;
            SlangResult result = composedProgram->link(linkedProgram.writeRef(),
                                                       diagnosticsBlob.writeRef());

            diagnoseIfNeeded(diagnosticsBlob);
            if (SLANG_FAILED(result))
            {
                spdlog::error("Error linking component type");
                return false;
            }
        }

        // Walks pc through its pointers because only that reports the layout the shaders read: ProgramLayout::getTypeLayout
        // has no LayoutRules value for data behind a pointer, so it adds std140/std430 padding.
        slang::ProgramLayout *programLayout = linkedProgram->getLayout();
        for (unsigned int i = 0; i < programLayout->getParameterCount(); ++i)
        {
            auto parameter = programLayout->getParameterByIndex(i);
            if (std::strcmp(parameter->getName(), "pc") != 0)
                continue;
            slang::TypeLayoutReflection *pcLayout = parameter->getTypeLayout()->getElementTypeLayout();
            shader.pushConstants = pcLayout ? getStructName(pcLayout) : "";
            collectStructLayouts(programLayout, pcLayout, shader.layouts, context.target == ShaderCompiler::Target::WGSL || context.target == ShaderCompiler::Target::MSL);
        }

        constexpr SlangInt TARGET_INDEX = 0;

        // Get Target Code
        Slang::ComPtr<slang::IBlob> compiledBlob;
        {
            Slang::ComPtr<slang::IBlob> diagnosticsBlob;

            SlangResult result = linkedProgram->getEntryPointCode(0,
                                                                  TARGET_INDEX,
                                                                  compiledBlob.writeRef(),
                                                                  diagnosticsBlob.writeRef());
            diagnoseIfNeeded(diagnosticsBlob);
            if (SLANG_FAILED(result))
            {
                spdlog::error("Error getting entry point code");
                return false;
            }
        }

        const auto *code = static_cast<const uint8_t *>(compiledBlob->getBufferPointer());
        shader.code.assign(code, code + compiledBlob->getBufferSize());
        if (context.target == ShaderCompiler::Target::WGSL)
        {
            bindPushConstants(shader.code, shader.pushConstants);
            finishWgsl(shader.code, programLayout->getEntryPointByIndex(0)->getStage());
        }
        else if (context.target == ShaderCompiler::Target::MSL)
        {
            finishMsl(shader.code);
            nameMslMeshOutputs(shader.code, programLayout->getEntryPointByIndex(0));
            addMslThreadgroup(shader.code, programLayout->getEntryPointByIndex(0));
        }
        return true;
    }

    // Every input of the code that is not in the source: Slang's release and library file (and DXC's for DXIL), the target
    // and the options. It needs no global session, so a start whose shaders all come from the pack or the cache makes none.
    void hashSlangCompiler(CacheKey &key, ShaderCompiler::Target target)
    {
        hashString(key, spGetBuildTagString());
        // The tag is the release ("2026.2"), which a patched build of the same release keeps; its library file does not.
        const std::filesystem::path slangLibrary = pathFromUtf8(getModulePath(reinterpret_cast<const void *>(&slang_createGlobalSession)));
        hashFile(key, slangLibrary);
        hashNumber(key, static_cast<uint64_t>(target));
        if (target == ShaderCompiler::Target::DXIL)
        {
            hashString(key, DXIL_PROFILE);
            hashString(key, DXIL_DEFINE);
            hashFile(key, slangLibrary.parent_path() / "dxcompiler.dll");
            hashFile(key, slangLibrary.parent_path() / "dxil.dll");
        }
        else if (target == ShaderCompiler::Target::MSL)
        {
            hashString(key, METAL_DEFINE);
            hashString(key, MSL_FINISH_VERSION);
        }
        else if (target == ShaderCompiler::Target::WGSL)
        {
            hashString(key, WGSL_DEFINE);
            hashString(key, WGSL_PUSH_CONSTANTS);
            hashString(key, WGSL_DIAGNOSTICS);
            hashString(key, WGSL_READ_ONLY_POOL);
            hashString(key, WGSL_INTERPOLATE);
            hashString(key, WGSL_PRUNE_VERSION);
        }
        else
        {
            hashString(key, SPIRV_PROFILE);
            for (const char *capability : SPIRV_CAPABILITIES)
                hashString(key, capability);
        }
        slang::CompilerOptionEntry sessionOptions[SESSION_OPTION_COUNT] = {};
        getSessionOptions(sessionOptions);
        hashOptions(key, sessionOptions, SESSION_OPTION_COUNT);
    }

    std::string getSlangVersion()
    {
        return spGetBuildTagString();
    }
}
