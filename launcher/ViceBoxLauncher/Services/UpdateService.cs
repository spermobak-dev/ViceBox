using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using ViceBoxLauncher.Models;

namespace ViceBoxLauncher.Services;

public sealed class ReleaseInfo
{
    public string TagName { get; init; } = "";
    public Version ParsedVersion { get; init; } = new(0, 0, 0);
    public string ReleaseName { get; init; } = "";
    public string Body { get; init; } = "";
    public string HtmlUrl { get; init; } = "";
    public string AssetName { get; init; } = "";
    public string DownloadUrl { get; init; } = "";
    public long AssetSize { get; init; }
    public string SourceName { get; init; } = ""; // "GitHub" or "GTAHub"
    public string? MirrorDownloadUrl { get; set; }
    public string? MirrorSourceName { get; set; }
    public string? Sha256SumsUrl { get; init; }
}

public sealed class UpdateCheckResult
{
    public bool Success { get; init; }
    public bool IsUpdateAvailable { get; init; }
    public bool UsedMirror { get; init; }
    public ReleaseInfo? Release { get; init; }
    public string? ErrorMessage { get; init; }
    public string? PrimaryError { get; init; }
}

public sealed class ViseCheckResult
{
    public bool Success { get; init; }
    public bool IsInstalled { get; init; }
    public string? InstalledVersion { get; init; }
    public bool IsUpdateAvailable { get; init; }
    public ReleaseInfo? Release { get; init; }
    public string? ErrorMessage { get; init; }
}

public sealed class UpdateProgress
{
    public double Percent { get; init; } // 0..100, negative = indeterminate
    public long BytesDownloaded { get; init; }
    public long TotalBytes { get; init; }
    public string Stage { get; init; } = ""; // "downloading", "mirror_retry", "verifying", "extracting", "applying", "vise_installing"
    public string SourceName { get; init; } = "";
    public string ComponentName { get; init; } = "ViceBox";
}

public sealed class UpdateApplyResult
{
    public bool Success { get; init; }
    public bool RestartRequired { get; init; }
    public string UsedSource { get; init; } = "";
    public string InstalledVersion { get; init; } = "";
    public string? ErrorMessage { get; init; }
}

public class UpdateService
{
    public const string GitHubOwner = "spermobak-dev";
    public const string GitHubRepo = "ViceBox";
    public const string GtaHubOwner = "spermobak";
    public const string GtaHubRepo = "ViceBox";

    public const string ViseGitHubOwner = "letilav0";
    public const string ViseGitHubRepo = "VISE";

    private static readonly string GitHubLatestUrl =
        $"https://api.github.com/repos/{GitHubOwner}/{GitHubRepo}/releases/latest";
    private static readonly string GitHubListUrl =
        $"https://api.github.com/repos/{GitHubOwner}/{GitHubRepo}/releases?per_page=15";
    private static readonly string GtaHubListUrl =
        $"https://git.gtahub.st/api/v1/repos/{GtaHubOwner}/{GtaHubRepo}/releases?limit=20";

    private static readonly string ViseGitHubLatestUrl =
        $"https://api.github.com/repos/{ViseGitHubOwner}/{ViseGitHubRepo}/releases/latest";
    private static readonly string ViseGitHubListUrl =
        $"https://api.github.com/repos/{ViseGitHubOwner}/{ViseGitHubRepo}/releases?per_page=10";

    private static readonly HttpClient ApiHttp = CreateHttpClient(TimeSpan.FromSeconds(10));
    private static readonly HttpClient DownloadHttp = CreateHttpClient(TimeSpan.FromMinutes(6));

    private static HttpClient CreateHttpClient(TimeSpan timeout)
    {
        var handler = new HttpClientHandler
        {
            AllowAutoRedirect = true,
            AutomaticDecompression = System.Net.DecompressionMethods.GZip | System.Net.DecompressionMethods.Deflate
        };
        var client = new HttpClient(handler) { Timeout = timeout };
        client.DefaultRequestHeaders.UserAgent.Clear();
        client.DefaultRequestHeaders.UserAgent.Add(new ProductInfoHeaderValue("ViceBoxLauncher", GetCurrentVersionString()));
        client.DefaultRequestHeaders.Accept.Add(new MediaTypeWithQualityHeaderValue("application/json"));
        return client;
    }

    public static Version GetCurrentVersion()
    {
        var v = Assembly.GetExecutingAssembly().GetName().Version;
        if (v == null) return new Version(1, 0, 0);
        return new Version(v.Major, Math.Max(0, v.Minor), Math.Max(0, v.Build));
    }

    public static string GetCurrentVersionString()
    {
        var v = GetCurrentVersion();
        return $"{v.Major}.{v.Minor}.{v.Build}";
    }

