# Builds the HdWolfi Hydra render plugin from the wolfikano_renderer submodule
# (external/wolfikano_renderer, pinned to a release tag) and installs it into the deploy
# tree (bin/plugins/hdWolfi + its Slang runtime).
#
# Included from cmake/Deploy.cmake when WOLFI_WITH_HDWOLFI is ON.
# Outputs: WOLFI_HDWOLFI_RESOLVED_TAG
#
# To bundle another release: cd external/wolfikano_renderer && git checkout <tag>, then
# commit the submodule pointer.

include_guard(GLOBAL)
include(ExternalProject)

set(WOLFI_HDWOLFI_REPO "whazabi/wolfkano")
# The submodule checkout happens before project(): HdWolfiVcpkg.cmake. The
# MaterialX port and "hdwolfi" manifest feature are set for every deploy build.
include("${CMAKE_CURRENT_LIST_DIR}/HdWolfiVcpkg.cmake")
find_package(Git REQUIRED)

execute_process(
    COMMAND "${GIT_EXECUTABLE}" describe --tags --always --dirty
    WORKING_DIRECTORY "${WOLFI_HDWOLFI_SOURCE_DIR}"
    OUTPUT_VARIABLE WOLFI_HDWOLFI_RESOLVED_TAG
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET)
if(NOT WOLFI_HDWOLFI_RESOLVED_TAG)
    set(WOLFI_HDWOLFI_RESOLVED_TAG "unknown")
endif()
message(STATUS "HdWolfi: bundling ${WOLFI_HDWOLFI_REPO}@${WOLFI_HDWOLFI_RESOLVED_TAG} (external/wolfikano_renderer)")
# Re-run configure (version line, manifest) when the submodule moves.
execute_process(
    COMMAND "${GIT_EXECUTABLE}" rev-parse --absolute-git-dir
    WORKING_DIRECTORY "${WOLFI_HDWOLFI_SOURCE_DIR}"
    OUTPUT_VARIABLE _hdwolfi_git_dir
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET)
if(_hdwolfi_git_dir AND EXISTS "${_hdwolfi_git_dir}/HEAD")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_hdwolfi_git_dir}/HEAD")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${WOLFI_HDWOLFI_SOURCE_DIR}/vcpkg.json")

# ---------------------------------------------------------------------------
# Build. The plugin must be ABI-identical to the editor's OpenUSD, so its vcpkg
# manifest is pinned to the editor's baseline and dependency features (see
# HdWolfiPatchManifest.cmake), and it uses the same toolchain and triplet.
# With identical inputs vcpkg's ABI hash matches and USD comes from the
# binary cache instead of being rebuilt.
# ---------------------------------------------------------------------------
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/vcpkg.json" _wolfi_manifest)
string(JSON WOLFI_VCPKG_BASELINE GET "${_wolfi_manifest}" builtin-baseline)

set(WOLFI_HDWOLFI_PREFIX "${CMAKE_CURRENT_BINARY_DIR}/hdwolfi-patched")
if(WIN32)
    # The upstream install step can leave old Slang files when switching tags.
    string(SHA256 _hdwolfi_tag_key "${WOLFI_HDWOLFI_RESOLVED_TAG}")
    string(SUBSTRING "${_hdwolfi_tag_key}" 0 12 _hdwolfi_tag_key)
    string(APPEND WOLFI_HDWOLFI_PREFIX "-${_hdwolfi_tag_key}")
endif()
set(WOLFI_HDWOLFI_STAGE "${WOLFI_HDWOLFI_PREFIX}/stage")

# Apply the fixes for the bundled release to a build-tree copy of its sources.
# Track source edits so local renderer changes still reach the external build.
set(_hdwolfi_build_source "${WOLFI_HDWOLFI_PREFIX}/source")
set(_hdwolfi_patches
    "${CMAKE_CURRENT_LIST_DIR}/HdWolfiShaderWarnings.patch"
    # MSVC: keep COM's `interface` macro out of the core library.
    "${CMAKE_CURRENT_LIST_DIR}/HdWolfiWindowsHeaders.patch")
