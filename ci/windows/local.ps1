# The Windows half of ci/local.sh, which runs it in a clone of the commit under test. Without a
# preset, it sets the machine up and checks it; with one, it builds and tests that preset.
#
#   ci/windows/local.ps1 -Directory D:\wulfhilde -MsvcVersion 14.52 [-Preset msvc-debug]
#
# The directory holds vcpkg, its binary cache and lavapipe. Nothing is installed outside it, and
# the registry stays as it is: lavapipe is chosen through the environment of this process alone.
param(
    [Parameter(Mandatory)]
    [string] $Directory,

    [Parameter(Mandatory)]
    [ValidatePattern('^14\.\d{2}$')]
    [string] $MsvcVersion,

    [string] $Preset
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true

# The Vulkan loader ignores VK_DRIVER_FILES and VK_ADD_LAYER_PATH in a process with administrator
# rights, so the tests would run on the machine's own GPU, with no validation layers.
$user = [Security.Principal.WindowsPrincipal] [Security.Principal.WindowsIdentity]::GetCurrent()
if ($user.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'local: this process has administrator rights; start the run from a desktop session with normal ones'
}

$env:VCPKG_ROOT = Join-Path $Directory 'vcpkg'
$env:VCPKG_DEFAULT_BINARY_CACHE = Join-Path $Directory 'vcpkg-cache'
$lavapipe = Join-Path $Directory 'lavapipe'
$env:VK_DRIVER_FILES = Join-Path $lavapipe 'lvp_icd.x86_64.json'

if (-not $Preset) {
    & (Join-Path $PSScriptRoot 'install-lavapipe.ps1') -Destination $lavapipe
    & (Join-Path $PSScriptRoot 'check-runner.ps1') -MsvcVersion $MsvcVersion
    if ($LASTEXITCODE -ne 0) {
        exit $LASTEXITCODE
    }
    & (Join-Path $PSScriptRoot 'setup-vcpkg.ps1')
    exit 0
}

& (Join-Path $PSScriptRoot 'enter-msvc.ps1') -Version $MsvcVersion
cmake --workflow --preset $Preset
