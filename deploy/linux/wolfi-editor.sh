#!/bin/sh
# Launcher for the deployed wolfi-editor: tarball entry point, and the desktop
# Exec target that CPack's generated AppImage AppRun runs.
# OpenUSD reads HGI_ENABLE_VULKAN during shared-library initialisation, before
# main() runs, so it must be in the environment when the process starts.
HERE="$(dirname "$(readlink -f "$0")")"
export HGI_ENABLE_VULKAN="${HGI_ENABLE_VULKAN:-1}"
exec "$HERE/bin/wolfi-editor" "$@"
