#!/bin/sh
# Checks on the workstation whether HdWolfi can render and NVENC can encode
# inside a container, without a display. Run it from the unpacked check package.
#   ./check-workstation.sh [--no-docker] [scene.usd]
# --no-docker runs the same checks directly on this machine; needs ffmpeg and vulkaninfo.
# GPU_ARGS replaces "--gpus all", e.g. GPU_ARGS="--device nvidia.com/gpu=all" for CDI.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
image=wolfi-streaming-check
: "${GPU_ARGS:=--gpus all}"

use_docker=1
if [ "${1:-}" = --no-docker ]; then
    use_docker=0
    shift
fi

[ -x "$here/bin/headless_render" ] || { echo "FAIL $here/bin/headless_render is missing; run this from the check package"; exit 1; }
if [ "$use_docker" = 1 ]; then
    command -v docker >/dev/null 2>&1 || { echo "FAIL docker is not installed"; exit 1; }
    echo "== Container image"
    docker build -q -t "$image" "$here/container"
fi

scene_mount=""
scene_option=""
if [ $# -gt 0 ]; then
    scene=$(readlink -f "$1")
    [ -f "$scene" ] || { echo "FAIL no such file: $1"; exit 1; }
    # Only the scene's own folder is visible, so references to other folders stay unresolved.
    scene_mount=$(dirname "$scene")
    scene_option="/scene/$(basename "$scene")"
fi
output=$(mktemp -d)
trap 'rm -rf "$output"' EXIT

# Runs as the calling user without any display, like the render server will.
if [ "$use_docker" = 0 ]; then
    set -- env -u DISPLAY -u WAYLAND_DISPLAY HGI_ENABLE_VULKAN=1 APP="$here/bin" OUT="$output" SCENE="${scene:-}"
else
    # shellcheck disable=SC2086 # GPU_ARGS holds several arguments
    set -- docker run --rm -i $GPU_ARGS -u "$(id -u):$(id -g)" \
        -e NVIDIA_DRIVER_CAPABILITIES=graphics,video,compute,utility \
        -e HOME=/tmp -e HGI_ENABLE_VULKAN=1 -e APP=/app -e OUT=/out -e SCENE="$scene_option" \
        -v "$here/bin:/app:ro" -v "$output:/out"
    [ -z "$scene_mount" ] || set -- "$@" -v "$scene_mount:/scene:ro"
    set -- "$@" "$image"
fi
status=0
"$@" sh -s <<'INSIDE' || status=$?
failed=0
step() { if "$@"; then echo "PASS"; else echo "FAIL"; failed=1; fi; }

echo "== GPU and driver"
step nvidia-smi --query-gpu=name,driver_version --format=csv,noheader
echo "== Vulkan"
vulkaninfo --summary 2>/dev/null | grep -E "deviceName|apiVersion"
echo "== HdWolfi without a display"
# The program prints PASS or FAIL itself.
"$APP/headless_render" --plugins "$APP/usd" --plugins "$APP/plugins/hdWolfi/resources" --output "$OUT/headless.ppm" \
    ${SCENE:+--scene "$SCENE"} >"$OUT/render.log" 2>&1 || failed=1
grep -E "^(DISPLAY|GPU|Scene|Renderer|Rendered|PASS|FAIL)" "$OUT/render.log" || tail -n 30 "$OUT/render.log"
echo "== H.264 encoding with NVENC, 600 frames at 1920x1080"
step ffmpeg -v error -stats -y -f lavfi -i testsrc2=size=1920x1080:rate=60 -frames:v 600 -pix_fmt yuv420p \
    -c:v h264_nvenc -preset p3 -tune ull -bf 0 -rc cbr -b:v 50M "$OUT/test.h264"
exit $failed
INSIDE

if [ -f "$output/headless.ppm" ]; then
    cp "$output/headless.ppm" "$here/headless.ppm"
    echo "Image to look at: $here/headless.ppm"
fi
[ ! -f "$output/render.log" ] || cp "$output/render.log" "$here/render.log"
if [ "$status" -eq 0 ]; then
    echo "PASS"
else
    echo "FAIL (exit code $status). If Docker cannot find the GPU, install the NVIDIA Container Toolkit. render.log has details, if it exists."
fi
exit "$status"
