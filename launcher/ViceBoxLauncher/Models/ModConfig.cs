using System.Collections.Generic;
using System.IO;

namespace ViceBoxLauncher.Models;

public enum ProxyKind
{
    Auto = 0,
    DirectX8_x86 = 1,
    DirectX11_x64 = 2,
    WindowCapture = 3,
    GameCapture = 4
}

public class GameItem
{
    public string Name { get; set; } = "";
    public string Subtitle { get; set; } = "";
    public string ExePath { get; set; } = "";
    public string Arguments { get; set; } = "";
    public ProxyKind ProxyKind { get; set; } = ProxyKind.Auto;
    public ProxyKind Capture => ProxyKind == ProxyKind.Auto
        ? Services.ModManagerService.DetectProxyKind(ExePath, Arguments) : ProxyKind;
    public bool RequiresProxy => Capture is ProxyKind.DirectX8_x86 or ProxyKind.DirectX11_x64;

    public bool ExeExists => !string.IsNullOrWhiteSpace(ExePath) && File.Exists(ExePath);
    public string? GameDir => string.IsNullOrWhiteSpace(ExePath) ? null : Path.GetDirectoryName(ExePath);
}

public class ModConfig
{
    public string Language { get; set; } = "ru";
    public string VcExe { get; set; } = "";
    public int ActiveGameIdx { get; set; } = 0;
    public int ShowLauncherOnSit { get; set; } = 1;
    public List<GameItem> Games { get; set; } = new();

    // TV & camera settings preserved verbatim
    public float TvX { get; set; } = 0.1750f;
    public float TvY { get; set; } = 0.1600f;
    public float TvW { get; set; } = 0.6600f;
    public float TvH { get; set; } = 0.6620f;
    public int Fullscreen { get; set; } = 0;
    public int Scanlines { get; set; } = 1;
    public int KeepAspect { get; set; } = 0;
    public int HasSavedSpot { get; set; } = 0;
    public float SpotRadius { get; set; } = 2.600f;
    public float SpotX { get; set; } = 0f;
    public float SpotY { get; set; } = 0f;
    public float SpotZ { get; set; } = 0f;
    public float CamX { get; set; } = 0f;
    public float CamY { get; set; } = 0f;
    public float CamZ { get; set; } = 0f;
    public float CamRx { get; set; } = 0f;
    public float CamRy { get; set; } = 0f;
    public float CamRz { get; set; } = 0f;
    public float CamFov { get; set; } = 50.0f;
    public int HasConsoleCam { get; set; } = 1;
    public float ConsoleCamX { get; set; } = -2352.6926f;
    public float ConsoleCamY { get; set; } = -5526.1851f;
    public float ConsoleCamZ { get; set; } = 6.6310f;

    // Performance & display
    public int AutoLaunchOnConsole { get; set; } = 1;
    public int Bink3dMode { get; set; } = 1;
    public int Enable2dOverlay { get; set; } = 0;
    public int VcFpsLimit { get; set; } = 30;
    public int FastBinkPath { get; set; } = 1;
    public int TvBrightness { get; set; } = 100;
    public int TvFpsStabilizer { get; set; } = 0;
    public int BlockNativeTvGames { get; set; } = 1;
    public int GamepadDirectMode { get; set; } = 1;

    // Keybinds (Win32 VK codes — conflict-free with VODKA & VISE)
    public uint KeyToggleVc { get; set; } = 36;    // Home
    public uint KeyMenu { get; set; } = 123;       // F12
    public uint KeyMode3d { get; set; } = 34;      // PgDn
    public uint KeyStopVc { get; set; } = 35;      // End
    public uint KeyFullscreen { get; set; } = 33;  // PgUp

    // Phone apps (VicePhone: TikTok & YouTube on Jason's phone)
    public PhoneConfig Phone { get; set; } = new();
}

public class PhoneConfig
{
    public bool Enabled { get; set; } = true;
    public string TikTokUrl { get; set; } = "https://www.tiktok.com/foryou";
    public string ShortsUrl { get; set; } = "https://www.youtube.com/shorts";
    public string YoutubeUrl { get; set; } = "https://m.youtube.com";
    public int YoutubeStartShorts { get; set; } = 1; // 1 = Shorts, 0 = Full mobile YouTube
    public string ProxyServer { get; set; } = "";
    public int UseGpu { get; set; } = 1;
    public int ToggleKey { get; set; } = 0x78; // F9
    public int LoginKey { get; set; } = 0x79;  // F10
    public int MouseKey { get; set; } = 0x76;  // F7
    public float MouseSens { get; set; } = 0.75f;
    public float ZoomScale { get; set; } = 1.55f;
    public int ShowHints { get; set; } = 1;
    public int ShowPerf { get; set; } = 0;
    public float RectOffX { get; set; } = 0.0f;
    public float RectOffY { get; set; } = 0.0f;
    public float RectOffW { get; set; } = 0.0f;
    public float RectOffH { get; set; } = 0.0f;
}

public enum UpdateSourceMode
{
    Auto = 0,       // GitHub primary -> GTAHub mirror fallback
    GitHubOnly = 1, // github.com/spermobak-dev/ViceBox
    GtaHubOnly = 2  // git.gtahub.st/spermobak/ViceBox
}

public class LauncherPrefs
{
    public string VodkaDir { get; set; } = "";
    public string Language { get; set; } = "ru";
    public bool AutoCheckUpdates { get; set; } = true;
    public UpdateSourceMode UpdateSource { get; set; } = UpdateSourceMode.Auto;
}

public enum ModInstallState
{
    InvalidVodkaDir,
    ViseMissing,
    NotInstalled,
    Enabled,
    Disabled
}
