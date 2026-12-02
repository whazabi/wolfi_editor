# Install rules + CPack configuration for the relocatable deploy build.
#
# Layout (identical on Linux and Windows, rooted at CMAKE_INSTALL_PREFIX which
# is also the AppImage AppDir):
#   wolfi-editor.sh              launcher (Linux; run by the AppImage's AppRun)
#   share/applications, share/icons   desktop entry + icon (Linux)
#   VERSIONS.txt, licenses/
#   bin/wolfi-editor[.exe]       RUNPATH $ORIGIN
#   bin/<usd shared libs>        all of them: USD dlopens plugins beyond the link closure
#   bin/usd/                     USD plugInfo tree (LibraryPath ../../libusd_*.so -> bin/)
#   bin/plugins/hdWolfi/         optional HdWolfi render plugin
#   bin/shaders/, bin/assets/
#
# The executable layout matches what src/app/RuntimePaths.cpp and
# src/app/PluginPathResolver.cpp expect: everything is resolved relative to
# the executable directory.

include_guard(GLOBAL)

set(WOLFI_INSTALL_BIN_DIR "bin")

# Root of the vcpkg installed tree for the active triplet (pxr_DIR = <root>/share/pxr).
get_filename_component(WOLFI_DEPS_ROOT "${pxr_DIR}/../.." ABSOLUTE)

set_target_properties(wolfi-editor PROPERTIES
    INSTALL_RPATH "$ORIGIN"
)

if(UNIX AND NOT APPLE)
    # pxr's interface links pull in GL/EGL/GLES the editor never calls; drop
    # unused DT_NEEDED entries so the host needs fewer system libraries.
    target_link_options(wolfi-editor PRIVATE "LINKER:--as-needed")
endif()

# ---------------------------------------------------------------------------
# Libraries the deliverable must NOT ship: they belong to the host OS or the
# GPU driver stack. Bundling them breaks driver loading on newer distros.
# ---------------------------------------------------------------------------
if(WIN32)
    set(WOLFI_SYSTEM_LIB_PRE_EXCLUDES
        "^api-ms-.*" "^ext-ms-.*" "^vulkan-1\\.dll$"
        "^(hvsi|wpaxholder|pdmutilities)\\.dll$")
    set(WOLFI_SYSTEM_LIB_POST_EXCLUDES ".*[/\\\\][Ss]ystem32[/\\\\].*")
else()
    set(WOLFI_SYSTEM_LIB_PRE_EXCLUDES
        "^ld-linux" "^linux-vdso"
        "^libc\\.so" "^libm\\.so" "^libdl\\.so" "^libpthread\\.so" "^librt\\.so" "^libutil\\.so"
        "^libstdc\\+\\+\\.so" "^libgcc_s\\.so" "^libatomic\\.so"
        "^libvulkan\\.so"
        "^libGL" "^libOpenGL\\.so" "^libEGL\\.so" "^libGLdispatch\\.so" "^libGLX"
        "^libX" "^libxcb" "^libxkbcommon" "^libwayland" "^libdrm")
    set(WOLFI_SYSTEM_LIB_POST_EXCLUDES "^/lib" "^/usr/lib" "^/usr/local/lib")
endif()

# ---------------------------------------------------------------------------
# Executable + its link-time closure (everything not excluded above)
# ---------------------------------------------------------------------------
install(TARGETS wolfi-editor
    RUNTIME_DEPENDENCY_SET wolfi_runtime_deps
    RUNTIME DESTINATION "${WOLFI_INSTALL_BIN_DIR}"
)

install(RUNTIME_DEPENDENCY_SET wolfi_runtime_deps
    PRE_EXCLUDE_REGEXES ${WOLFI_SYSTEM_LIB_PRE_EXCLUDES}
    POST_EXCLUDE_REGEXES ${WOLFI_SYSTEM_LIB_POST_EXCLUDES}
    DIRECTORIES "${WOLFI_DEPS_ROOT}/lib" "${WOLFI_DEPS_ROOT}/bin"
    RUNTIME DESTINATION "${WOLFI_INSTALL_BIN_DIR}"
    LIBRARY DESTINATION "${WOLFI_INSTALL_BIN_DIR}"
)

# ---------------------------------------------------------------------------
# All USD shared libraries + the USD plugin tree. USD loads plugins
# (hdStorm, hio*, ...) and their library dependencies at runtime via
# plugInfo.json, so the link-time closure above is not sufficient.
# ---------------------------------------------------------------------------
if(WIN32)
    file(GLOB WOLFI_USD_SHARED_LIBS "${WOLFI_DEPS_ROOT}/bin/*.dll")