    public static Version ParseSemVer(string? tag)
    {
        if (string.IsNullOrWhiteSpace(tag)) return new Version(0, 0, 0);
        var clean = tag.Trim();
        if (clean.StartsWith("v", StringComparison.OrdinalIgnoreCase))
            clean = clean[1..];
        int dash = clean.IndexOfAny(new[] { '-', '+' });
        if (dash >= 0) clean = clean[..dash];
        var parts = clean.Split('.', StringSplitOptions.RemoveEmptyEntries);
        int major = parts.Length > 0 && int.TryParse(parts[0], out var ma) ? ma : 0;
        int minor = parts.Length > 1 && int.TryParse(parts[1], out var mi) ? mi : 0;
        int patch = parts.Length > 2 && int.TryParse(parts[2], out var pa) ? pa : 0;
        return new Version(major, minor, patch);
    }

    public static string? GetInstalledViseVersion(string? vodkaDir)
    {
        if (string.IsNullOrWhiteSpace(vodkaDir) || !Directory.Exists(vodkaDir))
            return null;

        try
        {
            var bundlePath = Path.Combine(vodkaDir, "vise-bundle.json");
            if (File.Exists(bundlePath))
            {
                using var doc = JsonDocument.Parse(File.ReadAllText(bundlePath, Encoding.UTF8));
                var ver = GetString(doc.RootElement, "version");
                if (!string.IsNullOrWhiteSpace(ver))
                    return ver.Trim();
            }
        }
        catch { }

        // Fallback: detect legacy VISE presence via vise_core.dll
        if (File.Exists(Path.Combine(vodkaDir, "vise_core.dll")))
            return "0.0.0";

        return null;
    }

    private static string? GetInstalledViseMenuChoice(string vodkaDir)
    {
        try
        {
            var manifestPath = Path.Combine(vodkaDir, ".vise-install-manifest.json");
            if (File.Exists(manifestPath))
            {
                using var doc = JsonDocument.Parse(File.ReadAllText(manifestPath, Encoding.UTF8));
                var choice = GetString(doc.RootElement, "trainer_menu");
                if (!string.IsNullOrWhiteSpace(choice))
                    return choice.Trim();
            }
        }
        catch { }
        return null;
    }

    // ==================== VICEBOX UPDATE CHECK ====================

    public async Task<UpdateCheckResult> CheckForUpdatesAsync(
        UpdateSourceMode mode,
        CancellationToken ct = default)
    {
        var current = GetCurrentVersion();

        if (mode == UpdateSourceMode.GitHubOnly)
        {
            var (rel, err) = await FetchFromGitHubAsync(GitHubLatestUrl, GitHubListUrl, IsViceBoxZipAsset, "GitHub", ct);
            return BuildResult(rel, err, null, usedMirror: false, current);
        }

        if (mode == UpdateSourceMode.GtaHubOnly)
        {
            var (rel, err) = await FetchFromGtaHubAsync(GtaHubListUrl, IsViceBoxZipAsset, "GTAHub", ct);
            return BuildResult(rel, err, null, usedMirror: true, current);
        }

        // Auto mode: try GitHub first; if GitHub fails, seamlessly fall back to GTAHub mirror.
        var (ghRel, ghErr) = await FetchFromGitHubAsync(GitHubLatestUrl, GitHubListUrl, IsViceBoxZipAsset, "GitHub", ct);
        if (ghRel != null)
        {
            if (!string.IsNullOrEmpty(ghRel.TagName) && !string.IsNullOrEmpty(ghRel.AssetName))
            {
                ghRel.MirrorDownloadUrl =
                    $"https://git.gtahub.st/{GtaHubOwner}/{GtaHubRepo}/releases/download/{Uri.EscapeDataString(ghRel.TagName)}/{Uri.EscapeDataString(ghRel.AssetName)}";
                ghRel.MirrorSourceName = "GTAHub";
            }
            return BuildResult(ghRel, null, null, usedMirror: false, current);
        }

        var (gtRel, gtErr) = await FetchFromGtaHubAsync(GtaHubListUrl, IsViceBoxZipAsset, "GTAHub", ct);
        if (gtRel != null)
        {
            if (!string.IsNullOrEmpty(gtRel.TagName) && !string.IsNullOrEmpty(gtRel.AssetName))
            {
                gtRel.MirrorDownloadUrl =
                    $"https://github.com/{GitHubOwner}/{GitHubRepo}/releases/download/{Uri.EscapeDataString(gtRel.TagName)}/{Uri.EscapeDataString(gtRel.AssetName)}";
                gtRel.MirrorSourceName = "GitHub";
            }
            return BuildResult(gtRel, null, ghErr, usedMirror: true, current);
        }

        return new UpdateCheckResult
        {
            Success = false,
            ErrorMessage = $"GitHub: {ghErr} | GTAHub: {gtErr}",
            PrimaryError = ghErr
        };
    }

    // ==================== VISE UPDATE CHECK ====================

