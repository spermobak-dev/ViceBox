using System.Diagnostics;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using Microsoft.Web.WebView2.Core;
using Microsoft.Web.WebView2.WinForms;

namespace VicePhoneWeb;

internal sealed class PhoneWebForm : Form
{
    private const int GWL_EXSTYLE = -20;
    private const int WS_EX_TOOLWINDOW = 0x00000080;
    private const int WS_EX_NOACTIVATE = 0x08000000;
    private const int WS_EX_LAYERED = 0x00080000;
    private const int WS_EX_TRANSPARENT = 0x00000020;
    private const uint LWA_ALPHA = 0x02;
    private const uint PW_RENDERFULLCONTENT = 0x00000002;
    private const uint DIB_RGB_COLORS = 0;

    private const int ProcessPowerThrottling = 4;
    private const uint PROCESS_POWER_THROTTLING_CURRENT_VERSION = 1;
    private const uint PROCESS_POWER_THROTTLING_EXECUTION_SPEED = 0x1;
    private const uint TH32CS_SNAPPROCESS = 0x00000002;
    private const uint NORMAL_PRIORITY_CLASS = 0x00000020;
    private const uint BELOW_NORMAL_PRIORITY_CLASS = 0x00004000;

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct PROCESSENTRY32W
    {
        public uint dwSize;
        public uint cntUsage;
        public uint th32ProcessID;
        public IntPtr th32DefaultHeapID;
        public uint th32ModuleID;
        public uint cntThreads;
        public uint th32ParentProcessID;
        public int pcPriClassBase;
        public uint dwFlags;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 260)]
        public string szExeFile;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct PROCESS_POWER_THROTTLING_STATE
    {
        public uint Version;
        public uint ControlMask;
        public uint StateMask;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct BITMAPINFOHEADER
    {
        public uint biSize;
        public int biWidth;
        public int biHeight;
        public ushort biPlanes;
        public ushort biBitCount;
        public uint biCompression;
        public uint biSizeImage;
        public int biXPelsPerMeter;
        public int biYPelsPerMeter;
        public uint biClrUsed;
        public uint biClrImportant;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct BITMAPINFO
    {
        public BITMAPINFOHEADER bmiHeader;
        public uint bmiColors;
    }

    [DllImport("user32.dll", SetLastError = true)]
    private static extern int GetWindowLong(IntPtr hWnd, int nIndex);

    [DllImport("user32.dll", SetLastError = true)]
    private static extern int SetWindowLong(IntPtr hWnd, int nIndex, int dwNewLong);

    [DllImport("user32.dll", SetLastError = true)]
    private static extern bool SetLayeredWindowAttributes(IntPtr hwnd, uint crKey, byte bAlpha, uint dwFlags);

    [DllImport("user32.dll", SetLastError = true)]
    private static extern bool PrintWindow(IntPtr hwnd, IntPtr hdcBlt, uint nFlags);

    [DllImport("gdi32.dll", SetLastError = true)]
    private static extern IntPtr CreateCompatibleDC(IntPtr hdc);

    [DllImport("gdi32.dll", SetLastError = true)]
    private static extern bool DeleteDC(IntPtr hdc);

    [DllImport("gdi32.dll", SetLastError = true)]
    private static extern IntPtr SelectObject(IntPtr hdc, IntPtr hgdiobj);

    [DllImport("gdi32.dll", SetLastError = true)]
    private static extern bool DeleteObject(IntPtr hObject);

    [DllImport("gdi32.dll", SetLastError = true)]
    private static extern IntPtr CreateDIBSection(
        IntPtr hdc, ref BITMAPINFO pbmi, uint usage, out IntPtr ppvBits, IntPtr hSection, uint offset);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool SetProcessInformation(
        IntPtr hProcess, int ProcessInformationClass, ref PROCESS_POWER_THROTTLING_STATE ProcessInformation, uint ProcessInformationSize);

    [DllImport("kernel32.dll")]
    private static extern IntPtr GetCurrentProcess();

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern IntPtr OpenProcess(uint dwDesiredAccess, bool bInheritHandle, uint dwProcessId);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool CloseHandle(IntPtr hObject);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool SetPriorityClass(IntPtr hProcess, uint dwPriorityClass);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern IntPtr CreateToolhelp32Snapshot(uint dwFlags, uint th32ProcessID);

    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    private static extern bool Process32FirstW(IntPtr hSnapshot, ref PROCESSENTRY32W lppe);

    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    private static extern bool Process32NextW(IntPtr hSnapshot, ref PROCESSENTRY32W lppe);

    [DllImport("winmm.dll")]
    private static extern uint timeBeginPeriod(uint uPeriod);

    [DllImport("winmm.dll")]
    private static extern uint timeEndPeriod(uint uPeriod);

    private sealed class TabSlot
    {
        public required WebView2 View;
        public bool Ready;
        public bool IsNavigating;
        public bool NavCommitted;
        public bool DomReady;
        public bool HasError;
        public ulong NavigationId;
        public bool VideoStarted;
        public long OpenTickMs;
        public long NavStartTickMs;
        public bool AutoRetried;
        public VicePhoneService BoundService = VicePhoneService.None;
    }

    private readonly VicePhoneShm _shm;
    private readonly System.Windows.Forms.Timer _cmdTimer;
    private readonly System.Windows.Forms.Timer _captureTimer;
    private readonly bool _standalone;
    private readonly bool _useGpu;
    private readonly int _parentPid;
    private readonly string? _proxyServer;
    private readonly string _tiktokUrl;
    private readonly string _shortsUrl;
    private readonly string _youtubeUrl;
    private readonly string? _testService;
    private readonly string? _testShotPath;

    private CoreWebView2Environment? _env;
    private TabSlot? _primeTab;
    private TabSlot? _tiktokTab;
    private TabSlot? _youtubeTab;
    private TabSlot? _activeTab;

    private IntPtr _memDc;
    private IntPtr _dibBmp;
    private IntPtr _oldBmp;
    private IntPtr _dibBits;

    private bool _envReady;
    private bool _sleeping = true;
    private bool _loginVisible;
    private bool _userMuted;
    private VicePhoneService _activeService = VicePhoneService.None;

    private readonly Stopwatch _fpsSw = Stopwatch.StartNew();
    private readonly Stopwatch _runSw = Stopwatch.StartNew();
    private uint _fpsFrames;
    private long _lastCaptureUs;
    private long _firstLoadTick;
    private long _lastBoostMs;
    private long _lastParentCheckMs;
    private long _lastReloadTickMs;
    private uint _browserPid;
    private bool _shotTaken;
    private bool _timerPeriodSet;
    private bool _reconcilingState;
    private static readonly string LogPath = Path.Combine(Path.GetTempPath(), "vice_phone_web.log");

    private static void Log(string msg)
    {
        try
        {
            File.AppendAllText(LogPath, $"[{DateTime.Now:HH:mm:ss.fff}] {msg}\n");
        }
        catch { }
    }

    private static void DisableEcoQoS(IntPtr hProcess)
    {
        try
        {
            var state = new PROCESS_POWER_THROTTLING_STATE
            {
                Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION,
                ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED,
                StateMask = 0, // Explicitly disable Windows 11 EcoQoS efficiency throttling!
            };
            SetProcessInformation(hProcess, ProcessPowerThrottling, ref state,
                (uint)Marshal.SizeOf<PROCESS_POWER_THROTTLING_STATE>());
        }
        catch { }
    }

    private static void TuneProcessPerf(uint pid, bool active)
    {
        if (pid == 0) return;
        const uint PROCESS_SET_INFORMATION = 0x0200;
        IntPtr h = OpenProcess(PROCESS_SET_INFORMATION, false, pid);
        if (h != IntPtr.Zero)
        {
            try
            {
                DisableEcoQoS(h);
                SetPriorityClass(h, active ? NORMAL_PRIORITY_CLASS : BELOW_NORMAL_PRIORITY_CLASS);
            }
            finally { CloseHandle(h); }
        }
    }

    private void BoostWebViewProcessTree(bool active)
    {
        uint rootPid = _browserPid;
        if (rootPid == 0) return;
        TuneProcessPerf(rootPid, active);

        IntPtr snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == IntPtr.Zero || snap == new IntPtr(-1)) return;
        try
        {
            var pe = new PROCESSENTRY32W { dwSize = (uint)Marshal.SizeOf<PROCESSENTRY32W>() };
            if (Process32FirstW(snap, ref pe))
            {
                do
                {
                    if (pe.th32ParentProcessID == rootPid)
                    {
                        TuneProcessPerf(pe.th32ProcessID, active);
                    }
                }
                while (Process32NextW(snap, ref pe));
            }
        }
        catch { }
        finally { CloseHandle(snap); }
    }

    private void SetActivePriority(bool active)
    {
        try
        {
            using var cur = Process.GetCurrentProcess();
            cur.PriorityClass = active ? ProcessPriorityClass.Normal : ProcessPriorityClass.BelowNormal;
        }
        catch { }
        BoostWebViewProcessTree(active);
    }

    public PhoneWebForm(
        VicePhoneShm shm, bool standalone, bool useGpu, int parentPid, string? proxyServer,
        string? tiktokUrl, string? shortsUrl, string? youtubeUrl,
        string? testService, string? testShotPath)
    {
        _shm = shm;
        _standalone = standalone;
        _useGpu = useGpu;
        _parentPid = parentPid;
        _proxyServer = proxyServer;
        _tiktokUrl = string.IsNullOrWhiteSpace(tiktokUrl) ? InjectScripts.TikTokUrl : tiktokUrl.Trim();
        _shortsUrl = string.IsNullOrWhiteSpace(shortsUrl) ? InjectScripts.ShortsUrl : shortsUrl.Trim();
        _youtubeUrl = string.IsNullOrWhiteSpace(youtubeUrl) ? InjectScripts.YouTubeUrl : youtubeUrl.Trim();
        _testService = testService;
        _testShotPath = testShotPath;

        DisableEcoQoS(GetCurrentProcess());
        SetActivePriority(true);
        _timerPeriodSet = (timeBeginPeriod(1) == 0);

        Text = "VicePhoneWeb";
        FormBorderStyle = FormBorderStyle.None;
        ShowInTaskbar = false;
        StartPosition = FormStartPosition.Manual;
        Location = new Point(0, 0);
        ClientSize = new Size(VicePhoneShm.FrameW, VicePhoneShm.FrameH);
        BackColor = Color.Black;

        InitCaptureBuffer();

        _cmdTimer = new System.Windows.Forms.Timer { Interval = 8 };
        _cmdTimer.Tick += (_, _) => PollCommands();

        // Adaptive capture timer: 150ms while loading (zero CPU starvation), 33ms (30 FPS) once interactive.
        _captureTimer = new System.Windows.Forms.Timer { Interval = 33 };
        _captureTimer.Tick += (_, _) => CaptureFrame();

        Load += async (_, _) => await InitWebViewAsync();
        FormClosing += (_, e) =>
        {
            if (_loginVisible && !_standalone && e.CloseReason == CloseReason.UserClosing)
            {
                e.Cancel = true;
                SetLoginMode(false);
            }
        };
    }

    protected override bool ShowWithoutActivation => !_loginVisible;

    protected override CreateParams CreateParams
    {
        get
        {
            var cp = base.CreateParams;
            cp.ExStyle |= WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT;
            return cp;
        }
    }

    protected override void OnHandleCreated(EventArgs e)
    {
        base.OnHandleCreated(e);
        ApplyStealthStyle();
        _shm.SetHostHwnd((ulong)Handle.ToInt64());
    }

    private void ApplyStealthStyle()
    {
        if (!IsHandleCreated) return;
        int ex = GetWindowLong(Handle, GWL_EXSTYLE);
        ex |= WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT;
        SetWindowLong(Handle, GWL_EXSTYLE, ex);
        // Alpha = 1: completely invisible to the eye, yet DWM/Chromium consider the window visible (no occlusion throttling!)
        SetLayeredWindowAttributes(Handle, 0, 1, LWA_ALPHA);
    }

    private void SetLoginMode(bool visible)
    {
        if (_loginVisible == visible) return;
        _loginVisible = visible;
        _shm.SetLoginWindowVisible(visible);

        if (visible)
        {
            FormBorderStyle = FormBorderStyle.FixedToolWindow;
            Text = "VicePhone Interactive / Login (F10 or close to dock back to phone)";
            ShowInTaskbar = true;
            TopMost = true;
            int ex = GetWindowLong(Handle, GWL_EXSTYLE);
            ex &= ~(WS_EX_NOACTIVATE | WS_EX_TRANSPARENT);
            ex |= WS_EX_LAYERED;
            SetWindowLong(Handle, GWL_EXSTYLE, ex);
            SetLayeredWindowAttributes(Handle, 0, 255, LWA_ALPHA);
            ClientSize = new Size(420, 740);
            var screen = Screen.PrimaryScreen?.WorkingArea ?? new Rectangle(0, 0, 1920, 1080);
            Location = new Point((screen.Width - Width) / 2, (screen.Height - Height) / 2);
            Activate();
        }
        else
        {
            TopMost = false;
            ShowInTaskbar = false;
            FormBorderStyle = FormBorderStyle.None;
            Location = new Point(0, 0);
            ClientSize = new Size(VicePhoneShm.FrameW, VicePhoneShm.FrameH);
            ApplyStealthStyle();
        }
    }

    private void InitCaptureBuffer()
    {
        _memDc = CreateCompatibleDC(IntPtr.Zero);
        var bmi = new BITMAPINFO
        {
            bmiHeader = new BITMAPINFOHEADER
            {
                biSize = (uint)Marshal.SizeOf<BITMAPINFOHEADER>(),
                biWidth = VicePhoneShm.FrameW,
                biHeight = -VicePhoneShm.FrameH, // top-down
                biPlanes = 1,
                biBitCount = 32,
                biCompression = 0, // BI_RGB
            }
        };
        _dibBmp = CreateDIBSection(_memDc, ref bmi, DIB_RGB_COLORS, out IntPtr bits, IntPtr.Zero, 0);
        _dibBits = bits;
        _oldBmp = SelectObject(_memDc, _dibBmp);
    }

    private void UpdateCaptureRate()
    {
        if (!_envReady || _sleeping || _activeTab == null)
        {
            if (_captureTimer.Enabled) _captureTimer.Stop();
            return;
        }
        // While a page is actively downloading/hydrating before DOMContentLoaded, don't hammer
        // PrintWindow at 30 FPS — give Chromium full CPU so TikTok & YouTube load fast!
        int targetMs = (_activeTab.IsNavigating && !_activeTab.DomReady) ? 150 : 33;
        if (_captureTimer.Interval != targetMs)
            _captureTimer.Interval = targetMs;
        if (!_captureTimer.Enabled)
            _captureTimer.Start();
    }

    private async Task<TabSlot> CreateAndInitTabAsync()
    {
        var wv = new WebView2
        {
            Dock = DockStyle.Fill,
            DefaultBackgroundColor = Color.Black,
            Visible = false,
        };
        Controls.Add(wv);

        var tab = new TabSlot { View = wv };
        await wv.EnsureCoreWebView2Async(_env!);

        var core = wv.CoreWebView2;
        _browserPid = core.BrowserProcessId;
        core.IsMuted = true;

        var s = core.Settings;
        s.IsStatusBarEnabled = false;
        s.AreDefaultContextMenusEnabled = false;
        s.AreDevToolsEnabled = false;
        s.IsZoomControlEnabled = false;
        s.IsPinchZoomEnabled = false;
        s.IsSwipeNavigationEnabled = false;
        s.AreBrowserAcceleratorKeysEnabled = false;
        s.IsBuiltInErrorPageEnabled = false;
        s.UserAgent = InjectScripts.DesktopUserAgent;

        // Block pure ad/analytics/telemetry endpoints (cuts dozens of slow VPN requests; never blocks core video/API)
        foreach (string filter in new[] {
            "*://*.doubleclick.net/*",
            "*://*.googlesyndication.com/*",
            "*://*.googleadservices.com/*",
            "*://*.google-analytics.com/*",
            "*://*.googletagmanager.com/*",
            "*://play.google.com/log*",
            "*://*.youtube.com/youtubei/v1/log_event*",
            "*://*.youtube.com/api/stats/*",
            "*://*.youtube.com/ptracking*",
            "*://mon*.tiktokv.com/*",
            "*://mcs*.tiktokv.com/*",
            "*://analytics.tiktok.com/*",
            "*://log*.tiktokv.com/*",
        })
        {
            core.AddWebResourceRequestedFilter(filter, CoreWebView2WebResourceContext.All);
        }
        core.WebResourceRequested += (_, e) =>
        {
            e.Response = _env!.CreateWebResourceResponse(null, 204, "No Content", "");
        };

        core.NewWindowRequested += (_, e) =>
        {
            e.Handled = true;
            if (!string.IsNullOrWhiteSpace(e.Uri) &&
                (e.Uri.Contains("youtube.com", StringComparison.OrdinalIgnoreCase) ||
                 e.Uri.Contains("tiktok.com", StringComparison.OrdinalIgnoreCase)))
            {
                core.Navigate(e.Uri);
            }
        };

        core.NavigationStarting += (_, e) =>
        {
            if (e.Uri.StartsWith("chrome-error://", StringComparison.OrdinalIgnoreCase))
                return;
            if (tab.NavigationId != e.NavigationId)
            {
                tab.NavigationId = e.NavigationId;
                tab.NavCommitted = false;
                tab.VideoStarted = false;
                tab.IsNavigating = true;
                tab.DomReady = false;
                tab.HasError = false;
                tab.NavStartTickMs = Environment.TickCount64;
            }
            Log($"NavigationStarting: {ShortUrl(e.Uri)}");
            if (_activeTab == tab && !_sleeping)
            {
                _shm.SetState(VicePhoneState.Loading);
                _shm.SetStatus("Loading " + ShortUrl(e.Uri));
                UpdateCaptureRate();
            }
        };

        core.ContentLoading += (_, e) =>
        {
            if (tab.NavigationId != e.NavigationId || e.IsErrorPage) return;
            tab.NavCommitted = true;
            Log($"ContentLoading: {tab.BoundService} elapsed={Environment.TickCount64 - tab.NavStartTickMs}ms");
            if (_activeTab == tab) UpdateCaptureRate();
        };

        // The script is registered before navigation. Never wait for another round
        // trip to a busy renderer before letting the game capture the first frame.
        void DocumentReady()
        {
            if (tab.DomReady || tab.HasError) return;
            tab.DomReady = true;
            tab.NavCommitted = true;
            tab.AutoRetried = false;
            if (_activeTab == tab && !_sleeping)
            {
                _shm.SetState(VicePhoneState.Playing);
                _shm.SetStatus(ShortUrl(core.Source));
                if (_firstLoadTick == 0) _firstLoadTick = Environment.TickCount64;
                UpdateCaptureRate();
            }
        }

        core.DOMContentLoaded += (_, e) =>
        {
            if (tab.NavigationId != e.NavigationId || core.Source.StartsWith("chrome-error://", StringComparison.OrdinalIgnoreCase))
                return;
            Log($"DOMContentLoaded: {tab.BoundService} elapsed={Environment.TickCount64 - tab.NavStartTickMs}ms");
            DocumentReady();
        };

        core.WebMessageReceived += (_, e) =>
        {
            if (e.WebMessageAsJson == "\"vp-decline-optional\"")
            {
                Log($"Declining optional cookies: {tab.BoundService}");
                return;
            }
            if (tab.VideoStarted || !tab.NavCommitted || _sleeping || _activeTab != tab ||
                e.WebMessageAsJson != "\"vp-playing\"") return;
            tab.VideoStarted = true;
            Log($"First video playing: {tab.BoundService} elapsed={Environment.TickCount64 - tab.OpenTickMs}ms");
        };

        core.NavigationCompleted += (_, e) =>
        {
            if (tab.NavigationId != e.NavigationId) return;
            tab.IsNavigating = false;
            Log($"NavigationCompleted: ok={e.IsSuccess} status={e.WebErrorStatus} src={ShortUrl(core.Source)}");

            if (e.IsSuccess)
            {
                DocumentReady();
            }
            else if (e.WebErrorStatus != CoreWebView2WebErrorStatus.ConnectionAborted &&
                     e.WebErrorStatus != CoreWebView2WebErrorStatus.OperationCanceled)
            {
                tab.HasError = true;
                try { core.Stop(); } catch { }
                if (_activeTab == tab && !_sleeping)
                {
                    _shm.SetState(VicePhoneState.Error);
                    string reason = e.WebErrorStatus switch
                    {
                        CoreWebView2WebErrorStatus.ConnectionReset => "ConnectionReset (enable VPN or set proxy_server)",
                        CoreWebView2WebErrorStatus.Timeout => "Timeout (enable VPN or set proxy_server)",
                        CoreWebView2WebErrorStatus.CannotConnect => "CannotConnect (check VPN / proxy_server)",
                        CoreWebView2WebErrorStatus.HostNameNotResolved => "DNS error (check internet / proxy)",
                        _ => $"Load error: {e.WebErrorStatus}"
                    };
                    _shm.SetStatus(reason);
                    if (_firstLoadTick == 0) _firstLoadTick = Environment.TickCount64;
                    UpdateCaptureRate();
                }
            }
        };

        await core.AddScriptToExecuteOnDocumentCreatedAsync(InjectScripts.BootstrapJs);
        tab.Ready = true;
        return tab;
    }

    private async Task<TabSlot> GetOrCreateTabForServiceAsync(VicePhoneService svc)
    {
        bool isTt = (svc == VicePhoneService.TikTok);
        if (isTt && _tiktokTab != null) return _tiktokTab;
        if (!isTt && _youtubeTab != null) return _youtubeTab;

        TabSlot tab;
        if (_primeTab != null)
        {
            // Reuse the pre-warmed tab instantly (0ms startup!)
            tab = _primeTab;
            _primeTab = null;
        }
        else
        {
            tab = await CreateAndInitTabAsync();
        }

        if (isTt) _tiktokTab = tab;
        else _youtubeTab = tab;
        return tab;
    }

    private async Task InitWebViewAsync()
    {
        try
        {
            Log($"InitWebViewAsync start (useGpu={_useGpu}, proxy={!string.IsNullOrWhiteSpace(_proxyServer)}, testService={_testService})");
            _shm.SetState(VicePhoneState.Starting);
            _shm.SetStatus("Starting slim WebView2...");

            string userDataDir = _testShotPath != null
                ? Path.Combine(Path.GetTempPath(), $"VicePhoneTestProfile_{Environment.ProcessId}")
                : Path.Combine(
                    Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                    "VicePhone",
                    "WebView2Profile");
            Directory.CreateDirectory(userDataDir);

            // Anti-throttling flags: prevent Chromium/Windows from throttling background/occluded
            // renderers while GTA VI runs fullscreen!
            string disabledFeatures = "Translate,OptimizationHints,MediaRouter,CalculateNativeWinOcclusion,IntensiveWakeUpThrottling,UseEcoQoSForBackgroundProcess,BackForwardCache,InterestFeedContentSuggestions,AutofillServerCommunication,CertificateTransparencyComponentUpdater,msEdgeSidebarV2,msWebOOUI";
            if (_useGpu)
            {
                // Disable hardware MPO overlays so PrintWindow(PW_RENDERFULLCONTENT) captures GPU video cleanly!
                disabledFeatures += ",DirectCompositionVideoOverlays";
            }

            var args = new List<string>
            {
                "--force-device-scale-factor=1",
                "--autoplay-policy=no-user-gesture-required",
                "--disable-quic",
                "--disable-background-timer-throttling",
                "--disable-renderer-backgrounding",
                "--disable-backgrounding-occluded-windows",
                "--disable-ipc-flooding-protection",
                "--disable-hang-monitor",
                "--disable-smooth-scrolling",
                "--disable-extensions",
                "--disable-sync",
                "--disable-component-update",
                "--disable-default-apps",
                "--disable-domain-reliability",
                "--disable-breakpad",
                "--disable-translate",
                "--no-first-run",
                "--metrics-recording-only",
                "--disable-features=" + disabledFeatures,
            };

            if (!_useGpu)
            {
                // Software compositor at 360x640: 0% GPU VRAM/queue contention + PrintWindow always captures video!
                args.Add("--disable-gpu");
                args.Add("--disable-gpu-compositing");
            }
            else
            {
                args.Add("--use-angle=d3d11");
                args.Add("--disable-direct-composition-video-overlays");
            }
            if (!string.IsNullOrWhiteSpace(_proxyServer))
            {
                args.Add("--proxy-server=" + _proxyServer.Trim());
            }

            var envOpts = new CoreWebView2EnvironmentOptions(string.Join(' ', args));
            Log("Creating CoreWebView2Environment...");
            _env = await CoreWebView2Environment.CreateAsync(null, userDataDir, envOpts);
            Log("Pre-warming primary CoreWebView2...");
            _primeTab = await CreateAndInitTabAsync();
            Log("CoreWebView2 ready (pre-warmed)!");

            _envReady = true;
            _shm.SetState(VicePhoneState.Idle);
            _shm.SetStatus("WebView2 Ready");
            SetActivePriority(false); // Low priority while idle until user opens TikTok/YouTube

            _cmdTimer.Start();

            if (!string.IsNullOrEmpty(_testService))
            {
                if (_testService.Equals("perf", StringComparison.OrdinalIgnoreCase))
                {
                    var tab = await GetOrCreateTabForServiceAsync(VicePhoneService.Shorts);
                    SwitchActiveTabVisual(tab, VicePhoneService.Shorts);
                    tab.NavCommitted = true;
                    tab.DomReady = true;
                    tab.View.CoreWebView2.NavigateToString("""
                        <html><body style="margin:0;background:#0a0b12;overflow:hidden;">
                        <canvas id="c" width="360" height="640"></canvas>
                        <script>
                        const c=document.getElementById('c'),x=c.getContext('2d');let t=0;
                        function f(){t+=0.05;const g=x.createLinearGradient(0,0,360,640);
                        g.addColorStop(0,'#ff2a6d');g.addColorStop(0.5,'#05d9e8');g.addColorStop(1,'#101223');
                        x.fillStyle=g;x.fillRect(0,0,360,640);
                        x.fillStyle='#fff';x.font='bold 28px sans-serif';
                        x.fillText('VICEPHONE 60FPS',40,300+Math.sin(t)*80);
                        requestAnimationFrame(f);}f();
                        </script></body></html>
                    """);
                    _firstLoadTick = Environment.TickCount64 - 2000;
                    UpdateCaptureRate();
                }
                else if (_testService.Equals("tiktok", StringComparison.OrdinalIgnoreCase))
                    await OpenServiceAsync(VicePhoneService.TikTok);
                else if (_testService.Equals("youtube", StringComparison.OrdinalIgnoreCase))
                    await OpenServiceAsync(VicePhoneService.YouTube);
                else
                    await OpenServiceAsync(VicePhoneService.Shorts);
            }
        }
        catch (Exception ex)
        {
            Log("InitWebViewAsync ERROR: " + ex);
            _shm.SetState(VicePhoneState.Error);
            _shm.SetStatus("Init error: " + ex.Message);
            if (_standalone) Close();
        }
    }

    private static async Task NotifyVisibilityAsync(TabSlot tab, bool visible)
    {
        if (!tab.NavCommitted) return;
        try
        {
            await tab.View.CoreWebView2.ExecuteScriptAsync(visible
                ? "window.__vpWake && window.__vpWake()"
                : "window.__vpSleep && window.__vpSleep()");
        }
        catch (Exception) when (!tab.View.IsHandleCreated || tab.IsNavigating) { }
        catch (Exception ex) { Log("Visibility update failed: " + ex.Message); }
    }

    private static void HideTab(TabSlot tab)
    {
        tab.View.CoreWebView2.IsMuted = true;
        tab.View.Visible = false;
        // A busy renderer must not hold up the next app's navigation.
        _ = NotifyVisibilityAsync(tab, false);
    }

    private void SwitchActiveTabVisual(TabSlot target, VicePhoneService svc)
    {
        if (!_sleeping && _activeTab != null && _activeTab != target)
            HideTab(_activeTab);

        _activeTab = target;
        _activeService = svc;
        _sleeping = false;
        target.View.Visible = true;
        target.View.BringToFront();
        if (target.Ready)
        {
            target.View.CoreWebView2.IsMuted = _testShotPath != null || _userMuted;
        }
        _shm.SetService(svc);
        _shm.SetMuted(_userMuted);
        _shm.SetPaused(false);
    }

    private async Task OpenServiceAsync(VicePhoneService svc, bool forceNavigate = false, bool isAutoRetry = false)
    {
        if (!_envReady) return;

        long openTick = Environment.TickCount64;
        if (_sleeping) SetActivePriority(true);
        var tab = await GetOrCreateTabForServiceAsync(svc);
        // The player can close the phone or switch services while WebView2 starts.
        if (!_standalone && (!_shm.DesiredActive || _shm.DesiredService != svc))
        {
            if (_sleeping) SetActivePriority(false);
            return;
        }
        var core = tab.View.CoreWebView2;

        // Instant resume if this tab already has the requested service loaded and healthy!
        bool alreadyLoaded = !forceNavigate && !tab.HasError && tab.BoundService == svc && tab.DomReady &&
            ((svc == VicePhoneService.TikTok && core.Source.Contains("tiktok.com", StringComparison.OrdinalIgnoreCase)) ||
             (svc == VicePhoneService.Shorts && core.Source.Contains("youtube.com/shorts", StringComparison.OrdinalIgnoreCase)) ||
             (svc == VicePhoneService.YouTube && core.Source.Contains("youtube.com", StringComparison.OrdinalIgnoreCase) &&
              !core.Source.Contains("/shorts", StringComparison.OrdinalIgnoreCase)));

        if (alreadyLoaded || (!forceNavigate && tab.BoundService == svc && tab.IsNavigating))
        {
            SwitchActiveTabVisual(tab, svc);
            WakeActiveTab();
            return;
        }

        tab.BoundService = svc;
        tab.OpenTickMs = openTick;
        tab.NavCommitted = false;
        tab.DomReady = false;
        tab.HasError = false;
        tab.AutoRetried = isAutoRetry;
        tab.NavStartTickMs = Environment.TickCount64;
        SwitchActiveTabVisual(tab, svc);

        // Match the user agent to the configured YouTube host.
        bool useMobileUa = svc == VicePhoneService.YouTube
            ? _youtubeUrl.Contains("m.youtube.com", StringComparison.OrdinalIgnoreCase)
            : (svc == VicePhoneService.Shorts && _shortsUrl.Contains("m.youtube.com", StringComparison.OrdinalIgnoreCase));
        core.Settings.UserAgent = useMobileUa ? InjectScripts.MobileUserAgent : InjectScripts.DesktopUserAgent;

        string url = svc switch
        {
            VicePhoneService.TikTok => _tiktokUrl,
            VicePhoneService.YouTube => _youtubeUrl,
            _ => _shortsUrl
        };
        string label = svc switch
        {
            VicePhoneService.TikTok => "Opening TikTok...",
            VicePhoneService.YouTube => "Opening YouTube...",
            _ => "Opening YouTube Shorts..."
        };

        _shm.SetState(VicePhoneState.Loading);
        _shm.SetStatus(label);
        tab.IsNavigating = true;
        UpdateCaptureRate();
        core.Navigate(url);
    }

    private bool IsParentAlive()
    {
        if (_parentPid <= 0) return true;
        try
        {
            using var p = Process.GetProcessById(_parentPid);
            return !p.HasExited;
        }
        catch
        {
            return false;
        }
    }

    private async void PollCommands()
    {
        _shm.TouchHostHeartbeat();

        if (!_standalone && _parentPid > 0 && Environment.TickCount64 - _lastParentCheckMs >= 1000)
        {
            _lastParentCheckMs = Environment.TickCount64;
            if (!IsParentAlive())
            {
                Log("Parent process exited; shutting down VicePhoneWeb.");
                Close();
                return;
            }
        }

        // Handle standalone screenshot test
        if (_testShotPath != null && !_shotTaken &&
            ((_firstLoadTick > 0 && Environment.TickCount64 - _firstLoadTick > 5500) ||
             _runSw.ElapsedMilliseconds > 22000))
        {
            _shotTaken = true;
            if (_activeTab != null && _activeTab.Ready)
            {
                try
                {
                    string diag = await _activeTab.View.CoreWebView2.ExecuteScriptAsync("""
                        (() => {
                          const v = document.querySelector('video');
                          const vr = v ? v.getBoundingClientRect() : null;
                          const leftEls = [];
                          for (const el of document.querySelectorAll('div, nav, aside, header')) {
                            const r = el.getBoundingClientRect();
                            if (r.left <= 8 && r.width >= 30 && r.width <= 130 && r.height >= window.innerHeight * 0.45 && getComputedStyle(el).display !== 'none') {
                              leftEls.push({ tag: el.tagName, cls: (el.className||'').toString().slice(0,40), e2e: el.getAttribute('data-e2e'), w: Math.round(r.width), h: Math.round(r.height) });
                            }
                          }
                          return JSON.stringify({
                            ready: document.readyState,
                            href: location.href,
                            vRS: v ? v.readyState : -1,
                            vRect: vr ? [Math.round(vr.left), Math.round(vr.top), Math.round(vr.width), Math.round(vr.height)] : null,
                            leftEls: leftEls.slice(0, 6)
                          });
                        })()
                        """);
                    Log("DOM DIAG: " + diag);
                }
                catch (Exception ex) { Log("DOM DIAG ERR: " + ex.Message); }
            }
            CaptureFrame();
            SaveLatestFramePng(_testShotPath);
            Log($"Saved test shot to {_testShotPath}");
            Close();
            return;
        }

        // Timer ticks can re-enter while a new tab is being created. The plugin
        // publishes both desired state and an Open/Sleep command for one click.
        if (_reconcilingState) return;
        if (_envReady && !_standalone)
        {
            bool wantActive = _shm.DesiredActive;
            var wantSvc = _shm.DesiredService;
            if (wantActive && wantSvc != VicePhoneService.None)
            {
                if (_sleeping || _activeService != wantSvc)
                {
                    _reconcilingState = true;
                    try { await OpenServiceAsync(wantSvc); }
                    catch (Exception ex) { Log("Open failed: " + ex.Message); }
                    finally { _reconcilingState = false; }
                }
            }
            else if (!wantActive && !_sleeping)
            {
                SleepAllTabs();
            }
        }

        if (_envReady && !_sleeping && !_loginVisible && _activeTab != null && _activeTab.Ready)
        {
            long nowMs = Environment.TickCount64;
            long boostInterval = _activeTab.IsNavigating && !_activeTab.DomReady ? 1000 : 4000;
            if (nowMs - _lastBoostMs > boostInterval)
            {
                _lastBoostMs = nowMs;
                BoostWebViewProcessTree(true);
            }

            // Dead-socket watchdog: if a pre-VPN DPI-dropped TCP socket stalls >12s with no commit,
            // cleanly abort & re-navigate once so Chromium opens a fresh socket over the VPN!
            if (_activeTab.IsNavigating && !_activeTab.NavCommitted && !_activeTab.AutoRetried &&
                _activeTab.NavStartTickMs > 0 && (nowMs - _activeTab.NavStartTickMs) > 12000 &&
                _activeService != VicePhoneService.None)
            {
                _activeTab.AutoRetried = true;
                Log($"Dead-socket watchdog (>12s no commit): retrying {_activeService}");
                try { _activeTab.View.CoreWebView2.Stop(); } catch { }
                await OpenServiceAsync(_activeService, forceNavigate: true, isAutoRetry: true);
            }

            await DrainInputEventsAsync();
        }

        if (_reconcilingState || !_shm.TryPollCommand(out var cmd, out int arg0, out int arg1))
            return;

        // In game, only the persistent state controls which tab should be open.
        if (!_standalone && cmd is VicePhoneCmd.OpenTikTok or VicePhoneCmd.OpenShorts or
            VicePhoneCmd.OpenYouTube or VicePhoneCmd.Sleep or VicePhoneCmd.Wake)
            return;

        if (!_envReady && cmd != VicePhoneCmd.Quit)
            return;

        try
        {
            switch (cmd)
            {
                case VicePhoneCmd.OpenTikTok:
                    await OpenServiceAsync(VicePhoneService.TikTok);
                    break;

                case VicePhoneCmd.OpenShorts:
                    await OpenServiceAsync(VicePhoneService.Shorts);
                    break;

                case VicePhoneCmd.OpenYouTube:
                    await OpenServiceAsync(VicePhoneService.YouTube);
                    break;

                case VicePhoneCmd.NextVideo:
                    if (_activeTab?.Ready == true)
                    {
                        await _activeTab.View.CoreWebView2.ExecuteScriptAsync("window.__vpNext && window.__vpNext()");
                        _shm.SetPaused(false);
                    }
                    break;

                case VicePhoneCmd.PrevVideo:
                    if (_activeTab?.Ready == true)
                    {
                        await _activeTab.View.CoreWebView2.ExecuteScriptAsync("window.__vpPrev && window.__vpPrev()");
                        _shm.SetPaused(false);
                    }
                    break;

                case VicePhoneCmd.TogglePlay:
                    if (_activeTab?.Ready == true)
                    {
                        string res = await _activeTab.View.CoreWebView2.ExecuteScriptAsync("window.__vpTogglePlay ? window.__vpTogglePlay() : 0");
                        _shm.SetPaused(res.Trim() == "1");
                    }
                    break;

                case VicePhoneCmd.ToggleMute:
                    _userMuted = !_userMuted;
                    if (_activeTab?.Ready == true)
                    {
                        _activeTab.View.CoreWebView2.IsMuted = _testShotPath != null || _sleeping || _userMuted;
                        await _activeTab.View.CoreWebView2.ExecuteScriptAsync($"window.__vpUserMuted = {(_userMuted ? "true" : "false")};");
                    }
                    _shm.SetMuted(_userMuted);
                    break;

                case VicePhoneCmd.Like:
                    if (_activeTab?.Ready == true)
                        await _activeTab.View.CoreWebView2.ExecuteScriptAsync("window.__vpLike && window.__vpLike()");
                    break;

                case VicePhoneCmd.Sleep:
                    SleepAllTabs();
                    break;

                case VicePhoneCmd.Wake:
                    WakeActiveTab();
                    break;

                case VicePhoneCmd.Reload:
                    if (_activeTab?.Ready == true)
                    {
                        long nowMs = Environment.TickCount64;
                        // 1.5s debounce prevents held 'R' key auto-repeat from aborting in-flight loads!
                        if ((nowMs - _lastReloadTickMs) < 1500 ||
                            (_activeTab.IsNavigating && !_activeTab.HasError && (nowMs - _activeTab.NavStartTickMs) < 1500))
                        {
                            break;
                        }
                        _lastReloadTickMs = nowMs;
                        var core = _activeTab.View.CoreWebView2;
                        if (_activeTab.HasError || core.Source.StartsWith("chrome-error://", StringComparison.OrdinalIgnoreCase))
                            await OpenServiceAsync(_activeService == VicePhoneService.None ? VicePhoneService.Shorts : _activeService, forceNavigate: true);
                        else
                        {
                            _activeTab.AutoRetried = false;
                            _activeTab.NavStartTickMs = nowMs;
                            core.Reload();
                        }
                    }
                    break;

                case VicePhoneCmd.GoBack:
                    if (_activeTab?.Ready == true && _activeTab.View.CoreWebView2.CanGoBack)
                        _activeTab.View.CoreWebView2.GoBack();
                    break;

                case VicePhoneCmd.ToggleLoginWin:
                    SetLoginMode(!_loginVisible);
                    break;

                case VicePhoneCmd.ClickNorm:
                    if (_activeTab?.Ready == true)
                    {
                        double nx = Math.Clamp(arg0 / 10000.0, 0.0, 1.0);
                        double ny = Math.Clamp(arg1 / 10000.0, 0.0, 1.0);
                        await _activeTab.View.CoreWebView2.ExecuteScriptAsync(
                            string.Format(System.Globalization.CultureInfo.InvariantCulture,
                                "window.__vpClickNorm && window.__vpClickNorm({0:F4}, {1:F4})", nx, ny));
                    }
                    break;

                case VicePhoneCmd.Scroll:
                    if (_activeTab?.Ready == true)
                    {
                        await _activeTab.View.CoreWebView2.ExecuteScriptAsync(arg0 >= 0
                            ? "window.__vpNext && window.__vpNext()"
                            : "window.__vpPrev && window.__vpPrev()");
                    }
                    break;

                case VicePhoneCmd.Quit:
                    _loginVisible = false;
                    Close();
                    break;
            }
        }
        catch { }
    }

    private int _mouseButtons;
    private bool _rightPickerTap;
    private bool _drainingInput;

    private async Task<bool> IsPickerTargetAsync(CoreWebView2 core, int x, int y) =>
        _activeService == VicePhoneService.TikTok && !_loginVisible && !_sleeping &&
        await core.ExecuteScriptAsync($"window.__vpPickerTarget?.({x},{y})") == "true";

    private static async Task TapPickerAsync(CoreWebView2 core, int x, int y)
    {
        await core.CallDevToolsProtocolMethodAsync("Input.dispatchMouseEvent",
            $"{{\"type\":\"mousePressed\",\"x\":{x},\"y\":{y},\"button\":\"left\",\"buttons\":1,\"clickCount\":1}}");
        await core.CallDevToolsProtocolMethodAsync("Input.dispatchMouseEvent",
            $"{{\"type\":\"mouseReleased\",\"x\":{x},\"y\":{y},\"button\":\"left\",\"buttons\":0,\"clickCount\":1}}");
    }

    private async Task DrainInputEventsAsync()
    {
        if (_drainingInput || _activeTab == null || !_activeTab.Ready) return;
        _drainingInput = true;
        try
        {
            var core = _activeTab.View.CoreWebView2;
            int processed = 0;
            bool hasPendingMove = false;
            int moveX = 0, moveY = 0;
            bool hasPendingWheel = false;
            int wheelX = 0, wheelY = 0, wheelDy = 0;

            while (processed < 32 && _shm.TryPopInputEvent(out var ev))
            {
                processed++;
                if (ev.Type == VicePhoneInputEventType.MouseMove)
                {
                    hasPendingMove = true;
                    moveX = Math.Clamp(ev.X, 0, VicePhoneShm.FrameW - 1);
                    moveY = Math.Clamp(ev.Y, 0, VicePhoneShm.FrameH - 1);
                    continue;
                }
                if (ev.Type == VicePhoneInputEventType.MouseWheel)
                {
                    hasPendingWheel = true;
                    wheelX = Math.Clamp(ev.X, 0, VicePhoneShm.FrameW - 1);
                    wheelY = Math.Clamp(ev.Y, 0, VicePhoneShm.FrameH - 1);
                    wheelDy += ev.Arg;
                    continue;
                }

                if (hasPendingMove)
                {
                    hasPendingMove = false;
                    await DispatchCdpMouseMoveAsync(core, moveX, moveY);
                }
                if (hasPendingWheel)
                {
                    hasPendingWheel = false;
                    await core.CallDevToolsProtocolMethodAsync("Input.dispatchMouseEvent",
                        $"{{\"type\":\"mouseWheel\",\"x\":{wheelX},\"y\":{wheelY},\"deltaX\":0,\"deltaY\":{wheelDy}}}");
                    wheelDy = 0;
                }

                int ex = Math.Clamp(ev.X, 0, VicePhoneShm.FrameW - 1);
                int ey = Math.Clamp(ev.Y, 0, VicePhoneShm.FrameH - 1);

                switch (ev.Type)
                {
                    case VicePhoneInputEventType.MouseDown:
                    {
                        if (ev.Arg == 1) {
                            _rightPickerTap = _mouseButtons == 0 && await IsPickerTargetAsync(core, ex, ey);
                            if (_rightPickerTap) break;
                        }
                        string btn = ev.Arg == 1 ? "right" : "left";
                        _mouseButtons |= ev.Arg == 1 ? 2 : 1;
                        int buttons = _mouseButtons;
                        await core.CallDevToolsProtocolMethodAsync("Input.dispatchMouseEvent",
                            $"{{\"type\":\"mousePressed\",\"x\":{ex},\"y\":{ey},\"button\":\"{btn}\",\"buttons\":{buttons},\"clickCount\":1}}");
                        break;
                    }
                    case VicePhoneInputEventType.MouseUp:
                    {
                        if (ev.Arg == 1 && _rightPickerTap) {
                            _rightPickerTap = false;
                            if (ev.X >= 0 && ev.Y >= 0 && _mouseButtons == 0 && await IsPickerTargetAsync(core, ex, ey))
                                await TapPickerAsync(core, ex, ey);
                            break;
                        }
                        string btn = ev.Arg == 1 ? "right" : "left";
                        _mouseButtons &= ~(ev.Arg == 1 ? 2 : 1);
                        if (ev.X == -1 && ev.Y == -1) ex = ey = -1;
                        await core.CallDevToolsProtocolMethodAsync("Input.dispatchMouseEvent",
                            $"{{\"type\":\"mouseReleased\",\"x\":{ex},\"y\":{ey},\"button\":\"{btn}\",\"buttons\":{_mouseButtons},\"clickCount\":1}}");
                        break;
                    }
                    case VicePhoneInputEventType.KeyChar:
                    {
                        if (ev.Arg >= 0x20 && ev.Arg <= 0xFFFF)
                        {
                            string ch = System.Text.Json.JsonSerializer.Serialize(char.ConvertFromUtf32(ev.Arg));
                            await core.CallDevToolsProtocolMethodAsync("Input.dispatchKeyEvent",
                                $"{{\"type\":\"char\",\"text\":{ch}}}");
                        }
                        break;
                    }
                    case VicePhoneInputEventType.KeyVk:
                    {
                        // Mouse mode forwards Enter as a VK event, not TogglePlay.
                        // Enter also activates a birthday field under the phone pointer.
                        if (ev.Arg == 0x0D && _activeService == VicePhoneService.TikTok) {
                            if (_mouseButtons == 0 && await IsPickerTargetAsync(core, ex, ey)) {
                                await TapPickerAsync(core, ex, ey);
                                break;
                            }
                            if (await core.ExecuteScriptAsync("window.__vpSkipLogin?.()") == "true") break;
                        }
                        (string key, string code, int vk) = ev.Arg switch
                        {
                            0x08 => ("Backspace", "Backspace", 8),
                            0x0D => ("Enter", "Enter", 13),
                            0x1B => ("Escape", "Escape", 27),
                            0x25 => ("ArrowLeft", "ArrowLeft", 37),
                            0x26 => ("ArrowUp", "ArrowUp", 38),
                            0x27 => ("ArrowRight", "ArrowRight", 39),
                            0x28 => ("ArrowDown", "ArrowDown", 40),
                            0x2E => ("Delete", "Delete", 46),
                            _ => ("", "", 0)
                        };
                        if (vk != 0)
                        {
                            await core.CallDevToolsProtocolMethodAsync("Input.dispatchKeyEvent",
                                $"{{\"type\":\"rawKeyDown\",\"key\":\"{key}\",\"code\":\"{code}\",\"windowsVirtualKeyCode\":{vk}}}");
                            if (vk == 13)
                            {
                                await core.CallDevToolsProtocolMethodAsync("Input.dispatchKeyEvent",
                                    "{\"type\":\"char\",\"text\":\"\\r\"}");
                            }
                            await core.CallDevToolsProtocolMethodAsync("Input.dispatchKeyEvent",
                                $"{{\"type\":\"keyUp\",\"key\":\"{key}\",\"code\":\"{code}\",\"windowsVirtualKeyCode\":{vk}}}");
                        }
                        break;
                    }
                }
            }

            if (hasPendingMove)
            {
                await DispatchCdpMouseMoveAsync(core, moveX, moveY);
            }
            if (hasPendingWheel)
            {
                await core.CallDevToolsProtocolMethodAsync("Input.dispatchMouseEvent",
                    $"{{\"type\":\"mouseWheel\",\"x\":{wheelX},\"y\":{wheelY},\"deltaX\":0,\"deltaY\":{wheelDy}}}");
            }
        }
        catch { }
        finally
        {
            _drainingInput = false;
        }
    }

    private Task DispatchCdpMouseMoveAsync(CoreWebView2 core, int x, int y)
    {
        int buttons = _mouseButtons;
        return core.CallDevToolsProtocolMethodAsync("Input.dispatchMouseEvent",
            $"{{\"type\":\"mouseMoved\",\"x\":{x},\"y\":{y},\"buttons\":{buttons}}}");
    }

    private void SleepAllTabs()
    {
        _sleeping = true;
        UpdateCaptureRate();
        SetActivePriority(false);
        _shm.SetState(VicePhoneState.Sleeping);

        if (_activeTab?.Ready == true) HideTab(_activeTab);
        if (_loginVisible) SetLoginMode(false);
    }

    private void WakeActiveTab()
    {
        _sleeping = false;
        if (_activeTab?.Ready == true)
        {
            _activeTab.View.Visible = true;
            _activeTab.View.CoreWebView2.IsMuted = _testShotPath != null || _userMuted;
            _shm.SetMuted(_userMuted);
            _shm.SetState(_activeTab.IsNavigating && !_activeTab.DomReady ? VicePhoneState.Loading : VicePhoneState.Playing);
            UpdateCaptureRate();
            _ = NotifyVisibilityAsync(_activeTab, true);
        }
    }

    private unsafe void CaptureFrame()
    {
        var tab = _activeTab;
        if (!_envReady || _sleeping || _drainingInput || !IsHandleCreated || _loginVisible ||
            tab == null || !tab.Ready || !tab.NavCommitted || tab.HasError)
            return;

        // When vice_phone.asi's async WGC D3D11 thread is actively capturing our window,
        // skip PrintWindow completely so WebView2's UI/compositor thread has 0ms blocking!
        if (!_standalone && _shm.WgcActive)
            return;

        long t0 = Stopwatch.GetTimestamp();
        IntPtr targetHwnd = tab.View.IsHandleCreated ? tab.View.Handle : Handle;
        bool ok = PrintWindow(targetHwnd, _memDc, PW_RENDERFULLCONTENT);
        if (ok && _dibBits != IntPtr.Zero)
        {
            _shm.PublishBgraFrame((byte*)_dibBits, _activeService);
        }
        long elapsedTicks = Stopwatch.GetTimestamp() - t0;
        _lastCaptureUs = elapsedTicks * 1_000_000L / Stopwatch.Frequency;
        _fpsFrames++;

        // Adaptive UI-thread pacing: never starve WebView2 scrolling/input if PrintWindow is slow (e.g. CPU mode)
        if (!tab.IsNavigating || tab.DomReady)
        {
            int desiredMs = _lastCaptureUs > 22000 ? 50 : 33;
            if (_captureTimer.Interval != desiredMs)
                _captureTimer.Interval = desiredMs;
        }

        if (_fpsSw.ElapsedMilliseconds >= 1000)
        {
            uint fps = (uint)Math.Round(_fpsFrames * 1000.0 / Math.Max(1, _fpsSw.ElapsedMilliseconds));
            _shm.SetPerf(fps, (uint)_lastCaptureUs);
            _fpsFrames = 0;
            _fpsSw.Restart();
        }
    }

    private unsafe void SaveLatestFramePng(string path)
    {
        byte[] rgba = _shm.CopyLatestRgba();
        using var bmp = new Bitmap(VicePhoneShm.FrameW, VicePhoneShm.FrameH, PixelFormat.Format32bppArgb);
        var rect = new Rectangle(0, 0, VicePhoneShm.FrameW, VicePhoneShm.FrameH);
        var data = bmp.LockBits(rect, ImageLockMode.WriteOnly, PixelFormat.Format32bppArgb);
        try
        {
            byte* dst = (byte*)data.Scan0;
            for (int i = 0; i < VicePhoneShm.FrameW * VicePhoneShm.FrameH; i++)
            {
                int o = i * 4;
                dst[o + 0] = rgba[o + 2]; // B
                dst[o + 1] = rgba[o + 1]; // G
                dst[o + 2] = rgba[o + 0]; // R
                dst[o + 3] = 255;         // A
            }
        }
        finally
        {
            bmp.UnlockBits(data);
        }
        bmp.Save(path, ImageFormat.Png);

        int nonBlack = 0;
        for (int i = 0; i < rgba.Length; i += 4)
        {
            if (rgba[i] > 8 || rgba[i + 1] > 8 || rgba[i + 2] > 8) nonBlack++;
        }
        double pct = 100.0 * nonBlack / (VicePhoneShm.FrameW * VicePhoneShm.FrameH);
        long mb = Process.GetCurrentProcess().WorkingSet64 / (1024 * 1024);
        string src = _activeTab?.Ready == true ? _activeTab.View.CoreWebView2.Source : "";
        File.WriteAllText(path + ".txt",
            $"non_black_pct={pct:F1}% capture_us={_lastCaptureUs} host_ram_mb={mb} source={src}\n");
    }

    private static string ShortUrl(string? url)
    {
        if (string.IsNullOrEmpty(url)) return "";
        if (Uri.TryCreate(url, UriKind.Absolute, out var u))
            return u.Host + (u.AbsolutePath.Length > 28 ? u.AbsolutePath[..28] + "..." : u.AbsolutePath);
        return url.Length > 48 ? url[..48] : url;
    }

    protected override void Dispose(bool disposing)
    {
        _shm.SetHostHwnd(0);
        if (_timerPeriodSet)
        {
            timeEndPeriod(1);
            _timerPeriodSet = false;
        }
        if (disposing)
        {
            _captureTimer.Stop();
            _captureTimer.Dispose();
            _cmdTimer.Stop();
            _cmdTimer.Dispose();
            _primeTab?.View.Dispose();
            _tiktokTab?.View.Dispose();
            _youtubeTab?.View.Dispose();
        }
        if (_memDc != IntPtr.Zero)
        {
            if (_oldBmp != IntPtr.Zero) SelectObject(_memDc, _oldBmp);
            if (_dibBmp != IntPtr.Zero) DeleteObject(_dibBmp);
            DeleteDC(_memDc);
            _memDc = IntPtr.Zero;
        }
        base.Dispose(disposing);
    }
}