else()
    file(GLOB WOLFI_USD_SHARED_LIBS "${WOLFI_DEPS_ROOT}/lib/libusd_*.so*")
endif()
if(NOT WOLFI_USD_SHARED_LIBS)
    message(FATAL_ERROR "Deploy: no USD shared libraries found under ${WOLFI_DEPS_ROOT}")
endif()
install(FILES ${WOLFI_USD_SHARED_LIBS} DESTINATION "${WOLFI_INSTALL_BIN_DIR}")

foreach(usd_plugin_root "${WOLFI_DEPS_ROOT}/lib/usd" "${WOLFI_DEPS_ROOT}/plugin/usd")
    if(IS_DIRECTORY "${usd_plugin_root}")
        install(DIRECTORY "${usd_plugin_root}/" DESTINATION "${WOLFI_INSTALL_BIN_DIR}/usd")
    endif()
endforeach()

# ---------------------------------------------------------------------------
# Editor resources
# ---------------------------------------------------------------------------
install(DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/shaders/"
    DESTINATION "${WOLFI_INSTALL_BIN_DIR}/shaders"
    FILES_MATCHING PATTERN "*.spv")
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/assets/"
    DESTINATION "${WOLFI_INSTALL_BIN_DIR}/assets")

# Third-party licenses: one copyright file per vcpkg port that went into the build.
file(GLOB WOLFI_DEP_COPYRIGHTS "${WOLFI_DEPS_ROOT}/share/*/copyright")
foreach(copyright_file IN LISTS WOLFI_DEP_COPYRIGHTS)
    get_filename_component(port_dir "${copyright_file}" DIRECTORY)
    get_filename_component(port_name "${port_dir}" NAME)
    install(FILES "${copyright_file}" DESTINATION "licenses" RENAME "${port_name}.txt")
endforeach()

if(UNIX AND NOT APPLE)
    set(WOLFI_DEPLOY_DIR "${CMAKE_CURRENT_SOURCE_DIR}/deploy/linux")
    # Launcher (sets HGI_ENABLE_VULKAN before USD loads). The desktop file's
    # Exec= names it, so CPack's generated AppImage AppRun runs it; tarball
    # users start it directly. Its name must differ from bin/wolfi-editor
    # because CPack resolves Exec= by bare file name.
    install(PROGRAMS "${WOLFI_DEPLOY_DIR}/wolfi-editor.sh" DESTINATION ".")
    # freedesktop locations; CPack's AppImage generator links both into the
    # AppDir root (they must not already be there).
    install(FILES "${WOLFI_DEPLOY_DIR}/wolfi-editor.desktop"
        DESTINATION "share/applications")
    # Named after the desktop file's Icon= entry.
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/app_icon.svg"
        DESTINATION "share/icons/hicolor/scalable/apps"
        RENAME "wolfi-editor.svg")
endif()

# ---------------------------------------------------------------------------
# Optional HdWolfi render plugin
# ---------------------------------------------------------------------------
set(WOLFI_PACKAGE_SUFFIX "")
set(WOLFI_HDWOLFI_VERSION_LINE "HdWolfi: not bundled")
if(WOLFI_WITH_HDWOLFI)
    include("${CMAKE_CURRENT_LIST_DIR}/HdWolfi.cmake")
    set(WOLFI_PACKAGE_SUFFIX "-hdwolfi")
    set(WOLFI_HDWOLFI_VERSION_LINE "HdWolfi: ${WOLFI_HDWOLFI_RESOLVED_TAG} (https://github.com/whazabi/wolfkano)")
endif()

# ---------------------------------------------------------------------------
# VERSIONS.txt
# ---------------------------------------------------------------------------
find_package(Git QUIET)
set(WOLFI_GIT_DESCRIBE "unknown")
if(GIT_EXECUTABLE)
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" describe --always --dirty --tags
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        OUTPUT_VARIABLE WOLFI_GIT_DESCRIBE
        OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
endif()
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/VERSIONS.txt"
    "wolfi-editor: ${PROJECT_VERSION} (${WOLFI_GIT_DESCRIBE})\n"
    "OpenUSD: ${PXR_VERSION}\n"
    "${WOLFI_HDWOLFI_VERSION_LINE}\n")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/VERSIONS.txt" DESTINATION ".")