    public async Task<ViseCheckResult> CheckForViseUpdateAsync(
        string? vodkaDir,
        UpdateSourceMode mode,
        CancellationToken ct = default)
    {
        var installedVerStr = GetInstalledViseVersion(vodkaDir);
        bool isInstalled = !string.IsNullOrWhiteSpace(installedVerStr);
        var installedVer = isInstalled ? ParseSemVer(installedVerStr) : new Version(0, 0, 0);

        ReleaseInfo? rel = null;
        string? err = null;

        if (mode != UpdateSourceMode.GtaHubOnly)
        {
            (rel, err) = await FetchFromGitHubAsync(ViseGitHubLatestUrl, ViseGitHubListUrl, IsViseRunnerBundleAsset, "GitHub", ct);
        }

        // Optional fallback: if GTAHubOnly or GitHub failed, check if VISE-Runner-Bundle was mirrored on GTAHub ViceBox releases.
        if (rel == null && mode != UpdateSourceMode.GitHubOnly)
        {
            var (gtRel, gtErr) = await FetchFromGtaHubAsync(GtaHubListUrl, IsViseRunnerBundleAsset, "GTAHub", ct);
            if (gtRel != null)
            {
                rel = gtRel;
                err = null;
            }
            else if (err == null)
            {
                // If user selected GTAHubOnly and VISE isn't mirrored there, still try official VISE GitHub so VISE updates work.
                (rel, err) = await FetchFromGitHubAsync(ViseGitHubLatestUrl, ViseGitHubListUrl, IsViseRunnerBundleAsset, "GitHub", ct);
            }
        }

        if (rel == null)
        {
            return new ViseCheckResult
            {
                Success = false,
                IsInstalled = isInstalled,
                InstalledVersion = installedVerStr,
                ErrorMessage = err ?? "Unknown error"
            };
        }

        return new ViseCheckResult
        {
            Success = true,
            IsInstalled = isInstalled,
            InstalledVersion = installedVerStr,
            IsUpdateAvailable = !isInstalled || rel.ParsedVersion > installedVer,
            Release = rel
        };
    }

    private static bool IsViceBoxZipAsset(string name)
    {
        if (!name.EndsWith(".zip", StringComparison.OrdinalIgnoreCase)) return false;
        if (name.StartsWith("VISE-", StringComparison.OrdinalIgnoreCase)) return false;
        return name.Contains("win-x64", StringComparison.OrdinalIgnoreCase) ||
               name.Contains("windows", StringComparison.OrdinalIgnoreCase) ||
               name.Contains("ViceBox", StringComparison.OrdinalIgnoreCase);
    }

    private static bool IsViseRunnerBundleAsset(string name) =>
        name.StartsWith("VISE-Runner-Bundle-", StringComparison.OrdinalIgnoreCase) &&
        name.EndsWith("-windows-x64.zip", StringComparison.OrdinalIgnoreCase);

    private static UpdateCheckResult BuildResult(
        ReleaseInfo? rel,
        string? err,
        string? primaryErr,
        bool usedMirror,
        Version current)
    {
        if (rel == null)
        {
            return new UpdateCheckResult
            {
                Success = false,
                UsedMirror = usedMirror,
                ErrorMessage = err ?? "Unknown error",
                PrimaryError = primaryErr
            };
        }

        return new UpdateCheckResult
        {
            Success = true,
            IsUpdateAvailable = rel.ParsedVersion > current,
            UsedMirror = usedMirror,
            Release = rel,
            PrimaryError = primaryErr
        };
    }

    private static async Task<(ReleaseInfo? Release, string? Error)> FetchFromGitHubAsync(
        string latestUrl,
        string listUrl,
        Func<string, bool> assetMatcher,
        string sourceName,
        CancellationToken ct)
    {
        try
        {
            using var resp = await ApiHttp.GetAsync(latestUrl, ct);
            if (resp.IsSuccessStatusCode)
            {
                var json = await resp.Content.ReadAsStringAsync(ct);
                using var doc = JsonDocument.Parse(json);
                var parsed = ParseReleaseElement(doc.RootElement, assetMatcher, sourceName);
                if (parsed != null) return (parsed, null);
            }

            using var listResp = await ApiHttp.GetAsync(listUrl, ct);
            if (!listResp.IsSuccessStatusCode)
                return (null, $"HTTP {(int)listResp.StatusCode}");

            var listJson = await listResp.Content.ReadAsStringAsync(ct);
            using var listDoc = JsonDocument.Parse(listJson);
            var best = PickLatestFromArray(listDoc.RootElement, assetMatcher, sourceName);
            return best != null ? (best, null) : (null, "No release archive found");
        }
        catch (Exception ex)
        {
            return (null, ex.Message);
        }
    }

    private static async Task<(ReleaseInfo? Release, string? Error)> FetchFromGtaHubAsync(
        string listUrl,
        Func<string, bool> assetMatcher,
        string sourceName,
        CancellationToken ct)
    {
        try
        {
            using var resp = await ApiHttp.GetAsync(listUrl, ct);
            if (!resp.IsSuccessStatusCode)
                return (null, $"HTTP {(int)resp.StatusCode}");

            var json = await resp.Content.ReadAsStringAsync(ct);
            using var doc = JsonDocument.Parse(json);
            var best = PickLatestFromArray(doc.RootElement, assetMatcher, sourceName);
            return best != null ? (best, null) : (null, "No release archive found");
        }
        catch (Exception ex)
        {
            return (null, ex.Message);
        }
    }

