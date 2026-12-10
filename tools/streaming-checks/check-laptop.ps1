# Checks whether this Windows laptop can run the editor as a streaming client:
# Vulkan 1.3 and fast H.264 decoding. Needs vulkaninfo (installed with most
# graphics drivers) and ffmpeg.
$failed = $false
function Write-Result([bool]$Ok, [string]$Text) {
    if ($Ok) {
        Write-Host "PASS $Text" -ForegroundColor Green
    } else {
        Write-Host "FAIL $Text" -ForegroundColor Red
        $script:failed = $true
    }
}

$hints = @{
    vulkaninfo = "Update the graphics driver or install the Vulkan SDK."
    ffmpeg     = "Install it with: winget install Gyan.FFmpeg"
}
foreach ($tool in $hints.Keys) {
    if (-not (Get-Command $tool -ErrorAction SilentlyContinue)) {
        Write-Result $false "$tool is missing. $($hints[$tool])"
    }
}
if ($failed) { exit 1 }

Write-Host "== Vulkan (the editor needs 1.3 on a real GPU)"
$vulkan = $false
$major = 0
$minor = 0
$type = ""
foreach ($line in (& vulkaninfo --summary 2>$null)) {
    if ($line -match '^\s*apiVersion\s*=\s*(\d+)\.(\d+)') {
        $major = [int]$Matches[1]
        $minor = [int]$Matches[2]
    } elseif ($line -match '^\s*deviceType\s*=\s*(\S+)') {
        $type = $Matches[1]
    } elseif ($line -match '^\s*deviceName\s*=\s*(.+)$') {
        Write-Host "  $type $major.$minor $($Matches[1])"
        if ($type -ne "PHYSICAL_DEVICE_TYPE_CPU" -and ($major -gt 1 -or ($major -eq 1 -and $minor -ge 3))) {
            $vulkan = $true
        }
    }
}
Write-Result $vulkan "Vulkan 1.3"

Write-Host "== H.264 decoding, 600 frames at 1920x1080"
$video = Join-Path ([IO.Path]::GetTempPath()) "wolfi-check-$([Guid]::NewGuid()).h264"

# Returns the frames per second, or 0 if decoding failed.
function Measure-Decode([string[]]$Before, [string[]]$After) {
    $arguments = @("-nostdin", "-nostats", "-benchmark") + $Before + @("-i", $video) + $After + @("-f", "null", "-")
    $output = (& ffmpeg @arguments 2>&1 | Out-String)
    if ($LASTEXITCODE -eq 0 -and $output -match 'rtime=([0-9.]+)s') {
        $seconds = [double]::Parse($Matches[1], [Globalization.CultureInfo]::InvariantCulture)
        if ($seconds -gt 0) { return [int](600 / $seconds) }
    }
    return 0
}

try {
    & ffmpeg -v error -f lavfi -i testsrc2=size=1920x1080:rate=60 -frames:v 600 -pix_fmt yuv420p `
        -c:v libx264 -preset ultrafast -tune zerolatency -b:v 50M $video
    if ($LASTEXITCODE -ne 0) {
        Write-Result $false "ffmpeg cannot create the test video"
        exit 1
    }
    # hwdownload fails on frames that were decoded in software, so ffmpeg cannot fall back unnoticed.
    $hardware = Measure-Decode @("-hwaccel", "d3d11va", "-hwaccel_output_format", "d3d11") @("-vf", "hwdownload,format=nv12")
    $software = Measure-Decode @() @()
    Write-Host "  D3D11VA:  $hardware frames/s (0 = not available)"
    Write-Host "  software: $software frames/s"
    # Twice the display rate, because the laptop also has to draw.
    if ($hardware -ge 120) {
        Write-Result $true "hardware decoding"
    } elseif ($software -ge 120) {
        Write-Result $true "software decoding is fast enough (hardware decoding is not)"
    } else {
        Write-Result $false "decoding is too slow for 60 frames per second"
    }
} finally {
    Remove-Item -LiteralPath $video -Force -ErrorAction SilentlyContinue
}
if ($failed) { exit 1 }
