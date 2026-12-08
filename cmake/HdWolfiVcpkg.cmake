# vcpkg setup for bundling HdWolfi. Included from CMakeLists.txt before
# project(), because vcpkg installs the editor's dependencies inside project().
# Every deploy build includes it, even without HdWolfi, so both variants
# resolve to the same MaterialX and USD packages and share vcpkg's binary cache.
#
# hdWolfi links MaterialX (incl. MaterialXGenSlang) dynamically and shares one
# MaterialX with USD's hdMtlx, so the editor must build MaterialX from
# wolfikano_renderer's overlay port with the same features ("hdwolfi" manifest feature).
# The plugin build gets the same overlays (see HdWolfi.cmake), so both resolve
# to identical packages.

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

set(_hdwolfi_overlay_ports "${WOLFI_HDWOLFI_SOURCE_DIR}/vcpkg-overlays/ports")
if(IS_DIRECTORY "${_hdwolfi_overlay_ports}")
    list(APPEND VCPKG_OVERLAY_PORTS "${_hdwolfi_overlay_ports}")
endif()
list(APPEND VCPKG_MANIFEST_FEATURES hdwolfi)