    private static ReleaseInfo? PickLatestFromArray(JsonElement root, Func<string, bool> assetMatcher, string sourceName)
    {
        if (root.ValueKind != JsonValueKind.Array) return null;

        ReleaseInfo? best = null;
        foreach (var item in root.EnumerateArray())
        {
            if (GetBool(item, "draft") || GetBool(item, "prerelease"))
                continue;
            var candidate = ParseReleaseElement(item, assetMatcher, sourceName);
            if (candidate == null) continue;
            if (best == null || candidate.ParsedVersion > best.ParsedVersion)
                best = candidate;
        }
        return best;
    }

    private static ReleaseInfo? ParseReleaseElement(JsonElement el, Func<string, bool> assetMatcher, string sourceName)
    {
        if (el.ValueKind != JsonValueKind.Object) return null;

        var tag = GetString(el, "tag_name");
        if (string.IsNullOrWhiteSpace(tag)) return null;

        if (!el.TryGetProperty("assets", out var assetsEl) || assetsEl.ValueKind != JsonValueKind.Array)
            return null;

        string? bestAssetName = null;
        string? bestDownloadUrl = null;
        long bestAssetSize = 0;
        string? sha256Url = null;

        foreach (var a in assetsEl.EnumerateArray())
        {
            var name = GetString(a, "name");
            var url = GetString(a, "browser_download_url");
            if (string.IsNullOrWhiteSpace(name) || string.IsNullOrWhiteSpace(url)) continue;

            if (name.Equals("SHA256SUMS.txt", StringComparison.OrdinalIgnoreCase))
            {
                sha256Url = url;
                continue;
            }

            if (!assetMatcher(name)) continue;

            long size = a.TryGetProperty("size", out var sz) && sz.TryGetInt64(out var l) ? l : 0;
            bool isPreferred = name.Contains("win-x64", StringComparison.OrdinalIgnoreCase) ||
                               name.Contains("windows-x64", StringComparison.OrdinalIgnoreCase);

            if (bestAssetName == null || isPreferred)
            {
                bestAssetName = name;
                bestDownloadUrl = url;
                bestAssetSize = size;
            }
        }

        if (string.IsNullOrWhiteSpace(bestDownloadUrl) || string.IsNullOrWhiteSpace(bestAssetName))
            return null;

        return new ReleaseInfo
        {
            TagName = tag,
            ParsedVersion = ParseSemVer(tag),
            ReleaseName = GetString(el, "name") ?? tag,
            Body = GetString(el, "body") ?? "",
            HtmlUrl = GetString(el, "html_url") ?? "",
            AssetName = bestAssetName,
            DownloadUrl = bestDownloadUrl,
            AssetSize = bestAssetSize,
            SourceName = sourceName,
            Sha256SumsUrl = sha256Url
        };
    }

    // ==================== INSTALL / UPDATE VISE ====================

