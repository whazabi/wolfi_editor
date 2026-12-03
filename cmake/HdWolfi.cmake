# Builds the HdWolfi Hydra render plugin from a wolfkano release tag and
# installs it into the deploy tree (bin/plugins/hdWolfi + its Slang runtime).
#
# Included from cmake/Deploy.cmake when WOLFI_WITH_HDWOLFI is ON.
# Outputs: WOLFI_HDWOLFI_RESOLVED_TAG

include_guard(GLOBAL)
include(ExternalProject)

set(WOLFI_HDWOLFI_REPO "whazabi/wolfkano")
set(WOLFI_HDWOLFI_TAG "" CACHE STRING
    "wolfkano tag to bundle as HdWolfi (empty = most recent GitHub release, prereleases included)")

# ---------------------------------------------------------------------------
# Resolve the tag. GitHub's /releases/latest skips prereleases (wolfkano's
# releases are currently all prereleases), so walk /releases instead, which is
# ordered newest first. Fall back to the highest version tag via git.
# ---------------------------------------------------------------------------
function(_wolfi_resolve_hdwolfi_tag out_var)
    set(releases_json "${CMAKE_CURRENT_BINARY_DIR}/hdwolfi/releases.json")
    file(DOWNLOAD "https://api.github.com/repos/${WOLFI_HDWOLFI_REPO}/releases?per_page=30"
        "${releases_json}"
        HTTPHEADER "Accept: application/vnd.github+json"
        TLS_VERIFY ON
        TIMEOUT 30
        STATUS download_status)
    list(GET download_status 0 download_code)
    if(download_code EQUAL 0)
        file(READ "${releases_json}" releases)
        string(JSON release_count ERROR_VARIABLE json_error LENGTH "${releases}")
        if(NOT json_error AND release_count GREATER 0)
            math(EXPR last_index "${release_count} - 1")
            foreach(index RANGE ${last_index})
                string(JSON is_draft GET "${releases}" ${index} draft)
                if(NOT is_draft)
                    string(JSON tag GET "${releases}" ${index} tag_name)
                    set(${out_var} "${tag}" PARENT_SCOPE)
                    return()
                endif()
            endforeach()
        endif()
    endif()

    message(STATUS "HdWolfi: GitHub releases API unavailable, falling back to git tags")
    find_package(Git REQUIRED)
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" -c versionsort.suffix=- ls-remote --tags --refs --sort=-v:refname
            "https://github.com/${WOLFI_HDWOLFI_REPO}.git"
        OUTPUT_VARIABLE remote_tags
        RESULT_VARIABLE git_result
        OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(git_result EQUAL 0 AND remote_tags MATCHES "refs/tags/([^\n]+)")
        set(${out_var} "${CMAKE_MATCH_1}" PARENT_SCOPE)
        return()
    endif()
    message(FATAL_ERROR "HdWolfi: could not determine the latest ${WOLFI_HDWOLFI_REPO} release. "
        "Set WOLFI_HDWOLFI_TAG to an existing release tag.")
endfunction()

if(WOLFI_HDWOLFI_TAG)
    set(WOLFI_HDWOLFI_RESOLVED_TAG "${WOLFI_HDWOLFI_TAG}")
else()
    _wolfi_resolve_hdwolfi_tag(WOLFI_HDWOLFI_RESOLVED_TAG)
endif()
message(STATUS "HdWolfi: bundling ${WOLFI_HDWOLFI_REPO}@${WOLFI_HDWOLFI_RESOLVED_TAG}")

# ---------------------------------------------------------------------------
# Build. The plugin must be ABI-identical to the editor's OpenUSD, so its vcpkg
# manifest is pinned to the editor's baseline and dependency features (see
# HdWolfiPatchManifest.cmake), and it uses the same toolchain and triplet.
# With identical inputs vcpkg's ABI hash matches and USD comes from the
# binary cache instead of being rebuilt.
# ---------------------------------------------------------------------------
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/vcpkg.json" _wolfi_manifest)
string(JSON WOLFI_VCPKG_BASELINE GET "${_wolfi_manifest}" builtin-baseline)

set(WOLFI_HDWOLFI_PREFIX "${CMAKE_CURRENT_BINARY_DIR}/hdwolfi")
if(WIN32)
    # The upstream install step can leave old Slang files when switching tags.
    string(SHA256 _hdwolfi_tag_key "${WOLFI_HDWOLFI_RESOLVED_TAG}")
    string(SUBSTRING "${_hdwolfi_tag_key}" 0 12 _hdwolfi_tag_key)
    string(APPEND WOLFI_HDWOLFI_PREFIX "-${_hdwolfi_tag_key}")
endif()
set(WOLFI_HDWOLFI_STAGE "${WOLFI_HDWOLFI_PREFIX}/stage")

set(_hdwolfi_cache_args
    "-DCMAKE_BUILD_TYPE:STRING=Release"
    "-DCMAKE_INSTALL_PREFIX:PATH=${WOLFI_HDWOLFI_STAGE}"
    "-DBUILD_TESTING:BOOL=OFF")
set(_hdwolfi_project_dirs "")
set(_hdwolfi_vcpkg_dir "<BINARY_DIR>/vcpkg_installed")
if(WIN32)
    # Keep MSVC's configure and resource-compiler scratch paths short.
    set(_hdwolfi_project_dirs
        SOURCE_DIR "${WOLFI_HDWOLFI_PREFIX}/source"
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
    CMAKE_TOOLCHAIN_FILE VCPKG_TARGET_TRIPLET VCPKG_HOST_TRIPLET VCPKG_OVERLAY_TRIPLETS VCPKG_OVERLAY_PORTS)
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
    # Source tarball of the tag: ~0.3 MB versus ~1 GB of LFS test assets in a clone.
    URL "https://github.com/${WOLFI_HDWOLFI_REPO}/archive/refs/tags/${WOLFI_HDWOLFI_RESOLVED_TAG}.tar.gz"
    DOWNLOAD_NAME "wolfkano-${WOLFI_HDWOLFI_RESOLVED_TAG}.tar.gz"
    DOWNLOAD_EXTRACT_TIMESTAMP ON
    PREFIX "${WOLFI_HDWOLFI_PREFIX}"
    ${_hdwolfi_project_dirs}
    PATCH_COMMAND "${CMAKE_COMMAND}"
        "-DMANIFEST=<SOURCE_DIR>/vcpkg.json"
        "-DBASELINE=${WOLFI_VCPKG_BASELINE}"
        -P "${CMAKE_CURRENT_LIST_DIR}/HdWolfiPatchManifest.cmake"
    # wolfkano's top-level CMakeLists (v0.1) expands $ENV{XDG_SESSION_TYPE}
    # unquoted inside if(), which is a syntax error when the variable is unset
    # (containers, CI). It only selects the examples' window system; hdWolfi
    # itself is unaffected.
    CMAKE_COMMAND "${CMAKE_COMMAND}" -E env XDG_SESSION_TYPE=x11 "${CMAKE_COMMAND}"
    CMAKE_CACHE_ARGS ${_hdwolfi_cache_args}
    BUILD_COMMAND "${CMAKE_COMMAND}" --build <BINARY_DIR> --config Release --target hdWolfi
    INSTALL_COMMAND "${CMAKE_COMMAND}" --install <BINARY_DIR> --config Release --component HdWolfiPlugin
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
