param(
    [Alias("VodkaDir")]
    [string]$RunnerDir = "C:\Games\VODKA",
    [string]$GameExe = ""
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$build = Join-Path $root "build"

Write-Host "=== ViceBox Console Mod Installer (GTA VI: VODKA / Vodka Continued / TEQUILA / LARP / Anachronic + VISE) ===" -ForegroundColor Cyan

if (Get-Process -Name "vodka","vodka-continued","vodka_continued","tequila","larp","lmb","larpcity","larp-more-better","anachronic","flamingo","FlamingoLauncher" -ErrorAction SilentlyContinue) {
    Write-Host "[!] Please close GTA VI runner before installing!" -ForegroundColor Red
    exit 1
}

if (-not (Test-Path (Join-Path $RunnerDir "vise_core.dll"))) {
    throw "VISE (vise_core.dll) not found in: $RunnerDir. Pass -RunnerDir <path> or use ViceBoxLauncher.exe!"
}

$VodkaDir = $RunnerDir

if (-not (Test-Path (Join-Path $build "vc_console.asi"))) {
    throw "Compiled vc_console.asi not found in $build. Run .\build.ps1 first!"
}

# 1. Ensure enable_overlay = true in vise.ini
$iniPath = Join-Path $VodkaDir "vise.ini"
if (Test-Path $iniPath) {
    $lines = Get-Content -LiteralPath $iniPath
    $hasOverlay = $false
    $updated = @()
    foreach ($l in $lines) {
        if ($l -match '^\s*enable_overlay\s*=') {
            $updated += "enable_overlay = true"
            $hasOverlay = $true
        } else {
            $updated += $l
        }
    }
    if (-not $hasOverlay) { $updated += "enable_overlay = true" }
    Set-Content -LiteralPath $iniPath -Value $updated -Encoding UTF8
} else {
@"
[vise]
tick_hz = 60
game_tick = frame
log_level = info
enable_luau_watch = true
enable_overlay = true
"@ | Set-Content -LiteralPath $iniPath -Encoding UTF8
}

# 2. Install vc_console.asi
$pluginsDir = Join-Path $VodkaDir "plugins"
New-Item -ItemType Directory -Force -Path $pluginsDir | Out-Null
Copy-Item -LiteralPath (Join-Path $build "vc_console.asi") -Destination (Join-Path $pluginsDir "vc_console.asi") -Force

$disabledAsi = Join-Path $pluginsDir ".disabled\vc_console.asi"
if (Test-Path $disabledAsi) { Remove-Item -LiteralPath $disabledAsi -Force }

$dstIni = Join-Path $pluginsDir "vc_console.ini"
if (-not (Test-Path $dstIni) -and (Test-Path (Join-Path $root "vc_console.example.ini"))) {
    Copy-Item -LiteralPath (Join-Path $root "vc_console.example.ini") -Destination $dstIni -Force
}

# 3. Optionally install proxy DLLs next to -GameExe
if ($GameExe -and (Test-Path $GameExe)) {
    $gameDir = Split-Path -Parent $GameExe
    $bytes = [System.IO.File]::ReadAllBytes($GameExe)
    $peOff = [BitConverter]::ToInt32($bytes, 0x3C)
    $machine = [BitConverter]::ToUInt16($bytes, $peOff + 4)
    if ($machine -eq 0x014C) {
        Write-Host "Installing 32-bit DX8 proxies (d3d8.dll, dinput8.dll) -> $gameDir" -ForegroundColor Yellow
        Copy-Item -LiteralPath (Join-Path $build "d3d8.dll") -Destination (Join-Path $gameDir "d3d8.dll") -Force
        Copy-Item -LiteralPath (Join-Path $build "dinput8.dll") -Destination (Join-Path $gameDir "dinput8.dll") -Force
    } else {
        Write-Host "Installing 64-bit DX11 proxy (dxgi.dll) -> $gameDir" -ForegroundColor Yellow
        Copy-Item -LiteralPath (Join-Path $build "dxgi.dll") -Destination (Join-Path $gameDir "dxgi.dll") -Force
    }
}

Write-Host ""
Write-Host "Done! Use build\ViceBoxLauncher.exe to manage games, language, settings, and enable/disable the mod." -ForegroundColor Green