# ---------------------------------------------------------------------------
# Strip every ELF in the install tree. CPACK_STRIP_FILES only strips
# install(TARGETS) outputs; the vcpkg/USD/plugin libraries arrive unstripped.
# Must stay the last install() rule in the project.
# ---------------------------------------------------------------------------
if(UNIX AND NOT APPLE AND CMAKE_STRIP)
    find_program(WOLFI_PATCHELF_EXECUTABLE patchelf REQUIRED)
    set(WOLFI_STRIP_INSTALL_CODE [[
        set(_root "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/bin")
        file(GLOB_RECURSE _candidates LIST_DIRECTORIES false "${_root}/*")
        foreach(_file IN LISTS _candidates)
            if(IS_SYMLINK "${_file}")
                continue()
            endif()
            file(READ "${_file}" _magic LIMIT 4 HEX)
            if(_magic STREQUAL "7f454c46")
                # USD plugin modules (bin/usd/...) carry vcpkg's
                # $ORIGIN/../../lib, which points nowhere in this flat layout.
                # Point them back at bin/, where every shared library lives.
                file(RELATIVE_PATH _rel "${_root}" "${_file}")
                if(_rel MATCHES "^usd/")
                    get_filename_component(_dir "${_file}" DIRECTORY)
                    file(RELATIVE_PATH _up "${_dir}" "${_root}")
                    execute_process(
                        COMMAND "@WOLFI_PATCHELF_EXECUTABLE@" --set-rpath "$ORIGIN:$ORIGIN/${_up}" "${_file}"
                        RESULT_VARIABLE _patch_result)
                    if(NOT _patch_result EQUAL 0)
                        message(FATAL_ERROR "patchelf failed for ${_file}")
                    endif()
                endif()
                execute_process(COMMAND "@CMAKE_STRIP@" --strip-unneeded "${_file}"
                    RESULT_VARIABLE _strip_result)
                if(NOT _strip_result EQUAL 0)
                    message(WARNING "strip failed for ${_file}")
                endif()
            endif()
        endforeach()
    ]])
    string(CONFIGURE "${WOLFI_STRIP_INSTALL_CODE}" WOLFI_STRIP_INSTALL_CODE @ONLY)
    install(CODE "${WOLFI_STRIP_INSTALL_CODE}")
endif()

# ---------------------------------------------------------------------------
# CPack
# ---------------------------------------------------------------------------
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
    set(WOLFI_PACKAGE_ARCH "x86_64")
else()
    string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" WOLFI_PACKAGE_ARCH)
endif()
string(TOLOWER "${CMAKE_SYSTEM_NAME}" WOLFI_PACKAGE_OS)

set(CPACK_PACKAGE_NAME "wolfi-editor")
set(CPACK_PACKAGE_VENDOR "whazabi")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Vulkan-based USD scene editor")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_FILE_NAME
    "wolfi-editor-${PROJECT_VERSION}-${WOLFI_PACKAGE_OS}-${WOLFI_PACKAGE_ARCH}${WOLFI_PACKAGE_SUFFIX}")
# Archives get a top-level folder; the AppImage generator needs it OFF (the
# install tree is the AppDir and appimagetool writes the result to ../).
# Set per generator because one CPackConfig serves both.
set(CPACK_PROJECT_CONFIG_FILE "${CMAKE_CURRENT_LIST_DIR}/CPackProjectConfig.cmake")
set(CPACK_ARCHIVE_THREADS 0)
set(CPACK_THREADS 0)

if(WIN32)
    set(CPACK_GENERATOR "ZIP")
else()
    set(CPACK_GENERATOR "AppImage")

    # AppImage: must start with the desktop file's Icon= value and is looked up
    # by exact file name, so include the extension (a bare "wolfi-editor"
    # matches the executable).
    set(CPACK_PACKAGE_ICON "wolfi-editor.svg")
    set(CPACK_APPIMAGE_DESKTOP_FILE "wolfi-editor.desktop")
    set(CPACK_APPIMAGE_NO_APPSTREAM ON)
    # zstd at max level with 1 MiB blocks: near-xz size, much faster startup.
    set(CPACK_APPIMAGE_MKSQUASHFS_OPTIONS "-Xcompression-level;19;-b;1048576")
    # Pinned static type2 runtime (no libfuse2 dependency, no download at package time).
    set(WOLFI_APPIMAGE_RUNTIME_FILE "$ENV{APPIMAGE_RUNTIME_FILE}" CACHE FILEPATH
        "AppImage type2 runtime embedded into the AppImage (empty = let appimagetool download one)")
    if(WOLFI_APPIMAGE_RUNTIME_FILE)
        set(CPACK_APPIMAGE_RUNTIME_FILE "${WOLFI_APPIMAGE_RUNTIME_FILE}")
    endif()
endif()

include(CPack)