    public async Task<UpdateApplyResult> DownloadAndInstallViseAsync(
        ReleaseInfo viseRelease,
        string vodkaDir,
        IProgress<UpdateProgress>? progress,
        CancellationToken ct = default)
    {
        if (string.IsNullOrWhiteSpace(vodkaDir) || !Directory.Exists(vodkaDir))
        {
            return new UpdateApplyResult { Success = false, ErrorMessage = "Invalid GTA VI runner directory." };
        }

        var stagingRoot = Path.Combine(Path.GetTempPath(), $"ViceBoxViseUpdate_{Guid.NewGuid():N}");
        var zipPath = Path.Combine(stagingRoot, viseRelease.AssetName);
        var extractDir = Path.Combine(stagingRoot, "extracted");
        Directory.CreateDirectory(stagingRoot);

        try
        {
            // 1. Download VISE Runner Bundle
            bool ok = await TryDownloadFileAsync(
                viseRelease.DownloadUrl, viseRelease.SourceName, viseRelease.AssetSize,
                zipPath, progress, "downloading", "VISE", ct);
            if (!ok)
            {
                TryDeleteDirectory(stagingRoot);
                return new UpdateApplyResult { Success = false, ErrorMessage = "Failed to download VISE Runner Bundle." };
            }

            // 2. Verify SHA-256 checksum if SHA256SUMS.txt is published
            if (!string.IsNullOrWhiteSpace(viseRelease.Sha256SumsUrl))
            {
                progress?.Report(new UpdateProgress
                {
                    Percent = -1,
                    Stage = "verifying",
                    SourceName = viseRelease.SourceName,
                    ComponentName = "VISE"
                });

                var verifyErr = await VerifySha256Async(zipPath, viseRelease.AssetName, viseRelease.Sha256SumsUrl, ct);
                if (verifyErr != null)
                {
                    TryDeleteDirectory(stagingRoot);
                    return new UpdateApplyResult { Success = false, ErrorMessage = verifyErr };
                }
            }

            // 3. Extract safely
            progress?.Report(new UpdateProgress
            {
                Percent = -1,
                Stage = "extracting",
                SourceName = viseRelease.SourceName,
                ComponentName = "VISE"
            });
            Directory.CreateDirectory(extractDir);
            ExtractZipSafely(zipPath, extractDir);

            // Locate Install-VISE.cmd
            var installCmd = Directory.GetFiles(extractDir, "Install-VISE.cmd", SearchOption.AllDirectories)
                .FirstOrDefault();
            if (string.IsNullOrEmpty(installCmd))
            {
                TryDeleteDirectory(stagingRoot);
                return new UpdateApplyResult { Success = false, ErrorMessage = "Install-VISE.cmd not found in VISE bundle." };
            }

            // 4. Run official non-interactive Install-VISE.cmd preserving existing trainer menu preference
            progress?.Report(new UpdateProgress
            {
                Percent = -1,
                Stage = "vise_installing",
                SourceName = viseRelease.SourceName,
                ComponentName = "VISE"
            });

            var menuChoice = GetInstalledViseMenuChoice(vodkaDir);
            var psi = new ProcessStartInfo
            {
                FileName = "cmd.exe",
                Arguments = $"/c \"\"{installCmd}\" /install \"{vodkaDir}\"\"",
                WorkingDirectory = Path.GetDirectoryName(installCmd)!,
                UseShellExecute = false,
                CreateNoWindow = true,
                RedirectStandardOutput = true,
                RedirectStandardError = true
            };
            if (!string.IsNullOrWhiteSpace(menuChoice))
                psi.Environment["VISE_MENU"] = menuChoice;

            using var proc = Process.Start(psi);
            if (proc == null)
            {
                TryDeleteDirectory(stagingRoot);
                return new UpdateApplyResult { Success = false, ErrorMessage = "Failed to start Install-VISE.cmd." };
            }

            var stdOutTask = proc.StandardOutput.ReadToEndAsync(ct);
            var stdErrTask = proc.StandardError.ReadToEndAsync(ct);
            await proc.WaitForExitAsync(ct);
            var stdOut = await stdOutTask;
            var stdErr = await stdErrTask;

            TryDeleteDirectory(stagingRoot);

            if (proc.ExitCode != 0)
            {
                var detail = !string.IsNullOrWhiteSpace(stdErr) ? stdErr.Trim() : stdOut.Trim();
                if (detail.Length > 260) detail = detail[^260..];
                return new UpdateApplyResult
                {
                    Success = false,
                    ErrorMessage = $"VISE installer failed (exit {proc.ExitCode}): {detail}"
                };
            }

            return new UpdateApplyResult
            {
                Success = true,
                RestartRequired = false,
                UsedSource = viseRelease.SourceName,
                InstalledVersion = viseRelease.TagName
            };
        }
        catch (Exception ex)
        {
            TryDeleteDirectory(stagingRoot);
            return new UpdateApplyResult { Success = false, ErrorMessage = ex.Message };
        }
    }

    private static async Task<string?> VerifySha256Async(string filePath, string assetName, string sumsUrl, CancellationToken ct)
    {
        try
        {
            using var resp = await ApiHttp.GetAsync(sumsUrl, ct);
            if (!resp.IsSuccessStatusCode) return null; // skip if sums file temporarily unavailable
            var text = await resp.Content.ReadAsStringAsync(ct);

            string? expected = null;
            foreach (var rawLine in text.Split('\n'))
            {
                var line = rawLine.Trim();
                if (string.IsNullOrEmpty(line)) continue;
                if (line.Contains(assetName, StringComparison.OrdinalIgnoreCase))
                {
                    var parts = line.Split(new[] { ' ', '\t', '*' }, StringSplitOptions.RemoveEmptyEntries);
                    if (parts.Length >= 2 && parts[0].Length == 64)
                    {
                        expected = parts[0].ToLowerInvariant();
                        break;
                    }
                }
            }
            if (expected == null) return null;

            await using var fs = File.OpenRead(filePath);
            var hash = await SHA256.HashDataAsync(fs, ct);
            var actual = Convert.ToHexString(hash).ToLowerInvariant();
            if (!actual.Equals(expected, StringComparison.OrdinalIgnoreCase))
                return $"SHA-256 mismatch for {assetName}!";
            return null;
        }
        catch
        {
            return null;
        }
    }

    // ==================== INSTALL / UPDATE VICEBOX ====================

