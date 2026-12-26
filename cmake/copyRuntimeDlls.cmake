# cmake -P copyRuntimeDlls.cmake <folder> <file>...: copies the files that differ into the folder, one process at a time.
# The examples link at the same moment and copy the same DLLs into one folder; Windows refuses to write a file that
# another process writes, which failed the build now and then.
set(folder "${CMAKE_ARGV3}")
file(MAKE_DIRECTORY "${folder}")
file(LOCK "${folder}/.copyRuntimeDlls.lock" GUARD PROCESS) # no TIMEOUT: with one CMake asks once a second
math(EXPR last "${CMAKE_ARGC} - 1")
if (last GREATER 3)
    foreach (i RANGE 4 ${last})
        cmake_path(GET CMAKE_ARGV${i} FILENAME name)
        file(COPY_FILE "${CMAKE_ARGV${i}}" "${folder}/${name}" ONLY_IF_DIFFERENT)
    endforeach()
endif()
