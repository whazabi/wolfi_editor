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

Set 
`$env:HGI_ENABLE_VULKAN = "1"`
`$env:PXR_PLUGINPATH_NAME = "C:\Users\SimSt\git\wolfi_editor\build\vcpkg_installed\x64-windows\plugin\usd"`
