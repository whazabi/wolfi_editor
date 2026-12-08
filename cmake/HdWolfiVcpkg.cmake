# vcpkg setup for bundling HdWolfi. Included from CMakeLists.txt before
# project(), because vcpkg installs the editor's dependencies inside project().
#
# hdWolfi links MaterialX (incl. MaterialXGenSlang) dynamically and shares one
# MaterialX with USD's hdMtlx. Every deploy build therefore uses the editor's
# deploy/vcpkg-ports/materialx with the "hdwolfi" manifest feature (see
# CMakeLists.txt), and HdWolfi.cmake gives the plugin build the same overlays,
# so both resolve to identical packages. wolfikano_renderer's own MaterialX
# overlay is not used: it disables the MSL generator, which USD's hdSt needs.

include_guard(GLOBAL)

set(WOLFI_HDWOLFI_SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}/../external/wolfikano_renderer")
cmake_path(NORMAL_PATH WOLFI_HDWOLFI_SOURCE_DIR)

# Make sure the submodule is checked out. Git LFS smudging is skipped: the LFS
# objects are test/example scenes (~1 GB) that the plugin build never reads.
if(NOT EXISTS "${WOLFI_HDWOLFI_SOURCE_DIR}/CMakeLists.txt")
    find_program(WOLFI_GIT_EXECUTABLE git REQUIRED)
    message(STATUS "HdWolfi: initializing submodule external/wolfikano_renderer")
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E env GIT_LFS_SKIP_SMUDGE=1
            "${WOLFI_GIT_EXECUTABLE}" submodule update --init external/wolfikano_renderer
        WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}/.."
        RESULT_VARIABLE _hdwolfi_submodule_result)
    if(NOT _hdwolfi_submodule_result EQUAL 0
       OR NOT EXISTS "${WOLFI_HDWOLFI_SOURCE_DIR}/CMakeLists.txt")
        message(FATAL_ERROR "HdWolfi: external/wolfikano_renderer is missing. Run "
            "`GIT_LFS_SKIP_SMUDGE=1 git submodule update --init external/wolfikano_renderer`.")
    endif()
endif()
