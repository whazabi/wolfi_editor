Vulkan based desktop UI for WolfKano - a Hydra-based renderer- for previewing USD content with `UsdImagingGL`.


## Build

The editor requires OpenUSD 26.08 or newer with imaging and Vulkan support. CMake also needs to find GLFW and GLM.

Set the app name and release version in `vcpkg.json` under `$app-name` and `version`. The name starts with a letter or digit and can contain letters, digits, hyphens, and underscores. Rebuilding updates the executable, window title, `--version` output, package filenames, and packaged `VERSIONS.txt`.

### Convenience wrappers

This repo includes a `make.ps1` and GNU `Makefile` inspired by the build structure in `whazabi_renderer`.

- Windows PowerShell:
  - `.\make.ps1`
  - `.\make.ps1 -Jobs 4`
  - `.\make.ps1 release`
  - `.\make.ps1 run`
  - `.\make.ps1 configure -Generator vs`
  - `.\make.ps1 info`
- GNU Make:
  - `make`
  - `make JOBS=4` or `make -j4`
  - `make release`
  - `make run`

The job limit applies to both the editor build and vcpkg dependency builds during configuration. If both `JOBS` and `-j` are supplied to GNU Make, `JOBS` sets the CMake and vcpkg limit.

### Deploy (portable release package)

On Windows x64, run these commands from PowerShell 7 with the MSVC x64 build
tools, CMake, Ninja, vcpkg, and NSIS 3 installed. For a portable NSIS
installation, add the directory containing `makensis.exe` to `PATH`.

```powershell
.\make.ps1 deploy                          # dist/WolfiKano-<ver>-windows-x86_64.exe
.\make.ps1 deploy -HdWolfi                 # + HdWolfi from external/wolfikano_renderer (…-hdwolfi.exe)
.\make.ps1 deploy -Jobs 4 -DeployDistDir artifacts
```

Copy the EXE to any Windows x64 machine with a Vulkan-capable GPU driver and
double-click it. It unpacks the editor and its runtime into a private temporary
directory, starts the editor, and removes the temporary files on exit. Each
launch gets its own directory. The deploy build uses Release and defaults to
`build-deploy/windows-x64`. Override it with `-DeployBuildDir`. The first build
compiles the vcpkg dependencies, including OpenUSD. Jobs default to the lesser
of the logical CPU count and one job per 5 GiB of RAM, with a minimum of one.

On Linux, use GNU Make.

```bash
make deploy                 # dist/WolfiKano-<ver>-linux-x86_64.AppImage
make deploy HDWOLFI=1       # + HdWolfi from external/wolfikano_renderer (…-hdwolfi.AppImage)
make deploy DEPLOY_FORMAT=TXZ            # .tar.xz instead (for hosts without FUSE)
```

`make deploy` builds inside Docker (`deploy/linux/Dockerfile`, manylinux_2_28 =
AlmaLinux 8 + gcc-toolset-14). The packages need glibc ≥ 2.27 and libstdc++ from
GCC ≥ 6 (Ubuntu 18.04+, Debian 10+, RHEL/Rocky/Alma 8+, Fedora, Arch, SteamOS, …).
End users only need a current Vulkan GPU driver (which provides `libvulkan.so.1`)
and a desktop X11/GL stack. glibc, libstdc++, X11/GL and the Vulkan loader come from
the host; everything else is bundled and stripped (~32 MB, ~47 MB with HdWolfi).

Run it with `chmod +x WolfiKano-*.AppImage && ./WolfiKano-*.AppImage`. Without
FUSE, add `--appimage-extract-and-run` or use the `.tar.xz` and start `./WolfiKano.sh`.

- The first run builds all vcpkg dependencies (OpenUSD included) in the container,
  which takes a while; later runs reuse the cache in `~/.cache/wolfi-deploy` (`DEPLOY_CACHE`).
- Parallel jobs default to min(cores, RAM / 5 GB) because OpenUSD needs 2-3 GB per
  compile job. Override with `JOBS=<n>` or `DEPLOY_GB_PER_JOB=<n>`.
- Your user needs access to the Docker daemon (`docker` group).
- The launcher `WolfiKano.sh` sets `HGI_ENABLE_VULKAN=1`. The AppImage's generated
  `AppRun` runs it through the desktop file's `Exec=`.
- `deploy/vcpkg-ports/shader-slang` swaps Slang's default prebuilt Linux binaries
  (glibc 2.34) for Slang's official glibc-2.28 build. Update its version and SHA512
  when the vcpkg baseline moves to a newer Slang.
- `make deploy-native` runs the same CMake/CPack steps on the Linux host.
  The output runs on systems with the host's glibc or newer.
