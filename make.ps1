param(
    [Parameter(Position=0)]
    [string]$Target = "all",

    [string]$Config = "Debug",

    [string]$BuildDir = "build",

    [string]$Preset = "",

    [ValidateRange(1, 2147483647)]
    [int]$Jobs,

    [string]$DeployBuildDir = "build-deploy/windows-x64",

    [string]$DeployDistDir = "dist",

    [switch]$HdWolfi
)

if (-not $IsWindows) {
    Write-Host "This script is only supported on Windows." -ForegroundColor Red
    exit 1
}

function Show-Help {
    Write-Host "=== wolfi-editor Build Script ===" -ForegroundColor Green
    Write-Host ""
    Write-Host "Targets:"
    Write-Host "  all (default)  - Configure and build"
    Write-Host "  configure      - Configure with CMake"
    Write-Host "  build          - Build the project"
    Write-Host "  clean          - Remove the build directory"
    Write-Host "  rebuild        - Clean and rebuild"
    Write-Host "  debug          - Build Debug configuration"
    Write-Host "  release        - Build Release configuration"
    Write-Host "  deploy         - Build a portable Windows x64 EXE"
    Write-Host "  update-hdwolfi - Move external/wolfkano to its newest tag and stage it"
    Write-Host "  install        - Install the project"
    Write-Host "  run            - Build and run wolfi-editor"
    Write-Host "  info           - Print detected environment"
    Write-Host "  help           - Show this message"
    Write-Host ""
    Write-Host "Options:"
    Write-Host "  -Config Debug|Release"
    Write-Host "  -BuildDir <dir>"
    Write-Host "  -Preset <name>"
    Write-Host "  -Jobs <number> (limits the build and vcpkg)"
    Write-Host ""
    Write-Host "Deploy options (requires Ninja and NSIS 3)"
    Write-Host "  -DeployBuildDir <dir> (default: build-deploy/windows-x64)"
    Write-Host "  -DeployDistDir <dir>  (default: dist)"
    Write-Host "  -HdWolfi             Bundle HdWolfi from the external/wolfkano submodule"
    Write-Host ""
    Write-Host "Generator: Ninja (preferred) or Visual Studio Build Tools 2026 (fallback)"
    Write-Host ""
    Write-Host "Examples:"
    Write-Host "  .\make.ps1"
    Write-Host "  .\make.ps1 release"
    Write-Host "  .\make.ps1 deploy"
    Write-Host "  .\make.ps1 run -Config Release"
}

