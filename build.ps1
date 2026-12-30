param(
    [switch]$SkipLauncher,
    [switch]$SelfContained,
    [string]$ViseSdkInclude = ""
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$build = Join-Path $root "build"

# Auto-locate VISE SDK include directory
if (-not $ViseSdkInclude) {
    $sdkCandidate = Get-ChildItem -Path (Join-Path $root "sdk") -Recurse -Filter "vise.hpp" -ErrorAction SilentlyContinue |
        Select-Object -First 1 -ExpandProperty DirectoryName
    if ($sdkCandidate) {
        $ViseSdkInclude = $sdkCandidate
    }
}
if (-not $ViseSdkInclude -or -not (Test-Path (Join-Path $ViseSdkInclude "vise.hpp"))) {
    throw "VISE SDK headers (vise.hpp) not found! Extract VISE Developer SDK into .\sdk\ or pass -ViseSdkInclude <path>."
}

New-Item -ItemType Directory -Force -Path $build | Out-Null

# Locate zig.exe
$zig = Get-ChildItem "$root\tools\zig\*\zig.exe" -ErrorAction SilentlyContinue | Select-Object -ExpandProperty FullName -First 1
if (-not $zig) {
    $zig = Get-Command zig -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source -ErrorAction SilentlyContinue
}
if (-not $zig) {
    $candidates = @(
        "$env:LOCALAPPDATA\Microsoft\WinGet\Links\zig.exe"
    ) + (Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\zig.zig*" -Recurse -Filter "zig.exe" -ErrorAction SilentlyContinue | Select-Object -ExpandProperty FullName)
    $zig = $candidates | Where-Object { Test-Path $_ } | Select-Object -First 1
}
if (-not $zig) {
    throw "zig.exe not found! Install via: winget install --exact --id zig.zig"
}
Write-Host "Using zig: $zig" -ForegroundColor Cyan
Write-Host "Using VISE SDK: $ViseSdkInclude" -ForegroundColor Cyan

# 1. Build 32-bit d3d8.dll proxy (DirectX 8 games, e.g., GTA: Vice City)
Write-Host "[1/7] Building 32-bit d3d8.dll..." -ForegroundColor Yellow
& $zig c++ -target x86-windows-gnu -std=c++17 -O2 -shared `
    "$root\src\vc_proxy\d3d8_proxy.cpp" `
    "$root\src\vc_proxy\d3d8.def" `
    -o "$build\d3d8.dll" `
    -luser32 -lkernel32 -lwinmm
if ($LASTEXITCODE -ne 0) { throw "d3d8.dll build failed ($LASTEXITCODE)" }

# 2. Build 32-bit dinput8.dll proxy
Write-Host "[2/7] Building 32-bit dinput8.dll..." -ForegroundColor Yellow
& $zig c++ -target x86-windows-gnu -std=c++17 -O2 -shared `
    "$root\src\vc_proxy\dinput8_proxy.cpp" `
    "$root\src\vc_proxy\dinput8.def" `
    -o "$build\dinput8.dll" `
    -luser32 -lkernel32
if ($LASTEXITCODE -ne 0) { throw "dinput8.dll build failed ($LASTEXITCODE)" }

# 3. Build 64-bit dxgi.dll proxy (DirectX 11 / Unity games)
Write-Host "[3/7] Building 64-bit dxgi.dll..." -ForegroundColor Yellow
& $zig c++ -target x86_64-windows-gnu -std=c++17 -O2 -shared `
    "$root\src\dx11_proxy\dxgi_proxy.cpp" `
    "$root\src\dx11_proxy\dxgi.def" `
    -o "$build\dxgi.dll" `
    -luser32 -lkernel32 -lwinmm -luuid
if ($LASTEXITCODE -ne 0) { throw "dxgi.dll build failed ($LASTEXITCODE)" }

# 4. Build 64-bit vc_console.asi VISE plugin (3D TV Console)
Write-Host "[4/7] Building 64-bit vc_console.asi..." -ForegroundColor Yellow
& $zig c++ -target x86_64-windows-gnu -std=c++20 -O2 -shared `
    -I"$ViseSdkInclude" `
    "$root\src\vise_plugin\vc_console.cpp" `
    -o "$build\vc_console.asi" `
    -luser32 -lkernel32 -lshell32 -lgdi32 -ldwmapi
if ($LASTEXITCODE -ne 0) { throw "vc_console.asi build failed ($LASTEXITCODE)" }

# 5. Build 64-bit vice_phone.asi VISE plugin (TikTok & YouTube on Jason's Phone)
Write-Host "[5/7] Building 64-bit vice_phone.asi..." -ForegroundColor Yellow
& $zig c++ -target x86_64-windows-gnu -std=c++20 -O2 -shared `
    -I"$ViseSdkInclude" `
    "$root\src\vice_phone\vice_phone.cpp" `
    -o "$build\vice_phone.asi" `
    -luser32 -lkernel32
if ($LASTEXITCODE -ne 0) { throw "vice_phone.asi build failed ($LASTEXITCODE)" }

$dotnet = Get-Command dotnet -ErrorAction SilentlyContinue
$scFlag = if ($SelfContained) { "true" } else { "false" }

# 6. Build VicePhoneWeb.exe (Slim WebView2 Host for TikTok & YouTube)
if ($dotnet) {
    Write-Host "[6/7] Building VicePhoneWeb.exe (Slim WebView2 Host)..." -ForegroundColor Yellow
    $phoneProj = Join-Path $root "tools\VicePhoneWeb\VicePhoneWeb.csproj"
    & dotnet publish $phoneProj -c Release -r win-x64 -p:SelfContained=$scFlag -p:PublishSingleFile=true -p:IncludeNativeLibrariesForSelfExtract=true -p:DebugType=none -o "$build"
    if ($LASTEXITCODE -ne 0) { throw "VicePhoneWeb build failed ($LASTEXITCODE)" }
    Get-ChildItem "$build\Microsoft.Web.WebView2.*.xml" -ErrorAction SilentlyContinue | Remove-Item -Force
} else {
    Write-Host "[6/7] Skipping VicePhoneWeb (dotnet SDK not found)." -ForegroundColor DarkYellow
}

# 7. Build WPF GUI Launcher (ViceBoxLauncher.exe)
if (-not $SkipLauncher) {
    if ($dotnet) {
        Write-Host "[7/7] Building ViceBoxLauncher.exe (WPF GUI)..." -ForegroundColor Yellow
        $launcherProj = Join-Path $root "launcher\ViceBoxLauncher\ViceBoxLauncher.csproj"
        & dotnet publish $launcherProj -c Release -r win-x64 -p:SelfContained=$scFlag -p:PublishSingleFile=true -p:IncludeNativeLibrariesForSelfExtract=true -p:DebugType=none -o "$build"
        if ($LASTEXITCODE -ne 0) { throw "ViceBoxLauncher build failed ($LASTEXITCODE)" }
    } else {
        Write-Host "[7/7] Skipping ViceBoxLauncher (dotnet SDK not found)." -ForegroundColor DarkYellow
    }
}

# Copy clean example configs to build/
$exampleIni = Join-Path $root "vc_console.example.ini"
if (Test-Path $exampleIni) {
    Copy-Item -LiteralPath $exampleIni -Destination (Join-Path $build "vc_console.ini") -Force
}
$examplePhoneIni = Join-Path $root "vice_phone.example.ini"
if (Test-Path $examplePhoneIni) {
    Copy-Item -LiteralPath $examplePhoneIni -Destination (Join-Path $build "vice_phone.ini") -Force
}

Write-Host ""
Write-Host "Build complete! Output in: $build" -ForegroundColor Green
Get-ChildItem "$build" | Where-Object { $_.Extension -in ".asi",".dll",".exe",".ini" } | Select-Object Name, Length