- HdWolfi is built from the `external/wolfikano_renderer` submodule, pinned to a wolfikano_renderer
  release tag. The deploy build initializes it if needed; to do it by hand, skip
  the ~1 GB of LFS test scenes the plugin doesn't need:
  `GIT_LFS_SKIP_SMUDGE=1 git submodule update --init external/wolfikano_renderer`.
  To update to the tip of Wolfkano's `release` branch on Linux or Windows, run
  `cmake -E env GIT_LFS_SKIP_SMUDGE=1 git submodule update --init --remote -- external/wolfikano_renderer`.
  For a specific release, run `git -C external/wolfikano_renderer checkout <tag>`.
  Stage the resulting pointer with `git add external/wolfikano_renderer` and commit it.
  The build copies the submodule's vcpkg manifest and pins the copy to the
  editor's baseline. The build fails if the OpenUSD versions differ.

Packaging logic lives in `cmake/Deploy.cmake` (install rules + CPack),
`cmake/CPackProjectConfig.cmake` (per-format settings) and `cmake/HdWolfi.cmake`.

### Windows note

If you configure directly with CMake presets on Windows, prefer the Visual Studio preset unless you are already inside a Developer PowerShell:

- safest default:
  - `cmake --preset windows-ninja-debug`
  - `cmake --build --preset windows-ninja-debug`
- Visual Studio generator, only if CMake can see a VS instance:
  - `cmake --preset windows-vs-debug`
  - `cmake --build --preset windows-vs-debug`

The `ninja-*` presets are portable, but on Windows they still require an initialized compiler environment.

## Viewport renderers

Packages built with HdWolfi start the viewport with **WOLFI** and fall back to
**Storm** if WOLFI cannot start. Other builds start with **Storm**. To start with a
different renderer, choose it under **Edit > Preferences > Viewport > Default renderer**.

To add **WOLFI** or another Hydra renderer, use **Edit > Preferences > Viewport > Import...**
and pick the plugin folder that contains its `plugInfo.json`. The folder is stored in
`settings.json`, stays where it is, and is registered at the next start (OpenUSD only
looks for renderer plugins once, so a restart is required). Alternatively,
set `PXR_PLUGINPATH_NAME` before launching the editor.
Use the absolute path to the plugin’s `plugInfo.json`. OpenUSD resolves its library
and resources relative to the bundle, so the bundle can stay in its own build or
install directory.

For example, from the editor checkout with a sibling HdWolfi Linux Debug build:

```bash
plugin="$(realpath ../whazabi_renderer/build-hydra-2608/plugin/usd/Debug/hdWolfi/resources/plugInfo.json)"
PXR_PLUGINPATH_NAME="$plugin${PXR_PLUGINPATH_NAME:+:$PXR_PLUGINPATH_NAME}" ./build/WolfiKano.sh
```

On Windows, from PowerShell with the matching Debug bundle:

```powershell
$plugin = (Resolve-Path '..\whazabi_renderer\build-hydra-2608\plugin\usd\Debug\hdWolfi\resources\plugInfo.json').Path
$env:PXR_PLUGINPATH_NAME = (@($plugin, $env:PXR_PLUGINPATH_NAME) | Where-Object { $_ }) -join ';'
$env:HGI_ENABLE_VULKAN = '1'
.\make.ps1 run
```

Open the renderer dropdown in the viewport header and select **WOLFI**.
Additional plugins use the same path list (`:` on Linux, `;` on Windows).
Use a plugin built for the editor’s OpenUSD runtime, architecture, and ABI,
with its runtime dependencies available to the loader. HdWolfi targets
OpenUSD 26.08 and needs its engine shaders and Slang runtime. For another
renderer to display in this viewport, it must support the editor’s Hydra
task controller and supply a color AOV through the host HgiVulkan device.

## Python scripting

The **Scripting** panel (pick it in any panel's header dropdown) edits and runs Python scripts, similar to Blender's
Scripting workspace: New / Open / Save / Save As, Run (Ctrl+Enter), with script output below the editor. Each run
is one undo step.

Scripts get the standard library and OpenUSD's `pxr` modules; the editor adds no modules of its own. The stage
open in the editor is in USD's stage cache:

```python
from pxr import UsdGeom, UsdUtils

stage = UsdUtils.StageCache.Get().GetAllStages()[0]
UsdGeom.Sphere.Define(stage, "/World/Ball")
```

Python is embedded (vcpkg `python3`, USD built with `usd[python]` from `deploy/vcpkg-ports/usd`) and isolated
from any system installation: `PYTHONHOME`, `PYTHONPATH` and the user site directory are ignored. Packages come
from a virtual environment:

- **Default:** the editor creates `~/.local/share/WolfiKano/python/venv-3.X` (Linux) or
  `%APPDATA%\WolfiKano\python\venv-3.X` (Windows) on first start, with pip. Install packages with
  `<venv>/bin/python -m pip install ...`.
- **Your own venv:** *Python Env...* in the panel (or **Edit > Preferences > Scripting**) selects another venv. It must have been created with the same
  Python major.minor version as the editor's. Takes effect after a restart; *Use Default Python Env* in the
  panel's right-click menu switches back. The choice is stored in `~/.config/WolfiKano/settings.json`
  (`%APPDATA%\WolfiKano\settings.json`).

The bundled `pxr` always takes precedence, so a `usd-core` in a venv never replaces the editor's USD.
