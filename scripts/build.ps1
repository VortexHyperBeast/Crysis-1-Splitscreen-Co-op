param(
    [ValidateSet('Release', 'Debug')][string]$Configuration = 'Release',
    [ValidateRange(1, 32)][int]$Jobs = 4
)
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path $PSScriptRoot
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vsInstall = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if ($LASTEXITCODE -ne 0 -or -not $vsInstall) { throw 'Visual Studio C++ tools were not found.' }
Import-Module (Join-Path $vsInstall 'Common7\Tools\Microsoft.VisualStudio.DevShell.dll')
Enter-VsDevShell -VsInstallPath $vsInstall -Arch amd64 -HostArch amd64 -SkipAutomaticLocation | Out-Null
$cmake = Join-Path $vsInstall 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
$ninja = Join-Path $vsInstall 'Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe'
$buildDir = Join-Path $repoRoot "build\x64-$Configuration"
$configureArgs = @('-S', $repoRoot, '-B', $buildDir, '-G', 'Ninja', "-DCMAKE_BUILD_TYPE=$Configuration", "-DCMAKE_MAKE_PROGRAM=$ninja")
$existingSdk = Join-Path $repoRoot 'research\repos\c1-mod-sdk'
if (Test-Path -LiteralPath (Join-Path $existingSdk '.git')) {
    $configureArgs += "-DFETCHCONTENT_SOURCE_DIR_CRYSIS_SDK=$existingSdk"
}
& $cmake @configureArgs
if ($LASTEXITCODE -ne 0) { throw 'CMake configuration failed.' }
& $cmake --build $buildDir --parallel $Jobs
if ($LASTEXITCODE -ne 0) { throw 'CrysisCoop build failed.' }
& (Join-Path $PSScriptRoot 'build-ui.ps1') -Configuration $Configuration
& (Join-Path $PSScriptRoot 'build-hud.ps1') -Configuration $Configuration
Write-Output "Package: $(Join-Path $buildDir 'package\CrysisCoop')"
# Documentation drift is reported on every build but never fails it.
& (Join-Path $PSScriptRoot 'check-docs.ps1') -Strict -Quiet
if ($LASTEXITCODE -ne 0) { Write-Warning 'Documentation is out of step with the code; fix what check-docs.ps1 reported above.' }
$global:LASTEXITCODE = 0