function Test-VSBuildTools {
    $vsWhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vsWhere) {
        $installPath = & $vsWhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($installPath -and (Test-Path (Join-Path $installPath "VC\Auxiliary\Build\vcvars64.bat"))) {
            return $installPath
        }
    }

    $fallbacks = @(
        "${env:ProgramFiles(x86)}\Microsoft Visual Studio\18\BuildTools",  # VS 2026
        "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2022\BuildTools" # VS 2022
    )
    foreach ($path in $fallbacks) {
        if (Test-Path (Join-Path $path "VC\Auxiliary\Build\vcvars64.bat")) {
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

function Get-VSCMakeGenerator {
    $vsWhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vsWhere) {
        $version = & $vsWhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationVersion
        if ($version) {
            $major = [int]($version.Split('.')[0])
            if ($major -ge 18) { return "Visual Studio 18 2026" }
            if ($major -eq 17) { return "Visual Studio 17 2022" }
        }
    }
    # vswhere unavailable — infer from directory
    if (Test-Path "${env:ProgramFiles(x86)}\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat") {
        return "Visual Studio 18 2026"
    }
    return "Visual Studio 17 2022"
}

function Get-CMakeGenerator {
    if (Test-Ninja) {
        return @{ Generator = "Ninja"; Platform = $null; MultiConfig = $false }
    }

    if (Test-VSBuildTools) {
        $vsGenerator = Get-VSCMakeGenerator
        return @{ Generator = $vsGenerator; Platform = "x64"; MultiConfig = $true }
    }

    throw "No suitable generator found. Install Ninja or Visual Studio Build Tools 2026 with the C++ workload."
}

function Get-RunExecutablePath {
    $candidates = @(
        (Join-Path $BuildDir "default\Debug\wolfi-editor.exe"),
        (Join-Path $BuildDir "default\Release\wolfi-editor.exe"),
        (Join-Path $BuildDir "default\wolfi-editor.exe"),
        (Join-Path $BuildDir "wolfi-editor.exe"),
        (Join-Path $BuildDir "Debug\wolfi-editor.exe"),
        (Join-Path $BuildDir "Release\wolfi-editor.exe")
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
    $generatorInfo = Get-CMakeGenerator

    if (-not $generatorInfo.MultiConfig) {
        Initialize-VSEnvironment | Out-Null
    }

    if ($Preset) {
        Write-Host "Configuring using preset '$Preset'..." -ForegroundColor Green
        cmake --preset $Preset
        if ($LASTEXITCODE -ne 0) {
            throw "Configuration failed"
        }
        return
    }

    Write-Host "Configuring wolfi-editor..." -ForegroundColor Green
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
        $cmakeArgs = @("--build", "--preset", $Preset)
    } else {
        $generatorInfo = Get-CMakeGenerator
        Write-Host "Building wolfi-editor ($Config)..." -ForegroundColor Green
        $cmakeArgs = @("--build", $BuildDir)
        if ($generatorInfo.MultiConfig) {
            $cmakeArgs += @("--config", $Config)
        }
    }

    if ($Jobs) {
        $cmakeArgs += @("--parallel", "$Jobs")
    }

    & cmake @cmakeArgs
    if ($LASTEXITCODE -ne 0) {
        throw "Build failed"
    }
}

function Get-DeployJobs {
    if ($Jobs) {
        return $Jobs
    }

    try {
        $memory = (Get-CimInstance Win32_ComputerSystem -ErrorAction Stop).TotalPhysicalMemory
        $memoryJobs = [int][Math]::Floor($memory / 5GB)
        return [Math]::Max(1, [Math]::Min([Environment]::ProcessorCount, $memoryJobs))
    } catch {
        return 1
    }
}

function Get-MakeNsisPath {
    $command = Get-Command makensis.exe -CommandType Application -ErrorAction SilentlyContinue |
        Select-Object -First 1
    if ($command) {
        return $command.Source
    }

    foreach ($programFiles in @(${env:ProgramFiles(x86)}, $env:ProgramFiles)) {
        if ($programFiles) {
            $candidate = Join-Path $programFiles "NSIS/makensis.exe"
            if (Test-Path -LiteralPath $candidate -PathType Leaf) {
                return $candidate
            }
        }
    }

    throw "Windows deploy requires NSIS 3. Install it or add makensis.exe to PATH."
}

function Invoke-Deploy {
    $ErrorActionPreference = "Stop"

    $makeNsis = Get-MakeNsisPath
    if (-not (Test-Ninja)) {
        throw "Windows deploy requires Ninja on PATH."
    }
    if (-not (Initialize-VSEnvironment)) {
        throw "Windows deploy requires the MSVC x64 build tools."
    }
    $toolchainFile = Get-VcpkgToolchainFile
    if (-not $toolchainFile) {
        throw "Windows deploy requires vcpkg. Set VCPKG_ROOT to its installation directory."
    }

    $buildPath = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($DeployBuildDir)
    $distPath = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($DeployDistDir)
    $deployJobs = Get-DeployJobs
    $previousVcpkgConcurrency = $env:VCPKG_MAX_CONCURRENCY
    $previousCmakeConcurrency = $env:CMAKE_BUILD_PARALLEL_LEVEL
    $stage = $null
    $temporaryExe = $null
    $buildLock = $null
    try {
        $buildPath = [IO.Directory]::CreateDirectory($buildPath).FullName
        $lockPath = Join-Path $buildPath "deploy.lock"
        try {
            $buildLock = [IO.File]::Open($lockPath, "OpenOrCreate", "Write", "None")
        } catch [IO.IOException] {
            throw "Could not lock '$buildPath'. Another deploy may be using it. Choose another -DeployBuildDir or retry when it finishes."
        }
        $cachePath = Join-Path $buildPath "CMakeCache.txt"
        if (Test-Path -LiteralPath $cachePath) {
            $cache = Get-Content -LiteralPath $cachePath -Raw
            if ($cache -notmatch '(?m)^VCPKG_TARGET_TRIPLET:[^=]+=x64-windows-deploy\r?$') {
                throw "Deploy build directory '$buildPath' contains a different CMake build. Choose another -DeployBuildDir."
            }
        }

        $env:VCPKG_MAX_CONCURRENCY = "$deployJobs"
        $env:CMAKE_BUILD_PARALLEL_LEVEL = "$deployJobs"
        $bundleRenderer = if ($HdWolfi) { "ON" } else { "OFF" }
        $tripletsPath = Join-Path $PSScriptRoot "deploy/triplets"
        $cmakeArgs = @(
            "-S", $PSScriptRoot, "-B", $buildPath, "-G", "Ninja",
            "-DCMAKE_BUILD_TYPE=Release",
            "-DCMAKE_TOOLCHAIN_FILE=$toolchainFile",
            "-DVCPKG_OVERLAY_TRIPLETS=$tripletsPath",
            "-DVCPKG_TARGET_TRIPLET=x64-windows-deploy",
            "-DVCPKG_HOST_TRIPLET=x64-windows",
            "-DVCPKG_MANIFEST_FEATURES=deploy",
            "-DWOLFI_PORTABLE=ON",
            "-DWOLFI_WITH_HDWOLFI=$bundleRenderer"
        )
        Write-Host "Configuring Windows deploy (HdWolfi: $bundleRenderer, jobs: $deployJobs)..." -ForegroundColor Green
        & cmake @cmakeArgs
        if ($LASTEXITCODE -ne 0) {
            throw "Deploy configuration failed."
        }

        & cmake --build $buildPath --parallel $deployJobs --target wolfi-editor
        if ($LASTEXITCODE -ne 0) {
            throw "Deploy build failed."
        }
        if ($HdWolfi) {
            & cmake --build $buildPath --parallel $deployJobs --target hdwolfi_external
            if ($LASTEXITCODE -ne 0) {
                throw "HdWolfi deploy build failed."
            }
        }

        $buildPath = (Resolve-Path -LiteralPath $buildPath).ProviderPath
        $stage = New-Item -ItemType Directory -Path (Join-Path $buildPath "stage-$([Guid]::NewGuid())")
        & cmake --install $buildPath --config Release --prefix $stage.FullName
        if ($LASTEXITCODE -ne 0) {
            throw "Deploy staging failed."
        }

        $packageName = (Get-Content -LiteralPath (Join-Path $buildPath "portable-package-name.txt") -Raw).Trim()
        $distPath = [IO.Directory]::CreateDirectory($distPath).FullName
        $temporaryExe = Join-Path $distPath ".wolfi-$([Guid]::NewGuid()).exe"
        $launcher = Join-Path $PSScriptRoot "deploy/windows/portable.nsi"
        & $makeNsis /V2 /WX "/DPAYLOAD_DIR=$($stage.FullName)" "/DOUTPUT_FILE=$temporaryExe" $launcher
        if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $temporaryExe -PathType Leaf)) {
            throw "NSIS packaging failed."
        }

        $packagePath = Join-Path $distPath "$packageName.exe"
        [IO.File]::Move($temporaryExe, $packagePath, $true)
        Write-Host "Portable Windows package: $packagePath" -ForegroundColor Green
    } finally {
        $env:VCPKG_MAX_CONCURRENCY = $previousVcpkgConcurrency
        $env:CMAKE_BUILD_PARALLEL_LEVEL = $previousCmakeConcurrency
        if ($buildLock) {
            $buildLock.Dispose()
        }
        if ($temporaryExe -and (Test-Path -LiteralPath $temporaryExe -PathType Leaf)) {
            Remove-Item -LiteralPath $temporaryExe -Force
        }
        if ($stage -and (Test-Path -LiteralPath $stage.FullName -PathType Container)) {
            $stagePath = (Resolve-Path -LiteralPath $stage.FullName).ProviderPath
            if ((Split-Path -Parent $stagePath) -eq $buildPath) {
                Remove-Item -LiteralPath $stagePath -Recurse -Force
            }
        }
    }
}

