param(
    [Parameter(Position=0)]
    [string]$Target = "all",

    [string]$Config = "Debug",

    [string]$Generator = "auto",  # auto, vs, ninja, nmake

    [string]$BuildDir = "build",

    [string]$Preset = "",

    [string]$RendererRoot = "C:/Users/whazabi/git/whazabi_renderer",

    [string]$HdWolfiPluginRoot = "C:/Users/whazabi/git/whazabi_renderer/build/lib/usd/hdWolfi"
)

function Show-Help {
    Write-Host "=== wolfi-gui Build Script ===" -ForegroundColor Green
    Write-Host ""
    Write-Host "Targets:"
    Write-Host "  all (default)  - Configure and build"
    Write-Host "  configure      - Configure with CMake"
    Write-Host "  build          - Build the project"
    Write-Host "  clean          - Remove the build directory"
    Write-Host "  rebuild        - Clean and rebuild"
    Write-Host "  debug          - Build Debug configuration"
    Write-Host "  release        - Build Release configuration"
    Write-Host "  install        - Install the project"
    Write-Host "  run            - Build and run wolfi-gui"
    Write-Host "  info           - Print detected environment"
    Write-Host "  help           - Show this message"
    Write-Host ""
    Write-Host "Options:"
    Write-Host "  -Config Debug|Release"
    Write-Host "  -Generator auto|vs|ninja|nmake"
    Write-Host "  -BuildDir <dir>"
    Write-Host "  -Preset <name>"
    Write-Host "  -RendererRoot <path>"
    Write-Host "  -HdWolfiPluginRoot <path>"
    Write-Host ""
    Write-Host "Examples:"
    Write-Host "  .\make.ps1"
    Write-Host "  .\make.ps1 release"
    Write-Host "  .\make.ps1 configure -Generator vs"
    Write-Host "  .\make.ps1 run -Config Release"
}

function Test-VSBuildTools {
    $vsWhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vsWhere) {
        $installPath = & $vsWhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($installPath) {
            return $installPath
        }
    }

    $fallbacks = @(
        "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2022\BuildTools",
        "${env:ProgramFiles(x86)}\Microsoft Visual Studio\18\BuildTools"
    )

    foreach ($path in $fallbacks) {
        if (Test-Path $path) {
            return $path
        }
    }

    return $null
}

function Find-VcpkgInstallation {
    $vsBuildTools = Test-VSBuildTools
    if ($vsBuildTools) {
        $vsVcpkg = Join-Path $vsBuildTools "VC\vcpkg"
        if (Test-Path (Join-Path $vsVcpkg "scripts\buildsystems\vcpkg.cmake")) {
            return $vsVcpkg
        }
    }

    $commonPaths = @(
        $env:VCPKG_ROOT,
        "${env:ProgramFiles}\vcpkg",
        "${env:ProgramFiles(x86)}\vcpkg",
        "C:\vcpkg",
        "C:\tools\vcpkg",
        "${env:USERPROFILE}\vcpkg",
        "${env:LOCALAPPDATA}\vcpkg"
    ) | Where-Object { $_ }

    foreach ($path in $commonPaths) {
        if (Test-Path (Join-Path $path "scripts\buildsystems\vcpkg.cmake")) {
            return $path
        }
    }

    try {
        $vcpkgCmd = Get-Command vcpkg -ErrorAction Stop
        return (Split-Path $vcpkgCmd.Source -Parent)
    } catch {
        return $null
    }
}

function Get-VcpkgToolchainFile {
    if (-not $env:VCPKG_ROOT) {
        $detectedVcpkg = Find-VcpkgInstallation
        if ($detectedVcpkg) {
            $env:VCPKG_ROOT = $detectedVcpkg
        }
    }

    if (-not $env:VCPKG_ROOT) {
        return $null
    }

    $toolchain = Join-Path $env:VCPKG_ROOT "scripts\buildsystems\vcpkg.cmake"
    if (Test-Path $toolchain) {
        return $toolchain
    }

    return $null
}

function Test-Ninja {
    try {
        $null = Get-Command ninja -ErrorAction Stop
        return $true
    } catch {
        return $false
    }
}

function Test-CompilerInPath {
    try {
        $null = Get-Command cl.exe -ErrorAction Stop
        return $true
    } catch {
        return $false
    }
}