file(GLOB_RECURSE _hdwolfi_source_files CONFIGURE_DEPENDS "${WOLFI_HDWOLFI_SOURCE_DIR}/src/*")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    ${_hdwolfi_patches} "${WOLFI_HDWOLFI_SOURCE_DIR}/CMakeLists.txt" ${_hdwolfi_source_files})
file(REMOVE_RECURSE "${_hdwolfi_build_source}")
file(COPY "${WOLFI_HDWOLFI_SOURCE_DIR}/CMakeLists.txt" "${WOLFI_HDWOLFI_SOURCE_DIR}/src"
    DESTINATION "${_hdwolfi_build_source}")
foreach(_hdwolfi_patch IN LISTS _hdwolfi_patches)
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" --work-tree=. apply --ignore-space-change "${_hdwolfi_patch}"
        WORKING_DIRECTORY "${_hdwolfi_build_source}"
        COMMAND_ERROR_IS_FATAL ANY)
endforeach()

# wolfikano_renderer's manifest is aligned with the editor's in a copy, so the submodule
# stays untouched; vcpkg reads it through VCPKG_MANIFEST_DIR.
set(WOLFI_HDWOLFI_MANIFEST_DIR "${WOLFI_HDWOLFI_PREFIX}/manifest")
execute_process(
    COMMAND "${CMAKE_COMMAND}"
        "-DMANIFEST=${WOLFI_HDWOLFI_SOURCE_DIR}/vcpkg.json"
        "-DOUTPUT=${WOLFI_HDWOLFI_MANIFEST_DIR}/vcpkg.json"
        "-DBASELINE=${WOLFI_VCPKG_BASELINE}"
        -P "${CMAKE_CURRENT_LIST_DIR}/HdWolfiPatchManifest.cmake"
    RESULT_VARIABLE _hdwolfi_manifest_result)
if(NOT _hdwolfi_manifest_result EQUAL 0)
    message(FATAL_ERROR "HdWolfi: patching the vcpkg manifest failed")
endif()

# The plugin uses exactly the editor's overlays (deploy/vcpkg-ports, not its own
# vcpkg-overlays), so MaterialX/USD resolve to the editor's packages.
# They go into a vcpkg-configuration.json next to the manifest copy rather
# than onto the command line: ExternalProject would split multi-path lists.
# wolfikano_renderer's own overlay triplets are left out on purpose: a different
# host-triplet file changes every package's ABI hash, rebuilding USD.
set(_hdwolfi_config "{}")
foreach(_overlay_kind ports triplets)
    string(TOUPPER "${_overlay_kind}" _overlay_var)
    set(_overlay_json "[]")
    set(_overlay_index 0)
    foreach(_overlay_dir IN LISTS VCPKG_OVERLAY_${_overlay_var})
        file(REAL_PATH "${_overlay_dir}" _overlay_dir)
        string(JSON _overlay_json SET "${_overlay_json}" ${_overlay_index} "\"${_overlay_dir}\"")
        math(EXPR _overlay_index "${_overlay_index} + 1")
    endforeach()
    string(JSON _hdwolfi_config SET "${_hdwolfi_config}" "overlay-${_overlay_kind}" "${_overlay_json}")
endforeach()
set(_hdwolfi_config_file "${WOLFI_HDWOLFI_MANIFEST_DIR}/vcpkg-configuration.json")
set(_hdwolfi_config_previous "")
if(EXISTS "${_hdwolfi_config_file}")
    file(READ "${_hdwolfi_config_file}" _hdwolfi_config_previous)
endif()
if(NOT _hdwolfi_config_previous STREQUAL "${_hdwolfi_config}\n")
    file(WRITE "${_hdwolfi_config_file}" "${_hdwolfi_config}\n")
endif()

set(_hdwolfi_cache_args
    "-DCMAKE_BUILD_TYPE:STRING=Release"
    "-DCMAKE_INSTALL_PREFIX:PATH=${WOLFI_HDWOLFI_STAGE}"
    "-DBUILD_TESTING:BOOL=OFF"
    "-DVCPKG_MANIFEST_DIR:PATH=${WOLFI_HDWOLFI_MANIFEST_DIR}")
