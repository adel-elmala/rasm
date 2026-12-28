# The viewer (README.md): an application like any other, on rasm::rasm and its public headers alone. It takes the
# examples' run flags (examples/exampleArgs.h), so a script can run it without a window.
include(RasmRuntimeDlls)

# In a web page: the program with the view and the UI, and the program of the workers that read the scan (web/). The page
# needs WGSL shaders beside it, as the examples' pages do (tools/web_site.py).
if (EMSCRIPTEN)
    set(memory -sALLOW_MEMORY_GROWTH=1 -sMAXIMUM_MEMORY=4GB -sSTACK_SIZE=1MB)
    add_executable(rasm_viewer main.cpp coordinateSystem.cpp cut.cpp cutControls.cpp imageSaver.cpp mapGround.cpp mapHeights.cpp mapTiles.cpp mapView.cpp measure.cpp measureControls.cpp picture.cpp pointCounter.cpp scan.cpp scanColors.cpp scanView.cpp shareLink.cpp webAddress.cpp web/httpFile.cpp web/mapImages.cpp
                               web/nodeReader.cpp web/page.cpp web/pageWorkers.cpp web/readerMessages.cpp web/scanReader.cpp)
    target_include_directories(rasm_viewer PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/examples")
    target_compile_definitions(rasm_viewer PRIVATE RASM_EXAMPLE_SHADER_DIR="" RASM_EXAMPLE_BACKEND=3)
    set_target_properties(rasm_viewer PROPERTIES SUFFIX ".html" LINK_DEPENDS "${PROJECT_SOURCE_DIR}/examples/page.html;${CMAKE_CURRENT_SOURCE_DIR}/web/page.js")
    target_link_options(rasm_viewer PRIVATE ${rasm_page_options} --pre-js "${CMAKE_CURRENT_SOURCE_DIR}/web/page.js")

    # It blocks, so it needs neither JSPI nor Asyncify.
    add_executable(rasm_viewer_reader web/reader.cpp coordinateSystem.cpp scan.cpp webAddress.cpp web/httpFile.cpp web/readerMessages.cpp)
    target_include_directories(rasm_viewer_reader PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    set_target_properties(rasm_viewer_reader PROPERTIES LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/web/reader.js")
    target_link_options(rasm_viewer_reader PRIVATE ${memory} --no-entry -sENVIRONMENT=worker -lworkerfs.js --pre-js "${CMAKE_CURRENT_SOURCE_DIR}/web/reader.js"
                                                   -sEXPORTED_FUNCTIONS=_malloc,_free -sDEFAULT_LIBRARY_FUNCS_TO_INCLUDE=$stringToNewUTF8)
    foreach (target rasm_viewer rasm_viewer_reader)
        target_link_libraries(${target} PRIVATE rasm::rasm)
        set_target_properties(${target} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/examples")
    endforeach()
    add_dependencies(rasm_viewer rasm_viewer_reader)
    return()
endif()

# HTTP, for a scan at a web address: the system's on macOS and Linux (libcurl4-openssl-dev), vcpkg's on Windows.
find_package(CURL 7.87 REQUIRED)

add_executable(rasm_viewer main.cpp cacheFolder.cpp coordinateSystem.cpp cut.cpp cutControls.cpp imageSaver.cpp mapGround.cpp mapHeights.cpp mapImages.cpp mapTiles.cpp mapView.cpp measure.cpp measureControls.cpp picture.cpp pointCounter.cpp scan.cpp scanColors.cpp scanReader.cpp scanView.cpp shareLink.cpp nodeReader.cpp
                           sortedFiles.cpp webAddress.cpp httpFile.cpp)
target_link_libraries(rasm_viewer PRIVATE rasm::rasm CURL::libcurl)
target_include_directories(rasm_viewer PRIVATE "${PROJECT_SOURCE_DIR}/examples")
if (RASM_EXAMPLE_PORTABLE)
    # Its download (tools/package_examples.py): the shaders and the libraries are beside the program.
    target_compile_definitions(rasm_viewer PRIVATE RASM_EXAMPLE_SHADER_DIR="shaders")
    if (UNIX)
        set_target_properties(rasm_viewer PROPERTIES BUILD_WITH_INSTALL_RPATH ON INSTALL_RPATH "$<IF:$<PLATFORM_ID:Darwin>,@loader_path,$ORIGIN>")
    endif()
else()
    target_compile_definitions(rasm_viewer PRIVATE RASM_EXAMPLE_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders")
endif()
# The rasm::Backend it starts on: Metal on a Mac, which every Mac it runs on has, and Vulkan elsewhere.
if (RASM_METAL)
    target_compile_definitions(rasm_viewer PRIVATE RASM_EXAMPLE_BACKEND=2)
elseif (NOT RASM_VULKAN)
    target_compile_definitions(rasm_viewer PRIVATE RASM_EXAMPLE_BACKEND=$<IF:$<BOOL:${RASM_D3D12}>,1,3>)
endif()
rasm_copy_runtime_dlls(rasm_viewer)
