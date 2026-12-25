using System.Collections.Generic;
using System.IO;

namespace ViceBoxLauncher.Models;

public enum ProxyKind
{
    Auto = 0,
    DirectX8_x86 = 1,
    DirectX11_x64 = 2
}

public class GameItem
{
    public string Name { get; set; } = "";
    public string Subtitle { get; set; } = "";
    public string ExePath { get; set; } = "";
    public string Arguments { get; set; } = "";
    public ProxyKind ProxyKind { get; set; } = ProxyKind.Auto;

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

    // Keybinds (Win32 VK codes)
    public uint KeyToggleVc { get; set; } = 117;   // F6
    public uint KeyMenu { get; set; } = 118;       // F7
    public uint KeyMode3d { get; set; } = 119;     // F8
    public uint KeyStopVc { get; set; } = 120;     // F9
    public uint KeyFullscreen { get; set; } = 122; // F11
}

public class LauncherPrefs
{
    public string VodkaDir { get; set; } = "";
    public string Language { get; set; } = "ru";
}

public enum ModInstallState
{
    InvalidVodkaDir,
    ViseMissing,
    NotInstalled,
    Enabled,
    Disabled
}