function Initialize-VSEnvironment {
    if ($IsLinux -or $IsMacOS) {
        return $false
    }

    if (Test-CompilerInPath) {
        return $true
    }

    $vsBuildTools = Test-VSBuildTools
    if (-not $vsBuildTools) {
        return $false
    }

    $vcvarsCandidates = @(
        (Join-Path $vsBuildTools "VC\Auxiliary\Build\vcvars64.bat"),
        (Join-Path $vsBuildTools "VC\Auxiliary\Build\vcvarsamd64.bat")
    )

    $vcvarsPath = $vcvarsCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
    if (-not $vcvarsPath) {
        return $false
    }

    Write-Host "Initializing MSVC environment from $vcvarsPath" -ForegroundColor Yellow

    $tempFile = [System.IO.Path]::GetTempFileName()
    try {
        cmd /c "`"$vcvarsPath`" >nul && set" | Out-File -FilePath $tempFile -Encoding ascii
        Get-Content $tempFile | ForEach-Object {
            if ($_ -match "^([^=]+)=(.*)$") {
                [System.Environment]::SetEnvironmentVariable($matches[1], $matches[2])
            }
        }
    } finally {
        if (Test-Path $tempFile) {
            Remove-Item $tempFile -Force
        }
    }

    return (Test-CompilerInPath)
}

function Get-CMakeGenerator {
    param([string]$RequestedGenerator)

    switch ($RequestedGenerator.ToLower()) {
        "ninja" {
            return @{ Generator = "Ninja"; Platform = $null; MultiConfig = $false }
        }
        "nmake" {
            return @{ Generator = "NMake Makefiles"; Platform = $null; MultiConfig = $false }
        }
        "vs" {
            return @{ Generator = "Visual Studio 17 2022"; Platform = "x64"; MultiConfig = $true }
        }
        "auto" {
            if (Test-Ninja) {
                return @{ Generator = "Ninja"; Platform = $null; MultiConfig = $false }
            }

            if (-not ($IsLinux -or $IsMacOS) -and (Test-VSBuildTools)) {
                return @{ Generator = "Visual Studio 17 2022"; Platform = "x64"; MultiConfig = $true }
            }

            return @{ Generator = "NMake Makefiles"; Platform = $null; MultiConfig = $false }
        }
        default {
            throw "Unknown generator '$RequestedGenerator'"
        }
    }
}

function Get-RunExecutablePath {
    $candidates = @(
        (Join-Path $BuildDir "default\Debug\wolfi-gui.exe"),
        (Join-Path $BuildDir "default\Release\wolfi-gui.exe"),
        (Join-Path $BuildDir "default\wolfi-gui.exe"),
        (Join-Path $BuildDir "wolfi-gui.exe"),
        (Join-Path $BuildDir "Debug\wolfi-gui.exe"),
        (Join-Path $BuildDir "Release\wolfi-gui.exe")
    )

    foreach ($candidate in $candidates) {
        if (Test-Path $candidate) {
            return $candidate
        }
    }

    return $null
}

function Invoke-Configure {
    $toolchainFile = Get-VcpkgToolchainFile
    $generatorInfo = Get-CMakeGenerator $Generator

    if (-not $generatorInfo.MultiConfig) {
        if (-not (Initialize-VSEnvironment) -and -not ($IsLinux -or $IsMacOS)) {
            Write-Host "No active MSVC compiler environment found for $($generatorInfo.Generator)." -ForegroundColor Yellow
            Write-Host "Try one of these:" -ForegroundColor Yellow
            Write-Host "  1. Run .\make.ps1 configure -Generator vs" -ForegroundColor Cyan
            Write-Host "  2. Run from a Developer PowerShell for Visual Studio" -ForegroundColor Cyan
            Write-Host "  3. Install Visual Studio Build Tools with the C++ workload" -ForegroundColor Cyan
        }
    }

    if ($Preset) {
        Write-Host "Configuring using preset '$Preset'..." -ForegroundColor Green
        cmake --preset $Preset
        if ($LASTEXITCODE -ne 0) {
            throw "Configuration failed"
        }
        return
    }

    Write-Host "Configuring wolfi-gui..." -ForegroundColor Green
    Write-Host "Generator: $($generatorInfo.Generator)" -ForegroundColor Yellow
    if ($toolchainFile) {
        Write-Host "Toolchain: $toolchainFile" -ForegroundColor Yellow
    } else {
        Write-Host "vcpkg toolchain not found automatically. Proceeding without an explicit toolchain." -ForegroundColor Yellow
    }

    $cmakeArgs = @("-S", ".", "-B", $BuildDir, "-G", $generatorInfo.Generator)

    if ($generatorInfo.Platform) {
        $cmakeArgs += @("-A", $generatorInfo.Platform)
    }

    if ($toolchainFile) {
        $cmakeArgs += "-DCMAKE_TOOLCHAIN_FILE=$toolchainFile"
    }

    if (-not $generatorInfo.MultiConfig) {
        $cmakeArgs += "-DCMAKE_BUILD_TYPE=$Config"
    }

    if ($RendererRoot) {
        $cmakeArgs += "-DWOLFI_GUI_WHAZABI_RENDERER_ROOT=$RendererRoot"
    }

    if ($HdWolfiPluginRoot) {
        $cmakeArgs += "-DWOLFI_GUI_HDWOLFI_PLUGIN_ROOT=$HdWolfiPluginRoot"
    }

    $cmakeArgs += "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON"

    & cmake @cmakeArgs
    if ($LASTEXITCODE -ne 0) {
        throw "Configuration failed"
    }
}

function Invoke-Build {
    Invoke-Configure

    if ($Preset) {
        Write-Host "Building preset '$Preset'..." -ForegroundColor Green
        cmake --build --preset $Preset
    } else {
        $generatorInfo = Get-CMakeGenerator $Generator
        Write-Host "Building wolfi-gui ($Config)..." -ForegroundColor Green
        if ($generatorInfo.MultiConfig) {
            cmake --build $BuildDir --config $Config
        } else {
            cmake --build $BuildDir
        }
    }

    if ($LASTEXITCODE -ne 0) {
        throw "Build failed"
    }
}

function Invoke-Clean {
    Write-Host "Cleaning build directory '$BuildDir'..." -ForegroundColor Yellow
    if (Test-Path $BuildDir) {
        Remove-Item -Recurse -Force $BuildDir
    }
}

function Invoke-Rebuild {
    Invoke-Clean
    Invoke-Build
}

function Invoke-Install {
    Invoke-Build
    if ($Preset) {
        cmake --install "build/$Preset" --config $Config
    } else {
        cmake --install $BuildDir --config $Config
    }

    if ($LASTEXITCODE -ne 0) {
        throw "Install failed"
    }
}

function Invoke-Run {
    Invoke-Build
    $exePath = Get-RunExecutablePath
    if (-not $exePath) {
        throw "Could not locate wolfi-gui executable under '$BuildDir'"
    }

    Write-Host "Running $exePath" -ForegroundColor Green
    & $exePath
}

function Show-Info {
    $toolchainFile = Get-VcpkgToolchainFile
    $generatorInfo = Get-CMakeGenerator $Generator
    $vsBuildTools = Test-VSBuildTools
    $hasCompilerInPath = Test-CompilerInPath

    Write-Host "=== wolfi-gui Build Info ===" -ForegroundColor Green
    Write-Host "Config: $Config"
    Write-Host "BuildDir: $BuildDir"
    Write-Host "Preset: $Preset"
    Write-Host "Generator: $($generatorInfo.Generator)"
    Write-Host "RendererRoot: $RendererRoot"
    Write-Host "HdWolfiPluginRoot: $HdWolfiPluginRoot"
    Write-Host "VS Build Tools: $(if ($vsBuildTools) { $vsBuildTools } else { '<not found>' })"
    Write-Host "Compiler in PATH: $hasCompilerInPath"
    Write-Host "VCPKG_ROOT: $(if ($env:VCPKG_ROOT) { $env:VCPKG_ROOT } else { '<not set>' })"
    Write-Host "Toolchain: $(if ($toolchainFile) { $toolchainFile } else { '<not found>' })"
}

try {
    switch ($Target.ToLower()) {
        "all" { Invoke-Build }
        "configure" { Invoke-Configure }
        "build" { Invoke-Build }
        "clean" { Invoke-Clean }
        "rebuild" { Invoke-Rebuild }
        "debug" { $Config = "Debug"; Invoke-Build }
        "release" { $Config = "Release"; Invoke-Build }
        "install" { Invoke-Install }
        "run" { Invoke-Run }
        "info" { Show-Info }
        "help" { Show-Help }
        default {
            throw "Unknown target '$Target'"
        }
    }
} catch {
    Write-Host $_.Exception.Message -ForegroundColor Red
    exit 1
}