    public async Task<UpdateApplyResult> DownloadAndInstallAsync(
        ReleaseInfo release,
        UpdateSourceMode sourceMode,
        ModManagerService modMgr,
        string? vodkaDir,
        ModConfig? cfg,
        IProgress<UpdateProgress>? progress,
        CancellationToken ct = default)
    {
        var stagingRoot = Path.Combine(Path.GetTempPath(), $"ViceBoxUpdate_{Guid.NewGuid():N}");
        var zipPath = Path.Combine(stagingRoot, string.IsNullOrWhiteSpace(release.AssetName) ? "release.zip" : release.AssetName);
        var extractDir = Path.Combine(stagingRoot, "extracted");
        Directory.CreateDirectory(stagingRoot);

        string usedSource = release.SourceName;

        try
        {
            // 1. Download archive (with automatic mirror retry if Auto mode and primary fails)
            bool downloaded = await TryDownloadFileAsync(
                release.DownloadUrl, release.SourceName, release.AssetSize,
                zipPath, progress, "downloading", "ViceBox", ct);
            if (!downloaded && sourceMode == UpdateSourceMode.Auto && !string.IsNullOrWhiteSpace(release.MirrorDownloadUrl))
            {
                usedSource = release.MirrorSourceName ?? "GTAHub";
                progress?.Report(new UpdateProgress
                {
                    Percent = -1,
                    Stage = "mirror_retry",
                    SourceName = usedSource,
                    ComponentName = "ViceBox"
                });
                downloaded = await TryDownloadFileAsync(
                    release.MirrorDownloadUrl, usedSource, release.AssetSize,
                    zipPath, progress, "downloading", "ViceBox", ct);
            }

            if (!downloaded)
            {
                TryDeleteDirectory(stagingRoot);
                return new UpdateApplyResult
                {
                    Success = false,
                    ErrorMessage = "Failed to download release archive from both primary and mirror."
                };
            }

            // 2. Extract safely (prevent Zip-Slip)
            progress?.Report(new UpdateProgress { Percent = -1, Stage = "extracting", SourceName = usedSource, ComponentName = "ViceBox" });
            Directory.CreateDirectory(extractDir);
            ExtractZipSafely(zipPath, extractDir);

            // Detect payload root (handles both flat zips and single top-level folder zips)
            string payloadDir = ResolvePayloadRoot(extractDir);
            if (!File.Exists(Path.Combine(payloadDir, "vc_console.asi")) &&
                !File.Exists(Path.Combine(payloadDir, "ViceBoxLauncher.exe")))
            {
                TryDeleteDirectory(stagingRoot);
                return new UpdateApplyResult
                {
                    Success = false,
                    ErrorMessage = "Downloaded archive does not contain ViceBox files."
                };
            }

            // 3. Apply files to launcher directory (and GTA VI runner directory if configured)
            progress?.Report(new UpdateProgress { Percent = -1, Stage = "applying", SourceName = usedSource, ComponentName = "ViceBox" });

            string currentExePath = Environment.ProcessPath ?? Path.Combine(AppContext.BaseDirectory, "ViceBoxLauncher.exe");
            string installDir = Path.GetDirectoryName(currentExePath) ?? AppContext.BaseDirectory;

            // Update non-locked files in installDir right away
            CopyPayloadNonLauncherFiles(payloadDir, installDir);

            // Refresh mod binaries path so ModManagerService sees the newly unpacked binaries
            modMgr.RefreshBinariesDir();

            // If a valid GTA VI runner with VISE is configured and not running, update installed mod + proxies too!
            if (!string.IsNullOrWhiteSpace(vodkaDir) &&
                modMgr.IsVodkaDirValid(vodkaDir) &&
                modMgr.IsViseInstalled(vodkaDir) &&
                !modMgr.IsVodkaRunning(vodkaDir))
            {
                var state = modMgr.GetInstallState(vodkaDir);
                if (state == ModInstallState.Enabled || state == ModInstallState.Disabled)
                {
                    var effectiveCfg = cfg ?? modMgr.LoadConfig(vodkaDir, "ru");
                    UpdateInstalledRunnerFromPayload(payloadDir, vodkaDir, effectiveCfg, state == ModInstallState.Disabled);
                }
            }

            // 4. If archive contains a newer ViceBoxLauncher.exe, schedule full-directory self-replace + relaunch
            //    (replaces ViceBoxLauncher.exe AND any sidecar/runtime files that were locked while running).
            var newLauncherExe = Path.Combine(payloadDir, "ViceBoxLauncher.exe");
            if (File.Exists(newLauncherExe) && release.ParsedVersion > GetCurrentVersion())
            {
                SpawnSelfReplaceAndRelaunch(
                    currentPid: Environment.ProcessId,
                    payloadDir: payloadDir,
                    installDir: installDir,
                    targetExePath: currentExePath,
                    stagingRoot: stagingRoot,
                    versionTag: release.TagName,
                    sourceName: usedSource);

                return new UpdateApplyResult
                {
                    Success = true,
                    RestartRequired = true,
                    UsedSource = usedSource,
                    InstalledVersion = release.TagName
                };
            }

            TryDeleteDirectory(stagingRoot);
            return new UpdateApplyResult
            {
                Success = true,
                RestartRequired = false,
                UsedSource = usedSource,
                InstalledVersion = release.TagName
            };
        }
        catch (Exception ex)
        {
            TryDeleteDirectory(stagingRoot);
            return new UpdateApplyResult
            {
                Success = false,
                ErrorMessage = ex.Message
            };
        }
    }

