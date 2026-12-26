using System;
using System.Diagnostics;
using System.IO;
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
    private readonly DispatcherTimer _statusTimer;
    private readonly DispatcherTimer _toastTimer;

    private LauncherPrefs _prefs = new();
    private ModConfig _cfg = new();
    private bool _isInitializing = true;
    private int _editingGameIndex = -1; // -1 = new game, >=0 = existing index
    private int _rebindSlot = -1;       // 0=toggle, 1=menu, 2=mode3d, 3=stop, 4=fullscreen

    public MainWindow()
    {
        InitializeComponent();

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
        TxtSubtitle.Text = _loc.T("app_subtitle");

        // Language pill highlight
        bool isRu = _loc.CurrentLang == "ru";
        BtnLangRu.Background = isRu ? (Brush)FindResource("ViceGradient") : Brushes.Transparent;
        BtnLangRu.Foreground = isRu ? Brushes.White : (Brush)FindResource("TextSecondary");
        BtnLangEn.Background = !isRu ? (Brush)FindResource("ViceGradient") : Brushes.Transparent;
        BtnLangEn.Foreground = !isRu ? Brushes.White : (Brush)FindResource("TextSecondary");

        // Sidebar
        LblModSwitchTitle.Text = _loc.T("mod_switch_title");
        TxtNavOverview.Text = _loc.T("nav_overview");
        TxtNavGames.Text = _loc.T("nav_games");
        TxtNavSettings.Text = _loc.T("nav_settings");
        BtnUninstall.Content = _loc.T("btn_uninstall");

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

        int prevEngine = CmbEditEngine.SelectedIndex;
        CmbEditEngine.Items.Clear();
        CmbEditEngine.Items.Add(_loc.T("engine_dx8"));
        CmbEditEngine.Items.Add(_loc.T("engine_dx11"));
        CmbEditEngine.Items.Add(_loc.T("engine_window"));
        CmbEditEngine.SelectedIndex = prevEngine >= 0 ? Math.Min(prevEngine, 2) : 1;

        // Settings
        LblSecDisplayTitle.Text = _loc.T("sec_display_title");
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

        PopulateSettingsCombos();
        UpdateProcessAndStatusBadges();
        RebuildGameCards();
        RefreshKeyButtons();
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

        // Process indicator & dynamic launch button
        DotVodkaProc.Fill = new SolidColorBrush(running ? Color.FromRgb(0x22, 0xC5, 0x5E) : Color.FromRgb(0x64, 0x74, 0x8B));
        TxtVodkaProc.Text = string.Format(_loc.T(running ? "vodka_running" : "vodka_stopped"), runnerName);
        BtnLaunchVodka.Content = string.Format(_loc.T("btn_launch_vodka"), runnerName);

        // Overview badges
        var runnerBadgeText = vodkaOk
            ? string.Format(_loc.T("badge_vodka_ok"), !string.IsNullOrEmpty(runnerExe) ? $"{runnerName} ({Path.GetFileName(runnerExe)})" : runnerName)
            : _loc.T("badge_vodka_miss");
        SetBadge(BadgeVodka, TxtBadgeVodka, vodkaOk, runnerBadgeText);
        SetBadge(BadgeVise, TxtBadgeVise, viseOk, _loc.T(viseOk ? "badge_vise_ok" : "badge_vise_miss"));
        SetBadge(BadgeBins, TxtBadgeBins, binsOk, _loc.T(binsOk ? "badge_bins_ok" : "badge_bins_miss"));

        // Master Toggle Switch
        bool prevInit = _isInitializing;
        _isInitializing = true;
        switch (state)
        {
            case ModInstallState.Enabled:
                TxtModState.Text = _loc.T("mod_enabled");
                DotModState.Fill = new SolidColorBrush(Color.FromRgb(0x22, 0xC5, 0x5E));
                CardModToggle.BorderBrush = new SolidColorBrush(Color.FromRgb(0x22, 0xC5, 0x5E));
                ChkModEnabled.IsChecked = true;
                ChkModEnabled.IsEnabled = true;
                break;
            case ModInstallState.Disabled:
                TxtModState.Text = _loc.T("mod_disabled");
                DotModState.Fill = new SolidColorBrush(Color.FromRgb(0xF5, 0x9E, 0x0B));
                CardModToggle.BorderBrush = new SolidColorBrush(Color.FromRgb(0x78, 0x56, 0x20));
                ChkModEnabled.IsChecked = false;
                ChkModEnabled.IsEnabled = true;
                break;
            case ModInstallState.NotInstalled:
                TxtModState.Text = _loc.T("mod_not_installed");
                DotModState.Fill = new SolidColorBrush(Color.FromRgb(0x64, 0x74, 0x8B));
                CardModToggle.BorderBrush = new SolidColorBrush(Color.FromRgb(0x2C, 0x35, 0x54));
                ChkModEnabled.IsChecked = false;
                ChkModEnabled.IsEnabled = binsOk;
                break;
            case ModInstallState.ViseMissing:
                TxtModState.Text = _loc.T("mod_no_vise");
                DotModState.Fill = new SolidColorBrush(Color.FromRgb(0xEF, 0x44, 0x44));
                CardModToggle.BorderBrush = new SolidColorBrush(Color.FromRgb(0x7F, 0x1D, 0x1D));
                ChkModEnabled.IsChecked = false;
                ChkModEnabled.IsEnabled = false;
                break;
            default:
                TxtModState.Text = _loc.T("mod_no_vodka");
                DotModState.Fill = new SolidColorBrush(Color.FromRgb(0xEF, 0x44, 0x44));
                CardModToggle.BorderBrush = new SolidColorBrush(Color.FromRgb(0x7F, 0x1D, 0x1D));
                ChkModEnabled.IsChecked = false;
                ChkModEnabled.IsEnabled = false;
                break;
        }
        _isInitializing = prevInit;

        BtnLaunchVodka.IsEnabled = !string.IsNullOrEmpty(runnerExe) && !running;
        BtnOpenPlugins.IsEnabled = vodkaOk;
        BtnUninstall.IsEnabled = state == ModInstallState.Enabled || state == ModInstallState.Disabled;
    }

    private static void SetBadge(Border border, TextBlock txt, bool ok, string text)
    {
        txt.Text = (ok ? "✓  " : "✕  ") + text;
        if (ok)
        {
            border.Background = new SolidColorBrush(Color.FromRgb(0x13, 0x29, 0x20));
            border.BorderBrush = new SolidColorBrush(Color.FromRgb(0x22, 0xC5, 0x5E));
            txt.Foreground = new SolidColorBrush(Color.FromRgb(0x86, 0xEF, 0xAC));
        }
        else
        {
            border.Background = new SolidColorBrush(Color.FromRgb(0x2B, 0x15, 0x1B));
            border.BorderBrush = new SolidColorBrush(Color.FromRgb(0xEF, 0x44, 0x44));
            txt.Foreground = new SolidColorBrush(Color.FromRgb(0xFC, 0xA5, 0xA5));
        }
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
        }
        else
        {
            foreach (var g in _cfg.Games)
            {
                CmbQuickGame.Items.Add(g.Name);
            }
            _cfg.ActiveGameIdx = Math.Clamp(_cfg.ActiveGameIdx, 0, _cfg.Games.Count - 1);
            CmbQuickGame.SelectedIndex = _cfg.ActiveGameIdx;
            TxtQuickExe.Text = _cfg.Games[_cfg.ActiveGameIdx].ExePath;
        }

        _isInitializing = prevInit;
    }

    private void RebuildGameCards()
    {
        PanelGamesList.Children.Clear();
        if (_cfg.Games.Count == 0)
        {
            var empty = new Border
            {
                Background = (Brush)FindResource("BgCard"),
                BorderBrush = (Brush)FindResource("BorderSubtle"),
                BorderThickness = new Thickness(1),
                CornerRadius = new CornerRadius(12),
                Padding = new Thickness(24),
                Child = new TextBlock
                {
                    Text = _loc.T("no_games_yet"),
                    Foreground = (Brush)FindResource("TextSecondary"),
                    HorizontalAlignment = HorizontalAlignment.Center,
                    FontSize = 13.5
                }
            };
            PanelGamesList.Children.Add(empty);
            return;
        }

        var gradients = new (Color C1, Color C2)[]
        {
            (Color.FromRgb(0xE6, 0x24, 0x8F), Color.FromRgb(0x10, 0xAE, 0xDC)),
            (Color.FromRgb(0x17, 0x6B, 0x57), Color.FromRgb(0xD9, 0xAD, 0x57)),
            (Color.FromRgb(0x2E, 0x52, 0xDB), Color.FromRgb(0x94, 0x29, 0xE0)),
            (Color.FromRgb(0xE0, 0x52, 0x24), Color.FromRgb(0xEB, 0xB8, 0x2E)),
        };

        for (int i = 0; i < _cfg.Games.Count; i++)
        {
            int idx = i;
            var g = _cfg.Games[i];
            bool isDef = i == _cfg.ActiveGameIdx;
            bool exists = g.ExeExists;
            bool proxyOk = exists && _mgr.IsProxyInstalledForGame(g);
            var kind = g.ProxyKind == ProxyKind.Auto ? ModManagerService.DetectProxyKind(g.ExePath) : g.ProxyKind;
            var pal = gradients[i % gradients.Length];

            var card = new Border
            {
                Background = (Brush)FindResource("BgCard"),
                BorderBrush = isDef ? new SolidColorBrush(Color.FromRgb(0xFF, 0x2A, 0x85)) : (Brush)FindResource("BorderSubtle"),
                BorderThickness = new Thickness(isDef ? 1.4 : 1.0),
                CornerRadius = new CornerRadius(12),
                Margin = new Thickness(0, 0, 0, 12),
                Padding = new Thickness(16, 14, 16, 14)
            };

            var grid = new Grid();
            grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(8) });
            grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });

            // Left color accent bar
            var accent = new Border
            {
                CornerRadius = new CornerRadius(4),
                Width = 6,
                Margin = new Thickness(0, 2, 0, 2),
                Background = new LinearGradientBrush(pal.C1, pal.C2, 90)
            };
            Grid.SetColumn(accent, 0);
            grid.Children.Add(accent);

            // Middle info
            var info = new StackPanel { Margin = new Thickness(12, 0, 12, 0) };
            var titleRow = new StackPanel { Orientation = Orientation.Horizontal };
            titleRow.Children.Add(new TextBlock
            {
                Text = g.Name,
                Foreground = Brushes.White,
                FontWeight = FontWeights.Bold,
                FontSize = 15,
                VerticalAlignment = VerticalAlignment.Center
            });
            if (isDef)
            {
                titleRow.Children.Add(new Border
                {
                    Background = new SolidColorBrush(Color.FromRgb(0x32, 0x16, 0x2B)),
                    BorderBrush = new SolidColorBrush(Color.FromRgb(0xFF, 0x2A, 0x85)),
                    BorderThickness = new Thickness(1),
                    CornerRadius = new CornerRadius(5),
                    Padding = new Thickness(7, 2, 7, 2),
                    Margin = new Thickness(9, 0, 0, 0),
                    Child = new TextBlock
                    {
                        Text = _loc.T("lbl_default_badge"),
                        Foreground = new SolidColorBrush(Color.FromRgb(0xFF, 0x85, 0xBD)),
                        FontSize = 10,
                        FontWeight = FontWeights.Bold
                    }
                });
            }
            info.Children.Add(titleRow);

            info.Children.Add(new TextBlock
            {
                Text = g.ExePath,
                Foreground = (Brush)FindResource("TextSecondary"),
                FontSize = 11.8,
                Margin = new Thickness(0, 4, 0, 6),
                TextTrimming = TextTrimming.CharacterEllipsis
            });

            var pills = new WrapPanel();
            string kindLabel = kind switch
            {
                ProxyKind.DirectX8_x86 => "DX8 (32-bit)",
                ProxyKind.WindowCapture => "Window / Browser",
                _ => "DX11 (64-bit)"
            };
            pills.Children.Add(MakePill(
                kindLabel,
                Color.FromRgb(0x16, 0x26, 0x3D), Color.FromRgb(0x38, 0xBD, 0xF8), Color.FromRgb(0x7D, 0xD3, 0xFC)));

            if (!exists)
            {
                pills.Children.Add(MakePill(_loc.T("exe_missing"),
                    Color.FromRgb(0x33, 0x14, 0x18), Color.FromRgb(0xEF, 0x44, 0x44), Color.FromRgb(0xFC, 0xA5, 0xA5)));
            }
            else if (proxyOk)
            {
                pills.Children.Add(MakePill("✓ " + _loc.T("proxy_ok"),
                    Color.FromRgb(0x13, 0x29, 0x20), Color.FromRgb(0x22, 0xC5, 0x5E), Color.FromRgb(0x86, 0xEF, 0xAC)));
            }
            else
            {
                pills.Children.Add(MakePill("⚠ " + _loc.T("proxy_miss"),
                    Color.FromRgb(0x2E, 0x22, 0x12), Color.FromRgb(0xF5, 0x9E, 0x0B), Color.FromRgb(0xFD, 0xE6, 0x8A)));
            }

            info.Children.Add(pills);
            Grid.SetColumn(info, 1);
            grid.Children.Add(info);

            // Right buttons
            var btns = new StackPanel { Orientation = Orientation.Horizontal, VerticalAlignment = VerticalAlignment.Center };
            if (!isDef)
            {
                var btnDef = new Button
                {
                    Style = (Style)FindResource("SecondaryBtn"),
                    Content = _loc.T("btn_make_default"),
                    Padding = new Thickness(10, 6, 10, 6),
                    Margin = new Thickness(0, 0, 6, 0)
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
                Style = (Style)FindResource("SecondaryBtn"),
                Content = _loc.T("btn_edit"),
                Padding = new Thickness(10, 6, 10, 6),
                Margin = new Thickness(0, 0, 6, 0)
            };
            btnEdit.Click += (_, _) => OpenGameEditor(idx);
            btns.Children.Add(btnEdit);

            var btnDel = new Button
            {
                Style = (Style)FindResource("DangerBtn"),
                Content = _loc.T("btn_remove"),
                Padding = new Thickness(10, 6, 10, 6)
            };
            btnDel.Click += (_, _) => RemoveGameAt(idx);
            btns.Children.Add(btnDel);

            Grid.SetColumn(btns, 2);
            grid.Children.Add(btns);

            card.Child = grid;
            PanelGamesList.Children.Add(card);
        }
    }

    private static Border MakePill(string text, Color bg, Color border, Color fg)
    {
        return new Border
        {
            Background = new SolidColorBrush(bg),
            BorderBrush = new SolidColorBrush(border),
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(5),
            Padding = new Thickness(8, 2, 8, 2),
            Margin = new Thickness(0, 0, 6, 2),
            Child = new TextBlock { Text = text, Foreground = new SolidColorBrush(fg), FontSize = 11, FontWeight = FontWeights.SemiBold }
        };
    }

    private void ShowToast(string msg, bool isError = false)
    {
        TxtToast.Text = msg;
        if (isError)
        {
            ToastBar.Background = new SolidColorBrush(Color.FromRgb(0x33, 0x15, 0x1B));
            ToastBar.BorderBrush = new SolidColorBrush(Color.FromRgb(0xEF, 0x44, 0x44));
            TxtToast.Foreground = new SolidColorBrush(Color.FromRgb(0xFE, 0xCA, 0xCA));
        }
        else
        {
            ToastBar.Background = new SolidColorBrush(Color.FromRgb(0x13, 0x2B, 0x23));
            ToastBar.BorderBrush = new SolidColorBrush(Color.FromRgb(0x22, 0xC5, 0x5E));
            TxtToast.Foreground = new SolidColorBrush(Color.FromRgb(0xDC, 0xFC, 0xE7));
        }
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
        var (runnerExe, runnerName) = _mgr.DetectRunner(vodkaDir);
        if (string.IsNullOrEmpty(runnerExe) || !File.Exists(runnerExe))
        {
            ShowToast(_loc.T("msg_invalid_vodka"), isError: true);
            return;
        }
        try
        {
            SaveConfigIfValid();
            Process.Start(new ProcessStartInfo
            {
                FileName = runnerExe,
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
        CmbEditEngine.SelectedIndex = autoItem.ProxyKind == ProxyKind.DirectX8_x86 ? 0
            : (autoItem.ProxyKind == ProxyKind.WindowCapture ? 2 : 1);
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
        var kind = g.ProxyKind == ProxyKind.Auto ? ModManagerService.DetectProxyKind(g.ExePath) : g.ProxyKind;
        CmbEditEngine.SelectedIndex = kind == ProxyKind.DirectX8_x86 ? 0
            : (kind == ProxyKind.WindowCapture ? 2 : 1);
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
        CmbEditEngine.SelectedIndex = auto.ProxyKind == ProxyKind.DirectX8_x86 ? 0
            : (auto.ProxyKind == ProxyKind.WindowCapture ? 2 : 1);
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
            ProxyKind = CmbEditEngine.SelectedIndex switch
            {
                0 => ProxyKind.DirectX8_x86,
                2 => ProxyKind.WindowCapture,
                _ => ProxyKind.DirectX11_x64
            }
        };

        if (_editingGameIndex < 0)
        {
            _cfg.Games.Add(item);
        }
        else if (_editingGameIndex < _cfg.Games.Count)
        {
            _cfg.Games[_editingGameIndex] = item;
        }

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
        if (g.ExeExists && _mgr.IsProxyInstalledForGame(g))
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
    }

    private void SetKeyBtn(Button btn, int slot, uint vk)
    {
        bool capturing = (_rebindSlot == slot);
        btn.Content = capturing ? _loc.T("key_press_any") : $"[ {ModManagerService.VkToName(vk)} ]";
        btn.BorderBrush = capturing
            ? new SolidColorBrush(Color.FromRgb(0xF5, 0x9E, 0x0B))
            : new SolidColorBrush(Color.FromRgb(0x31, 0x3A, 0x58));
        btn.Foreground = capturing
            ? new SolidColorBrush(Color.FromRgb(0xFD, 0xE6, 0x8A))
            : new SolidColorBrush(Color.FromRgb(0x67, 0xE8, 0xF9));
    }
}
