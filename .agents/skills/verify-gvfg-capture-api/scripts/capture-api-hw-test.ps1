<#
Builds capture_api_hw_test.cpp against one GVFG SDK build and runs it on a PC with a GVFG card and a live signal
on channel 0. No other program may hold the card while it runs.

  powershell -NoProfile -ExecutionPolicy Bypass -File .agents\skills\verify-gvfg-capture-api\scripts\capture-api-hw-test.ps1 [-GvfgBuildDir GVFG_SDK\build_release] [-EventSeconds 300]

Without -EventSeconds it runs phases A-C (about 1 minute). With -EventSeconds it runs phase D only: unplug and
replug the input within that time. The build dir must contain bin\gvfg.dll and lib\gvfg.lib.
Exit codes are the program's: 0 all checks passed, 1 a check failed, 2 not verifiable here, 3 build failed.
#>
param([string]$GvfgBuildDir = 'GVFG_SDK\build_release', [int]$EventSeconds = 0)
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..\..')).Path
$sdk = Join-Path $repo 'GVFG_SDK\sdk\gvfg'
$build = (Resolve-Path (Join-Path $repo $GvfgBuildDir)).Path
foreach ($f in 'bin\gvfg.dll', 'lib\gvfg.lib') {
    if (-not (Test-Path (Join-Path $build $f))) { Write-Host "Missing $f in $build"; exit 3 }
}
$holders = Get-Process qt6_viewer, GVFG_CardTest, gvfg_qt_preview -ErrorAction SilentlyContinue
if ($holders) { Write-Host "Close $($holders.ProcessName -join ', ') first: the card is exclusive."; exit 2 }

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs = & $vswhere -products * -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$env:PATH = (Split-Path $vswhere) + ';' + $env:PATH
cmd /c "`"$(Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat')`" >nul 2>&1 && set" | ForEach-Object {
    if ($_ -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($matches[1], $matches[2]) }
}

$out = Join-Path $env:TEMP ('gvfg-capture-api-test-' + (Split-Path $build -Leaf))
New-Item -ItemType Directory -Force $out | Out-Null
$exe = Join-Path $out 'capture_api_hw_test.exe'
$compile = & cl.exe /nologo /std:c++17 /EHsc /O2 /W4 /utf-8 "/I$sdk\include" (Join-Path $PSScriptRoot 'capture_api_hw_test.cpp') `
    "/Fe:$exe" "/Fo:$out\\" /link "/LIBPATH:$build\lib" gvfg.lib
if ($LASTEXITCODE -ne 0) { $compile; Write-Host 'Compile failed'; exit 3 }

$env:PATH = (Join-Path $build 'bin') + ';' + $env:PATH
Write-Host "SDK build: $build"
if ($EventSeconds -gt 0) { & $exe --events $EventSeconds } else { & $exe }
exit $LASTEXITCODE
