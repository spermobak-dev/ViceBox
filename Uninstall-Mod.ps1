param(
    [Alias("VodkaDir")]
    [string]$RunnerDir = "C:\Games\VODKA"
)

$ErrorActionPreference = 'Stop'

Write-Host "=== ViceBox Console & Phone Mod Uninstaller ===" -ForegroundColor Cyan

if (Get-Process -Name "vodka","vodka-continued","vodka_continued","tequila","larp","lmb","larpcity","larp-more-better","anachronic","flamingo","FlamingoLauncher" -ErrorAction SilentlyContinue) {
    Write-Host "[!] Please close GTA VI runner before uninstalling!" -ForegroundColor Red
    exit 1
}

$VodkaDir = $RunnerDir

foreach ($p in @(
    (Join-Path $VodkaDir "plugins\vc_console.asi"),
    (Join-Path $VodkaDir "plugins\.disabled\vc_console.asi"),
    (Join-Path $VodkaDir "plugins\vc_console.ini"),
    (Join-Path $VodkaDir "plugins\vice_phone.asi"),
    (Join-Path $VodkaDir "plugins\.disabled\vice_phone.asi"),
    (Join-Path $VodkaDir "plugins\VicePhoneWeb.exe"),
    (Join-Path $VodkaDir "plugins\vice_phone.ini")
)) {
    if (Test-Path -LiteralPath $p) {
        Remove-Item -LiteralPath $p -Force
        Write-Host "Removed: $p" -ForegroundColor Yellow
    }
}

Write-Host "Done! VISE and your game saves were not touched." -ForegroundColor Green
Write-Host "Tip: Use ViceBoxLauncher.exe to also remove proxy DLLs from individual game folders." -ForegroundColor Gray
