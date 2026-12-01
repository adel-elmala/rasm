# rasm_cook_assets: a build step that runs rasm-cook (rasm::cook), so a game's build turns its sources into the package it
# ships. The step runs again when a model, a file a model names (a .bin, an image) or the tool changed, and rasm-cook
# itself skips each input whose files and options are unchanged (docs/guides/asset-cooking.html).
#
#   rasm_cook_assets(<target> SOURCE_ROOT <dir> OUTPUT_DIR <dir>
#                    [MODELS <file or folder>...]
#                    [COLOR_TEXTURES <file>...] [DATA_TEXTURES <file>...] [NORMAL_TEXTURES <file>...]
#                    [TEXTURES bc|uastc|etc1s] [QUALITY fast|default|best] [ALL])
#
# SOURCE_ROOT is the game's assetRoot (relative: to this CMakeLists.txt's folder), OUTPUT_DIR the package and the game's
# cookedRoot (relative: to its build folder). The inputs are relative to SOURCE_ROOT. A folder in MODELS adds every
# model under it when the step runs; a model added to the folder later is picked up at the next cook, not by itself.
# ALL adds the target to the default build. The package's manifest is <OUTPUT_DIR>/rasm-cook.json.
function(rasm_cook_assets target)
    cmake_parse_arguments(PARSE_ARGV 1 arg "ALL" "SOURCE_ROOT;OUTPUT_DIR;TEXTURES;QUALITY" "MODELS;COLOR_TEXTURES;DATA_TEXTURES;NORMAL_TEXTURES")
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