# Point the HdWolfi submodule at wolfkano's newest tag (version-sorted, a
# release ranks above its -rc/-beta tags) and stage it. LFS smudging is skipped:
# the plugin build doesn't need wolfkano's LFS test scenes.
function Invoke-UpdateHdWolfi {
    $submodule = "external/wolfkano"
    $previousSkipSmudge = $env:GIT_LFS_SKIP_SMUDGE
    $env:GIT_LFS_SKIP_SMUDGE = "1"
    try {
        & git submodule update --init $submodule
        if ($LASTEXITCODE -ne 0) { throw "Could not initialize $submodule." }
        if (& git -C $submodule status --porcelain) {
            throw "$submodule has local changes; commit or discard them first."
        }
        & git -C $submodule fetch --tags --force --quiet origin
        if ($LASTEXITCODE -ne 0) { throw "Could not fetch wolfkano tags." }

        $old = & git -C $submodule describe --tags --always
        $new = & git -C $submodule -c versionsort.suffix=- tag --sort=-v:refname |
            Select-Object -First 1
        if (-not $new) { throw "wolfkano has no tags." }

        & git -C $submodule checkout --quiet $new
        if ($LASTEXITCODE -ne 0) { throw "Could not check out $new." }
        & git add $submodule
        if ($LASTEXITCODE -ne 0) { throw "Could not stage $submodule." }

        if ($old -eq $new) {
            Write-Host "HdWolfi is already at the newest tag ($new)" -ForegroundColor Green
        } else {
            Write-Host "HdWolfi: $old -> $new (staged; commit to pin it)" -ForegroundColor Green
        }
    } finally {
        $env:GIT_LFS_SKIP_SMUDGE = $previousSkipSmudge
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
        throw "Could not locate wolfi-editor executable under '$BuildDir'"
    }

    Write-Host "Running $exePath" -ForegroundColor Green
    & $exePath
}

