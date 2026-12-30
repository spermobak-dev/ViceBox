using System;
using System.Diagnostics;
using System.IO;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Threading;
using Microsoft.Win32;
using ViceBoxLauncher.Models;
using ViceBoxLauncher.Services;

namespace ViceBoxLauncher;

public partial class MainWindow : Window
{
    private readonly ModManagerService _mgr = new();
    private readonly LocalizationService _loc = new();
    private readonly UpdateService _updater = new();
    private readonly DispatcherTimer _statusTimer;
    private readonly DispatcherTimer _toastTimer;

    private LauncherPrefs _prefs = new();
    private ModConfig _cfg = new();
    private UpdateCheckResult? _lastUpdateCheck;
    private ViseCheckResult? _lastViseCheck;
    private bool _isUpdating;
    private bool _isCheckingUpdates;
    private bool _isInitializing = true;
    private int _editingGameIndex = -1; // -1 = new game, >=0 = existing index
    private int _rebindSlot = -1;       // 0=toggle, 1=menu, 2=mode3d, 3=stop, 4=fullscreen

    public MainWindow()
    {
        InitializeComponent();

        TxtAppVersion.Text = UpdateService.GetCurrentVersionString();

        _prefs = _mgr.LoadPrefs();
        _loc.SetLanguage(_prefs.Language);

        TxtVodkaDir.Text = _prefs.VodkaDir;
        LoadConfigFromVodka();
        ApplyLocalization();
        RefreshAllUi();
        _isInitializing = false;

        _statusTimer = new DispatcherTimer { Interval = TimeSpan.FromSeconds(2) };
        _statusTimer.Tick += (_, _) => UpdateProcessAndStatusBadges();
        _statusTimer.Start();

        _toastTimer = new DispatcherTimer { Interval = TimeSpan.FromSeconds(4.5) };
        _toastTimer.Tick += (_, _) => { ToastBar.Visibility = Visibility.Collapsed; _toastTimer.Stop(); };

        Loaded += MainWindow_Loaded;
    }

    private async void MainWindow_Loaded(object sender, RoutedEventArgs e)
    {
        var args = Environment.GetCommandLineArgs();
        string? updatedVer = null;
        string? updatedSrc = null;
        for (int i = 1; i < args.Length - 1; i++)
        {
            if (args[i] == "--updated") updatedVer = args[i + 1];
            else if (args[i] == "--source") updatedSrc = args[i + 1];
            else if (args[i] == "--tab")
            {
                if (args[i + 1].Equals("games", StringComparison.OrdinalIgnoreCase)) NavGames.IsChecked = true;
                else if (args[i + 1].Equals("settings", StringComparison.OrdinalIgnoreCase)) NavSettings.IsChecked = true;
            }
        }
        if (!string.IsNullOrWhiteSpace(updatedVer))
        {
            ShowToast(string.Format(_loc.T("msg_updated_success"), updatedVer, updatedSrc ?? "GitHub"));
        }

        if (_prefs.AutoCheckUpdates || !_mgr.HasCompiledBinaries)
        {
            await Task.Delay(500);
            await RunUpdateCheckAsync(silentIfUpToDate: true);
        }
    }

    private void LoadConfigFromVodka()
    {
        _cfg = _mgr.LoadConfig(TxtVodkaDir.Text.Trim(), _loc.CurrentLang);
        if (!string.IsNullOrEmpty(_cfg.Language) && File.Exists(_mgr.GetIniPath(TxtVodkaDir.Text.Trim())))
        {
            _loc.SetLanguage(_cfg.Language);
            _prefs.Language = _loc.CurrentLang;
        }
    }

    private void ApplyLocalization()
    {
        Title = _loc.T("app_title");

        // Connected RU / EN segmented toggle
        bool isRu = _loc.CurrentLang == "ru";
        BtnLangRu.Background = isRu ? (Brush)FindResource("BgElevated") : Brushes.Transparent;
        BtnLangRu.Foreground = isRu ? (Brush)FindResource("TextPrimary") : (Brush)FindResource("TextMuted");
        BtnLangEn.Background = !isRu ? (Brush)FindResource("BgElevated") : Brushes.Transparent;
        BtnLangEn.Foreground = !isRu ? (Brush)FindResource("TextPrimary") : (Brush)FindResource("TextMuted");

        // Top nav & command strip
        LblModSwitchTitle.Text = _loc.T("mod_switch_title");
        TxtNavOverview.Text = _loc.T("nav_overview");
        TxtNavGames.Text = _loc.T("nav_games");
        TxtNavSettings.Text = _loc.T("nav_settings");
        BtnUninstall.Content = _loc.T("btn_uninstall");

        // Updates section
        LblSecUpdateTitle.Text = _loc.T("sec_update_title");
        LblSecUpdateDesc.Text = _loc.T("sec_update_desc");
        LblUpdateSource.Text = _loc.T("lbl_update_source");
        LblAutoCheck.Text = _loc.T("lbl_auto_check");
        BtnCheckUpdate.Content = _loc.T("btn_check_update");
        BtnOpenRelease.Content = _loc.T("btn_open_release");
        BtnUpdateAll.Content = _loc.T("btn_update_all");

        bool prevInitUpd = _isInitializing;
        _isInitializing = true;
        CmbUpdateSource.Items.Clear();
        CmbUpdateSource.Items.Add(_loc.T("upd_src_auto"));
        CmbUpdateSource.Items.Add(_loc.T("upd_src_github"));
        CmbUpdateSource.Items.Add(_loc.T("upd_src_gtahub"));
        CmbUpdateSource.SelectedIndex = Math.Clamp((int)_prefs.UpdateSource, 0, 2);
        ChkAutoCheckUpdates.IsChecked = _prefs.AutoCheckUpdates;
        _isInitializing = prevInitUpd;

        // Overview
        LblSecVodkaTitle.Text = _loc.T("sec_vodka_title");
        LblSecVodkaDesc.Text = _loc.T("sec_vodka_desc");
        BtnBrowseVodka.Content = _loc.T("btn_browse");
        BtnAutoVodka.Content = _loc.T("btn_autodetect");
        LblSecQuickGameTitle.Text = _loc.T("sec_quick_game_title");
        LblSecQuickGameDesc.Text = _loc.T("sec_quick_game_desc");
        LblActiveGame.Text = _loc.T("lbl_active_game");
        LblExePath.Text = _loc.T("lbl_exe_path");
        BtnQuickPickExe.Content = _loc.T("btn_pick_exe");
        BtnManageGames.Content = _loc.T("btn_manage_games");
        BtnApplyInstall.Content = _loc.T("btn_apply_install");
        var (_, runnerName) = _mgr.DetectRunner(TxtVodkaDir.Text.Trim());
        BtnLaunchVodka.Content = string.Format(_loc.T("btn_launch_vodka"), runnerName);
        BtnOpenPlugins.Content = _loc.T("btn_open_plugins");

        // Games
        LblSecGamesTitle.Text = _loc.T("sec_games_title");
        LblSecGamesDesc.Text = _loc.T("sec_games_desc");
        BtnAddGame.Content = _loc.T("btn_add_game");
        BtnSyncProxies.Content = _loc.T("btn_sync_proxies");
        LblEditName.Text = _loc.T("edit_name");
        LblEditSub.Text = _loc.T("edit_sub");
        LblEditExe.Text = _loc.T("edit_exe");
        BtnEditBrowseExe.Content = _loc.T("btn_browse");
        LblEditArgs.Text = _loc.T("edit_args");
        LblEditEngine.Text = _loc.T("edit_engine");
        BtnEditSave.Content = _loc.T("btn_save_game");
        BtnEditCancel.Content = _loc.T("btn_cancel");

        var prevEngine = CmbEditEngine.SelectedValue;
        CmbEditEngine.ItemsSource = new Dictionary<ProxyKind, string>
        {
            [ProxyKind.GameCapture] = _loc.T("engine_game"),
            [ProxyKind.DirectX8_x86] = _loc.T("engine_dx8"),
            [ProxyKind.DirectX11_x64] = _loc.T("engine_dx11"),
            [ProxyKind.WindowCapture] = _loc.T("engine_window")
        };
        CmbEditEngine.SelectedValue = prevEngine ?? ProxyKind.GameCapture;

        // Settings
        LblSecDisplayTitle.Text = _loc.T("sec_display_title");
        LblSubDisplay.Text = _loc.T("sub_display_title");
        LblSitBehavior.Text = _loc.T("lbl_sit_behavior");
        LblOutputMode.Text = _loc.T("lbl_output_mode");
        LblFpsLimit.Text = _loc.T("lbl_fps_limit");
        LblBrightness.Text = _loc.T("lbl_brightness");
        LblTvStabilizer.Text = _loc.T("lbl_tv_stabilizer");
        LblBlockNative.Text = _loc.T("lbl_block_native");
        LblAspect.Text = _loc.T("lbl_aspect");
        LblFastBink.Text = _loc.T("lbl_fast_bink");
        LblScanlines.Text = _loc.T("lbl_scanlines");

        LblSecKeysTitle.Text = _loc.T("sec_keys_title");
        LblSecKeysDesc.Text = _loc.T("sec_keys_desc");
        LblKeyToggle.Text = _loc.T("key_toggle");
        LblKeyMenu.Text = _loc.T("key_menu");
        LblKeyFullscreen.Text = _loc.T("key_fullscreen");
        LblKeyStop.Text = _loc.T("key_stop");
        LblKeyMode3d.Text = _loc.T("key_mode3d");
        BtnResetKeys.Content = _loc.T("btn_reset_keys");
        BtnSaveSettings.Content = _loc.T("btn_save_settings");

        // Phone section (VicePhone)
        LblSecPhoneTitle.Text = _loc.T("sec_phone_title");
        LblSecPhoneDesc.Text = _loc.T("sec_phone_desc");
        LblPhoneEnabled.Text = _loc.T("lbl_phone_enabled");
        LblPhoneYtMode.Text = _loc.T("lbl_phone_yt_mode");
        LblPhoneProxy.Text = _loc.T("lbl_phone_proxy");
        LblPhoneHints.Text = _loc.T("lbl_phone_hints");
        LblPhoneGpu.Text = _loc.T("lbl_phone_gpu");
        LblPhoneMouseKey.Text = _loc.T("lbl_phone_mouse_key");

        PopulateSettingsCombos();
        UpdateProcessAndStatusBadges();
        RebuildGameCards();
        RefreshKeyButtons();
        RenderUpdateUi();
    }