set(_hdwolfi_project_dirs "")
set(_hdwolfi_vcpkg_dir "<BINARY_DIR>/vcpkg_installed")
if(WIN32)
    # Keep MSVC's configure and resource-compiler scratch paths short.
    set(_hdwolfi_project_dirs
        BINARY_DIR "${WOLFI_HDWOLFI_PREFIX}/build")
    set(_hdwolfi_vcpkg_dir "${WOLFI_HDWOLFI_PREFIX}/vcpkg")
    list(APPEND _hdwolfi_cache_args "-DVCPKG_INSTALLED_DIR:PATH=${_hdwolfi_vcpkg_dir}")
endif()
# Compilers are not forwarded: the editor enables only CXX (CMAKE_C_COMPILER
# would be empty, which makes CMake discard the cache), and CC/CXX from the
# environment (deploy container) already select the same toolchain.
if(CMAKE_CXX_COMPILER)
    list(APPEND _hdwolfi_cache_args "-DCMAKE_CXX_COMPILER:FILEPATH=${CMAKE_CXX_COMPILER}")
endif()
foreach(forwarded_var
    CMAKE_TOOLCHAIN_FILE VCPKG_TARGET_TRIPLET VCPKG_HOST_TRIPLET)
    if(DEFINED ${forwarded_var} AND NOT "${${forwarded_var}}" STREQUAL "")
        set(_forwarded_value "${${forwarded_var}}")
        if(WIN32)
            # ExternalProject embeds these in a CMake cache script.
            string(REPLACE "\\" "/" _forwarded_value "${_forwarded_value}")
        endif()
        list(APPEND _hdwolfi_cache_args "-D${forwarded_var}:STRING=${_forwarded_value}")
    endif()
endforeach()

ExternalProject_Add(hdwolfi_external
    SOURCE_DIR "${_hdwolfi_build_source}"
    PREFIX "${WOLFI_HDWOLFI_PREFIX}"
    ${_hdwolfi_project_dirs}
    # wolfikano_renderer's top-level CMakeLists (v0.1) expands $ENV{XDG_SESSION_TYPE}
    # unquoted inside if(), which is a syntax error when the variable is unset
    # (containers, CI). It only selects the examples' window system; hdWolfi
    # itself is unaffected.
    CMAKE_COMMAND "${CMAKE_COMMAND}" -E env XDG_SESSION_TYPE=x11 "${CMAKE_COMMAND}"
    CMAKE_CACHE_ARGS ${_hdwolfi_cache_args}
    BUILD_COMMAND "${CMAKE_COMMAND}" --build <BINARY_DIR> --config Release --target hdWolfi
    INSTALL_COMMAND "${CMAKE_COMMAND}" --install <BINARY_DIR> --config Release --component HdWolfiPlugin
    # Let the inner build decide what is out of date in the staged sources.
    BUILD_ALWAYS ON
    USES_TERMINAL_CONFIGURE ON
    USES_TERMINAL_BUILD ON
)

if(WIN32)
    set(WOLFI_HDWOLFI_DEPS_ROOT "${_hdwolfi_vcpkg_dir}/${VCPKG_TARGET_TRIPLET}")
    set(WOLFI_HDWOLFI_DEPS_BIN "${WOLFI_HDWOLFI_DEPS_ROOT}/bin")
endif()

# Fail the build (rather than crash at runtime) if the plugin's OpenUSD is not
# the exact package the editor ships.
ExternalProject_Add_Step(hdwolfi_external check_usd_abi
    COMMAND "${CMAKE_COMMAND}"
        "-DEDITOR_STATUS=${WOLFI_DEPS_ROOT}/../vcpkg/status"
        "-DPLUGIN_STATUS=${_hdwolfi_vcpkg_dir}/vcpkg/status"
        -P "${CMAKE_CURRENT_LIST_DIR}/HdWolfiCheckUsd.cmake"
    DEPENDEES install
    ALWAYS ON
)

