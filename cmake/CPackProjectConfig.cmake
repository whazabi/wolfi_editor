# Per-generator CPack settings (CPACK_PROJECT_CONFIG_FILE, evaluated by cpack
# once per generator with CPACK_GENERATOR set to that generator).
if(CPACK_GENERATOR STREQUAL "AppImage")
    # The install tree itself is the AppDir; appimagetool writes the image to
    # ../ which is where CPack collects it from.
    set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY OFF)
else()
    set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY ON)
endif()
