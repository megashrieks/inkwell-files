# Capture deterministic 1280x800 README screenshots using the Debug headless --screenshot command.
param(
    [string]$OutDir = (Join-Path (Split-Path -Parent $PSScriptRoot) 'build\screenshots'),
    [string]$Exe = (Join-Path (Split-Path -Parent $PSScriptRoot) 'build\debug\files.exe')
)
$ErrorActionPreference = 'Stop'

if (-not (Test-Path -LiteralPath $Exe)) {
    throw "Debug executable not found: $Exe (run build.bat debug first)"
}
$exePath = (Resolve-Path -LiteralPath $Exe).Path
$null = New-Item -ItemType Directory -Path $OutDir -Force
$outFull = (Resolve-Path -LiteralPath $OutDir).Path

$shots = @(
    @{ File = 'list-light.png';   Route = 'list';    Mode = 'light'; Theme = 'blue' },
    @{ File = 'list-dark.png';    Route = 'list';    Mode = 'dark';  Theme = 'blue' },
    @{ File = 'grid-light.png';   Route = 'grid';    Mode = 'light'; Theme = 'blue' },
    @{ File = 'grid-dark.png';    Route = 'grid';    Mode = 'dark';  Theme = 'blue' },
    @{ File = 'palette-dark.png'; Route = 'palette'; Mode = 'dark';  Theme = 'blue' },
    @{ File = 'theme-light.png';  Route = 'theme';   Mode = 'light'; Theme = 'blue' }
)

$pngMagic = [byte[]](0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A)

foreach ($s in $shots) {
    $dest = Join-Path $outFull $s.File
    if (Test-Path -LiteralPath $dest) {
        Remove-Item -LiteralPath $dest -Force
    }
    $args = "--screenshot $($s.Route) `"$dest`" --size 1280x800 --mode $($s.Mode) --theme $($s.Theme)"
    $info = [Diagnostics.ProcessStartInfo]::new($exePath, $args)
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.EnvironmentVariables['IW_FILES_CAPTURE_ONLY_V1'] = '1'
    $info.RedirectStandardError = $true
    $p = [Diagnostics.Process]::Start($info)
    try {
        $errTask = $p.StandardError.ReadToEndAsync()
        if (-not $p.WaitForExit(120000)) {
            $p.Kill()
            $p.WaitForExit()
            throw "Timed out capturing $($s.File)"
        }
        if ($p.ExitCode -ne 0) {
            throw "Failed to capture $($s.File) (exit $($p.ExitCode)): $($errTask.Result)"
        }
    } finally {
        $p.Dispose()
    }

    if (-not (Test-Path -LiteralPath $dest)) {
        throw "Screenshot was not written: $dest"
    }
    $bytes = [IO.File]::ReadAllBytes($dest)
    if ($bytes.Length -le 5120) {
        throw "Screenshot $($s.File) is unexpectedly small ($($bytes.Length) bytes)"
    }
    for ($i = 0; $i -lt $pngMagic.Length; $i++) {
        if ($bytes[$i] -ne $pngMagic[$i]) {
            throw "Screenshot $($s.File) does not start with PNG magic bytes"
        }
    }
    Write-Output ("Captured {0}: {1} bytes" -f $s.File, $bytes.Length)
}