function Show-Info {
    $toolchainFile = Get-VcpkgToolchainFile
    $generatorInfo = Get-CMakeGenerator
    $vsBuildTools = Test-VSBuildTools
    $hasCompilerInPath = Test-CompilerInPath

    Write-Host "=== wolfi-gui Build Info ===" -ForegroundColor Green
    Write-Host "Config: $Config"
    Write-Host "BuildDir: $BuildDir"
    Write-Host "Preset: $Preset"
    Write-Host "Generator: $($generatorInfo.Generator)"
    Write-Host "VS Build Tools: $(if ($vsBuildTools) { $vsBuildTools } else { '<not found>' })"
    Write-Host "Compiler in PATH: $hasCompilerInPath"
    Write-Host "VCPKG_ROOT: $(if ($env:VCPKG_ROOT) { $env:VCPKG_ROOT } else { '<not set>' })"
    Write-Host "Toolchain: $(if ($toolchainFile) { $toolchainFile } else { '<not found>' })"
}

$previousVcpkgConcurrency = $env:VCPKG_MAX_CONCURRENCY
try {
    if ($Jobs) {
        $env:VCPKG_MAX_CONCURRENCY = "$Jobs"
    }

    switch ($Target.ToLower()) {
        "all" { Invoke-Build }
        "configure" { Invoke-Configure }
        "build" { Invoke-Build }
        "clean" { Invoke-Clean }
        "rebuild" { Invoke-Rebuild }
        "debug" { $Config = "Debug"; Invoke-Build }
        "release" { $Config = "Release"; Invoke-Build }
        "deploy" {
            if ($Preset -or $PSBoundParameters.ContainsKey("BuildDir") -or
                ($PSBoundParameters.ContainsKey("Config") -and $Config -ne "Release")) {
                throw "Deploy uses Release in its own build directory. Use -DeployBuildDir to override it."
            }
            Invoke-Deploy
        }
        "update-hdwolfi" { Invoke-UpdateHdWolfi }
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
} finally {
    if ($Jobs) {
        $env:VCPKG_MAX_CONCURRENCY = $previousVcpkgConcurrency
    }
}
