<#
Model-checks GVFG_SDK/sdk/gvfg/formal/CaptureFrameHold.tla with TLC and compares every config with its expected result.
Also reports whether the covered code changed since the sync commit (then the model needs another look).

  powershell -NoProfile -ExecutionPolicy Bypass -File .agents\skills\verify-gvfg-frame-hold\scripts\check.ps1 [-Only MC_Contract] [-Install]
  powershell -NoProfile -ExecutionPolicy Bypass -File .agents\skills\verify-gvfg-frame-hold\scripts\check.ps1 -Trace MC_Mut_NoRunGeneration

-Trace <config> runs one config and prints its counterexample as a table: each step's action and the variables it changed.
Map each action to code with the table in SKILL.md.

Exit 0: every config matched its expectation and the covered code is unchanged since the sync commit.
1: a mismatch (read the log it names). 2: Java or TLA+ tools missing.
3: expectations met, but covered code changed since the sync commit, so update the model first (SKILL.md).

tla2tools.jar is looked up in $env:TLA2TOOLS_JAR, then GVFG_SDK\sdk\gvfg\formal\tools (git-ignored, inside the
workspace so sandboxed agents can read it), then %USERPROFILE%\.tools\tla. -Install downloads the pinned v1.7.4
(SHA256 checked) into formal\tools. Java must be installed separately, e.g.
winget install --id EclipseAdoptium.Temurin.21.JDK -e.
#>
param([string[]]$Only, [switch]$Install, [string]$Trace)
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..\..')).Path
$formal = Join-Path $repo 'GVFG_SDK\sdk\gvfg\formal'
$outDir = Join-Path $formal 'out'

# ---- tools -----------------------------------------------------------------
$jarVersion = '1.7.4'
$jarName = "tla2tools-$jarVersion.jar"
$jarSha256 = '936A262061C914694DFD669A543BE24573C45D5AA0FF20A8B96B23D01E050E88'
$workspaceJar = Join-Path $formal "tools\$jarName"
$jar = @($env:TLA2TOOLS_JAR, $workspaceJar, (Join-Path $env:USERPROFILE ".tools\tla\$jarName")) |
    Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
