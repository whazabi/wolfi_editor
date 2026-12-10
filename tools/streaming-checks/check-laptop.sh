#!/bin/sh
# Checks whether this Linux laptop can run the editor as a streaming client:
# Vulkan 1.3 and fast H.264 decoding. Needs vulkaninfo and ffmpeg.
set -u
failed=0
result() { echo "$1 $2"; [ "$1" = PASS ] || failed=1; }

for tool in vulkaninfo ffmpeg; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "FAIL $tool is missing. Debian/Ubuntu: sudo apt install vulkan-tools ffmpeg"
        exit 1
    fi
done

echo "== Vulkan (the editor needs 1.3 on a real GPU)"
# One line per device: "<type> <major> <minor> <name>"
devices=$(vulkaninfo --summary 2>/dev/null | awk -F' *= *' '
    /^[ \t]*apiVersion/ { split($2, v, /[^0-9]+/); major = v[1]; minor = v[2] }
    /^[ \t]*deviceType/ { type = $2 }
    /^[ \t]*deviceName/ { print type, major, minor, $2 }')
echo "$devices" | sed 's/^/  /'
if echo "$devices" | awk '$1 != "PHYSICAL_DEVICE_TYPE_CPU" && ($2 > 1 || ($2 == 1 && $3 >= 3)) { found = 1 } END { exit !found }'; then
    result PASS "Vulkan 1.3"
else
    result FAIL "no GPU with Vulkan 1.3; try a newer graphics driver"
fi

echo "== H.264 decoding, 600 frames at 1920x1080"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
if ! ffmpeg -v error -f lavfi -i testsrc2=size=1920x1080:rate=60 -frames:v 600 -pix_fmt yuv420p \
    -c:v libx264 -preset ultrafast -tune zerolatency -b:v 50M "$work/test.h264"; then
    result FAIL "ffmpeg cannot create the test video"
    exit 1
fi

# Prints the frames per second, or nothing if decoding failed.
decode() {
    ffmpeg -nostdin -nostats -benchmark "$@" -f null - 2>"$work/log" &&
        sed -n 's/.*rtime=\([0-9.]*\)s.*/\1/p' "$work/log" | awk '$1 > 0 { printf "%.0f", 600 / $1 }'
}
hardware=""
for node in /dev/dri/renderD*; do
    [ -e "$node" ] || continue
    # hwdownload fails on frames that were decoded in software, so ffmpeg cannot fall back unnoticed.
    fps=$(decode -hwaccel vaapi -hwaccel_device "$node" -hwaccel_output_format vaapi -i "$work/test.h264" \
        -vf hwdownload,format=nv12)
    echo "  VAAPI on $node: ${fps:-not available}${fps:+ frames/s}"
    if [ -n "$fps" ] && [ "$fps" -gt "${hardware:-0}" ]; then hardware=$fps; fi
done
software=$(decode -i "$work/test.h264")
echo "  software: ${software:-not available}${software:+ frames/s}"
# Twice the display rate, because the laptop also has to draw.
if [ "${hardware:-0}" -ge 120 ]; then
    result PASS "hardware decoding"
elif [ "${software:-0}" -ge 120 ]; then
    result PASS "software decoding is fast enough (hardware decoding is not)"
    echo "  If VAAPI is not available, its driver may be missing. Debian/Ubuntu with Intel graphics:"
    echo "  sudo apt install intel-media-va-driver"
else
    result FAIL "decoding is too slow for 60 frames per second"
fi
exit $failed