    private void PopulateSettingsCombos()
    {
        bool prevInit = _isInitializing;
        _isInitializing = true;

        CmbSitBehavior.Items.Clear();
        CmbSitBehavior.Items.Add(_loc.T("sit_picker"));
        CmbSitBehavior.Items.Add(_loc.T("sit_direct"));
        CmbSitBehavior.Items.Add(_loc.T("sit_manual"));
        CmbSitBehavior.SelectedIndex = _cfg.AutoLaunchOnConsole == 0 ? 2 : (_cfg.ShowLauncherOnSit != 0 ? 0 : 1);

        CmbOutputMode.Items.Clear();
        CmbOutputMode.Items.Add(_loc.T("out_3d"));
        CmbOutputMode.Items.Add(_loc.T("out_2d"));
        CmbOutputMode.SelectedIndex = (_cfg.Bink3dMode != 0 && _cfg.Enable2dOverlay == 0) ? 0 : 1;

        CmbFpsLimit.Items.Clear();
        CmbFpsLimit.Items.Add("20 FPS");
        CmbFpsLimit.Items.Add("30 FPS");
        CmbFpsLimit.Items.Add("45 FPS");
        CmbFpsLimit.Items.Add("60 FPS");
        CmbFpsLimit.Items.Add(_loc.T("fps_unlimited"));
        CmbFpsLimit.SelectedIndex = _cfg.VcFpsLimit switch
        {
            20 => 0,
            30 => 1,
            45 => 2,
            60 => 3,
            _ => 4
        };

        CmbAspect.Items.Clear();
        CmbAspect.Items.Add(_loc.T("aspect_16_9"));
        CmbAspect.Items.Add(_loc.T("aspect_4_3"));
        CmbAspect.SelectedIndex = _cfg.KeepAspect != 0 ? 1 : 0;

        SldBrightness.Value = Math.Clamp(_cfg.TvBrightness, 80, 130);
        TxtBrightnessVal.Text = $"{(int)SldBrightness.Value}%";

        CmbTvStabilizer.Items.Clear();
        CmbTvStabilizer.Items.Add(_loc.T("stab_off"));
        CmbTvStabilizer.Items.Add(_loc.T("stab_20"));
        CmbTvStabilizer.Items.Add(_loc.T("stab_25"));
        CmbTvStabilizer.Items.Add(_loc.T("stab_30"));
        CmbTvStabilizer.SelectedIndex = _cfg.TvFpsStabilizer switch
        {
            0 => 0,
            20 => 1,
            25 => 2,
            _ => 3
        };
        ChkBlockNative.IsChecked = _cfg.BlockNativeTvGames != 0;
        ChkFastBink.IsChecked = _cfg.FastBinkPath != 0;
        ChkScanlines.IsChecked = _cfg.Scanlines != 0;

        ChkPhoneEnabled.IsChecked = _cfg.Phone.Enabled;
        CmbPhoneYtMode.Items.Clear();
        CmbPhoneYtMode.Items.Add(_loc.T("phone_yt_shorts"));
        CmbPhoneYtMode.Items.Add(_loc.T("phone_yt_full"));
        CmbPhoneYtMode.SelectedIndex = _cfg.Phone.YoutubeStartShorts != 0 ? 0 : 1;
        TxtPhoneProxy.Text = _cfg.Phone.ProxyServer ?? "";
        ChkPhoneHints.IsChecked = _cfg.Phone.ShowHints != 0;
        ChkPhoneGpu.IsChecked = _cfg.Phone.UseGpu != 0;

        _isInitializing = prevInit;
    }

    private void PullSettingsFromUi()
    {
        _cfg.Language = _loc.CurrentLang;
        switch (CmbSitBehavior.SelectedIndex)
        {
            case 0: _cfg.AutoLaunchOnConsole = 1; _cfg.ShowLauncherOnSit = 1; break;
            case 1: _cfg.AutoLaunchOnConsole = 1; _cfg.ShowLauncherOnSit = 0; break;
            default: _cfg.AutoLaunchOnConsole = 0; _cfg.ShowLauncherOnSit = 1; break;
        }
        bool is3d = CmbOutputMode.SelectedIndex == 0;
        _cfg.Bink3dMode = is3d ? 1 : 0;
        _cfg.Enable2dOverlay = is3d ? 0 : 1;

        _cfg.VcFpsLimit = CmbFpsLimit.SelectedIndex switch
        {
            0 => 20,
            1 => 30,
            2 => 45,
            3 => 60,
            _ => 999
        };
        _cfg.KeepAspect = CmbAspect.SelectedIndex == 1 ? 1 : 0;
        _cfg.TvBrightness = (int)SldBrightness.Value;
        _cfg.TvFpsStabilizer = CmbTvStabilizer.SelectedIndex switch
        {
            0 => 0,
            1 => 20,
            2 => 25,
            _ => 30
        };
        _cfg.BlockNativeTvGames = ChkBlockNative.IsChecked == true ? 1 : 0;
        _cfg.FastBinkPath = ChkFastBink.IsChecked == true ? 1 : 0;
        _cfg.Scanlines = ChkScanlines.IsChecked == true ? 1 : 0;

        _cfg.Phone.Enabled = ChkPhoneEnabled.IsChecked == true;
        _cfg.Phone.YoutubeStartShorts = CmbPhoneYtMode.SelectedIndex == 0 ? 1 : 0;
        _cfg.Phone.ProxyServer = TxtPhoneProxy.Text.Trim();
        _cfg.Phone.ShowHints = ChkPhoneHints.IsChecked == true ? 1 : 0;
        _cfg.Phone.UseGpu = ChkPhoneGpu.IsChecked == true ? 1 : 0;
    }