    private static async Task<bool> TryDownloadFileAsync(
        string url,
        string sourceName,
        long knownSize,
        string destPath,
        IProgress<UpdateProgress>? progress,
        string stage,
        string componentName,
        CancellationToken ct)
    {
        try
        {
            using var resp = await DownloadHttp.GetAsync(url, HttpCompletionOption.ResponseHeadersRead, ct);
            if (!resp.IsSuccessStatusCode) return false;

            long total = resp.Content.Headers.ContentLength ?? knownSize;
            await using var src = await resp.Content.ReadAsStreamAsync(ct);
            await using var dst = new FileStream(destPath, FileMode.Create, FileAccess.Write, FileShare.None, 81920, useAsync: true);

            var buffer = new byte[81920];
            long downloaded = 0;
            int read;
            var lastReport = DateTime.UtcNow;

            while ((read = await src.ReadAsync(buffer, ct)) > 0)
            {
                await dst.WriteAsync(buffer.AsMemory(0, read), ct);
                downloaded += read;

                var now = DateTime.UtcNow;
                if ((now - lastReport).TotalMilliseconds >= 80 || (total > 0 && downloaded >= total))
                {
                    lastReport = now;
                    double pct = total > 0 ? Math.Clamp(downloaded * 100.0 / total, 0, 100) : -1;
                    progress?.Report(new UpdateProgress
                    {
                        Percent = pct,
                        BytesDownloaded = downloaded,
                        TotalBytes = total,
                        Stage = stage,
                        SourceName = sourceName,
                        ComponentName = componentName
                    });
                }
            }
            return downloaded > 0;
        }
        catch
        {
            try { if (File.Exists(destPath)) File.Delete(destPath); } catch { }
            return false;
        }
    }

    private static void ExtractZipSafely(string zipPath, string destDir)
    {
        var fullDest = Path.GetFullPath(destDir);
        if (!fullDest.EndsWith(Path.DirectorySeparatorChar))
            fullDest += Path.DirectorySeparatorChar;

        using var archive = ZipFile.OpenRead(zipPath);
        foreach (var entry in archive.Entries)
        {
            if (string.IsNullOrEmpty(entry.Name))
                continue;

            var targetPath = Path.GetFullPath(Path.Combine(fullDest, entry.FullName));
            if (!targetPath.StartsWith(fullDest, StringComparison.OrdinalIgnoreCase))
                throw new InvalidOperationException("Blocked unsafe path in release archive.");

            Directory.CreateDirectory(Path.GetDirectoryName(targetPath)!);
            entry.ExtractToFile(targetPath, overwrite: true);
        }
    }

    private static string ResolvePayloadRoot(string extractDir)
    {
        if (File.Exists(Path.Combine(extractDir, "vc_console.asi")) ||
            File.Exists(Path.Combine(extractDir, "ViceBoxLauncher.exe")))
            return extractDir;

        var dirs = Directory.GetDirectories(extractDir);
        if (dirs.Length == 1)
        {
            var sub = dirs[0];
            if (File.Exists(Path.Combine(sub, "vc_console.asi")) ||
                File.Exists(Path.Combine(sub, "ViceBoxLauncher.exe")))
                return sub;
        }
        return extractDir;
    }

    private static void CopyPayloadNonLauncherFiles(string payloadDir, string installDir)
    {
        Directory.CreateDirectory(installDir);
        foreach (var srcFile in Directory.GetFiles(payloadDir, "*", SearchOption.AllDirectories))
        {
            var rel = Path.GetRelativePath(payloadDir, srcFile);
            if (rel.Equals("ViceBoxLauncher.exe", StringComparison.OrdinalIgnoreCase))
                continue;

            var dstFile = Path.Combine(installDir, rel);
            Directory.CreateDirectory(Path.GetDirectoryName(dstFile)!);
            try { File.Copy(srcFile, dstFile, overwrite: true); } catch { }
        }
    }

    private static void UpdateInstalledRunnerFromPayload(
        string payloadDir,
        string vodkaDir,
        ModConfig cfg,
        bool keepDisabled)
    {
        var srcAsi = Path.Combine(payloadDir, "vc_console.asi");
        var pluginsDir = Path.Combine(vodkaDir, "plugins");
        Directory.CreateDirectory(pluginsDir);
        if (File.Exists(srcAsi))
        {
            if (keepDisabled)
            {
                var disDir = Path.Combine(pluginsDir, ".disabled");
                Directory.CreateDirectory(disDir);
                File.Copy(srcAsi, Path.Combine(disDir, "vc_console.asi"), overwrite: true);
            }
            else
            {
                File.Copy(srcAsi, Path.Combine(pluginsDir, "vc_console.asi"), overwrite: true);
            }
        }

        var srcPhoneWeb = Path.Combine(payloadDir, "VicePhoneWeb.exe");
        if (File.Exists(srcPhoneWeb))
        {
            File.Copy(srcPhoneWeb, Path.Combine(pluginsDir, "VicePhoneWeb.exe"), overwrite: true);
        }
        var srcPhoneAsi = Path.Combine(payloadDir, "vice_phone.asi");
        if (File.Exists(srcPhoneAsi))
        {
            if (keepDisabled || !cfg.Phone.Enabled)
            {
                var disDir = Path.Combine(pluginsDir, ".disabled");
                Directory.CreateDirectory(disDir);
                File.Copy(srcPhoneAsi, Path.Combine(disDir, "vice_phone.asi"), overwrite: true);
            }
            else
            {
                File.Copy(srcPhoneAsi, Path.Combine(pluginsDir, "vice_phone.asi"), overwrite: true);
            }
        }

        var srcD3d8 = Path.Combine(payloadDir, "d3d8.dll");
        var srcDinput8 = Path.Combine(payloadDir, "dinput8.dll");
        var srcDxgi = Path.Combine(payloadDir, "dxgi.dll");

        foreach (var g in cfg.Games)
        {
            if (!g.ExeExists || string.IsNullOrWhiteSpace(g.GameDir) || !Directory.Exists(g.GameDir))
                continue;
            if (!g.RequiresProxy) continue;
            var kind = g.Capture;
            try
            {
                if (kind == ProxyKind.DirectX8_x86)
                {
                    if (File.Exists(srcD3d8)) File.Copy(srcD3d8, Path.Combine(g.GameDir, "d3d8.dll"), overwrite: true);
                    if (File.Exists(srcDinput8)) File.Copy(srcDinput8, Path.Combine(g.GameDir, "dinput8.dll"), overwrite: true);
                }
                else
                {
                    if (File.Exists(srcDxgi)) File.Copy(srcDxgi, Path.Combine(g.GameDir, "dxgi.dll"), overwrite: true);
                }
            }
            catch { }
        }
    }

