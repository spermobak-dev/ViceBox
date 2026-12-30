param(
    [Alias("VodkaDir")]
    [string]$RunnerDir = "C:\Games\VODKA",
    [string]$GameExe = "",
    [ValidateSet('auto','game','window','dx8','dx11')]
    [string]$CaptureMode = 'auto'
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$build = Join-Path $root "build"

Write-Host "=== ViceBox Console & Phone Mod Installer (GTA VI: VODKA / Vodka Continued / TEQUILA / LARP / Anachronic + VISE) ===" -ForegroundColor Cyan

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

# 2. Install vc_console.asi (3D TV Console)
$pluginsDir = Join-Path $VodkaDir "plugins"
New-Item -ItemType Directory -Force -Path $pluginsDir | Out-Null
Copy-Item -LiteralPath (Join-Path $build "vc_console.asi") -Destination (Join-Path $pluginsDir "vc_console.asi") -Force

$disabledAsi = Join-Path $pluginsDir ".disabled\vc_console.asi"
if (Test-Path $disabledAsi) { Remove-Item -LiteralPath $disabledAsi -Force }

$dstIni = Join-Path $pluginsDir "vc_console.ini"
if (-not (Test-Path $dstIni) -and (Test-Path (Join-Path $root "vc_console.example.ini"))) {
    Copy-Item -LiteralPath (Join-Path $root "vc_console.example.ini") -Destination $dstIni -Force
}

# 3. Install vice_phone.asi & VicePhoneWeb.exe (TikTok & YouTube on Jason's Phone)
$phoneAsi = Join-Path $build "vice_phone.asi"
$phoneWeb = Join-Path $build "VicePhoneWeb.exe"
if (Test-Path $phoneAsi) {
    Copy-Item -LiteralPath $phoneAsi -Destination (Join-Path $pluginsDir "vice_phone.asi") -Force
    $disabledPhone = Join-Path $pluginsDir ".disabled\vice_phone.asi"
    if (Test-Path $disabledPhone) { Remove-Item -LiteralPath $disabledPhone -Force }
}
if (Test-Path $phoneWeb) {
    Copy-Item -LiteralPath $phoneWeb -Destination (Join-Path $pluginsDir "VicePhoneWeb.exe") -Force
}
$dstPhoneIni = Join-Path $pluginsDir "vice_phone.ini"
if (-not (Test-Path $dstPhoneIni) -and (Test-Path (Join-Path $root "vice_phone.example.ini"))) {
    Copy-Item -LiteralPath (Join-Path $root "vice_phone.example.ini") -Destination $dstPhoneIni -Force
}

# 4. Optional proxy installation. Architecture alone cannot identify the renderer.
if ($GameExe -and (Test-Path -LiteralPath $GameExe -PathType Leaf)) {
    $GameExe = (Get-Item -LiteralPath $GameExe).FullName
    $gameDir = Split-Path -Parent $GameExe
    if ($CaptureMode -eq 'auto') {
        $CaptureMode = if ([IO.Path]::GetFileName($GameExe) -eq 'gta-vc.exe') { 'dx8' } else { 'game' }
        if (Test-Path -LiteralPath $dstIni) {
            $games = @{}
            foreach ($line in Get-Content -LiteralPath $dstIni -Encoding UTF8) {
                if ($line -match '^\s*game([0-7])_(exe|capture)\s*=\s*(.*?)\s*$') {
                    $games[$Matches[1] + $Matches[2]] = $Matches[3]
                }
            }
            foreach ($slot in 0..7) {
                $mode = $games["${slot}capture"]
                if ($games["${slot}exe"] -eq $GameExe -and $mode -in 'game','window','dx8','dx11') {
                    $CaptureMode = $mode
                    break
                }
            }
        }
    }
    if ($CaptureMode -in 'dx8','dx11') {
        $reader = [IO.BinaryReader]::new([IO.File]::OpenRead($GameExe))
        try {
            $reader.BaseStream.Position = 0x3C
            $reader.BaseStream.Position = $reader.ReadInt32()
            if ($reader.ReadUInt32() -ne 0x4550) { throw 'Invalid game executable' }
            $machine = $reader.ReadUInt16()
        } finally { $reader.Dispose() }
        if (($CaptureMode -eq 'dx8' -and $machine -ne 0x014C) -or
            ($CaptureMode -eq 'dx11' -and $machine -ne 0x8664)) {
            throw "Incompatible CPU architecture for $CaptureMode"
        }
    }
    if ($CaptureMode -eq 'dx8') {
        Write-Host "Installing 32-bit DX8 proxies (d3d8.dll, dinput8.dll) -> $gameDir" -ForegroundColor Yellow
        Copy-Item -LiteralPath (Join-Path $build "d3d8.dll") -Destination (Join-Path $gameDir "d3d8.dll") -Force
        Copy-Item -LiteralPath (Join-Path $build "dinput8.dll") -Destination (Join-Path $gameDir "dinput8.dll") -Force
    } elseif ($CaptureMode -eq 'dx11') {
        Write-Host "Installing 64-bit DX11 proxy (dxgi.dll) -> $gameDir" -ForegroundColor Yellow
        Copy-Item -LiteralPath (Join-Path $build "dxgi.dll") -Destination (Join-Path $gameDir "dxgi.dll") -Force
    } else {
        Write-Host "Window capture selected. No proxy DLLs needed. Manage the game entry in ViceBoxLauncher.exe." -ForegroundColor Gray
    }
}

Write-Host ""
Write-Host "Done! TikTok & YouTube are now installed on Jason's phone (and 3D TV console is ready)." -ForegroundColor Green
Write-Host "Use build\ViceBoxLauncher.exe to manage games, phone proxy/settings, language, and enable/disable the mod." -ForegroundColor Gray