    private void RefreshAllUi()
    {
        UpdateProcessAndStatusBadges();
        RefreshQuickGameSelector();
        RebuildGameCards();
        PopulateSettingsCombos();
        RefreshKeyButtons();
    }

    private void UpdateProcessAndStatusBadges()
    {
        _mgr.RefreshBinariesDir();
        var vodkaDir = TxtVodkaDir.Text.Trim();
        var (runnerExe, runnerName) = _mgr.DetectRunner(vodkaDir);
        bool vodkaOk = _mgr.IsVodkaDirValid(vodkaDir);
        bool viseOk = _mgr.IsViseInstalled(vodkaDir);
        bool binsOk = _mgr.HasCompiledBinaries;
        bool running = _mgr.IsVodkaRunning(vodkaDir);
        var state = _mgr.GetInstallState(vodkaDir);
        var viseVer = UpdateService.GetInstalledViseVersion(vodkaDir);

        // Command strip heading & process status
        TxtHeroTitle.Text = (_cfg.Games.Count > 0 && _cfg.ActiveGameIdx >= 0 && _cfg.ActiveGameIdx < _cfg.Games.Count)
            ? _cfg.Games[_cfg.ActiveGameIdx].Name
            : _loc.T("hero_empty");

        TxtVodkaProc.Text = string.Format(_loc.T(running ? "vodka_running" : "vodka_stopped"), runnerName);
        TxtVodkaProc.Foreground = (Brush)FindResource(running ? "StatusOk" : "TextSecondary");
        BtnLaunchVodka.Content = string.Format(_loc.T("btn_launch_vodka"), runnerName);

        // Plain typographic readiness indicators
        TxtStatusRunner.Text = vodkaOk
            ? string.Format(_loc.T("badge_vodka_ok"), !string.IsNullOrEmpty(runnerExe) ? Path.GetFileName(runnerExe) : runnerName)
            : _loc.T("badge_vodka_miss");
        TxtStatusRunner.Foreground = (Brush)FindResource(vodkaOk ? "StatusOk" : "StatusError");

        TxtStatusVise.Text = viseOk
            ? (!string.IsNullOrWhiteSpace(viseVer) && viseVer != "0.0.0"
                ? string.Format(_loc.T("badge_vise_ok"), viseVer)
                : _loc.T("badge_vise_ok_plain"))
            : _loc.T("badge_vise_miss");
        TxtStatusVise.Foreground = (Brush)FindResource(viseOk ? "StatusOk" : "StatusWarn");

        TxtStatusBins.Text = _loc.T(binsOk ? "badge_bins_ok" : "badge_bins_miss");
        TxtStatusBins.Foreground = (Brush)FindResource(binsOk ? "StatusOk" : "StatusWarn");

        // Master hardware toggle
        bool prevInit = _isInitializing;
        _isInitializing = true;
        switch (state)
        {
            case ModInstallState.Enabled:
                TxtModState.Text = _loc.T("mod_enabled");
                TxtModState.Foreground = (Brush)FindResource("StatusOk");
                ChkModEnabled.IsChecked = true;
                ChkModEnabled.IsEnabled = true;
                break;
            case ModInstallState.Disabled:
                TxtModState.Text = _loc.T("mod_disabled");
                TxtModState.Foreground = (Brush)FindResource("StatusWarn");
                ChkModEnabled.IsChecked = false;
                ChkModEnabled.IsEnabled = true;
                break;
            case ModInstallState.NotInstalled:
                TxtModState.Text = _loc.T("mod_not_installed");
                TxtModState.Foreground = (Brush)FindResource("TextSecondary");
                ChkModEnabled.IsChecked = false;
                ChkModEnabled.IsEnabled = binsOk;
                break;
            case ModInstallState.ViseMissing:
                TxtModState.Text = _loc.T("mod_no_vise");
                TxtModState.Foreground = (Brush)FindResource("StatusError");
                ChkModEnabled.IsChecked = false;
                ChkModEnabled.IsEnabled = false;
                break;
            default:
                TxtModState.Text = _loc.T("mod_no_vodka");
                TxtModState.Foreground = (Brush)FindResource("StatusError");
                ChkModEnabled.IsChecked = false;
                ChkModEnabled.IsEnabled = false;
                break;
        }
        _isInitializing = prevInit;

        var (launchExe, _) = _mgr.DetectLaunchTarget(vodkaDir);
        BtnLaunchVodka.IsEnabled = !string.IsNullOrEmpty(launchExe) && !running;
        BtnOpenPlugins.IsEnabled = vodkaOk;
        BtnUninstall.IsEnabled = state == ModInstallState.Enabled || state == ModInstallState.Disabled;
    }

    private void RefreshQuickGameSelector()
    {
        bool prevInit = _isInitializing;
        _isInitializing = true;

        CmbQuickGame.Items.Clear();
        if (_cfg.Games.Count == 0)
        {
            CmbQuickGame.Items.Add(_loc.T("no_games_yet"));
            CmbQuickGame.SelectedIndex = 0;
            TxtQuickExe.Text = "";
            TxtHeroTitle.Text = _loc.T("hero_empty");
        }
        else
        {
            foreach (var g in _cfg.Games)
                CmbQuickGame.Items.Add(g.Name);
            _cfg.ActiveGameIdx = Math.Clamp(_cfg.ActiveGameIdx, 0, _cfg.Games.Count - 1);
            CmbQuickGame.SelectedIndex = _cfg.ActiveGameIdx;
            TxtQuickExe.Text = _cfg.Games[_cfg.ActiveGameIdx].ExePath;
            TxtHeroTitle.Text = _cfg.Games[_cfg.ActiveGameIdx].Name;
        }

        _isInitializing = prevInit;
    }

