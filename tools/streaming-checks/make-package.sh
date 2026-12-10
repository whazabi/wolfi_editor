#!/bin/sh
# Builds the Linux check package with the deploy image:
#   dist/streaming-checks-linux-x86_64.tar.gz
# It holds the HdWolfi deploy build of the editor plus the check programs.
set -eu
checks=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$checks/../.." && pwd)
cd "$root"
build=build/streaming-checks-deploy
cache="${DEPLOY_CACHE:-$HOME/.cache/wolfi-deploy}"
commit=$(sed -n 's/.*"builtin-baseline": *"\([0-9a-f]*\)".*/\1/p' vcpkg.json)

# The editor package, in its own build folder so that build-deploy/ and dist/ stay as they are.
# Always from scratch: building HdWolfi again in the same folder fails, because its CMake needs
# XDG_SESSION_TYPE, which cmake/HdWolfi.cmake only sets for the first configure.
rm -rf "$build/editor" "$build/editor-dist"
make deploy HDWOLFI=1 DEPLOY_FORMAT=TXZ DEPLOY_CACHE="$cache" \
    DEPLOY_BUILD_DIR="$build/editor" DEPLOY_DIST_DIR="$build/editor-dist"

jobs=$(awk '/^MemTotal:/ { n = int($2 / 1048576 / 5); print (n < 1 ? 1 : n) }' /proc/meminfo)
docker run --rm -u "$(id -u):$(id -g)" -v "$root":/src -v "$cache":/cache -w /src \
    -e VCPKG_MAX_CONCURRENCY="$jobs" "wolfikano-deploy:$commit" sh -euc "
    cmake -S tools/streaming-checks -B $build/checks -G Ninja \
        -DCMAKE_BUILD_TYPE=Release -DCHECK_HEADLESS=ON \
        -DCMAKE_TOOLCHAIN_FILE=/opt/vcpkg/scripts/buildsystems/vcpkg.cmake \
        -DVCPKG_OVERLAY_TRIPLETS=/src/deploy/triplets -DVCPKG_OVERLAY_PORTS=/src/deploy/vcpkg-ports \
        -DVCPKG_TARGET_TRIPLET=x64-linux-deploy
    cmake --build $build/checks"

package="$build/package/streaming-checks"
rm -rf "$build/package"
mkdir -p "$package" dist
tar -xJf "$build"/editor-dist/*-hdwolfi.tar.xz -C "$package" --strip-components=1
cp "$build/checks/quic_check" "$build/checks/headless_render" "$build/checks/libmsquic.so.2" "$package/bin/"
cp -r "$checks/container" "$checks"/check-laptop.* "$checks/check-workstation.sh" \
    "$checks/make-certs.sh" "$checks/README.md" "$package/"
tar -czf dist/streaming-checks-linux-x86_64.tar.gz -C "$build/package" streaming-checks
ls -lh dist/streaming-checks-linux-x86_64.tar.gz