# ---------------------------------------------------------------------------
# Install into the deploy tree:
#   bin/plugins/hdWolfi/{libhdWolfi.so,resources/}   (scanned by PluginPathResolver)
#   bin/<slang runtime>                               (next to the USD libs)
# ---------------------------------------------------------------------------
set(_hdwolfi_patchelf "")
if(UNIX AND NOT APPLE)
    find_program(WOLFI_PATCHELF_EXECUTABLE patchelf REQUIRED)
    set(_hdwolfi_patchelf "${WOLFI_PATCHELF_EXECUTABLE}")
endif()

set(WOLFI_HDWOLFI_INSTALL_CODE [[
    set(_stage "@WOLFI_HDWOLFI_STAGE@")
    set(_bin "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/@WOLFI_INSTALL_BIN_DIR@")
    if(NOT EXISTS "${_stage}/plugin/usd/hdWolfi/resources/plugInfo.json")
        message(FATAL_ERROR "HdWolfi stage is incomplete: ${_stage}")
    endif()

    file(INSTALL "${_stage}/plugin/usd/hdWolfi" TYPE DIRECTORY
        DESTINATION "${_bin}/plugins" USE_SOURCE_PERMISSIONS PATTERN "*.pdb" EXCLUDE)

    # Slang runtime (libraries + symlinks). Never ship the 150 MB LLVM backend:
    # HdWolfi only emits SPIR-V.
    file(GLOB _runtime_libs "${_stage}/lib/*.so*" "${_stage}/lib/*.dll" "${_stage}/bin/*.dll")
    list(FILTER _runtime_libs EXCLUDE REGEX "slang-llvm|\\.dwarf$|\\.pdb$")
    if(_runtime_libs)
        file(INSTALL ${_runtime_libs} DESTINATION "${_bin}" USE_SOURCE_PERMISSIONS)
    endif()

    set(_hdwolfi_deps "@WOLFI_HDWOLFI_DEPS_ROOT@")
    if(_hdwolfi_deps)
        file(GLOB _slang_modules "${_hdwolfi_deps}/bin/slang-standard-module-*")
        foreach(_module IN LISTS _slang_modules)
            file(INSTALL "${_module}" TYPE DIRECTORY DESTINATION "${_bin}")
        endforeach()
        file(GLOB _slang_api_modules "${_hdwolfi_deps}/bin/*.slang")
        if(_slang_api_modules)
            file(INSTALL ${_slang_api_modules} DESTINATION "${_bin}")
        endif()
        set(_licenses "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/licenses")
        file(GLOB _extra_licenses "${_hdwolfi_deps}/share/*/copyright")
        foreach(_copyright IN LISTS _extra_licenses)
            get_filename_component(_port_dir "${_copyright}" DIRECTORY)
            get_filename_component(_port_name "${_port_dir}" NAME)
            if(NOT EXISTS "${_licenses}/${_port_name}.txt")
                file(INSTALL "${_copyright}" DESTINATION "${_licenses}" RENAME "${_port_name}.txt")
            endif()
        endforeach()
    endif()

    # Upstream RUNPATH is $ORIGIN/../../../lib; the deploy layout keeps every
    # shared library flat in bin/ (two levels up from bin/plugins/hdWolfi).
    if(NOT "@_hdwolfi_patchelf@" STREQUAL "")
        execute_process(
            COMMAND "@_hdwolfi_patchelf@" --set-rpath "$ORIGIN:$ORIGIN/../.."
                "${_bin}/plugins/hdWolfi/libhdWolfi.so"
            RESULT_VARIABLE _patchelf_result)
        if(NOT _patchelf_result EQUAL 0)
            message(FATAL_ERROR "patchelf failed on libhdWolfi.so")
        endif()
    endif()
]])
string(CONFIGURE "${WOLFI_HDWOLFI_INSTALL_CODE}" WOLFI_HDWOLFI_INSTALL_CODE @ONLY)
install(CODE "${WOLFI_HDWOLFI_INSTALL_CODE}")