    private void RebuildGameCards()
    {
        PanelGamesList.Children.Clear();
        if (_cfg.Games.Count == 0)
        {
            PanelGamesList.Children.Add(new TextBlock
            {
                Text = _loc.T("no_games_yet"),
                Foreground = (Brush)FindResource("TextSecondary"),
                FontSize = 14,
                Margin = new Thickness(0, 28, 0, 28)
            });
            return;
        }

        for (int i = 0; i < _cfg.Games.Count; i++)
        {
            int idx = i;
            var g = _cfg.Games[i];
            bool isDef = i == _cfg.ActiveGameIdx;
            bool exists = g.ExeExists;
            bool proxyOk = exists && _mgr.IsProxyInstalledForGame(g);
            var kind = g.Capture;

            // Editorial horizontal row with 1px bottom hairline divider (zero boxed card walls or pill badges)
            var row = new Border
            {
                Background = Brushes.Transparent,
                BorderBrush = (Brush)FindResource("BorderHairline"),
                BorderThickness = new Thickness(0, 0, 0, 1),
                Padding = new Thickness(0, 16, 0, 16)
            };

            var grid = new Grid();
            grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(16) });
            grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });

            // Thin vermilion marker only for active default game
            if (isDef)
            {
                var marker = new Border
                {
                    Width = 3,
                    CornerRadius = new CornerRadius(1.5),
                    Background = (Brush)FindResource("AccentPrimary"),
                    HorizontalAlignment = HorizontalAlignment.Left,
                    Margin = new Thickness(0, 2, 0, 2)
                };
                Grid.SetColumn(marker, 0);
                grid.Children.Add(marker);
            }

            // Middle metadata (plain typographic hierarchy)
            var info = new StackPanel { Margin = new Thickness(0, 0, 16, 0) };
            var titleRow = new StackPanel { Orientation = Orientation.Horizontal };
            titleRow.Children.Add(new TextBlock
            {
                Text = g.Name,
                FontFamily = (FontFamily)FindResource("FontDisplay"),
                Foreground = (Brush)FindResource("TextPrimary"),
                FontWeight = FontWeights.SemiBold,
                FontSize = 16,
                VerticalAlignment = VerticalAlignment.Center
            });
            if (isDef)
            {
                titleRow.Children.Add(new TextBlock
                {
                    Text = " · " + _loc.T("lbl_default_badge"),
                    Foreground = (Brush)FindResource("AccentPrimary"),
                    FontSize = 14,
                    FontWeight = FontWeights.Medium,
                    VerticalAlignment = VerticalAlignment.Center
                });
            }
            info.Children.Add(titleRow);

            info.Children.Add(new TextBlock
            {
                Text = g.ExePath,
                Foreground = (Brush)FindResource("TextSecondary"),
                FontSize = 13,
                Margin = new Thickness(0, 4, 0, 4),
                TextTrimming = TextTrimming.CharacterEllipsis
            });

            string kindLabel = kind switch
            {
                ProxyKind.DirectX8_x86 => "DirectX 8 (32-bit)",
                ProxyKind.WindowCapture => "Window Capture",
                ProxyKind.GameCapture => _loc.T("engine_game"),
                _ => "DirectX 11 (64-bit)"
            };

            var metaLine = new StackPanel { Orientation = Orientation.Horizontal };
            metaLine.Children.Add(new TextBlock
            {
                Text = kindLabel,
                Foreground = (Brush)FindResource("TextMuted"),
                FontSize = 13
            });
            metaLine.Children.Add(new TextBlock
            {
                Text = " · ",
                Foreground = (Brush)FindResource("TextMuted"),
                FontSize = 13
            });
            if (!exists)
            {
                metaLine.Children.Add(new TextBlock
                {
                    Text = _loc.T("exe_missing"),
                    Foreground = (Brush)FindResource("StatusError"),
                    FontSize = 13
                });
            }
            else if (proxyOk)
            {
                metaLine.Children.Add(new TextBlock
                {
                    Text = _loc.T(g.RequiresProxy ? "proxy_ok" : "no_proxy"),
                    Foreground = (Brush)FindResource("StatusOk"),
                    FontSize = 13
                });
            }
            else
            {
                metaLine.Children.Add(new TextBlock
                {
                    Text = _loc.T("proxy_miss"),
                    Foreground = (Brush)FindResource("StatusWarn"),
                    FontSize = 13
                });
            }
            info.Children.Add(metaLine);

            Grid.SetColumn(info, 1);
            grid.Children.Add(info);

            // Quiet inline row actions
            var btns = new StackPanel { Orientation = Orientation.Horizontal, VerticalAlignment = VerticalAlignment.Center };
            if (!isDef)
            {
                var btnDef = new Button
                {
                    Style = (Style)FindResource("QuietBtn"),
                    Content = _loc.T("btn_make_default"),
                    Margin = new Thickness(0, 0, 4, 0)
                };
                btnDef.Click += (_, _) =>
                {
                    _cfg.ActiveGameIdx = idx;
                    RefreshQuickGameSelector();
                    RebuildGameCards();
                    SaveConfigIfValid();
                };
                btns.Children.Add(btnDef);
            }

            var btnEdit = new Button
            {
                Style = (Style)FindResource("QuietBtn"),
                Content = _loc.T("btn_edit"),
                Margin = new Thickness(0, 0, 4, 0)
            };
            btnEdit.Click += (_, _) => OpenGameEditor(idx);
            btns.Children.Add(btnEdit);

            var btnDel = new Button
            {
                Style = (Style)FindResource("DangerQuietBtn"),
                Content = _loc.T("btn_remove")
            };
            btnDel.Click += (_, _) => RemoveGameAt(idx);
            btns.Children.Add(btnDel);

            Grid.SetColumn(btns, 2);
            grid.Children.Add(btns);

            row.Child = grid;
            PanelGamesList.Children.Add(row);
        }
    }

    private void ShowToast(string msg, bool isError = false)
    {
        TxtToast.Text = msg;
        TxtToast.Foreground = (Brush)FindResource(isError ? "StatusError" : "StatusOk");
        ToastBar.Visibility = Visibility.Visible;
        _toastTimer.Stop();
        _toastTimer.Start();
    }

    private void SaveConfigIfValid()
    {
        var vodkaDir = TxtVodkaDir.Text.Trim();
        if (_mgr.IsVodkaDirValid(vodkaDir))
        {
            PullSettingsFromUi();
            _mgr.SaveConfig(vodkaDir, _cfg);
        }
    }

    // --- Window Chrome & Language ---
    private void TitleBar_MouseLeftButtonDown(object sender, MouseButtonEventArgs e)
    {
        if (e.ClickCount == 2)
        {
            WindowState = WindowState == WindowState.Maximized ? WindowState.Normal : WindowState.Maximized;
        }
        else
        {
            DragMove();
        }
    }

    private void BtnMinimize_Click(object sender, RoutedEventArgs e) => WindowState = WindowState.Minimized;
    private void BtnClose_Click(object sender, RoutedEventArgs e) => Close();

    private void BtnLangRu_Click(object sender, RoutedEventArgs e) => SwitchLanguage("ru");
    private void BtnLangEn_Click(object sender, RoutedEventArgs e) => SwitchLanguage("en");

    private void SwitchLanguage(string lang)
    {
        _loc.SetLanguage(lang);
        _prefs.Language = lang;
        _cfg.Language = lang;
        _mgr.SavePrefs(_prefs);
        SaveConfigIfValid();
        ApplyLocalization();
        RefreshQuickGameSelector();
    }

    // --- Navigation ---
    private void Nav_Checked(object sender, RoutedEventArgs e)
    {
        if (ViewOverview == null || ViewGames == null || ViewSettings == null) return;
        ViewOverview.Visibility = NavOverview.IsChecked == true ? Visibility.Visible : Visibility.Collapsed;
        ViewGames.Visibility = NavGames.IsChecked == true ? Visibility.Visible : Visibility.Collapsed;
        ViewSettings.Visibility = NavSettings.IsChecked == true ? Visibility.Visible : Visibility.Collapsed;
        _rebindSlot = -1;
        RefreshKeyButtons();
    }

    private void BtnManageGames_Click(object sender, RoutedEventArgs e) => NavGames.IsChecked = true;
    private void TxtUpdateNoticeLink_Click(object sender, MouseButtonEventArgs e) => NavOverview.IsChecked = true;

    // --- Master Enable / Disable Mod Switch ---
    private void ChkModEnabled_Click(object sender, RoutedEventArgs e)
    {
        if (_isInitializing) return;
        var vodkaDir = TxtVodkaDir.Text.Trim();
        bool wantEnabled = ChkModEnabled.IsChecked == true;

        if (_mgr.IsVodkaRunning(vodkaDir))
        {
            var (_, rn) = _mgr.DetectRunner(vodkaDir);
            ShowToast(string.Format(_loc.T("msg_vodka_running_block"), rn), isError: true);
            UpdateProcessAndStatusBadges();
            return;
        }
        if (!_mgr.IsVodkaDirValid(vodkaDir))
        {
            ShowToast(_loc.T("msg_invalid_vodka"), isError: true);
            UpdateProcessAndStatusBadges();
            return;
        }
        if (!_mgr.IsViseInstalled(vodkaDir))
        {
            ShowToast(_loc.T("msg_vise_missing"), isError: true);
            UpdateProcessAndStatusBadges();
            return;
        }

        try
        {
            PullSettingsFromUi();
            _mgr.SetModEnabled(vodkaDir, _cfg, wantEnabled);
            ShowToast(_loc.T(wantEnabled ? "msg_enabled_ok" : "msg_disabled_ok"));
        }
        catch (Exception ex)
        {
            ShowToast(ex.Message, isError: true);
        }
        RefreshAllUi();
    }

    // --- VODKA Directory ---
    private void TxtVodkaDir_TextChanged(object sender, TextChangedEventArgs e)
    {
        if (_isInitializing) return;
        var dir = TxtVodkaDir.Text.Trim();
        _prefs.VodkaDir = dir;
        _mgr.SavePrefs(_prefs);
        if (_mgr.IsVodkaDirValid(dir))
        {
            LoadConfigFromVodka();
            ApplyLocalization();
        }
        RefreshAllUi();
        RenderUpdateUi();
    }

    private void BtnBrowseVodka_Click(object sender, RoutedEventArgs e)
    {
        var dlg = new OpenFolderDialog
        {
            Title = _loc.T("sec_vodka_title"),
            InitialDirectory = Directory.Exists(TxtVodkaDir.Text) ? TxtVodkaDir.Text : @"C:\"
        };
        if (dlg.ShowDialog() == true)
        {
            TxtVodkaDir.Text = dlg.FolderName;
        }
    }

    private void BtnAutoVodka_Click(object sender, RoutedEventArgs e)
    {
        var found = _mgr.AutoDetectVodkaDir();
        if (!string.IsNullOrEmpty(found))
        {
            TxtVodkaDir.Text = found;
        }
        else
        {
            ShowToast(_loc.T("msg_invalid_vodka"), isError: true);
        }
    }

    // --- Quick Game Selector ---
    private void CmbQuickGame_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_isInitializing || _cfg.Games.Count == 0 || CmbQuickGame.SelectedIndex < 0) return;
        _cfg.ActiveGameIdx = CmbQuickGame.SelectedIndex;
        TxtQuickExe.Text = _cfg.Games[_cfg.ActiveGameIdx].ExePath;
        TxtHeroTitle.Text = _cfg.Games[_cfg.ActiveGameIdx].Name;
        RebuildGameCards();
        SaveConfigIfValid();
    }

    private void BtnQuickPickExe_Click(object sender, RoutedEventArgs e)
    {
        var dlg = new OpenFileDialog
        {
            Filter = "Game Executable (*.exe)|*.exe|All Files (*.*)|*.*",
            Title = _loc.T("btn_pick_exe")
        };
        if (dlg.ShowDialog() != true) return;

        var exe = dlg.FileName;
        int existing = _cfg.Games.FindIndex(g => g.ExePath.Equals(exe, StringComparison.OrdinalIgnoreCase));
        if (existing >= 0)
        {
            _cfg.ActiveGameIdx = existing;
        }
        else
        {
            if (_cfg.Games.Count >= 8)
            {
                ShowToast(_loc.T("msg_max_games"), isError: true);
                return;
            }
            var item = ModManagerService.CreateGameItemFromExe(exe);
            _cfg.Games.Add(item);
            _cfg.ActiveGameIdx = _cfg.Games.Count - 1;
            if (_mgr.HasCompiledBinaries)
            {
                try { _mgr.InstallProxyForGame(item); } catch { }
            }
        }

        SaveConfigIfValid();
        RefreshAllUi();
        ShowToast(_loc.T("msg_saved_ok"));
    }

    // --- Install / Apply / Launch / Uninstall ---
    private void BtnApplyInstall_Click(object sender, RoutedEventArgs e)
    {
        var vodkaDir = TxtVodkaDir.Text.Trim();
        if (!_mgr.IsVodkaDirValid(vodkaDir))
        {
            ShowToast(_loc.T("msg_invalid_vodka"), isError: true);
            return;
        }
        if (!_mgr.IsViseInstalled(vodkaDir))
        {
            ShowToast(_loc.T("msg_vise_missing"), isError: true);
            return;
        }
        if (!_mgr.HasCompiledBinaries)
        {
            ShowToast(_loc.T("msg_no_binaries"), isError: true);
            return;
        }
        if (_mgr.IsVodkaRunning(vodkaDir))
        {
            var (_, rn) = _mgr.DetectRunner(vodkaDir);
            ShowToast(string.Format(_loc.T("msg_vodka_running_block"), rn), isError: true);
            return;
        }

        try
        {
            PullSettingsFromUi();
            _mgr.InstallOrUpdateMod(vodkaDir, _cfg, keepDisabledIfCurrentlyDisabled: false);
            ShowToast(_loc.T("msg_saved_ok"));
        }
        catch (Exception ex)
        {
            ShowToast(ex.Message, isError: true);
        }
        RefreshAllUi();
    }

    private void BtnLaunchVodka_Click(object sender, RoutedEventArgs e)
    {
        var vodkaDir = TxtVodkaDir.Text.Trim();
        var (launchExe, runnerName) = _mgr.DetectLaunchTarget(vodkaDir);
        if (string.IsNullOrEmpty(launchExe) || !File.Exists(launchExe))
        {
            ShowToast(_loc.T("msg_invalid_vodka"), isError: true);
            return;
        }
        try
        {
            SaveConfigIfValid();
            Process.Start(new ProcessStartInfo
            {
                FileName = launchExe,
                WorkingDirectory = vodkaDir,
                UseShellExecute = true
            });
            ShowToast(string.Format(_loc.T("msg_vodka_launched"), runnerName));
            UpdateProcessAndStatusBadges();
        }
        catch (Exception ex)
        {
            ShowToast(ex.Message, isError: true);
        }
    }

    private void BtnOpenPlugins_Click(object sender, RoutedEventArgs e)
    {
        var dir = Path.Combine(TxtVodkaDir.Text.Trim(), "plugins");
        if (Directory.Exists(dir))
        {
            Process.Start(new ProcessStartInfo { FileName = dir, UseShellExecute = true });
        }
    }

    private void BtnUninstall_Click(object sender, RoutedEventArgs e)
    {
        var vodkaDir = TxtVodkaDir.Text.Trim();
        if (_mgr.IsVodkaRunning(vodkaDir))
        {
            var (_, rn) = _mgr.DetectRunner(vodkaDir);
            ShowToast(string.Format(_loc.T("msg_vodka_running_block"), rn), isError: true);
            return;
        }
        var res = MessageBox.Show(_loc.T("msg_uninstall_confirm"), _loc.T("dlg_confirm_title"),
            MessageBoxButton.YesNo, MessageBoxImage.Warning);
        if (res != MessageBoxResult.Yes) return;

        try
        {
            _mgr.UninstallMod(vodkaDir, _cfg);
            ShowToast(_loc.T("msg_uninstalled_ok"));
        }
        catch (Exception ex)
        {
            ShowToast(ex.Message, isError: true);
        }
        RefreshAllUi();
    }

    // --- Games Tab Editor ---
    private void BtnAddGame_Click(object sender, RoutedEventArgs e)
    {
        if (_cfg.Games.Count >= 8)
        {
            ShowToast(_loc.T("msg_max_games"), isError: true);
            return;
        }
        var dlg = new OpenFileDialog
        {
            Filter = "Game Executable (*.exe)|*.exe|All Files (*.*)|*.*",
            Title = _loc.T("btn_add_game")
        };
        if (dlg.ShowDialog() != true) return;

        var autoItem = ModManagerService.CreateGameItemFromExe(dlg.FileName);
        _editingGameIndex = -1;
        LblEditTitle.Text = _loc.T("edit_title_new");
        TxtEditName.Text = autoItem.Name;
        TxtEditSub.Text = autoItem.Subtitle;
        TxtEditExe.Text = autoItem.ExePath;
        TxtEditArgs.Text = autoItem.Arguments;
        CmbEditEngine.SelectedValue = autoItem.Capture;
        PanelGameEditor.Visibility = Visibility.Visible;
    }

    private void OpenGameEditor(int idx)
    {
        var g = _cfg.Games[idx];
        _editingGameIndex = idx;
        LblEditTitle.Text = _loc.T("edit_title_mod");
        TxtEditName.Text = g.Name;
        TxtEditSub.Text = g.Subtitle;
        TxtEditExe.Text = g.ExePath;
        TxtEditArgs.Text = g.Arguments;
        CmbEditEngine.SelectedValue = g.Capture;
        PanelGameEditor.Visibility = Visibility.Visible;
    }

    private void BtnEditBrowseExe_Click(object sender, RoutedEventArgs e)
    {
        var dlg = new OpenFileDialog { Filter = "Game Executable (*.exe)|*.exe|All Files (*.*)|*.*" };
        if (dlg.ShowDialog() != true) return;
        TxtEditExe.Text = dlg.FileName;
        var auto = ModManagerService.CreateGameItemFromExe(dlg.FileName);
        if (string.IsNullOrWhiteSpace(TxtEditName.Text)) TxtEditName.Text = auto.Name;
        if (string.IsNullOrWhiteSpace(TxtEditSub.Text)) TxtEditSub.Text = auto.Subtitle;
        if (string.IsNullOrWhiteSpace(TxtEditArgs.Text)) TxtEditArgs.Text = auto.Arguments;
        CmbEditEngine.SelectedValue = auto.Capture;
    }

    private void BtnEditCancel_Click(object sender, RoutedEventArgs e)
    {
        PanelGameEditor.Visibility = Visibility.Collapsed;
    }

    private void BtnEditSave_Click(object sender, RoutedEventArgs e)
    {
        var exe = TxtEditExe.Text.Trim();
        if (string.IsNullOrWhiteSpace(exe)) return;

        var item = new GameItem
        {
            Name = string.IsNullOrWhiteSpace(TxtEditName.Text) ? Path.GetFileNameWithoutExtension(exe) : TxtEditName.Text.Trim(),
            Subtitle = TxtEditSub.Text.Trim(),
            ExePath = exe,
            Arguments = TxtEditArgs.Text.Trim(),
            ProxyKind = CmbEditEngine.SelectedValue is ProxyKind mode ? mode : ProxyKind.GameCapture
        };

        if (item.ProxyKind == ProxyKind.GameCapture &&
            item.Subtitle is "DirectX 8  •  32-bit" or "DirectX 11  •  64-bit" or "Unity DX11  •  64-bit")
            item.Subtitle = "Game Capture  •  Windows";

        if (_editingGameIndex < 0)
            _cfg.Games.Add(item);
        else if (_editingGameIndex < _cfg.Games.Count)
            _cfg.Games[_editingGameIndex] = item;

        if (item.ExeExists && _mgr.HasCompiledBinaries)
        {
            try { _mgr.InstallProxyForGame(item); } catch { }
        }

        PanelGameEditor.Visibility = Visibility.Collapsed;
        SaveConfigIfValid();
        RefreshAllUi();
        ShowToast(_loc.T("msg_game_saved"));
    }

    private void RemoveGameAt(int idx)
    {
        if (idx < 0 || idx >= _cfg.Games.Count) return;
        var g = _cfg.Games[idx];
        if (g.ExeExists && g.RequiresProxy && _mgr.IsProxyInstalledForGame(g))
        {
            var r = MessageBox.Show(_loc.T("msg_remove_proxy_ask"), _loc.T("dlg_confirm_title"),
                MessageBoxButton.YesNo, MessageBoxImage.Question);
            if (r == MessageBoxResult.Yes) _mgr.RemoveProxyForGame(g);
        }
        _cfg.Games.RemoveAt(idx);
        if (_cfg.ActiveGameIdx >= _cfg.Games.Count) _cfg.ActiveGameIdx = Math.Max(0, _cfg.Games.Count - 1);
        SaveConfigIfValid();
        RefreshAllUi();
    }

    private void BtnSyncProxies_Click(object sender, RoutedEventArgs e)
    {
        if (!_mgr.HasCompiledBinaries)
        {
            ShowToast(_loc.T("msg_no_binaries"), isError: true);
            return;
        }
        try
        {
            foreach (var g in _cfg.Games)
            {
                if (g.ExeExists)
                {
                    try { _mgr.InstallProxyForGame(g); } catch { }
                }
            }
            RebuildGameCards();
            ShowToast(_loc.T("msg_proxies_synced"));
        }
        catch (Exception ex)
        {
            ShowToast(ex.Message, isError: true);
        }
    }

    // --- Settings & Keybinds ---
    private void SldBrightness_ValueChanged(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (TxtBrightnessVal != null) TxtBrightnessVal.Text = $"{(int)e.NewValue}%";
    }

    private void BtnRebind_Click(object sender, RoutedEventArgs e)
    {
        if (sender is Button btn && int.TryParse(btn.Tag?.ToString(), out int slot))
        {
            _rebindSlot = slot;
            RefreshKeyButtons();
        }
    }

    private void Window_PreviewKeyDown(object sender, KeyEventArgs e)
    {
        if (_rebindSlot < 0) return;

        var key = e.Key == Key.System ? e.SystemKey : e.Key;
        if (key == Key.Escape)
        {
            _rebindSlot = -1;
            RefreshKeyButtons();
            e.Handled = true;
            return;
        }

        uint vk = (uint)KeyInterop.VirtualKeyFromKey(key);
        if (vk >= 8 && vk < 256)
        {
            AssignHotkey(_rebindSlot, vk);
            _rebindSlot = -1;
            RefreshKeyButtons();
            SaveConfigIfValid();
            e.Handled = true;
        }
    }

    private void AssignHotkey(int slot, uint newVk)
    {
        if (slot == 5)
        {
            _cfg.Phone.MouseKey = (int)newVk;
            return;
        }
        uint[] cur = { _cfg.KeyToggleVc, _cfg.KeyMenu, _cfg.KeyMode3d, _cfg.KeyStopVc, _cfg.KeyFullscreen };
        uint oldVk = cur[slot];
        for (int i = 0; i < 5; i++)
        {
            if (i != slot && cur[i] == newVk) cur[i] = oldVk;
        }
        cur[slot] = newVk;
        _cfg.KeyToggleVc = cur[0];
        _cfg.KeyMenu = cur[1];
        _cfg.KeyMode3d = cur[2];
        _cfg.KeyStopVc = cur[3];
        _cfg.KeyFullscreen = cur[4];
    }

    private void BtnResetKeys_Click(object sender, RoutedEventArgs e)
    {
        _rebindSlot = -1;
        _cfg.KeyToggleVc = 36;    // Home
        _cfg.KeyMenu = 123;       // F12
        _cfg.KeyMode3d = 34;      // PgDn
        _cfg.KeyStopVc = 35;      // End
        _cfg.KeyFullscreen = 33;  // PgUp
        _cfg.Phone.MouseKey = 0x76; // F7
        RefreshKeyButtons();
        SaveConfigIfValid();
        ShowToast(_loc.T("msg_saved_ok"));
    }

    private void RefreshKeyButtons()
    {
        if (BtnKeyToggle == null) return;
        SetKeyBtn(BtnKeyToggle, 0, _cfg.KeyToggleVc);
        SetKeyBtn(BtnKeyMenu, 1, _cfg.KeyMenu);
        SetKeyBtn(BtnKeyMode3d, 2, _cfg.KeyMode3d);
        SetKeyBtn(BtnKeyStop, 3, _cfg.KeyStopVc);
        SetKeyBtn(BtnKeyFullscreen, 4, _cfg.KeyFullscreen);
        if (BtnPhoneMouseKey != null) SetKeyBtn(BtnPhoneMouseKey, 5, (uint)_cfg.Phone.MouseKey);
    }

    private void SetKeyBtn(Button btn, int slot, uint vk)
    {
        bool capturing = (_rebindSlot == slot);
        btn.Content = capturing ? _loc.T("key_press_any") : ModManagerService.VkToName(vk);
        btn.BorderBrush = (Brush)FindResource(capturing ? "AccentPrimary" : "BorderControl");
        btn.Foreground = (Brush)FindResource(capturing ? "AccentPrimary" : "TextPrimary");
    }

    // --- Auto-Updater (ViceBox + VISE via GitHub & GTAHub Mirror) ---
    private void CmbUpdateSource_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_isInitializing || CmbUpdateSource.SelectedIndex < 0) return;
        _prefs.UpdateSource = (UpdateSourceMode)Math.Clamp(CmbUpdateSource.SelectedIndex, 0, 2);
        _mgr.SavePrefs(_prefs);
    }

    private void ChkAutoCheckUpdates_Click(object sender, RoutedEventArgs e)
    {
        if (_isInitializing) return;
        _prefs.AutoCheckUpdates = ChkAutoCheckUpdates.IsChecked == true;
        _mgr.SavePrefs(_prefs);
    }

    private void BtnOpenRelease_Click(object sender, RoutedEventArgs e)
    {
        var url = _lastUpdateCheck?.Release?.HtmlUrl;
        if (!string.IsNullOrWhiteSpace(url))
        {
            try { Process.Start(new ProcessStartInfo { FileName = url, UseShellExecute = true }); } catch { }
        }
    }

    private async void BtnCheckUpdate_Click(object sender, RoutedEventArgs e)
    {
        await RunUpdateCheckAsync(silentIfUpToDate: false);
    }

    private async Task RunUpdateCheckAsync(bool silentIfUpToDate)
    {
        if (_isCheckingUpdates || _isUpdating) return;
        _isCheckingUpdates = true;
        BtnCheckUpdate.IsEnabled = false;
        BtnInstallUpdate.IsEnabled = false;
        BtnInstallVise.IsEnabled = false;
        BtnUpdateAll.IsEnabled = false;
        TxtUpdateStatus.Text = _loc.T("upd_status_checking");
        TxtUpdateStatus.Foreground = (Brush)FindResource("TextSecondary");

        try
        {
            var vodkaDir = TxtVodkaDir.Text.Trim();
            var vbTask = _updater.CheckForUpdatesAsync(_prefs.UpdateSource);
            var viseTask = _updater.CheckForViseUpdateAsync(vodkaDir, _prefs.UpdateSource);
            await Task.WhenAll(vbTask, viseTask);

            var result = vbTask.Result;
            _lastUpdateCheck = result;
            _lastViseCheck = viseTask.Result;
            RenderUpdateUi();

            if (!result.Success && !silentIfUpToDate)
            {
                ShowToast(string.Format(_loc.T("upd_status_error"), result.ErrorMessage), isError: true);
            }
            else if (result.Success && result.UsedMirror && !string.IsNullOrEmpty(result.PrimaryError) && !silentIfUpToDate)
            {
                ShowToast(_loc.T("upd_status_mirror_fallback"));
            }
        }
        finally
        {
            _isCheckingUpdates = false;
            BtnCheckUpdate.IsEnabled = !_isUpdating;
            BtnInstallUpdate.IsEnabled = !_isUpdating;
            BtnInstallVise.IsEnabled = !_isUpdating;
            BtnUpdateAll.IsEnabled = !_isUpdating;
        }
    }

    private void RenderUpdateUi()
    {
        if (TxtUpdateStatus == null || TxtViseUpdateStatus == null) return;
        var curVer = UpdateService.GetCurrentVersionString();
        var vodkaDir = TxtVodkaDir.Text.Trim();
        bool vodkaDirValid = _mgr.IsVodkaDirValid(vodkaDir);
        var localViseVer = UpdateService.GetInstalledViseVersion(vodkaDir);

        bool vbNeedsAction = false;
        bool viseNeedsAction = false;

        // 1. ViceBox status line
        if (_lastUpdateCheck == null)
        {
            TxtUpdateStatus.Text = string.Format(_loc.T("upd_status_idle"), curVer);
            TxtUpdateStatus.Foreground = (Brush)FindResource("TextSecondary");
            BtnOpenRelease.Visibility = Visibility.Collapsed;
        }
        else if (!_lastUpdateCheck.Success || _lastUpdateCheck.Release == null)
        {
            TxtUpdateStatus.Text = string.Format(_loc.T("upd_status_error"), _lastUpdateCheck.ErrorMessage ?? "?");
            TxtUpdateStatus.Foreground = (Brush)FindResource("StatusError");
            BtnOpenRelease.Visibility = Visibility.Collapsed;
        }
        else
        {
            var rel = _lastUpdateCheck.Release;
            bool missingBins = !_mgr.HasCompiledBinaries;
            vbNeedsAction = _lastUpdateCheck.IsUpdateAvailable || missingBins;
            BtnOpenRelease.Visibility = !string.IsNullOrWhiteSpace(rel.HtmlUrl) ? Visibility.Visible : Visibility.Collapsed;

            if (_lastUpdateCheck.IsUpdateAvailable)
            {
                TxtUpdateStatus.Text = string.Format(_loc.T("upd_status_available"), rel.TagName, curVer, rel.SourceName);
                TxtUpdateStatus.Foreground = (Brush)FindResource("AccentPrimary");
                BtnInstallUpdate.Content = string.Format(_loc.T("btn_install_update"), rel.TagName);
            }
            else if (missingBins)
            {
                TxtUpdateStatus.Text = string.Format(_loc.T("upd_status_bootstrap"), rel.TagName, rel.SourceName);
                TxtUpdateStatus.Foreground = (Brush)FindResource("StatusWarn");
                BtnInstallUpdate.Content = string.Format(_loc.T("btn_download_release"), rel.TagName);
            }
            else
            {
                TxtUpdateStatus.Text = string.Format(_loc.T("upd_status_uptodate"), curVer, rel.TagName, rel.SourceName);
                TxtUpdateStatus.Foreground = (Brush)FindResource("StatusOk");
            }
        }

        // 2. VISE status line
        if (!vodkaDirValid)
        {
            TxtViseUpdateStatus.Text = _loc.T("vise_status_no_folder");
            TxtViseUpdateStatus.Foreground = (Brush)FindResource("TextSecondary");
        }
        else if (_lastViseCheck == null)
        {
            TxtViseUpdateStatus.Text = string.Format(_loc.T("vise_status_idle"),
                string.IsNullOrWhiteSpace(localViseVer) ? "—" : $"v{localViseVer}");
            TxtViseUpdateStatus.Foreground = (Brush)FindResource("TextSecondary");
        }
        else if (!_lastViseCheck.Success || _lastViseCheck.Release == null)
        {
            TxtViseUpdateStatus.Text = string.Format(_loc.T("vise_status_error"), _lastViseCheck.ErrorMessage ?? "?");
            TxtViseUpdateStatus.Foreground = (Brush)FindResource("StatusError");
        }
        else
        {
            var vrel = _lastViseCheck.Release;
            bool isInstalled = !string.IsNullOrWhiteSpace(localViseVer);
            bool newerAvailable = !isInstalled || vrel.ParsedVersion > UpdateService.ParseSemVer(localViseVer);
            viseNeedsAction = newerAvailable;

            if (!isInstalled)
            {
                TxtViseUpdateStatus.Text = string.Format(_loc.T("vise_status_missing"), vrel.TagName);
                TxtViseUpdateStatus.Foreground = (Brush)FindResource("StatusWarn");
                BtnInstallVise.Content = string.Format(_loc.T("btn_install_vise"), vrel.TagName);
            }
            else if (newerAvailable)
            {
                TxtViseUpdateStatus.Text = string.Format(_loc.T("vise_status_available"), vrel.TagName, localViseVer);
                TxtViseUpdateStatus.Foreground = (Brush)FindResource("AccentPrimary");
                BtnInstallVise.Content = string.Format(_loc.T("btn_update_vise"), vrel.TagName);
            }
            else
            {
                TxtViseUpdateStatus.Text = string.Format(_loc.T("vise_status_uptodate"), localViseVer, vrel.TagName);
                TxtViseUpdateStatus.Foreground = (Brush)FindResource("StatusOk");
            }
        }

        // 3. Single primary update button & plain typographic header notice
        bool bothNeedAction = vbNeedsAction && viseNeedsAction;
        BtnUpdateAll.Visibility = bothNeedAction ? Visibility.Visible : Visibility.Collapsed;
        BtnInstallUpdate.Visibility = (vbNeedsAction && !bothNeedAction) ? Visibility.Visible : Visibility.Collapsed;
        BtnInstallVise.Visibility = (viseNeedsAction && !bothNeedAction) ? Visibility.Visible : Visibility.Collapsed;

        if (vbNeedsAction || viseNeedsAction)
        {
            string tag = vbNeedsAction && _lastUpdateCheck?.Release != null
                ? _lastUpdateCheck.Release.TagName
                : (_lastViseCheck?.Release?.TagName ?? "");
            TxtUpdateNoticeLink.Text = string.Format(_loc.T("upd_notice_link"), tag);
            TxtUpdateNoticeLink.Visibility = Visibility.Visible;
        }
        else
        {
            TxtUpdateNoticeLink.Visibility = Visibility.Collapsed;
        }
    }

    private Progress<UpdateProgress> CreateUpdateProgressReporter()
    {
        return new Progress<UpdateProgress>(p =>
        {
            if (p.Percent < 0)
            {
                BarUpdateProgress.IsIndeterminate = true;
            }
            else
            {
                BarUpdateProgress.IsIndeterminate = false;
                BarUpdateProgress.Value = p.Percent;
            }

            TxtUpdateProgressDetail.Text = p.Stage switch
            {
                "downloading" => string.Format(
                    _loc.T("upd_stage_downloading"),
                    p.ComponentName,
                    p.SourceName,
                    p.Percent >= 0 ? $"{p.Percent:F0}" : "...",
                    FormatBytes(p.BytesDownloaded),
                    p.TotalBytes > 0 ? FormatBytes(p.TotalBytes) : "?"),
                "mirror_retry" => string.Format(_loc.T("upd_stage_mirror_retry"), p.ComponentName, p.SourceName),
                "verifying" => string.Format(_loc.T("upd_stage_verifying"), p.ComponentName),
                "extracting" => string.Format(_loc.T("upd_stage_extracting"), p.ComponentName),
                "applying" => string.Format(_loc.T("upd_stage_applying"), p.ComponentName),
                "vise_installing" => _loc.T("upd_stage_vise_installing"),
                _ => ""
            };
        });
    }

    private void SetUpdatingState(bool active)
    {
        _isUpdating = active;
        BtnCheckUpdate.IsEnabled = !active;
        BtnInstallUpdate.IsEnabled = !active;
        BtnInstallVise.IsEnabled = !active;
        BtnUpdateAll.IsEnabled = !active;
        CmbUpdateSource.IsEnabled = !active;
        PanelUpdateProgress.Visibility = active ? Visibility.Visible : Visibility.Collapsed;
        if (active)
        {
            BarUpdateProgress.IsIndeterminate = true;
            BarUpdateProgress.Value = 0;
        }
    }

    private async void BtnInstallVise_Click(object sender, RoutedEventArgs e)
    {
        await RunViseInstallOrUpdateAsync(showSuccessToast: true);
    }

    private async Task<bool> RunViseInstallOrUpdateAsync(bool showSuccessToast)
    {
        if (_isUpdating || _lastViseCheck?.Release == null) return false;

        var vodkaDir = TxtVodkaDir.Text.Trim();
        if (!_mgr.IsVodkaDirValid(vodkaDir))
        {
            ShowToast(_loc.T("msg_invalid_vodka"), isError: true);
            return false;
        }
        if (_mgr.IsVodkaRunning(vodkaDir))
        {
            var (_, rn) = _mgr.DetectRunner(vodkaDir);
            ShowToast(string.Format(_loc.T("msg_update_vodka_running"), rn), isError: true);
            return false;
        }

        SetUpdatingState(true);
        try
        {
            var res = await _updater.DownloadAndInstallViseAsync(
                _lastViseCheck.Release, vodkaDir, CreateUpdateProgressReporter());

            if (!res.Success)
            {
                ShowToast(res.ErrorMessage ?? "VISE update failed", isError: true);
                return false;
            }

            _lastViseCheck = await _updater.CheckForViseUpdateAsync(vodkaDir, _prefs.UpdateSource);
            RefreshAllUi();
            RenderUpdateUi();
            if (showSuccessToast)
                ShowToast(string.Format(_loc.T("msg_vise_updated_ok"), res.InstalledVersion));
            return true;
        }
        finally
        {
            SetUpdatingState(false);
        }
    }

    private async void BtnInstallUpdate_Click(object sender, RoutedEventArgs e)
    {
        await RunViceBoxUpdateAsync();
    }

    private async void BtnUpdateAll_Click(object sender, RoutedEventArgs e)
    {
        if (_isUpdating) return;
        var vodkaDir = TxtVodkaDir.Text.Trim();
        if (_mgr.IsVodkaRunning(vodkaDir))
        {
            var (_, rn) = _mgr.DetectRunner(vodkaDir);
            ShowToast(string.Format(_loc.T("msg_update_vodka_running"), rn), isError: true);
            return;
        }

        if (_lastViseCheck?.Release != null && _mgr.IsVodkaDirValid(vodkaDir))
        {
            bool viseOk = await RunViseInstallOrUpdateAsync(showSuccessToast: false);
            if (!viseOk) return;
        }

        if (_lastUpdateCheck?.Release != null)
        {
            await RunViceBoxUpdateAsync();
        }
    }

    private async Task RunViceBoxUpdateAsync()
    {
        if (_isUpdating || _lastUpdateCheck?.Release == null) return;

        var vodkaDir = TxtVodkaDir.Text.Trim();
        if (_mgr.IsVodkaRunning(vodkaDir))
        {
            var (_, rn) = _mgr.DetectRunner(vodkaDir);
            ShowToast(string.Format(_loc.T("msg_update_vodka_running"), rn), isError: true);
            return;
        }

        SetUpdatingState(true);
        try
        {
            PullSettingsFromUi();
            var applyRes = await _updater.DownloadAndInstallAsync(
                _lastUpdateCheck.Release, _prefs.UpdateSource, _mgr, vodkaDir, _cfg, CreateUpdateProgressReporter());

            if (!applyRes.Success)
            {
                ShowToast(applyRes.ErrorMessage ?? "Update failed", isError: true);
                return;
            }

            if (applyRes.RestartRequired)
            {
                ShowToast(string.Format(_loc.T("msg_update_restarting"), applyRes.InstalledVersion));
                await Task.Delay(500);
                Application.Current.Shutdown();
                return;
            }

            RefreshAllUi();
            RenderUpdateUi();
            ShowToast(string.Format(_loc.T("msg_updated_success"), applyRes.InstalledVersion, applyRes.UsedSource));
        }
        finally
        {
            SetUpdatingState(false);
        }
    }

    private static string FormatBytes(long bytes)
    {
        if (bytes < 1024) return $"{bytes} B";
        if (bytes < 1024 * 1024) return $"{bytes / 1024.0:F1} KB";
        return $"{bytes / (1024.0 * 1024.0):F2} MB";
    }
}
