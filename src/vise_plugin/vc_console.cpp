#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <d3d11.h>
#include <dxgi.h>
#include <emmintrin.h>

#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include <vise.hpp>
#include <vise/game_ui.hpp>
#include <vise_game.hpp>

#include "../common/vc_ipc.h"

namespace {

// --- Verified Bink2Scarlett.dll 64-bit frame buffer structures ---
struct BinkPlane {
    void*    Buffer;       // +0x00
    int32_t  Allocate;     // +0x08
    uint32_t BufferPitch;  // +0x0C
};
static_assert(sizeof(BinkPlane) == 16, "BinkPlane size mismatch");

struct BinkFramePlaneSet {
    BinkPlane YPlane;      // +0x00
    BinkPlane cRPlane;     // +0x10 (V / red-diff)
    BinkPlane cBPlane;     // +0x20 (U / blue-diff)
    BinkPlane APlane;      // +0x30
    BinkPlane HPlane;      // +0x40
};
static_assert(sizeof(BinkFramePlaneSet) == 80, "BinkFramePlaneSet size mismatch");

struct BinkFrameBuffers {
    int32_t           TotalFrames;      // +0x00
    uint32_t          YABufferWidth;    // +0x04
    uint32_t          YABufferHeight;   // +0x08
    uint32_t          cRcBBufferWidth;  // +0x0C
    uint32_t          cRcBBufferHeight; // +0x10
    int32_t           FrameNum;         // +0x14
    BinkFramePlaneSet Frames[3];        // +0x18 (240 bytes)
};
static_assert(sizeof(BinkFrameBuffers) == 264, "BinkFrameBuffers size mismatch");

// Verified game_scarlett_master.exe IAT RVAs for Bink2Scarlett.dll
constexpr uint64_t kRvaBinkClose                = 0x67941c0ULL;
constexpr uint64_t kRvaBinkDoFrame              = 0x67941c8ULL;
constexpr uint64_t kRvaBinkDoFrameAsyncMulti    = 0x67941d0ULL;
constexpr uint64_t kRvaBinkDoFrameAsyncWait     = 0x67941d8ULL;
constexpr uint64_t kRvaBinkGoto                 = 0x6794200ULL;
constexpr uint64_t kRvaBinkNextFrame            = 0x6794208ULL;
constexpr uint64_t kRvaBinkOpenWithOptions      = 0x6794210ULL;
constexpr uint64_t kRvaBinkPause                = 0x6794218ULL;
constexpr uint64_t kRvaBinkRegisterFrameBuffers = 0x6794220ULL;
constexpr uint64_t kRvaBinkSetVolume            = 0x6794248ULL;
constexpr uint64_t kRvaBinkShouldSkip           = 0x6794258ULL;
constexpr uint64_t kRvaBinkWait                 = 0x6794268ULL;

typedef void    (*PFN_BinkClose)(void* bink);
typedef void    (*PFN_BinkDoFrame)(void* bink);
typedef int32_t (*PFN_BinkDoFrameAsyncMulti)(void* bink, uint32_t* bink_threads, int32_t thread_count);
typedef int32_t (*PFN_BinkDoFrameAsyncWait)(void* bink, int32_t us);
typedef void    (*PFN_BinkGoto)(void* bink, uint32_t frame, int32_t flags);
typedef void    (*PFN_BinkNextFrame)(void* bink);
typedef void*   (*PFN_BinkOpenWithOptions)(const char* name, const void* opts, uint32_t flags);
typedef int32_t (*PFN_BinkPause)(void* bink, int32_t pause);
typedef void    (*PFN_BinkRegisterFrameBuffers)(void* bink, BinkFrameBuffers* set);
typedef void    (*PFN_BinkSetVolume)(void* bink, uint32_t track_id, int32_t volume);
typedef int32_t (*PFN_BinkShouldSkip)(void* bink);
typedef int32_t (*PFN_BinkWait)(void* bink);

// Minimal XInput definitions (no <xinput.h> dependency)
constexpr WORD XBTN_DPAD_UP    = 0x0001;
constexpr WORD XBTN_DPAD_DOWN  = 0x0002;
constexpr WORD XBTN_DPAD_LEFT  = 0x0004;
constexpr WORD XBTN_DPAD_RIGHT = 0x0008;
constexpr WORD XBTN_START      = 0x0010;
constexpr WORD XBTN_BACK       = 0x0020;
constexpr WORD XBTN_LS         = 0x0040;
constexpr WORD XBTN_RS         = 0x0080;
constexpr WORD XBTN_LB         = 0x0100;
constexpr WORD XBTN_RB         = 0x0200;
constexpr WORD XBTN_A          = 0x1000;
constexpr WORD XBTN_B          = 0x2000;
constexpr WORD XBTN_X          = 0x4000;
constexpr WORD XBTN_Y          = 0x8000;

struct RawXInputGamepad {
    WORD wButtons;
    BYTE bLeftTrigger;
    BYTE bRightTrigger;
    SHORT sThumbLX;
    SHORT sThumbLY;
    SHORT sThumbRX;
    SHORT sThumbRY;
};

struct RawXInputState {
    DWORD dwPacketNumber;
    RawXInputGamepad Gamepad;
};

typedef DWORD   (WINAPI *PFN_XInputGetState)(DWORD, RawXInputState*);
typedef void    (*PFN_ViseCoreSetMenuOpen)(int32_t);
typedef void    (*PFN_ViseCoreSetInputCapture)(int32_t);
typedef void    (*PFN_ViseXInputSetSuppress)(uint16_t);
typedef void    (*PFN_ViseXInputSetCompatSuppress)(uint16_t);
typedef void    (*PFN_ViceHookBlockGameInput)(int32_t);
typedef int32_t (*PFN_ViseCoreGetGameUi)(vise_gameui_api_v1* out_table, uint32_t out_size);

// Common DirectInput scancodes
constexpr uint8_t DIK_ESC    = 0x01;
constexpr uint8_t DIK_RETURN = 0x1C;
constexpr uint8_t DIK_LCTRL  = 0x1D;
constexpr uint8_t DIK_LSHIFT = 0x2A;
constexpr uint8_t DIK_RSHIFT = 0x36;
constexpr uint8_t DIK_LALT   = 0x38;
constexpr uint8_t DIK_SPACE  = 0x39;
constexpr uint8_t DIK_BACK   = 0x0E;
constexpr uint8_t DIK_Q      = 0x10;
constexpr uint8_t DIK_W      = 0x11;
constexpr uint8_t DIK_E      = 0x12;
constexpr uint8_t DIK_R      = 0x13;
constexpr uint8_t DIK_A      = 0x1E;
constexpr uint8_t DIK_S      = 0x1F;
constexpr uint8_t DIK_D      = 0x20;
constexpr uint8_t DIK_F      = 0x21;
constexpr uint8_t DIK_H      = 0x23;
constexpr uint8_t DIK_C      = 0x2E;
constexpr uint8_t DIK_V      = 0x2F;
constexpr uint8_t DIK_UP     = 0xC8;
constexpr uint8_t DIK_LEFT   = 0xCB;
constexpr uint8_t DIK_RIGHT  = 0xCD;
constexpr uint8_t DIK_DOWN   = 0xD0;

struct GameEntry {
    std::string name;
    std::string subtitle;
    std::wstring exe;
    std::wstring args;
    std::string capture; // empty = legacy INI, otherwise dx8, dx11, window or game
    float r1 = 0.88f, g1 = 0.14f, b1 = 0.55f;
    float r2 = 0.06f, g2 = 0.68f, b2 = 0.85f;
};

struct Config {
    std::string language = "ru"; // "ru" or "en"
    std::wstring vc_exe = L"";
    std::vector<GameEntry> games;
    int active_game_idx = 0;
    int show_launcher_on_sit = 1; // 1 = interactive game picker on sit, 0 = instant auto-launch of active game
    float tv_x = 0.1750f;
    float tv_y = 0.1600f;
    float tv_w = 0.6600f;
    float tv_h = 0.6620f;
    int fullscreen = 0;
    int scanlines = 1;
    int keep_aspect = 0;
    int has_saved_spot = 0;
    float spot_radius = 2.6f;
    float spot_x = 0.0f, spot_y = 0.0f, spot_z = 0.0f;
    float cam_x = 0.0f, cam_y = 0.0f, cam_z = 0.0f;
    float cam_rx = 0.0f, cam_ry = 0.0f, cam_rz = 0.0f;
    float cam_fov = 50.0f;
    // Verified live coordinates of Jason's native console camera in GTA VI 1.0.2.1
    int has_console_cam = 1;
    float console_cam_x = -2352.6926f;
    float console_cam_y = -5526.1851f;
    float console_cam_z = 6.6310f;
    int auto_launch_on_console = 1;
    int bink_3d_mode = 1;
    int enable_2d_overlay = 0;
    int vc_fps_limit = 30;         // 20, 30, 45, 60, 999 (unlimited)
    int fast_bink_path = 1;        // Zero-decode fast path + 1:1 VC frame sync
    int tv_brightness = 100;       // 80..130%
    int tv_fps_stabilizer = 0;     // Optional GTA VI FPS cap ONLY while sitting at Jason's TV (0=OFF, 20, 25, 30)
    int block_native_tv_games = 1; // 1 = block GTA VI built-in console games (Street Trash / Time Jackers / Tenebrae Lux)
    int gamepad_direct_mode = 1;   // 1 = Native DirectInput/XInput gamepad passthrough, 0 = KBM emulation
    // Customizable mod keybinds (Win32 VK codes — conflict-free with VODKA & VISE!)
    uint32_t key_toggle_vc  = VK_HOME;  // 0: Open Game Picker / Start Game (Home = 36)
    uint32_t key_menu       = VK_F12;   // 1: Mod Settings Menu (F12 = 123)
    uint32_t key_mode_3d    = VK_NEXT;  // 2: Toggle 3D / 2D output (PgDn = 34)
    uint32_t key_stop_vc    = VK_END;   // 3: Force Stop Active Game (End = 35)
    uint32_t key_fullscreen = VK_PRIOR; // 4: Fullscreen / Exit Fullscreen (PgUp = 33)
};

// Plugin state
HMODULE g_self_mod = nullptr;
std::wstring g_ini_path;
Config g_cfg;

vise::Host g_host(nullptr);
vise_handle_t g_tick_handle{};
vise_handle_t g_hud_handle{};
vise_handle_t g_key_handle{};
bool g_has_natives = false;
bool g_has_hud = false;
bool g_has_key = false;

PFN_ViseCoreSetMenuOpen g_set_menu_open = nullptr;
PFN_ViseCoreSetInputCapture g_set_input_capture = nullptr;
PFN_ViseXInputSetSuppress g_set_suppress_mask = nullptr;
PFN_ViseXInputSetCompatSuppress g_set_compat_suppress_mask = nullptr;
PFN_ViceHookBlockGameInput g_vh_block_input = nullptr;
PFN_ViseCoreGetGameUi g_get_gameui = nullptr;
HMODULE g_sys_xinput = nullptr;
PFN_XInputGetState g_sys_xinput_get_state = nullptr;

// IPC & child process
HANDLE g_frame_map = nullptr;
HANDLE g_input_map = nullptr;
VcFrameShm* g_frame = nullptr;
VcInputShm* g_input = nullptr;
CRITICAL_SECTION g_proc_lock;
bool g_proc_lock_init = false;
HANDLE g_vc_job = nullptr;
HANDLE g_vc_proc = nullptr;
std::atomic<DWORD> g_vc_pid{0};
enum class CaptureRoute { Proxy, Desktop, Game };
std::atomic<CaptureRoute> g_capture_route{CaptureRoute::Proxy};
std::atomic<bool> g_vc_spawning{false};
std::atomic<bool> g_wincap_stop{false};
std::atomic<uintptr_t> g_wincap_generation{0};
std::atomic<bool> g_wincap_active{false};
std::atomic<HWND> g_wincap_hwnd{nullptr};

// Active modes
std::atomic<bool> g_console_active{false};
std::atomic<bool> g_console_dash_active{false};
std::atomic<bool> g_calib_active{false};
std::atomic<bool> g_launcher_active{false};
std::atomic<int>  g_launcher_sel{0};
std::atomic<int>  g_launcher_nav_delta{0};
std::atomic<bool> g_launcher_confirm_req{false};
std::atomic<bool> g_launcher_close_req{false};
std::atomic<bool> g_launcher_lclick{false};
std::atomic<int>  g_launch_game_req{-1};
std::atomic<int>  g_running_game_idx{-1};
std::atomic<bool> g_near_spot{false};
std::atomic<bool> g_fullscreen_now{false};
std::atomic<bool> g_bink_3d_enabled{true};
std::atomic<bool> g_toggle_console_req{false};
std::atomic<bool> g_toggle_calib_req{false};
std::atomic<bool> g_toggle_bink_req{false};
std::atomic<bool> g_stop_console_req{false};
std::atomic<bool> g_toggle_fs_req{false};
std::atomic<uint64_t> g_last_bink_inject_ms{0};
double g_launcher_pad_cd_s = 0.0;
double g_menu_pad_cd_s = 0.0;
double g_pad_fs_hold_s = 0.0;
double g_pad_menu_hold_s = 0.0;
double g_pad_pick_hold_s = 0.0;
std::atomic<bool> g_tv_native_guard_active{false};
// Smart TV-only GTA VI frame pacer (zero overhead when walking around Leonida!)
typedef UINT (WINAPI *PFN_TimeBeginEndPeriod)(UINT);
HMODULE g_winmm = nullptr;
PFN_TimeBeginEndPeriod g_time_begin_period = nullptr;
PFN_TimeBeginEndPeriod g_time_end_period = nullptr;
bool g_timer_1ms_active = false;
int64_t g_qpc_freq = 0;
int64_t g_last_tv_pace_qpc = 0;

// Bink2 IAT hook state
CRITICAL_SECTION g_bink_lock;
bool g_bink_lock_init = false;
uint64_t g_game_base = 0;
bool g_bink_hooks_installed = false;
int g_bink_hooks_count = 0;
std::atomic<bool> g_boot_198f_active{false};
std::atomic<bool> g_boot_198f_done{false};
std::atomic<uint64_t> g_boot_198f_start_ms{0};
double g_dash_elapsed_s = 0.0;

// 960x540 software framebuffer for rendering the Interactive Game Launcher DIRECTLY onto Jason's 3D TV!
constexpr uint32_t kTvUiW = 960u;
constexpr uint32_t kTvUiH = 540u;
std::vector<uint8_t> g_tv_ui_rgba;
std::atomic<int32_t> g_tv_ui_seq{0};
int g_tv_ui_last_sel = -99;
int g_tv_ui_last_run = -99;
int g_tv_ui_last_loading = -99;
int g_tv_ui_last_count = -1;
std::string g_tv_ui_last_keys;
CRITICAL_SECTION g_tv_ui_lock;
bool g_tv_ui_lock_init = false;
struct HudRect { float x, y, w, h; };
HudRect g_launcher_card_norm[8] = {}; // normalized 0..1 inside the 960x540 TV screen!

PFN_BinkClose                g_orig_BinkClose = nullptr;
PFN_BinkDoFrame              g_orig_BinkDoFrame = nullptr;
PFN_BinkDoFrameAsyncMulti    g_orig_BinkDoFrameAsyncMulti = nullptr;
PFN_BinkDoFrameAsyncWait     g_orig_BinkDoFrameAsyncWait = nullptr;
PFN_BinkGoto                 g_orig_BinkGoto = nullptr;
PFN_BinkNextFrame            g_orig_BinkNextFrame = nullptr;
PFN_BinkOpenWithOptions      g_orig_BinkOpenWithOptions = nullptr;
PFN_BinkPause                g_orig_BinkPause = nullptr;
PFN_BinkRegisterFrameBuffers g_orig_BinkRegisterFrameBuffers = nullptr;
PFN_BinkSetVolume            g_orig_BinkSetVolume = nullptr;
PFN_BinkShouldSkip           g_orig_BinkShouldSkip = nullptr;
PFN_BinkWait                 g_orig_BinkWait = nullptr;

std::atomic<void*>    g_tv_bink_ptr{nullptr};
std::atomic<BinkFrameBuffers*> g_tv_fb_ptr{nullptr};
std::atomic<uint32_t> g_capture_bink_tid{0};
std::atomic<uint32_t> g_boosted_bink_tid{0};
std::atomic<uint64_t> g_pause_probe_until_ms{0};
std::atomic<int32_t>  g_tv_last_injected_seq{-1};
std::atomic<int32_t>  g_tv_bink_seq{-1};
std::atomic<uint64_t> g_last_bink_decode_ms{0};
std::atomic<int>      g_fast_bink_enabled{1};
std::atomic<int>      g_keep_aspect_3d{0};
std::atomic<int>      g_tv_brightness_pct{100};
std::atomic<uint32_t> g_tv_inject_count{0};
std::atomic<uint32_t> g_tv_decode_count{0};
std::atomic<uint32_t> g_tv_direct_count{0};
std::atomic<uint32_t> g_tv_binkwait_count{0};
std::atomic<uint32_t> g_other_binkwait_count{0};
uint32_t g_gta_tick_count = 0;
int g_gta_fps_measured = 0;
int g_bw_fps_measured = 0;
int g_obw_fps_measured = 0;
int g_dec_fps_measured = 0;
int g_dir_fps_measured = 0;
uint32_t g_fps_last_bw_cnt = 0;
uint32_t g_fps_last_obw_cnt = 0;
uint32_t g_fps_last_dec_cnt = 0;
uint32_t g_fps_last_dir_cnt = 0;
std::atomic<int32_t>  g_perf_fn_before{-1};
std::atomic<int32_t>  g_perf_fn_after{-1};
std::atomic<int32_t>  g_perf_active_streams{0};
std::atomic<uint32_t> g_last_yuv_us{0};
int g_vc_fps_measured = 0;
int g_tv_fps_measured = 0;
uint32_t g_fps_last_vc_seq = 0;
uint32_t g_fps_last_tv_cnt = 0;
double g_fps_accum_s = 0.0;

// Interactive GUI Settings Menu state (customizable hotkey, default F7)
std::atomic<bool>  g_restart_vc_req{false};
std::atomic<int>   g_menu_sel{0};       // -1 = top Fullscreen button, 0..N-1 = list rows
std::atomic<int>   g_menu_tab{0};       // 0 = Main Settings, 1 = Keybinds
std::atomic<int>   g_rebind_slot{-1};   // -1 = idle, 0..4 = waiting for key press (in bind UI order)
std::atomic<uint32_t> g_rebind_captured_vk{0};
std::atomic<bool>  g_rebind_cancel{false};
std::atomic<uint64_t> g_rebind_cooldown_until_ms{0};
std::atomic<float> g_menu_mouse_nx{0.5f};
std::atomic<float> g_menu_mouse_ny{0.5f};
std::atomic<bool>  g_menu_mouse_valid{false};
std::atomic<bool>  g_menu_lclick{false};
std::atomic<int>   g_menu_nav_delta{0};  // -1 up, +1 down
std::atomic<int>   g_menu_adj_delta{0};  // -1 left, +1 right, 2 enter/activate
std::atomic<bool>  g_menu_close_req{false};
std::atomic<uint8_t> g_wnd_mb_down[3] = {};
std::atomic<uint64_t> g_mb_hold_until_ms[3] = {};
std::atomic<uint64_t> g_vk_hold_until_ms[256] = {};
std::atomic<bool>  g_pad_connected{false};
std::atomic<int>   g_active_keys_count{0};
std::atomic<uint64_t> g_hotkey_last_ms[5] = {}; // 0:ToggleVC, 1:Menu, 2:Mode3D, 3:StopVC, 4:Fullscreen
std::atomic<uint32_t> g_bind_vk[5] = { VK_HOME, VK_F12, VK_NEXT, VK_END, VK_PRIOR };
std::atomic<uint64_t> g_menu_last_click_ms{0};
std::atomic<bool>     g_menu_raw_mode{false};
std::atomic<uint64_t> g_menu_last_raw_ms{0};
POINT g_last_polled_cursor{ -99999, -99999 };
float g_last_hover_mx = -1.0f;
float g_last_hover_my = -1.0f;
uint8_t g_prev_lbtn_down = 0;
uint64_t g_ini_last_mtime = 0;
double g_ini_watch_accum_s = 0.0;
// GTA VI styled bottom-right interactive HUD prompt buttons (0: Fullscreen/Exit, 1: Close VC)
std::atomic<float> g_hud_mouse_nx{0.5f};
std::atomic<float> g_hud_mouse_ny{0.5f};
std::atomic<int>   g_hud_btn_hovered{-1}; // -1 = none, 0 = Fullscreen/Exit, 1 = Close VC
HudRect g_hud_btn_rect[2] = {};
HudRect g_launcher_card_rect[8] = {};
int     g_launcher_card_count = 0;
HudRect g_launcher_settings_btn_rect = {};
float g_menu_panel_x = 0.0f;
float g_menu_panel_y = 0.0f;
float g_menu_panel_w = 480.0f;
float g_menu_fs_btn_y = 0.0f;
float g_menu_fs_btn_h = 38.0f;
float g_menu_tab_y    = 0.0f;
float g_menu_tab_h    = 30.0f;
float g_menu_row_y0   = 0.0f;
float g_menu_row_h    = 28.0f;
float g_last_vw       = 1920.0f;
float g_last_vh       = 1080.0f;
constexpr int kMainMenuItemCount = 16;
constexpr int kBindMenuItemCount = 7;

// Order of actions shown in the Keybinds tab (maps row 0..4 -> bind index 0..4)
constexpr int kBindRowToSlot[5] = { 4, 1, 0, 3, 2 }; // Fullscreen, Menu, ToggleVC, StopVC, Mode3D

void sync_bind_atomics() {
    g_bind_vk[0].store(g_cfg.key_toggle_vc,  std::memory_order_relaxed);
    g_bind_vk[1].store(g_cfg.key_menu,       std::memory_order_relaxed);
    g_bind_vk[2].store(g_cfg.key_mode_3d,    std::memory_order_relaxed);
    g_bind_vk[3].store(g_cfg.key_stop_vc,    std::memory_order_relaxed);
    g_bind_vk[4].store(g_cfg.key_fullscreen, std::memory_order_relaxed);
}

int find_hotkey_slot(uint32_t vk) {
    if (vk < 8 || vk >= 256) return -1;
    for (int i = 0; i < 5; ++i) {
        if (g_bind_vk[i].load(std::memory_order_relaxed) == vk) return i;
    }
    return -1;
}

std::string vk_to_name(uint32_t vk) {
    if (vk >= VK_F1 && vk <= VK_F12) {
        char buf[16];
        snprintf(buf, sizeof(buf), "F%u", vk - VK_F1 + 1u);
        return buf;
    }
    if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) {
        return std::string(1, static_cast<char>(vk));
    }
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) {
        char buf[16];
        snprintf(buf, sizeof(buf), "Num%u", vk - VK_NUMPAD0);
        return buf;
    }
    switch (vk) {
        case VK_TAB:        return "Tab";
        case VK_RETURN:     return "Enter";
        case VK_SPACE:      return "Space";
        case VK_BACK:       return "Backspace";
        case VK_INSERT:     return "Ins";
        case VK_DELETE:     return "Del";
        case VK_HOME:       return "Home";
        case VK_END:        return "End";
        case VK_PRIOR:      return "PgUp";
        case VK_NEXT:       return "PgDn";
        case VK_PAUSE:      return "Pause";
        case VK_SCROLL:     return "ScrLk";
        case VK_CAPITAL:    return "Caps";
        case VK_OEM_3:      return "~";
        case VK_OEM_MINUS:  return "-";
        case VK_OEM_PLUS:   return "=";
        case VK_OEM_4:      return "[";
        case VK_OEM_6:      return "]";
        case VK_OEM_5:      return "\\";
        case VK_OEM_1:      return ";";
        case VK_OEM_7:      return "'";
        case VK_OEM_COMMA:  return ",";
        case VK_OEM_PERIOD: return ".";
        case VK_OEM_2:      return "/";
        case VK_MULTIPLY:   return "Num*";
        case VK_ADD:        return "Num+";
        case VK_SUBTRACT:   return "Num-";
        case VK_DECIMAL:    return "Num.";
        case VK_DIVIDE:     return "Num/";
        case VK_LSHIFT: case VK_RSHIFT: case VK_SHIFT: return "Shift";
        case VK_LCONTROL: case VK_RCONTROL: case VK_CONTROL: return "Ctrl";
        case VK_LMENU: case VK_RMENU: case VK_MENU: return "Alt";
        default: {
            char buf[16];
            snprintf(buf, sizeof(buf), "0x%02X", vk & 0xFFu);
            return buf;
        }
    }
}

void trigger_hotkey_slot(int idx) {
    if (idx < 0 || idx >= 5) return;
    if (g_rebind_slot.load(std::memory_order_relaxed) >= 0) return;

    uint64_t now = GetTickCount64();
    if (now < g_rebind_cooldown_until_ms.load(std::memory_order_relaxed)) return;

    uint64_t prev = g_hotkey_last_ms[idx].load(std::memory_order_relaxed);
    if (now - prev < 300ULL) return; // 300ms debounce prevents on_key + wndproc + GetAsyncKeyState double-toggle!
    if (!g_hotkey_last_ms[idx].compare_exchange_strong(prev, now)) return;

    if (idx == 0) g_toggle_console_req.store(true);
    else if (idx == 1) g_toggle_calib_req.store(true);
    else if (idx == 2) g_toggle_bink_req.store(true);
    else if (idx == 3) g_stop_console_req.store(true);
    else if (idx == 4) g_toggle_fs_req.store(true);
}

void trigger_hotkey(uint32_t vk) {
    int idx = find_hotkey_slot(vk);
    if (idx >= 0) trigger_hotkey_slot(idx);
}

struct BinkEntry {
    void* bink;
    BinkFrameBuffers* fb;
    char name[128];
    uint32_t mov_frames;
    int32_t last_vc_seq;
    uint8_t valid_slots_mask;
    bool dirty_after_decode;
    bool fast_decoded;
    bool logged_inject;
    bool logged_vol;
    int32_t last_fn_before;
    int32_t last_fn_after;
};
BinkEntry g_binks[32] = {};
std::atomic<uint32_t> g_last_inject_us{0};
double g_perf_log_accum_s = 0.0;
double g_vol_probe_cooldown_s = 0.0;

// Double-buffered background SSE2 YUV420p pipeline (zero RGB->YUV CPU time on GTA VI Bink threads!)
struct YuvPlaneBuf {
    int32_t seq = -1;
    uint32_t w = 0;
    uint32_t h = 0;
    int bright = -1;
    std::vector<uint8_t> y;
    std::vector<uint8_t> cr;
    std::vector<uint8_t> cb;
};
YuvPlaneBuf g_yuv_buf[2];
SRWLOCK g_yuv_slot_lock[2] = { SRWLOCK_INIT, SRWLOCK_INIT };
std::atomic<int> g_yuv_active_idx{0};
std::atomic<bool> g_yuv_worker_stop{false};
HANDLE g_yuv_worker_thread = nullptr;

uint32_t g_lut_src_w = 0;
uint32_t g_lut_y_w = 0;
uint32_t g_lut_c_w = 0;
int g_lut_aspect = -1;
uint32_t g_y_dst_x0 = 0, g_y_dst_w = 0;
uint32_t g_c_dst_x0 = 0, g_c_dst_w = 0;
uint32_t g_sx_y[4096];
uint32_t g_sx_c[4096];
alignas(16) uint8_t g_row_y[4096];
alignas(16) uint8_t g_row_cr[4096];
alignas(16) uint8_t g_row_cb[4096];

// Verified Jason's 3D TV prop in GTA VI 1.0.2.1 (discovered live via raycast)
constexpr uint64_t kJasonTvModel  = 0x5E8929157760868EULL;
constexpr uint32_t kJasonTvRtHash = 0xA928F050u;
constexpr float    kJasonTvPosX   = -2352.89f;
constexpr float    kJasonTvPosY   = -5525.07f;
constexpr float    kJasonTvPosZ   =  6.63f;

// Active 3D TV Bink native handle & TV entity discovery
int32_t g_active_bink_handle = -1;
double g_bink_probe_cooldown_s = 0.0;
double g_bink_loop_reset_s = 0.0;
bool g_logged_rt_draw = false;
vise::NativeHandle g_tv_entity{};
uint64_t g_tv_model = 0;
uint32_t g_tv_rt_hash = 0;
int32_t g_tv_rt_id = -1;
int32_t g_tv_attached_handle = -1;
bool g_tv_probe_logged = false;
double g_tv_probe_cooldown_s = 0.0;
double g_tv_update_cooldown_s = 0.0;
int g_vc_retry_count = 0;
double g_vc_spawn_wait_s = 0.0;

// Camera & player freeze state
int32_t g_script_cam = 0;
vise::NativeHandle g_frozen_ped{};
bool g_ped_frozen = false;
bool g_using_native_console_cam = false;
bool g_console_auto_suppressed = false;
bool g_prev_dash_active = false;
bool g_live_tv_pose_valid = false;
vise::Vec3 g_live_tv_pos{};
vise::Vec3 g_live_tv_rot{};
float g_live_tv_fov = 50.0f;

// Game window subclassing for clean input suppression & mouse capture
HWND g_game_hwnd = nullptr;
WNDPROC g_orig_game_wndproc = nullptr;
bool g_game_wndproc_unicode = false;
bool g_raw_input_registered = false;
int32_t g_last_mouse_x = 0;
int32_t g_last_mouse_y = 0;
bool g_have_last_mouse = false;
std::atomic<uint8_t> g_wnd_vk_down[256] = {};

// Render-thread canvas state (2D fallback)
uint32_t g_canvas_id = 0;
uint32_t g_canvas_w = 0;
uint32_t g_canvas_h = 0;
int32_t g_last_drawn_seq = -1;
std::vector<uint8_t> g_pixel_copy;

// Timers & input edge tracking
uint8_t g_prev_vk[256] = {};
double g_lb_back_hold_s = 0.0;
double g_anim_time_s = 0.0;
double g_session_elapsed_s = 0.0;
double g_calib_notice_s = 0.0;
double g_mode_toast_s = 0.0;
std::string g_mode_toast_text;
std::string g_calib_notice_text;

// --- String / path helpers ---
std::string wide_to_utf8(const std::wstring& w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string s(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), s.data(), len, nullptr, nullptr);
    return s;
}

std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring w(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), len);
    return w;
}

std::string trim(std::string_view sv) {
    size_t a = 0;
    while (a < sv.size() && (sv[a] == ' ' || sv[a] == '\t' || sv[a] == '\r' || sv[a] == '\n')) ++a;
    size_t b = sv.size();
    while (b > a && (sv[b - 1] == ' ' || sv[b - 1] == '\t' || sv[b - 1] == '\r' || sv[b - 1] == '\n')) --b;
    return std::string(sv.substr(a, b - a));
}

void log_info(std::string_view msg) {
    if (g_host) g_host.log(VISE_LOG_INFO, msg);
}

void log_warn(std::string_view msg) {
    if (g_host) g_host.log(VISE_LOG_WARN, msg);
}

std::wstring get_self_dir() {
    wchar_t buf[MAX_PATH] = {};
    if (!g_self_mod) return L".";
    DWORD n = GetModuleFileNameW(g_self_mod, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return L".";
    std::wstring p(buf, n);
    size_t slash = p.find_last_of(L"\\/");
    return (slash != std::wstring::npos) ? p.substr(0, slash) : L".";
}

std::wstring parent_dir(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    return (slash != std::wstring::npos) ? path.substr(0, slash) : L".";
}

void ensure_default_games() {
    if (g_cfg.games.empty()) {
        GameEntry vc{};
        vc.name = "GTA: Vice City";
        vc.subtitle = "DirectX 8  •  Configure via Launcher";
        vc.exe = g_cfg.vc_exe;
        vc.args = L"";
        vc.r1 = 0.90f; vc.g1 = 0.14f; vc.b1 = 0.56f;
        vc.r2 = 0.06f; vc.g2 = 0.68f; vc.b2 = 0.88f;
        g_cfg.games.push_back(vc);
    }
    if (g_cfg.active_game_idx < 0 || g_cfg.active_game_idx >= static_cast<int>(g_cfg.games.size())) {
        g_cfg.active_game_idx = 0;
    }
}

bool is_en() {
    return g_cfg.language == "en" || g_cfg.language == "EN";
}

const char* tr(const char* ru, const char* en) {
    return is_en() ? en : ru;
}

const wchar_t* trw(const wchar_t* ru, const wchar_t* en) {
    return is_en() ? en : ru;
}

const GameEntry& get_active_game() {
    ensure_default_games();
    int idx = g_cfg.active_game_idx;
    if (idx < 0 || idx >= static_cast<int>(g_cfg.games.size())) idx = 0;
    return g_cfg.games[static_cast<size_t>(idx)];
}

uint64_t get_file_mtime(const std::wstring& path) {
    if (path.empty()) return 0;
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) return 0;
    return (static_cast<uint64_t>(fad.ftLastWriteTime.dwHighDateTime) << 32) |
           static_cast<uint64_t>(fad.ftLastWriteTime.dwLowDateTime);
}

void save_config() {
    if (g_ini_path.empty()) return;
    ensure_default_games();
    FILE* f = _wfopen(g_ini_path.c_str(), L"wb");
    if (!f) return;
    std::string exe_u8 = wide_to_utf8(g_cfg.vc_exe);
    fprintf(f, "[vc_console]\n");
    fprintf(f, "language = %s\n", is_en() ? "en" : "ru");
    fprintf(f, "vc_exe = %s\n", exe_u8.c_str());
    fprintf(f, "active_game_idx = %d\n", g_cfg.active_game_idx);
    fprintf(f, "show_launcher_on_sit = %d\n", g_cfg.show_launcher_on_sit);
    fprintf(f, "game_count = %d\n", static_cast<int>(g_cfg.games.size()));
    for (size_t i = 0; i < g_cfg.games.size() && i < 8; ++i) {
        fprintf(f, "game%zu_name = %s\n", i, g_cfg.games[i].name.c_str());
        fprintf(f, "game%zu_sub = %s\n", i, g_cfg.games[i].subtitle.c_str());
        fprintf(f, "game%zu_exe = %s\n", i, wide_to_utf8(g_cfg.games[i].exe).c_str());
        fprintf(f, "game%zu_args = %s\n", i, wide_to_utf8(g_cfg.games[i].args).c_str());
        if (!g_cfg.games[i].capture.empty())
            fprintf(f, "game%zu_capture = %s\n", i, g_cfg.games[i].capture.c_str());
    }
    fprintf(f, "tv_x = %.4f\n", g_cfg.tv_x);
    fprintf(f, "tv_y = %.4f\n", g_cfg.tv_y);
    fprintf(f, "tv_w = %.4f\n", g_cfg.tv_w);
    fprintf(f, "tv_h = %.4f\n", g_cfg.tv_h);
    fprintf(f, "fullscreen = %d\n", g_cfg.fullscreen);
    fprintf(f, "scanlines = %d\n", g_cfg.scanlines);
    fprintf(f, "keep_aspect = %d\n", g_cfg.keep_aspect);
    fprintf(f, "has_saved_spot = %d\n", g_cfg.has_saved_spot);
    fprintf(f, "spot_radius = %.3f\n", g_cfg.spot_radius);
    fprintf(f, "spot_x = %.4f\n", g_cfg.spot_x);
    fprintf(f, "spot_y = %.4f\n", g_cfg.spot_y);
    fprintf(f, "spot_z = %.4f\n", g_cfg.spot_z);
    fprintf(f, "cam_x = %.4f\n", g_cfg.cam_x);
    fprintf(f, "cam_y = %.4f\n", g_cfg.cam_y);
    fprintf(f, "cam_z = %.4f\n", g_cfg.cam_z);
    fprintf(f, "cam_rx = %.5f\n", g_cfg.cam_rx);
    fprintf(f, "cam_ry = %.5f\n", g_cfg.cam_ry);
    fprintf(f, "cam_rz = %.5f\n", g_cfg.cam_rz);
    fprintf(f, "cam_fov = %.3f\n", g_cfg.cam_fov);
    fprintf(f, "has_console_cam = %d\n", g_cfg.has_console_cam);
    fprintf(f, "console_cam_x = %.4f\n", g_cfg.console_cam_x);
    fprintf(f, "console_cam_y = %.4f\n", g_cfg.console_cam_y);
    fprintf(f, "console_cam_z = %.4f\n", g_cfg.console_cam_z);
    fprintf(f, "auto_launch_on_console = %d\n", g_cfg.auto_launch_on_console);
    fprintf(f, "bink_3d_mode = %d\n", g_cfg.bink_3d_mode);
    fprintf(f, "enable_2d_overlay = %d\n", g_cfg.enable_2d_overlay);
    fprintf(f, "vc_fps_limit = %d\n", g_cfg.vc_fps_limit);
    fprintf(f, "fast_bink_path = %d\n", g_cfg.fast_bink_path);
    fprintf(f, "tv_brightness = %d\n", g_cfg.tv_brightness);
    fprintf(f, "tv_fps_stabilizer = %d\n", g_cfg.tv_fps_stabilizer);
    fprintf(f, "block_native_tv_games = %d\n", g_cfg.block_native_tv_games);
    fprintf(f, "gamepad_direct_mode = %d\n", g_cfg.gamepad_direct_mode);
    fprintf(f, "key_toggle_vc = %u\n", g_cfg.key_toggle_vc);
    fprintf(f, "key_menu = %u\n", g_cfg.key_menu);
    fprintf(f, "key_mode_3d = %u\n", g_cfg.key_mode_3d);
    fprintf(f, "key_stop_vc = %u\n", g_cfg.key_stop_vc);
    fprintf(f, "key_fullscreen = %u\n", g_cfg.key_fullscreen);
    fclose(f);
    g_ini_last_mtime = get_file_mtime(g_ini_path);
}

void load_config() {
    g_ini_path = get_self_dir() + L"\\vc_console.ini";
    FILE* f = _wfopen(g_ini_path.c_str(), L"rb");
    if (!f) {
        ensure_default_games();
        save_config();
        return;
    }
    GameEntry parsed[8] = {};
    bool parsed_used[8] = {};
    char line[1024];
    while (fgets(line, sizeof(line), f)) {
        std::string s = trim(line);
        if (s.empty() || s[0] == '#' || s[0] == ';' || s[0] == '[') continue;
        size_t eq = s.find('=');
        if (eq == std::string::npos) continue;
        std::string k = trim(std::string_view(s).substr(0, eq));
        std::string v = trim(std::string_view(s).substr(eq + 1));
        if (k == "language" && !v.empty()) g_cfg.language = (v == "en" || v == "EN") ? "en" : "ru";
        else if (k == "vc_exe" && !v.empty()) g_cfg.vc_exe = utf8_to_wide(v);
        else if (k == "active_game_idx") g_cfg.active_game_idx = std::atoi(v.c_str());
        else if (k == "show_launcher_on_sit") g_cfg.show_launcher_on_sit = std::atoi(v.c_str()) ? 1 : 0;
        else if (k.size() >= 6 && k.compare(0, 4, "game") == 0 && k[4] >= '0' && k[4] <= '7' && k[5] == '_') {
            int gi = k[4] - '0';
            std::string field = k.substr(6);
            parsed_used[gi] = true;
            if (field == "name") parsed[gi].name = v;
            else if (field == "sub") parsed[gi].subtitle = v;
            else if (field == "exe") parsed[gi].exe = utf8_to_wide(v);
            else if (field == "args") parsed[gi].args = utf8_to_wide(v);
            else if (field == "capture" && (v == "dx8" || v == "dx11" || v == "window" || v == "game"))
                parsed[gi].capture = v;
        }
        else if (k == "tv_x") g_cfg.tv_x = std::strtof(v.c_str(), nullptr);
        else if (k == "tv_y") g_cfg.tv_y = std::strtof(v.c_str(), nullptr);
        else if (k == "tv_w") g_cfg.tv_w = std::strtof(v.c_str(), nullptr);
        else if (k == "tv_h") g_cfg.tv_h = std::strtof(v.c_str(), nullptr);
        else if (k == "fullscreen") g_cfg.fullscreen = std::atoi(v.c_str()) ? 1 : 0;
        else if (k == "scanlines") g_cfg.scanlines = std::atoi(v.c_str()) ? 1 : 0;
        else if (k == "keep_aspect") g_cfg.keep_aspect = std::atoi(v.c_str()) ? 1 : 0;
        else if (k == "has_saved_spot") g_cfg.has_saved_spot = std::atoi(v.c_str()) ? 1 : 0;
        else if (k == "spot_radius") g_cfg.spot_radius = std::strtof(v.c_str(), nullptr);
        else if (k == "spot_x") g_cfg.spot_x = std::strtof(v.c_str(), nullptr);
        else if (k == "spot_y") g_cfg.spot_y = std::strtof(v.c_str(), nullptr);
        else if (k == "spot_z") g_cfg.spot_z = std::strtof(v.c_str(), nullptr);
        else if (k == "cam_x") g_cfg.cam_x = std::strtof(v.c_str(), nullptr);
        else if (k == "cam_y") g_cfg.cam_y = std::strtof(v.c_str(), nullptr);
        else if (k == "cam_z") g_cfg.cam_z = std::strtof(v.c_str(), nullptr);
        else if (k == "cam_rx") g_cfg.cam_rx = std::strtof(v.c_str(), nullptr);
        else if (k == "cam_ry") g_cfg.cam_ry = std::strtof(v.c_str(), nullptr);
        else if (k == "cam_rz") g_cfg.cam_rz = std::strtof(v.c_str(), nullptr);
        else if (k == "cam_fov") g_cfg.cam_fov = std::strtof(v.c_str(), nullptr);
        else if (k == "has_console_cam") g_cfg.has_console_cam = std::atoi(v.c_str()) ? 1 : 0;
        else if (k == "console_cam_x") g_cfg.console_cam_x = std::strtof(v.c_str(), nullptr);
        else if (k == "console_cam_y") g_cfg.console_cam_y = std::strtof(v.c_str(), nullptr);
        else if (k == "console_cam_z") g_cfg.console_cam_z = std::strtof(v.c_str(), nullptr);
        else if (k == "auto_launch_on_console") g_cfg.auto_launch_on_console = std::atoi(v.c_str()) ? 1 : 0;
        else if (k == "bink_3d_mode") g_cfg.bink_3d_mode = std::atoi(v.c_str()) ? 1 : 0;
        else if (k == "enable_2d_overlay") g_cfg.enable_2d_overlay = std::atoi(v.c_str()) ? 1 : 0;
        else if (k == "vc_fps_limit") g_cfg.vc_fps_limit = std::atoi(v.c_str());
        else if (k == "fast_bink_path") g_cfg.fast_bink_path = std::atoi(v.c_str()) ? 1 : 0;
        else if (k == "tv_brightness") g_cfg.tv_brightness = std::atoi(v.c_str());
        else if (k == "tv_fps_stabilizer") g_cfg.tv_fps_stabilizer = std::atoi(v.c_str());
        else if (k == "block_native_tv_games") g_cfg.block_native_tv_games = std::atoi(v.c_str()) ? 1 : 0;
        else if (k == "gamepad_direct_mode") g_cfg.gamepad_direct_mode = std::atoi(v.c_str()) ? 1 : 0;
        else if (k == "key_toggle_vc")  { int kv = std::atoi(v.c_str()); if (kv >= 8 && kv < 256) g_cfg.key_toggle_vc  = static_cast<uint32_t>(kv); }
        else if (k == "key_menu")       { int kv = std::atoi(v.c_str()); if (kv >= 8 && kv < 256) g_cfg.key_menu       = static_cast<uint32_t>(kv); }
        else if (k == "key_mode_3d")    { int kv = std::atoi(v.c_str()); if (kv >= 8 && kv < 256) g_cfg.key_mode_3d    = static_cast<uint32_t>(kv); }
        else if (k == "key_stop_vc")    { int kv = std::atoi(v.c_str()); if (kv >= 8 && kv < 256) g_cfg.key_stop_vc    = static_cast<uint32_t>(kv); }
        else if (k == "key_fullscreen") { int kv = std::atoi(v.c_str()); if (kv >= 8 && kv < 256) g_cfg.key_fullscreen = static_cast<uint32_t>(kv); }
    }
    fclose(f);
    g_cfg.games.clear();
    static constexpr float kPalettes[4][6] = {
        { 0.90f, 0.14f, 0.56f, 0.06f, 0.68f, 0.88f }, // Vice City pink -> cyan
        { 0.09f, 0.42f, 0.34f, 0.85f, 0.68f, 0.34f }, // Glassroot emerald -> gold
        { 0.18f, 0.32f, 0.86f, 0.58f, 0.16f, 0.88f }, // Cobalt -> violet
        { 0.88f, 0.32f, 0.14f, 0.92f, 0.72f, 0.18f }, // Ember -> amber
    };
    for (int i = 0; i < 8; ++i) {
        if (parsed_used[i] && !parsed[i].exe.empty()) {
            if (parsed[i].name.empty()) parsed[i].name = "Game " + std::to_string(i + 1);
            const auto& pal = kPalettes[g_cfg.games.size() % 4];
            parsed[i].r1 = pal[0]; parsed[i].g1 = pal[1]; parsed[i].b1 = pal[2];
            parsed[i].r2 = pal[3]; parsed[i].g2 = pal[4]; parsed[i].b2 = pal[5];
            g_cfg.games.push_back(parsed[i]);
        }
    }
    ensure_default_games();
    if (g_cfg.vc_fps_limit != 20 && g_cfg.vc_fps_limit != 30 && g_cfg.vc_fps_limit != 45 &&
        g_cfg.vc_fps_limit != 60 && g_cfg.vc_fps_limit != 999) {
        g_cfg.vc_fps_limit = 30;
    }
    if (g_cfg.tv_brightness < 80) g_cfg.tv_brightness = 80;
    if (g_cfg.tv_brightness > 130) g_cfg.tv_brightness = 130;
    if (g_cfg.tv_fps_stabilizer != 0 && g_cfg.tv_fps_stabilizer != 20 &&
        g_cfg.tv_fps_stabilizer != 25 && g_cfg.tv_fps_stabilizer != 30) {
        g_cfg.tv_fps_stabilizer = 0;
    }
    g_fullscreen_now.store(false);
    g_bink_3d_enabled.store(g_cfg.bink_3d_mode != 0);
    g_fast_bink_enabled.store(g_cfg.fast_bink_path);
    g_keep_aspect_3d.store(g_cfg.keep_aspect);
    g_tv_brightness_pct.store(g_cfg.tv_brightness);
    g_launcher_sel.store(g_cfg.active_game_idx);
    sync_bind_atomics();
    g_ini_last_mtime = get_file_mtime(g_ini_path);
}

void reload_live_prefs_from_ini() {
    if (g_ini_path.empty()) return;
    FILE* f = _wfopen(g_ini_path.c_str(), L"rb");
    if (!f) return;
    char line[1024];
    bool lang_changed = false;
    while (fgets(line, sizeof(line), f)) {
        std::string s = trim(line);
        if (s.empty() || s[0] == '#' || s[0] == ';' || s[0] == '[') continue;
        size_t eq = s.find('=');
        if (eq == std::string::npos) continue;
        std::string k = trim(std::string_view(s).substr(0, eq));
        std::string v = trim(std::string_view(s).substr(eq + 1));
        if (k == "language" && !v.empty()) {
            std::string nl = (v == "en" || v == "EN") ? "en" : "ru";
            if (nl != g_cfg.language) { g_cfg.language = nl; lang_changed = true; }
        }
        else if (k == "tv_fps_stabilizer") {
            int fv = std::atoi(v.c_str());
            if (fv == 0 || fv == 20 || fv == 25 || fv == 30) g_cfg.tv_fps_stabilizer = fv;
        }
        else if (k == "block_native_tv_games") g_cfg.block_native_tv_games = std::atoi(v.c_str()) ? 1 : 0;
        else if (k == "gamepad_direct_mode") g_cfg.gamepad_direct_mode = std::atoi(v.c_str()) ? 1 : 0;
        else if (k == "key_toggle_vc")  { int kv = std::atoi(v.c_str()); if (kv >= 8 && kv < 256) g_cfg.key_toggle_vc  = static_cast<uint32_t>(kv); }
        else if (k == "key_menu")       { int kv = std::atoi(v.c_str()); if (kv >= 8 && kv < 256) g_cfg.key_menu       = static_cast<uint32_t>(kv); }
        else if (k == "key_mode_3d")    { int kv = std::atoi(v.c_str()); if (kv >= 8 && kv < 256) g_cfg.key_mode_3d    = static_cast<uint32_t>(kv); }
        else if (k == "key_stop_vc")    { int kv = std::atoi(v.c_str()); if (kv >= 8 && kv < 256) g_cfg.key_stop_vc    = static_cast<uint32_t>(kv); }
        else if (k == "key_fullscreen") { int kv = std::atoi(v.c_str()); if (kv >= 8 && kv < 256) g_cfg.key_fullscreen = static_cast<uint32_t>(kv); }
    }
    fclose(f);
    sync_bind_atomics();
    g_ini_last_mtime = get_file_mtime(g_ini_path);
    if (lang_changed) {
        g_tv_ui_last_keys.clear(); // force 3D TV launcher UI re-render in new language
    }
}

void resolve_optional_exports() {
    if (HMODULE core = GetModuleHandleA("vise_core.dll")) {
        g_set_menu_open = reinterpret_cast<PFN_ViseCoreSetMenuOpen>(GetProcAddress(core, "vise_core_set_menu_open"));
        g_set_input_capture = reinterpret_cast<PFN_ViseCoreSetInputCapture>(GetProcAddress(core, "vise_core_set_input_capture"));
        g_get_gameui = reinterpret_cast<PFN_ViseCoreGetGameUi>(GetProcAddress(core, "vise_core_get_gameui_api"));
    }
    if (HMODULE xi = GetModuleHandleA("xinput1_4.dll")) {
        g_set_suppress_mask = reinterpret_cast<PFN_ViseXInputSetSuppress>(GetProcAddress(xi, "vise_xinput_set_suppress_mask"));
        g_set_compat_suppress_mask = reinterpret_cast<PFN_ViseXInputSetCompatSuppress>(GetProcAddress(xi, "vise_xinput_set_compat_suppress_mask"));
    }
    if (HMODULE vh = GetModuleHandleA("ViceHook.dll")) {
        g_vh_block_input = reinterpret_cast<PFN_ViceHookBlockGameInput>(GetProcAddress(vh, "blockGameInput"));
    }
    if (!g_sys_xinput) {
        wchar_t sysdir[MAX_PATH] = {};
        UINT n = GetSystemDirectoryW(sysdir, MAX_PATH);
        if (n > 0 && n < MAX_PATH - 20) {
            wcscat(sysdir, L"\\xinput1_4.dll");
            g_sys_xinput = LoadLibraryW(sysdir);
            if (g_sys_xinput) {
                g_sys_xinput_get_state = reinterpret_cast<PFN_XInputGetState>(GetProcAddress(g_sys_xinput, "XInputGetState"));
            }
        }
    }
    if (!g_winmm) {
        g_winmm = LoadLibraryW(L"winmm.dll");
        if (g_winmm) {
            g_time_begin_period = reinterpret_cast<PFN_TimeBeginEndPeriod>(GetProcAddress(g_winmm, "timeBeginPeriod"));
            g_time_end_period = reinterpret_cast<PFN_TimeBeginEndPeriod>(GetProcAddress(g_winmm, "timeEndPeriod"));
        }
    }
    if (g_qpc_freq == 0) {
        LARGE_INTEGER f{};
        if (QueryPerformanceFrequency(&f)) g_qpc_freq = f.QuadPart;
    }
}

void set_tv_timer_resolution(bool enable) {
    if (enable && !g_timer_1ms_active) {
        if (g_time_begin_period) g_time_begin_period(1);
        g_timer_1ms_active = true;
    } else if (!enable && g_timer_1ms_active) {
        if (g_time_end_period) g_time_end_period(1);
        g_timer_1ms_active = false;
    }
}

// --- Safe memory readability check ---
bool is_readable_ptr(const void* p) {
    if (!p || reinterpret_cast<uintptr_t>(p) < 0x10000ULL) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(p, &mbi, sizeof(mbi)) == 0) return false;
    if (mbi.State != MEM_COMMIT) return false;
    DWORD prot = mbi.Protect & 0xFF;
    return prot == PAGE_READONLY || prot == PAGE_READWRITE || prot == PAGE_WRITECOPY ||
           prot == PAGE_EXECUTE_READ || prot == PAGE_EXECUTE_READWRITE || prot == PAGE_EXECUTE_WRITECOPY;
}

bool is_writable_ptr(const void* p) {
    if (!p || reinterpret_cast<uintptr_t>(p) < 0x10000ULL) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(p, &mbi, sizeof(mbi)) == 0) return false;
    if (mbi.State != MEM_COMMIT) return false;
    DWORD prot = mbi.Protect & 0xFF;
    return prot == PAGE_READWRITE || prot == PAGE_WRITECOPY || prot == PAGE_EXECUTE_READWRITE || prot == PAGE_EXECUTE_WRITECOPY;
}

// --- Bink2Scarlett 3D TV Texture Injection ---
BinkEntry* find_bink(void* bink) {
    for (auto& e : g_binks) {
        if (e.bink == bink) return &e;
    }
    return nullptr;
}

BinkEntry* get_or_add_bink(void* bink) {
    if (!bink) return nullptr;
    if (BinkEntry* existing = find_bink(bink)) return existing;
    for (auto& e : g_binks) {
        if (!e.bink) {
            memset(&e, 0, sizeof(e));
            e.bink = bink;
            e.last_vc_seq = -1;
            return &e;
        }
    }
    return nullptr;
}

inline uint8_t clamp_u8(int32_t v) {
    if (v < 0) return 0;
    if (v > 255) return 255;
    return static_cast<uint8_t>(v);
}

// Non-temporal streaming copy straight to Write-Combined GPU/D3D12 upload heap (zero L1/L2/L3 cache pollution!)
inline void stream_copy_row(uint8_t* dst, const uint8_t* src_aligned16, uint32_t len) {
    if ((reinterpret_cast<uintptr_t>(dst) & 15u) == 0 && (reinterpret_cast<uintptr_t>(src_aligned16) & 15u) == 0) {
        uint32_t i = 0;
        for (; i + 64u <= len; i += 64u) {
            __m128i v0 = _mm_load_si128(reinterpret_cast<const __m128i*>(src_aligned16 + i));
            __m128i v1 = _mm_load_si128(reinterpret_cast<const __m128i*>(src_aligned16 + i + 16u));
            __m128i v2 = _mm_load_si128(reinterpret_cast<const __m128i*>(src_aligned16 + i + 32u));
            __m128i v3 = _mm_load_si128(reinterpret_cast<const __m128i*>(src_aligned16 + i + 48u));
            _mm_stream_si128(reinterpret_cast<__m128i*>(dst + i), v0);
            _mm_stream_si128(reinterpret_cast<__m128i*>(dst + i + 16u), v1);
            _mm_stream_si128(reinterpret_cast<__m128i*>(dst + i + 32u), v2);
            _mm_stream_si128(reinterpret_cast<__m128i*>(dst + i + 48u), v3);
        }
        for (; i + 16u <= len; i += 16u) {
            _mm_stream_si128(reinterpret_cast<__m128i*>(dst + i),
                             _mm_load_si128(reinterpret_cast<const __m128i*>(src_aligned16 + i)));
        }
        if (i < len) memcpy(dst + i, src_aligned16 + i, len - i);
    } else {
        memcpy(dst, src_aligned16, len);
    }
}

inline void upscale_row_2x_sse2(uint8_t* dst_aligned16, const uint8_t* src, uint32_t src_w) {
    uint32_t sx = 0;
    for (; sx + 16u <= src_w; sx += 16u) {
        __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + sx));
        _mm_store_si128(reinterpret_cast<__m128i*>(dst_aligned16 + sx * 2u),       _mm_unpacklo_epi8(v, v));
        _mm_store_si128(reinterpret_cast<__m128i*>(dst_aligned16 + sx * 2u + 16u), _mm_unpackhi_epi8(v, v));
    }
    for (; sx < src_w; ++sx) {
        uint8_t v = src[sx];
        dst_aligned16[sx * 2u] = v;
        dst_aligned16[sx * 2u + 1u] = v;
    }
}

inline void upscale_row_3x_fast(uint8_t* dst, const uint8_t* src, uint32_t src_w) {
    uint32_t sx = 0;
    uint8_t* d = dst;
    for (; sx + 4u <= src_w; sx += 4u, d += 12u) {
        uint32_t a = src[sx + 0u];
        uint32_t b = src[sx + 1u];
        uint32_t c = src[sx + 2u];
        uint32_t e = src[sx + 3u];
        uint32_t w0 = a | (a << 8) | (a << 16) | (b << 24);
        uint32_t w1 = b | (b << 8) | (c << 16) | (c << 24);
        uint32_t w2 = c | (e << 8) | (e << 16) | (e << 24);
        reinterpret_cast<uint32_t*>(d)[0] = w0;
        reinterpret_cast<uint32_t*>(d)[1] = w1;
        reinterpret_cast<uint32_t*>(d)[2] = w2;
    }
    for (; sx < src_w; ++sx, d += 3u) {
        uint8_t v = src[sx];
        d[0] = v; d[1] = v; d[2] = v;
    }
}

bool validate_plane_set_once(const BinkFramePlaneSet& ps, uint32_t y_w, uint32_t y_h, uint32_t c_w, uint32_t c_h) {
    if (!is_writable_ptr(ps.YPlane.Buffer) ||
        !is_writable_ptr(ps.cRPlane.Buffer) ||
        !is_writable_ptr(ps.cBPlane.Buffer)) {
        return false;
    }
    uint32_t y_pitch  = ps.YPlane.BufferPitch  ? ps.YPlane.BufferPitch  : y_w;
    uint32_t cr_pitch = ps.cRPlane.BufferPitch ? ps.cRPlane.BufferPitch : c_w;
    uint32_t cb_pitch = ps.cBPlane.BufferPitch ? ps.cBPlane.BufferPitch : c_w;
    const uint8_t* y_dst  = static_cast<const uint8_t*>(ps.YPlane.Buffer);
    const uint8_t* cr_dst = static_cast<const uint8_t*>(ps.cRPlane.Buffer);
    const uint8_t* cb_dst = static_cast<const uint8_t*>(ps.cBPlane.Buffer);
    return is_writable_ptr(y_dst  + static_cast<size_t>(y_h - 1) * y_pitch  + (y_w - 1)) &&
           is_writable_ptr(cr_dst + static_cast<size_t>(c_h - 1) * cr_pitch + (c_w - 1)) &&
           is_writable_ptr(cb_dst + static_cast<size_t>(c_h - 1) * cb_pitch + (c_w - 1));
}

void write_yuv_into_plane_set(BinkFramePlaneSet& ps, const YuvPlaneBuf& yuv,
                              uint32_t y_w, uint32_t y_h, uint32_t c_w, uint32_t c_h, bool already_validated) {
    if (!already_validated && !validate_plane_set_once(ps, y_w, y_h, c_w, c_h)) {
        return;
    }

    const uint32_t src_w = yuv.w;
    const uint32_t src_h = yuv.h;
    if (src_w < 2 || src_h < 2) return;

    uint32_t y_pitch  = ps.YPlane.BufferPitch  ? ps.YPlane.BufferPitch  : y_w;
    uint32_t cr_pitch = ps.cRPlane.BufferPitch ? ps.cRPlane.BufferPitch : c_w;
    uint32_t cb_pitch = ps.cBPlane.BufferPitch ? ps.cBPlane.BufferPitch : c_w;

    uint8_t* y_dst  = static_cast<uint8_t*>(ps.YPlane.Buffer);
    uint8_t* cr_dst = static_cast<uint8_t*>(ps.cRPlane.Buffer);
    uint8_t* cb_dst = static_cast<uint8_t*>(ps.cBPlane.Buffer);

    const uint32_t src_cw = (src_w + 1u) >> 1;
    const uint32_t src_ch = (src_h + 1u) >> 1;

    int aspect = g_keep_aspect_3d.load(std::memory_order_relaxed);
    if (g_lut_src_w != src_w || g_lut_y_w != y_w || g_lut_c_w != c_w || g_lut_aspect != aspect) {
        g_y_dst_x0 = 0; g_y_dst_w = y_w;
        g_c_dst_x0 = 0; g_c_dst_w = c_w;
        if (aspect && src_h > 0 && y_h > 0) {
            uint32_t fit_w = static_cast<uint32_t>((static_cast<uint64_t>(y_h) * src_w) / src_h);
            fit_w &= ~1u;
            if (fit_w >= 64 && fit_w < y_w) {
                g_y_dst_w = fit_w;
                g_y_dst_x0 = ((y_w - fit_w) / 2u) & ~1u;
                g_c_dst_w = (fit_w * c_w) / y_w;
                g_c_dst_x0 = (g_y_dst_x0 * c_w) / y_w;
            }
        }
        for (uint32_t x = 0; x < g_y_dst_w; ++x) g_sx_y[x] = (x * src_w) / g_y_dst_w;
        for (uint32_t x = 0; x < g_c_dst_w; ++x) g_sx_c[x] = (x * src_cw) / g_c_dst_w;
        g_lut_src_w = src_w;
        g_lut_y_w = y_w;
        g_lut_c_w = c_w;
        g_lut_aspect = aspect;
    }

    const bool pillarbox = (g_y_dst_x0 > 0);
    const bool fast_3x_y = (!pillarbox && src_w * 3u == y_w);
    const bool fast_2x_y = (!pillarbox && src_w * 2u == y_w);
    const bool fast_1x_y = (!pillarbox && src_w == y_w);
    const bool fast_3x_c = (!pillarbox && src_cw * 3u == c_w);
    const bool fast_2x_c = (!pillarbox && src_cw * 2u == c_w);
    const bool fast_1x_c = (!pillarbox && src_cw == c_w);

    if (pillarbox) {
        memset(g_row_y, 16, y_w);
        memset(g_row_cr, 128, c_w);
        memset(g_row_cb, 128, c_w);
    }

    uint32_t last_sy = UINT32_MAX;
    for (uint32_t y = 0; y < y_h; ++y) {
        uint32_t sy = (y * src_h) / y_h;
        if (sy != last_sy) {
            const uint8_t* srow = yuv.y.data() + static_cast<size_t>(sy) * src_w;
            if (fast_1x_y) {
                memcpy(g_row_y, srow, y_w);
            } else if (fast_3x_y) {
                upscale_row_3x_fast(g_row_y, srow, src_w);
            } else if (fast_2x_y) {
                upscale_row_2x_sse2(g_row_y, srow, src_w);
            } else {
                uint8_t* d = g_row_y + g_y_dst_x0;
                for (uint32_t x = 0; x < g_y_dst_w; ++x) d[x] = srow[g_sx_y[x]];
            }
            last_sy = sy;
        }
        stream_copy_row(y_dst + static_cast<size_t>(y) * y_pitch, g_row_y, y_w);
    }

    last_sy = UINT32_MAX;
    for (uint32_t y = 0; y < c_h; ++y) {
        uint32_t sy = (y * src_ch) / c_h;
        if (sy != last_sy) {
            const uint8_t* sr_cr = yuv.cr.data() + static_cast<size_t>(sy) * src_cw;
            const uint8_t* sr_cb = yuv.cb.data() + static_cast<size_t>(sy) * src_cw;
            if (fast_1x_c) {
                memcpy(g_row_cr, sr_cr, c_w);
                memcpy(g_row_cb, sr_cb, c_w);
            } else if (fast_2x_c) {
                upscale_row_2x_sse2(g_row_cr, sr_cr, src_cw);
                upscale_row_2x_sse2(g_row_cb, sr_cb, src_cw);
            } else if (fast_3x_c) {
                upscale_row_3x_fast(g_row_cr, sr_cr, src_cw);
                upscale_row_3x_fast(g_row_cb, sr_cb, src_cw);
            } else {
                uint8_t* dcr = g_row_cr + g_c_dst_x0;
                uint8_t* dcb = g_row_cb + g_c_dst_x0;
                for (uint32_t x = 0; x < g_c_dst_w; ++x) {
                    uint32_t sx = g_sx_c[x];
                    dcr[x] = sr_cr[sx];
                    dcb[x] = sr_cb[sx];
                }
            }
            last_sy = sy;
        }
        stream_copy_row(cr_dst + static_cast<size_t>(y) * cr_pitch, g_row_cr, c_w);
        stream_copy_row(cb_dst + static_cast<size_t>(y) * cb_pitch, g_row_cb, c_w);
    }

    _mm_sfence();

    if (ps.APlane.Buffer && is_writable_ptr(ps.APlane.Buffer)) {
        uint32_t a_pitch = ps.APlane.BufferPitch ? ps.APlane.BufferPitch : y_w;
        uint8_t* a_dst = static_cast<uint8_t*>(ps.APlane.Buffer);
        if (is_writable_ptr(a_dst + static_cast<size_t>(y_h - 1) * a_pitch + (y_w - 1))) {
            for (uint32_t y = 0; y < y_h; ++y) {
                memset(a_dst + static_cast<size_t>(y) * a_pitch, 0xFF, y_w);
            }
        }
    }
}

// Calibrated RGB -> YUV420p color matrix (inverted from the active Bink movie's YUV->RGB table at bink+0x60;
// defaults to BT.709 studio range matching GTA VI's 1080p Bink2 TV shaders).
struct YuvColorMatrix {
    // Base float coefficients (0..1 RGB -> 0..1 Y/Cb/Cr)
    float yr = 0.182586f,  yg = 0.614231f,  yb = 0.062007f,  y_off  = 16.0f / 255.0f;
    float cbr = -0.100644f, cbg = -0.338572f, cbb = 0.439216f, cb_off = 128.0f / 255.0f;
    float crr = 0.439216f,  crg = -0.398942f, crb = -0.040274f, cr_off = 128.0f / 255.0f;
    // Pre-scaled 8-bit fixed-point chroma coefficients (* 256)
    int16_t kCbR = -26, kCbG = -87, kCbB = 112, kCbOff = 128;
    int16_t kCrR = 112, kCrG = -102, kCrB = -10, kCrOff = 128;
    int16_t kYOff = 16;
};
YuvColorMatrix g_yuv_mat{};
SRWLOCK g_yuv_mat_lock = SRWLOCK_INIT;
std::atomic<uint32_t> g_yuv_mat_ver{1};

void calibrate_bink_yuv_matrix(void* bink) {
    if (!bink || !is_readable_ptr(static_cast<const uint8_t*>(bink) + 0x60) ||
        !is_readable_ptr(static_cast<const uint8_t*>(bink) + 0x9F)) {
        return;
    }
    const float* tbl = reinterpret_cast<const float*>(static_cast<const uint8_t*>(bink) + 0x60);
    // Bink2 header +0x60 layout: Cr[0..2], Cb[4..6], Add[8..10], Y[12..14]
    double m[3][3];
    double add[3];
    for (int i = 0; i < 3; ++i) {
        float yv = tbl[12 + i], cbv = tbl[4 + i], crv = tbl[0 + i], av = tbl[8 + i];
        if (!std::isfinite(yv) || !std::isfinite(cbv) || !std::isfinite(crv) || !std::isfinite(av)) return;
        if (yv < 0.8f || yv > 1.4f || std::fabs(cbv) > 3.0f || std::fabs(crv) > 3.0f || std::fabs(av) > 3.0f) return;
        m[i][0] = yv;
        m[i][1] = cbv;
        m[i][2] = crv;
        add[i]  = av;
    }
    auto cof = [&](int r0, int c0, int r1, int c1) { return m[r0][c0] * m[r1][c1] - m[r0][c1] * m[r1][c0]; };
    double det = m[0][0] * cof(1, 1, 2, 2) - m[0][1] * cof(1, 0, 2, 2) + m[0][2] * cof(1, 0, 2, 1);
    if (!std::isfinite(det) || std::fabs(det) < 0.05) return;

    double adj[3][3] = {
        {  cof(1, 1, 2, 2), -cof(0, 1, 2, 2),  cof(0, 1, 1, 2) },
        { -cof(1, 0, 2, 2),  cof(0, 0, 2, 2), -cof(0, 0, 1, 2) },
        {  cof(1, 0, 2, 1), -cof(0, 0, 2, 1),  cof(0, 0, 1, 1) }
    };
    double inv[3][4];
    for (int r = 0; r < 3; ++r) {
        double off = 0.0;
        for (int c = 0; c < 3; ++c) {
            inv[r][c] = adj[r][c] / det;
            off -= inv[r][c] * add[c];
        }
        inv[r][3] = off;
    }
    // Sanity-check inverted luma row is positive & bounded
    if (inv[0][0] < 0.05 || inv[0][1] < 0.25 || inv[0][2] < 0.01 ||
        (inv[0][0] + inv[0][1] + inv[0][2]) > 1.25) {
        return;
    }

    YuvColorMatrix nm{};
    nm.yr  = static_cast<float>(inv[0][0]); nm.yg  = static_cast<float>(inv[0][1]);
    nm.yb  = static_cast<float>(inv[0][2]); nm.y_off  = static_cast<float>(inv[0][3]);
    nm.cbr = static_cast<float>(inv[1][0]); nm.cbg = static_cast<float>(inv[1][1]);
    nm.cbb = static_cast<float>(inv[1][2]); nm.cb_off = static_cast<float>(inv[1][3]);
    nm.crr = static_cast<float>(inv[2][0]); nm.crg = static_cast<float>(inv[2][1]);
    nm.crb = static_cast<float>(inv[2][2]); nm.cr_off = static_cast<float>(inv[2][3]);

    auto q8 = [](float v) -> int16_t {
        int iv = static_cast<int>(std::lround(v * 256.0f));
        return static_cast<int16_t>(std::clamp(iv, -118, 118));
    };
    nm.kCbR   = q8(nm.cbr); nm.kCbG = q8(nm.cbg); nm.kCbB = q8(nm.cbb);
    nm.kCrR   = q8(nm.crr); nm.kCrG = q8(nm.crg); nm.kCrB = q8(nm.crb);
    nm.kYOff  = static_cast<int16_t>(std::clamp(static_cast<int>(std::lround(nm.y_off * 255.0f)), 0, 64));
    nm.kCbOff = static_cast<int16_t>(std::clamp(static_cast<int>(std::lround(nm.cb_off * 255.0f)), 64, 192));
    nm.kCrOff = static_cast<int16_t>(std::clamp(static_cast<int>(std::lround(nm.cr_off * 255.0f)), 64, 192));

    AcquireSRWLockExclusive(&g_yuv_mat_lock);
    g_yuv_mat = nm;
    ReleaseSRWLockExclusive(&g_yuv_mat_lock);
    g_yuv_mat_ver.fetch_add(1, std::memory_order_release);

    char msg[192];
    snprintf(msg, sizeof(msg),
             "vc_console: Calibrated Bink YUV matrix (Y=%.3f/%.3f/%.3f black=%d Cb=%d/%d/%d Cr=%d/%d/%d)",
             nm.yr, nm.yg, nm.yb, static_cast<int>(nm.kYOff),
             static_cast<int>(nm.kCbR), static_cast<int>(nm.kCbG), static_cast<int>(nm.kCbB),
             static_cast<int>(nm.kCrR), static_cast<int>(nm.kCrG), static_cast<int>(nm.kCrB));
    log_info(msg);
}

// Full-SSE2 RGBA -> YUV420p converter (calibrated Bink color matrix, vectorized Luma AND Chroma on background CPU thread!)
void convert_rgba_to_yuv420_sse2(const uint8_t* src, uint32_t src_w, uint32_t src_h, int bright, int32_t seq, YuvPlaneBuf& dst) {
    const size_t npix = static_cast<size_t>(src_w) * static_cast<size_t>(src_h);
    const uint32_t src_cw = (src_w + 1u) >> 1;
    const uint32_t src_ch = (src_h + 1u) >> 1;
    const size_t nchr = static_cast<size_t>(src_cw) * static_cast<size_t>(src_ch);
    if (dst.y.size() < npix) dst.y.resize(npix);
    if (dst.cr.size() < nchr) {
        dst.cr.resize(nchr);
        dst.cb.resize(nchr);
    }

    AcquireSRWLockShared(&g_yuv_mat_lock);
    const YuvColorMatrix mat = g_yuv_mat;
    ReleaseSRWLockShared(&g_yuv_mat_lock);

    // Brightness-scaled 7-bit integer Y weights (sum <= 165 -> 165*255+64 = 42139 < 65535, zero unsigned overflow!)
    const float bscale = static_cast<float>(bright) * (128.0f / 100.0f);
    const int16_t kR = static_cast<int16_t>(std::clamp(static_cast<int>(std::lround(mat.yr * bscale)), 1, 90));
    const int16_t kG = static_cast<int16_t>(std::clamp(static_cast<int>(std::lround(mat.yg * bscale)), 1, 140));
    const int16_t kB = static_cast<int16_t>(std::clamp(static_cast<int>(std::lround(mat.yb * bscale)), 1, 40));
    const int16_t y_off = mat.kYOff;
    const __m128i vMaskFF = _mm_set1_epi32(0xFF);
    const __m128i vKR = _mm_set1_epi16(kR);
    const __m128i vKG = _mm_set1_epi16(kG);
    const __m128i vKB = _mm_set1_epi16(kB);
    const __m128i v64 = _mm_set1_epi16(64);
    const __m128i vYOff = _mm_set1_epi16(y_off);

    uint8_t* dy = dst.y.data();
    const uint8_t* p = src;
    size_t i = 0;
    for (; i + 8 <= npix; i += 8, p += 32) {
        __m128i p0 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(p));
        __m128i p1 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(p + 16));
        __m128i r16 = _mm_packs_epi32(_mm_and_si128(p0, vMaskFF), _mm_and_si128(p1, vMaskFF));
        __m128i g16 = _mm_packs_epi32(_mm_and_si128(_mm_srli_epi32(p0, 8), vMaskFF),
                                      _mm_and_si128(_mm_srli_epi32(p1, 8), vMaskFF));
        __m128i b16 = _mm_packs_epi32(_mm_and_si128(_mm_srli_epi32(p0, 16), vMaskFF),
                                      _mm_and_si128(_mm_srli_epi32(p1, 16), vMaskFF));
        __m128i sum = _mm_add_epi16(_mm_add_epi16(_mm_mullo_epi16(r16, vKR), _mm_mullo_epi16(g16, vKG)),
                                    _mm_add_epi16(_mm_mullo_epi16(b16, vKB), v64));
        __m128i y16 = _mm_add_epi16(_mm_srli_epi16(sum, 7), vYOff);
        __m128i y8  = _mm_packus_epi16(y16, y16);
        _mm_storel_epi64(reinterpret_cast<__m128i*>(dy + i), y8);
    }
    for (; i < npix; ++i, p += 4) {
        int32_t yv = ((static_cast<int32_t>(kR) * p[0] + static_cast<int32_t>(kG) * p[1] +
                       static_cast<int32_t>(kB) * p[2] + 64) >> 7) + y_off;
        dy[i] = clamp_u8(yv);
    }

    // Vectorized SSE2 4:2:0 subsampled chroma (8 chroma pixels = 16 src pixels / 64 bytes per iteration!)
    const __m128i vCbR = _mm_set1_epi16(mat.kCbR);
    const __m128i vCbG = _mm_set1_epi16(mat.kCbG);
    const __m128i vCbB = _mm_set1_epi16(mat.kCbB);
    const __m128i vCrR = _mm_set1_epi16(mat.kCrR);
    const __m128i vCrG = _mm_set1_epi16(mat.kCrG);
    const __m128i vCrB = _mm_set1_epi16(mat.kCrB);
    const __m128i v128 = _mm_set1_epi16(128);
    const __m128i vCbOff = _mm_set1_epi16(mat.kCbOff);
    const __m128i vCrOff = _mm_set1_epi16(mat.kCrOff);

    uint8_t* dcb = dst.cb.data();
    uint8_t* dcr = dst.cr.data();
    const size_t row_bytes = static_cast<size_t>(src_w) * 4u;
    for (uint32_t cy = 0; cy < src_ch; ++cy) {
        const uint8_t* rp = src + static_cast<size_t>(cy * 2u) * row_bytes;
        uint8_t* rcb = dcb + static_cast<size_t>(cy) * src_cw;
        uint8_t* rcr = dcr + static_cast<size_t>(cy) * src_cw;
        uint32_t cx = 0;
        for (; cx + 8u <= src_cw; cx += 8u, rp += 64) {
            // Load 16 RGBA pixels and pick the 8 even pixels (0,2,4,6, 8,10,12,14) via shuffle_ps
            __m128 a0 = _mm_loadu_ps(reinterpret_cast<const float*>(rp));
            __m128 a1 = _mm_loadu_ps(reinterpret_cast<const float*>(rp + 16));
            __m128 a2 = _mm_loadu_ps(reinterpret_cast<const float*>(rp + 32));
            __m128 a3 = _mm_loadu_ps(reinterpret_cast<const float*>(rp + 48));
            __m128i e0 = _mm_castps_si128(_mm_shuffle_ps(a0, a1, _MM_SHUFFLE(2, 0, 2, 0)));
            __m128i e1 = _mm_castps_si128(_mm_shuffle_ps(a2, a3, _MM_SHUFFLE(2, 0, 2, 0)));

            __m128i r16 = _mm_packs_epi32(_mm_and_si128(e0, vMaskFF), _mm_and_si128(e1, vMaskFF));
            __m128i g16 = _mm_packs_epi32(_mm_and_si128(_mm_srli_epi32(e0, 8), vMaskFF),
                                          _mm_and_si128(_mm_srli_epi32(e1, 8), vMaskFF));
            __m128i b16 = _mm_packs_epi32(_mm_and_si128(_mm_srli_epi32(e0, 16), vMaskFF),
                                          _mm_and_si128(_mm_srli_epi32(e1, 16), vMaskFF));

            __m128i cb16 = _mm_add_epi16(_mm_srai_epi16(
                _mm_add_epi16(_mm_add_epi16(_mm_mullo_epi16(r16, vCbR), _mm_mullo_epi16(g16, vCbG)),
                              _mm_add_epi16(_mm_mullo_epi16(b16, vCbB), v128)), 8), vCbOff);
            __m128i cr16 = _mm_add_epi16(_mm_srai_epi16(
                _mm_add_epi16(_mm_add_epi16(_mm_mullo_epi16(r16, vCrR), _mm_mullo_epi16(g16, vCrG)),
                              _mm_add_epi16(_mm_mullo_epi16(b16, vCrB), v128)), 8), vCrOff);

            _mm_storel_epi64(reinterpret_cast<__m128i*>(rcb + cx), _mm_packus_epi16(cb16, cb16));
            _mm_storel_epi64(reinterpret_cast<__m128i*>(rcr + cx), _mm_packus_epi16(cr16, cr16));
        }
        for (; cx < src_cw; ++cx, rp += 8) {
            int32_t r = rp[0], g = rp[1], b = rp[2];
            rcb[cx] = clamp_u8(((mat.kCbR * r + mat.kCbG * g + mat.kCbB * b + 128) >> 8) + mat.kCbOff);
            rcr[cx] = clamp_u8(((mat.kCrR * r + mat.kCrG * g + mat.kCrB * b + 128) >> 8) + mat.kCrOff);
        }
    }

    dst.seq = seq;
    dst.w = src_w;
    dst.h = src_h;
    dst.bright = bright + static_cast<int>(g_yuv_mat_ver.load(std::memory_order_acquire) * 1000u);
}

inline bool is_tv_feed_active() {
    return g_launcher_active.load(std::memory_order_relaxed) ||
           g_console_active.load(std::memory_order_relaxed);
}

bool prepare_latest_yuv_if_needed() {
    if (!g_bink_3d_enabled.load(std::memory_order_relaxed) || !is_tv_feed_active()) return false;
    if (g_boot_198f_active.load(std::memory_order_relaxed)) return false;

    bool use_ui = g_launcher_active.load(std::memory_order_relaxed) ||
                  !(g_frame && g_frame->vc_ready);
    int bright = g_tv_brightness_pct.load(std::memory_order_relaxed);
    int bright_key = bright + static_cast<int>(g_yuv_mat_ver.load(std::memory_order_acquire) * 1000u);
    int cur_active = g_yuv_active_idx.load(std::memory_order_acquire);

    int32_t cur_seq = 0;
    uint32_t src_w = 0, src_h = 0;
    const uint8_t* src = nullptr;

    if (use_ui) {
        if (!g_tv_ui_lock_init) return false;
        cur_seq = 0x40000000 + g_tv_ui_seq.load(std::memory_order_acquire);
        if (g_yuv_buf[cur_active].seq == cur_seq && g_yuv_buf[cur_active].bright == bright_key) return false;
        EnterCriticalSection(&g_tv_ui_lock);
        if (g_tv_ui_rgba.size() != kTvUiW * kTvUiH * 4u) {
            LeaveCriticalSection(&g_tv_ui_lock);
            return false;
        }
        src_w = kTvUiW;
        src_h = kTvUiH;
        src = g_tv_ui_rgba.data();
    } else {
        cur_seq = g_frame->write_seq;
        if (g_yuv_buf[cur_active].seq == cur_seq && g_yuv_buf[cur_active].bright == bright_key) return false;
        int32_t slot = g_frame->active_slot & 1;
        src_w = g_frame->slot_w[slot];
        src_h = g_frame->slot_h[slot];
        if (src_w < 2 || src_h < 2 || src_w > VC_IPC_MAX_W || src_h > VC_IPC_MAX_H) return false;
        src = g_frame->pixels[slot];
    }

    int wr = cur_active ^ 1;
    LARGE_INTEGER t0{}, t1{};
    if (g_qpc_freq > 0) QueryPerformanceCounter(&t0);

    AcquireSRWLockExclusive(&g_yuv_slot_lock[wr]);
    convert_rgba_to_yuv420_sse2(src, src_w, src_h, bright, cur_seq, g_yuv_buf[wr]);
    ReleaseSRWLockExclusive(&g_yuv_slot_lock[wr]);

    if (use_ui) LeaveCriticalSection(&g_tv_ui_lock);

    g_yuv_active_idx.store(wr, std::memory_order_release);

    if (g_qpc_freq > 0 && t0.QuadPart != 0) {
        QueryPerformanceCounter(&t1);
        uint32_t us = static_cast<uint32_t>(((t1.QuadPart - t0.QuadPart) * 1000000LL) / g_qpc_freq);
        g_last_yuv_us.store(us, std::memory_order_relaxed);
    }
    return true;
}

// High-rate (500-1000 Hz) mouse button sampler so quick LMB/RMB clicks are never dropped
// even if the host window or VODKA's raw-input thread intercepts Win32 mouse messages.
void fast_poll_mouse_buttons() {
    if (!g_input || !g_input->active) return;
    if (!g_console_active.load(std::memory_order_relaxed) ||
        g_calib_active.load(std::memory_order_relaxed) ||
        g_launcher_active.load(std::memory_order_relaxed)) {
        return;
    }
    static constexpr int kMbVk[3] = { VK_LBUTTON, VK_RBUTTON, VK_MBUTTON };
    static uint8_t prev_async[3] = {};
    uint64_t now_ms = GetTickCount64();
    for (int b = 0; b < 3; ++b) {
        uint8_t cur = (GetAsyncKeyState(kMbVk[b]) & 0x8000) ? 1u : 0u;
        if (cur && !prev_async[b]) {
            uint64_t until = now_ms + 75ULL;
            if (until > g_mb_hold_until_ms[b].load(std::memory_order_relaxed)) {
                g_mb_hold_until_ms[b].store(until, std::memory_order_relaxed);
            }
        }
        prev_async[b] = cur;
        bool down = (cur != 0) ||
                    (g_wnd_mb_down[b].load(std::memory_order_relaxed) != 0) ||
                    (now_ms < g_mb_hold_until_ms[b].load(std::memory_order_relaxed));
        g_input->mouse_buttons[b] = down ? 0x80 : 0x00;
    }
}

DWORD WINAPI yuv_worker_thread_proc(LPVOID) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    while (!g_yuv_worker_stop.load(std::memory_order_relaxed)) {
        fast_poll_mouse_buttons();
        if (!is_tv_feed_active() || !g_bink_3d_enabled.load(std::memory_order_relaxed)) {
            Sleep(g_console_active.load(std::memory_order_relaxed) ? 2 : 25);
            continue;
        }
        if (!prepare_latest_yuv_if_needed()) {
            Sleep(1);
        }
    }
    return 0;
}

void ensure_yuv_worker_started() {
    if (g_yuv_worker_thread) return;
    g_yuv_worker_stop.store(false, std::memory_order_relaxed);
    g_yuv_worker_thread = CreateThread(nullptr, 0, yuv_worker_thread_proc, nullptr, 0, nullptr);
}

void stop_yuv_worker() {
    g_yuv_worker_stop.store(true, std::memory_order_relaxed);
    if (g_yuv_worker_thread) {
        WaitForSingleObject(g_yuv_worker_thread, 500);
        CloseHandle(g_yuv_worker_thread);
        g_yuv_worker_thread = nullptr;
    }
}

void render_3d_tv_launcher_buffer(bool loading_mode) {
    if (!g_tv_ui_lock_init) return;
    ensure_default_games();
    int n_games = static_cast<int>(g_cfg.games.size());
    if (n_games > 8) n_games = 8;
    int sel = g_launcher_sel.load(std::memory_order_relaxed);
    int running = g_running_game_idx.load(std::memory_order_relaxed);
    int load_flag = loading_mode ? (g_cfg.active_game_idx + 1) : 0;
    std::string key_sig = g_cfg.language + "|" + vk_to_name(g_cfg.key_menu) + "|" + vk_to_name(g_cfg.key_fullscreen) + "|" + vk_to_name(g_cfg.key_stop_vc);

    if (g_tv_ui_rgba.size() == kTvUiW * kTvUiH * 4u &&
        sel == g_tv_ui_last_sel && running == g_tv_ui_last_run &&
        load_flag == g_tv_ui_last_loading && n_games == g_tv_ui_last_count &&
        key_sig == g_tv_ui_last_keys) {
        return;
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = static_cast<LONG>(kTvUiW);
    bmi.bmiHeader.biHeight = -static_cast<LONG>(kTvUiH); // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screen_dc = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen_dc);
    HBITMAP bmp = CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp || !bits) {
        if (bmp) DeleteObject(bmp);
        if (dc) DeleteDC(dc);
        if (screen_dc) ReleaseDC(nullptr, screen_dc);
        return;
    }
    HGDIOBJ old_bmp = SelectObject(dc, bmp);
    SetBkMode(dc, TRANSPARENT);

    auto make_font = [](int h, int weight) -> HFONT {
        return CreateFontW(-h, 0, 0, 0, weight, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    };
    HFONT f_title   = make_font(36, FW_BOLD);
    HFONT f_sub     = make_font(18, FW_NORMAL);
    HFONT f_card_hi = make_font(30, FW_BOLD);
    HFONT f_card_nm = make_font(22, FW_BOLD);
    HFONT f_card_sb = make_font(15, FW_NORMAL);
    HFONT f_pill    = make_font(16, FW_BOLD);

    // Direct memory horizontal gradient (ZERO GDI brush allocs -> 0.05ms instead of 31ms!)
    auto fill_grad_h = [&](int x, int y, int w, int h, COLORREF c0, COLORREF c1) {
        int x0 = std::max(0, x);
        int y0 = std::max(0, y);
        int x1 = std::min(static_cast<int>(kTvUiW), x + w);
        int y1 = std::min(static_cast<int>(kTvUiH), y + h);
        if (x0 >= x1 || y0 >= y1) return;
        GdiFlush();
        int r0 = GetRValue(c0), g0 = GetGValue(c0), b0 = GetBValue(c0);
        int r1 = GetRValue(c1), g1 = GetGValue(c1), b1 = GetBValue(c1);
        int denom = (w > 1) ? (w - 1) : 1;
        uint32_t row_buf[kTvUiW];
        for (int px = x0; px < x1; ++px) {
            int ix = px - x;
            uint32_t cr = static_cast<uint32_t>(r0 + ((r1 - r0) * ix) / denom);
            uint32_t cg = static_cast<uint32_t>(g0 + ((g1 - g0) * ix) / denom);
            uint32_t cb = static_cast<uint32_t>(b0 + ((b1 - b0) * ix) / denom);
            row_buf[px] = (0xFFu << 24) | (cr << 16) | (cg << 8) | cb;
        }
        uint32_t* base = reinterpret_cast<uint32_t*>(bits);
        size_t copy_bytes = static_cast<size_t>(x1 - x0) * sizeof(uint32_t);
        for (int py = y0; py < y1; ++py) {
            memcpy(base + static_cast<size_t>(py) * kTvUiW + x0, row_buf + x0, copy_bytes);
        }
    };

    auto fill_rect_c = [&](int x, int y, int w, int h, COLORREF col) {
        RECT r{ x, y, x + w, y + h };
        HBRUSH br = CreateSolidBrush(col);
        FillRect(dc, &r, br);
        DeleteObject(br);
    };

    auto frame_rect_c = [&](int x, int y, int w, int h, COLORREF col, int thick) {
        HBRUSH br = CreateSolidBrush(col);
        RECT t{ x, y, x + w, y + thick };
        RECT b{ x, y + h - thick, x + w, y + h };
        RECT l{ x, y, x + thick, y + h };
        RECT r{ x + w - thick, y, x + w, y + h };
        FillRect(dc, &t, br); FillRect(dc, &b, br); FillRect(dc, &l, br); FillRect(dc, &r, br);
        DeleteObject(br);
    };

    auto draw_str = [&](HFONT fnt, int x, int y, int w, int h, const std::wstring& s, COLORREF col, UINT fmt) {
        SelectObject(dc, fnt);
        SetTextColor(dc, col);
        RECT r{ x, y, x + w, y + h };
        DrawTextW(dc, s.c_str(), static_cast<int>(s.size()), &r, fmt | DT_SINGLELINE | DT_VCENTER);
    };

    // Deep sleek console OS background (vertical subtle gradient)
    for (int y = 0; y < static_cast<int>(kTvUiH); ++y) {
        int r = 10 + (y * 10) / static_cast<int>(kTvUiH);
        int g = 12 + (y * 14) / static_cast<int>(kTvUiH);
        int b = 20 + (y * 22) / static_cast<int>(kTvUiH);
        uint32_t px = (0xFFu << 24) | (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
        uint32_t* row = reinterpret_cast<uint32_t*>(bits) + static_cast<size_t>(y) * kTvUiW;
        for (uint32_t x = 0; x < kTvUiW; ++x) row[x] = px;
    }

    // Subtle top accent bar
    fill_grad_h(0, 0, static_cast<int>(kTvUiW), 4, RGB(230, 38, 145), RGB(25, 196, 232));

    if (loading_mode) {
        const auto& g = get_active_game();
        std::wstring wname = utf8_to_wide(g.name);
        COLORREF c0 = RGB(static_cast<int>(g.r1 * 255), static_cast<int>(g.g1 * 255), static_cast<int>(g.b1 * 255));
        COLORREF c1 = RGB(static_cast<int>(g.r2 * 255), static_cast<int>(g.g2 * 255), static_cast<int>(g.b2 * 255));
        fill_grad_h(210, 165, 540, 120, c0, c1);
        frame_rect_c(210, 165, 540, 120, RGB(245, 245, 250), 2);
        draw_str(f_title, 210, 175, 540, 60, wname, RGB(255, 255, 255), DT_CENTER);
        draw_str(f_sub, 210, 235, 540, 36, utf8_to_wide(g.subtitle), RGB(235, 242, 248), DT_CENTER);
        draw_str(f_card_nm, 80, 320, 800, 44, trw(L"ЗАПУСК ИГРЫ НА КОНСОЛИ...", L"LAUNCHING GAME ON CONSOLE..."), RGB(245, 248, 255), DT_CENTER);
        draw_str(f_sub, 80, 368, 800, 32, trw(L"Подождите пару секунд...", L"Please wait a few seconds..."), RGB(160, 172, 190), DT_CENTER);
    } else {
        // Header bar on the 3D TV screen
        draw_str(f_title, 48, 28, 520, 44, trw(L"ИГРОВАЯ КОНСОЛЬ", L"GAME CONSOLE"), RGB(255, 255, 255), DT_LEFT);
        draw_str(f_sub, 48, 72, 620, 28, trw(L"Выберите игру для запуска прямо на телевизоре", L"Select a game to play directly on Jason's TV"), RGB(168, 178, 198), DT_LEFT);

        std::wstring top_hint = utf8_to_wide("[" + vk_to_name(g_cfg.key_menu) + "] " + tr("НАСТРОЙКИ", "SETTINGS") + "   •   [" + vk_to_name(g_cfg.key_fullscreen) + "] " + tr("ПОЛНЫЙ ЭКРАН", "FULLSCREEN"));
        draw_str(f_card_sb, 520, 38, 392, 30, top_hint, RGB(180, 194, 215), DT_RIGHT);

        // Divider line
        fill_rect_c(48, 108, static_cast<int>(kTvUiW) - 96, 1, RGB(60, 68, 86));

        // Game Cards directly inside the 960x540 TV screen!
        int card_gap = 28;
        int card_w = (n_games <= 2) ? 406 : (n_games == 3 ? 270 : 200);
        int card_h = 318;
        int total_w = n_games * card_w + (n_games - 1) * card_gap;
        int x0 = (static_cast<int>(kTvUiW) - total_w) / 2;
        int card_y = 132;

        g_launcher_card_count = n_games;
        for (int i = 0; i < n_games; ++i) {
            const auto& g = g_cfg.games[static_cast<size_t>(i)];
            int cx = x0 + i * (card_w + card_gap);
            bool is_sel = (i == sel);
            bool is_run = g_console_active.load() && (i == running);
            bool exists = (GetFileAttributesW(g.exe.c_str()) != INVALID_FILE_ATTRIBUTES);

            g_launcher_card_norm[i] = {
                static_cast<float>(cx) / static_cast<float>(kTvUiW),
                static_cast<float>(card_y) / static_cast<float>(kTvUiH),
                static_cast<float>(card_w) / static_cast<float>(kTvUiW),
                static_cast<float>(card_h) / static_cast<float>(kTvUiH)
            };

            // Card dark body
            fill_rect_c(cx, card_y, card_w, card_h, is_sel ? RGB(30, 34, 46) : RGB(20, 23, 32));

            // Artwork banner
            int art_h = 172;
            COLORREF c0 = RGB(static_cast<int>(g.r1 * 255), static_cast<int>(g.g1 * 255), static_cast<int>(g.b1 * 255));
            COLORREF c1 = RGB(static_cast<int>(g.r2 * 255), static_cast<int>(g.g2 * 255), static_cast<int>(g.b2 * 255));
            fill_grad_h(cx + 3, card_y + 3, card_w - 6, art_h, c0, c1);

            // Upper-case title with shadow centered on artwork
            std::string up = g.name;
            for (char& ch : up) if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
            std::wstring wup = utf8_to_wide(up);
            draw_str(f_card_hi, cx + 14, card_y + 62, card_w - 24, 56, wup, RGB(12, 12, 18), DT_CENTER);
            draw_str(f_card_hi, cx + 12, card_y + 60, card_w - 24, 56, wup, RGB(255, 255, 255), DT_CENTER);

            // Title & subtitle
            draw_str(f_card_nm, cx + 20, card_y + art_h + 16, card_w - 40, 30, utf8_to_wide(g.name), RGB(255, 255, 255), DT_LEFT);
            draw_str(f_card_sb, cx + 20, card_y + art_h + 48, card_w - 40, 24, utf8_to_wide(g.subtitle), RGB(170, 180, 198), DT_LEFT);

            // Action pill
            int py_pill = card_y + card_h - 52;
            int ph_pill = 36;
            if (!exists) {
                fill_rect_c(cx + 18, py_pill, card_w - 36, ph_pill, RGB(155, 40, 40));
                draw_str(f_pill, cx + 18, py_pill, card_w - 36, ph_pill, trw(L"ФАЙЛ НЕ НАЙДЕН", L"FILE NOT FOUND"), RGB(255, 230, 230), DT_CENTER);
            } else if (is_run) {
                fill_rect_c(cx + 18, py_pill, card_w - 36, ph_pill, RGB(34, 175, 92));
                draw_str(f_pill, cx + 18, py_pill, card_w - 36, ph_pill, trw(L"ЗАПУЩЕНА  •  ПРОДОЛЖИТЬ", L"RUNNING  •  RESUME"), RGB(255, 255, 255), DT_CENTER);
            } else if (is_sel) {
                fill_rect_c(cx + 18, py_pill, card_w - 36, ph_pill, RGB(250, 250, 255));
                draw_str(f_pill, cx + 18, py_pill, card_w - 36, ph_pill, trw(L"▶  ИГРАТЬ", L"▶  PLAY"), RGB(12, 14, 20), DT_CENTER);
            } else {
                fill_rect_c(cx + 18, py_pill, card_w - 36, ph_pill, RGB(40, 46, 62));
                draw_str(f_pill, cx + 18, py_pill, card_w - 36, ph_pill, trw(L"ВЫБРАТЬ", L"SELECT"), RGB(195, 205, 222), DT_CENTER);
            }

            // Crisp selection frame
            frame_rect_c(cx, card_y, card_w, card_h, is_sel ? RGB(255, 255, 255) : RGB(62, 70, 88), is_sel ? 4 : 1);
        }

        // Bottom controls bar on the 3D TV (Keyboard + Mouse + Gamepad)
        fill_rect_c(48, 474, static_cast<int>(kTvUiW) - 96, 1, RGB(50, 58, 74));
        draw_str(f_card_sb, 28, 486, static_cast<int>(kTvUiW) - 56, 32,
                 trw(L"←/→ / Стик — Выбор  •  Enter/ЛКМ/(A) — Играть  •  (X) Фуллскрин  •  (Y) Настройки  •  Esc/(B) — Закрыть",
                     L"←/→ / Stick — Select  •  Enter/Click/(A) — Play  •  (X) Fullscreen  •  (Y) Settings  •  Esc/(B) — Close"),
                 RGB(190, 200, 218), DT_CENTER);
    }

    GdiFlush();

    EnterCriticalSection(&g_tv_ui_lock);
    g_tv_ui_rgba.resize(kTvUiW * kTvUiH * 4u);
    const uint32_t* s32 = reinterpret_cast<const uint32_t*>(bits);
    uint32_t* d32 = reinterpret_cast<uint32_t*>(g_tv_ui_rgba.data());
    size_t npix = static_cast<size_t>(kTvUiW) * static_cast<size_t>(kTvUiH);
    for (size_t i = 0; i < npix; ++i) {
        uint32_t p = s32[i];
        d32[i] = ((p & 0x00FF0000u) >> 16) | (p & 0x0000FF00u) | ((p & 0x000000FFu) << 16) | 0xFF000000u;
    }
    g_tv_ui_last_sel = sel;
    g_tv_ui_last_run = running;
    g_tv_ui_last_loading = load_flag;
    g_tv_ui_last_count = n_games;
    g_tv_ui_last_keys = key_sig;
    g_tv_ui_seq.fetch_add(1, std::memory_order_release);
    LeaveCriticalSection(&g_tv_ui_lock);

    DeleteObject(f_title);
    DeleteObject(f_sub);
    DeleteObject(f_card_hi);
    DeleteObject(f_card_nm);
    DeleteObject(f_card_sb);
    DeleteObject(f_pill);
    SelectObject(dc, old_bmp);
    DeleteObject(bmp);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen_dc);
}

// Boost RAGE's Bink movie thread priority once so it never gets starved to 2-3 Hz
// by vodka.exe's Priority-12/15 threads or HIGH_PRIORITY_CLASS child games!
void boost_bink_thread_once() {
    uint32_t tid = GetCurrentThreadId();
    uint32_t prev_tid = g_boosted_bink_tid.load(std::memory_order_relaxed);
    if (tid == prev_tid) return;
    if (!g_boosted_bink_tid.compare_exchange_strong(prev_tid, tid, std::memory_order_acq_rel)) return;

    HANDLE hthr = GetCurrentThread();
    int old_prio = GetThreadPriority(hthr);
    bool mmcss_ok = false;
    HMODULE avrt = LoadLibraryA("avrt.dll");
    if (avrt) {
        typedef HANDLE (WINAPI *PFN_AvSetMmA)(LPCSTR, LPDWORD);
        typedef BOOL   (WINAPI *PFN_AvSetPrio)(HANDLE, int);
        auto fn_set = reinterpret_cast<PFN_AvSetMmA>(GetProcAddress(avrt, "AvSetMmThreadCharacteristicsA"));
        auto fn_pri = reinterpret_cast<PFN_AvSetPrio>(GetProcAddress(avrt, "AvSetMmThreadPriority"));
        if (fn_set) {
            DWORD task_idx = 0;
            HANDLE hTask = fn_set("Games", &task_idx);
            if (hTask) {
                mmcss_ok = true;
                if (fn_pri) fn_pri(hTask, 1 /* AVRT_PRIORITY_HIGH */);
            }
        }
    }
    if (!mmcss_ok && old_prio < THREAD_PRIORITY_HIGHEST) {
        SetThreadPriority(hthr, THREAD_PRIORITY_HIGHEST);
    }
    int new_prio = GetThreadPriority(hthr);
    char msg[160];
    snprintf(msg, sizeof(msg),
             "vc_console: Boosted RAGE Bink thread (tid=%u prio=%d->%d mmcss=%d)",
             tid, old_prio, new_prio, mmcss_ok ? 1 : 0);
    log_info(msg);
}

void inject_vc_frame_into_bink(BinkEntry& e, bool force_all_slots = false, bool from_bink_decode = true) {
    if (!g_bink_3d_enabled.load(std::memory_order_relaxed) || !is_tv_feed_active()) return;
    if (g_boot_198f_active.load(std::memory_order_relaxed)) return;
    if (!e.fb || !is_readable_ptr(e.fb)) return;
    // Never touch GTA VI's 198-frame console boot logo clip
    if (e.mov_frames == 198) return;
    // Once we identified the exact TV Bink* stream, ONLY write to that ONE stream (eliminates 75% CPU/PCIe traffic!)
    void* tv_ptr = g_tv_bink_ptr.load(std::memory_order_relaxed);
    if (tv_ptr && e.bink != tv_ptr) return;
    if (tv_ptr && e.bink == tv_ptr) {
        g_tv_fb_ptr.store(e.fb, std::memory_order_release);
    }

    bool use_ui = g_launcher_active.load(std::memory_order_relaxed) ||
                  !(g_frame && g_frame->vc_ready);
    int32_t cur_seq = use_ui ? (0x40000000 + g_tv_ui_seq.load(std::memory_order_acquire))
                             : g_frame->write_seq;

    int bright = g_tv_brightness_pct.load(std::memory_order_relaxed);
    int bright_key = bright + static_cast<int>(g_yuv_mat_ver.load(std::memory_order_acquire) * 1000u);
    int aspect = g_keep_aspect_3d.load(std::memory_order_relaxed);
    int ridx = g_yuv_active_idx.load(std::memory_order_acquire);

    // If background YUV thread hasn't caught up yet (first frame or instant brightness tweak), convert inline once
    if (g_yuv_buf[ridx].seq != cur_seq || g_yuv_buf[ridx].bright != bright_key) {
        prepare_latest_yuv_if_needed();
        ridx = g_yuv_active_idx.load(std::memory_order_acquire);
    }

    bool settings_changed = (aspect != g_lut_aspect);
    if (!force_all_slots && !e.dirty_after_decode && !settings_changed && e.last_vc_seq == cur_seq) {
        if (from_bink_decode && (!tv_ptr || e.bink == tv_ptr)) {
            g_tv_bink_seq.store(cur_seq, std::memory_order_relaxed);
            g_last_bink_decode_ms.store(GetTickCount64(), std::memory_order_relaxed);
            g_tv_decode_count.fetch_add(1, std::memory_order_relaxed);
        }
        return;
    }

    BinkFrameBuffers* fb = e.fb;
    if (fb->TotalFrames < 1 || fb->TotalFrames > 3) return;
    int32_t fn = fb->FrameNum;
    if (fn < 0 || fn >= fb->TotalFrames) return;

    uint32_t y_w = fb->YABufferWidth;
    uint32_t y_h = fb->YABufferHeight;
    uint32_t c_w = fb->cRcBBufferWidth;
    uint32_t c_h = fb->cRcBBufferHeight;
    if (y_w < 16 || y_h < 16 || y_w > 4096 || y_h > 4096 ||
        c_w < 8 || c_h < 8 || c_w > 4096 || c_h > 4096) {
        return;
    }

    AcquireSRWLockShared(&g_yuv_slot_lock[ridx]);
    const YuvPlaneBuf& yuv = g_yuv_buf[ridx];
    if (yuv.w < 2 || yuv.h < 2 || yuv.y.empty()) {
        ReleaseSRWLockShared(&g_yuv_slot_lock[ridx]);
        return;
    }
    uint32_t src_w = yuv.w;
    uint32_t src_h = yuv.h;
    int32_t yuv_seq = yuv.seq;

    LARGE_INTEGER t_inj0{};
    if (g_qpc_freq > 0) QueryPerformanceCounter(&t_inj0);

    // Single-slot ping-pong on steady-state frames: write ONLY the next inactive slot (cuts PCIe/RAM traffic in HALF
    // from 6.6 MB to 3.3 MB -> ~0.35ms, zero tearing on the GPU's active slot!), then flip fb->FrameNum cleanly!
    bool write_all = force_all_slots || !e.logged_inject || settings_changed;
    if (write_all) {
        for (int32_t f = 0; f < fb->TotalFrames; ++f) {
            bool valid = (e.valid_slots_mask & (1u << f)) != 0;
            write_yuv_into_plane_set(fb->Frames[f], yuv, y_w, y_h, c_w, c_h, valid);
        }
        g_perf_fn_before.store(fn, std::memory_order_relaxed);
        g_perf_fn_after.store(fn, std::memory_order_relaxed);
    } else {
        int32_t next_fn = (fb->TotalFrames > 1) ? ((fn + 1) % fb->TotalFrames) : 0;
        bool valid = (e.valid_slots_mask & (1u << next_fn)) != 0;
        write_yuv_into_plane_set(fb->Frames[next_fn], yuv, y_w, y_h, c_w, c_h, valid);
        // Publish newly filled slot to RAGE (write_yuv_into_plane_set already issued _mm_sfence())
        fb->FrameNum = next_fn;
        g_perf_fn_before.store(fn, std::memory_order_relaxed);
        g_perf_fn_after.store(next_fn, std::memory_order_relaxed);
    }

    ReleaseSRWLockShared(&g_yuv_slot_lock[ridx]);

    if (g_qpc_freq > 0 && t_inj0.QuadPart != 0) {
        LARGE_INTEGER t_inj1{};
        QueryPerformanceCounter(&t_inj1);
        uint32_t us = static_cast<uint32_t>(((t_inj1.QuadPart - t_inj0.QuadPart) * 1000000LL) / g_qpc_freq);
        g_last_inject_us.store(us, std::memory_order_relaxed);
    }

    e.last_vc_seq = yuv_seq;
    e.dirty_after_decode = false;
    uint64_t now_ms = GetTickCount64();
    if (!tv_ptr || e.bink == tv_ptr) {
        g_tv_last_injected_seq.store(yuv_seq, std::memory_order_relaxed);
        g_tv_inject_count.fetch_add(1, std::memory_order_relaxed);
        if (from_bink_decode) {
            g_tv_bink_seq.store(yuv_seq, std::memory_order_relaxed);
            g_last_bink_decode_ms.store(now_ms, std::memory_order_relaxed);
            g_tv_decode_count.fetch_add(1, std::memory_order_relaxed);
        }
    }
    g_last_bink_inject_ms.store(now_ms, std::memory_order_relaxed);

    if (!e.logged_inject) {
        e.logged_inject = true;
        g_perf_active_streams.fetch_add(1, std::memory_order_relaxed);
        BinkFramePlaneSet& ps = fb->Frames[fn];
        char msg[288];
        snprintf(msg, sizeof(msg),
                 "vc_console: 3D Bink TV injection ACTIVE (bink=%p mov=%uf SRC %ux%u -> Y=%ux%u(p=%u) cR=%ux%u(p=%u) fn=%d/%d)",
                 e.bink, e.mov_frames, src_w, src_h, y_w, y_h, ps.YPlane.BufferPitch,
                 c_w, c_h, ps.cRPlane.BufferPitch, fn, fb->TotalFrames);
        log_info(msg);
    }
}

void* hook_BinkOpenWithOptions(const char* name, const void* opts, uint32_t flags) {
    void* bink = g_orig_BinkOpenWithOptions ? g_orig_BinkOpenWithOptions(name, opts, flags) : nullptr;
    if (bink && g_bink_lock_init) {
        char safe_name[128] = {};
        if ((flags & 0x04800000u) == 0 && name && is_readable_ptr(name)) {
            size_t i = 0;
            for (; i < sizeof(safe_name) - 1; ++i) {
                char c = name[i];
                if (c == '\0') break;
                safe_name[i] = (c >= 32 && c < 127) ? c : '?';
            }
            safe_name[i] = '\0';
        }
        EnterCriticalSection(&g_bink_lock);
        if (BinkEntry* e = get_or_add_bink(bink)) {
            strncpy(e->name, safe_name, sizeof(e->name) - 1);
            e->fb = nullptr;
            e->last_vc_seq = -1;
            e->logged_inject = false;
        }
        LeaveCriticalSection(&g_bink_lock);

        char msg[224];
        snprintf(msg, sizeof(msg), "vc_console: BinkOpenWithOptions(bink=%p, flags=0x%x, name='%s')",
                 bink, flags, safe_name);
        log_info(msg);
    }
    return bink;
}

void hook_BinkRegisterFrameBuffers(void* bink, BinkFrameBuffers* set) {
    if (g_orig_BinkRegisterFrameBuffers) g_orig_BinkRegisterFrameBuffers(bink, set);
    if (bink && set && g_bink_lock_init) {
        uint32_t mov_w = 0, mov_h = 0, mov_frames = 0;
        if (is_readable_ptr(bink)) {
            const uint32_t* hdr = static_cast<const uint32_t*>(bink);
            mov_w = hdr[0]; mov_h = hdr[1]; mov_frames = hdr[2];
        }
        if (mov_frames == 198) {
            g_boot_198f_active.store(true, std::memory_order_relaxed);
            g_boot_198f_done.store(false, std::memory_order_relaxed);
            g_boot_198f_start_ms.store(GetTickCount64(), std::memory_order_relaxed);
        }
        EnterCriticalSection(&g_bink_lock);
        if (BinkEntry* e = get_or_add_bink(bink)) {
            e->fb = set;
            e->mov_frames = mov_frames;
            e->last_vc_seq = -1;
            e->dirty_after_decode = true;
            e->logged_inject = false;
            e->valid_slots_mask = 0;
            int32_t nf = (set->TotalFrames >= 1 && set->TotalFrames <= 3) ? set->TotalFrames : 0;
            for (int32_t f = 0; f < nf; ++f) {
                if (set->YABufferWidth >= 16 && set->YABufferHeight >= 16 &&
                    set->cRcBBufferWidth >= 8 && set->cRcBBufferHeight >= 8 &&
                    validate_plane_set_once(set->Frames[f], set->YABufferWidth, set->YABufferHeight,
                                            set->cRcBBufferWidth, set->cRcBBufferHeight)) {
                    e->valid_slots_mask |= static_cast<uint8_t>(1u << f);
                }
            }
        }
        LeaveCriticalSection(&g_bink_lock);

        char msg[288];
        snprintf(msg, sizeof(msg),
                 "vc_console: BinkRegisterFrameBuffers(bink=%p, mov=%ux%u/%uf, frames=%d, Y=%ux%u(p=%u), cRcB=%ux%u(p=%u/%u), A=%p)",
                 bink, mov_w, mov_h, mov_frames, set->TotalFrames,
                 set->YABufferWidth, set->YABufferHeight, set->Frames[0].YPlane.BufferPitch,
                 set->cRcBBufferWidth, set->cRcBBufferHeight,
                 set->Frames[0].cRPlane.BufferPitch, set->Frames[0].cBPlane.BufferPitch,
                 set->Frames[0].APlane.Buffer);
        log_info(msg);
    }
}

inline bool is_fast_path_bink(void* bink, uint32_t mov_frames) {
    if (!bink || !g_fast_bink_enabled.load(std::memory_order_relaxed)) return false;
    if (!is_tv_feed_active() || g_boot_198f_active.load(std::memory_order_relaxed)) return false;
    if (mov_frames == 198 || mov_frames < 30) return false;
    void* tv_ptr = g_tv_bink_ptr.load(std::memory_order_relaxed);
    if (tv_ptr) return bink == tv_ptr;
    // Fast-path ANY active 1080p TV Bink clip (including 150f/450f/900f clips!) once TV is attached!
    return g_tv_attached_handle >= 0;
}

void hook_BinkDoFrame(void* bink) {
    void* tv_ptr = g_tv_bink_ptr.load(std::memory_order_relaxed);
    if (tv_ptr && bink != tv_ptr) {
        if (g_orig_BinkDoFrame) g_orig_BinkDoFrame(bink);
        return;
    }
    if (bink && g_bink_lock_init && is_tv_feed_active()) {
        EnterCriticalSection(&g_bink_lock);
        if (BinkEntry* e = find_bink(bink)) {
            if (e->logged_inject && is_fast_path_bink(bink, e->mov_frames)) {
                inject_vc_frame_into_bink(*e, false);
                LeaveCriticalSection(&g_bink_lock);
                return;
            }
        }
        LeaveCriticalSection(&g_bink_lock);
    }
    if (g_orig_BinkDoFrame) g_orig_BinkDoFrame(bink);
    if (bink && g_bink_lock_init && is_tv_feed_active()) {
        EnterCriticalSection(&g_bink_lock);
        if (BinkEntry* e = find_bink(bink)) {
            e->dirty_after_decode = true;
            inject_vc_frame_into_bink(*e, false);
        }
        LeaveCriticalSection(&g_bink_lock);
    }
}

int32_t hook_BinkDoFrameAsyncMulti(void* bink, uint32_t* bink_threads, int32_t thread_count) {
    void* tv_ptr = g_tv_bink_ptr.load(std::memory_order_relaxed);
    if (tv_ptr && bink != tv_ptr) {
        return g_orig_BinkDoFrameAsyncMulti ? g_orig_BinkDoFrameAsyncMulti(bink, bink_threads, thread_count) : 1;
    }
    if (bink && g_bink_lock_init && is_tv_feed_active()) {
        EnterCriticalSection(&g_bink_lock);
        if (BinkEntry* e = find_bink(bink)) {
            if (e->logged_inject && is_fast_path_bink(bink, e->mov_frames)) {
                // Zero-Decode Fast Path: defer single-slot YUV laydown to BinkDoFrameAsyncWait (instant return here!)
                e->fast_decoded = true;
                LeaveCriticalSection(&g_bink_lock);
                return 1;
            }
            e->dirty_after_decode = true;
            e->fast_decoded = false;
        }
        LeaveCriticalSection(&g_bink_lock);
    }
    return g_orig_BinkDoFrameAsyncMulti ? g_orig_BinkDoFrameAsyncMulti(bink, bink_threads, thread_count) : 1;
}

int32_t hook_BinkDoFrameAsyncWait(void* bink, int32_t us) {
    void* tv_ptr = g_tv_bink_ptr.load(std::memory_order_relaxed);
    if (tv_ptr && bink != tv_ptr) {
        return g_orig_BinkDoFrameAsyncWait ? g_orig_BinkDoFrameAsyncWait(bink, us) : 1;
    }
    if (bink && g_bink_lock_init && is_tv_feed_active()) {
        EnterCriticalSection(&g_bink_lock);
        if (BinkEntry* e = find_bink(bink)) {
            if (e->fast_decoded) {
                e->fast_decoded = false;
                inject_vc_frame_into_bink(*e, false, true);
                LeaveCriticalSection(&g_bink_lock);
                return 1;
            }
        }
        LeaveCriticalSection(&g_bink_lock);
    }
    int32_t done = g_orig_BinkDoFrameAsyncWait ? g_orig_BinkDoFrameAsyncWait(bink, us) : 1;
    if (done != 0 && bink && g_bink_lock_init && is_tv_feed_active()) {
        EnterCriticalSection(&g_bink_lock);
        if (BinkEntry* e = find_bink(bink)) {
            inject_vc_frame_into_bink(*e, false, true);
        }
        LeaveCriticalSection(&g_bink_lock);
    }
    return done;
}

void hook_BinkGoto(void* bink, uint32_t frame, int32_t flags) {
    void* tv_ptr = g_tv_bink_ptr.load(std::memory_order_relaxed);
    if (tv_ptr && bink == tv_ptr && g_fast_bink_enabled.load(std::memory_order_relaxed) &&
        is_tv_feed_active() && !g_boot_198f_active.load(std::memory_order_relaxed)) {
        return; // Prevent GTA VI from seeking/resetting our locked TV Bink stream mid-gameplay!
    }
    if (g_orig_BinkGoto) g_orig_BinkGoto(bink, frame, flags);
}

void hook_BinkNextFrame(void* bink) {
    void* tv_ptr = g_tv_bink_ptr.load(std::memory_order_relaxed);
    if (tv_ptr && bink != tv_ptr) {
        if (g_orig_BinkNextFrame) g_orig_BinkNextFrame(bink);
        return;
    }
    if (bink && g_bink_3d_enabled.load(std::memory_order_relaxed) && is_tv_feed_active() &&
        is_readable_ptr(bink) && is_writable_ptr(static_cast<uint8_t*>(bink) + 0x20)) {
        uint32_t* hdr = static_cast<uint32_t*>(bink);
        uint32_t mov_frames = hdr[2];
        if (mov_frames >= 30 && mov_frames != 198) {
            hdr[8] |= 0x80u; // offset +0x20: BINKWILLLOOP
            if (tv_ptr && bink == tv_ptr && is_fast_path_bink(bink, mov_frames) &&
                g_last_bink_decode_ms.load(std::memory_order_relaxed) != 0) {
                // Single-slot ping-pong already flipped fb->FrameNum cleanly inside inject_vc_frame_into_bink!
                return;
            }
            if (is_fast_path_bink(bink, mov_frames) && mov_frames >= 60 && hdr[3] >= mov_frames - 4u) {
                hdr[3] = 2u; // offset +0x0C: bink->FrameNum (1-based)
            }
        }
    }
    if (g_orig_BinkNextFrame) g_orig_BinkNextFrame(bink);
}

int32_t hook_BinkShouldSkip(void* bink) {
    if (bink && g_fast_bink_enabled.load(std::memory_order_relaxed) &&
        is_tv_feed_active() && !g_boot_198f_active.load(std::memory_order_relaxed)) {
        void* tv_ptr = g_tv_bink_ptr.load(std::memory_order_relaxed);
        if (tv_ptr && bink == tv_ptr) {
            return 0; // Never let RAGE spin-skip frames on the locked TV stream!
        }
    }
    return g_orig_BinkShouldSkip ? g_orig_BinkShouldSkip(bink) : 0;
}

int32_t hook_BinkWait(void* bink) {
    // Lock-free 1:1 frame sync for the TV Bink stream (NEVER blocks GTA VI threads on g_bink_lock!)
    if (bink && g_fast_bink_enabled.load(std::memory_order_relaxed) &&
        is_tv_feed_active() && !g_boot_198f_active.load(std::memory_order_relaxed)) {
        void* tv_ptr = g_tv_bink_ptr.load(std::memory_order_relaxed);
        if (tv_ptr) {
            if (bink != tv_ptr) {
                g_other_binkwait_count.fetch_add(1, std::memory_order_relaxed);
                // CRITICAL: Pause background 1080p console-preview Bink streams while playing on the TV!
                // Those 2 invisible 1080p streams were consuming 100% of GTA VI's shared Bink decode thread
                // (throttling our TV Bink stream down to 2-8 FPS!). Never block the 198f boot clip.
                if (is_readable_ptr(bink)) {
                    uint32_t mf = static_cast<const uint32_t*>(bink)[2];
                    if (mf != 198 && mf >= 30) {
                        return 1; // "Wait — not ready yet" -> 0% CPU decode for invisible background clips!
                    }
                }
                return g_orig_BinkWait ? g_orig_BinkWait(bink) : 0;
            }
            g_tv_binkwait_count.fetch_add(1, std::memory_order_relaxed);
            boost_bink_thread_once();
            bool use_ui = g_launcher_active.load(std::memory_order_relaxed) || !(g_frame && g_frame->vc_ready);
            int32_t cur_seq = use_ui ? (0x40000000 + g_tv_ui_seq.load(std::memory_order_acquire))
                                     : g_frame->write_seq;
            // Compare against g_tv_bink_seq (NOT g_tv_last_injected_seq) so safety-net direct pushes
            // NEVER block RAGE from running BinkDoFrame -> BinkNextFrame -> GPU texture upload!
            int32_t last_bink_seq = g_tv_bink_seq.load(std::memory_order_relaxed);
            return (last_bink_seq != cur_seq) ? 0 : 1;
        }
        // Fallback before exact TV stream is locked: use TryEnterCriticalSection so GTA VI NEVER stalls!
        if (g_bink_lock_init && TryEnterCriticalSection(&g_bink_lock)) {
            BinkEntry* e = find_bink(bink);
            if (e && e->logged_inject && is_fast_path_bink(bink, e->mov_frames)) {
                bool use_ui = g_launcher_active.load(std::memory_order_relaxed) || !(g_frame && g_frame->vc_ready);
                int32_t cur_seq = use_ui ? (0x40000000 + g_tv_ui_seq.load(std::memory_order_acquire))
                                         : g_frame->write_seq;
                bool ready = (e->last_vc_seq != cur_seq);
                LeaveCriticalSection(&g_bink_lock);
                return ready ? 0 : 1;
            }
            LeaveCriticalSection(&g_bink_lock);
        }
    }
    return g_orig_BinkWait ? g_orig_BinkWait(bink) : 0;
}

void capture_tv_bink_if_matching(void* bink, const char* via, bool allow_cross_thread_hint) {
    if (!bink || !is_tv_feed_active()) return;
    uint32_t cap_tid = g_capture_bink_tid.load(std::memory_order_relaxed);
    bool match = (cap_tid != 0 && cap_tid == GetCurrentThreadId()) ||
                 (allow_cross_thread_hint && g_tv_bink_ptr.load(std::memory_order_relaxed) == nullptr && g_tv_attached_handle >= 0);
    if (!match) return;
    uint32_t mov_frames = is_readable_ptr(bink) ? static_cast<const uint32_t*>(bink)[2] : 0;
    if (mov_frames == 198 || mov_frames < 30) return; // never bind boot clip or empty stub
    void* prev = g_tv_bink_ptr.exchange(bink);
    if (prev != bink) {
        g_tv_last_injected_seq.store(-1, std::memory_order_relaxed);
        g_tv_bink_seq.store(-1, std::memory_order_relaxed);
        g_last_bink_decode_ms.store(0, std::memory_order_relaxed);
        g_tv_fb_ptr.store(nullptr, std::memory_order_release);
        g_perf_active_streams.store(1, std::memory_order_relaxed);
        calibrate_bink_yuv_matrix(bink);
        char msg[160];
        snprintf(msg, sizeof(msg), "vc_console: Locked exact TV Bink ptr=%p (mov=%uf) via %s — Fast Path ACTIVE",
                 bink, mov_frames, via);
        log_info(msg);
    }
}

void hook_BinkSetVolume(void* bink, uint32_t track_id, int32_t volume) {
    if (bink && is_tv_feed_active() && g_bink_lock_init) {
        bool log_now = false;
        EnterCriticalSection(&g_bink_lock);
        if (BinkEntry* e = find_bink(bink)) {
            if (!e->logged_vol) { e->logged_vol = true; log_now = true; }
        }
        LeaveCriticalSection(&g_bink_lock);
        if (log_now) {
            char msg[128];
            snprintf(msg, sizeof(msg), "vc_console: BinkSetVolume(bink=%p track=%u vol=%d)", bink, track_id, volume);
            log_info(msg);
        }
    }
    bool silent_probe = (volume >= 0 && volume <= 300);
    capture_tv_bink_if_matching(bink, "BinkSetVolume", silent_probe);
    if (g_orig_BinkSetVolume) g_orig_BinkSetVolume(bink, track_id, volume);
}

int32_t hook_BinkPause(void* bink, int32_t pause) {
    uint64_t until = g_pause_probe_until_ms.load(std::memory_order_acquire);
    bool in_probe = (until != 0 && GetTickCount64() <= until);
    if (in_probe && pause != 0 && bink) {
        capture_tv_bink_if_matching(bink, "BinkPauseProbe", true);
        g_pause_probe_until_ms.store(0, std::memory_order_release);
        // Swallow the synthetic probe pause so the TV stream never actually pauses for even 1 frame!
        return 0;
    }
    capture_tv_bink_if_matching(bink, "BinkPause", false);
    return g_orig_BinkPause ? g_orig_BinkPause(bink, pause) : 0;
}

void hook_BinkClose(void* bink) {
    if (bink && g_tv_bink_ptr.load(std::memory_order_relaxed) == bink) {
        g_tv_bink_ptr.store(nullptr);
        g_tv_fb_ptr.store(nullptr, std::memory_order_release);
        g_tv_last_injected_seq.store(-1, std::memory_order_relaxed);
        g_tv_bink_seq.store(-1, std::memory_order_relaxed);
        g_last_bink_decode_ms.store(0, std::memory_order_relaxed);
    }
    uint32_t closed_frames = 0;
    bool was_tracked = false;
    bool was_injected = false;
    if (bink && g_bink_lock_init) {
        EnterCriticalSection(&g_bink_lock);
        if (BinkEntry* e = find_bink(bink)) {
            closed_frames = e->mov_frames;
            was_tracked = true;
            was_injected = e->logged_inject;
            memset(e, 0, sizeof(*e));
        }
        LeaveCriticalSection(&g_bink_lock);
    }
    if (was_injected) {
        int32_t cur = g_perf_active_streams.fetch_sub(1, std::memory_order_relaxed);
        if (cur <= 1) g_perf_active_streams.store(0, std::memory_order_relaxed);
    }
    if (closed_frames == 198) {
        g_boot_198f_active.store(false, std::memory_order_relaxed);
        g_boot_198f_done.store(true, std::memory_order_relaxed);
    }
    if (was_tracked && is_tv_feed_active()) {
        char msg[128];
        snprintf(msg, sizeof(msg), "vc_console: BinkClose(bink=%p, mov=%uf)", bink, closed_frames);
        log_info(msg);
    }
    if (g_orig_BinkClose) g_orig_BinkClose(bink);
}

// Vodka runner (main exe) Win32 input IAT blocker — stops Enter/R/Esc/WASD/mouse from leaking into GTA VI console!
typedef SHORT (WINAPI *PFN_GetAsyncKeyState)(int vKey);
typedef SHORT (WINAPI *PFN_GetKeyState)(int nVirtKey);
typedef BOOL  (WINAPI *PFN_GetKeyboardState)(PBYTE lpKeyState);
typedef UINT  (WINAPI *PFN_GetRawInputBuffer)(PRAWINPUT pData, PUINT pcbSize, UINT cbSizeHeader);
typedef UINT  (WINAPI *PFN_GetRawInputData)(HRAWINPUT hRawInput, UINT uiCommand, LPVOID pData, PUINT pcbSize, UINT cbSizeHeader);

struct VodkaIatHook {
    void** slot;
    void* orig;
};
VodkaIatHook g_vodka_iat_hooks[8] = {};
int g_vodka_iat_count = 0;
bool g_vodka_iat_installed = false;

PFN_GetAsyncKeyState  g_orig_vodka_GetAsyncKeyState = nullptr;
PFN_GetKeyState       g_orig_vodka_GetKeyState = nullptr;
PFN_GetKeyboardState  g_orig_vodka_GetKeyboardState = nullptr;
PFN_GetRawInputBuffer g_orig_vodka_GetRawInputBuffer = nullptr;
PFN_GetRawInputData   g_orig_vodka_GetRawInputData = nullptr;

inline bool should_block_vodka_input() {
    return g_console_active.load(std::memory_order_relaxed) ||
           g_calib_active.load(std::memory_order_relaxed) ||
           g_launcher_active.load(std::memory_order_relaxed);
}

inline bool is_native_tv_play_vk(int vk) {
    return vk == VK_RETURN || vk == VK_SPACE || vk == VK_UP || vk == VK_DOWN ||
           vk == VK_LEFT || vk == VK_RIGHT || vk == 'F' || vk == 'W' ||
           vk == 'A' || vk == 'S' || vk == 'D' || vk == 'E';
}

SHORT WINAPI hook_vodka_GetAsyncKeyState(int vKey) {
    if (should_block_vodka_input()) return 0;
    if (g_tv_native_guard_active.load(std::memory_order_relaxed) && is_native_tv_play_vk(vKey)) return 0;
    return g_orig_vodka_GetAsyncKeyState ? g_orig_vodka_GetAsyncKeyState(vKey) : 0;
}

SHORT WINAPI hook_vodka_GetKeyState(int nVirtKey) {
    if (should_block_vodka_input()) return 0;
    if (g_tv_native_guard_active.load(std::memory_order_relaxed) && is_native_tv_play_vk(nVirtKey)) return 0;
    return g_orig_vodka_GetKeyState ? g_orig_vodka_GetKeyState(nVirtKey) : 0;
}

BOOL WINAPI hook_vodka_GetKeyboardState(PBYTE lpKeyState) {
    if (should_block_vodka_input()) {
        if (lpKeyState) memset(lpKeyState, 0, 256);
        return TRUE;
    }
    BOOL r = g_orig_vodka_GetKeyboardState ? g_orig_vodka_GetKeyboardState(lpKeyState) : FALSE;
    if (r && lpKeyState && g_tv_native_guard_active.load(std::memory_order_relaxed)) {
        static constexpr int kBlocked[] = { VK_RETURN, VK_SPACE, VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, 'F', 'W', 'A', 'S', 'D', 'E' };
        for (int bk : kBlocked) lpKeyState[bk] = 0;
    }
    return r;
}

void fire_menu_click(bool for_calib) {
    uint64_t now = GetTickCount64();
    uint64_t prev = g_menu_last_click_ms.load(std::memory_order_relaxed);
    if (now - prev < 140ULL) return;
    if (!g_menu_last_click_ms.compare_exchange_strong(prev, now)) return;
    if (for_calib) g_menu_lclick.store(true, std::memory_order_relaxed);
    else g_launcher_lclick.store(true, std::memory_order_relaxed);
}

void feed_menu_raw_mouse_packet(const RAWINPUT* raw, bool for_calib) {
    if (!raw || raw->header.dwType != RIM_TYPEMOUSE) return;
    if (raw->data.mouse.lLastX != 0 || raw->data.mouse.lLastY != 0) {
        g_menu_raw_mode.store(true, std::memory_order_relaxed);
        g_menu_last_raw_ms.store(GetTickCount64(), std::memory_order_relaxed);
        float w = (g_last_vw > 320.0f) ? g_last_vw : 1920.0f;
        float h = (g_last_vh > 200.0f) ? g_last_vh : 1080.0f;
        float nx = g_menu_mouse_nx.load(std::memory_order_relaxed) + static_cast<float>(raw->data.mouse.lLastX) / w;
        float ny = g_menu_mouse_ny.load(std::memory_order_relaxed) + static_cast<float>(raw->data.mouse.lLastY) / h;
        if (nx < 0.0f) nx = 0.0f;
        if (nx > 1.0f) nx = 1.0f;
        if (ny < 0.0f) ny = 0.0f;
        if (ny > 1.0f) ny = 1.0f;
        g_menu_mouse_nx.store(nx, std::memory_order_relaxed);
        g_menu_mouse_ny.store(ny, std::memory_order_relaxed);
        g_menu_mouse_valid.store(true, std::memory_order_relaxed);
    }
    if (raw->data.mouse.usButtonFlags & RI_MOUSE_LEFT_BUTTON_DOWN) {
        fire_menu_click(for_calib);
    }
}

void press_vc_mouse_button(int idx) {
    if (idx < 0 || idx >= 3) return;
    g_wnd_mb_down[idx].store(0x80, std::memory_order_relaxed);
    // 75ms latch guarantees >= 2 frames at 30 FPS Vice City so fast LMB/RMB taps never drop!
    g_mb_hold_until_ms[idx].store(GetTickCount64() + 75ULL, std::memory_order_relaxed);
    if (g_input && g_input->active) {
        g_input->mouse_buttons[idx] = 0x80;
    }
}

void release_vc_mouse_button(int idx) {
    if (idx < 0 || idx >= 3) return;
    g_wnd_mb_down[idx].store(0x00, std::memory_order_relaxed);
    if (g_input && g_input->active &&
        GetTickCount64() >= g_mb_hold_until_ms[idx].load(std::memory_order_relaxed)) {
        g_input->mouse_buttons[idx] = 0x00;
    }
}

void feed_vc_raw_mouse_packet(const RAWINPUT* raw) {
    if (!raw || raw->header.dwType != RIM_TYPEMOUSE || !g_input || !g_input->active) return;
    if (raw->data.mouse.lLastX != 0) {
        InterlockedExchangeAdd(reinterpret_cast<volatile LONG*>(&g_input->mouse_dx), raw->data.mouse.lLastX);
    }
    if (raw->data.mouse.lLastY != 0) {
        InterlockedExchangeAdd(reinterpret_cast<volatile LONG*>(&g_input->mouse_dy), raw->data.mouse.lLastY);
    }
    USHORT bf = raw->data.mouse.usButtonFlags;
    if (bf & RI_MOUSE_LEFT_BUTTON_DOWN)   press_vc_mouse_button(0);
    if (bf & RI_MOUSE_LEFT_BUTTON_UP)     release_vc_mouse_button(0);
    if (bf & RI_MOUSE_RIGHT_BUTTON_DOWN)  press_vc_mouse_button(1);
    if (bf & RI_MOUSE_RIGHT_BUTTON_UP)    release_vc_mouse_button(1);
    if (bf & RI_MOUSE_MIDDLE_BUTTON_DOWN) press_vc_mouse_button(2);
    if (bf & RI_MOUSE_MIDDLE_BUTTON_UP)   release_vc_mouse_button(2);
    if (bf & RI_MOUSE_WHEEL) {
        InterlockedExchangeAdd(reinterpret_cast<volatile LONG*>(&g_input->mouse_dz),
                               static_cast<SHORT>(raw->data.mouse.usButtonData));
    }
}

UINT WINAPI hook_vodka_GetRawInputBuffer(PRAWINPUT pData, PUINT pcbSize, UINT cbSizeHeader) {
    if (should_block_vodka_input()) {
        // Drain pending raw input so it doesn't leak to GTA VI, AND route mouse packets to our menu OR active embedded game!
        if (g_orig_vodka_GetRawInputBuffer && pData && pcbSize) {
            UINT cnt = g_orig_vodka_GetRawInputBuffer(pData, pcbSize, cbSizeHeader);
            bool calib = g_calib_active.load(std::memory_order_relaxed);
            bool launcher = g_launcher_active.load(std::memory_order_relaxed);
            bool vc_on = g_console_active.load(std::memory_order_relaxed);
            if (cnt > 0 && cnt != static_cast<UINT>(-1)) {
                PRAWINPUT cur = pData;
                for (UINT i = 0; i < cnt; ++i) {
                    if (!cur || cur->header.dwSize < sizeof(RAWINPUTHEADER)) break;
                    if (calib || launcher) {
                        feed_menu_raw_mouse_packet(cur, calib);
                    } else if (vc_on) {
                        feed_vc_raw_mouse_packet(cur);
                    }
                    uintptr_t next_addr = (reinterpret_cast<uintptr_t>(cur) + cur->header.dwSize + 7u) & ~static_cast<uintptr_t>(7u);
                    cur = reinterpret_cast<PRAWINPUT>(next_addr);
                }
            }
        }
        return 0;
    }
    return g_orig_vodka_GetRawInputBuffer ? g_orig_vodka_GetRawInputBuffer(pData, pcbSize, cbSizeHeader) : 0;
}

UINT WINAPI hook_vodka_GetRawInputData(HRAWINPUT hRawInput, UINT uiCommand, LPVOID pData, PUINT pcbSize, UINT cbSizeHeader) {
    if (should_block_vodka_input()) {
        bool calib = g_calib_active.load(std::memory_order_relaxed);
        bool launcher = g_launcher_active.load(std::memory_order_relaxed);
        bool vc_on = g_console_active.load(std::memory_order_relaxed);
        if (g_orig_vodka_GetRawInputData && uiCommand == RID_INPUT && (calib || launcher || vc_on)) {
            uint8_t tmp[128] = {};
            UINT tsz = sizeof(tmp);
            UINT got = g_orig_vodka_GetRawInputData(hRawInput, RID_INPUT, tmp, &tsz, sizeof(RAWINPUTHEADER));
            if (got >= sizeof(RAWINPUTHEADER) && got != static_cast<UINT>(-1)) {
                const auto* raw = reinterpret_cast<const RAWINPUT*>(tmp);
                if (calib || launcher) feed_menu_raw_mouse_packet(raw, calib);
                else if (vc_on) feed_vc_raw_mouse_packet(raw);
            }
        }
        if (pData && pcbSize && *pcbSize > 0) memset(pData, 0, *pcbSize);
        if (pcbSize) *pcbSize = 0;
        return 0;
    }
    return g_orig_vodka_GetRawInputData ? g_orig_vodka_GetRawInputData(hRawInput, uiCommand, pData, pcbSize, cbSizeHeader) : 0;
}

void install_vodka_input_iat_hooks() {
    if (g_vodka_iat_installed) return;
    HMODULE exe = GetModuleHandleW(nullptr);
    if (!exe) return;
    auto* base = reinterpret_cast<uint8_t*>(exe);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;
    auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress || !dir.Size) return;

    auto* desc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress);
    for (; desc->Name; ++desc) {
        const char* dll = reinterpret_cast<const char*>(base + desc->Name);
        if (_stricmp(dll, "user32.dll") != 0) continue;
        auto* oft = reinterpret_cast<IMAGE_THUNK_DATA*>(base + (desc->OriginalFirstThunk ? desc->OriginalFirstThunk : desc->FirstThunk));
        auto* ft  = reinterpret_cast<IMAGE_THUNK_DATA*>(base + desc->FirstThunk);
        for (; oft->u1.AddressOfData; ++oft, ++ft) {
            if (IMAGE_SNAP_BY_ORDINAL(oft->u1.Ordinal)) continue;
            auto* ibn = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + oft->u1.AddressOfData);
            const char* fn = reinterpret_cast<const char*>(ibn->Name);
            void* detour = nullptr;
            void** orig_out = nullptr;
            if (strcmp(fn, "GetAsyncKeyState") == 0) {
                detour = reinterpret_cast<void*>(hook_vodka_GetAsyncKeyState);
                orig_out = reinterpret_cast<void**>(&g_orig_vodka_GetAsyncKeyState);
            } else if (strcmp(fn, "GetKeyState") == 0) {
                detour = reinterpret_cast<void*>(hook_vodka_GetKeyState);
                orig_out = reinterpret_cast<void**>(&g_orig_vodka_GetKeyState);
            } else if (strcmp(fn, "GetKeyboardState") == 0) {
                detour = reinterpret_cast<void*>(hook_vodka_GetKeyboardState);
                orig_out = reinterpret_cast<void**>(&g_orig_vodka_GetKeyboardState);
            } else if (strcmp(fn, "GetRawInputBuffer") == 0) {
                detour = reinterpret_cast<void*>(hook_vodka_GetRawInputBuffer);
                orig_out = reinterpret_cast<void**>(&g_orig_vodka_GetRawInputBuffer);
            } else if (strcmp(fn, "GetRawInputData") == 0) {
                detour = reinterpret_cast<void*>(hook_vodka_GetRawInputData);
                orig_out = reinterpret_cast<void**>(&g_orig_vodka_GetRawInputData);
            }
            if (detour && g_vodka_iat_count < 8) {
                void** slot = reinterpret_cast<void**>(&ft->u1.Function);
                void* cur = *slot;
                if (cur && cur != detour) {
                    DWORD old_prot = 0;
                    if (VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old_prot)) {
                        if (orig_out && !*orig_out) *orig_out = cur;
                        *slot = detour;
                        VirtualProtect(slot, sizeof(void*), old_prot, &old_prot);
                        g_vodka_iat_hooks[g_vodka_iat_count++] = {slot, cur};
                    }
                }
            }
        }
    }
    g_vodka_iat_installed = (g_vodka_iat_count > 0);
    if (g_vodka_iat_installed) {
        char msg[128];
        snprintf(msg, sizeof(msg), "vc_console: Installed %d host input IAT blockers (Enter/R/WASD/mouse isolated)", g_vodka_iat_count);
        log_info(msg);
    }
}

void remove_vodka_input_iat_hooks() {
    if (!g_vodka_iat_installed) return;
    for (int i = 0; i < g_vodka_iat_count; ++i) {
        void** slot = g_vodka_iat_hooks[i].slot;
        void* orig = g_vodka_iat_hooks[i].orig;
        if (slot && orig) {
            DWORD old_prot = 0;
            if (VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old_prot)) {
                *slot = orig;
                VirtualProtect(slot, sizeof(void*), old_prot, &old_prot);
            }
        }
    }
    g_vodka_iat_count = 0;
    g_vodka_iat_installed = false;
}

bool patch_iat_slot(uint64_t rva, void* detour, void** out_orig) {
    if (!g_game_base) return false;
    void** slot = reinterpret_cast<void**>(g_game_base + rva);
    if (!is_readable_ptr(slot)) return false;
    void* cur = *slot;
    if (!cur || cur == detour) return false;
    DWORD old_prot = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old_prot)) return false;
    if (out_orig && !*out_orig) *out_orig = cur;
    *slot = detour;
    VirtualProtect(slot, sizeof(void*), old_prot, &old_prot);
    return true;
}

void restore_iat_slot(uint64_t rva, void* orig) {
    if (!g_game_base || !orig) return;
    void** slot = reinterpret_cast<void**>(g_game_base + rva);
    if (!is_readable_ptr(slot)) return;
    DWORD old_prot = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old_prot)) return;
    *slot = orig;
    VirtualProtect(slot, sizeof(void*), old_prot, &old_prot);
}

void install_bink_iat_hooks() {
    if (g_bink_hooks_installed) return;
    vise_target_image_info_v1 img{};
    img.size = sizeof(img);
    if (g_host.target_image(&img) != VISE_OK || img.base_address == 0 || img.image_size <= 0x6794278ULL) {
        return; // Offline host or unmatched build: cleanly skip
    }
    g_game_base = img.base_address;
    int n = 0;
    n += patch_iat_slot(kRvaBinkOpenWithOptions,      reinterpret_cast<void*>(hook_BinkOpenWithOptions),      reinterpret_cast<void**>(&g_orig_BinkOpenWithOptions)) ? 1 : 0;
    n += patch_iat_slot(kRvaBinkPause,                reinterpret_cast<void*>(hook_BinkPause),                reinterpret_cast<void**>(&g_orig_BinkPause)) ? 1 : 0;
    n += patch_iat_slot(kRvaBinkRegisterFrameBuffers, reinterpret_cast<void*>(hook_BinkRegisterFrameBuffers), reinterpret_cast<void**>(&g_orig_BinkRegisterFrameBuffers)) ? 1 : 0;
    n += patch_iat_slot(kRvaBinkSetVolume,            reinterpret_cast<void*>(hook_BinkSetVolume),            reinterpret_cast<void**>(&g_orig_BinkSetVolume)) ? 1 : 0;
    n += patch_iat_slot(kRvaBinkShouldSkip,           reinterpret_cast<void*>(hook_BinkShouldSkip),           reinterpret_cast<void**>(&g_orig_BinkShouldSkip)) ? 1 : 0;
    n += patch_iat_slot(kRvaBinkDoFrame,              reinterpret_cast<void*>(hook_BinkDoFrame),              reinterpret_cast<void**>(&g_orig_BinkDoFrame)) ? 1 : 0;
    n += patch_iat_slot(kRvaBinkDoFrameAsyncMulti,    reinterpret_cast<void*>(hook_BinkDoFrameAsyncMulti),    reinterpret_cast<void**>(&g_orig_BinkDoFrameAsyncMulti)) ? 1 : 0;
    n += patch_iat_slot(kRvaBinkDoFrameAsyncWait,     reinterpret_cast<void*>(hook_BinkDoFrameAsyncWait),     reinterpret_cast<void**>(&g_orig_BinkDoFrameAsyncWait)) ? 1 : 0;
    n += patch_iat_slot(kRvaBinkGoto,                 reinterpret_cast<void*>(hook_BinkGoto),                 reinterpret_cast<void**>(&g_orig_BinkGoto)) ? 1 : 0;
    n += patch_iat_slot(kRvaBinkNextFrame,            reinterpret_cast<void*>(hook_BinkNextFrame),            reinterpret_cast<void**>(&g_orig_BinkNextFrame)) ? 1 : 0;
    n += patch_iat_slot(kRvaBinkWait,                 reinterpret_cast<void*>(hook_BinkWait),                 reinterpret_cast<void**>(&g_orig_BinkWait)) ? 1 : 0;
    n += patch_iat_slot(kRvaBinkClose,                reinterpret_cast<void*>(hook_BinkClose),                reinterpret_cast<void**>(&g_orig_BinkClose)) ? 1 : 0;
    g_bink_hooks_count = n;
    g_bink_hooks_installed = (n > 0);
    char msg[128];
    snprintf(msg, sizeof(msg), "vc_console: Installed %d/12 Bink2Scarlett IAT hooks (base=0x%llx)", n,
             static_cast<unsigned long long>(g_game_base));
    log_info(msg);
}

void remove_bink_iat_hooks() {
    if (!g_bink_hooks_installed) return;
    restore_iat_slot(kRvaBinkOpenWithOptions,      reinterpret_cast<void*>(g_orig_BinkOpenWithOptions));
    restore_iat_slot(kRvaBinkPause,                reinterpret_cast<void*>(g_orig_BinkPause));
    restore_iat_slot(kRvaBinkRegisterFrameBuffers, reinterpret_cast<void*>(g_orig_BinkRegisterFrameBuffers));
    restore_iat_slot(kRvaBinkSetVolume,            reinterpret_cast<void*>(g_orig_BinkSetVolume));
    restore_iat_slot(kRvaBinkShouldSkip,           reinterpret_cast<void*>(g_orig_BinkShouldSkip));
    restore_iat_slot(kRvaBinkDoFrame,              reinterpret_cast<void*>(g_orig_BinkDoFrame));
    restore_iat_slot(kRvaBinkDoFrameAsyncMulti,    reinterpret_cast<void*>(g_orig_BinkDoFrameAsyncMulti));
    restore_iat_slot(kRvaBinkDoFrameAsyncWait,     reinterpret_cast<void*>(g_orig_BinkDoFrameAsyncWait));
    restore_iat_slot(kRvaBinkGoto,                 reinterpret_cast<void*>(g_orig_BinkGoto));
    restore_iat_slot(kRvaBinkNextFrame,            reinterpret_cast<void*>(g_orig_BinkNextFrame));
    restore_iat_slot(kRvaBinkWait,                 reinterpret_cast<void*>(g_orig_BinkWait));
    restore_iat_slot(kRvaBinkClose,                reinterpret_cast<void*>(g_orig_BinkClose));
    g_bink_hooks_installed = false;
    g_bink_hooks_count = 0;
    g_boot_198f_active.store(false, std::memory_order_relaxed);
}

bool ensure_ipc() {
    if (!g_frame) {
        g_frame_map = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                         static_cast<DWORD>(sizeof(VcFrameShm)), VC_IPC_FRAME_MAP_NAME);
        if (g_frame_map) {
            g_frame = static_cast<VcFrameShm*>(MapViewOfFile(g_frame_map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(VcFrameShm)));
            if (g_frame) {
                memset(g_frame, 0, offsetof(VcFrameShm, pixels));
                g_frame->magic = VC_IPC_FRAME_MAGIC;
                g_frame->version = VC_IPC_VERSION;
            }
        }
    }
    if (!g_input) {
        g_input_map = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                         static_cast<DWORD>(sizeof(VcInputShm)), VC_IPC_INPUT_MAP_NAME);
        if (g_input_map) {
            g_input = static_cast<VcInputShm*>(MapViewOfFile(g_input_map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(VcInputShm)));
            if (g_input) {
                memset(g_input, 0, sizeof(VcInputShm));
                g_input->magic = VC_IPC_INPUT_MAGIC;
                g_input->version = VC_IPC_VERSION;
            }
        }
    }
    return g_frame != nullptr && g_input != nullptr;
}

void close_ipc() {
    if (g_frame) { UnmapViewOfFile(g_frame); g_frame = nullptr; }
    if (g_input) { UnmapViewOfFile(g_input); g_input = nullptr; }
    if (g_frame_map) { CloseHandle(g_frame_map); g_frame_map = nullptr; }
    if (g_input_map) { CloseHandle(g_input_map); g_input_map = nullptr; }
}

// --- Native helpers ---
bool is_gameplay_cam_rendering() {
    if (!g_has_natives) return true;
    vise::game::NativeInvoker inv(g_host);
    return inv.call<bool>(vise::natives::CAMERA::IS_GAMEPLAY_CAM_RENDERING);
}

vise::Vec3 get_final_rendered_cam_coord() {
    if (!g_has_natives) return {};
    vise::game::NativeInvoker inv(g_host);
    return inv.call<vise::Vec3>(vise::natives::CAMERA::GET_FINAL_RENDERED_CAM_COORD);
}

vise::Vec3 get_final_rendered_cam_rot() {
    if (!g_has_natives) return {};
    vise::game::NativeInvoker inv(g_host);
    return inv.call<vise::Vec3>(vise::natives::CAMERA::GET_FINAL_RENDERED_CAM_ROT, 2);
}

float get_final_rendered_cam_fov() {
    if (!g_has_natives) return 50.0f;
    vise::game::NativeInvoker inv(g_host);
    return inv.call<float>(vise::natives::CAMERA::GET_FINAL_RENDERED_CAM_FOV);
}

void clear_wnd_vk_down() {
    for (int i = 0; i < 256; ++i) {
        g_wnd_vk_down[i].store(0, std::memory_order_relaxed);
        g_vk_hold_until_ms[i].store(0, std::memory_order_relaxed);
    }
    for (int b = 0; b < 3; ++b) {
        g_wnd_mb_down[b].store(0, std::memory_order_relaxed);
        g_mb_hold_until_ms[b].store(0, std::memory_order_relaxed);
    }
    g_hud_btn_hovered.store(-1, std::memory_order_relaxed);
}

void ensure_vc_job() {
    if (g_vc_job) return;
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (!job) return;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli{};
    jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (SetInformationJobObject(job, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli))) {
        g_vc_job = job;
    } else {
        CloseHandle(job);
    }
}

void lock_tv_script_camera(const vise::Vec3& pos, const vise::Vec3& rot, float fov) {
    if (!g_has_natives) return;
    vise::game::Player player(g_host);
    vise::NativeHandle ped = player.ped_handle();
    if (ped.valid() && !g_ped_frozen) {
        vise::game::Entity(g_host, ped).freeze_entity_position(true);
        g_frozen_ped = ped;
        g_ped_frozen = true;
    }
    if (g_script_cam == 0) {
        float safe_fov = (fov >= 10.0f && fov <= 120.0f) ? fov : 50.0f;
        vise::game::Camera cam(g_host);
        int32_t c = cam.create_camera_with_params(vise::game::Camera::kCamDefaultAnimated, pos, rot, safe_fov, true, 2);
        if (c != 0) {
            g_script_cam = c;
            cam.set_active(c, true);
            cam.render_script_cams(true, false, 0, true, false, 0);
        }
    }
}

bool is_ped_indoors(vise::NativeHandle ped) {
    if (!g_has_natives || !ped.valid()) return false;
    vise::game::NativeInvoker inv(g_host);
    return inv.call<int32_t>(vise::natives::INTERIOR::GET_INTERIOR_FROM_ENTITY, ped) != 0;
}

uint32_t get_active_prompt_count() {
    if (!g_get_gameui) return 0;
    vise_gameui_api_v1 gui{};
    if (!g_get_gameui(&gui, static_cast<uint32_t>(sizeof(gui)))) return 0;
    if (!gui.available) return 0;
    if (gui.size < offsetof(vise_gameui_api_v1, prompt_stack_snapshot) + sizeof(void*)) return 0;
    if (!gui.prompt_stack_snapshot) return 0;
    vise_gameui_prompt_stack_v1 stack{};
    stack.size = sizeof(stack);
    if (gui.prompt_stack_snapshot(gui.ctx, 350u, &stack) != VISE_OK) return 0;
    return stack.count;
}

void auto_bind_console_cam_if_needed() {
    if (!g_has_natives) return;
    if (!is_gameplay_cam_rendering()) {
        vise::Vec3 fc = get_final_rendered_cam_coord();
        if (fc.x != 0.0f || fc.y != 0.0f || fc.z != 0.0f) {
            g_cfg.has_console_cam = 1;
            g_cfg.console_cam_x = fc.x;
            g_cfg.console_cam_y = fc.y;
            g_cfg.console_cam_z = fc.z;
            save_config();
            log_info("vc_console: Saved Jason's native console camera position");
        }
    }
}

// --- Game window finder & input capture subclass ---
struct FindWndCtx {
    DWORD pid;
    HWND best;
};

BOOL CALLBACK enum_windows_cb(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<FindWndCtx*>(lp);
    DWORD wpid = 0;
    GetWindowThreadProcessId(hwnd, &wpid);
    if (wpid != ctx->pid) return TRUE;
    if (!IsWindowVisible(hwnd)) return TRUE;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    if ((rc.right - rc.left) >= 320 && (rc.bottom - rc.top) >= 200) {
        ctx->best = hwnd;
        return FALSE;
    }
    return TRUE;
}

HWND find_host_window() {
    HWND fg = GetForegroundWindow();
    if (fg) {
        DWORD fpid = 0;
        GetWindowThreadProcessId(fg, &fpid);
        if (fpid == GetCurrentProcessId()) return fg;
    }
    FindWndCtx ctx{GetCurrentProcessId(), nullptr};
    EnumWindows(enum_windows_cb, reinterpret_cast<LPARAM>(&ctx));
    return ctx.best;
}

void handle_menu_raw_mouse(HWND, LPARAM lp, bool for_calib) {
    UINT sz = 0;
    GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, nullptr, &sz, sizeof(RAWINPUTHEADER));
    if (sz == 0 || sz > 128) return;
    uint8_t buf[128] = {};
    if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, buf, &sz, sizeof(RAWINPUTHEADER)) != sz) return;
    feed_menu_raw_mouse_packet(reinterpret_cast<const RAWINPUT*>(buf), for_calib);
}

uint8_t vk_to_dik(int vk);

inline uint32_t resolve_specific_vk(uint32_t vk, LPARAM lp) {
    if (vk == VK_SHIFT) {
        UINT sc = static_cast<UINT>((lp >> 16) & 0xFF);
        return (sc == 0x36) ? VK_RSHIFT : VK_LSHIFT;
    }
    if (vk == VK_CONTROL) {
        return (lp & (1 << 24)) ? VK_RCONTROL : VK_LCONTROL;
    }
    if (vk == VK_MENU) {
        return (lp & (1 << 24)) ? VK_RMENU : VK_LMENU;
    }
    return vk;
}

LRESULT CALLBACK host_wndproc_hook(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    bool vc_on = g_console_active.load();
    bool calib = g_calib_active.load();
    bool launcher = g_launcher_active.load();

    // Keybind capture mode inside the settings menu: swallow the very next key press!
    if (calib && g_rebind_slot.load(std::memory_order_relaxed) >= 0) {
        if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
            uint32_t vk = static_cast<uint32_t>(wp);
            bool first_press = ((lp & (1 << 30)) == 0);
            if (first_press) {
                if (vk == VK_ESCAPE) {
                    g_rebind_cancel.store(true);
                } else if (vk >= 8 && vk < 256) {
                    g_rebind_captured_vk.store(vk);
                }
            }
            return 0;
        }
        if (msg == WM_KEYUP || msg == WM_SYSKEYUP || msg == WM_CHAR) return 0;
    }

    // Always capture mod hotkeys cleanly when subclassed (debounced 300ms, customizable VK binds)
    if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
        uint32_t vk = static_cast<uint32_t>(wp);
        uint32_t spec_vk = resolve_specific_vk(vk, lp);
        bool first_press = ((lp & (1 << 30)) == 0);
        int slot = find_hotkey_slot(vk);
        if (slot >= 0) {
            if (first_press) trigger_hotkey_slot(slot);
            return 0;
        }
        if (vk < 256) {
            uint64_t hold_until = GetTickCount64() + 18ULL;
            g_wnd_vk_down[vk].store(1, std::memory_order_relaxed);
            g_vk_hold_until_ms[vk].store(hold_until, std::memory_order_relaxed);
            if (spec_vk < 256 && spec_vk != vk) {
                g_wnd_vk_down[spec_vk].store(1, std::memory_order_relaxed);
                g_vk_hold_until_ms[spec_vk].store(hold_until, std::memory_order_relaxed);
            }
            // ZERO-LATENCY SHM PUSH: forward keyboard presses to gta-vc.exe immediately (0 ms)
            // instead of waiting 33-50 ms for the next GTA VI script tick!
            if (vc_on && !calib && !launcher && g_input && g_input->active) {
                g_input->vk_keys[vk] = 0x80;
                if (spec_vk < 256) g_input->vk_keys[spec_vk] = 0x80;
                uint8_t sc = vk_to_dik(static_cast<int>(spec_vk));
                if (sc != 0) g_input->dik_keys[sc] = 0x80;
                InterlockedIncrement(reinterpret_cast<volatile LONG*>(&g_input->seq));
            }
        }
    } else if (msg == WM_KEYUP || msg == WM_SYSKEYUP) {
        uint32_t vk = static_cast<uint32_t>(wp);
        uint32_t spec_vk = resolve_specific_vk(vk, lp);
        if (vk < 256) {
            g_wnd_vk_down[vk].store(0, std::memory_order_relaxed);
            if (spec_vk < 256 && spec_vk != vk) {
                g_wnd_vk_down[spec_vk].store(0, std::memory_order_relaxed);
            }
            // Instant release in SHM once minimum 18ms tap latch has elapsed (eliminates 65-100ms sticky steering!)
            if (vc_on && !calib && !launcher && g_input && g_input->active && find_hotkey_slot(vk) < 0) {
                uint64_t now_ms = GetTickCount64();
                if (spec_vk < 256 && now_ms >= g_vk_hold_until_ms[spec_vk].load(std::memory_order_relaxed)) {
                    g_input->vk_keys[spec_vk] = 0x00;
                    if (spec_vk == vk) g_input->vk_keys[vk] = 0x00;
                    else if (vk == VK_SHIFT   && !g_wnd_vk_down[VK_LSHIFT].load(std::memory_order_relaxed)   && !g_wnd_vk_down[VK_RSHIFT].load(std::memory_order_relaxed))   g_input->vk_keys[VK_SHIFT] = 0x00;
                    else if (vk == VK_CONTROL && !g_wnd_vk_down[VK_LCONTROL].load(std::memory_order_relaxed) && !g_wnd_vk_down[VK_RCONTROL].load(std::memory_order_relaxed)) g_input->vk_keys[VK_CONTROL] = 0x00;
                    else if (vk == VK_MENU    && !g_wnd_vk_down[VK_LMENU].load(std::memory_order_relaxed)    && !g_wnd_vk_down[VK_RMENU].load(std::memory_order_relaxed))    g_input->vk_keys[VK_MENU] = 0x00;
                    uint8_t sc = vk_to_dik(static_cast<int>(spec_vk));
                    if (sc != 0) g_input->dik_keys[sc] = 0x00;
                    InterlockedIncrement(reinterpret_cast<volatile LONG*>(&g_input->seq));
                }
            }
        }
    } else if (msg == WM_KILLFOCUS) {
        clear_wnd_vk_down();
    }

    // Interactive Console Game Launcher input capture (when open and settings menu is closed)
    if (launcher && !calib) {
        if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
            uint32_t vk = static_cast<uint32_t>(wp);
            if (vk == VK_LEFT || vk == 'A' || vk == VK_UP)    { g_launcher_nav_delta.fetch_sub(1); return 0; }
            if (vk == VK_RIGHT || vk == 'D' || vk == VK_DOWN) { g_launcher_nav_delta.fetch_add(1); return 0; }
            if (vk == VK_RETURN || vk == VK_SPACE)            { g_launcher_confirm_req.store(true); return 0; }
            if (vk == VK_ESCAPE || vk == VK_BACK)             { g_launcher_close_req.store(true); return 0; }
            return 0;
        }
        if (msg == WM_KEYUP || msg == WM_SYSKEYUP || msg == WM_CHAR) return 0;
        if (msg == WM_MOUSEMOVE || msg == WM_LBUTTONDOWN) {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            float cw = static_cast<float>(rc.right - rc.left);
            float ch = static_cast<float>(rc.bottom - rc.top);
            if (cw > 1.0f && ch > 1.0f) {
                float nx = static_cast<float>(static_cast<int16_t>(LOWORD(lp))) / cw;
                float ny = static_cast<float>(static_cast<int16_t>(HIWORD(lp))) / ch;
                if (nx < 0.0f) nx = 0.0f;
                if (nx > 1.0f) nx = 1.0f;
                if (ny < 0.0f) ny = 0.0f;
                if (ny > 1.0f) ny = 1.0f;
                g_menu_mouse_nx.store(nx, std::memory_order_relaxed);
                g_menu_mouse_ny.store(ny, std::memory_order_relaxed);
                g_menu_mouse_valid.store(true, std::memory_order_relaxed);
            }
            if (msg == WM_LBUTTONDOWN) {
                fire_menu_click(false);
            }
            return 0;
        }
        if (msg == WM_INPUT) {
            handle_menu_raw_mouse(hwnd, lp, false);
            return 0;
        }
        if (msg == WM_LBUTTONUP || msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP) {
            return 0;
        }
    }

    // Interactive GUI Settings Menu input capture with normalized 0..1 mouse coordinates
    if (calib) {
        if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
            uint32_t vk = static_cast<uint32_t>(wp);
            if (vk == VK_UP)     { g_menu_nav_delta.fetch_sub(1); return 0; }
            if (vk == VK_DOWN)   { g_menu_nav_delta.fetch_add(1); return 0; }
            if (vk == VK_LEFT)   { g_menu_adj_delta.store(-1); return 0; }
            if (vk == VK_RIGHT)  { g_menu_adj_delta.store(1); return 0; }
            if (vk == VK_TAB)    { g_menu_tab.store(g_menu_tab.load() ? 0 : 1); g_menu_sel.store(0); return 0; }
            if (vk == VK_RETURN || vk == VK_SPACE) { g_menu_adj_delta.store(2); return 0; }
            if (vk == VK_ESCAPE) { g_menu_close_req.store(true); return 0; }
            return 0;
        }
        if (msg == WM_KEYUP || msg == WM_SYSKEYUP || msg == WM_CHAR) return 0;
        if (msg == WM_MOUSEMOVE || msg == WM_LBUTTONDOWN) {
            bool raw_active = g_menu_raw_mode.load(std::memory_order_relaxed) &&
                              ((GetTickCount64() - g_menu_last_raw_ms.load(std::memory_order_relaxed)) < 800ULL);
            if (!raw_active) {
                RECT rc{};
                GetClientRect(hwnd, &rc);
                float cw = static_cast<float>(rc.right - rc.left);
                float ch = static_cast<float>(rc.bottom - rc.top);
                if (cw > 1.0f && ch > 1.0f) {
                    int16_t cx = static_cast<int16_t>(LOWORD(lp));
                    int16_t cy = static_cast<int16_t>(HIWORD(lp));
                    bool pinned = (std::abs(cx - static_cast<int>(cw) / 2) <= 3 && std::abs(cy - static_cast<int>(ch) / 2) <= 3);
                    if (!pinned || !g_menu_mouse_valid.load(std::memory_order_relaxed)) {
                        float nx = static_cast<float>(cx) / cw;
                        float ny = static_cast<float>(cy) / ch;
                        if (nx < 0.0f) nx = 0.0f;
                        if (nx > 1.0f) nx = 1.0f;
                        if (ny < 0.0f) ny = 0.0f;
                        if (ny > 1.0f) ny = 1.0f;
                        g_menu_mouse_nx.store(nx, std::memory_order_relaxed);
                        g_menu_mouse_ny.store(ny, std::memory_order_relaxed);
                        g_menu_mouse_valid.store(true, std::memory_order_relaxed);
                    }
                }
            }
            if (msg == WM_LBUTTONDOWN) {
                fire_menu_click(true);
            }
            return 0;
        }
        if (msg == WM_INPUT) {
            handle_menu_raw_mouse(hwnd, lp, true);
            return 0;
        }
        if (msg == WM_LBUTTONUP || msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP) {
            return 0;
        }
    }

    // While a game is running on Jason's TV, swallow GTA VI inputs and forward to the active game
    if (vc_on && !calib && !launcher) {
        if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN || msg == WM_KEYUP || msg == WM_SYSKEYUP || msg == WM_CHAR) {
            return 0;
        }
        if (g_input) {
            switch (msg) {
                case WM_INPUT: {
                    UINT sz = 0;
                    GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, nullptr, &sz, sizeof(RAWINPUTHEADER));
                    if (sz > 0 && sz <= 128) {
                        uint8_t buf[128] = {};
                        if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, buf, &sz, sizeof(RAWINPUTHEADER)) == sz) {
                            feed_vc_raw_mouse_packet(reinterpret_cast<const RAWINPUT*>(buf));
                        }
                    }
                    return 0;
                }
                case WM_MOUSEMOVE: {
                    int32_t mx = static_cast<int16_t>(LOWORD(lp));
                    int32_t my = static_cast<int16_t>(HIWORD(lp));
                    RECT rc{};
                    GetClientRect(hwnd, &rc);
                    float cw = static_cast<float>(rc.right - rc.left);
                    float ch = static_cast<float>(rc.bottom - rc.top);
                    if (cw > 1.0f && ch > 1.0f) {
                        float nx = static_cast<float>(mx) / cw;
                        float ny = static_cast<float>(my) / ch;
                        if (nx < 0.0f) nx = 0.0f;
                        if (nx > 1.0f) nx = 1.0f;
                        if (ny < 0.0f) ny = 0.0f;
                        if (ny > 1.0f) ny = 1.0f;
                        g_hud_mouse_nx.store(nx, std::memory_order_relaxed);
                        g_hud_mouse_ny.store(ny, std::memory_order_relaxed);
                        // Map cursor position into 0..10000 for DX11/Unity UI clicking (TV rect or Fullscreen)
                        float gx = nx, gy = ny;
                        if (!g_fullscreen_now.load(std::memory_order_relaxed) && g_cfg.tv_w > 0.05f && g_cfg.tv_h > 0.05f) {
                            gx = (nx - g_cfg.tv_x) / g_cfg.tv_w;
                            gy = (ny - g_cfg.tv_y) / g_cfg.tv_h;
                            if (gx < 0.0f) gx = 0.0f;
                            if (gx > 1.0f) gx = 1.0f;
                            if (gy < 0.0f) gy = 0.0f;
                            if (gy > 1.0f) gy = 1.0f;
                        }
                        g_input->reserved[1] = static_cast<uint32_t>(gx * 10000.0f);
                        g_input->reserved[2] = static_cast<uint32_t>(gy * 10000.0f);
                        g_input->reserved[3] = 1u;
                        float vx = nx * g_last_vw;
                        float vy = ny * g_last_vh;
                        int hov = -1;
                        for (int bi = 0; bi < 2; ++bi) {
                            const auto& r = g_hud_btn_rect[bi];
                            if (r.w > 1.0f && r.h > 1.0f &&
                                vx >= r.x && vx <= r.x + r.w && vy >= r.y && vy <= r.y + r.h) {
                                hov = bi;
                                break;
                            }
                        }
                        g_hud_btn_hovered.store(hov, std::memory_order_relaxed);
                    }
                    if (g_have_last_mouse) {
                        InterlockedExchangeAdd(reinterpret_cast<volatile LONG*>(&g_input->mouse_dx), mx - g_last_mouse_x);
                        InterlockedExchangeAdd(reinterpret_cast<volatile LONG*>(&g_input->mouse_dy), my - g_last_mouse_y);
                    }
                    g_last_mouse_x = mx;
                    g_last_mouse_y = my;
                    g_have_last_mouse = true;
                    g_input->cursor_x = mx;
                    g_input->cursor_y = my;
                    return 0;
                }
                case WM_LBUTTONDOWN: press_vc_mouse_button(0);   return 0;
                case WM_LBUTTONUP:   release_vc_mouse_button(0); return 0;
                case WM_RBUTTONDOWN: press_vc_mouse_button(1);   return 0;
                case WM_RBUTTONUP:   release_vc_mouse_button(1); return 0;
                case WM_MBUTTONDOWN: press_vc_mouse_button(2);   return 0;
                case WM_MBUTTONUP:   release_vc_mouse_button(2); return 0;
                case WM_MOUSEWHEEL:
                    InterlockedExchangeAdd(reinterpret_cast<volatile LONG*>(&g_input->mouse_dz), GET_WHEEL_DELTA_WPARAM(wp));
                    return 0;
                default:
                    break;
            }
        }
    }

    // Block GTA VI's built-in console games (Street Trash III / Time Jackers / Tenebrae Lux) while sitting at TV!
    if (!vc_on && !calib && !launcher && g_tv_native_guard_active.load(std::memory_order_relaxed)) {
        if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN || msg == WM_KEYUP || msg == WM_SYSKEYUP) {
            if (is_native_tv_play_vk(static_cast<int>(wp))) return 0;
        }
        if (msg == WM_CHAR) {
            wchar_t ch = static_cast<wchar_t>(wp);
            if (ch == L'\r' || ch == L' ' || ch == L'f' || ch == L'F' || ch == L'e' || ch == L'E') return 0;
        }
    }

    if (g_orig_game_wndproc) {
        return g_game_wndproc_unicode ? CallWindowProcW(g_orig_game_wndproc, hwnd, msg, wp, lp)
                                      : CallWindowProcA(g_orig_game_wndproc, hwnd, msg, wp, lp);
    }
    return g_game_wndproc_unicode ? DefWindowProcW(hwnd, msg, wp, lp) : DefWindowProcA(hwnd, msg, wp, lp);
}

void install_game_wndproc() {
    if (g_game_hwnd) return;
    HWND hwnd = find_host_window();
    if (!hwnd) return;
    g_game_hwnd = hwnd;
    g_game_wndproc_unicode = (IsWindowUnicode(hwnd) != FALSE);
    LONG_PTR prev = g_game_wndproc_unicode
        ? SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(host_wndproc_hook))
        : SetWindowLongPtrA(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(host_wndproc_hook));
    if (prev && reinterpret_cast<WNDPROC>(prev) != host_wndproc_hook) {
        g_orig_game_wndproc = reinterpret_cast<WNDPROC>(prev);
    }
    g_have_last_mouse = false;

    if (!g_raw_input_registered) {
        RAWINPUTDEVICE rid{};
        rid.usUsagePage = 0x01; // Generic Desktop
        rid.usUsage = 0x02;     // Mouse
        rid.dwFlags = 0;
        rid.hwndTarget = hwnd;
        if (RegisterRawInputDevices(&rid, 1, sizeof(rid))) {
            g_raw_input_registered = true;
        }
    }
}

void remove_game_wndproc() {
    if (g_game_hwnd && g_orig_game_wndproc && IsWindow(g_game_hwnd)) {
        if (g_game_wndproc_unicode)
            SetWindowLongPtrW(g_game_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_orig_game_wndproc));
        else
            SetWindowLongPtrA(g_game_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_orig_game_wndproc));
    }
    g_game_hwnd = nullptr;
    g_orig_game_wndproc = nullptr;
    g_have_last_mouse = false;
}

uint8_t vk_to_dik(int vk) {
    switch (vk) {
        case VK_UP:       return DIK_UP;
        case VK_DOWN:     return DIK_DOWN;
        case VK_LEFT:     return DIK_LEFT;
        case VK_RIGHT:    return DIK_RIGHT;
        case VK_LSHIFT:   return DIK_LSHIFT;
        case VK_RSHIFT:   return DIK_RSHIFT;
        case VK_SHIFT:    return DIK_LSHIFT;
        case VK_LCONTROL: return DIK_LCTRL;
        case VK_RCONTROL: return 0x9D;
        case VK_CONTROL:  return DIK_LCTRL;
        case VK_LMENU:    return DIK_LALT;
        case VK_RMENU:    return 0xB8;
        case VK_MENU:     return DIK_LALT;
        case VK_HOME:     return 0xC7;
        case VK_END:      return 0xCF;
        case VK_PRIOR:    return 0xC9;
        case VK_NEXT:     return 0xD1;
        case VK_INSERT:   return 0xD2;
        case VK_DELETE:   return 0xD3;
        case VK_DIVIDE:   return 0xB5;
        case VK_RETURN:   return DIK_RETURN;
        case VK_SPACE:    return DIK_SPACE;
        case VK_ESCAPE:   return DIK_ESC;
        case VK_BACK:     return DIK_BACK;
        default: {
            UINT sc = MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC);
            return (sc > 0 && sc < 128) ? static_cast<uint8_t>(sc) : 0;
        }
    }
}

std::vector<wchar_t> build_child_env_with_embedded(bool embedded) {
    std::vector<wchar_t> out;
    wchar_t* env = GetEnvironmentStringsW();
    if (env) {
        const wchar_t* p = env;
        while (*p) {
            size_t len = wcslen(p);
            if (_wcsnicmp(p, L"MOD4VC_EMBEDDED=", 16) != 0) {
                out.insert(out.end(), p, p + len + 1);
            }
            p += len + 1;
        }
        FreeEnvironmentStringsW(env);
    }
    const wchar_t add[] = L"MOD4VC_EMBEDDED=1";
    if (embedded) out.insert(out.end(), add, add + wcslen(add) + 1);
    out.push_back(L'\0');
    return out;
}

void set_gta_input_suppressed(bool on) {
    if (g_set_menu_open) g_set_menu_open(on ? 1 : 0);
    if (g_set_input_capture) g_set_input_capture(on ? 1 : 0);
    if (g_set_suppress_mask) g_set_suppress_mask(on ? static_cast<uint16_t>(0xFFFFu) : static_cast<uint16_t>(0u));
    if (g_set_compat_suppress_mask) g_set_compat_suppress_mask(on ? static_cast<uint16_t>(0xFFFFu) : static_cast<uint16_t>(0u));
    if (g_vh_block_input) g_vh_block_input(on ? 0x07 : 0);
}

// Guard mode while sitting at Jason's TV (launcher closed): blocks ALL gamepad actions EXCEPT 'B' (stand up)!
void set_gta_native_tv_guard(bool on) {
    g_tv_native_guard_active.store(on, std::memory_order_relaxed);
    if (on) {
        constexpr uint16_t kBlockAllExceptB = static_cast<uint16_t>(0xFFFFu & ~XBTN_B);
        if (g_set_menu_open) g_set_menu_open(0);
        if (g_set_input_capture) g_set_input_capture(0);
        if (g_set_suppress_mask) g_set_suppress_mask(kBlockAllExceptB);
        if (g_set_compat_suppress_mask) g_set_compat_suppress_mask(kBlockAllExceptB);
        if (g_vh_block_input) g_vh_block_input(0);
    }
}

bool read_first_xinput(RawXInputState& out) {
    if (!g_sys_xinput_get_state) return false;
    for (DWORD slot = 0; slot < 4; ++slot) {
        if (g_sys_xinput_get_state(slot, &out) == ERROR_SUCCESS) return true;
    }
    return false;
}

void restore_camera_and_ped() {
    if (!g_has_natives) return;
    if (!g_using_native_console_cam) {
        vise::game::Camera cam(g_host);
        if (g_script_cam != 0) {
            cam.render_script_cams(false, true, 350, true, false, 0);
            if (cam.does_cam_exist(g_script_cam)) {
                cam.set_active(g_script_cam, false);
                cam.destroy_cam(g_script_cam, false);
            }
            g_script_cam = 0;
        }
        if (g_ped_frozen && g_frozen_ped.valid()) {
            vise::game::Entity(g_host, g_frozen_ped).freeze_entity_position(false);
            g_ped_frozen = false;
            g_frozen_ped = {};
        }
    }
    g_using_native_console_cam = false;
}

bool use_game_proxy(const GameEntry& game) {
    if (game.capture == "game" || game.capture == "window") return false;
    const auto dir = parent_dir(game.exe);
    return (game.capture != "dx11" && GetFileAttributesW((dir + L"\\d3d8.dll").c_str()) != INVALID_FILE_ATTRIBUTES) ||
           (game.capture != "dx8" && GetFileAttributesW((dir + L"\\dxgi.dll").c_str()) != INVALID_FILE_ATTRIBUTES);
}

bool is_chromium_exe(const std::wstring& exe_path) {
    size_t slash = exe_path.find_last_of(L"\\/");
    std::wstring fn = (slash != std::wstring::npos) ? exe_path.substr(slash + 1) : exe_path;
    return _wcsicmp(fn.c_str(), L"chrome.exe") == 0 ||
           _wcsicmp(fn.c_str(), L"msedge.exe") == 0 ||
           _wcsicmp(fn.c_str(), L"brave.exe") == 0 ||
           _wcsicmp(fn.c_str(), L"opera.exe") == 0 ||
           _wcsicmp(fn.c_str(), L"vivaldi.exe") == 0;
}

DWORD WINAPI win_capture_thread(LPVOID param);

DWORD WINAPI spawn_vc_thread(LPVOID param) {
    const GameEntry game = get_active_game();
    const bool embedded = g_capture_route.load() == CaptureRoute::Proxy;
    auto env = build_child_env_with_embedded(embedded);
    std::wstring workdir = parent_dir(game.exe);
    std::wstring args = game.args;
    // Automatically isolate Chromium browsers with software compositing so PrintWindow ALWAYS captures smoothly!
    if (is_chromium_exe(game.exe) && args.find(L"--user-data-dir") == std::wstring::npos) {
        wchar_t tmp[MAX_PATH] = {};
        DWORD n = GetTempPathW(MAX_PATH, tmp);
        std::wstring profile = (n > 0 && n < MAX_PATH - 32) ? (std::wstring(tmp) + L"ViceBox_Browser") : L"C:\\Temp\\ViceBox_Browser";
        if (!args.empty()) args += L" ";
        args += L"--user-data-dir=\"" + profile + L"\" --disable-gpu-compositing --window-size=960,540 --new-window --no-first-run https://www.youtube.com";
    }
    std::wstring cmd = L"\"" + game.exe + L"\"";
    if (!args.empty()) {
        cmd += L" ";
        cmd += args;
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_SHOWNOACTIVATE;
    PROCESS_INFORMATION pi{};

    BOOL ok = CreateProcessW(
        game.exe.c_str(),
        cmd.data(),
        nullptr,
        nullptr,
        FALSE,
        CREATE_UNICODE_ENVIRONMENT | HIGH_PRIORITY_CLASS,
        env.data(),
        workdir.c_str(),
        &si,
        &pi);

    if (!ok) {
        log_warn("vc_console: CreateProcessW failed for " + game.name);
        g_vc_spawning.store(false);
        return 1;
    }

    CloseHandle(pi.hThread);
    if (g_vc_job) {
        AssignProcessToJobObject(g_vc_job, pi.hProcess);
    }

    if (!g_console_active.load()) {
        TerminateProcess(pi.hProcess, 0);
        CloseHandle(pi.hProcess);
        g_vc_spawning.store(false);
        return 0;
    }

    if (g_proc_lock_init) EnterCriticalSection(&g_proc_lock);
    g_vc_proc = pi.hProcess;
    g_vc_pid = pi.dwProcessId;
    if (g_frame) g_frame->vc_pid = static_cast<int32_t>(pi.dwProcessId);
    if (g_proc_lock_init) LeaveCriticalSection(&g_proc_lock);

    g_vc_spawning.store(false);
    return embedded ? 0 : win_capture_thread(param);
}

DWORD WINAPI close_proc_async_thread(LPVOID lp) {
    HANDLE proc = static_cast<HANDLE>(lp);
    if (proc) {
        if (WaitForSingleObject(proc, 700) == WAIT_TIMEOUT) {
            TerminateProcess(proc, 0);
        }
        CloseHandle(proc);
    }
    return 0;
}

// Universal Window Capture fallback (PW_RENDERFULLCONTENT) for browsers (Chrome/Edge/Firefox) & desktop apps without proxy DLLs!
struct FindChildAppCtx {
    DWORD root_pid;
    HANDLE job;
    HWND best;
    int best_area;
};

BOOL CALLBACK enum_child_app_wnd_cb(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<FindChildAppCtx*>(lp);
    if (!IsWindowVisible(hwnd)) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0 || pid == GetCurrentProcessId()) return TRUE;
    bool match = (pid == ctx->root_pid);
    if (!match && ctx->job) {
        HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (hp) {
            BOOL in_job = FALSE;
            if (IsProcessInJob(hp, ctx->job, &in_job) && in_job) match = true;
            CloseHandle(hp);
        }
    }
    if (!match) return TRUE;
    RECT rc{};
    if (!GetWindowRect(hwnd, &rc)) return TRUE;
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w >= 200 && h >= 120) {
        int area = w * h;
        if (area > ctx->best_area) {
            ctx->best = hwnd;
            ctx->best_area = area;
        }
    }
    return TRUE;
}

// Fast pure-SSE2 BGRA -> RGBA (alpha=0xFF) row copy for Window Capture (WGC + PrintWindow).
static void bgra_to_rgba_sse2_copy(uint8_t* dst_rgba, const uint8_t* src_bgra,
                                   uint32_t width, uint32_t height, uint32_t src_pitch) {
    const __m128i mask_r = _mm_set1_epi32(0x00FF0000);
    const __m128i mask_g = _mm_set1_epi32(0x0000FF00);
    const __m128i mask_b = _mm_set1_epi32(0x000000FF);
    const __m128i mask_a = _mm_set1_epi32(static_cast<int>(0xFF000000u));
    const uint32_t vec_end = width & ~3u;
    for (uint32_t y = 0; y < height; ++y) {
        const uint32_t* s = reinterpret_cast<const uint32_t*>(src_bgra + static_cast<size_t>(y) * src_pitch);
        uint32_t* d = reinterpret_cast<uint32_t*>(dst_rgba + static_cast<size_t>(y) * width * 4u);
        uint32_t x = 0;
        for (; x < vec_end; x += 4u) {
            __m128i p = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s + x));
            __m128i r = _mm_srli_epi32(_mm_and_si128(p, mask_r), 16);
            __m128i g = _mm_and_si128(p, mask_g);
            __m128i b = _mm_slli_epi32(_mm_and_si128(p, mask_b), 16);
            __m128i out = _mm_or_si128(_mm_or_si128(r, g), _mm_or_si128(b, mask_a));
            _mm_storeu_si128(reinterpret_cast<__m128i*>(d + x), out);
        }
        for (; x < width; ++x) {
            uint32_t p = s[x];
            d[x] = ((p & 0x00FF0000u) >> 16) | (p & 0x0000FF00u) | ((p & 0x000000FFu) << 16) | 0xFF000000u;
        }
    }
}

// WGC may include the title bar and frame. Match its actual bounds to the game's
// client coordinates so the displayed pixels and forwarded mouse events agree.
static RECT game_content(HWND hwnd, LONG width, LONG height) {
    RECT full{0, 0, width, height}, outer{}, client{};
    if (!hwnd || !GetClientRect(hwnd, &client) || client.right < 16 || client.bottom < 16)
        return full;
    if (client.right == width && client.bottom == height) return full;
    auto matches = [&]() { return outer.right - outer.left == width && outer.bottom - outer.top == height; };
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &outer, sizeof(outer))) || !matches()) {
        if (!GetWindowRect(hwnd, &outer) || !matches()) return full;
    }
    POINT origin{};
    if (!ClientToScreen(hwnd, &origin)) return full;
    OffsetRect(&client, origin.x - outer.left, origin.y - outer.top);
    if (client.left < 0 || client.top < 0 || client.right > width || client.bottom > height) return full;
    return client;
}

static void copy_capture(uint8_t* dst, const D3D11_MAPPED_SUBRESOURCE& mapped, RECT area,
                         uint32_t& width, uint32_t& height) {
    const uint32_t sw = area.right - area.left, sh = area.bottom - area.top;
    const auto* src = static_cast<const uint8_t*>(mapped.pData) + size_t(area.top) * mapped.RowPitch + area.left * 4;
    if (sw <= VC_IPC_MAX_W && sh <= VC_IPC_MAX_H) {
        width = sw;
        height = sh;
        bgra_to_rgba_sse2_copy(dst, src, sw, sh, mapped.RowPitch);
        return;
    }
    // Keep the entire scene, including the HUD, on displays larger than the IPC slots.
    const double scale = std::min(double(VC_IPC_MAX_W) / sw, double(VC_IPC_MAX_H) / sh);
    width = std::max(1u, uint32_t(sw * scale));
    height = std::max(1u, uint32_t(sh * scale));
    uint32_t columns[VC_IPC_MAX_W];
    for (uint32_t x = 0; x < width; ++x) columns[x] = (2 * x + 1) * sw / (2 * width);
    auto* out = reinterpret_cast<uint32_t*>(dst);
    for (uint32_t y = 0; y < height; ++y) {
        const auto sy = (2 * y + 1) * sh / (2 * height);
        const auto* row = reinterpret_cast<const uint32_t*>(src + size_t(sy) * mapped.RowPitch);
        for (uint32_t x = 0; x < width; ++x) {
            uint32_t p = row[columns[x]];
            *out++ = 0xff000000u | ((p & 0xff) << 16) | (p & 0xff00) | ((p >> 16) & 0xff);
        }
    }
}

// --- Self-contained Windows.Graphics.Capture (WGC) + D3D11 3-slot non-blocking staging ---
// Dynamically loads d3d11.dll and combase.dll with explicit GUIDs so no extra link libs are needed.
namespace wgc {

struct SizeInt32 {
    int32_t Width;
    int32_t Height;
};

using HSTRING_HANDLE = void*;

struct IInspectableAbi : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetIids(ULONG* iidCount, IID** iids) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetRuntimeClassName(HSTRING_HANDLE* className) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetTrustLevel(int32_t* trustLevel) = 0;
};

struct IClosableAbi : public IInspectableAbi {
    virtual HRESULT STDMETHODCALLTYPE Close() = 0;
};

struct IGraphicsCaptureItemInteropAbi : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE CreateForWindow(HWND window, REFIID riid, void** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateForMonitor(HMONITOR monitor, REFIID riid, void** result) = 0;
};

struct IGraphicsCaptureItemAbi : public IInspectableAbi {
    virtual HRESULT STDMETHODCALLTYPE get_DisplayName(HSTRING_HANDLE* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Size(SizeInt32* value) = 0;
};

struct IDirect3D11CaptureFrameAbi : public IInspectableAbi {
    virtual HRESULT STDMETHODCALLTYPE get_Surface(IInspectableAbi** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_SystemRelativeTime(int64_t* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ContentSize(SizeInt32* value) = 0;
};

struct IDirect3D11CaptureFramePoolAbi : public IInspectableAbi {
    virtual HRESULT STDMETHODCALLTYPE Recreate(IInspectableAbi* device, int32_t pixelFormat,
                                               int32_t numberOfBuffers, SizeInt32 size) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryGetNextFrame(IDirect3D11CaptureFrameAbi** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_FrameArrived(void* handler, int64_t* token) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_FrameArrived(int64_t token) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateCaptureSession(IGraphicsCaptureItemAbi* item,
                                                           IInspectableAbi** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_DispatcherQueue(IInspectableAbi** value) = 0;
};

struct IDirect3D11CaptureFramePoolStatics2Abi : public IInspectableAbi {
    virtual HRESULT STDMETHODCALLTYPE CreateFreeThreaded(IInspectableAbi* device, int32_t pixelFormat,
                                                         int32_t numberOfBuffers, SizeInt32 size,
                                                         IDirect3D11CaptureFramePoolAbi** result) = 0;
};

struct IGraphicsCaptureSessionAbi : public IInspectableAbi {
    virtual HRESULT STDMETHODCALLTYPE StartCapture() = 0;
};

struct IGraphicsCaptureSession2Abi : public IInspectableAbi {
    virtual HRESULT STDMETHODCALLTYPE get_IsCursorCaptureEnabled(uint8_t* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_IsCursorCaptureEnabled(uint8_t value) = 0;
};

struct IGraphicsCaptureSession3Abi : public IInspectableAbi {
    virtual HRESULT STDMETHODCALLTYPE get_IsBorderRequired(uint8_t* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_IsBorderRequired(uint8_t value) = 0;
};

struct IGraphicsCaptureSession5Abi : public IInspectableAbi {
    virtual HRESULT STDMETHODCALLTYPE get_MinUpdateInterval(int64_t* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_MinUpdateInterval(int64_t value) = 0;
};

struct IDirect3DDxgiInterfaceAccessAbi : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetInterface(REFIID iid, void** p) = 0;
};

static constexpr GUID kIidIDXGIDevice = {
    0x54ec77fa, 0x1377, 0x44e6, {0x8c, 0x32, 0x88, 0xfd, 0x5f, 0x44, 0xc8, 0x4c}
};
static constexpr GUID kIidID3D11Texture2D = {
    0x6f15aaf2, 0xd208, 0x4e89, {0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c}
};
static constexpr GUID kIidIClosable = {
    0x30d5a829, 0x7fa4, 0x4026, {0x83, 0xbb, 0xd7, 0x5b, 0xae, 0x4e, 0xa9, 0x9e}
};
static constexpr GUID kIidIGraphicsCaptureItemInterop = {
    0x3628e81b, 0x3cac, 0x4c60, {0xb7, 0xf4, 0x23, 0xce, 0x0e, 0x0c, 0x33, 0x56}
};
static constexpr GUID kIidIGraphicsCaptureItem = {
    0x79c3f95b, 0x31f7, 0x4ec2, {0xa4, 0x64, 0x63, 0x2e, 0xf5, 0xd3, 0x07, 0x60}
};
static constexpr GUID kIidIDirect3D11CaptureFramePoolStatics2 = {
    0x589b103f, 0x6bbc, 0x5df5, {0xa9, 0x91, 0x02, 0xe2, 0x8b, 0x3b, 0x66, 0xd5}
};
static constexpr GUID kIidIGraphicsCaptureSession = {
    0x814e42a9, 0xf70f, 0x4ad7, {0x93, 0x9b, 0xfd, 0xdc, 0xc6, 0xeb, 0x88, 0x0d}
};
static constexpr GUID kIidIGraphicsCaptureSession2 = {
    0x2c39ae40, 0x7d2e, 0x5044, {0x80, 0x4e, 0x8b, 0x67, 0x99, 0xd4, 0xcf, 0x9e}
};
static constexpr GUID kIidIGraphicsCaptureSession3 = {
    0xf2cdd966, 0x22ae, 0x5ea1, {0x95, 0x96, 0x3a, 0x28, 0x93, 0x44, 0xc3, 0xbe}
};
static constexpr GUID kIidIGraphicsCaptureSession5 = {
    0x67c0ea62, 0x1f85, 0x5061, {0x92, 0x5a, 0x23, 0x9b, 0xe0, 0xac, 0x09, 0xcb}
};
static constexpr GUID kIidIDirect3DDxgiInterfaceAccess = {
    0xa9b3d012, 0x3df2, 0x4ee3, {0xb8, 0xd1, 0x86, 0x95, 0xf4, 0x57, 0xd3, 0xc1}
};

using FnD3D11CreateDevice = HRESULT(WINAPI*)(
    IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL*, UINT, UINT,
    ID3D11Device**, D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);
using FnCreateDirect3D11DeviceFromDXGIDevice = HRESULT(WINAPI*)(IDXGIDevice*, IInspectableAbi**);
using FnRoInitialize = HRESULT(WINAPI*)(int32_t);
using FnRoUninitialize = void(WINAPI*)();
using FnRoGetActivationFactory = HRESULT(WINAPI*)(HSTRING_HANDLE, REFIID, void**);
using FnWindowsCreateString = HRESULT(WINAPI*)(const wchar_t*, UINT32, HSTRING_HANDLE*);
using FnWindowsDeleteString = HRESULT(WINAPI*)(HSTRING_HANDLE);

static constexpr int kStagingSlots = 3;
static constexpr int32_t kPixelFormatBgra8 = 87; // DirectXPixelFormat::B8G8R8A8UIntNormalized

class WindowCapturer {
public:
    ~WindowCapturer() { shutdown(); }

    bool init(HWND hwnd) {
        shutdown();
        if (!hwnd || !IsWindow(hwnd)) return false;

        d3d11_mod_ = LoadLibraryW(L"d3d11.dll");
        combase_mod_ = LoadLibraryW(L"combase.dll");
        if (!d3d11_mod_ || !combase_mod_) return false;

        auto pD3D11CreateDevice = reinterpret_cast<FnD3D11CreateDevice>(
            GetProcAddress(d3d11_mod_, "D3D11CreateDevice"));
        auto pCreateD3DWinRT = reinterpret_cast<FnCreateDirect3D11DeviceFromDXGIDevice>(
            GetProcAddress(d3d11_mod_, "CreateDirect3D11DeviceFromDXGIDevice"));
        auto pRoInit = reinterpret_cast<FnRoInitialize>(
            GetProcAddress(combase_mod_, "RoInitialize"));
        ro_uninit_ = reinterpret_cast<FnRoUninitialize>(
            GetProcAddress(combase_mod_, "RoUninitialize"));
        auto pRoGetFactory = reinterpret_cast<FnRoGetActivationFactory>(
            GetProcAddress(combase_mod_, "RoGetActivationFactory"));
        auto pWinCreateStr = reinterpret_cast<FnWindowsCreateString>(
            GetProcAddress(combase_mod_, "WindowsCreateString"));
        auto pWinDeleteStr = reinterpret_cast<FnWindowsDeleteString>(
            GetProcAddress(combase_mod_, "WindowsDeleteString"));

        if (!pD3D11CreateDevice || !pCreateD3DWinRT || !pRoInit || !pRoGetFactory ||
            !pWinCreateStr || !pWinDeleteStr) {
            return false;
        }

        HRESULT hr = pRoInit(1 /*RO_INIT_MULTITHREADED*/);
        if (SUCCEEDED(hr)) {
            ro_inited_ = true;
        } else if (hr != RPC_E_CHANGED_MODE) {
            return false;
        }

        const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
        hr = pD3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                levels, 2, D3D11_SDK_VERSION,
                                &device_, nullptr, &ctx_);
        if (FAILED(hr) || !device_ || !ctx_) {
            shutdown();
            return false;
        }

        IDXGIDevice* dxgi_dev = nullptr;
        hr = device_->QueryInterface(kIidIDXGIDevice, reinterpret_cast<void**>(&dxgi_dev));
        if (FAILED(hr) || !dxgi_dev) {
            shutdown();
            return false;
        }
        // Keep WGC GPU capture responsive even while GTA VI saturates the GPU.
        dxgi_dev->SetGPUThreadPriority(7);

        hr = pCreateD3DWinRT(dxgi_dev, &winrt_device_);
        dxgi_dev->Release();
        if (FAILED(hr) || !winrt_device_) {
            shutdown();
            return false;
        }

        // Create GraphicsCaptureItem for target HWND
        const wchar_t kItemClass[] = L"Windows.Graphics.Capture.GraphicsCaptureItem";
        HSTRING_HANDLE hItemClass = nullptr;
        hr = pWinCreateStr(kItemClass, static_cast<UINT32>(wcslen(kItemClass)), &hItemClass);
        if (FAILED(hr)) { shutdown(); return false; }

        IGraphicsCaptureItemInteropAbi* interop = nullptr;
        hr = pRoGetFactory(hItemClass, kIidIGraphicsCaptureItemInterop, reinterpret_cast<void**>(&interop));
        pWinDeleteStr(hItemClass);
        if (FAILED(hr) || !interop) { shutdown(); return false; }

        hr = interop->CreateForWindow(hwnd, kIidIGraphicsCaptureItem, reinterpret_cast<void**>(&item_));
        interop->Release();
        if (FAILED(hr) || !item_) { shutdown(); return false; }

        SizeInt32 sz{ 0, 0 };
        hr = item_->get_Size(&sz);
        if (FAILED(hr) || sz.Width < 16 || sz.Height < 16) {
            shutdown();
            return false;
        }
        pool_size_ = sz;

        // Create free-threaded 3-buffer frame pool
        const wchar_t kPoolClass[] = L"Windows.Graphics.Capture.Direct3D11CaptureFramePool";
        HSTRING_HANDLE hPoolClass = nullptr;
        hr = pWinCreateStr(kPoolClass, static_cast<UINT32>(wcslen(kPoolClass)), &hPoolClass);
        if (FAILED(hr)) { shutdown(); return false; }

        IDirect3D11CaptureFramePoolStatics2Abi* pool_statics = nullptr;
        hr = pRoGetFactory(hPoolClass, kIidIDirect3D11CaptureFramePoolStatics2,
                           reinterpret_cast<void**>(&pool_statics));
        pWinDeleteStr(hPoolClass);
        if (FAILED(hr) || !pool_statics) { shutdown(); return false; }

        hr = pool_statics->CreateFreeThreaded(winrt_device_, kPixelFormatBgra8,
                                              kStagingSlots, pool_size_, &pool_);
        pool_statics->Release();
        if (FAILED(hr) || !pool_) { shutdown(); return false; }

        IInspectableAbi* sess_unk = nullptr;
        hr = pool_->CreateCaptureSession(item_, &sess_unk);
        if (FAILED(hr) || !sess_unk) { shutdown(); return false; }

        hr = sess_unk->QueryInterface(kIidIGraphicsCaptureSession, reinterpret_cast<void**>(&session_));
        if (SUCCEEDED(hr) && session_) {
            IGraphicsCaptureSession2Abi* s2 = nullptr;
            if (SUCCEEDED(sess_unk->QueryInterface(kIidIGraphicsCaptureSession2,
                                                   reinterpret_cast<void**>(&s2))) && s2) {
                s2->put_IsCursorCaptureEnabled(0);
                s2->Release();
            }
            IGraphicsCaptureSession3Abi* s3 = nullptr;
            if (SUCCEEDED(sess_unk->QueryInterface(kIidIGraphicsCaptureSession3,
                                                   reinterpret_cast<void**>(&s3))) && s3) {
                s3->put_IsBorderRequired(0);
                s3->Release();
            }
            IGraphicsCaptureSession5Abi* s5 = nullptr;
            if (SUCCEEDED(sess_unk->QueryInterface(kIidIGraphicsCaptureSession5,
                                                   reinterpret_cast<void**>(&s5))) && s5) {
                s5->put_MinUpdateInterval(10000LL); // 1 ms in 100 ns ticks (Win11 24H2+)
                s5->Release();
            }
        }
        sess_unk->Release();
        if (FAILED(hr) || !session_) { shutdown(); return false; }

        hr = session_->StartCapture();
        if (FAILED(hr)) { shutdown(); return false; }

        active_ = true;
        return true;
    }

    // Polls WGC for newest frame, copies into 3-slot staging ring, and reads newest ready slot
    // via D3D11_MAP_FLAG_DO_NOT_WAIT directly into shared memory. Returns true if a new frame was published.
    bool poll_to_shm(VcFrameShm* shm, HWND game_window = nullptr) {
        if (!active_ || !pool_ || !ctx_ || !device_ || !shm) return false;

        // Drain queued WGC frames and retain only the freshest frame for minimal latency.
        IDirect3D11CaptureFrameAbi* latest = nullptr;
        for (int tries = 0; tries < 8; ++tries) {
            IDirect3D11CaptureFrameAbi* next = nullptr;
            HRESULT hr = pool_->TryGetNextFrame(&next);
            if (FAILED(hr) || !next) break;
            if (latest) latest->Release();
            latest = next;
        }

        if (latest) {
            SizeInt32 content_sz{ 0, 0 };
            latest->get_ContentSize(&content_sz);

            IInspectableAbi* surface = nullptr;
            if (SUCCEEDED(latest->get_Surface(&surface)) && surface) {
                IDirect3DDxgiInterfaceAccessAbi* access = nullptr;
                if (SUCCEEDED(surface->QueryInterface(kIidIDirect3DDxgiInterfaceAccess,
                                                      reinterpret_cast<void**>(&access))) && access) {
                    ID3D11Texture2D* src_tex = nullptr;
                    if (SUCCEEDED(access->GetInterface(kIidID3D11Texture2D,
                                                       reinterpret_cast<void**>(&src_tex))) && src_tex) {
                        D3D11_TEXTURE2D_DESC desc{};
                        src_tex->GetDesc(&desc);
                        if (desc.Width >= 16 && desc.Height >= 16) {
                            if (ensure_staging(desc.Width, desc.Height, desc.Format)) {
                                int slot = write_idx_;
                                ctx_->CopyResource(staging_[slot], src_tex);
                                ctx_->Flush();
                                pending_[slot] = true;
                                pending_w_[slot] = (content_sz.Width > 0 && static_cast<uint32_t>(content_sz.Width) <= desc.Width)
                                    ? static_cast<uint32_t>(content_sz.Width) : desc.Width;
                                pending_h_[slot] = (content_sz.Height > 0 && static_cast<uint32_t>(content_sz.Height) <= desc.Height)
                                    ? static_cast<uint32_t>(content_sz.Height) : desc.Height;
                                write_idx_ = (write_idx_ + 1) % kStagingSlots;
                            }
                        }
                        src_tex->Release();
                    }
                    access->Release();
                }
                surface->Release();
            }
            latest->Release();

            if (content_sz.Width >= 16 && content_sz.Height >= 16 &&
                (content_sz.Width != pool_size_.Width || content_sz.Height != pool_size_.Height)) {
                if (SUCCEEDED(pool_->Recreate(winrt_device_, kPixelFormatBgra8, kStagingSlots, content_sz)))
                    pool_size_ = content_sz;
            }
        }

        // Read newest completed staging slot without stalling the capture thread.
        for (int age = 0; age < kStagingSlots; ++age) {
            int idx = (write_idx_ + kStagingSlots - 1 - age) % kStagingSlots;
            if (!pending_[idx] || !staging_[idx]) continue;

            D3D11_MAPPED_SUBRESOURCE mapped{};
            HRESULT hr = ctx_->Map(staging_[idx], 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
            if (hr == DXGI_ERROR_WAS_STILL_DRAWING) continue;
            if (FAILED(hr) || !mapped.pData) {
                pending_[idx] = false;
                continue;
            }

            uint32_t w = pending_w_[idx];
            uint32_t h = pending_h_[idx];
            if (w >= 16 && h >= 16) {
                int32_t next_slot = (shm->active_slot ^ 1) & 1;
                copy_capture(shm->pixels[next_slot], mapped, game_content(game_window, w, h), w, h);
                shm->slot_w[next_slot] = w;
                shm->slot_h[next_slot] = h;
                shm->active_slot = next_slot;
                shm->capture_method = 5u; // WGC D3D11 async staging
                shm->vc_ready = 1;
                InterlockedIncrement(reinterpret_cast<volatile LONG*>(&shm->write_seq));
            }
            ctx_->Unmap(staging_[idx], 0);

            // Discard this slot and any older pending slots so we never go backward.
            for (int older = age; older < kStagingSlots; ++older) {
                int oidx = (write_idx_ + kStagingSlots - 1 - older) % kStagingSlots;
                pending_[oidx] = false;
            }
            return true;
        }
        return false;
    }

    bool is_active() const { return active_; }

    void shutdown() {
        active_ = false;
        release_staging();
        if (session_) {
            IClosableAbi* cl = nullptr;
            if (SUCCEEDED(session_->QueryInterface(kIidIClosable, reinterpret_cast<void**>(&cl))) && cl) {
                cl->Close();
                cl->Release();
            }
            session_->Release();
            session_ = nullptr;
        }
        if (pool_) {
            IClosableAbi* cl = nullptr;
            if (SUCCEEDED(pool_->QueryInterface(kIidIClosable, reinterpret_cast<void**>(&cl))) && cl) {
                cl->Close();
                cl->Release();
            }
            pool_->Release();
            pool_ = nullptr;
        }
        if (item_) { item_->Release(); item_ = nullptr; }
        if (winrt_device_) { winrt_device_->Release(); winrt_device_ = nullptr; }
        if (ctx_) { ctx_->Release(); ctx_ = nullptr; }
        if (device_) { device_->Release(); device_ = nullptr; }
        if (ro_inited_ && ro_uninit_) {
            ro_uninit_();
            ro_inited_ = false;
        }
        if (combase_mod_) { FreeLibrary(combase_mod_); combase_mod_ = nullptr; }
        if (d3d11_mod_) { FreeLibrary(d3d11_mod_); d3d11_mod_ = nullptr; }
    }

private:
    bool ensure_staging(uint32_t w, uint32_t h, DXGI_FORMAT fmt) {
        if (staging_[0] && stg_w_ == w && stg_h_ == h && stg_fmt_ == fmt) return true;
        release_staging();
        D3D11_TEXTURE2D_DESC sd{};
        sd.Width = w;
        sd.Height = h;
        sd.MipLevels = 1;
        sd.ArraySize = 1;
        sd.Format = fmt;
        sd.SampleDesc.Count = 1;
        sd.Usage = D3D11_USAGE_STAGING;
        sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        for (int i = 0; i < kStagingSlots; ++i) {
            if (FAILED(device_->CreateTexture2D(&sd, nullptr, &staging_[i])) || !staging_[i]) {
                release_staging();
                return false;
            }
            pending_[i] = false;
        }
        stg_w_ = w;
        stg_h_ = h;
        stg_fmt_ = fmt;
        write_idx_ = 0;
        return true;
    }

    void release_staging() {
        for (int i = 0; i < kStagingSlots; ++i) {
            if (staging_[i]) { staging_[i]->Release(); staging_[i] = nullptr; }
            pending_[i] = false;
            pending_w_[i] = 0;
            pending_h_[i] = 0;
        }
        stg_w_ = 0;
        stg_h_ = 0;
        stg_fmt_ = DXGI_FORMAT_UNKNOWN;
        write_idx_ = 0;
    }

    HMODULE d3d11_mod_ = nullptr;
    HMODULE combase_mod_ = nullptr;
    FnRoUninitialize ro_uninit_ = nullptr;
    bool ro_inited_ = false;
    bool active_ = false;

    ID3D11Device* device_ = nullptr;
    ID3D11DeviceContext* ctx_ = nullptr;
    IInspectableAbi* winrt_device_ = nullptr;
    IGraphicsCaptureItemAbi* item_ = nullptr;
    IDirect3D11CaptureFramePoolAbi* pool_ = nullptr;
    IGraphicsCaptureSessionAbi* session_ = nullptr;
    SizeInt32 pool_size_{ 0, 0 };

    ID3D11Texture2D* staging_[kStagingSlots] = {};
    bool pending_[kStagingSlots] = {};
    uint32_t pending_w_[kStagingSlots] = {};
    uint32_t pending_h_[kStagingSlots] = {};
    uint32_t stg_w_ = 0;
    uint32_t stg_h_ = 0;
    DXGI_FORMAT stg_fmt_ = DXGI_FORMAT_UNKNOWN;
    int write_idx_ = 0;
};

} // namespace wgc

static bool capture_running(uintptr_t generation) {
    return g_console_active.load() && !g_wincap_stop.load() && generation == g_wincap_generation.load();
}

static void capture_window(HWND target, bool game, uintptr_t generation) {
    constexpr uint32_t kCapW = 960u;
    constexpr uint32_t kCapH = 540u;
    SetWindowPos(target, HWND_BOTTOM, 0, 0, static_cast<int>(kCapW), static_cast<int>(kCapH),
                 SWP_NOACTIVATE | SWP_SHOWWINDOW | (game ? SWP_NOSIZE | SWP_NOMOVE | SWP_ASYNCWINDOWPOS : 0));
    if (!capture_running(generation)) return;
    g_wincap_hwnd.store(target, std::memory_order_relaxed);
    g_wincap_active.store(true, std::memory_order_relaxed);

    // Prefer GPU-accelerated Windows.Graphics.Capture (D3D11 3-slot DO_NOT_WAIT staging + SSE2).
    // PrintWindow works for desktop apps. Retry WGC for games while their swapchain starts.
    wgc::WindowCapturer wgc_cap;
    const bool use_wgc = wgc_cap.init(target);
    if (use_wgc) {
        log_info(game ? "vc_console: Game capture active (WGC, client area)" : "vc_console: Window capture active (WGC)");
    } else if (game) {
        log_warn("vc_console: Game capture unavailable, retrying WGC");
        Sleep(1500);
        return;
    } else {
        log_info("vc_console: Window Capture (PrintWindow + SSE2 fallback) ACTIVE for browser/desktop app!");
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = static_cast<LONG>(kCapW);
    bmi.bmiHeader.biHeight = -static_cast<LONG>(kCapH);
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screen_dc = nullptr;
    HDC mem_dc = nullptr;
    HBITMAP bmp = nullptr;
    HGDIOBJ old_bmp = nullptr;
    if (!use_wgc) {
        screen_dc = GetDC(nullptr);
        mem_dc = CreateCompatibleDC(screen_dc);
        bmp = CreateDIBSection(mem_dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        old_bmp = (bmp && mem_dc) ? SelectObject(mem_dc, bmp) : nullptr;
    }

    uint8_t prev_vk[256] = {};
    uint8_t prev_mb[3] = {};
    int last_cx = -1, last_cy = -1;
    bool logged_wincap_first = false;
    bool logged_wincap_err = false;

    const auto started = GetTickCount64();
    while (capture_running(generation) && IsWindow(target) && (!game || IsWindowVisible(target))) {
        // If a native DX8/DX11 proxy took over, stop Window Capture immediately so we never overwrite real frames!
        if (g_frame && g_frame->capture_method != 0 &&
            g_frame->capture_method != 4u && g_frame->capture_method != 5u) break;

        if (g_frame) {
            if (IsIconic(target)) ShowWindowAsync(target, SW_SHOWNOACTIVATE);
            if (!game) {
                RECT wr{};
                GetWindowRect(target, &wr);
                if ((wr.right - wr.left) != static_cast<int>(kCapW) || (wr.bottom - wr.top) != static_cast<int>(kCapH))
                    SetWindowPos(target, HWND_BOTTOM, 0, 0, static_cast<int>(kCapW), static_cast<int>(kCapH),
                                 SWP_NOACTIVATE | SWP_NOMOVE);
            }

            if (use_wgc) {
                if (wgc_cap.poll_to_shm(g_frame, game ? target : nullptr) && !logged_wincap_first) {
                    logged_wincap_first = true;
                    char msg[128];
                    int32_t s = g_frame->active_slot & 1;
                    snprintf(msg, sizeof(msg),
                             "vc_console: WGC Window Capture first frame OK (%ux%u)",
                             g_frame->slot_w[s], g_frame->slot_h[s]);
                    log_info(msg);
                }
                if (game && !logged_wincap_first && GetTickCount64() - started > 5000) break;
            } else if (bits && mem_dc) {
                BOOL ok = PrintWindow(target, mem_dc, 2u /*PW_RENDERFULLCONTENT*/);
                if (!ok) ok = PrintWindow(target, mem_dc, 0u);
                if (!ok) {
                    HDC wdc = GetWindowDC(target);
                    if (wdc) {
                        ok = BitBlt(mem_dc, 0, 0, static_cast<int>(kCapW), static_cast<int>(kCapH), wdc, 0, 0, SRCCOPY);
                        ReleaseDC(target, wdc);
                    }
                }
                if (ok && capture_running(generation)) {
                    GdiFlush();
                    int32_t next_slot = (g_frame->active_slot ^ 1) & 1;
                    bgra_to_rgba_sse2_copy(g_frame->pixels[next_slot],
                                           static_cast<const uint8_t*>(bits),
                                           kCapW, kCapH, kCapW * 4u);
                    g_frame->slot_w[next_slot] = kCapW;
                    g_frame->slot_h[next_slot] = kCapH;
                    g_frame->active_slot = next_slot;
                    g_frame->capture_method = 4u;
                    g_frame->vc_ready = 1;
                    InterlockedIncrement(reinterpret_cast<volatile LONG*>(&g_frame->write_seq));
                    if (!logged_wincap_first) {
                        logged_wincap_first = true;
                        log_info("vc_console: Window Capture first frame OK (960x540, PrintWindow+SSE2)");
                    }
                } else if (!logged_wincap_err) {
                    logged_wincap_err = true;
                    char emsg[128];
                    snprintf(emsg, sizeof(emsg), "vc_console: Window Capture PrintWindow+BitBlt failed (err=%lu)", GetLastError());
                    log_warn(emsg);
                }
            }
        }

        // Forward TV-mapped mouse and keyboard events to the child or top-level HWND.
        if (capture_running(generation) && g_input && g_input->active) {
            RECT crc{};
            GetClientRect(target, &crc);
            int cw = (crc.right - crc.left > 10) ? (crc.right - crc.left) : static_cast<int>(kCapW);
            int ch = (crc.bottom - crc.top > 10) ? (crc.bottom - crc.top) : static_cast<int>(kCapH);
            int cx = static_cast<int>((static_cast<float>(g_input->reserved[1]) / 10000.0f) * cw);
            int cy = static_cast<int>((static_cast<float>(g_input->reserved[2]) / 10000.0f) * ch);
            cx = std::clamp(cx, 0, cw - 1);
            cy = std::clamp(cy, 0, ch - 1);
            HWND msg_hwnd = target;
            int tx = cx, ty = cy;
            POINT cpt{ cx, cy };
            HWND child = ChildWindowFromPointEx(target, cpt, CWP_SKIPINVISIBLE | CWP_SKIPDISABLED);
            if (child && child != target && IsWindow(child)) {
                POINT spt{ cx, cy };
                ClientToScreen(target, &spt);
                ScreenToClient(child, &spt);
                msg_hwnd = child;
                tx = spt.x;
                ty = spt.y;
            }
            LPARAM m_lp = MAKELPARAM(tx, ty);
            if (cx != last_cx || cy != last_cy) {
                PostMessageW(msg_hwnd, WM_MOUSEMOVE, (g_input->mouse_buttons[0] & 0x80) ? MK_LBUTTON : 0, m_lp);
                last_cx = cx; last_cy = cy;
            }
            uint8_t mb0 = (g_input->mouse_buttons[0] & 0x80) ? 1 : 0;
            uint8_t mb1 = (g_input->mouse_buttons[1] & 0x80) ? 1 : 0;
            if (mb0 != prev_mb[0]) {
                PostMessageW(msg_hwnd, mb0 ? WM_LBUTTONDOWN : WM_LBUTTONUP, mb0 ? MK_LBUTTON : 0, m_lp);
                prev_mb[0] = mb0;
            }
            if (mb1 != prev_mb[1]) {
                PostMessageW(msg_hwnd, mb1 ? WM_RBUTTONDOWN : WM_RBUTTONUP, mb1 ? MK_RBUTTON : 0, m_lp);
                prev_mb[1] = mb1;
            }
            LONG dz = InterlockedExchange(reinterpret_cast<volatile LONG*>(&g_input->mouse_dz), 0);
            if (dz != 0) {
                POINT spt{ cx, cy };
                ClientToScreen(target, &spt);
                PostMessageW(msg_hwnd, WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<SHORT>(dz)), MAKELPARAM(spt.x, spt.y));
            }
            for (int vk = 8; vk < 256; ++vk) {
                if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU) continue;
                uint8_t st = (g_input->vk_keys[vk] & 0x80) ? 1 : 0;
                if (st != prev_vk[vk]) {
                    UINT sc = MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC) & 0xFFu;
                    LPARAM klp = static_cast<LPARAM>(1u | (sc << 16) | (st ? 0u : 0xC0000000u));
                    PostMessageW(msg_hwnd, st ? WM_KEYDOWN : WM_KEYUP, static_cast<WPARAM>(vk), klp);
                    if (st) {
                        uint8_t ks[256] = {};
                        if ((g_input->vk_keys[VK_LSHIFT] | g_input->vk_keys[VK_RSHIFT]) & 0x80) ks[VK_SHIFT] = 0x80;
                        wchar_t chbuf[4] = {};
                        int nch = ToUnicode(static_cast<UINT>(vk), sc, ks, chbuf, 4, 0);
                        if (nch == 1 && chbuf[0] >= 32) {
                            PostMessageW(msg_hwnd, WM_CHAR, static_cast<WPARAM>(chbuf[0]), klp);
                        }
                    }
                    prev_vk[vk] = st;
                }
            }
        }
        Sleep(use_wgc ? 8 : 16);
    }

    wgc_cap.shutdown();
    if (old_bmp) SelectObject(mem_dc, old_bmp);
    if (bmp) DeleteObject(bmp);
    if (mem_dc) DeleteDC(mem_dc);
    if (screen_dc) ReleaseDC(nullptr, screen_dc);
}

DWORD WINAPI win_capture_thread(LPVOID param) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    const auto generation = reinterpret_cast<uintptr_t>(param);
    const bool game = g_capture_route.load() == CaptureRoute::Game;
    // Games can replace their splash HWND, change graphics API or recreate the window.
    // Keep looking for a new target for this session only, even after a slow startup.
    while (capture_running(generation)) {
        if (g_frame && g_frame->capture_method && g_frame->capture_method != 4 && g_frame->capture_method != 5) break;
        FindChildAppCtx ctx{g_vc_pid.load(), g_vc_job, nullptr, 0};
        if (!ctx.root_pid) break;
        EnumWindows(enum_child_app_wnd_cb, reinterpret_cast<LPARAM>(&ctx));
        if (ctx.best && IsWindow(ctx.best) && capture_running(generation)) {
            capture_window(ctx.best, game, generation);
            if (!capture_running(generation)) break;
            g_wincap_active.store(false);
            g_wincap_hwnd.store(nullptr);
        }
        Sleep(150);
    }
    return 0;
}

void detach_tv_bink() {
    if (g_has_natives && g_tv_entity.valid() && g_tv_attached_handle >= 0 && g_tv_rt_hash != 0) {
        vise::game::NativeInvoker inv(g_host);
        inv.call<bool>(vise::natives::GRAPHICS::_UPDATE_BINK_MOVIE_ON_ENTITY,
                       g_tv_entity, static_cast<int32_t>(g_tv_rt_hash), -1);
    }
    g_tv_bink_ptr.store(nullptr);
    g_tv_fb_ptr.store(nullptr, std::memory_order_release);
    g_tv_last_injected_seq.store(-1, std::memory_order_relaxed);
    g_tv_bink_seq.store(-1, std::memory_order_relaxed);
    g_last_bink_decode_ms.store(0, std::memory_order_relaxed);
    g_pause_probe_until_ms.store(0, std::memory_order_relaxed);
    g_capture_bink_tid.store(0);
    g_active_bink_handle = -1;
    g_bink_probe_cooldown_s = 0.0;
    g_bink_loop_reset_s = 0.0;
    g_logged_rt_draw = false;
    g_tv_entity = {};
    g_tv_model = 0;
    g_tv_rt_hash = 0;
    g_tv_rt_id = -1;
    g_tv_attached_handle = -1;
    g_tv_probe_logged = false;
    g_tv_probe_cooldown_s = 0.0;
    g_tv_update_cooldown_s = 0.0;
}

void stop_vc_session(bool keep_tv_attached = false) {
    bool was_active = g_console_active.exchange(false);
    g_wincap_stop.store(true, std::memory_order_relaxed);
    ++g_wincap_generation;
    g_wincap_active.store(false, std::memory_order_relaxed);
    HWND wc_hwnd = g_wincap_hwnd.exchange(nullptr, std::memory_order_relaxed);
    if (wc_hwnd && IsWindow(wc_hwnd)) {
        PostMessageW(wc_hwnd, WM_CLOSE, 0, 0);
    }
    g_running_game_idx.store(-1, std::memory_order_relaxed);
    if (!keep_tv_attached) {
        g_fullscreen_now.store(false);
        g_last_bink_inject_ms.store(0);
    }
    g_hud_btn_hovered.store(-1, std::memory_order_relaxed);
    if (!keep_tv_attached && !g_launcher_active.load() && !g_calib_active.load()) {
        set_gta_input_suppressed(false);
        remove_game_wndproc();
    }
    if (!keep_tv_attached) {
        restore_camera_and_ped();
    }
    clear_wnd_vk_down();

    if (!keep_tv_attached && g_has_natives && !is_gameplay_cam_rendering()) {
        g_console_auto_suppressed = true;
    }

    if (g_input) {
        g_input->active = 0;
        memset(g_input->dik_keys, 0, sizeof(g_input->dik_keys));
        memset(g_input->vk_keys, 0, sizeof(g_input->vk_keys));
        memset(g_input->mouse_buttons, 0, sizeof(g_input->mouse_buttons));
    }
    if (g_frame) {
        g_frame->vc_shutdown_req = 1;
        g_frame->vc_ready = 0;
    }

    // Briefly wait if CreateProcessW is mid-flight, then hand off termination to async thread (ZERO GTA VI tick hitch!)
    for (int i = 0; i < 30 && g_vc_spawning.load(); ++i) {
        Sleep(5);
    }

    HANDLE proc_to_close = nullptr;
    if (g_proc_lock_init) EnterCriticalSection(&g_proc_lock);
    proc_to_close = g_vc_proc;
    g_vc_proc = nullptr;
    g_vc_pid = 0;
    if (g_proc_lock_init) LeaveCriticalSection(&g_proc_lock);

    if (proc_to_close) {
        HANDLE cth = CreateThread(nullptr, 0, close_proc_async_thread, proc_to_close, 0, nullptr);
        if (cth) {
            CloseHandle(cth);
        } else {
            TerminateProcess(proc_to_close, 0);
            CloseHandle(proc_to_close);
        }
    }
    g_last_drawn_seq = -1;
    g_lb_back_hold_s = 0.0;
    if (!keep_tv_attached) {
        detach_tv_bink();
    }
    g_vc_retry_count = 0;
    g_vc_spawn_wait_s = 0.0;
    if (was_active) {
        log_info("vc_console: Active console game session stopped");
    }
}

bool start_vc_session() {
    if (g_console_active.load()) return true;
    if (g_vc_spawning.load()) return true;
    resolve_optional_exports();
    if (g_bink_3d_enabled.load()) {
        install_bink_iat_hooks();
    }
    ensure_vc_job();
    if (!ensure_ipc()) {
        log_warn("vc_console: failed to create IPC shared memory");
        return false;
    }

    const GameEntry& game = get_active_game();
    if (GetFileAttributesW(game.exe.c_str()) == INVALID_FILE_ATTRIBUTES) {
        log_warn("vc_console: game executable not found for " + game.name);
        return false;
    }

    bool gameplay_cam = is_gameplay_cam_rendering();
    g_using_native_console_cam = !gameplay_cam;
    if (!gameplay_cam && !g_cfg.has_console_cam) {
        auto_bind_console_cam_if_needed();
    }

    g_frame->write_seq = 0;
    g_frame->active_slot = 0;
    g_frame->slot_w[0] = g_frame->slot_w[1] = 0;
    g_frame->slot_h[0] = g_frame->slot_h[1] = 0;
    g_frame->vc_pid = 0;
    g_frame->vc_ready = 0;
    g_frame->vc_shutdown_req = 0;
    g_frame->frame_count = 0;
    g_frame->capture_method = 0;
    g_frame->last_hr = 0;

    memset(g_input->dik_keys, 0, sizeof(g_input->dik_keys));
    memset(g_input->vk_keys, 0, sizeof(g_input->vk_keys));
    memset(g_input->mouse_buttons, 0, sizeof(g_input->mouse_buttons));
    g_input->mouse_dx = 0;
    g_input->mouse_dy = 0;
    g_input->mouse_dz = 0;
    g_input->active = 1;
    g_input->desired_w = 0;
    g_input->desired_h = 0;
    g_input->reserved[0] = static_cast<uint32_t>(g_cfg.vc_fps_limit);
    clear_wnd_vk_down();
    render_3d_tv_launcher_buffer(true); // Show crisp "Loading <Game>..." on the 3D TV until first game frame arrives!

    g_last_drawn_seq = -1;
    g_lb_back_hold_s = 0.0;
    g_session_elapsed_s = 0.0;
    g_vc_retry_count = 0;
    g_vc_spawn_wait_s = 0.0;
    g_console_auto_suppressed = false;

    if (!g_using_native_console_cam && g_has_natives) {
        if (g_cfg.has_saved_spot) {
            vise::Vec3 pos{g_cfg.cam_x, g_cfg.cam_y, g_cfg.cam_z};
            vise::Vec3 rot{g_cfg.cam_rx, g_cfg.cam_ry, g_cfg.cam_rz};
            lock_tv_script_camera(pos, rot, g_cfg.cam_fov);
        } else {
            vise::game::Player player(g_host);
            vise::NativeHandle ped = player.ped_handle();
            if (ped.valid()) {
                vise::game::Entity(g_host, ped).freeze_entity_position(true);
                g_frozen_ped = ped;
                g_ped_frozen = true;
            }
        }
    }

    install_game_wndproc();
    install_vodka_input_iat_hooks();
    set_gta_input_suppressed(true);
    g_console_active.store(true);
    g_running_game_idx.store(g_cfg.active_game_idx, std::memory_order_relaxed);
    g_wincap_stop.store(false, std::memory_order_relaxed);
    g_wincap_active.store(false, std::memory_order_relaxed);
    g_wincap_hwnd.store(nullptr, std::memory_order_relaxed);
    g_vc_spawning.store(true);

    // Keep launch environment, capture, and retry policy consistent for the entire session.
    const bool desktop = game.capture.empty() || game.capture == "window";
    g_capture_route = use_game_proxy(game) ? CaptureRoute::Proxy
                                         : (desktop ? CaptureRoute::Desktop : CaptureRoute::Game);
    const uintptr_t generation = ++g_wincap_generation;
    HANDLE th = CreateThread(nullptr, 0, spawn_vc_thread, reinterpret_cast<LPVOID>(generation), 0, nullptr);
    if (!th) {
        g_vc_spawning.store(false);
        stop_vc_session();
        log_warn("vc_console: CreateThread failed for game spawn");
        return false;
    }
    CloseHandle(th);

    log_info("vc_console: Direct TV launch — spawning " + game.name + " asynchronously");
    return true;
}

void open_game_launcher() {
    ensure_default_games();
    resolve_optional_exports();
    if (g_bink_3d_enabled.load()) {
        install_bink_iat_hooks();
    }
    g_calib_active.store(false);
    g_rebind_slot.store(-1);
    int cur = g_running_game_idx.load(std::memory_order_relaxed);
    if (cur >= 0 && cur < static_cast<int>(g_cfg.games.size())) {
        g_launcher_sel.store(cur);
    } else if (g_cfg.active_game_idx >= 0 && g_cfg.active_game_idx < static_cast<int>(g_cfg.games.size())) {
        g_launcher_sel.store(g_cfg.active_game_idx);
    } else {
        g_launcher_sel.store(0);
    }
    render_3d_tv_launcher_buffer(false);
    g_launcher_active.store(true);
    g_last_polled_cursor = { -99999, -99999 };
    g_prev_lbtn_down = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) ? 1 : 0;
    ClipCursor(nullptr);
    clear_wnd_vk_down();
    install_game_wndproc();
    install_vodka_input_iat_hooks();
    set_gta_input_suppressed(true);
}

void close_game_launcher(bool suppress_auto_reopen = false) {
    g_launcher_active.store(false);
    clear_wnd_vk_down();
    if (suppress_auto_reopen && !g_console_active.load()) {
        g_console_auto_suppressed = true;
    }
    if (!g_console_active.load() && !g_calib_active.load()) {
        detach_tv_bink();
        if (g_console_dash_active.load() && g_cfg.block_native_tv_games) {
            set_gta_native_tv_guard(true);
            install_game_wndproc();
        } else {
            g_tv_native_guard_active.store(false, std::memory_order_relaxed);
            set_gta_input_suppressed(false);
            remove_game_wndproc();
        }
    }
}

bool vk_just_pressed(int vk) {
    bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    bool was = (g_prev_vk[vk & 0xFF] != 0);
    g_prev_vk[vk & 0xFF] = down ? 1 : 0;
    return down && !was;
}

bool is_host_foreground() {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (pid == GetCurrentProcessId()) return true;
    if (g_vc_pid != 0 && pid == g_vc_pid) return true;
    return false;
}

void pace_tv_frame_if_needed(bool active_at_tv, bool boot_clip_running, double dt_seconds) {
    int target_fps = g_cfg.tv_fps_stabilizer;
    // During GTA VI's sensitive 6-second 198f console boot clip, ALWAYS pace <=20 FPS so VODKA never kicks Jason off the couch!
    if (boot_clip_running && active_at_tv) {
        if (target_fps <= 0 || target_fps > 20) target_fps = 20;
    }
    if (!active_at_tv || target_fps <= 0 || g_qpc_freq <= 0 || !is_host_foreground()) {
        set_tv_timer_resolution(false);
        g_last_tv_pace_qpc = 0;
        return;
    }
    // If VODKA itself is already running at or below target_fps, NEVER sleep on the script thread!
    if (dt_seconds >= (0.98 / static_cast<double>(target_fps))) {
        g_last_tv_pace_qpc = 0;
        return;
    }
    set_tv_timer_resolution(true);
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    if (g_last_tv_pace_qpc != 0) {
        double target_ms = 1000.0 / static_cast<double>(target_fps);
        double elapsed_ms = static_cast<double>(now.QuadPart - g_last_tv_pace_qpc) * 1000.0 / static_cast<double>(g_qpc_freq);
        double remain_ms = target_ms - elapsed_ms;
        if (remain_ms > 2.0 && remain_ms <= 35.0) {
            DWORD slp = static_cast<DWORD>(remain_ms - 1.0);
            if (slp >= 1) Sleep(slp);
            QueryPerformanceCounter(&now);
        }
    }
    g_last_tv_pace_qpc = now.QuadPart;
}

void poll_menu_mouse_and_click(bool for_calib) {
    if (!is_host_foreground()) return;
    HWND hwnd = g_game_hwnd ? g_game_hwnd : find_host_window();
    if (!hwnd) return;

    ClipCursor(nullptr);

    bool raw_active = g_menu_raw_mode.load(std::memory_order_relaxed) &&
                      ((GetTickCount64() - g_menu_last_raw_ms.load(std::memory_order_relaxed)) < 800ULL);
    if (!raw_active) {
        RECT rc{};
        if (GetClientRect(hwnd, &rc)) {
            float cw = static_cast<float>(rc.right - rc.left);
            float ch = static_cast<float>(rc.bottom - rc.top);
            POINT pt{};
            if (cw > 1.0f && ch > 1.0f && GetCursorPos(&pt)) {
                ScreenToClient(hwnd, &pt);
                bool pinned = (std::abs(pt.x - static_cast<int>(cw) / 2) <= 3 &&
                               std::abs(pt.y - static_cast<int>(ch) / 2) <= 3);
                if ((!pinned && (pt.x != g_last_polled_cursor.x || pt.y != g_last_polled_cursor.y)) ||
                    !g_menu_mouse_valid.load(std::memory_order_relaxed)) {
                    float nx = static_cast<float>(pt.x) / cw;
                    float ny = static_cast<float>(pt.y) / ch;
                    if (nx < 0.0f) nx = 0.0f;
                    if (nx > 1.0f) nx = 1.0f;
                    if (ny < 0.0f) ny = 0.0f;
                    if (ny > 1.0f) ny = 1.0f;
                    g_menu_mouse_nx.store(nx, std::memory_order_relaxed);
                    g_menu_mouse_ny.store(ny, std::memory_order_relaxed);
                    g_menu_mouse_valid.store(true, std::memory_order_relaxed);
                    g_last_polled_cursor = pt;
                }
            }
        }
    }

    uint8_t lbtn = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) ? 1 : 0;
    if (lbtn && !g_prev_lbtn_down) {
        fire_menu_click(for_calib);
    }
    g_prev_lbtn_down = lbtn;
}

void save_current_tv_spot() {
    if (!g_has_natives) {
        g_calib_notice_text = tr("Ошибка: нет доступа к нативным функциям GTA VI", "Error: GTA VI natives unavailable");
        g_calib_notice_s = 3.0;
        return;
    }
    vise::game::Player player(g_host);
    vise::NativeHandle ped = player.ped_handle();
    vise::game::Camera cam(g_host);
    if (!ped.valid()) return;
    vise::Vec3 p = vise::game::Entity(g_host, ped).coords(true);
    vise::Vec3 cp = cam.coords();
    vise::Vec3 cr = cam.cam_rot_rad(2);
    float cfov = cam.fov();

    g_cfg.has_saved_spot = 1;
    g_cfg.spot_x = p.x; g_cfg.spot_y = p.y; g_cfg.spot_z = p.z;
    g_cfg.cam_x = cp.x; g_cfg.cam_y = cp.y; g_cfg.cam_z = cp.z;
    g_cfg.cam_rx = cr.x; g_cfg.cam_ry = cr.y; g_cfg.cam_rz = cr.z;
    g_cfg.cam_fov = (cfov >= 10.0f && cfov <= 120.0f) ? cfov : 50.0f;
    if (!is_gameplay_cam_rendering()) {
        auto_bind_console_cam_if_needed();
    }
    save_config();
    g_calib_notice_text = tr("Точка ТВ и камера сохранены в vc_console.ini!", "TV spot & camera saved to vc_console.ini!");
    g_calib_notice_s = 3.0;
    log_info("vc_console: Saved Jason's TV spot and camera pose");
}

void update_input_forwarding(double dt_s) {
    if (!g_input) return;

    uint8_t dik[256] = {};
    uint8_t vk_out[256] = {};
    uint8_t mb[8] = {};
    bool active = is_host_foreground() && !g_calib_active.load() && !g_launcher_active.load();
    int key_cnt = 0;

    if (active) {
        uint64_t now_ms = GetTickCount64();
        for (int vk = 8; vk < 256; ++vk) {
            if (find_hotkey_slot(static_cast<uint32_t>(vk)) >= 0) continue;
            bool held = (g_wnd_vk_down[vk].load(std::memory_order_relaxed) != 0) ||
                        ((GetAsyncKeyState(vk) & 0x8000) != 0) ||
                        (now_ms < g_vk_hold_until_ms[vk].load(std::memory_order_relaxed));
            if (held) {
                vk_out[vk] = 0x80;
                uint8_t sc = vk_to_dik(vk);
                if (sc != 0) dik[sc] = 0x80;
                key_cnt++;
            }
        }
        // Recompute mouse buttons with 70ms minimum click latch so fast LMB punches NEVER drop at 20 FPS!
        if (g_wnd_mb_down[0].load(std::memory_order_relaxed) ||
            (GetAsyncKeyState(VK_LBUTTON) & 0x8000) ||
            now_ms < g_mb_hold_until_ms[0].load(std::memory_order_relaxed)) {
            mb[0] = 0x80;
        }
        if (g_wnd_mb_down[1].load(std::memory_order_relaxed) ||
            (GetAsyncKeyState(VK_RBUTTON) & 0x8000) ||
            now_ms < g_mb_hold_until_ms[1].load(std::memory_order_relaxed)) {
            mb[1] = 0x80;
        }
        if (g_wnd_mb_down[2].load(std::memory_order_relaxed) ||
            (GetAsyncKeyState(VK_MBUTTON) & 0x8000) ||
            now_ms < g_mb_hold_until_ms[2].load(std::memory_order_relaxed)) {
            mb[2] = 0x80;
        }
    }

    bool any_pad = false;
    RawXInputState xs{};
    if (read_first_xinput(xs)) {
        any_pad = true;
        WORD b = xs.Gamepad.wButtons;
        // Gamepad mod hotkeys while playing an embedded game:
        // Hold LB + Back (0.7s) -> Stop game & return to 3D TV Launcher
        if ((b & XBTN_LB) && (b & XBTN_BACK)) {
            g_lb_back_hold_s += dt_s;
            if (g_lb_back_hold_s >= 0.7) {
                g_lb_back_hold_s = 0.0;
                g_stop_console_req.store(true);
                return;
            }
        } else {
            g_lb_back_hold_s = 0.0;
        }
        // Hold LB + Start (0.45s) -> Toggle Fullscreen / 3D TV
        if ((b & XBTN_LB) && (b & XBTN_START)) {
            g_pad_fs_hold_s += dt_s;
            if (g_pad_fs_hold_s >= 0.45) {
                g_pad_fs_hold_s = 0.0;
                g_toggle_fs_req.store(true);
                return;
            }
        } else {
            g_pad_fs_hold_s = 0.0;
        }
        // Hold RB + Back (0.45s) -> Open / close ViceBox Settings Menu
        if ((b & XBTN_RB) && (b & XBTN_BACK)) {
            g_pad_menu_hold_s += dt_s;
            if (g_pad_menu_hold_s >= 0.45) {
                g_pad_menu_hold_s = 0.0;
                g_toggle_calib_req.store(true);
                return;
            }
        } else {
            g_pad_menu_hold_s = 0.0;
        }
        // Hold LB + Y (0.45s) -> Open 3D TV Game Picker
        if ((b & XBTN_LB) && (b & XBTN_Y)) {
            g_pad_pick_hold_s += dt_s;
            if (g_pad_pick_hold_s >= 0.45) {
                g_pad_pick_hold_s = 0.0;
                g_toggle_console_req.store(true);
                return;
            }
        } else {
            g_pad_pick_hold_s = 0.0;
        }

        // Publish raw physical gamepad state into IPC reserved[4..7] for DirectInput8 / XInput passthrough!
        g_input->reserved[4] = static_cast<uint32_t>(b) |
                               (static_cast<uint32_t>(xs.Gamepad.bLeftTrigger) << 16) |
                               (static_cast<uint32_t>(xs.Gamepad.bRightTrigger) << 24);
        g_input->reserved[5] = static_cast<uint32_t>(static_cast<uint16_t>(xs.Gamepad.sThumbLX)) |
                               (static_cast<uint32_t>(static_cast<uint16_t>(xs.Gamepad.sThumbLY)) << 16);
        g_input->reserved[6] = static_cast<uint32_t>(static_cast<uint16_t>(xs.Gamepad.sThumbRX)) |
                               (static_cast<uint32_t>(static_cast<uint16_t>(xs.Gamepad.sThumbRY)) << 16);
        g_input->reserved[7] = 1u | (g_cfg.gamepad_direct_mode ? 2u : 0u);

        // Only emulate keyboard/mouse from gamepad if user switched Gamepad Mode to KBM Emulation (0)!
        // In DirectInput / Native mode (1, default), the child .exe reads the real gamepad natively with ZERO fake KBM!
        if (active && !g_cfg.gamepad_direct_mode) {
            const SHORT dz = 7849;
            if ((b & XBTN_DPAD_UP)    || xs.Gamepad.sThumbLY >  dz) { dik[DIK_W] = 0x80; dik[DIK_UP] = 0x80;    vk_out['W'] = 0x80; vk_out[VK_UP] = 0x80;    key_cnt++; }
            if ((b & XBTN_DPAD_DOWN)  || xs.Gamepad.sThumbLY < -dz) { dik[DIK_S] = 0x80; dik[DIK_DOWN] = 0x80;  vk_out['S'] = 0x80; vk_out[VK_DOWN] = 0x80;  key_cnt++; }
            if ((b & XBTN_DPAD_LEFT)  || xs.Gamepad.sThumbLX < -dz) { dik[DIK_A] = 0x80; dik[DIK_LEFT] = 0x80;  vk_out['A'] = 0x80; vk_out[VK_LEFT] = 0x80;  key_cnt++; }
            if ((b & XBTN_DPAD_RIGHT) || xs.Gamepad.sThumbLX >  dz) { dik[DIK_D] = 0x80; dik[DIK_RIGHT] = 0x80; vk_out['D'] = 0x80; vk_out[VK_RIGHT] = 0x80; key_cnt++; }

            const float rx = static_cast<float>(xs.Gamepad.sThumbRX) / 32767.0f;
            const float ry = static_cast<float>(xs.Gamepad.sThumbRY) / 32767.0f;
            const float rmag = std::sqrt(rx * rx + ry * ry);
            constexpr float kRdz = 0.16f;
            static float s_kbm_rx_acc = 0.0f;
            static float s_kbm_ry_acc = 0.0f;
            if (rmag > kRdz) {
                float rnorm = std::min(1.0f, (rmag - kRdz) / (1.0f - kRdz));
                float rcurv = rnorm * (0.35f + 0.65f * rnorm);
                float dt_c = static_cast<float>(std::clamp(dt_s, 0.001, 0.05));
                s_kbm_rx_acc += (rx / rmag) * rcurv * 950.0f * dt_c;
                s_kbm_ry_acc += (-ry / rmag) * rcurv * 720.0f * dt_c;
                int32_t dx = static_cast<int32_t>(s_kbm_rx_acc);
                int32_t dy = static_cast<int32_t>(s_kbm_ry_acc);
                s_kbm_rx_acc -= static_cast<float>(dx);
                s_kbm_ry_acc -= static_cast<float>(dy);
                if (dx != 0) InterlockedExchangeAdd(reinterpret_cast<volatile LONG*>(&g_input->mouse_dx), dx);
                if (dy != 0) InterlockedExchangeAdd(reinterpret_cast<volatile LONG*>(&g_input->mouse_dy), dy);
            } else {
                s_kbm_rx_acc = 0.0f;
                s_kbm_ry_acc = 0.0f;
            }

            if (xs.Gamepad.bRightTrigger > 60) {
                dik[DIK_W] = 0x80;     vk_out['W'] = 0x80;
                dik[DIK_LCTRL] = 0x80; vk_out[VK_LCONTROL] = 0x80;
                mb[0] = 0x80;
                key_cnt++;
            }
            if (xs.Gamepad.bLeftTrigger > 60) {
                dik[DIK_S] = 0x80; vk_out['S'] = 0x80;
                mb[1] = 0x80;
                key_cnt++;
            }
            if (b & XBTN_A)     { dik[DIK_RETURN] = 0x80; vk_out[VK_RETURN] = 0x80; dik[DIK_SPACE] = 0x80; vk_out[VK_SPACE] = 0x80; key_cnt++; }
            if (b & XBTN_B)     { dik[DIK_BACK] = 0x80;   vk_out[VK_BACK] = 0x80;   dik[DIK_C] = 0x80;     vk_out['C'] = 0x80;      key_cnt++; }
            if (b & XBTN_X)     { dik[DIK_LSHIFT] = 0x80; vk_out[VK_LSHIFT] = 0x80; vk_out[VK_SHIFT] = 0x80; key_cnt++; }
            if (b & XBTN_Y)     { dik[DIK_F] = 0x80;      vk_out['F'] = 0x80; key_cnt++; }
            if (b & XBTN_LB)    { dik[DIK_Q] = 0x80;      vk_out['Q'] = 0x80; key_cnt++; }
            if (b & XBTN_RB)    { dik[DIK_E] = 0x80;      vk_out['E'] = 0x80; key_cnt++; }
            if (b & XBTN_LS)    { dik[DIK_H] = 0x80;      vk_out['H'] = 0x80; key_cnt++; }
            if (b & XBTN_RS)    { dik[DIK_R] = 0x80;      vk_out['R'] = 0x80; mb[2] = 0x80; key_cnt++; }
            if (b & XBTN_START) { dik[DIK_ESC] = 0x80;    vk_out[VK_ESCAPE] = 0x80; key_cnt++; }
            if (b & XBTN_BACK)  { dik[DIK_V] = 0x80;      vk_out['V'] = 0x80; key_cnt++; }
        }
    } else {
        g_input->reserved[4] = 0u;
        g_input->reserved[5] = 0u;
        g_input->reserved[6] = 0u;
        g_input->reserved[7] = g_cfg.gamepad_direct_mode ? 2u : 0u;
        g_lb_back_hold_s = 0.0;
        g_pad_fs_hold_s = 0.0;
        g_pad_menu_hold_s = 0.0;
        g_pad_pick_hold_s = 0.0;
    }
    g_pad_connected.store(any_pad, std::memory_order_relaxed);
    g_active_keys_count.store(key_cnt, std::memory_order_relaxed);

    memcpy(g_input->dik_keys, dik, 256);
    memcpy(g_input->vk_keys, vk_out, 256);
    memcpy(g_input->mouse_buttons, mb, 8);
    g_input->active = active ? 1 : 0;
    InterlockedIncrement(reinterpret_cast<volatile LONG*>(&g_input->seq));
}

void VISE_CALL on_key(void*, uint32_t vk_code, int32_t down, uint32_t) {
    if (!down) return;
    if (g_calib_active.load(std::memory_order_relaxed) && g_rebind_slot.load(std::memory_order_relaxed) >= 0) {
        if (vk_code == VK_ESCAPE) g_rebind_cancel.store(true);
        else if (vk_code >= 8 && vk_code < 256) g_rebind_captured_vk.store(vk_code);
        return;
    }
    int slot = find_hotkey_slot(vk_code);
    if (slot >= 0) {
        trigger_hotkey_slot(slot);
    }
}

void VISE_CALL on_tick(void*, double dt_seconds) {
    g_anim_time_s += dt_seconds;
    if (g_console_active.load()) g_session_elapsed_s += dt_seconds;
    if (g_calib_notice_s > 0.0) g_calib_notice_s -= dt_seconds;
    if (g_mode_toast_s > 0.0) g_mode_toast_s -= dt_seconds;

    // Hot-reload language / hotkeys if ViceBoxLauncher modified vc_console.ini while GTA VI is running
    g_ini_watch_accum_s += dt_seconds;
    if (g_ini_watch_accum_s >= 1.0 && g_rebind_slot.load(std::memory_order_relaxed) < 0) {
        g_ini_watch_accum_s = 0.0;
        uint64_t mt = get_file_mtime(g_ini_path);
        if (mt != 0 && mt != g_ini_last_mtime) {
            reload_live_prefs_from_ini();
        }
    }

    if (g_bink_3d_enabled.load() && !g_bink_hooks_installed) {
        install_bink_iat_hooks();
    }

    bool gameplay_cam = g_has_natives ? is_gameplay_cam_rendering() : true;
    if (gameplay_cam) {
        g_console_auto_suppressed = false;
        g_boot_198f_active.store(false, std::memory_order_relaxed);
        g_boot_198f_done.store(false, std::memory_order_relaxed);
        g_dash_elapsed_s = 0.0;
        if (g_launcher_active.load() && !g_console_active.load()) {
            close_game_launcher(false);
        }
    }
    // Safety timeout: 198-frame boot clip is ~6.6s at 30fps; never let g_boot_198f_active stay stuck true!
    if (g_boot_198f_active.load(std::memory_order_relaxed)) {
        uint64_t t0 = g_boot_198f_start_ms.load(std::memory_order_relaxed);
        if (t0 != 0 && (GetTickCount64() - t0) >= 8500ULL) {
            g_boot_198f_active.store(false, std::memory_order_relaxed);
            g_boot_198f_done.store(true, std::memory_order_relaxed);
        }
    }

    // If native console exited while in 3D TV mode (2D overlay OFF), cleanly stop session so Jason is NEVER stuck frozen!
    if (g_has_natives && g_console_active.load() && g_using_native_console_cam &&
        g_session_elapsed_s > 0.5 && gameplay_cam) {
        if (g_cfg.enable_2d_overlay) {
            if (g_live_tv_pose_valid) {
                lock_tv_script_camera(g_live_tv_pos, g_live_tv_rot, g_live_tv_fov);
            } else if (g_cfg.has_saved_spot) {
                vise::Vec3 pos{g_cfg.cam_x, g_cfg.cam_y, g_cfg.cam_z};
                vise::Vec3 rot{g_cfg.cam_rx, g_cfg.cam_ry, g_cfg.cam_rz};
                lock_tv_script_camera(pos, rot, g_cfg.cam_fov);
            }
            g_using_native_console_cam = false;
            log_info("vc_console: Native console exited; locked TV camera (2D overlay mode)");
        } else {
            char msg[160];
            snprintf(msg, sizeof(msg),
                     "vc_console: Native console exited at t=%.1fs; stopping session cleanly so Jason regains full control",
                     g_session_elapsed_s);
            log_info(msg);
            stop_vc_session();
            return;
        }
    }

    bool dash_now = false;
    if (g_has_natives && !gameplay_cam) {
        if (g_cfg.has_console_cam) {
            vise::Vec3 fc = get_final_rendered_cam_coord();
            float dx = fc.x - g_cfg.console_cam_x;
            float dy = fc.y - g_cfg.console_cam_y;
            float dz = fc.z - g_cfg.console_cam_z;
            dash_now = std::sqrt(dx * dx + dy * dy + dz * dz) <= 1.5f;
        } else {
            vise::game::Player player(g_host);
            vise::NativeHandle ped = player.ped_handle();
            if (is_ped_indoors(ped) && get_active_prompt_count() >= 3u) {
                dash_now = true;
            }
        }
    }
    g_console_dash_active.store(dash_now);

    if (dash_now && g_has_natives) {
        g_live_tv_pos = get_final_rendered_cam_coord();
        g_live_tv_rot = get_final_rendered_cam_rot();
        float fov = get_final_rendered_cam_fov();
        g_live_tv_fov = (fov >= 10.0f && fov <= 120.0f) ? fov : 50.0f;
        g_live_tv_pose_valid = (g_live_tv_pos.x != 0.0f || g_live_tv_pos.y != 0.0f || g_live_tv_pos.z != 0.0f);
        if (g_live_tv_pose_valid && !g_cfg.has_saved_spot) {
            vise::game::Player player(g_host);
            vise::NativeHandle ped = player.ped_handle();
            if (ped.valid()) {
                vise::Vec3 p = vise::game::Entity(g_host, ped).coords(true);
                g_cfg.has_saved_spot = 1;
                g_cfg.spot_x = p.x; g_cfg.spot_y = p.y; g_cfg.spot_z = p.z;
                g_cfg.cam_x = g_live_tv_pos.x; g_cfg.cam_y = g_live_tv_pos.y; g_cfg.cam_z = g_live_tv_pos.z;
                g_cfg.cam_rx = g_live_tv_rot.x; g_cfg.cam_ry = g_live_tv_rot.y; g_cfg.cam_rz = g_live_tv_rot.z;
                g_cfg.cam_fov = g_live_tv_fov;
                save_config();
                log_info("vc_console: Auto-saved TV spot & camera pose for direct F6/E launch");
            }
        }
    }

    if (dash_now && !g_prev_dash_active && !g_console_active.load()) {
        g_dash_elapsed_s = 0.0;
        g_boot_198f_done.store(false, std::memory_order_relaxed);
        vise::Vec3 fc = get_final_rendered_cam_coord();
        char msg[160];
        snprintf(msg, sizeof(msg),
                 "vc_console: Jason sat at TV console (cam=%.2f,%.2f,%.2f auto=%d bink_3d=%d)",
                 fc.x, fc.y, fc.z, g_cfg.auto_launch_on_console, g_cfg.bink_3d_mode);
        log_info(msg);
    }
    g_prev_dash_active = dash_now;
    if (dash_now) g_dash_elapsed_s += dt_seconds;

    // Wait for GTA VI's 198-frame console boot clip to finish cleanly BEFORE opening our 3D TV Launcher / spawning games!
    // This completely prevents the 15s console boot watchdog from ever kicking Jason off the TV!
    bool boot_clip_finished = g_boot_198f_done.load(std::memory_order_relaxed) ||
                              (!g_boot_198f_active.load(std::memory_order_relaxed) && g_dash_elapsed_s >= 1.5);
    if (dash_now && boot_clip_finished && g_cfg.auto_launch_on_console &&
        !g_console_active.load() && !g_launcher_active.load() && !g_console_auto_suppressed) {
        if (g_cfg.show_launcher_on_sit) {
            open_game_launcher();
        } else {
            start_vc_session();
        }
    }

    // Enforce native GTA VI built-in TV game blocker whenever sitting at Jason's TV (blocks Street Trash / Time Jackers / Tenebrae Lux!)
    if (!g_console_active.load() && !g_launcher_active.load() && !g_calib_active.load()) {
        if (dash_now && g_cfg.block_native_tv_games) {
            install_game_wndproc();
            install_vodka_input_iat_hooks();
            set_gta_native_tv_guard(true);
        } else if (g_tv_native_guard_active.load(std::memory_order_relaxed)) {
            g_tv_native_guard_active.store(false, std::memory_order_relaxed);
            set_gta_input_suppressed(false);
            remove_game_wndproc();
        }
    }

    if (is_host_foreground() && g_rebind_slot.load(std::memory_order_relaxed) < 0) {
        for (int i = 0; i < 5; ++i) {
            uint32_t bvk = g_bind_vk[i].load(std::memory_order_relaxed);
            if (bvk >= 8 && bvk < 256 && vk_just_pressed(static_cast<int>(bvk))) {
                trigger_hotkey_slot(i);
            }
        }
        // Global Gamepad shortcuts when not playing an embedded game (no keyboard needed!)
        if (!g_console_active.load() && !g_launcher_active.load() && !g_calib_active.load()) {
            RawXInputState gxs{};
            if (read_first_xinput(gxs)) {
                g_pad_connected.store(true, std::memory_order_relaxed);
                WORD gb = gxs.Gamepad.wButtons;
                // Hold RB + Back (0.45s) -> Open ViceBox Settings Menu from anywhere!
                if ((gb & XBTN_RB) && (gb & XBTN_BACK)) {
                    g_pad_menu_hold_s += dt_seconds;
                    if (g_pad_menu_hold_s >= 0.45) {
                        g_pad_menu_hold_s = 0.0;
                        g_toggle_calib_req.store(true);
                    }
                } else {
                    g_pad_menu_hold_s = 0.0;
                }
                // While sitting at Jason's TV (or near spot): Hold LB + Y (0.35s) -> Open ViceBox 3D TV Launcher!
                if ((dash_now || g_near_spot.load()) && (gb & XBTN_LB) && (gb & XBTN_Y)) {
                    g_pad_pick_hold_s += dt_seconds;
                    if (g_pad_pick_hold_s >= 0.35) {
                        g_pad_pick_hold_s = 0.0;
                        g_toggle_console_req.store(true);
                    }
                } else {
                    g_pad_pick_hold_s = 0.0;
                }
            } else {
                g_pad_connected.store(false, std::memory_order_relaxed);
                g_pad_menu_hold_s = 0.0;
                g_pad_pick_hold_s = 0.0;
            }
        }
    }

    // Handle Interactive Console Game Launcher (Mouse + Keyboard + Gamepad!)
    if (g_launcher_active.load() && !g_calib_active.load()) {
        install_game_wndproc();
        set_gta_input_suppressed(true);
        poll_menu_mouse_and_click(false);
        ensure_default_games();
        int n_games = static_cast<int>(g_cfg.games.size());
        if (n_games > 8) n_games = 8;

        // Full Gamepad navigation inside 3D TV Launcher (Stick/D-Pad, A=Play, X=Fullscreen, Y/Start=Settings, B=Close)
        if (g_launcher_pad_cd_s > 0.0) g_launcher_pad_cd_s -= dt_seconds;
        RawXInputState xs{};
        if (read_first_xinput(xs)) {
            g_pad_connected.store(true, std::memory_order_relaxed);
            if (g_launcher_pad_cd_s <= 0.0) {
                WORD b = xs.Gamepad.wButtons;
                if ((b & XBTN_DPAD_LEFT) || xs.Gamepad.sThumbLX < -12000) {
                    g_launcher_nav_delta.fetch_sub(1);
                    g_launcher_pad_cd_s = 0.20;
                } else if ((b & XBTN_DPAD_RIGHT) || xs.Gamepad.sThumbLX > 12000) {
                    g_launcher_nav_delta.fetch_add(1);
                    g_launcher_pad_cd_s = 0.20;
                } else if (b & XBTN_A) {
                    g_launcher_confirm_req.store(true);
                    g_launcher_pad_cd_s = 0.30;
                } else if (b & XBTN_X) {
                    g_toggle_fs_req.store(true);
                    g_launcher_pad_cd_s = 0.32;
                } else if ((b & XBTN_Y) || (b & XBTN_START)) {
                    g_toggle_calib_req.store(true);
                    g_launcher_pad_cd_s = 0.32;
                } else if (b & XBTN_B) {
                    g_launcher_close_req.store(true);
                    g_launcher_pad_cd_s = 0.30;
                }
            }
        }

        // Helper: map normalized window cursor (0..1) into normalized TV screen coords (0..1)
        auto map_to_tv_norm = [&](float& out_tx, float& out_ty) -> bool {
            if (!g_menu_mouse_valid.load(std::memory_order_relaxed)) return false;
            float nx = g_menu_mouse_nx.load(std::memory_order_relaxed);
            float ny = g_menu_mouse_ny.load(std::memory_order_relaxed);
            if (g_fullscreen_now.load(std::memory_order_relaxed)) {
                out_tx = nx; out_ty = ny;
                return true;
            }
            if (g_cfg.tv_w <= 0.05f || g_cfg.tv_h <= 0.05f) return false;
            out_tx = (nx - g_cfg.tv_x) / g_cfg.tv_w;
            out_ty = (ny - g_cfg.tv_y) / g_cfg.tv_h;
            return (out_tx >= 0.0f && out_tx <= 1.0f && out_ty >= 0.0f && out_ty <= 1.0f);
        };

        // Mouse hover over game cards directly on Jason's 3D TV screen!
        float tx = 0.0f, ty = 0.0f;
        if (map_to_tv_norm(tx, ty)) {
            for (int i = 0; i < g_launcher_card_count && i < n_games; ++i) {
                const auto& r = g_launcher_card_norm[i];
                if (tx >= r.x && tx <= r.x + r.w && ty >= r.y && ty <= r.y + r.h) {
                    g_launcher_sel.store(i, std::memory_order_relaxed);
                    break;
                }
            }
        }

        int nav = g_launcher_nav_delta.exchange(0);
        if (nav != 0 && n_games > 0) {
            int s = (g_launcher_sel.load() + nav) % n_games;
            if (s < 0) s += n_games;
            g_launcher_sel.store(s);
        }

        if (g_launcher_lclick.exchange(false)) {
            if (map_to_tv_norm(tx, ty)) {
                for (int i = 0; i < g_launcher_card_count && i < n_games; ++i) {
                    const auto& r = g_launcher_card_norm[i];
                    if (tx >= r.x && tx <= r.x + r.w && ty >= r.y && ty <= r.y + r.h) {
                        g_launcher_sel.store(i);
                        g_launch_game_req.store(i);
                        break;
                    }
                }
            }
        }

        if (g_launcher_confirm_req.exchange(false) && n_games > 0) {
            int s = g_launcher_sel.load();
            if (s >= 0 && s < n_games) g_launch_game_req.store(s);
        }

        if (g_launcher_close_req.exchange(false)) {
            close_game_launcher(true);
        } else {
            // Re-render 960x540 3D TV Launcher framebuffer whenever selection/state changed!
            render_3d_tv_launcher_buffer(false);
        }
    }

    if (g_calib_active.load()) {
        install_game_wndproc();
        set_gta_input_suppressed(true);
        if (g_rebind_slot.load(std::memory_order_relaxed) < 0) {
            poll_menu_mouse_and_click(true);
        }

        // Handle active keybind capture
        int rebind_row = g_rebind_slot.load(std::memory_order_relaxed);
        if (rebind_row >= 0 && rebind_row < 5) {
            if (g_rebind_cancel.exchange(false)) {
                g_rebind_slot.store(-1);
                g_rebind_captured_vk.store(0);
                g_rebind_cooldown_until_ms.store(GetTickCount64() + 350ULL);
                g_calib_notice_text = tr("Назначение клавиши отменено", "Key rebind cancelled");
                g_calib_notice_s = 2.0;
            } else {
                uint32_t cap = g_rebind_captured_vk.exchange(0);
                if (cap >= 8 && cap < 256) {
                    int target_slot = kBindRowToSlot[rebind_row];
                    uint32_t* cfg_slots[5] = {
                        &g_cfg.key_toggle_vc, &g_cfg.key_menu, &g_cfg.key_mode_3d,
                        &g_cfg.key_stop_vc, &g_cfg.key_fullscreen
                    };
                    uint32_t old_vk = *cfg_slots[target_slot];
                    // If another action already uses this key, swap them cleanly
                    for (int s = 0; s < 5; ++s) {
                        if (s != target_slot && *cfg_slots[s] == cap) {
                            *cfg_slots[s] = old_vk;
                        }
                    }
                    *cfg_slots[target_slot] = cap;
                    sync_bind_atomics();
                    save_config();
                    g_rebind_slot.store(-1);
                    g_rebind_cooldown_until_ms.store(GetTickCount64() + 400ULL);
                    g_prev_vk[cap & 0xFF] = 1;
                    g_calib_notice_text = std::string(tr("Бинд сохранён: [", "Keybind saved: [")) + vk_to_name(cap) + "]";
                    g_calib_notice_s = 2.5;
                }
            }
            // Discard queued clicks/nav while waiting for key
            g_menu_lclick.store(false);
            g_menu_nav_delta.store(0);
            g_menu_adj_delta.store(0);
        } else {
            int cur_tab = g_menu_tab.load(std::memory_order_relaxed);
            int item_cnt = (cur_tab == 0) ? kMainMenuItemCount : kBindMenuItemCount;

            auto activate_fullscreen_btn = [&]() {
                g_console_auto_suppressed = false;
                bool entering_fs = !g_fullscreen_now.load();
                if (!g_console_active.load()) {
                    start_vc_session();
                    entering_fs = true;
                }
                g_fullscreen_now.store(entering_fs);
                g_hud_btn_hovered.store(-1, std::memory_order_relaxed);
                g_calib_active.store(false);
                g_rebind_slot.store(-1);
                clear_wnd_vk_down();
            };

            // Mouse hover updates selected row ONLY when mouse moved (never fights Up/Down arrows!)
            if (g_menu_mouse_valid.load(std::memory_order_relaxed) && g_menu_panel_w > 10.0f && g_menu_row_h > 1.0f) {
                float mx = g_menu_mouse_nx.load(std::memory_order_relaxed) * g_last_vw;
                float my = g_menu_mouse_ny.load(std::memory_order_relaxed) * g_last_vh;
                if (std::fabs(mx - g_last_hover_mx) > 1.0f || std::fabs(my - g_last_hover_my) > 1.0f) {
                    g_last_hover_mx = mx;
                    g_last_hover_my = my;
                    if (mx >= g_menu_panel_x + 12.0f && mx <= g_menu_panel_x + g_menu_panel_w - 12.0f) {
                        if (my >= g_menu_fs_btn_y && my <= g_menu_fs_btn_y + g_menu_fs_btn_h) {
                            g_menu_sel.store(-1, std::memory_order_relaxed);
                        } else if (my >= g_menu_row_y0 && my < g_menu_row_y0 + item_cnt * g_menu_row_h) {
                            int hover = static_cast<int>((my - g_menu_row_y0) / g_menu_row_h);
                            if (hover >= 0 && hover < item_cnt) g_menu_sel.store(hover, std::memory_order_relaxed);
                        }
                    }
                }
            }

            // Full Gamepad navigation inside ViceBox Settings Menu!
            if (g_menu_pad_cd_s > 0.0) g_menu_pad_cd_s -= dt_seconds;
            RawXInputState mxs{};
            if (read_first_xinput(mxs)) {
                g_pad_connected.store(true, std::memory_order_relaxed);
                if (g_menu_pad_cd_s <= 0.0) {
                    WORD mb = mxs.Gamepad.wButtons;
                    if ((mb & XBTN_DPAD_UP) || mxs.Gamepad.sThumbLY > 14000) {
                        g_menu_nav_delta.fetch_sub(1);
                        g_menu_pad_cd_s = 0.17;
                    } else if ((mb & XBTN_DPAD_DOWN) || mxs.Gamepad.sThumbLY < -14000) {
                        g_menu_nav_delta.fetch_add(1);
                        g_menu_pad_cd_s = 0.17;
                    } else if ((mb & XBTN_DPAD_LEFT) || mxs.Gamepad.sThumbLX < -14000) {
                        g_menu_adj_delta.store(-1);
                        g_menu_pad_cd_s = 0.19;
                    } else if ((mb & XBTN_DPAD_RIGHT) || mxs.Gamepad.sThumbLX > 14000) {
                        g_menu_adj_delta.store(1);
                        g_menu_pad_cd_s = 0.19;
                    } else if ((mb & XBTN_LB) || (mb & XBTN_RB)) {
                        int nt = cur_tab ? 0 : 1;
                        g_menu_tab.store(nt);
                        g_menu_sel.store(0);
                        cur_tab = nt;
                        item_cnt = (cur_tab == 0) ? kMainMenuItemCount : kBindMenuItemCount;
                        g_menu_pad_cd_s = 0.25;
                    } else if (mb & XBTN_A) {
                        g_menu_adj_delta.store(2);
                        g_menu_pad_cd_s = 0.25;
                    } else if (mb & XBTN_X) {
                        activate_fullscreen_btn();
                        g_menu_pad_cd_s = 0.32;
                    } else if (mb & XBTN_B) {
                        g_menu_close_req.store(true);
                        g_menu_pad_cd_s = 0.28;
                    }
                }
            }

            int nav = g_menu_nav_delta.exchange(0);
            if (nav != 0) {
                int s = g_menu_sel.load() + nav;
                if (s < -1) s = item_cnt - 1;
                if (s >= item_cnt) s = -1;
                g_menu_sel.store(s);
            }

            int adj = g_menu_adj_delta.exchange(0);
            if (g_menu_lclick.exchange(false)) {
                float mx = g_menu_mouse_nx.load(std::memory_order_relaxed) * g_last_vw;
                float my = g_menu_mouse_ny.load(std::memory_order_relaxed) * g_last_vh;
                if (mx >= g_menu_panel_x + 12.0f && mx <= g_menu_panel_x + g_menu_panel_w - 12.0f) {
                    if (my >= g_menu_fs_btn_y && my <= g_menu_fs_btn_y + g_menu_fs_btn_h) {
                        g_menu_sel.store(-1);
                        adj = 2;
                    } else if (my >= g_menu_tab_y && my <= g_menu_tab_y + g_menu_tab_h) {
                        float mid = g_menu_panel_x + g_menu_panel_w * 0.5f;
                        int new_tab = (mx < mid) ? 0 : 1;
                        if (new_tab != cur_tab) {
                            g_menu_tab.store(new_tab);
                            g_menu_sel.store(0);
                            cur_tab = new_tab;
                            item_cnt = (cur_tab == 0) ? kMainMenuItemCount : kBindMenuItemCount;
                        }
                    } else if (my >= g_menu_row_y0 && my < g_menu_row_y0 + item_cnt * g_menu_row_h) {
                        int row = static_cast<int>((my - g_menu_row_y0) / g_menu_row_h);
                        if (row >= 0 && row < item_cnt) {
                            g_menu_sel.store(row);
                            if (cur_tab == 0 && (row == 5 || row == 8 || row == 10) && mx > g_menu_panel_x + g_menu_panel_w * 0.55f) {
                                adj = (mx < g_menu_panel_x + g_menu_panel_w * 0.77f) ? -1 : 1;
                            } else {
                                adj = 2;
                            }
                        }
                    }
                }
            }

            if (adj != 0) {
                int sel = g_menu_sel.load();
                int dir = (adj < 0) ? -1 : 1;
                if (sel == -1) {
                    activate_fullscreen_btn();
                } else if (cur_tab == 0) {
                    switch (sel) {
                        case 0: // Open Interactive Game Launcher
                            g_console_auto_suppressed = false;
                            open_game_launcher();
                            break;
                        case 1: // Restart active game
                            g_console_auto_suppressed = false;
                            g_calib_active.store(false);
                            g_restart_vc_req.store(true);
                            break;
                        case 2: // Console sit behavior: Game Launcher -> Direct Launch -> Off
                            if (g_cfg.auto_launch_on_console && g_cfg.show_launcher_on_sit) {
                                g_cfg.show_launcher_on_sit = 0;
                            } else if (g_cfg.auto_launch_on_console && !g_cfg.show_launcher_on_sit) {
                                g_cfg.auto_launch_on_console = 0;
                            } else {
                                g_cfg.auto_launch_on_console = 1;
                                g_cfg.show_launcher_on_sit = 1;
                            }
                            save_config();
                            break;
                        case 3: // Block GTA VI's built-in console games (Street Trash / Time Jackers / Tenebrae Lux)
                            g_cfg.block_native_tv_games = g_cfg.block_native_tv_games ? 0 : 1;
                            save_config();
                            break;
                        case 4: // Gamepad forwarding mode: DirectInput/Native vs KBM Emulation
                            g_cfg.gamepad_direct_mode = g_cfg.gamepad_direct_mode ? 0 : 1;
                            save_config();
                            break;
                        case 5: { // Smart TV-only GTA VI FPS Stabilizer (0=OFF, 20, 25, 30)
                            static constexpr int kStabOpts[] = { 0, 20, 25, 30 };
                            int idx = 0;
                            for (int i = 0; i < 4; ++i) if (kStabOpts[i] == g_cfg.tv_fps_stabilizer) idx = i;
                            idx = (idx + dir + 4) % 4;
                            g_cfg.tv_fps_stabilizer = kStabOpts[idx];
                            save_config();
                            break;
                        }
                        case 6: // Output mode: 3D Bink TV vs 2D Overlay
                            if (g_cfg.bink_3d_mode && !g_cfg.enable_2d_overlay) {
                                g_cfg.bink_3d_mode = 0;
                                g_cfg.enable_2d_overlay = 1;
                                g_bink_3d_enabled.store(false);
                                g_last_bink_inject_ms.store(0);
                            } else {
                                g_cfg.bink_3d_mode = 1;
                                g_cfg.enable_2d_overlay = 0;
                                g_bink_3d_enabled.store(true);
                                install_bink_iat_hooks();
                            }
                            save_config();
                            break;
                        case 7: // 3D Fast Path (Zero-Decode + 1:1 VC Sync)
                            g_cfg.fast_bink_path = g_cfg.fast_bink_path ? 0 : 1;
                            g_fast_bink_enabled.store(g_cfg.fast_bink_path);
                            save_config();
                            break;
                        case 8: { // VC FPS Limit
                            static constexpr int kFpsOpts[] = { 20, 30, 45, 60, 999 };
                            int idx = 1;
                            for (int i = 0; i < 5; ++i) if (kFpsOpts[i] == g_cfg.vc_fps_limit) idx = i;
                            idx = (idx + dir + 5) % 5;
                            g_cfg.vc_fps_limit = kFpsOpts[idx];
                            if (g_input) g_input->reserved[0] = static_cast<uint32_t>(g_cfg.vc_fps_limit);
                            save_config();
                            break;
                        }
                        case 9: // Aspect ratio 16:9 vs 4:3
                            g_cfg.keep_aspect = g_cfg.keep_aspect ? 0 : 1;
                            g_keep_aspect_3d.store(g_cfg.keep_aspect);
                            save_config();
                            break;
                        case 10: // TV Brightness 80..130%
                            g_cfg.tv_brightness += dir * 5;
                            if (g_cfg.tv_brightness < 80) g_cfg.tv_brightness = 130;
                            if (g_cfg.tv_brightness > 130) g_cfg.tv_brightness = 80;
                            g_tv_brightness_pct.store(g_cfg.tv_brightness);
                            save_config();
                            break;
                        case 11: // Scanlines (2D)
                            g_cfg.scanlines = g_cfg.scanlines ? 0 : 1;
                            save_config();
                            break;
                        case 12: // Interface language RU / EN
                            g_cfg.language = is_en() ? "ru" : "en";
                            g_tv_ui_last_keys.clear();
                            save_config();
                            break;
                        case 13: // Save TV spot & camera
                            save_current_tv_spot();
                            break;
                        case 14: // Reset defaults
                            g_cfg.tv_x = 0.1750f; g_cfg.tv_y = 0.1600f;
                            g_cfg.tv_w = 0.6600f; g_cfg.tv_h = 0.6620f;
                            g_cfg.vc_fps_limit = 30;
                            g_cfg.tv_fps_stabilizer = 0;
                            g_cfg.block_native_tv_games = 1;
                            g_cfg.gamepad_direct_mode = 1;
                            g_cfg.fast_bink_path = 1;
                            g_cfg.keep_aspect = 0;
                            g_cfg.tv_brightness = 100;
                            g_cfg.auto_launch_on_console = 1;
                            g_cfg.bink_3d_mode = 1;
                            g_cfg.enable_2d_overlay = 0;
                            g_bink_3d_enabled.store(true);
                            g_fast_bink_enabled.store(1);
                            g_keep_aspect_3d.store(0);
                            g_tv_brightness_pct.store(100);
                            if (g_input) g_input->reserved[0] = 30u;
                            save_config();
                            g_calib_notice_text = tr("Настройки сброшены по умолчанию!", "Settings reset to defaults!");
                            g_calib_notice_s = 2.5;
                            break;
                        case 15: // Save & Close
                            save_config();
                            g_menu_close_req.store(true);
                            break;
                        default:
                            break;
                    }
                } else {
                    // Tab 1: Keybinds editor
                    if (sel >= 0 && sel < 5) {
                        g_rebind_captured_vk.store(0);
                        g_rebind_cancel.store(false);
                        g_rebind_slot.store(sel);
                        g_calib_notice_text = tr("Нажмите любую клавишу (Esc — отмена)...", "Press any key (Esc to cancel)...");
                        g_calib_notice_s = 10.0;
                    } else if (sel == 5) {
                        g_cfg.key_toggle_vc  = VK_HOME;
                        g_cfg.key_menu       = VK_F12;
                        g_cfg.key_mode_3d    = VK_NEXT;
                        g_cfg.key_stop_vc    = VK_END;
                        g_cfg.key_fullscreen = VK_PRIOR;
                        sync_bind_atomics();
                        save_config();
                        g_calib_notice_text = tr("Бинды сброшены: Home / F12 / PgDn / End / PgUp", "Keybinds reset: Home / F12 / PgDn / End / PgUp");
                        g_calib_notice_s = 2.5;
                    } else if (sel == 6) {
                        g_menu_tab.store(0);
                        g_menu_sel.store(0);
                    }
                }
            }
        }

        if (g_menu_close_req.exchange(false)) {
            save_config();
            g_rebind_slot.store(-1);
            g_calib_active.store(false);
            if (!g_console_active.load()) {
                set_gta_input_suppressed(false);
                remove_game_wndproc();
            }
        }
    }

    int req_game = g_launch_game_req.exchange(-1);
    if (req_game >= 0 && req_game < static_cast<int>(g_cfg.games.size())) {
        g_console_auto_suppressed = false;
        bool same_running = g_console_active.load() && (g_running_game_idx.load() == req_game);
        if (same_running) {
            close_game_launcher(false);
        } else {
            bool keep_fs = g_fullscreen_now.load();
            if (g_console_active.load()) {
                stop_vc_session(true); // Keep Jason's 3D TV Bink attached seamlessly!
            }
            g_cfg.active_game_idx = req_game;
            save_config();
            g_launcher_active.store(false);
            g_calib_active.store(false);
            start_vc_session();
            if (keep_fs) g_fullscreen_now.store(true);
        }
    }

    if (g_restart_vc_req.exchange(false)) {
        if (g_console_active.load()) {
            stop_vc_session(true);
            start_vc_session();
            g_calib_notice_text = tr("Перезапуск игры...", "Restarting game...");
            g_calib_notice_s = 2.5;
        } else {
            start_vc_session();
        }
    }

    if (g_stop_console_req.exchange(false)) {
        if (g_console_active.load()) {
            if (dash_now && g_cfg.block_native_tv_games) {
                // Return seamlessly to ViceBox 3D TV Launcher instead of exposing GTA VI's built-in console games!
                g_fullscreen_now.store(false);
                stop_vc_session(true);
                open_game_launcher();
            } else {
                g_launcher_active.store(false);
                stop_vc_session(false);
            }
        } else {
            g_launcher_active.store(false);
            close_game_launcher(true);
        }
    }
    if (g_toggle_console_req.exchange(false)) {
        if (g_launcher_active.load()) {
            close_game_launcher(true);
        } else {
            open_game_launcher();
        }
    }
    if (g_toggle_bink_req.exchange(false)) {
        bool next = !g_bink_3d_enabled.load();
        g_bink_3d_enabled.store(next);
        g_cfg.bink_3d_mode = next ? 1 : 0;
        if (next) {
            install_bink_iat_hooks();
        } else {
            g_last_bink_inject_ms.store(0);
            remove_bink_iat_hooks();
        }
        save_config();
        g_mode_toast_text = next
            ? tr("Режим: 3D Bink TV (на экране телевизора)", "Mode: 3D Bink TV (in-world screen)")
            : tr("Режим: 2D DX12 TV Оверлей", "Mode: 2D DX12 TV Overlay");
        g_mode_toast_s = 2.5;
        log_info(next ? "vc_console: Bink 3D TV mode ON (IAT hooks installed)" : "vc_console: Bink 3D TV mode OFF (IAT hooks removed)");
    }
    if (g_toggle_calib_req.exchange(false)) {
        bool next = !g_calib_active.load();
        g_calib_active.store(next);
        g_rebind_slot.store(-1);
        clear_wnd_vk_down();
        if (next) {
            g_last_polled_cursor = { -99999, -99999 };
            g_last_hover_mx = -1.0f;
            g_last_hover_my = -1.0f;
            g_menu_raw_mode.store(false, std::memory_order_relaxed);
            float init_nx = (g_last_vw > 640.0f && g_menu_panel_x > 10.0f)
                ? ((g_menu_panel_x + g_menu_panel_w * 0.5f) / g_last_vw) : 0.85f;
            g_menu_mouse_nx.store(init_nx, std::memory_order_relaxed);
            g_menu_mouse_ny.store(0.50f, std::memory_order_relaxed);
            g_menu_mouse_valid.store(true, std::memory_order_relaxed);
            g_prev_lbtn_down = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) ? 1 : 0;
            ClipCursor(nullptr);
            install_game_wndproc();
            set_gta_input_suppressed(true);
        } else {
            save_config();
            if (!g_console_active.load()) {
                set_gta_input_suppressed(false);
                remove_game_wndproc();
            }
        }
    }
    if (g_toggle_fs_req.exchange(false)) {
        bool next = !g_fullscreen_now.load();
        if (next && !g_console_active.load() && !g_launcher_active.load()) {
            open_game_launcher();
        }
        g_fullscreen_now.store(next);
        g_hud_btn_hovered.store(-1, std::memory_order_relaxed);
        clear_wnd_vk_down();
    }

    if (g_console_active.load()) {
        if (!g_vc_spawning.load()) {
            HANDLE proc = nullptr;
            if (g_proc_lock_init) EnterCriticalSection(&g_proc_lock);
            proc = g_vc_proc;
            if (g_proc_lock_init) LeaveCriticalSection(&g_proc_lock);
            bool wincap_alive = g_wincap_active.load(std::memory_order_relaxed) && IsWindow(g_wincap_hwnd.load(std::memory_order_relaxed));
            if (proc && WaitForSingleObject(proc, 0) != WAIT_TIMEOUT && !wincap_alive) {
                log_info("vc_console: child app exited on its own");
                stop_vc_session();
            } else {
                // Auto-retry ONLY for proxy-DLL games (e.g. gta-vc.exe) if stalled at 0% CPU during cold start — never kill Chrome/WindowCapture!
                if (g_frame && !g_frame->vc_ready && g_frame->write_seq == 0 &&
                    g_capture_route.load() == CaptureRoute::Proxy) {
                    g_vc_spawn_wait_s += dt_seconds;
                    if (g_vc_spawn_wait_s >= 18.0 && g_vc_retry_count < 2) {
                        g_vc_spawn_wait_s = 0.0;
                        g_vc_retry_count++;
                        log_warn("vc_console: gta-vc.exe stalled during startup (vc_ready=0 after 18s); auto-retrying");
                        HANDLE old_proc = nullptr;
                        if (g_proc_lock_init) EnterCriticalSection(&g_proc_lock);
                        old_proc = g_vc_proc;
                        g_vc_proc = nullptr;
                        g_vc_pid = 0;
                        if (g_proc_lock_init) LeaveCriticalSection(&g_proc_lock);
                        if (old_proc) {
                            TerminateProcess(old_proc, 0);
                            CloseHandle(old_proc);
                        }
                        g_vc_spawning.store(true);
                        HANDLE th = CreateThread(nullptr, 0, spawn_vc_thread, nullptr, 0, nullptr);
                        if (th) CloseHandle(th);
                        else g_vc_spawning.store(false);
                    }
                } else {
                    g_vc_spawn_wait_s = 0.0;
                }
                update_input_forwarding(dt_seconds);
            }
        } else {
            update_input_forwarding(dt_seconds);
        }

        // Live FPS measurement & dynamic VC FPS limit sync
        if (g_input) {
            g_input->reserved[0] = static_cast<uint32_t>(g_cfg.vc_fps_limit);
        }
        g_gta_tick_count++;
        g_fps_accum_s += dt_seconds;
        if (g_fps_accum_s >= 1.0) {
            uint32_t cur_vc  = g_frame ? static_cast<uint32_t>(g_frame->write_seq) : 0;
            uint32_t cur_tv  = g_tv_inject_count.load(std::memory_order_relaxed);
            uint32_t cur_bw  = g_tv_binkwait_count.load(std::memory_order_relaxed);
            uint32_t cur_obw = g_other_binkwait_count.load(std::memory_order_relaxed);
            uint32_t cur_dec = g_tv_decode_count.load(std::memory_order_relaxed);
            uint32_t cur_dir = g_tv_direct_count.load(std::memory_order_relaxed);
            g_vc_fps_measured  = static_cast<int>((cur_vc - g_fps_last_vc_seq) / g_fps_accum_s + 0.5);
            g_tv_fps_measured  = static_cast<int>((cur_tv - g_fps_last_tv_cnt) / g_fps_accum_s + 0.5);
            g_bw_fps_measured  = static_cast<int>((cur_bw - g_fps_last_bw_cnt) / g_fps_accum_s + 0.5);
            g_obw_fps_measured = static_cast<int>((cur_obw - g_fps_last_obw_cnt) / g_fps_accum_s + 0.5);
            g_dec_fps_measured = static_cast<int>((cur_dec - g_fps_last_dec_cnt) / g_fps_accum_s + 0.5);
            g_dir_fps_measured = static_cast<int>((cur_dir - g_fps_last_dir_cnt) / g_fps_accum_s + 0.5);
            g_gta_fps_measured = static_cast<int>(g_gta_tick_count / g_fps_accum_s + 0.5);
            if (g_vc_fps_measured < 0 || g_vc_fps_measured > 999) g_vc_fps_measured = 0;
            if (g_tv_fps_measured < 0 || g_tv_fps_measured > 999) g_tv_fps_measured = 0;
            if (g_bw_fps_measured < 0 || g_bw_fps_measured > 999) g_bw_fps_measured = 0;
            if (g_obw_fps_measured < 0 || g_obw_fps_measured > 999) g_obw_fps_measured = 0;
            if (g_dec_fps_measured < 0 || g_dec_fps_measured > 999) g_dec_fps_measured = 0;
            if (g_dir_fps_measured < 0 || g_dir_fps_measured > 999) g_dir_fps_measured = 0;
            g_fps_last_vc_seq = cur_vc;
            g_fps_last_tv_cnt = cur_tv;
            g_fps_last_bw_cnt = cur_bw;
            g_fps_last_obw_cnt = cur_obw;
            g_fps_last_dec_cnt = cur_dec;
            g_fps_last_dir_cnt = cur_dir;
            g_gta_tick_count = 0;
            g_fps_accum_s = 0.0;

            g_perf_log_accum_s += 1.0;
            if (g_perf_log_accum_s >= 5.0 && g_frame && g_frame->vc_ready) {
                g_perf_log_accum_s = 0.0;
                // Lock-free telemetry read (ZERO g_bink_lock contention on GTA VI script thread!)
                void* tvp = g_tv_bink_ptr.load(std::memory_order_relaxed);
                int active_streams = tvp ? 1 : g_perf_active_streams.load(std::memory_order_relaxed);
                int fn_b = g_perf_fn_before.load(std::memory_order_relaxed);
                int fn_a = g_perf_fn_after.load(std::memory_order_relaxed);
                char pmsg[288];
                snprintf(pmsg, sizeof(pmsg),
                         "vc_console: [PERF] gta_fps=%d bw_fps=%d obw_fps=%d dec_fps=%d dir_fps=%d tv_fps=%d game_fps=%d inject_us=%u yuv_us=%u locked=%d streams=%d fn=%d->%d",
                         g_gta_fps_measured, g_bw_fps_measured, g_obw_fps_measured, g_dec_fps_measured, g_dir_fps_measured, g_tv_fps_measured, g_vc_fps_measured,
                         g_last_inject_us.load(std::memory_order_relaxed),
                         g_last_yuv_us.load(std::memory_order_relaxed),
                         tvp ? 1 : 0,
                         active_streams, fn_b, fn_a);
                log_info(pmsg);
            }
        }

        // Re-assert GTA VI input suppression every tick so other plugins (e.g. vise-menu) cannot clear it
        if (!g_calib_active.load()) {
            set_gta_input_suppressed(true);
        }
    }

    // True 3D TV RenderTarget & Entity Bink attachment — runs for BOTH the 3D TV Game Launcher AND active games!
    if (is_tv_feed_active() && g_has_natives && g_bink_3d_enabled.load()) {
        // Keep the 3D TV buffer populated (either Launcher UI or Loading screen until game vc_ready == 1)
        if (g_launcher_active.load()) {
            render_3d_tv_launcher_buffer(false);
        } else if (g_console_active.load() && !(g_frame && g_frame->vc_ready)) {
            render_3d_tv_launcher_buffer(true);
        }

        if (!g_boot_198f_active.load(std::memory_order_relaxed)) {
            vise::game::NativeInvoker inv(g_host);
            g_bink_probe_cooldown_s -= dt_seconds;
            g_bink_loop_reset_s -= dt_seconds;
            g_tv_probe_cooldown_s -= dt_seconds;
            g_tv_update_cooldown_s -= dt_seconds;

            // 1. Discover Jason's 3D TV entity & its RenderTarget hash/id (direct model lookup first, raycast fallback)
            if (!g_tv_entity.valid() && g_tv_probe_cooldown_s <= 0.0) {
                g_tv_probe_cooldown_s = 1.0;
                vise::Vec3 tv_pos{kJasonTvPosX, kJasonTvPosY, kJasonTvPosZ};
                for (int mi = 0; mi < 2 && !g_tv_entity.valid(); ++mi) {
                    auto obj = inv.call<vise::NativeHandle>(
                        vise::natives::OBJECT::GET_CLOSEST_OBJECT_OF_TYPE,
                        tv_pos, 3.5f, kJasonTvModel, static_cast<uint64_t>(0), mi == 0);
                    if (obj.valid()) {
                        uint32_t rt_hash = inv.call<uint32_t>(vise::natives::ENTITY::_GET_RENDERTARGET_HASH_OF_ENTITY, obj, 0);
                        if (rt_hash == 0) rt_hash = kJasonTvRtHash;
                        int32_t rt_id = inv.call<int32_t>(vise::natives::HUD::_GET_ENTITY_RENDER_TARGET_ID, obj, static_cast<int32_t>(rt_hash));
                        g_tv_entity = obj;
                        g_tv_model = kJasonTvModel;
                        g_tv_rt_hash = rt_hash;
                        g_tv_rt_id = rt_id;
                        char msg[224];
                        snprintf(msg, sizeof(msg),
                                 "vc_console: Found 3D TV via model lookup entity=(0x%llX,0x%llX) model=0x%llX rt_hash=0x%X rt_id=%d",
                                 static_cast<unsigned long long>(g_tv_entity.lo),
                                 static_cast<unsigned long long>(g_tv_entity.hi),
                                 static_cast<unsigned long long>(g_tv_model),
                                 g_tv_rt_hash, g_tv_rt_id);
                        log_info(msg);
                        g_tv_probe_logged = true;
                    }
                }
                if (!g_tv_entity.valid()) {
                    vise::Vec3 cam_pos = get_final_rendered_cam_coord();
                    vise::Vec3 cam_rot = get_final_rendered_cam_rot();
                    if (cam_pos.x == 0.0f && cam_pos.y == 0.0f && cam_pos.z == 0.0f && g_cfg.has_saved_spot) {
                        cam_pos = {g_cfg.cam_x, g_cfg.cam_y, g_cfg.cam_z};
                        cam_rot = {g_cfg.cam_rx, g_cfg.cam_ry, g_cfg.cam_rz};
                    }
                    vise::Vec3 fwd = vise::game::rot_rad_to_forward(cam_rot);
                    vise::Vec3 right = {fwd.y, -fwd.x, 0.0f};
                    vise::game::Player player(g_host);
                    vise::NativeHandle ped = player.ped_handle();
                    vise::game::World world(g_host);

                    const float offsets[5][2] = {
                        { 0.0f,  0.0f},
                        { 0.0f, -0.15f},
                        { 0.0f,  0.15f},
                        {-0.20f, 0.0f},
                        { 0.20f, 0.0f}
                    };
                    const int32_t flag_sets[2] = { 16, -1 };
                    for (int fi = 0; fi < 2 && !g_tv_entity.valid(); ++fi) {
                        for (int oi = 0; oi < 5 && !g_tv_entity.valid(); ++oi) {
                            vise::Vec3 to{
                                cam_pos.x + fwd.x * 4.5f + right.x * offsets[oi][0],
                                cam_pos.y + fwd.y * 4.5f + right.y * offsets[oi][0],
                                cam_pos.z + fwd.z * 4.5f + offsets[oi][1]
                            };
                            auto hit = world.raycast(cam_pos, to, flag_sets[fi], ped, 4);
                            if (hit.has_value() && hit->hit && hit->entity.valid()) {
                                uint64_t model = inv.call<uint64_t>(vise::natives::ENTITY::GET_ENTITY_MODEL, hit->entity);
                                int32_t rt_num = model ? inv.call<int32_t>(vise::natives::GRAPHICS::_GET_RENDERTARGET_NUM_OF_MODEL, model) : 0;
                                uint32_t rt_hash = inv.call<uint32_t>(vise::natives::ENTITY::_GET_RENDERTARGET_HASH_OF_ENTITY, hit->entity, 0);
                                if (rt_hash == 0 && model && rt_num > 0) {
                                    rt_hash = inv.call<uint32_t>(vise::natives::GRAPHICS::_GET_RENDERTARGET_HASH_OF_MODEL, model, 0);
                                }
                                if (rt_num > 0 || rt_hash != 0) {
                                    g_tv_entity = hit->entity;
                                    g_tv_model = model;
                                    g_tv_rt_hash = rt_hash;
                                    g_tv_rt_id = (rt_hash != 0)
                                        ? inv.call<int32_t>(vise::natives::HUD::_GET_ENTITY_RENDER_TARGET_ID, hit->entity, static_cast<int32_t>(rt_hash))
                                        : inv.call<int32_t>(vise::natives::HUD::_GET_ENTITY_RENDER_TARGET_ID, hit->entity, 0);
                                    char msg[256];
                                    snprintf(msg, sizeof(msg),
                                             "vc_console: Found 3D TV via raycast entity=(0x%llX,0x%llX) model=0x%llX rt_num=%d rt_hash=0x%X rt_id=%d",
                                             static_cast<unsigned long long>(g_tv_entity.lo),
                                             static_cast<unsigned long long>(g_tv_entity.hi),
                                             static_cast<unsigned long long>(g_tv_model),
                                             rt_num, g_tv_rt_hash, g_tv_rt_id);
                                    log_info(msg);
                                    g_tv_probe_logged = true;
                                }
                            }
                        }
                    }
                }
            }

            // 2. Track active GTA VI Bink handle (prefer highest ready id >= 1 — longest-lived stream, e.g. handle 6 = 11974f!)
            if (g_active_bink_handle >= 0) {
                int32_t st = inv.call<int32_t>(vise::natives::GRAPHICS::_GET_BINK_MOVIE_LOAD_STATE, g_active_bink_handle);
                if (st != 2) {
                    g_active_bink_handle = -1;
                    g_tv_attached_handle = -1;
                    g_tv_bink_ptr.store(nullptr);
                    g_logged_rt_draw = false;
                    g_bink_probe_cooldown_s = 0.0;
                }
            }
            if (g_active_bink_handle < 0 && g_bink_probe_cooldown_s <= 0.0) {
                g_bink_probe_cooldown_s = 0.5;
                std::string found;
                for (int32_t id = 0; id <= 31; ++id) {
                    int32_t st = inv.call<int32_t>(vise::natives::GRAPHICS::_GET_BINK_MOVIE_LOAD_STATE, id);
                    if (st == 2) {
                        // Prefer highest ready id >= 1 (avoids short handle 0 boot clip and short low-id clips)
                        if (id >= 1) g_active_bink_handle = id;
                        char buf[32];
                        snprintf(buf, sizeof(buf), "%d(st=%d) ", id, st);
                        found += buf;
                    }
                }
                if (!found.empty()) {
                    log_info("vc_console: Ready GTA VI Bink movie handles (st=2): " + found);
                }
                if (g_active_bink_handle >= 0) {
                    g_capture_bink_tid.store(GetCurrentThreadId());
                    inv.call<void>(vise::natives::GRAPHICS::PLAY_BINK_MOVIE, g_active_bink_handle);
                    inv.call<void>(vise::natives::GRAPHICS::SET_BINK_MOVIE_VOLUME, g_active_bink_handle, 0.0f);
                    g_capture_bink_tid.store(0);
                    g_bink_loop_reset_s = 5.0;
                }
            }

            // 3. Exact 198-frame boot clip check (NEVER fooled when GTA VI reuses handle 0 for other clips!)
            bool boot_still_running = g_boot_198f_active.load(std::memory_order_relaxed);

            if (!boot_still_running && g_active_bink_handle >= 0 && g_last_bink_inject_ms.load() != 0) {
                g_vol_probe_cooldown_s -= dt_seconds;
                if (g_bink_loop_reset_s <= 0.0 || (g_tv_bink_ptr.load(std::memory_order_relaxed) == nullptr && g_vol_probe_cooldown_s <= 0.0)) {
                    if (g_bink_loop_reset_s <= 0.0) g_bink_loop_reset_s = 5.0;
                    g_vol_probe_cooldown_s = 2.0;
                    bool need_lock = (g_tv_bink_ptr.load(std::memory_order_relaxed) == nullptr);
                    g_capture_bink_tid.store(GetCurrentThreadId());
                    if (need_lock) {
                        // Zero-glitch BinkPause probe: hook_BinkPause captures exact TV Bink* and swallows the pause!
                        g_pause_probe_until_ms.store(GetTickCount64() + 180ULL, std::memory_order_release);
                        inv.call<void>(vise::natives::GRAPHICS::_PAUSE_BINK_MOVIE, g_active_bink_handle, true);
                        inv.call<void>(vise::natives::GRAPHICS::_PAUSE_BINK_MOVIE, g_active_bink_handle, false);
                        inv.call<void>(vise::natives::GRAPHICS::PLAY_BINK_MOVIE, g_active_bink_handle);
                    }
                    // Also keep TV Bink muted (and probe BinkSetVolume as secondary lock signal)
                    float probe_vol = need_lock ? 0.00317f : 0.0f;
                    inv.call<void>(vise::natives::GRAPHICS::SET_BINK_MOVIE_VOLUME, g_active_bink_handle, probe_vol);
                    g_capture_bink_tid.store(0);
                }

                if (g_tv_entity.valid()) {
                    if (g_tv_attached_handle != g_active_bink_handle) {
                        if (g_tv_rt_hash != 0) {
                            inv.call<void>(vise::natives::GRAPHICS::_ATTACH_BINK_MOVIE_TO_ENTITY_RENDER_TARGET,
                                           g_active_bink_handle, g_tv_entity, static_cast<int32_t>(g_tv_rt_hash));
                        }
                        inv.call<void>(vise::natives::GRAPHICS::_ATTACH_BINK_MOVIE_TO_ENTITY,
                                       g_active_bink_handle, g_tv_entity);
                        bool upd_ent = false;
                        bool upd_mdl = false;
                        if (g_tv_rt_hash != 0) {
                            upd_ent = inv.call<bool>(vise::natives::GRAPHICS::_UPDATE_BINK_MOVIE_ON_ENTITY,
                                                     g_tv_entity, static_cast<int32_t>(g_tv_rt_hash), g_active_bink_handle);
                            if (g_tv_model != 0) {
                                upd_mdl = inv.call<bool>(vise::natives::GRAPHICS::_UPDATE_BINK_MOVIE_ON_MODEL,
                                                         g_tv_model, static_cast<int32_t>(g_tv_rt_hash), g_active_bink_handle);
                            }
                        }
                        g_tv_attached_handle = g_active_bink_handle;
                        g_tv_update_cooldown_s = 1.0;
                        char msg[200];
                        snprintf(msg, sizeof(msg),
                                 "vc_console: Attached 3D Bink handle=%d to TV entity (rt_hash=0x%X rt_id=%d upd_ent=%d upd_mdl=%d)",
                                 g_active_bink_handle, g_tv_rt_hash, g_tv_rt_id, upd_ent ? 1 : 0, upd_mdl ? 1 : 0);
                        log_info(msg);
                    } else if (g_tv_rt_hash != 0) {
                        // CRITICAL: Call _UPDATE_BINK_MOVIE_ON_ENTITY EVERY GTA VI tick (ZERO 0.5s cooldown!)
                        // RAGE resets the movie's active/visible flag ([this+0x5f2]) each frame, so a 0.5s cooldown
                        // throttled bwMovie::DecodeStep (BinkWait/BinkDoFrameAsyncMulti) down to 2 FPS!
                        inv.call<bool>(vise::natives::GRAPHICS::_UPDATE_BINK_MOVIE_ON_ENTITY,
                                       g_tv_entity, static_cast<int32_t>(g_tv_rt_hash), g_active_bink_handle);
                        if (g_tv_update_cooldown_s <= 0.0) {
                            g_tv_update_cooldown_s = 0.5;
                            if (g_tv_rt_id <= 0) {
                                int32_t new_rt = inv.call<int32_t>(vise::natives::HUD::_GET_ENTITY_RENDER_TARGET_ID,
                                                                   g_tv_entity, static_cast<int32_t>(g_tv_rt_hash));
                                if (new_rt > 0) {
                                    g_tv_rt_id = new_rt;
                                    char msg[128];
                                    snprintf(msg, sizeof(msg), "vc_console: Resolved live TV RenderTarget rt_id=%d", g_tv_rt_id);
                                    log_info(msg);
                                }
                            }
                        }
                    }

                    // Safety-net direct push ONLY if RAGE's Bink decode pipeline genuinely stalled (>=120ms):
                    // Never steals g_tv_bink_seq from hook_BinkWait (from_bink_decode=false), so RAGE always
                    // runs BinkDoFrameAsyncMulti -> BinkNextFrame -> GPU upload whenever its Bink thread ticks!
                    if (g_bink_lock_init) {
                        void* tvp = g_tv_bink_ptr.load(std::memory_order_relaxed);
                        uint64_t now_ms = GetTickCount64();
                        uint64_t last_dec_ms = g_last_bink_decode_ms.load(std::memory_order_relaxed);
                        if (tvp && last_dec_ms != 0 && (now_ms - last_dec_ms) >= 120ULL) {
                            bool use_ui_now = g_launcher_active.load(std::memory_order_relaxed) || !(g_frame && g_frame->vc_ready);
                            int32_t cur_seq = use_ui_now ? (0x40000000 + g_tv_ui_seq.load(std::memory_order_acquire))
                                                         : g_frame->write_seq;
                            if (g_tv_last_injected_seq.load(std::memory_order_relaxed) != cur_seq &&
                                TryEnterCriticalSection(&g_bink_lock)) {
                                if (BinkEntry* e = find_bink(tvp)) {
                                    inject_vc_frame_into_bink(*e, false, false);
                                    g_tv_direct_count.fetch_add(1, std::memory_order_relaxed);
                                }
                                LeaveCriticalSection(&g_bink_lock);
                            }
                        }
                    }
                }

                int32_t default_rt = inv.call<int32_t>(vise::natives::HUD::GET_DEFAULT_SCRIPT_RENDERTARGET_RENDER_ID);
                if (g_tv_rt_id > 0 && g_tv_rt_id != default_rt) {
                    inv.call<void>(vise::natives::HUD::SET_TEXT_RENDER_ID, g_tv_rt_id);
                    inv.call<void>(vise::natives::GRAPHICS::SET_SCRIPT_GFX_DRAW_ORDER, 7);
                    inv.call<void>(vise::natives::GRAPHICS::DRAW_BINK_MOVIE,
                                   g_active_bink_handle, 0.5f, 0.5f, 1.0f, 1.0f, 0.0f,
                                   255, 255, 255, 255);
                    inv.call<void>(vise::natives::HUD::SET_TEXT_RENDER_ID, default_rt);
                    if (!g_logged_rt_draw) {
                        g_logged_rt_draw = true;
                        char msg[160];
                        snprintf(msg, sizeof(msg),
                                 "vc_console: Drawing 3D Bink handle=%d onto TV RenderTarget rt_id=%d (default_rt=%d)",
                                 g_active_bink_handle, g_tv_rt_id, default_rt);
                        log_info(msg);
                    }
                }
            }
        }
    }

    if (!g_console_active.load() && !dash_now && g_has_natives && g_cfg.has_saved_spot) {
        vise::game::Player player(g_host);
        vise::NativeHandle ped = player.ped_handle();
        if (ped.valid()) {
            vise::Vec3 p = vise::game::Entity(g_host, ped).coords(true);
            float dx = p.x - g_cfg.spot_x;
            float dy = p.y - g_cfg.spot_y;
            float dz = p.z - g_cfg.spot_z;
            float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            g_near_spot.store(dist <= g_cfg.spot_radius);
        } else {
            g_near_spot.store(false);
        }
    } else {
        g_near_spot.store(false);
    }

    // Smart TV-only GTA VI frame stabilizer: paces GTA VI ONLY while sitting at Jason's TV (zero cost elsewhere!)
    bool at_tv = dash_now || g_console_active.load(std::memory_order_relaxed) || g_launcher_active.load(std::memory_order_relaxed);
    pace_tv_frame_if_needed(at_tv, g_boot_198f_active.load(std::memory_order_relaxed), dt_seconds);
}

void draw_text_utf8(const vise_draw_api_v1* draw, float x, float y, std::string_view s,
                    float scale, float r, float g, float b, float a, int32_t align = VISE_TEXT_ALIGN_LEFT) {
    draw->draw_text(draw->ctx, x, y, vise::view(s), scale, r, g, b, a, align);
}

void VISE_CALL on_hud(void*, const vise_draw_api_v1* draw) {
    if (!draw || !draw->draw_rect || !draw->draw_text) return;
    bool has_canvas = (draw->size >= offsetof(vise_draw_api_v1, destroy_canvas) + sizeof(void*)) &&
                      draw->create_canvas && draw->update_canvas && draw->draw_canvas && draw->destroy_canvas;

    float vw = draw->viewport_width;
    float vh = draw->viewport_height;
    if (vw <= 1.0f || vh <= 1.0f) return;
    g_last_vw = vw;
    g_last_vh = vh;

    bool fs = g_fullscreen_now.load();
    float tv_x = fs ? 0.0f : g_cfg.tv_x * vw;
    float tv_y = fs ? 0.0f : g_cfg.tv_y * vh;
    float tv_w = fs ? vw   : g_cfg.tv_w * vw;
    float tv_h = fs ? vh   : g_cfg.tv_h * vh;

    uint64_t last_bink_ms = g_last_bink_inject_ms.load();
    bool tv_feed = is_tv_feed_active();
    bool bink_3d_live = g_bink_3d_enabled.load() &&
                        tv_feed &&
                        !fs &&
                        (last_bink_ms != 0) &&
                        ((GetTickCount64() - last_bink_ms) < 750ULL);

    // 1. Live Console TV output (renders 3D TV Launcher or Active Game — 2D canvas ONLY in Fullscreen or 2D mode!)
    if (tv_feed) {
        if (fs || (g_cfg.enable_2d_overlay && !bink_3d_live)) {
            draw->draw_rect(draw->ctx, tv_x, tv_y, tv_w, tv_h, 0.02f, 0.02f, 0.04f, 1.0f, 0.0f);

            bool use_ui = g_launcher_active.load(std::memory_order_relaxed) || !(g_frame && g_frame->vc_ready);
            bool drew_frame = false;
            if (has_canvas) {
                if (use_ui && g_tv_ui_lock_init) {
                    int32_t cur_seq = 0x40000000 + g_tv_ui_seq.load(std::memory_order_acquire);
                    if (cur_seq != g_last_drawn_seq || g_canvas_id == 0) {
                        EnterCriticalSection(&g_tv_ui_lock);
                        if (g_tv_ui_rgba.size() == kTvUiW * kTvUiH * 4u) {
                            size_t byte_len = g_tv_ui_rgba.size();
                            if (g_pixel_copy.size() < byte_len) g_pixel_copy.resize(byte_len);
                            memcpy(g_pixel_copy.data(), g_tv_ui_rgba.data(), byte_len);
                            LeaveCriticalSection(&g_tv_ui_lock);
                            if (g_canvas_id == 0 || g_canvas_w != kTvUiW || g_canvas_h != kTvUiH) {
                                if (g_canvas_id != 0) draw->destroy_canvas(draw->ctx, g_canvas_id);
                                g_canvas_id = draw->create_canvas(draw->ctx, kTvUiW, kTvUiH);
                                g_canvas_w = kTvUiW;
                                g_canvas_h = kTvUiH;
                            }
                            if (g_canvas_id != 0) {
                                draw->update_canvas(draw->ctx, g_canvas_id, g_pixel_copy.data(), byte_len, kTvUiW * 4u);
                                g_last_drawn_seq = cur_seq;
                            }
                        } else {
                            LeaveCriticalSection(&g_tv_ui_lock);
                        }
                    }
                } else if (g_frame && g_frame->vc_ready) {
                    int32_t cur_seq = g_frame->write_seq;
                    if (cur_seq != g_last_drawn_seq || g_canvas_id == 0) {
                        int32_t slot = g_frame->active_slot & 1;
                        uint32_t w = g_frame->slot_w[slot];
                        uint32_t h = g_frame->slot_h[slot];
                        if (w > 0 && h > 0 && w <= VC_IPC_MAX_W && h <= VC_IPC_MAX_H) {
                            size_t byte_len = static_cast<size_t>(w) * static_cast<size_t>(h) * 4u;
                            if (g_pixel_copy.size() < byte_len) g_pixel_copy.resize(byte_len);
                            memcpy(g_pixel_copy.data(), g_frame->pixels[slot], byte_len);

                            if (g_frame->active_slot == slot) {
                                if (g_canvas_id == 0 || g_canvas_w != w || g_canvas_h != h) {
                                    if (g_canvas_id != 0) draw->destroy_canvas(draw->ctx, g_canvas_id);
                                    g_canvas_id = draw->create_canvas(draw->ctx, w, h);
                                    g_canvas_w = w;
                                    g_canvas_h = h;
                                }
                                if (g_canvas_id != 0) {
                                    draw->update_canvas(draw->ctx, g_canvas_id, g_pixel_copy.data(), byte_len, w * 4u);
                                    g_last_drawn_seq = cur_seq;
                                }
                            }
                        }
                    }
                }

                if (g_canvas_id != 0 && g_canvas_w > 0 && g_canvas_h > 0) {
                    float rx = tv_x, ry = tv_y, rw = tv_w, rh = tv_h;
                    if (g_cfg.keep_aspect) {
                        float src_ar = static_cast<float>(g_canvas_w) / static_cast<float>(g_canvas_h);
                        float dst_ar = tv_w / tv_h;
                        if (src_ar > dst_ar) {
                            rh = tv_w / src_ar;
                            ry = tv_y + (tv_h - rh) * 0.5f;
                        } else {
                            rw = tv_h * src_ar;
                            rx = tv_x + (tv_w - rw) * 0.5f;
                        }
                    }
                    draw->draw_canvas(draw->ctx, g_canvas_id, rx, ry, rw, rh, 1.0f, 1.0f, 1.0f, 1.0f);
                    drew_frame = true;
                }
            }

            if (!drew_frame) {
                float cx = tv_x + tv_w * 0.5f;
                float cy = tv_y + tv_h * 0.5f;
                float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(g_anim_time_s * 4.0));
                draw_text_utf8(draw, cx, cy - 28.0f, "HDMI 1", 1.0f, 0.45f, 0.96f, 1.0f, 0.90f, VISE_TEXT_ALIGN_CENTER);
                draw_text_utf8(draw, cx, cy + 4.0f, tr("Запуск игры...", "Launching game..."), 0.92f, 0.95f, 0.95f, 0.98f, 0.55f + 0.45f * pulse, VISE_TEXT_ALIGN_CENTER);
            }

            if (g_cfg.scanlines && draw->draw_line && !fs) {
                for (float y = tv_y; y < tv_y + tv_h; y += 4.0f) {
                    draw->draw_line(draw->ctx, tv_x, y, tv_x + tv_w, y, 0.0f, 0.0f, 0.0f, 0.06f, 1.0f);
                }
            }
            if (!fs && draw->draw_rect_outline) {
                draw->draw_rect_outline(draw->ctx, tv_x, tv_y, tv_w, tv_h, 0.12f, 0.12f, 0.15f, 0.85f, 1.0f, 2.0f);
            }
        } else if (!fs && !g_cfg.enable_2d_overlay && g_canvas_id != 0 && has_canvas) {
            draw->destroy_canvas(draw->ctx, g_canvas_id);
            g_canvas_id = 0;
            g_canvas_w = 0;
            g_canvas_h = 0;
        }

        // Native GTA VI styled bottom-right prompts (directly above "ИГРЫ" on 3D TV, or matching stack in Fullscreen!)
        if (!g_calib_active.load()) {
            bool has_px = (draw->size >= offsetof(vise_draw_api_v1, draw_text_px) + sizeof(void*)) && draw->draw_text_px;
            auto draw_gta_txt = [&](float x, float y, std::string_view s, float sz, float r, float g, float b, float a, int32_t align) {
                if (has_px) {
                    draw->draw_text_px(draw->ctx, x, y, vise::view(s), sz, VISE_TEXT_WEIGHT_BOLD, r, g, b, a, align);
                } else {
                    draw_text_utf8(draw, x, y, s, sz / 17.0f, r, g, b, a, align);
                }
            };

            const float right_x = vw * (1.0f - 0.0195f);
            const float row_step = vh * 0.0465f;
            const float cap_h = vh * 0.0245f;
            const float lbl_sz = vh * 0.0200f;
            const float cap_sz = cap_h * 0.66f;
            const float gap = vw * 0.0075f;

            auto draw_gta_prompt_row = [&](float cy, std::string_view label, const std::string& key_str) {
                float cap_w = cap_h * 1.12f;
                float est_key_w = static_cast<float>(key_str.size()) * (cap_sz * 0.62f) + cap_h * 0.50f;
                if (est_key_w > cap_w) cap_w = est_key_w;
                float cap_x = right_x - cap_w;
                float cap_y = cy - cap_h * 0.5f;
                float lbl_x = cap_x - gap;
                float lbl_y = cy - lbl_sz * 0.56f;

                draw_gta_txt(lbl_x + 1.5f, lbl_y + 1.5f, label, lbl_sz, 0.0f, 0.0f, 0.0f, 0.78f, VISE_TEXT_ALIGN_RIGHT);
                draw_gta_txt(lbl_x, lbl_y, label, lbl_sz, 1.0f, 1.0f, 1.0f, 0.95f, VISE_TEXT_ALIGN_RIGHT);

                draw->draw_rect(draw->ctx, cap_x + 1.5f, cap_y + 1.5f, cap_w, cap_h, 0.0f, 0.0f, 0.0f, 0.52f, 3.5f);
                draw->draw_rect(draw->ctx, cap_x, cap_y, cap_w, cap_h, 1.0f, 1.0f, 1.0f, 0.95f, 3.5f);
                draw_gta_txt(cap_x + cap_w * 0.5f, cap_y + (cap_h - cap_sz) * 0.42f, key_str, cap_sz,
                             0.05f, 0.05f, 0.07f, 1.0f, VISE_TEXT_ALIGN_CENTER);
            };

            std::string k_pick  = vk_to_name(g_cfg.key_toggle_vc);
            std::string k_fs    = vk_to_name(g_cfg.key_fullscreen);
            std::string k_close = vk_to_name(g_cfg.key_stop_vc);
            std::string k_menu  = vk_to_name(g_cfg.key_menu);

            std::string active_upper = g_launcher_active.load() ? tr("ЛАУНЧЕР", "LAUNCHER") : get_active_game().name;
            for (char& ch : active_upper) {
                if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
            }

            if (!fs) {
                // Directly ABOVE GTA VI's native "ИГРЫ" prompt (ny = 0.7637) in the exact same column!
                float native_igry_cy = vh * 0.7637f;
                if (!g_launcher_active.load()) {
                    draw_gta_prompt_row(native_igry_cy - row_step * 3.0f, tr("ВЫБОР ИГРЫ", "SELECT GAME"), k_pick);
                }
                draw_gta_prompt_row(native_igry_cy - row_step * 2.0f, tr("ЗАКРЫТЬ", "CLOSE"), k_close);
                draw_gta_prompt_row(native_igry_cy - row_step * 1.0f, tr("ПОЛНЫЙ ЭКРАН", "FULLSCREEN"), k_fs);
            } else {
                float bg_w = vw * 0.25f;
                float bg_h = vh * 0.26f;
                draw->draw_rect(draw->ctx, vw - bg_w, vh - bg_h, bg_w, bg_h, 0.0f, 0.0f, 0.0f, 0.36f, 0.0f);

                draw_gta_prompt_row(vh * 0.7637f, tr("ВЫБОР ИГРЫ", "SELECT GAME"), k_pick);
                draw_gta_prompt_row(vh * 0.8093f, tr("НАСТРОЙКИ", "SETTINGS"), k_menu);
                draw_gta_prompt_row(vh * 0.8558f, tr("ВЫЙТИ ИЗ ПОЛНОГО ЭКРАНА", "EXIT FULLSCREEN"), k_fs);
                draw_gta_prompt_row(vh * 0.9033f, tr("ЗАКРЫТЬ", "CLOSE"), k_close);

                float line_y = vh * 0.9380f;
                float line_w = vw * 0.145f;
                if (draw->draw_line) {
                    draw->draw_line(draw->ctx, right_x - line_w, line_y, right_x, line_y, 1.0f, 1.0f, 1.0f, 0.45f, 1.2f);
                } else {
                    draw->draw_rect(draw->ctx, right_x - line_w, line_y, line_w, 1.2f, 1.0f, 1.0f, 1.0f, 0.45f, 0.0f);
                }
                std::string foot_lbl = std::string(tr("КОНСОЛЬ (", "CONSOLE (")) + active_upper + ")";
                float foot_y = vh * 0.9644f - lbl_sz * 0.56f;
                draw_gta_txt(right_x + 1.5f, foot_y + 1.5f, foot_lbl, lbl_sz, 0.0f, 0.0f, 0.0f, 0.78f, VISE_TEXT_ALIGN_RIGHT);
                draw_gta_txt(right_x, foot_y, foot_lbl, lbl_sz, 1.0f, 1.0f, 1.0f, 0.96f, VISE_TEXT_ALIGN_RIGHT);
            }

            // Show crisp mouse cursor while interacting with the 3D TV Game Launcher OR Window Capture (Chrome/Browser)
            if ((g_launcher_active.load() || g_wincap_active.load()) && draw->draw_line) {
                float mx = (g_launcher_active.load() ? g_menu_mouse_nx.load(std::memory_order_relaxed) : g_hud_mouse_nx.load(std::memory_order_relaxed)) * vw;
                float my = (g_launcher_active.load() ? g_menu_mouse_ny.load(std::memory_order_relaxed) : g_hud_mouse_ny.load(std::memory_order_relaxed)) * vh;
                draw->draw_line(draw->ctx, mx, my, mx + 14.0f, my + 8.0f, 0.0f, 0.0f, 0.0f, 0.9f, 4.0f);
                draw->draw_line(draw->ctx, mx, my, mx + 6.0f,  my + 16.0f, 0.0f, 0.0f, 0.0f, 0.9f, 4.0f);
                draw->draw_line(draw->ctx, mx, my, mx + 14.0f, my + 8.0f, 1.0f, 1.0f, 1.0f, 1.0f, 2.2f);
                draw->draw_line(draw->ctx, mx, my, mx + 6.0f,  my + 16.0f, 1.0f, 1.0f, 1.0f, 1.0f, 2.2f);
                draw->draw_line(draw->ctx, mx + 6.0f, my + 16.0f, mx + 14.0f, my + 8.0f, 1.0f, 1.0f, 1.0f, 0.95f, 1.8f);
            }
        }
    } else if (g_canvas_id != 0 && has_canvas) {
        draw->destroy_canvas(draw->ctx, g_canvas_id);
        g_canvas_id = 0;
        g_canvas_w = 0;
        g_canvas_h = 0;
    }

    if (g_mode_toast_s > 0.0 && !g_mode_toast_text.empty()) {
        draw->draw_rect(draw->ctx, 20.0f, vh - 54.0f, 410.0f, 34.0f, 0.04f, 0.04f, 0.08f, 0.86f, 6.0f);
        draw_text_utf8(draw, 34.0f, vh - 45.0f, g_mode_toast_text, 0.86f, 0.45f, 0.96f, 1.0f, 0.98f);
    }

    // 2. Unobtrusive GTA VI style pill if user closed launcher/game while still sitting at the TV
    if (!g_console_active.load() && !g_calib_active.load() && !g_launcher_active.load() && g_console_dash_active.load() && g_console_auto_suppressed) {
        bool has_px = (draw->size >= offsetof(vise_draw_api_v1, draw_text_px) + sizeof(void*)) && draw->draw_text_px;
        auto draw_gta_txt = [&](float x, float y, std::string_view s, float sz, float r, float g, float b, float a, int32_t align) {
            if (has_px) draw->draw_text_px(draw->ctx, x, y, vise::view(s), sz, VISE_TEXT_WEIGHT_BOLD, r, g, b, a, align);
            else draw_text_utf8(draw, x, y, s, sz / 17.0f, r, g, b, a, align);
        };
        const float right_x = vw * (1.0f - 0.0195f);
        const float cy = vh * (0.7637f - 0.0465f);
        const float cap_h = vh * 0.0245f;
        const float lbl_sz = vh * 0.0200f;
        const float cap_sz = cap_h * 0.66f;
        std::string k_pick = vk_to_name(g_cfg.key_toggle_vc);
        float cap_w = std::max(cap_h * 1.12f, static_cast<float>(k_pick.size()) * (cap_sz * 0.62f) + cap_h * 0.50f);
        float cap_x = right_x - cap_w;
        float cap_y = cy - cap_h * 0.5f;
        float lbl_x = cap_x - vw * 0.0075f;
        float lbl_y = cy - lbl_sz * 0.56f;
        draw_gta_txt(lbl_x + 1.5f, lbl_y + 1.5f, tr("ВЫБОР ИГРЫ", "SELECT GAME"), lbl_sz, 0.0f, 0.0f, 0.0f, 0.78f, VISE_TEXT_ALIGN_RIGHT);
        draw_gta_txt(lbl_x, lbl_y, tr("ВЫБОР ИГРЫ", "SELECT GAME"), lbl_sz, 1.0f, 1.0f, 1.0f, 0.95f, VISE_TEXT_ALIGN_RIGHT);
        draw->draw_rect(draw->ctx, cap_x + 1.5f, cap_y + 1.5f, cap_w, cap_h, 0.0f, 0.0f, 0.0f, 0.52f, 3.5f);
        draw->draw_rect(draw->ctx, cap_x, cap_y, cap_w, cap_h, 1.0f, 1.0f, 1.0f, 0.95f, 3.5f);
        draw_gta_txt(cap_x + cap_w * 0.5f, cap_y + (cap_h - cap_sz) * 0.42f, k_pick, cap_sz, 0.05f, 0.05f, 0.07f, 1.0f, VISE_TEXT_ALIGN_CENTER);
    }

    // (Interactive Game Launcher now renders directly onto Jason's 3D TV screen via Bink!)

    // 3. Vice City Console Graphical Settings Menu (Top Fullscreen Button + Settings & Keybinds Tabs!)
    if (g_calib_active.load()) {
        int cur_tab = g_menu_tab.load(std::memory_order_relaxed);
        int item_cnt = (cur_tab == 0) ? kMainMenuItemCount : kBindMenuItemCount;
        const float pw = 480.0f;
        const float header_h = 70.0f;
        const float fs_btn_h = 36.0f;
        const float tab_h    = 28.0f;
        const float row_h    = 28.0f;
        const float footer_h = 54.0f;
        const float ph = header_h + 10.0f + fs_btn_h + 8.0f + tab_h + 8.0f + item_cnt * row_h + footer_h;
        float px = vw - pw - 28.0f;
        if (px < 16.0f) px = 16.0f;
        float py = (vh - ph) * 0.5f;
        if (py < 16.0f) py = 16.0f;

        g_menu_panel_x  = px;
        g_menu_panel_y  = py;
        g_menu_panel_w  = pw;
        g_menu_fs_btn_y = py + header_h + 8.0f;
        g_menu_fs_btn_h = fs_btn_h;
        g_menu_tab_y    = g_menu_fs_btn_y + fs_btn_h + 8.0f;
        g_menu_tab_h    = tab_h;
        g_menu_row_y0   = g_menu_tab_y + tab_h + 8.0f;
        g_menu_row_h    = row_h;

        // Main glass card
        draw->draw_rect(draw->ctx, px, py, pw, ph, 0.05f, 0.04f, 0.09f, 0.93f, 12.0f);
        if (draw->draw_rect_outline) {
            draw->draw_rect_outline(draw->ctx, px, py, pw, ph, 1.0f, 0.25f, 0.68f, 0.90f, 12.0f, 2.0f);
        }

        // Neon Vice City gradient header
        bool has_grad = (draw->size >= offsetof(vise_draw_api_v1, draw_rect_gradient) + sizeof(void*)) && draw->draw_rect_gradient;
        if (has_grad) {
            draw->draw_rect_gradient(draw->ctx, px + 2.0f, py + 2.0f, pw - 4.0f, header_h - 4.0f,
                                     0.88f, 0.14f, 0.55f, 0.92f,
                                     0.06f, 0.68f, 0.85f, 0.92f,
                                     VISE_GRADIENT_HORIZONTAL);
        } else {
            draw->draw_rect(draw->ctx, px + 2.0f, py + 2.0f, pw - 4.0f, header_h - 4.0f, 0.78f, 0.16f, 0.52f, 0.92f, 10.0f);
        }

        bool has_px = (draw->size >= offsetof(vise_draw_api_v1, draw_text_px) + sizeof(void*)) && draw->draw_text_px;
        auto draw_txt = [&](float x, float y, std::string_view s, float sz, bool bold, float r, float g, float b, float a, int32_t align = VISE_TEXT_ALIGN_LEFT) {
            if (has_px) {
                draw->draw_text_px(draw->ctx, x, y, vise::view(s), sz, bold ? VISE_TEXT_WEIGHT_BOLD : VISE_TEXT_WEIGHT_REGULAR, r, g, b, a, align);
            } else {
                draw_text_utf8(draw, x, y, s, sz / 17.0f, r, g, b, a, align);
            }
        };

        draw_txt(px + 18.0f, py + 10.0f, "VICEBOX CONSOLE  v1.1.1", 20.0f, true, 1.0f, 1.0f, 1.0f, 1.0f);

        bool vc_on = g_console_active.load();
        bool fast_on = g_fast_bink_enabled.load(std::memory_order_relaxed) && (g_tv_attached_handle >= 0);
        uint32_t cur_w = (g_frame && g_frame->vc_ready) ? g_frame->slot_w[g_frame->active_slot & 1] : 0;
        uint32_t cur_h = (g_frame && g_frame->vc_ready) ? g_frame->slot_h[g_frame->active_slot & 1] : 0;
        char status_line[160];
        snprintf(status_line, sizeof(status_line),
                 "%s | Game:%d TV:%d FPS (%ux%u) | Pad:%s%s",
                 vc_on ? tr("ВКЛ", "ON") : tr("ВЫКЛ", "OFF"),
                 vc_on ? g_vc_fps_measured : 0,
                 vc_on ? g_tv_fps_measured : 0,
                 cur_w, cur_h,
                 g_pad_connected.load(std::memory_order_relaxed) ? "OK" : "-",
                 fast_on ? " [FAST]" : "");
        draw_txt(px + 18.0f, py + 41.0f, status_line, 13.5f, false, 0.96f, 0.98f, 1.0f, 0.95f);

        int sel = g_menu_sel.load(std::memory_order_relaxed);

        // Prominent Top Fullscreen Button right above the menu list!
        {
            bool fs_sel = (sel == -1);
            float bx = px + 12.0f, bw = pw - 24.0f;
            if (has_grad) {
                if (fs) {
                    draw->draw_rect_gradient(draw->ctx, bx, g_menu_fs_btn_y, bw, fs_btn_h,
                                             0.92f, 0.32f, 0.16f, fs_sel ? 0.98f : 0.78f,
                                             0.82f, 0.14f, 0.48f, fs_sel ? 0.98f : 0.78f,
                                             VISE_GRADIENT_HORIZONTAL);
                } else {
                    draw->draw_rect_gradient(draw->ctx, bx, g_menu_fs_btn_y, bw, fs_btn_h,
                                             0.08f, 0.62f, 0.88f, fs_sel ? 0.98f : 0.75f,
                                             0.84f, 0.18f, 0.58f, fs_sel ? 0.98f : 0.75f,
                                             VISE_GRADIENT_HORIZONTAL);
                }
            } else {
                draw->draw_rect(draw->ctx, bx, g_menu_fs_btn_y, bw, fs_btn_h, 0.12f, 0.55f, 0.82f, fs_sel ? 0.95f : 0.75f, 7.0f);
            }
            if (draw->draw_rect_outline) {
                draw->draw_rect_outline(draw->ctx, bx, g_menu_fs_btn_y, bw, fs_btn_h,
                                        fs_sel ? 1.0f : 0.35f, fs_sel ? 1.0f : 0.92f, 1.0f,
                                        fs_sel ? 1.0f : 0.80f, 7.0f, fs_sel ? 2.2f : 1.3f);
            }
            std::string fs_btn_txt = fs
                ? (std::string(tr("ВЫЙТИ ИЗ ПОЛНОГО ЭКРАНА  [", "EXIT FULLSCREEN  [")) + vk_to_name(g_cfg.key_fullscreen) + "]")
                : (std::string(tr("ОТКРЫТЬ НА ПОЛНЫЙ ЭКРАН  [", "OPEN FULLSCREEN  [")) + vk_to_name(g_cfg.key_fullscreen) + "]");
            draw_txt(px + pw * 0.5f, g_menu_fs_btn_y + 10.0f, fs_btn_txt, 15.0f, true, 1.0f, 1.0f, 1.0f, 1.0f, VISE_TEXT_ALIGN_CENTER);
        }

        // 2 Tabs: [ Main Settings ] | [ Keybinds ]
        {
            float half_w = (pw - 32.0f) * 0.5f;
            float t0x = px + 12.0f;
            float t1x = t0x + half_w + 8.0f;
            draw->draw_rect(draw->ctx, t0x, g_menu_tab_y, half_w, tab_h,
                            cur_tab == 0 ? 0.95f : 1.0f, cur_tab == 0 ? 0.20f : 1.0f, cur_tab == 0 ? 0.60f : 1.0f,
                            cur_tab == 0 ? 0.42f : 0.08f, 6.0f);
            draw->draw_rect(draw->ctx, t1x, g_menu_tab_y, half_w, tab_h,
                            cur_tab == 1 ? 0.12f : 1.0f, cur_tab == 1 ? 0.74f : 1.0f, cur_tab == 1 ? 0.92f : 1.0f,
                            cur_tab == 1 ? 0.42f : 0.08f, 6.0f);
            if (draw->draw_rect_outline) {
                draw->draw_rect_outline(draw->ctx, t0x, g_menu_tab_y, half_w, tab_h,
                                        1.0f, 0.30f, 0.70f, cur_tab == 0 ? 0.95f : 0.25f, 6.0f, cur_tab == 0 ? 1.5f : 1.0f);
                draw->draw_rect_outline(draw->ctx, t1x, g_menu_tab_y, half_w, tab_h,
                                        0.25f, 0.92f, 1.0f, cur_tab == 1 ? 0.95f : 0.25f, 6.0f, cur_tab == 1 ? 1.5f : 1.0f);
            }
            draw_txt(t0x + half_w * 0.5f, g_menu_tab_y + 7.0f, tr("Основные настройки", "General Settings"), 13.5f, cur_tab == 0,
                     1.0f, 1.0f, 1.0f, cur_tab == 0 ? 1.0f : 0.72f, VISE_TEXT_ALIGN_CENTER);
            draw_txt(t1x + half_w * 0.5f, g_menu_tab_y + 7.0f, tr("Бинды клавиш", "Keybinds"), 13.5f, cur_tab == 1,
                     1.0f, 1.0f, 1.0f, cur_tab == 1 ? 1.0f : 0.72f, VISE_TEXT_ALIGN_CENTER);
        }

        if (cur_tab == 0) {
            char fps_val[32];
            if (g_cfg.vc_fps_limit >= 999) snprintf(fps_val, sizeof(fps_val), "%s", tr("< Без лимита >", "< Unlimited >"));
            else snprintf(fps_val, sizeof(fps_val), "< %d FPS >", g_cfg.vc_fps_limit);

            char stab_val[32];
            if (g_cfg.tv_fps_stabilizer <= 0) snprintf(stab_val, sizeof(stab_val), "%s", tr("< ВЫКЛ >", "< OFF >"));
            else snprintf(stab_val, sizeof(stab_val), "< %d FPS >", g_cfg.tv_fps_stabilizer);

            char bright_val[32];
            snprintf(bright_val, sizeof(bright_val), "< %d%% >", g_cfg.tv_brightness);

            std::string lbl_start = std::string(tr("Выбор игры (Библиотека) [", "Game Library [")) + vk_to_name(g_cfg.key_toggle_vc) + "]";
            std::string lbl_close = std::string(tr("Сохранить и закрыть [", "Save & Close [")) + vk_to_name(g_cfg.key_menu) + " / Esc]";
            const char* sit_mode_val = !g_cfg.auto_launch_on_console ? tr("ВЫКЛ", "OFF")
                                     : (g_cfg.show_launcher_on_sit ? tr("Меню игр", "Game Picker") : tr("Сразу игра", "Direct Launch"));

            const char* labels[kMainMenuItemCount] = {
                lbl_start.c_str(),
                tr("Перезапустить текущую игру", "Restart active game"),
                tr("При посадке за консоль", "On sitting at console"),
                tr("Блокировать игры ТВ GTA VI", "Block GTA VI built-in TV games"),
                tr("Геймпад в игре", "In-game gamepad mode"),
                tr("Авто-стабилизатор FPS у ТВ", "Smart TV FPS stabilizer"),
                tr("Режим вывода на ТВ", "TV output mode"),
                tr("Ускорение 3D ТВ (Zero-Decode Fast)", "3D TV Fast Path (Zero-Decode)"),
                tr("Лимит FPS игры", "Game FPS limit"),
                tr("Пропорции экрана ТВ", "TV aspect ratio"),
                tr("Яркость экрана ТВ", "TV brightness"),
                tr("Сканлайны (для 2D)", "Scanlines (2D mode)"),
                tr("Язык интерфейса", "Interface language"),
                tr("Сохранить точку у ТВ и камеру", "Save TV spot & camera"),
                tr("Сбросить настройки по умолчанию", "Reset settings to defaults"),
                lbl_close.c_str()
            };
            const char* values[kMainMenuItemCount] = {
                get_active_game().name.c_str(),
                tr("РЕСТАРТ", "RESTART"),
                sit_mode_val,
                g_cfg.block_native_tv_games ? tr("ВКЛ", "ON") : tr("ВЫКЛ", "OFF"),
                g_cfg.gamepad_direct_mode ? tr("DirectInput / Натив", "DirectInput / Native") : tr("Эмуляция Кл+Мышь", "KBM Emulation"),
                stab_val,
                (g_cfg.bink_3d_mode && !g_cfg.enable_2d_overlay) ? tr("3D ТВ (Bink)", "3D TV (Bink)") : tr("2D Оверлей", "2D Overlay"),
                g_cfg.fast_bink_path ? tr("ВКЛ", "ON") : tr("ВЫКЛ", "OFF"),
                fps_val,
                g_cfg.keep_aspect ? tr("4:3 Оригинал", "4:3 Original") : tr("16:9 Полный", "16:9 Stretch"),
                bright_val,
                g_cfg.scanlines ? tr("ВКЛ", "ON") : tr("ВЫКЛ", "OFF"),
                is_en() ? "English" : "Русский",
                tr("СОХРАНИТЬ", "SAVE"),
                tr("СБРОС", "RESET"),
                tr("ГОТОВО", "DONE")
            };

            for (int i = 0; i < kMainMenuItemCount; ++i) {
                float ry = g_menu_row_y0 + i * row_h;
                bool is_sel = (i == sel);
                if (is_sel) {
                    draw->draw_rect(draw->ctx, px + 10.0f, ry + 2.0f, pw - 20.0f, row_h - 4.0f,
                                    1.0f, 0.22f, 0.64f, 0.28f, 6.0f);
                    if (draw->draw_rect_outline) {
                        draw->draw_rect_outline(draw->ctx, px + 10.0f, ry + 2.0f, pw - 20.0f, row_h - 4.0f,
                                                0.25f, 0.92f, 1.0f, 0.85f, 6.0f, 1.2f);
                    }
                } else if ((i & 1) == 1) {
                    draw->draw_rect(draw->ctx, px + 10.0f, ry + 2.0f, pw - 20.0f, row_h - 4.0f,
                                    1.0f, 1.0f, 1.0f, 0.03f, 6.0f);
                }

                float lr = is_sel ? 1.0f : 0.88f;
                float lg = is_sel ? 1.0f : 0.90f;
                float lb = is_sel ? 1.0f : 0.95f;
                draw_txt(px + 22.0f, ry + 7.5f, labels[i], 14.0f, is_sel, lr, lg, lb, 1.0f);

                float vr = 0.45f, vg = 0.95f, vb = 1.0f;
                if (i == 0) {
                    vr = vc_on ? 1.0f : 0.35f; vg = vc_on ? 0.35f : 1.0f; vb = vc_on ? 0.45f : 0.55f;
                } else if (strcmp(values[i], "ВЫКЛ") == 0 || strcmp(values[i], "OFF") == 0) {
                    vr = 0.65f; vg = 0.65f; vb = 0.72f;
                } else if (strcmp(values[i], "ВКЛ") == 0 || strcmp(values[i], "ON") == 0) {
                    vr = 0.35f; vg = 1.0f; vb = 0.62f;
                }
                draw_txt(px + pw - 22.0f, ry + 7.5f, values[i], 14.0f, true, vr, vg, vb, 1.0f, VISE_TEXT_ALIGN_RIGHT);
            }
        } else {
            // Tab 1: Customizable Keybinds UI
            int reb = g_rebind_slot.load(std::memory_order_relaxed);
            const char* bind_labels[kBindMenuItemCount] = {
                tr("Полный экран / выход", "Toggle Fullscreen"),
                tr("Открыть / закрыть меню настроек", "Open / close Settings Menu"),
                tr("Открыть меню выбора игр", "Open Game Picker"),
                tr("Закрыть запущенную игру", "Stop running game"),
                tr("Переключить 3D ТВ / 2D оверлей", "Toggle 3D TV / 2D Overlay"),
                tr("Сбросить бинды по умолчанию", "Reset keybinds to defaults"),
                tr("Назад к основным настройкам", "Back to General Settings")
            };
            uint32_t bind_vks[5] = {
                g_cfg.key_fullscreen, g_cfg.key_menu, g_cfg.key_toggle_vc,
                g_cfg.key_stop_vc, g_cfg.key_mode_3d
            };

            for (int i = 0; i < kBindMenuItemCount; ++i) {
                float ry = g_menu_row_y0 + i * row_h;
                bool is_sel = (i == sel);
                bool is_cap = (i == reb);
                if (is_cap) {
                    draw->draw_rect(draw->ctx, px + 10.0f, ry + 2.0f, pw - 20.0f, row_h - 4.0f,
                                    1.0f, 0.62f, 0.12f, 0.38f, 6.0f);
                    if (draw->draw_rect_outline) {
                        draw->draw_rect_outline(draw->ctx, px + 10.0f, ry + 2.0f, pw - 20.0f, row_h - 4.0f,
                                                1.0f, 0.85f, 0.25f, 0.98f, 6.0f, 1.6f);
                    }
                } else if (is_sel) {
                    draw->draw_rect(draw->ctx, px + 10.0f, ry + 2.0f, pw - 20.0f, row_h - 4.0f,
                                    0.12f, 0.70f, 0.92f, 0.28f, 6.0f);
                    if (draw->draw_rect_outline) {
                        draw->draw_rect_outline(draw->ctx, px + 10.0f, ry + 2.0f, pw - 20.0f, row_h - 4.0f,
                                                0.25f, 0.92f, 1.0f, 0.85f, 6.0f, 1.2f);
                    }
                } else if ((i & 1) == 1) {
                    draw->draw_rect(draw->ctx, px + 10.0f, ry + 2.0f, pw - 20.0f, row_h - 4.0f,
                                    1.0f, 1.0f, 1.0f, 0.03f, 6.0f);
                }

                draw_txt(px + 22.0f, ry + 7.5f, bind_labels[i], 14.0f, is_sel || is_cap,
                         1.0f, 1.0f, 1.0f, (is_sel || is_cap) ? 1.0f : 0.88f);

                std::string val;
                float vr = 0.45f, vg = 0.95f, vb = 1.0f;
                if (i < 5) {
                    if (is_cap) {
                        val = tr("< Нажмите клавишу... >", "< Press any key... >");
                        vr = 1.0f; vg = 0.85f; vb = 0.25f;
                    } else {
                        val = "[ " + vk_to_name(bind_vks[i]) + " ]";
                        vr = 0.35f; vg = 1.0f; vb = 0.65f;
                    }
                } else if (i == 5) {
                    val = tr("СБРОС", "RESET");
                    vr = 1.0f; vg = 0.60f; vb = 0.35f;
                } else {
                    val = tr("НАЗАД", "BACK");
                }
                draw_txt(px + pw - 22.0f, ry + 7.5f, val, 14.0f, true, vr, vg, vb, 1.0f, VISE_TEXT_ALIGN_RIGHT);
            }
        }

        // Footer controls hint & toast
        float fy = g_menu_row_y0 + item_cnt * row_h + 8.0f;
        if (g_calib_notice_s > 0.0 && !g_calib_notice_text.empty()) {
            draw_txt(px + pw * 0.5f, fy, g_calib_notice_text, 14.0f, true, 0.38f, 1.0f, 0.60f, 1.0f, VISE_TEXT_ALIGN_CENTER);
        } else if (cur_tab == 1) {
            draw_txt(px + pw * 0.5f, fy, tr("Клик / Enter — переназначить клавишу  |  Tab — вкладки  |  Esc — закрыть",
                                            "Click / Enter — rebind key  |  Tab — switch tabs  |  Esc — close"),
                     12.0f, false, 0.72f, 0.76f, 0.86f, 0.95f, VISE_TEXT_ALIGN_CENTER);
        } else {
            draw_txt(px + pw * 0.5f, fy, tr("Мышь / Стрелки / Геймпад (A/B/LB/RB/X)  |  Tab: бинды  |  Esc: закрыть",
                                            "Mouse / Arrows / Pad (A/B/LB/RB/X)  |  Tab: binds  |  Esc: close"),
                     12.0f, false, 0.72f, 0.76f, 0.86f, 0.95f, VISE_TEXT_ALIGN_CENTER);
        }
        draw_txt(px + pw * 0.5f, fy + 20.0f, tr("Геймпад в игре: LB+Start Фуллскрин | RB+Back Меню | LB+Y Игры | LB+Back Выход",
                                                "In-game Pad: LB+Start Fullscreen | RB+Back Menu | LB+Y Games | LB+Back Stop"),
                 11.5f, false, 0.45f, 0.92f, 1.0f, 0.92f, VISE_TEXT_ALIGN_CENTER);

        // Custom neon mouse cursor (normalized 0..1 -> viewport coordinates!)
        if (g_menu_mouse_valid.load(std::memory_order_relaxed)) {
            float mx = g_menu_mouse_nx.load(std::memory_order_relaxed) * vw;
            float my = g_menu_mouse_ny.load(std::memory_order_relaxed) * vh;
            if (draw->draw_line) {
                draw->draw_line(draw->ctx, mx, my, mx + 14.0f, my + 8.0f, 0.0f, 0.0f, 0.0f, 0.9f, 4.0f);
                draw->draw_line(draw->ctx, mx, my, mx + 6.0f,  my + 16.0f, 0.0f, 0.0f, 0.0f, 0.9f, 4.0f);
                draw->draw_line(draw->ctx, mx, my, mx + 14.0f, my + 8.0f, 0.25f, 0.96f, 1.0f, 1.0f, 2.2f);
                draw->draw_line(draw->ctx, mx, my, mx + 6.0f,  my + 16.0f, 1.0f, 0.28f, 0.72f, 1.0f, 2.2f);
                draw->draw_line(draw->ctx, mx + 6.0f, my + 16.0f, mx + 14.0f, my + 8.0f, 1.0f, 1.0f, 1.0f, 0.95f, 1.8f);
            } else {
                draw->draw_rect(draw->ctx, mx - 4.0f, my - 4.0f, 8.0f, 8.0f, 0.25f, 0.96f, 1.0f, 1.0f, 4.0f);
            }
        }
    }

    // 4. Bottom-right interaction prompt when standing near saved spot
    if (!g_console_active.load() && !g_console_dash_active.load() && !g_calib_active.load() && g_near_spot.load()) {
        float pw = 340.0f, ph = 42.0f;
        float px = vw - pw - 36.0f;
        float py = vh - ph - 48.0f;
        draw->draw_rect(draw->ctx, px, py, pw, ph, 0.05f, 0.05f, 0.08f, 0.84f, 8.0f);
        if (draw->draw_rect_outline) {
            draw->draw_rect_outline(draw->ctx, px, py, pw, ph, 1.0f, 0.35f, 0.72f, 0.85f, 8.0f, 1.5f);
        }
        std::string near_lbl = "[" + vk_to_name(g_cfg.key_toggle_vc) + "]  " + tr("Открыть игровую консоль", "Open Game Console");
        draw_text_utf8(draw, px + 16.0f, py + 11.0f, near_lbl, 0.95f, 1.0f, 1.0f, 1.0f, 0.98f);
    }
}

} // namespace

extern "C" BOOL APIENTRY DllMain(HMODULE hMod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self_mod = hMod;
        InitializeCriticalSection(&g_bink_lock);
        g_bink_lock_init = true;
        InitializeCriticalSection(&g_proc_lock);
        g_proc_lock_init = true;
        InitializeCriticalSection(&g_tv_ui_lock);
        g_tv_ui_lock_init = true;
        DisableThreadLibraryCalls(hMod);
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_tv_ui_lock_init) {
            DeleteCriticalSection(&g_tv_ui_lock);
            g_tv_ui_lock_init = false;
        }
        if (g_proc_lock_init) {
            DeleteCriticalSection(&g_proc_lock);
            g_proc_lock_init = false;
        }
        if (g_bink_lock_init) {
            DeleteCriticalSection(&g_bink_lock);
            g_bink_lock_init = false;
        }
    }
    return TRUE;
}

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info) {
    const vise::Host api(host);
    if (const auto status = api.check(); status != VISE_OK)
        return status;
    if (g_host)
        return VISE_ERR_ALREADY_REGISTERED;
    if (!api.has_capability("script_tick"))
        return VISE_ERR_NOT_SUPPORTED;
    if (const auto status = vise::fill_info(info, "Vice City Console", "3.4.0", "mod4vicecity");
        status != VISE_OK)
        return status;

    g_host = api;
    load_config();
    resolve_optional_exports();
    g_has_natives = api.has_natives();
    ensure_vc_job();
    if (g_has_natives) {
        install_vodka_input_iat_hooks();
    }
    if (g_bink_3d_enabled.load()) {
        install_bink_iat_hooks();
    }

    if (const auto status = api.register_tick(on_tick, nullptr, &g_tick_handle); status != VISE_OK) {
        g_host = vise::Host(nullptr);
        return status;
    }

    if (api.has_overlay_draw()) {
        if (api.register_hud(on_hud, nullptr, &g_hud_handle) == VISE_OK) {
            g_has_hud = true;
        }
    }
    if (api.has_keyboard()) {
        if (api.register_key(on_key, nullptr, &g_key_handle) == VISE_OK) {
            g_has_key = true;
        }
    }

    ensure_yuv_worker_started();
    log_info("ViceBox Console v1.3.0 initialized (VISE ABI 1.10 + Single-Slot Ping-Pong 3D TV + Calibrated YUV + WGC/DX11/DX8/Game Capture + Native Gamepad)");
    return VISE_OK;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host) {
    if (g_host.get() != host)
        return;

    stop_vc_session();
    stop_yuv_worker();
    remove_vodka_input_iat_hooks();
    remove_bink_iat_hooks();
    remove_game_wndproc();
    close_ipc();
    if (g_vc_job) {
        CloseHandle(g_vc_job);
        g_vc_job = nullptr;
    }

    if (g_has_key && vise_handle_valid(g_key_handle)) {
        g_host.unregister_key(g_key_handle);
        g_key_handle = {};
        g_has_key = false;
    }
    if (g_has_hud && vise_handle_valid(g_hud_handle)) {
        g_host.unregister_hud(g_hud_handle);
        g_hud_handle = {};
        g_has_hud = false;
    }
    if (vise_handle_valid(g_tick_handle)) {
        g_host.unregister_tick(g_tick_handle);
        g_tick_handle = {};
    }
    if (g_sys_xinput) {
        FreeLibrary(g_sys_xinput);
        g_sys_xinput = nullptr;
        g_sys_xinput_get_state = nullptr;
    }
    set_tv_timer_resolution(false);
    if (g_winmm) {
        FreeLibrary(g_winmm);
        g_winmm = nullptr;
        g_time_begin_period = nullptr;
        g_time_end_period = nullptr;
    }
    log_info("Vice City Console shutdown complete");
    g_host = vise::Host(nullptr);
}
