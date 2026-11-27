Vulkan based desktop UI for WolfKano - a Hydra-based renderer- for previewing USD content with `UsdImagingGL`.


## Build

The editor requires OpenUSD 26.08 or newer with imaging and Vulkan support. CMake also needs to find GLFW and GLM.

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

The viewport starts with **Storm**. To add **WOLFI** or another Hydra renderer, set
`PXR_PLUGINPATH_NAME` before launching the editor. Use the absolute path to the
plugin’s `plugInfo.json`. OpenUSD resolves its library and resources relative to
the bundle, so the bundle can stay in its own build or install directory.

For example, from the editor checkout with a sibling HdWolfi Linux Debug build:

```bash
plugin="$(realpath ../whazabi_renderer/build-hydra-2608/plugin/usd/Debug/hdWolfi/resources/plugInfo.json)"
PXR_PLUGINPATH_NAME="$plugin${PXR_PLUGINPATH_NAME:+:$PXR_PLUGINPATH_NAME}" ./build/wolfi-editor.sh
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
