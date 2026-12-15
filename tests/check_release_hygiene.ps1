# Verify that the shipping Windows Release binary (build\release\files.exe) is strictly lean:
# no debug/dev/bench/capture flags or test harness symbols, no PDB or test binaries alongside it,
# and clean CLI behavior on --version, --help, and unknown options.
param(
    [string]$Exe = (Join-Path (Split-Path -Parent $PSScriptRoot) 'build\release\files.exe')
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

if (-not (Test-Path -LiteralPath $Exe)) {
    throw "Release binary not found: $Exe"
}
$item = Get-Item -LiteralPath $Exe
if ($item.Length -le 0) {
    throw "Release binary is empty: $Exe"
}

$releaseDir = Split-Path -Parent $item.FullName
$pdbs = @(Get-ChildItem -LiteralPath $releaseDir -Filter '*.pdb' -ErrorAction SilentlyContinue)
if ($pdbs.Count -gt 0) {
    throw "Release directory contains PDB file(s): $($pdbs.Name -join ', ')"
}
$testBins = @(Get-ChildItem -LiteralPath $releaseDir -Filter '*test*' -File -ErrorAction SilentlyContinue)
if ($testBins.Count -gt 0) {
    throw "Release directory contains test binary/file(s): $($testBins.Name -join ', ')"
}

$raw = [IO.File]::ReadAllBytes($item.FullName)
$ascii = [Text.Encoding]::ASCII.GetString($raw)
$forbidden = @(
    '--screenshot',
    '--bench',
    '--bench-folder',
    '--fresh',
    '--cpu',
    '--theme',
    '--mode',
    'IW_FILES_CAPTURE_ONLY_V1',
    'capture-only',
    'build\debug\',
    'get_by_test_id',
    'query_all_by_role',
    'test_files'
)
$found = @()
foreach ($needle in $forbidden) {
    if ($ascii.Contains($needle)) {
        $found += $needle
    }
}
if ($found.Count -gt 0) {
    throw "Release binary contains forbidden string(s): $($found -join ', ')"
}

$work = Join-Path $root ("build\hygiene-" + [guid]::NewGuid())
$null = New-Item -ItemType Directory -Path $work -Force

function Invoke-Release([string]$arguments) {
    $info = [Diagnostics.ProcessStartInfo]::new($item.FullName, $arguments)
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.WorkingDirectory = $work
    $profilePath = Join-Path $work 'unused-profile'
    foreach ($key in 'USERPROFILE', 'HOME', 'APPDATA', 'LOCALAPPDATA') {
        $info.EnvironmentVariables[$key] = $profilePath
    }
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    $p = [Diagnostics.Process]::Start($info)
    try {
        $outTask = $p.StandardOutput.ReadToEndAsync()
        $errTask = $p.StandardError.ReadToEndAsync()
        if (-not $p.WaitForExit(30000)) {
            $p.Kill()
            $p.WaitForExit()
            throw "Release binary did not exit within 30s: $arguments"
        }
        return [pscustomobject]@{
            ExitCode = $p.ExitCode
            Stdout   = $outTask.Result
            Stderr   = $errTask.Result
        }
    } finally {
        $p.Dispose()
    }
}

try {
    # 1. --screenshot must exit 2, create no file, and never mention debug or build\debug.
    $outPng = Join-Path $work 'out.png'
    $r = Invoke-Release "--screenshot list `"$outPng`""
    if ($r.ExitCode -ne 2) {
        throw "--screenshot exited $($r.ExitCode), expected 2 (stderr: $($r.Stderr))"
    }
    if (Test-Path -LiteralPath $outPng) {
        throw "Release binary created $outPng for --screenshot"
    }
    if ($r.Stderr -match '(?i)debug|build\\debug') {
        throw "--screenshot stderr leaked debug guidance: $($r.Stderr)"
    }
    if ($r.Stderr -notmatch 'unknown option:\s+--screenshot') {
        throw "--screenshot stderr missing clean unknown option message: $($r.Stderr)"
    }

    # 2. --bench must exit 2 and usage must not mention --bench as a supported option.
    $r = Invoke-Release '--bench'
    if ($r.ExitCode -ne 2) {
        throw "--bench exited $($r.ExitCode), expected 2 (stderr: $($r.Stderr))"
    }
    if ($r.Stderr -notmatch 'unknown option:\s+--bench') {
        throw "--bench stderr missing clean unknown option message: $($r.Stderr)"
    }
    $errLines = @($r.Stderr -split "`r?`n")
    $usageTail = ($errLines | Select-Object -Skip 1) -join "`n"
    if ($usageTail -match '(?i)bench|screenshot|theme|mode') {
        throw "--bench usage leaked dev/debug flags: $usageTail"
    }

    # 3. --version must exit 0 and print version.
    $r = Invoke-Release '--version'
    if ($r.ExitCode -ne 0) {
        throw "--version exited $($r.ExitCode), expected 0 (stderr: $($r.Stderr))"
    }
    $verOut = ($r.Stdout + $r.Stderr).Trim()
    if ($verOut -notmatch 'Inkwell Files\s+\S+') {
        throw "--version output unexpected: '$verOut'"
    }

    # 4. --help must exit 0, list --system-title-bar, and never mention dev/debug flags.
    $r = Invoke-Release '--help'
    if ($r.ExitCode -ne 0) {
        throw "--help exited $($r.ExitCode), expected 0 (stderr: $($r.Stderr))"
    }
    $helpOut = $r.Stdout + $r.Stderr
    if ($helpOut -notmatch '--system-title-bar') {
        throw "--help output missing --system-title-bar: $helpOut"
    }
    if ($helpOut -match '--theme|--mode|--screenshot|--bench|capture-only') {
        throw "--help output leaked dev/debug flags: $helpOut"
    }

    # 5. --theme and --mode must exit 2 as unknown options in Release.
    foreach ($flag in @('--theme', '--mode')) {
        $r = Invoke-Release "$flag blue"
        if ($r.ExitCode -ne 2) {
            throw "$flag exited $($r.ExitCode), expected 2 (stderr: $($r.Stderr))"
        }
        if ($r.Stderr -notmatch "unknown option:\s+$flag") {
            throw "$flag stderr missing clean unknown option message: $($r.Stderr)"
        }
    }

    Write-Output "Release hygiene PASSED: $($item.FullName) ($($item.Length) bytes, version: $verOut)"
} finally {
    if (Test-Path -LiteralPath $work) {
        Remove-Item -LiteralPath $work -Recurse -Force
    }
}