if (-not $jar) {
    if (-not $Install) { Write-Host "Missing $jarName. Rerun with -Install (downloads ~2 MB from github.com/tlaplus into $workspaceJar)."; exit 2 }
    New-Item -ItemType Directory -Force (Split-Path $workspaceJar) | Out-Null
    Invoke-WebRequest -UseBasicParsing -OutFile $workspaceJar `
        -Uri "https://github.com/tlaplus/tlaplus/releases/download/v$jarVersion/tla2tools.jar"
    $jar = $workspaceJar
}
if ((Get-FileHash $jar -Algorithm SHA256).Hash -ne $jarSha256) { Write-Host "SHA256 mismatch for $jar"; exit 2 }

$java = $null
if ($env:JAVA_HOME -and (Test-Path "$env:JAVA_HOME\bin\java.exe")) { $java = "$env:JAVA_HOME\bin\java.exe" }
if (-not $java) {
    $java = Get-ChildItem 'C:\Program Files\Eclipse Adoptium' -Directory -ErrorAction SilentlyContinue |
        Sort-Object Name -Descending | ForEach-Object { Join-Path $_.FullName 'bin\java.exe' } |
        Where-Object { Test-Path $_ } | Select-Object -First 1
}
if (-not $java) { $java = (Get-Command java -ErrorAction SilentlyContinue).Source }
if (-not $java) { Write-Host 'Java not found. Install it: winget install --id EclipseAdoptium.Temurin.21.JDK -e'; exit 2 }

# ---- expectations ----------------------------------------------------------
# Pass        : TLC must report "No error has been found".
# Violation:X : TLC must report invariant X violated (mutations prove the check can fail; findings are known bugs).
$expect = [ordered]@{
    'MC_Contract'             = 'Pass'                           # shipped code, app quiesces reader before stop/start
    'MC_ConcurrentReader'     = 'Pass'                           # shipped code, reader runs across stop->start (F1 fixed)
    'MC_Mut_NoRestartWait'    = 'Violation:HeldFrameIsCurrent'   # mutation: restart does not wait for frame_held_
    'MC_Mut_NoRecoveryCheck'  = 'Violation:HeldFrameIsCurrent'   # mutation: capture ignores recovery_pending_/generation
    'MC_Mut_NoRunGeneration'  = 'Violation:HeldFrameIsCurrent'   # mutation: delivery checks only running (F1, code before the fix)
    'MC_Mut_NoRunningRecheck' = 'Violation:ReleaseWillSucceed'   # mutation: delivery checks only the run generation
}

function Invoke-Tlc([string]$Config) {
    $log = Join-Path $outDir "$Config.log"
    $meta = Join-Path $outDir "meta-$Config"
    # One worker keeps the search order, and so the first violated invariant, the same on every run.
    & $java -XX:+UseParallelGC -cp $jar tlc2.TLC -config "$Config.cfg" -metadir $meta -workers 1 -cleanup CaptureFrameHold.tla 2>&1 |
        ForEach-Object { "$_" } | Set-Content -Encoding UTF8 $log
    Remove-Item -Recurse -Force $meta -ErrorAction SilentlyContinue
    return $log
}

function Show-Trace([string]$LogPath) {
    # TLC prints each state as "State N: <Action ...>" followed by "/\ var = value" lines.
    $text = Get-Content $LogPath
    $violation = $text | Where-Object { $_ -match 'Invariant \w+ is violated|Deadlock reached' } | Select-Object -First 1
    if (-not $violation) { 'No counterexample in ' + $LogPath + ' (the config passed or TLC failed; read the log).'; return }
    $violation.Trim()
    $prev = @{}; $cur = $null; $action = $null; $step = 0
    $states = New-Object System.Collections.ArrayList
    foreach ($line in $text) {
        if ($line -match '^State (\d+): <(\w+)') {
            if ($cur) { [void]$states.Add(@($step, $action, $cur)) }
            $step = [int]$matches[1]; $action = $matches[2]; $cur = [ordered]@{}
        }
        elseif ($cur -and $line -match '^/\\ (\w+) = (.+)$') { $cur[$matches[1]] = $matches[2] }
    }
    if ($cur) { [void]$states.Add(@($step, $action, $cur)) }
    foreach ($s in $states) {
        $vars = $s[2]
        $changed = foreach ($k in $vars.Keys) { if (-not $prev.Contains($k) -or $prev[$k] -ne $vars[$k]) { "$k=$($vars[$k])" } }
        '{0,3}  {1,-16} {2}' -f $s[0], $s[1], ($changed -join ' ')
        $prev = $vars
    }
}

New-Item -ItemType Directory -Force $outDir | Out-Null
Push-Location $formal
try {
    if ($Trace) {
        if (-not (Test-Path "$Trace.cfg")) { Write-Host "No config $Trace.cfg in $formal"; exit 2 }
        Show-Trace (Invoke-Tlc $Trace)
        exit 0
    }
    $failed = $false
    foreach ($cfg in $expect.Keys) {
        if ($Only -and $cfg -notin $Only) { continue }
        $sw = [Diagnostics.Stopwatch]::StartNew()
        $log = Invoke-Tlc $cfg
        $sw.Stop()
        $text = Get-Content $log -Raw
        $got = if ($text -match 'Model checking completed\. No error has been found') { 'Pass' }
               elseif ($text -match 'Invariant (\w+) is violated') { "Violation:$($matches[1])" }
               elseif ($text -match 'Deadlock reached') { 'Deadlock' }
               else { 'ToolError' }
        # TLC also prints progress lines with partial counts; the final summary is the last one.
        $final = [regex]::Matches($text, '(\d+) distinct states found')
        $states = if ($final.Count) { $final[$final.Count - 1].Groups[1].Value } else { '?' }
        $ok = $got -eq $expect[$cfg]
        if (-not $ok) { $failed = $true }
        '{0,-24} expected {1,-30} got {2,-30} {3,8} states {4,6:n1}s  {5}' -f $cfg, $expect[$cfg], $got, $states, $sw.Elapsed.TotalSeconds, $(if ($ok) { 'OK' } else { "MISMATCH -> $log" })
    }
}
finally { Pop-Location }

# ---- is the verification still in step with the code? ---------------------
$syncCommit = '1d89392'
$covered = @('GVFG_SDK/sdk/gvfg/src/gvfg_capture.cpp', 'GVFG_SDK/sdk/gvfg/src/gigabyte/gigabyte_capture_session.cpp',
             'GVFG_SDK/sdk/gvfg/src/gigabyte/gigabyte_capture_session.h')
$changed = git -C $repo diff --name-only $syncCommit -- @covered
if ($changed) {
    Write-Host "STALE: covered code changed since sync commit ${syncCommit}: $($changed -join ', ')"
    Write-Host "       Re-read the changed functions against the model before trusting a Pass (see SKILL.md, 'Keeping it in step')."
} else {
    Write-Host "In step: covered code unchanged since sync commit $syncCommit."
}

if ($failed) { 'RESULT: MISMATCH'; exit 1 }
# A pass against a model nobody re-checked after the code moved proves nothing about the new code.
if ($changed) { 'RESULT: STALE - expectations met by the model, but the model is not confirmed against the changed code'; exit 3 }
'RESULT: ALL EXPECTATIONS MET'
