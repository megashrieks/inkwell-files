# Exercise Debug Files' Windows CLI entry point: capture-only guard, flag hints,
# deterministic --screenshot captures across processes, error handling, and paths > MAX_PATH.
# Release CLI hygiene is verified separately by tests\check_release_hygiene.ps1.
param(
    [string]$Exe = (Join-Path (Split-Path -Parent $PSScriptRoot) 'build\debug\files.exe')
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$guardName = 'IW_FILES_CAPTURE_ONLY_V1'

if (-not (Test-Path -LiteralPath $Exe)) {
    throw "Debug binary not found: $Exe (run build.bat debug first)"
}
$exePath = (Resolve-Path -LiteralPath $Exe).Path
$raw = [IO.File]::ReadAllBytes($exePath)
if (-not [Text.Encoding]::ASCII.GetString($raw).Contains($guardName + [char]0)) {
    throw "Refusing image: missing capture-only guard ($guardName). Pass a debug build."
}

$sha = [Security.Cryptography.SHA256]::Create()
$case = Join-Path $root ("build\files-cli-" + [guid]::NewGuid())
$null = New-Item -ItemType Directory -Path $case -Force

function Invoke-Files([string]$arguments, [int]$expected) {
    $info = [Diagnostics.ProcessStartInfo]::new($exePath, $arguments)
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.WorkingDirectory = $case
    $info.EnvironmentVariables[$guardName] = '1'
    $profilePath = Join-Path $case 'unused-profile'
    foreach ($key in 'USERPROFILE', 'HOME', 'APPDATA', 'LOCALAPPDATA') {
        $info.EnvironmentVariables[$key] = $profilePath
    }
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    $p = [Diagnostics.Process]::Start($info)
    try {
        $stdout = $p.StandardOutput.ReadToEndAsync()
        $stderr = $p.StandardError.ReadToEndAsync()
        if (-not $p.WaitForExit(120000)) {
            $p.Kill()
            $p.WaitForExit()
            throw "files did not exit: $arguments"
        }
        if ($p.ExitCode -ne $expected) {
            throw "files returned $($p.ExitCode), expected ${expected} for '$arguments': $($stderr.Result)"
        }
        if (Test-Path -LiteralPath $profilePath) {
            throw "files created a profile or settings directory: $arguments"
        }
        return [pscustomobject]@{ Stdout = $stdout.Result; Stderr = $stderr.Result }
    } finally {
        $p.Dispose()
    }
}

try {
    # Guarded interactive startup exits 3 without creating settings or opening a window.
    $r = Invoke-Files '' 3
    if ($r.Stderr -notmatch 'capture-only mode refused interactive startup') {
        throw "Missing capture guard on bare invocation: $($r.Stderr)"
    }
    $r = Invoke-Files '--theme graphite-lime --mode dark' 3
    if ($r.Stderr -notmatch 'capture-only mode refused interactive startup') {
        throw "Theme flags did not reach capture guard: $($r.Stderr)"
    }

    # Unknown option and bad flag hints exit 2 cleanly.
    $r = Invoke-Files '--misspelled-screenshot' 2
    if ($r.Stderr -notmatch 'unknown option:\s+--misspelled-screenshot') {
        throw "Unknown option diagnostic unexpected: $($r.Stderr)"
    }
    $r = Invoke-Files '--theme dark' 2
    if ($r.Stderr -notmatch 'unknown theme "dark" \(the mode is --mode dark\)') {
        throw "Old theme flag hint missing: $($r.Stderr)"
    }
    $r = Invoke-Files '--theme "Graphite Lime"' 2
    if ($r.Stderr -notmatch 'ids are lowercase with hyphens: --theme graphite-lime') {
        throw "Theme name hint missing: $($r.Stderr)"
    }
    $r = Invoke-Files '--mode sepia' 2
    if ($r.Stderr -notmatch 'unknown mode "sepia"') {
        throw "Unknown mode diagnostic missing: $($r.Stderr)"
    }

    # --version and --help exit 0 cleanly.
    $r = Invoke-Files '--version' 0
    if ($r.Stdout -notmatch 'Inkwell Files\s+\S+') {
        throw "Unexpected --version output: $($r.Stdout)"
    }
    $r = Invoke-Files '--help' 0
    if ($r.Stdout -notmatch '--theme' -or $r.Stdout -notmatch '--mode') {
        throw "Unexpected --help output: $($r.Stdout)"
    }

    # Deterministic headless captures across two processes with Unicode filenames.
    Add-Type -AssemblyName System.Drawing
    $name = -join [char[]](0x627, 0x644, 0x627, 0x633, 0x645)
    $hashes = foreach ($route in 'list', 'grid', 'empty', 'palette', 'theme') {
        $pair = foreach ($i in 1, 2) {
            $png = Join-Path $case "$route $name $i.png"
            $null = Invoke-Files "--screenshot /$route `"$png`" --size 900x600 --scale 1.25" 0
            $image = [Drawing.Bitmap]::new($png)
            try {
                if ($image.Width -ne 1125 -or $image.Height -ne 750) {
                    throw "Wrong capture dimensions for ${route}: $($image.Width)x$($image.Height)"
                }
                $null = $image.GetPixel(0, 0)
            } finally {
                $image.Dispose()
            }
            [BitConverter]::ToString($sha.ComputeHash([IO.File]::ReadAllBytes($png)))
        }
        if ($pair[0] -ne $pair[1]) {
            throw "Non-repeatable Files $route capture: $pair"
        }
        $pair[0]
    }
    if (@($hashes | Select-Object -Unique).Count -ne 5) {
        throw 'Files fixtures rendered duplicate images'
    }

    $bad = Join-Path $case 'invalid.png'
    $r = Invoke-Files "--screenshot `"$case`" `"$bad`"" 2
    if ($r.Stderr -notmatch 'list, grid, empty, palette or theme' -or (Test-Path -LiteralPath $bad)) {
        throw "Invalid route diagnostic unexpected: $($r.Stderr)"
    }
    $r = Invoke-Files "--size 900x600 --screenshot grid `"$bad`"" 2
    if ($r.Stderr -notmatch '--screenshot must come first' -or (Test-Path -LiteralPath $bad)) {
        throw "Misplaced --screenshot diagnostic unexpected: $($r.Stderr)"
    }
    $missing = Join-Path $case 'missing\out.png'
    $r = Invoke-Files "--screenshot list `"$missing`"" 1
    if ($r.Stderr -notmatch 'cannot write' -or (Test-Path -LiteralPath $missing)) {
        throw "Write failure diagnostic unexpected: $($r.Stderr)"
    }

    # Absolute output path beyond MAX_PATH (verified and removed through \\?\).
    $long = Join-Path $case (('a' * 230) + '.png')
    if ($long.Length -le 260) {
        throw "Long output path is too short ($($long.Length)) to test MAX_PATH"
    }
    $null = Invoke-Files "--screenshot list `"$long`" --size 320x200" 0
    $bytes = [IO.File]::ReadAllBytes('\\?\' + $long)
    if ($bytes.Length -lt 8 -or $bytes[0] -ne 0x89 -or $bytes[1] -ne 0x50 -or $bytes[2] -ne 0x4E -or $bytes[3] -ne 0x47) {
        throw 'Long output path did not produce a valid PNG'
    }
    [IO.File]::Delete('\\?\' + $long)

    Write-Output 'Debug CLI tests PASSED: capture guard, flag hints, --version/--help, 5 repeatable scaled fixtures, error paths, and >MAX_PATH.'
} finally {
    $sha.Dispose()
    if (Test-Path -LiteralPath $case) {
        Remove-Item -LiteralPath $case -Recurse -Force
    }
}
