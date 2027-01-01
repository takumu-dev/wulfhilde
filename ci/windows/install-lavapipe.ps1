# Puts lavapipe into a directory, from mesa-dist-win's MSVC build, pinned by version and SHA-256,
# unless that version is there already. It is registered nowhere: a process chooses it by naming its
# manifest, lvp_icd.x86_64.json, in VK_DRIVER_FILES.
#
# Unlike the Linux image, this leaves lavapipe's CPU features as the host has them: no Windows
# preset compares what it renders with the reference images.
param(
    [Parameter(Mandatory)]
    [string] $Destination
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
# The progress bar slows a download down several times over.
$ProgressPreference = 'SilentlyContinue'

$version = '26.2.4'
$sha256 = '351fc8c8b695878ffb3eaa044b3ead08672a48b1a045e3c3e3975811df0f6695'
$url = "https://github.com/pal1000/mesa-dist-win/releases/download/$version/mesa3d-$version-release-msvc.7z"

# Written last, so that it stands only beside a whole lavapipe.
$stamp = Join-Path $Destination 'version.txt'
if ((Test-Path $stamp) -and (Get-Content $stamp) -eq $version) {
    Write-Output "install-lavapipe: lavapipe from Mesa $version is there"
    exit 0
}

if (Test-Path $Destination) {
    Remove-Item -Recurse -Force $Destination
}
New-Item -ItemType Directory -Path $Destination | Out-Null
$archive = Join-Path $Destination 'mesa.7z'
Invoke-WebRequest -Uri $url -OutFile $archive -MaximumRetryCount 3 -RetryIntervalSec 5
$actual = (Get-FileHash -Path $archive -Algorithm SHA256).Hash
if ($actual -ne $sha256) {
    throw "install-lavapipe: $url has SHA-256 $actual, not $sha256"
}
# The archive holds every Mesa driver; lavapipe is one library and the manifest beside it. CMake
# unpacks 7z archives, so nothing else is needed to.
Push-Location $Destination
cmake -E tar xf $archive x64/vulkan_lvp.dll x64/lvp_icd.x86_64.json
Pop-Location
Move-Item (Join-Path $Destination 'x64\*') $Destination
Remove-Item (Join-Path $Destination 'x64'), $archive
Set-Content -Path $stamp -Value $version
Write-Output "install-lavapipe: lavapipe from Mesa $version"
