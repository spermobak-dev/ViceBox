using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.Json;
using ViceBoxLauncher.Models;

namespace ViceBoxLauncher.Services;

public class ModManagerService
{
    private static readonly string PrefsPath = Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
        "ViceBoxLauncher",
        "prefs.json");

    public string? ModBinariesDir { get; private set; }

    public ModManagerService()
    {
        ModBinariesDir = FindModBinariesDir();
    }

    public void RefreshBinariesDir()
    {
        ModBinariesDir = FindModBinariesDir();
    }

    private static string? FindModBinariesDir()
    {
        var baseDir = AppContext.BaseDirectory;
        var candidates = new List<string>
        {
            baseDir,
            Path.Combine(baseDir, "mod_files"),
            Path.Combine(baseDir, "build"),
            Path.GetFullPath(Path.Combine(baseDir, "..", "build")),
            Path.GetFullPath(Path.Combine(baseDir, "..", "..", "build")),
            Path.GetFullPath(Path.Combine(baseDir, "..", "..", "..", "build")),
            Path.GetFullPath(Path.Combine(baseDir, "..", "..", "..", "..", "build")),
            Path.GetFullPath(Path.Combine(baseDir, "..", "..", "..", "..", "..", "build"))
        };

        foreach (var dir in candidates)
        {
            if (Directory.Exists(dir) && File.Exists(Path.Combine(dir, "vc_console.asi")))
                return dir;
        }
        return null;
    }

    public bool HasCompiledBinaries =>
        !string.IsNullOrEmpty(ModBinariesDir) &&
        File.Exists(Path.Combine(ModBinariesDir, "vc_console.asi"));

    public LauncherPrefs LoadPrefs()
    {
        try
        {
            if (File.Exists(PrefsPath))
            {
                var json = File.ReadAllText(PrefsPath, Encoding.UTF8);
                var p = JsonSerializer.Deserialize<LauncherPrefs>(json);
                if (p != null) return p;
            }
        }
        catch { }

        var def = new LauncherPrefs
        {
            VodkaDir = AutoDetectVodkaDir() ?? "",
            Language = CultureInfo.CurrentUICulture.TwoLetterISOLanguageName.Equals("ru", StringComparison.OrdinalIgnoreCase) ? "ru" : "en"
        };
        return def;
    }

    public void SavePrefs(LauncherPrefs prefs)
    {
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(PrefsPath)!);
            var json = JsonSerializer.Serialize(prefs, new JsonSerializerOptions { WriteIndented = true });
            File.WriteAllText(PrefsPath, json, Encoding.UTF8);
        }
        catch { }
    }

    private static readonly (string Pattern, string DisplayName)[] KnownRunners =
    {
        ("vodka-continued*.exe", "Vodka Continued"),
        ("vodka_continued*.exe", "Vodka Continued"),
        ("vodka.exe", "VODKA"),
        ("tequila.exe", "TEQUILA"),
        ("larp-more-better*.exe", "LARP (LMB)"),
        ("lmb.exe", "LARP (LMB)"),
        ("larp.exe", "LARP"),
        ("larpcity*.exe", "LarpCity"),
        ("anachronic*.exe", "Anachronic"),
        ("flamingo*.exe", "Flamingo"),
        ("*vodka*.exe", "VODKA"),
        ("*tequila*.exe", "TEQUILA"),
        ("*larp*.exe", "LARP"),
        ("*anachronic*.exe", "Anachronic"),
    };

    private static readonly string[] IgnoredExePrefixes =
    {
        "unins", "install", "crash", "vc_console", "vicebox", "dxsetup", "vcredist", "game_scarlett"
    };

    public (string? ExePath, string RunnerName) DetectRunner(string? dir)
    {
        if (string.IsNullOrWhiteSpace(dir) || !Directory.Exists(dir))
            return (null, "Runner");

        var dirName = Path.GetFileName(dir.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar)) ?? "";
        bool dirHintsContinued = dirName.Contains("continued", StringComparison.OrdinalIgnoreCase);

        foreach (var (pattern, name) in KnownRunners)
        {
            try
            {
                var matches = Directory.GetFiles(dir, pattern, SearchOption.TopDirectoryOnly);
                if (matches.Length > 0)
                {
                    var finalName = (name == "VODKA" && dirHintsContinued) ? "Vodka Continued" : name;
                    return (matches[0], finalName);
                }
            }
            catch { }
        }

        // Fallback: if VISE (vise_core.dll) is present, accept any custom runner .exe in the folder
        if (File.Exists(Path.Combine(dir, "vise_core.dll")))
        {
            try
            {
                foreach (var exe in Directory.GetFiles(dir, "*.exe", SearchOption.TopDirectoryOnly))
                {
                    var fn = Path.GetFileNameWithoutExtension(exe).ToLowerInvariant();
                    if (!IgnoredExePrefixes.Any(p => fn.StartsWith(p)))
                        return (exe, Path.GetFileNameWithoutExtension(exe));
                }
            }
            catch { }
            return (null, "VISE Runner");
        }

        return (null, "Runner");
    }

    /// <summary>
    /// Returns the GUI executable to start when clicking "Launch".
    /// Prefers companion GUI launchers (e.g. vodka-launcher.exe) over CLI-only runners (vodka.exe).
    /// </summary>
    public (string? ExePath, string RunnerName) DetectLaunchTarget(string? dir)
    {
        var (runnerExe, runnerName) = DetectRunner(dir);
        if (string.IsNullOrWhiteSpace(dir) || !Directory.Exists(dir))
            return (runnerExe, runnerName);

        var guiLauncherPatterns = new[]
        {
            "vodka-launcher*.exe",
            "vodka_launcher*.exe",
            "tequila-launcher*.exe",
            "larp-launcher*.exe",
            "*-launcher*.exe"
        };

        foreach (var pattern in guiLauncherPatterns)
        {
            try
            {
                foreach (var match in Directory.GetFiles(dir, pattern, SearchOption.TopDirectoryOnly))
                {
                    var fn = Path.GetFileNameWithoutExtension(match).ToLowerInvariant();
                    if (!IgnoredExePrefixes.Any(p => fn.StartsWith(p)))
                        return (match, runnerName);
                }
            }
            catch { }
        }

        return (runnerExe, runnerName);
    }

    public string? AutoDetectVodkaDir()
    {
        var drives = DriveInfo.GetDrives().Where(d => d.IsReady && d.DriveType == DriveType.Fixed).Select(d => d.Name);
        var subPaths = new[]
        {
            "Games\\VODKA",
            "Games\\vodka-continued",
            "Games\\Vodka Continued",
            "Games\\TEQUILA",
            "Games\\LARP",
            "Games\\LMB",
            "Games\\Larp More Better",
            "Games\\LarpCity",
            "Games\\Anachronic",
            "Games\\FlamingoLauncher",
            "VODKA",
            "vodka-continued",
            "Vodka Continued",
            "TEQUILA",
            "LARP",
            "LMB",
            "Anachronic",
            "Games\\GTA VI\\VODKA",
            "Games\\GTA VI\\vodka-continued",
            "Games\\GTA VI\\TEQUILA",
            "Games\\GTA VI\\LARP",
            "Games\\GTA VI\\LMB",
            "GTA6\\VODKA",
            "GTA6\\vodka-continued",
            "GTA6\\TEQUILA",
            "GTA6\\LARP"
        };
        foreach (var drive in drives)
        {
            foreach (var sub in subPaths)
            {
                var path = Path.Combine(drive, sub);
                if (IsVodkaDirValid(path))
                    return path;
            }
        }
        return null;
    }

    public bool IsVodkaRunning(string? dir = null)
    {
        try
        {
            var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
            {
                "vodka", "vodka-continued", "vodka_continued",
                "tequila",
                "larp", "lmb", "larpcity", "larp-more-better",
                "anachronic", "flamingo", "FlamingoLauncher"
            };
            var (exePath, _) = DetectRunner(dir);
            if (!string.IsNullOrEmpty(exePath))
                names.Add(Path.GetFileNameWithoutExtension(exePath));

            foreach (var n in names)
            {
                if (Process.GetProcessesByName(n).Length > 0) return true;
            }
            return false;
        }
        catch { return false; }
    }

    public bool IsVodkaDirValid(string? vodkaDir)
    {
        if (string.IsNullOrWhiteSpace(vodkaDir) || !Directory.Exists(vodkaDir)) return false;
        var (exePath, _) = DetectRunner(vodkaDir);
        return !string.IsNullOrEmpty(exePath) || File.Exists(Path.Combine(vodkaDir, "vise_core.dll"));
    }

    public bool IsViseInstalled(string? vodkaDir) =>
        IsVodkaDirValid(vodkaDir) && File.Exists(Path.Combine(vodkaDir!, "vise_core.dll"));

    public ModInstallState GetInstallState(string? vodkaDir)
    {
        if (!IsVodkaDirValid(vodkaDir)) return ModInstallState.InvalidVodkaDir;
        if (!IsViseInstalled(vodkaDir)) return ModInstallState.ViseMissing;

        var activeAsi = Path.Combine(vodkaDir!, "plugins", "vc_console.asi");
        var disabledAsi = Path.Combine(vodkaDir!, "plugins", ".disabled", "vc_console.asi");

        if (File.Exists(activeAsi)) return ModInstallState.Enabled;
        if (File.Exists(disabledAsi)) return ModInstallState.Disabled;
        return ModInstallState.NotInstalled;
    }

    public string GetIniPath(string vodkaDir) => Path.Combine(vodkaDir, "plugins", "vc_console.ini");

    public ModConfig LoadConfig(string? vodkaDir, string fallbackLang)
    {
        var cfg = new ModConfig { Language = fallbackLang };
        if (string.IsNullOrWhiteSpace(vodkaDir)) return cfg;

        var iniPath = GetIniPath(vodkaDir);
        if (!File.Exists(iniPath)) return cfg;

        var parsed = new GameItem[8];
        var used = new bool[8];
        for (int i = 0; i < 8; i++) parsed[i] = new GameItem();

        foreach (var rawLine in File.ReadAllLines(iniPath, Encoding.UTF8))
        {
            var line = rawLine.Trim();
            if (string.IsNullOrEmpty(line) || line.StartsWith('#') || line.StartsWith(';') || line.StartsWith('['))
                continue;
            int eq = line.IndexOf('=');
            if (eq < 0) continue;
            var k = line[..eq].Trim();
            var v = line[(eq + 1)..].Trim();

            if (k == "language") cfg.Language = v.Equals("en", StringComparison.OrdinalIgnoreCase) ? "en" : "ru";
            else if (k == "vc_exe") cfg.VcExe = v;
            else if (k == "active_game_idx" && int.TryParse(v, out int agi)) cfg.ActiveGameIdx = agi;
            else if (k == "show_launcher_on_sit" && int.TryParse(v, out int sls)) cfg.ShowLauncherOnSit = sls != 0 ? 1 : 0;
            else if (k.Length >= 6 && k.StartsWith("game") && k[4] >= '0' && k[4] <= '7' && k[5] == '_')
            {
                int gi = k[4] - '0';
                var field = k[6..];
                used[gi] = true;
                if (field == "name") parsed[gi].Name = v;
                else if (field == "sub") parsed[gi].Subtitle = v;
                else if (field == "exe") parsed[gi].ExePath = v;
                else if (field == "args") parsed[gi].Arguments = v;
            }
            else if (k == "tv_x" && TryFloat(v, out float f)) cfg.TvX = f;
            else if (k == "tv_y" && TryFloat(v, out f)) cfg.TvY = f;
            else if (k == "tv_w" && TryFloat(v, out f)) cfg.TvW = f;
            else if (k == "tv_h" && TryFloat(v, out f)) cfg.TvH = f;
            else if (k == "fullscreen" && int.TryParse(v, out int iv)) cfg.Fullscreen = iv != 0 ? 1 : 0;
            else if (k == "scanlines" && int.TryParse(v, out iv)) cfg.Scanlines = iv != 0 ? 1 : 0;
            else if (k == "keep_aspect" && int.TryParse(v, out iv)) cfg.KeepAspect = iv != 0 ? 1 : 0;
            else if (k == "has_saved_spot" && int.TryParse(v, out iv)) cfg.HasSavedSpot = iv != 0 ? 1 : 0;
            else if (k == "spot_radius" && TryFloat(v, out f)) cfg.SpotRadius = f;
            else if (k == "spot_x" && TryFloat(v, out f)) cfg.SpotX = f;
            else if (k == "spot_y" && TryFloat(v, out f)) cfg.SpotY = f;
            else if (k == "spot_z" && TryFloat(v, out f)) cfg.SpotZ = f;
            else if (k == "cam_x" && TryFloat(v, out f)) cfg.CamX = f;
            else if (k == "cam_y" && TryFloat(v, out f)) cfg.CamY = f;
            else if (k == "cam_z" && TryFloat(v, out f)) cfg.CamZ = f;
            else if (k == "cam_rx" && TryFloat(v, out f)) cfg.CamRx = f;
            else if (k == "cam_ry" && TryFloat(v, out f)) cfg.CamRy = f;
            else if (k == "cam_rz" && TryFloat(v, out f)) cfg.CamRz = f;
            else if (k == "cam_fov" && TryFloat(v, out f)) cfg.CamFov = f;
            else if (k == "has_console_cam" && int.TryParse(v, out iv)) cfg.HasConsoleCam = iv != 0 ? 1 : 0;
            else if (k == "console_cam_x" && TryFloat(v, out f)) cfg.ConsoleCamX = f;
            else if (k == "console_cam_y" && TryFloat(v, out f)) cfg.ConsoleCamY = f;
            else if (k == "console_cam_z" && TryFloat(v, out f)) cfg.ConsoleCamZ = f;
            else if (k == "auto_launch_on_console" && int.TryParse(v, out iv)) cfg.AutoLaunchOnConsole = iv != 0 ? 1 : 0;
            else if (k == "bink_3d_mode" && int.TryParse(v, out iv)) cfg.Bink3dMode = iv != 0 ? 1 : 0;
            else if (k == "enable_2d_overlay" && int.TryParse(v, out iv)) cfg.Enable2dOverlay = iv != 0 ? 1 : 0;
            else if (k == "vc_fps_limit" && int.TryParse(v, out iv)) cfg.VcFpsLimit = iv;
            else if (k == "fast_bink_path" && int.TryParse(v, out iv)) cfg.FastBinkPath = iv != 0 ? 1 : 0;
            else if (k == "tv_brightness" && int.TryParse(v, out iv)) cfg.TvBrightness = Math.Clamp(iv, 80, 130);
            else if (k == "tv_fps_stabilizer" && int.TryParse(v, out iv)) cfg.TvFpsStabilizer = (iv == 0 || iv == 20 || iv == 25 || iv == 30) ? iv : 0;
            else if (k == "block_native_tv_games" && int.TryParse(v, out iv)) cfg.BlockNativeTvGames = iv != 0 ? 1 : 0;
            else if (k == "gamepad_direct_mode" && int.TryParse(v, out iv)) cfg.GamepadDirectMode = iv != 0 ? 1 : 0;
            else if (k == "key_toggle_vc" && uint.TryParse(v, out uint uv)) cfg.KeyToggleVc = uv;
            else if (k == "key_menu" && uint.TryParse(v, out uv)) cfg.KeyMenu = uv;
            else if (k == "key_mode_3d" && uint.TryParse(v, out uv)) cfg.KeyMode3d = uv;
            else if (k == "key_stop_vc" && uint.TryParse(v, out uv)) cfg.KeyStopVc = uv;
            else if (k == "key_fullscreen" && uint.TryParse(v, out uv)) cfg.KeyFullscreen = uv;
        }

        cfg.Games.Clear();
        for (int i = 0; i < 8; i++)
        {
            if (used[i] && !string.IsNullOrWhiteSpace(parsed[i].ExePath))
            {
                if (string.IsNullOrWhiteSpace(parsed[i].Name))
                    parsed[i].Name = Path.GetFileNameWithoutExtension(parsed[i].ExePath);
                parsed[i].ProxyKind = DetectProxyKind(parsed[i].ExePath);
                cfg.Games.Add(parsed[i]);
            }
        }

        if (cfg.Games.Count == 0 && !string.IsNullOrWhiteSpace(cfg.VcExe))
        {
            cfg.Games.Add(CreateGameItemFromExe(cfg.VcExe));
        }

        if (cfg.ActiveGameIdx < 0 || cfg.ActiveGameIdx >= cfg.Games.Count)
            cfg.ActiveGameIdx = 0;

        return cfg;
    }

    public void SaveConfig(string vodkaDir, ModConfig cfg)
    {
        var pluginsDir = Path.Combine(vodkaDir, "plugins");
        Directory.CreateDirectory(pluginsDir);

        if (cfg.Games.Count > 0)
        {
            cfg.ActiveGameIdx = Math.Clamp(cfg.ActiveGameIdx, 0, cfg.Games.Count - 1);
            cfg.VcExe = cfg.Games[cfg.ActiveGameIdx].ExePath;
        }

        var ic = CultureInfo.InvariantCulture;
        var sb = new StringBuilder();
        sb.AppendLine("[vc_console]");
        sb.AppendLine($"language = {(cfg.Language.Equals("en", StringComparison.OrdinalIgnoreCase) ? "en" : "ru")}");
        sb.AppendLine($"vc_exe = {cfg.VcExe}");
        sb.AppendLine($"active_game_idx = {cfg.ActiveGameIdx}");
        sb.AppendLine($"show_launcher_on_sit = {cfg.ShowLauncherOnSit}");
        sb.AppendLine($"game_count = {Math.Min(cfg.Games.Count, 8)}");
        for (int i = 0; i < cfg.Games.Count && i < 8; i++)
        {
            var g = cfg.Games[i];
            sb.AppendLine($"game{i}_name = {g.Name}");
            sb.AppendLine($"game{i}_sub = {g.Subtitle}");
            sb.AppendLine($"game{i}_exe = {g.ExePath}");
            sb.AppendLine($"game{i}_args = {g.Arguments}");
        }
        sb.AppendLine($"tv_x = {cfg.TvX.ToString("F4", ic)}");
        sb.AppendLine($"tv_y = {cfg.TvY.ToString("F4", ic)}");
        sb.AppendLine($"tv_w = {cfg.TvW.ToString("F4", ic)}");
        sb.AppendLine($"tv_h = {cfg.TvH.ToString("F4", ic)}");
        sb.AppendLine($"fullscreen = {cfg.Fullscreen}");
        sb.AppendLine($"scanlines = {cfg.Scanlines}");
        sb.AppendLine($"keep_aspect = {cfg.KeepAspect}");
        sb.AppendLine($"has_saved_spot = {cfg.HasSavedSpot}");
        sb.AppendLine($"spot_radius = {cfg.SpotRadius.ToString("F3", ic)}");
        sb.AppendLine($"spot_x = {cfg.SpotX.ToString("F4", ic)}");
        sb.AppendLine($"spot_y = {cfg.SpotY.ToString("F4", ic)}");
        sb.AppendLine($"spot_z = {cfg.SpotZ.ToString("F4", ic)}");
        sb.AppendLine($"cam_x = {cfg.CamX.ToString("F4", ic)}");
        sb.AppendLine($"cam_y = {cfg.CamY.ToString("F4", ic)}");
        sb.AppendLine($"cam_z = {cfg.CamZ.ToString("F4", ic)}");
        sb.AppendLine($"cam_rx = {cfg.CamRx.ToString("F5", ic)}");
        sb.AppendLine($"cam_ry = {cfg.CamRy.ToString("F5", ic)}");
        sb.AppendLine($"cam_rz = {cfg.CamRz.ToString("F5", ic)}");
        sb.AppendLine($"cam_fov = {cfg.CamFov.ToString("F3", ic)}");
        sb.AppendLine($"has_console_cam = {cfg.HasConsoleCam}");
        sb.AppendLine($"console_cam_x = {cfg.ConsoleCamX.ToString("F4", ic)}");
        sb.AppendLine($"console_cam_y = {cfg.ConsoleCamY.ToString("F4", ic)}");
        sb.AppendLine($"console_cam_z = {cfg.ConsoleCamZ.ToString("F4", ic)}");
        sb.AppendLine($"auto_launch_on_console = {cfg.AutoLaunchOnConsole}");
        sb.AppendLine($"bink_3d_mode = {cfg.Bink3dMode}");
        sb.AppendLine($"enable_2d_overlay = {cfg.Enable2dOverlay}");
        sb.AppendLine($"vc_fps_limit = {cfg.VcFpsLimit}");
        sb.AppendLine($"fast_bink_path = {cfg.FastBinkPath}");
        sb.AppendLine($"tv_brightness = {cfg.TvBrightness}");
        sb.AppendLine($"tv_fps_stabilizer = {cfg.TvFpsStabilizer}");
        sb.AppendLine($"block_native_tv_games = {cfg.BlockNativeTvGames}");
        sb.AppendLine($"gamepad_direct_mode = {cfg.GamepadDirectMode}");
        sb.AppendLine($"key_toggle_vc = {cfg.KeyToggleVc}");
        sb.AppendLine($"key_menu = {cfg.KeyMenu}");
        sb.AppendLine($"key_mode_3d = {cfg.KeyMode3d}");
        sb.AppendLine($"key_stop_vc = {cfg.KeyStopVc}");
        sb.AppendLine($"key_fullscreen = {cfg.KeyFullscreen}");

        File.WriteAllText(GetIniPath(vodkaDir), sb.ToString(), new UTF8Encoding(false));
    }

    private static readonly HashSet<string> BrowserExeNames = new(StringComparer.OrdinalIgnoreCase)
    {
        "chrome", "msedge", "brave", "opera", "vivaldi", "firefox", "browser", "yandex", "chromium"
    };

    public static bool IsBrowserExe(string exePath)
    {
        var fn = Path.GetFileNameWithoutExtension(exePath);
        return !string.IsNullOrEmpty(fn) && BrowserExeNames.Contains(fn);
    }

    public static bool IsProtectedDirectory(string? dir)
    {
        if (string.IsNullOrWhiteSpace(dir)) return false;
        var pf = Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles);
        var pf86 = Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86);
        var win = Environment.GetFolderPath(Environment.SpecialFolder.Windows);
        return (!string.IsNullOrEmpty(pf) && dir.StartsWith(pf, StringComparison.OrdinalIgnoreCase)) ||
               (!string.IsNullOrEmpty(pf86) && dir.StartsWith(pf86, StringComparison.OrdinalIgnoreCase)) ||
               (!string.IsNullOrEmpty(win) && dir.StartsWith(win, StringComparison.OrdinalIgnoreCase));
    }

    public static ProxyKind DetectProxyKind(string exePath)
    {
        if (IsBrowserExe(exePath)) return ProxyKind.WindowCapture;
        var dir = Path.GetDirectoryName(exePath);
        if (IsProtectedDirectory(dir) && !IsUnityGame(exePath)) return ProxyKind.WindowCapture;
        try
        {
            if (!File.Exists(exePath)) return ProxyKind.DirectX11_x64;
            using var fs = File.OpenRead(exePath);
            using var br = new BinaryReader(fs);
            if (fs.Length < 64 || br.ReadUInt16() != 0x5A4D) return ProxyKind.DirectX11_x64; // MZ
            fs.Seek(0x3C, SeekOrigin.Begin);
            int peOffset = br.ReadInt32();
            if (peOffset < 0 || peOffset + 6 > fs.Length) return ProxyKind.DirectX11_x64;
            fs.Seek(peOffset, SeekOrigin.Begin);
            if (br.ReadUInt32() != 0x00004550) return ProxyKind.DirectX11_x64; // PE\0\0
            ushort machine = br.ReadUInt16();
            if (machine == 0x014C) return ProxyKind.DirectX8_x86; // x86 32-bit
            return ProxyKind.DirectX11_x64; // x64 64-bit
        }
        catch
        {
            return ProxyKind.DirectX11_x64;
        }
    }

    public static bool IsUnityGame(string exePath)
    {
        var dir = Path.GetDirectoryName(exePath);
        if (string.IsNullOrEmpty(dir)) return false;
        return File.Exists(Path.Combine(dir, "UnityPlayer.dll"));
    }

    public static GameItem CreateGameItemFromExe(string exePath)
    {
        var kind = DetectProxyKind(exePath);
        var fileName = Path.GetFileNameWithoutExtension(exePath);
        bool isUnity = IsUnityGame(exePath);
        bool isVc = fileName.Equals("gta-vc", StringComparison.OrdinalIgnoreCase);
        bool isBrowser = IsBrowserExe(exePath);
        bool isChromium = isBrowser && !fileName.Equals("firefox", StringComparison.OrdinalIgnoreCase);

        string displayName = fileName;
        if (isVc) displayName = "GTA: Vice City";
        else if (fileName.Equals("chrome", StringComparison.OrdinalIgnoreCase)) displayName = "Google Chrome";
        else if (fileName.Equals("msedge", StringComparison.OrdinalIgnoreCase)) displayName = "Microsoft Edge";
        else if (fileName.Equals("firefox", StringComparison.OrdinalIgnoreCase)) displayName = "Firefox";
        else if (fileName.Equals("brave", StringComparison.OrdinalIgnoreCase)) displayName = "Brave Browser";

        string sub = isVc
            ? "DirectX 8  •  Classic 2002"
            : isBrowser
                ? "Browser  •  Window Capture"
                : kind == ProxyKind.WindowCapture
                    ? "Desktop App  •  Window Capture"
                    : isUnity
                        ? "Unity DX11  •  64-bit"
                        : (kind == ProxyKind.DirectX8_x86 ? "DirectX 8  •  32-bit" : "DirectX 11  •  64-bit");

        string args = "";
        if (isUnity)
        {
            args = "-screen-fullscreen 0 -screen-width 960 -screen-height 540 -popupwindow";
        }
        else if (isChromium)
        {
            var profileDir = Path.Combine(Path.GetTempPath(), "ViceBox_Browser");
            args = $"--user-data-dir=\"{profileDir}\" --window-size=960,540 --new-window --no-first-run https://www.youtube.com";
        }

        return new GameItem
        {
            Name = displayName,
            Subtitle = sub,
            ExePath = exePath,
            Arguments = args,
            ProxyKind = kind
        };
    }

    public bool IsProxyInstalledForGame(GameItem game)
    {
        var kind = game.ProxyKind == ProxyKind.Auto ? DetectProxyKind(game.ExePath) : game.ProxyKind;
        if (kind == ProxyKind.WindowCapture) return true; // No proxy DLL needed!
        if (string.IsNullOrWhiteSpace(game.GameDir) || !Directory.Exists(game.GameDir))
            return false;
        if (kind == ProxyKind.DirectX8_x86)
        {
            return File.Exists(Path.Combine(game.GameDir, "d3d8.dll")) &&
                   File.Exists(Path.Combine(game.GameDir, "dinput8.dll"));
        }
        return File.Exists(Path.Combine(game.GameDir, "dxgi.dll"));
    }

    public void InstallProxyForGame(GameItem game)
    {
        if (string.IsNullOrEmpty(ModBinariesDir)) return;
        if (string.IsNullOrWhiteSpace(game.GameDir) || !Directory.Exists(game.GameDir)) return;

        var kind = game.ProxyKind == ProxyKind.Auto ? DetectProxyKind(game.ExePath) : game.ProxyKind;
        if (kind == ProxyKind.WindowCapture) return; // Uses built-in Window Capture, never touches Program Files!
        if (kind == ProxyKind.DirectX8_x86)
        {
            CopyIfExists(Path.Combine(ModBinariesDir, "d3d8.dll"), Path.Combine(game.GameDir, "d3d8.dll"));
            CopyIfExists(Path.Combine(ModBinariesDir, "dinput8.dll"), Path.Combine(game.GameDir, "dinput8.dll"));
        }
        else
        {
            CopyIfExists(Path.Combine(ModBinariesDir, "dxgi.dll"), Path.Combine(game.GameDir, "dxgi.dll"));
        }
    }

    public void RemoveProxyForGame(GameItem game)
    {
        if (string.IsNullOrWhiteSpace(game.GameDir) || !Directory.Exists(game.GameDir)) return;
        var kind = game.ProxyKind == ProxyKind.Auto ? DetectProxyKind(game.ExePath) : game.ProxyKind;
        if (kind == ProxyKind.WindowCapture) return;
        if (kind == ProxyKind.DirectX8_x86)
        {
            DeleteIfExists(Path.Combine(game.GameDir, "d3d8.dll"));
            DeleteIfExists(Path.Combine(game.GameDir, "dinput8.dll"));
        }
        else
        {
            DeleteIfExists(Path.Combine(game.GameDir, "dxgi.dll"));
        }
    }

    public void EnsureViseOverlayEnabled(string vodkaDir)
    {
        var viseIni = Path.Combine(vodkaDir, "vise.ini");
        if (!File.Exists(viseIni))
        {
            File.WriteAllText(viseIni,
                "[vise]\ntick_hz = 60\ngame_tick = frame\nlog_level = info\nenable_luau_watch = true\nenable_overlay = true\n",
                new UTF8Encoding(false));
            return;
        }

        var lines = File.ReadAllLines(viseIni, Encoding.UTF8).ToList();
        bool found = false;
        for (int i = 0; i < lines.Count; i++)
        {
            var t = lines[i].Trim();
            if (t.StartsWith("enable_overlay", StringComparison.OrdinalIgnoreCase) && t.Contains('='))
            {
                lines[i] = "enable_overlay = true";
                found = true;
                break;
            }
        }
        if (!found)
        {
            int idx = lines.FindIndex(l => l.Trim().Equals("[vise]", StringComparison.OrdinalIgnoreCase));
            if (idx >= 0) lines.Insert(idx + 1, "enable_overlay = true");
            else { lines.Insert(0, "enable_overlay = true"); lines.Insert(0, "[vise]"); }
        }
        File.WriteAllLines(viseIni, lines, new UTF8Encoding(false));
    }

    public void InstallOrUpdateMod(string vodkaDir, ModConfig cfg, bool keepDisabledIfCurrentlyDisabled = false)
    {
        if (string.IsNullOrEmpty(ModBinariesDir) || !HasCompiledBinaries)
            throw new InvalidOperationException("Mod binaries not found");

        var pluginsDir = Path.Combine(vodkaDir, "plugins");
        var disabledDir = Path.Combine(pluginsDir, ".disabled");
        Directory.CreateDirectory(pluginsDir);

        var activeAsi = Path.Combine(pluginsDir, "vc_console.asi");
        var disabledAsi = Path.Combine(disabledDir, "vc_console.asi");
        bool wasDisabled = !File.Exists(activeAsi) && File.Exists(disabledAsi);

        EnsureViseOverlayEnabled(vodkaDir);
        SaveConfig(vodkaDir, cfg);

        var srcAsi = Path.Combine(ModBinariesDir, "vc_console.asi");
        if (keepDisabledIfCurrentlyDisabled && wasDisabled)
        {
            Directory.CreateDirectory(disabledDir);
            File.Copy(srcAsi, disabledAsi, true);
        }
        else
        {
            File.Copy(srcAsi, activeAsi, true);
            DeleteIfExists(disabledAsi);
        }

        foreach (var g in cfg.Games)
        {
            if (g.ExeExists)
            {
                try { InstallProxyForGame(g); } catch { }
            }
        }
    }

    public void SetModEnabled(string vodkaDir, ModConfig cfg, bool enabled)
    {
        var pluginsDir = Path.Combine(vodkaDir, "plugins");
        var disabledDir = Path.Combine(pluginsDir, ".disabled");
        Directory.CreateDirectory(pluginsDir);
        Directory.CreateDirectory(disabledDir);

        var activeAsi = Path.Combine(pluginsDir, "vc_console.asi");
        var disabledAsi = Path.Combine(disabledDir, "vc_console.asi");

        if (enabled)
        {
            if (File.Exists(disabledAsi))
            {
                File.Move(disabledAsi, activeAsi, true);
                EnsureViseOverlayEnabled(vodkaDir);
                SaveConfig(vodkaDir, cfg);
                foreach (var g in cfg.Games) if (g.ExeExists) { try { InstallProxyForGame(g); } catch { } }
            }
            else if (!File.Exists(activeAsi))
            {
                InstallOrUpdateMod(vodkaDir, cfg, keepDisabledIfCurrentlyDisabled: false);
            }
        }
        else
        {
            if (File.Exists(activeAsi))
            {
                File.Move(activeAsi, disabledAsi, true);
            }
        }
    }

    public void UninstallMod(string vodkaDir, ModConfig cfg)
    {
        var pluginsDir = Path.Combine(vodkaDir, "plugins");
        DeleteIfExists(Path.Combine(pluginsDir, "vc_console.asi"));
        DeleteIfExists(Path.Combine(pluginsDir, ".disabled", "vc_console.asi"));
        DeleteIfExists(Path.Combine(pluginsDir, "vc_console.ini"));

        foreach (var g in cfg.Games)
        {
            RemoveProxyForGame(g);
        }
    }

    public static string VkToName(uint vk)
    {
        if (vk >= 0x70 && vk <= 0x7B) return $"F{vk - 0x70 + 1}";
        if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) return ((char)vk).ToString();
        if (vk >= 0x60 && vk <= 0x69) return $"Num{vk - 0x60}";
        return vk switch
        {
            0x09 => "Tab",
            0x0D => "Enter",
            0x20 => "Space",
            0x08 => "Backspace",
            0x2D => "Ins",
            0x2E => "Del",
            0x24 => "Home",
            0x23 => "End",
            0x21 => "PgUp",
            0x22 => "PgDn",
            0xC0 => "~",
            0xBD => "-",
            0xBB => "=",
            0xDB => "[",
            0xDD => "]",
            _ => $"0x{vk:X2}"
        };
    }

    private static bool TryFloat(string s, out float value) =>
        float.TryParse(s, NumberStyles.Float, CultureInfo.InvariantCulture, out value);

    private static void CopyIfExists(string src, string dst)
    {
        if (File.Exists(src)) File.Copy(src, dst, true);
    }

    private static void DeleteIfExists(string path)
    {
        try { if (File.Exists(path)) File.Delete(path); } catch { }
    }
}