    private static void SpawnSelfReplaceAndRelaunch(
        int currentPid,
        string payloadDir,
        string installDir,
        string targetExePath,
        string stagingRoot,
        string versionTag,
        string sourceName)
    {
        var scriptPath = Path.Combine(Path.GetTempPath(), $"vicebox_apply_{Guid.NewGuid():N}.ps1");
        var sb = new StringBuilder();
        sb.AppendLine("param()");
        sb.AppendLine("$ErrorActionPreference = 'SilentlyContinue'");
        sb.AppendLine($"$waitPid = {currentPid}");
        sb.AppendLine($"$payload = '{EscapePsSingle(payloadDir)}'");
        sb.AppendLine($"$installDir = '{EscapePsSingle(installDir)}'");
        sb.AppendLine($"$dstExe = '{EscapePsSingle(targetExePath)}'");
        sb.AppendLine($"$stage = '{EscapePsSingle(stagingRoot)}'");
        sb.AppendLine($"$ver = '{EscapePsSingle(versionTag)}'");
        sb.AppendLine($"$source = '{EscapePsSingle(sourceName)}'");
        sb.AppendLine("for ($i = 0; $i -lt 60; $i++) {");
        sb.AppendLine("    if (-not (Get-Process -Id $waitPid -ErrorAction SilentlyContinue)) { break }");
        sb.AppendLine("    Start-Sleep -Milliseconds 250");
        sb.AppendLine("}");
        // Copy ALL files from payloadDir into installDir once the launcher process has exited
        // (guarantees ViceBoxLauncher.exe AND any sidecar/runtime DLLs are cleanly replaced).
        sb.AppendLine("$srcRoot = $payload.TrimEnd('\\') + '\\'");
        sb.AppendLine("for ($attempt = 0; $attempt -lt 15; $attempt++) {");
        sb.AppendLine("    $allOk = $true");
        sb.AppendLine("    Get-ChildItem -LiteralPath $payload -Recurse -File | ForEach-Object {");
        sb.AppendLine("        $rel = $_.FullName.Substring($srcRoot.Length)");
        sb.AppendLine("        $outPath = Join-Path $installDir $rel");
        sb.AppendLine("        $outDir = Split-Path -Parent $outPath");
        sb.AppendLine("        if (-not (Test-Path -LiteralPath $outDir)) { New-Item -ItemType Directory -Path $outDir -Force | Out-Null }");
        sb.AppendLine("        try { Copy-Item -LiteralPath $_.FullName -Destination $outPath -Force -ErrorAction Stop } catch { $allOk = $false }");
        sb.AppendLine("    }");
        sb.AppendLine("    if ($allOk) { break }");
        sb.AppendLine("    Start-Sleep -Milliseconds 300");
        sb.AppendLine("}");
        sb.AppendLine("Start-Process -FilePath $dstExe -ArgumentList @('--updated', $ver, '--source', $source)");
        sb.AppendLine("Start-Sleep -Seconds 2");
        sb.AppendLine("Remove-Item -LiteralPath $stage -Recurse -Force -ErrorAction SilentlyContinue");
        sb.AppendLine("Remove-Item -LiteralPath $MyInvocation.MyCommand.Path -Force -ErrorAction SilentlyContinue");

        File.WriteAllText(scriptPath, sb.ToString(), new UTF8Encoding(false));

        Process.Start(new ProcessStartInfo
        {
            FileName = "powershell.exe",
            Arguments = $"-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File \"{scriptPath}\"",
            CreateNoWindow = true,
            UseShellExecute = false
        });
    }

    private static string EscapePsSingle(string s) => s.Replace("'", "''");

    private static void TryDeleteDirectory(string path)
    {
        try { if (Directory.Exists(path)) Directory.Delete(path, true); } catch { }
    }

    private static string? GetString(JsonElement el, string prop) =>
        el.TryGetProperty(prop, out var v) && v.ValueKind == JsonValueKind.String ? v.GetString() : null;

    private static bool GetBool(JsonElement el, string prop) =>
        el.TryGetProperty(prop, out var v) && v.ValueKind == JsonValueKind.True;
}
