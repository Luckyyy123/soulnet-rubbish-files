param([ValidateSet('Debug','Release')][string]$Configuration='Release')
$ErrorActionPreference='Stop'
$vswhere=Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$installation=& $vswhere -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if(-not $installation){throw 'Install the Visual Studio C++ desktop workload.'}
$cmake=Join-Path $installation 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
$ctest=Join-Path (Split-Path $cmake) 'ctest.exe'
Push-Location $PSScriptRoot
try {
    & $cmake --preset vs-insiders
    if($LASTEXITCODE){throw 'CMake configure failed'}
    & $cmake --build --preset $Configuration.ToLowerInvariant()
    if($LASTEXITCODE){throw 'Build failed'}
    & $ctest --preset $Configuration.ToLowerInvariant()
    if($LASTEXITCODE){throw 'Tests failed'}
} finally {Pop-Location}
