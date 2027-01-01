# rasm_cook_assets: a build step that runs rasm-cook (rasm::cook), so a game's build turns its sources into the package it
# ships. The step runs again when a model, a file a model names (a .bin, an image) or the tool changed, and rasm-cook
# itself skips each input whose files and options are unchanged (docs/guides/asset-cooking.html).
#
#   rasm_cook_assets(<target> SOURCE_ROOT <dir> OUTPUT_DIR <dir>
#                    [MODELS <file or folder>...]
#                    [COLOR_TEXTURES <file>...] [DATA_TEXTURES <file>...] [NORMAL_TEXTURES <file>...]
#                    [ENVIRONMENTS <file.hdr>...]
#                    [TEXTURES bc|uastc|etc1s] [QUALITY fast|default|best] [ALL])
#
# SOURCE_ROOT is the game's assetRoot (relative: to this CMakeLists.txt's folder), OUTPUT_DIR the package and the game's
# cookedRoot (relative: to its build folder). The inputs are relative to SOURCE_ROOT. A folder in MODELS adds every
# model under it when the step runs; a model added to the folder later is picked up at the next cook, not by itself.
# ENVIRONMENTS are .hdr images for loadEnvironment, cooked to RGBA16F KTX2.
# ALL adds the target to the default build. The package's manifest is <OUTPUT_DIR>/rasm-cook.json.
function(rasm_cook_assets target)
    cmake_parse_arguments(PARSE_ARGV 1 arg "ALL" "SOURCE_ROOT;OUTPUT_DIR;TEXTURES;QUALITY" "MODELS;COLOR_TEXTURES;DATA_TEXTURES;NORMAL_TEXTURES;ENVIRONMENTS")
    if (NOT arg_SOURCE_ROOT OR NOT arg_OUTPUT_DIR)
        message(FATAL_ERROR "rasm_cook_assets(${target}) needs SOURCE_ROOT and OUTPUT_DIR")
    endif()
    if (NOT TARGET rasm::cook)
        message(FATAL_ERROR "rasm_cook_assets(${target}) needs rasm-cook: build RASM with RASM_BUILD_TOOLS")
    endif()
    cmake_path(ABSOLUTE_PATH arg_SOURCE_ROOT BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE OUTPUT_VARIABLE source_root)
    cmake_path(ABSOLUTE_PATH arg_OUTPUT_DIR BASE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" NORMALIZE OUTPUT_VARIABLE output_dir)

    set(command --source "${source_root}" --out "${output_dir}")
    if (arg_TEXTURES)
        list(APPEND command --textures ${arg_TEXTURES})
    endif()
    if (arg_QUALITY)
        list(APPEND command --quality ${arg_QUALITY})
    endif()
    foreach (file IN LISTS arg_COLOR_TEXTURES)
        list(APPEND command --color-texture "${file}")
    endforeach()
    foreach (file IN LISTS arg_DATA_TEXTURES)
        list(APPEND command --data-texture "${file}")
    endforeach()
    foreach (file IN LISTS arg_NORMAL_TEXTURES)
        list(APPEND command --normal-texture "${file}")
    endforeach()
    foreach (file IN LISTS arg_ENVIRONMENTS)
        list(APPEND command --environment "${file}")
    endforeach()
    list(APPEND command ${arg_MODELS})

    set(manifest "${output_dir}/rasm-cook.json")
    set(depfile "${CMAKE_CURRENT_BINARY_DIR}/${target}.cook.d")
    add_custom_command(OUTPUT "${manifest}"
                       COMMAND rasm::cook ${command} --depfile "${depfile}"
                       DEPENDS rasm::cook
                       DEPFILE "${depfile}"
                       COMMENT "Cooking the assets of ${target} into ${output_dir}"
                       VERBATIM)
    set(all)
    if (arg_ALL)
        set(all ALL)
    endif()
    add_custom_target(${target} ${all} DEPENDS "${manifest}")
endfunction()

# rasm_cook_shaders: a build step that runs rasm-cook shaders, so a game's build makes the shader pack it ships
# (RendererConfig::shaderPack): the SPIR-V of every shader the renderer can ask for, which a RASM built without Slang
# (RASM_SLANG off) needs. The step runs again when a shader file, the list, a file it names or the tool changed, and
# rasm-cook keeps each shader the pack already holds (docs/guides/asset-cooking.html).
#
#   rasm_cook_shaders(<target> OUTPUT <file.rpak> [SHADER_DIR <dir>] [LIST <file>] [RECORD <file>] [TARGET spirv|dxil|wgsl|msl]
#                     [WITHOUT occlusion|fog|soft-shadows...] [JOBS <n>] [ALL])
#
# OUTPUT is the pack (relative: to the build folder), SHADER_DIR the shaders the game ships (default: the installed
# package's, rasm_SHADER_DIR), LIST the application's own shaders, a line each: <name> <vert|frag|comp|task|mesh>
# <entry point> <file> (relative: to this CMakeLists.txt's folder; the files in it relative to the list's), RECORD the
# application's shaders made in code, as a run with RendererConfig::shaderRecord wrote them (relative: to this
# CMakeLists.txt's folder). TARGET is the backend's code: spirv (Vulkan, the default), dxil (D3D12, from a rasm-cook
# built with RASM_D3D12), wgsl (WebGPU) or msl (Metal); a game that ships several cooks a pack of each and names them shaders.{target}.rpak in
# RendererConfig::shaderPack. WITHOUT leaves the shaders of effects out that the game never turns on. JOBS cooks in that many rasm-cook processes, each a share of the shaders, merged into the
# pack: DXC, which compiles DXIL, gets faster with processes and not with threads (tools/dxil_check.py). ALL adds the
# target to the default build.
function(rasm_cook_shaders target)
    cmake_parse_arguments(PARSE_ARGV 1 arg "ALL" "OUTPUT;SHADER_DIR;LIST;RECORD;TARGET;JOBS" "WITHOUT")
    if (NOT arg_OUTPUT)
        message(FATAL_ERROR "rasm_cook_shaders(${target}) needs OUTPUT")
    endif()
    if (NOT TARGET rasm::cook)
        message(FATAL_ERROR "rasm_cook_shaders(${target}) needs rasm-cook: build RASM with RASM_BUILD_TOOLS")
    endif()
    if (NOT arg_SHADER_DIR)
        if (NOT DEFINED rasm_SHADER_DIR)
            message(FATAL_ERROR "rasm_cook_shaders(${target}) needs SHADER_DIR")
        endif()
        set(arg_SHADER_DIR "${rasm_SHADER_DIR}")
    endif()
    cmake_path(ABSOLUTE_PATH arg_SHADER_DIR BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE OUTPUT_VARIABLE shader_dir)
    cmake_path(ABSOLUTE_PATH arg_OUTPUT BASE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" NORMALIZE OUTPUT_VARIABLE pack)

    if (NOT arg_TARGET)
        set(arg_TARGET spirv)
    endif()
    if (NOT arg_TARGET MATCHES "^(spirv|dxil|wgsl|msl)$")
        message(FATAL_ERROR "rasm_cook_shaders(${target}) TARGET ${arg_TARGET}: expected spirv, dxil, wgsl or msl")
    endif()
    if (NOT arg_JOBS OR arg_JOBS LESS 1)
        set(arg_JOBS 1)
    endif()

    set(command shaders --shaders "${shader_dir}" --target ${arg_TARGET})
    if (arg_LIST)
        cmake_path(ABSOLUTE_PATH arg_LIST BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE OUTPUT_VARIABLE list)
        list(APPEND command --list "${list}")
    endif()
    if (arg_RECORD)
        cmake_path(ABSOLUTE_PATH arg_RECORD BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE OUTPUT_VARIABLE record)
        list(APPEND command --record "${record}")
    endif()
    foreach (effect IN LISTS arg_WITHOUT)
        list(APPEND command --without ${effect})
    endforeach()
    set(depfile "${CMAKE_CURRENT_BINARY_DIR}/${target}.cook.d")
    if (arg_JOBS EQUAL 1)
        add_custom_command(OUTPUT "${pack}"
                           COMMAND rasm::cook ${command} --out "${pack}" --depfile "${depfile}"
                           DEPENDS rasm::cook
                           DEPFILE "${depfile}"
                           COMMENT "Cooking the shader pack ${pack}"
                           VERBATIM)
    else()
        # Each shard cooks every JOBS-th shader with one thread; the merge keeps every shard's shaders and compiles none.
        set(shards)
        set(froms)
        math(EXPR last "${arg_JOBS} - 1")
        foreach (index RANGE ${last})
            set(shard "${pack}.shard-${index}")
            add_custom_command(OUTPUT "${shard}"
                               COMMAND rasm::cook ${command} --out "${shard}" --threads 1 --shard ${index}/${arg_JOBS} --depfile "${shard}.d"
                               DEPENDS rasm::cook
                               DEPFILE "${shard}.d"
                               COMMENT "Cooking shard ${index} of ${arg_JOBS} of the shader pack ${pack}"
                               VERBATIM)
            list(APPEND shards "${shard}")
            list(APPEND froms --from "${shard}")
        endforeach()
        add_custom_command(OUTPUT "${pack}"
                           COMMAND rasm::cook ${command} --out "${pack}" --threads 1 ${froms} --depfile "${depfile}"
                           DEPENDS rasm::cook ${shards}
                           DEPFILE "${depfile}"
                           COMMENT "Merging the shader pack ${pack}"
                           VERBATIM)
    endif()
    set(all)
    if (arg_ALL)
        set(all ALL)
    endif()
    add_custom_target(${target} ${all} DEPENDS "${pack}")
endfunction()
