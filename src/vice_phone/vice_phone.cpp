// VicePhone — TikTok & YouTube directly on Jason's 3D Phone Screen in GTA VI (VISE ABI 1.10)
// Registers native TikTok & YouTube icons on Jason's phone home grid, swaps a native RAGE9
// script RenderTarget directly onto the 3D phone handset entity in Jason's hand (with true 3D
// perspective, glass reflections, and hand occlusion!), and streams live frames from slim
// GPU-free WebView2 via Shared Memory + VISE picture_rgba (zero disk I/O, 0ms launch hitch).

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <emmintrin.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <string_view>
#include <vector>

#include <vise.hpp>
#include <vise/game_ui.hpp>
#include <vise_game.hpp>
#include "vice_phone_ipc.h"

namespace {

// ---------------------------------------------------------------------------
// Verified GTA VI 1.0.2.1 native hashes (matching VISE ui_kit_draw & phone-kit)
// ---------------------------------------------------------------------------
constexpr uint64_t kHashDrawScriptSpriteWithUv = 0x9F47B86CD5A28148ULL;
constexpr uint64_t kHashSetScriptGfxDrawOrder  = 0xE374C7EB303387C6ULL;
constexpr uint64_t kHashDisableControlAction   = 0xF863094301664992ULL;

// Verified phone/player control JOAAT32 hashes blocked while a custom phone app is open
static constexpr uint32_t kBlockedControls[] = {
    0x911CB09E, 0x0DC15ADD, 0x6319DB71, 0x4403F97F, 0xB1DA5574, 0x05CA7C52,
    0xAD7FCC5B, 0x1AF81D9E, 0xA65EBAB4, 0x65F9EC5B, 0x82A9B758, 0xDEB34313,
    0x43DBF61F, 0x37933367, 0xC7B5340A, 0x308588E6, 0x22A3B800, 0x156F7119,
    0xD596CFB0, 0x771D6E13, 0x7C0162C0, 0x4CF871D0,
};

// Native 3D smartphone display RenderTarget dimensions & format (DXGI_FORMAT_R8G8B8A8_UNORM = 28)
constexpr int32_t kPhoneRtW      = 690;
constexpr int32_t kPhoneRtH      = 1206;
constexpr int32_t kPhoneRtFormat = 28;
constexpr int     kWarmDraws     = 3;
constexpr size_t  kKeepFrames    = 2;
constexpr uint64_t kSettleMs     = 500;
constexpr uint64_t kBlockAfterMs = 300;

// ---------------------------------------------------------------------------
// Config
// ---------------------------------------------------------------------------
struct PhoneConfig {
    std::string language             = "ru";
    std::string tiktok_url           = "https://www.tiktok.com/foryou";
    std::string shorts_url           = "https://www.youtube.com/shorts";
    std::string youtube_url          = "https://m.youtube.com";
    int         youtube_start_shorts = 1;
    std::string proxy_server         = "";
    int         use_gpu              = 1;
    int         toggle_vk            = VK_F9;
    int         login_vk             = VK_F10;
    int         mouse_vk             = VK_F7;
    float       mouse_sens           = 0.75f;
    float       zoom_scale           = 1.55f;
    int         show_hints           = 1;
    int         show_perf            = 0;
    float       rect_off_x           = 0.0f;
    float       rect_off_y           = 0.0f;
    float       rect_off_w           = 0.0f;
    float       rect_off_h           = 0.0f;
};

// ---------------------------------------------------------------------------
// Global state
// ---------------------------------------------------------------------------
HMODULE                     g_self_module = nullptr;
vise::Host                  g_host(nullptr);
vise_handle_t               g_tick_handle{};
vise_handle_t               g_hud_handle{};
vise_handle_t               g_key_handle{};

vise_gameui_api_v1          g_gameui{};
bool                        g_gameui_ready = false;

uint32_t                    g_tiktok_app_id = 0;
uint32_t                    g_youtube_app_id = 0;
uint64_t                    g_tiktok_icon_key = 0;
uint64_t                    g_youtube_icon_key = 0;
bool                        g_apps_registered = false;
double                      g_reg_retry_timer = 0.0;
double                      g_prewarm_timer   = 0.5;
bool                        g_prewarm_done    = false;

PhoneConfig                 g_cfg{};
std::string                 g_plugin_dir;

// IPC Shared Memory + async child process management
HANDLE                      g_shm_handle = nullptr;
uint8_t*                    g_shm_view   = nullptr;
SRWLOCK                     g_proc_lock  = SRWLOCK_INIT;
HANDLE                      g_host_proc  = nullptr;
HANDLE                      g_job_handle = nullptr;
HANDLE                      g_wgc_thread = nullptr;
std::atomic<bool>           g_spawning_host{false};
std::atomic<bool>           g_shutting_down{false};

// App runtime state (shared between tick / key / hud threads)
std::atomic<bool>           g_app_active{false};
std::atomic<bool>           g_rt_on_handset{false};
std::atomic<bool>           g_mouse_mode{false};
std::atomic<uint32_t>       g_active_service{VP_SERVICE_NONE};
std::atomic<bool>           g_zoom_mode{false};
std::atomic<bool>           g_show_hints{true};
std::atomic<bool>           g_opened_from_phone{false};
std::atomic<uint64_t>       g_opened_tick_ms{0};
uint32_t                    g_overlay_token = 0;
bool                        g_closing_rt = false;
uint64_t                    g_block_until_ms = 0;

// Virtual 3D-phone mouse state (updated on WndProc thread, read on script & HUD threads)
std::atomic<float>          g_cur_fx{VP_FRAME_W * 0.5f};
std::atomic<float>          g_cur_fy{VP_FRAME_H * 0.5f};
std::atomic<bool>           g_cur_lmb{false};
std::atomic<bool>           g_cur_rmb{false};
// Run button polling on the same thread that receives WM_INPUT and mouse messages.
const UINT_PTR              kPhoneButtonTimer = reinterpret_cast<UINT_PTR>(&g_cur_lmb);
std::atomic<uint64_t>       g_last_raw_mouse_ms{0};
std::atomic<uint64_t>       g_last_wheel_nav_ms{0};
int                         g_wnd_last_mx = 0;
int                         g_wnd_last_my = 0;
bool                        g_wnd_have_last_m = false;

// Host WndProc hook + GTA VI input suppression exports (same proven path as vc_console.asi)
using PFN_ViseCoreSetInputCapture = void (*)(int32_t);
using PFN_ViceHookBlockGameInput  = void (*)(int32_t);
PFN_ViseCoreSetInputCapture g_vise_set_input_capture = nullptr;
PFN_ViceHookBlockGameInput  g_vh_block_input         = nullptr;
HWND                        g_game_hwnd              = nullptr;
WNDPROC                     g_orig_wndproc           = nullptr;
bool                        g_wndproc_unicode        = true;
bool                        g_input_suppressed       = false;

// Native 3D Phone RenderTarget state (script thread ONLY)
struct HandsetRtState {
    int32_t            id        = 0;
    vise::NativeHandle entity    = {};
    int32_t            original  = 0;
    bool               attached  = false;
    bool               confirmed = false;
    bool               restoring = false;
    int                draws     = 0;
    uint64_t           settle_at = 0;
};
HandsetRtState              g_rt{};

// Live TxdStore picture ring for 3D Phone RenderTarget (script thread ONLY)
struct FrameTex {
    uint64_t    key = 0;
    uint32_t    name_hash = 0;
    uint32_t    seq = 0;
    uint32_t    svc = VP_SERVICE_NONE;
};
std::deque<FrameTex>        g_frame_ring;
std::vector<uint64_t>       g_unreleased_keys;
uint32_t                    g_last_rt_seq = 0;
uint32_t                    g_upload_counter = 0;
int                         g_last_drawn_cx = -1;
int                         g_last_drawn_cy = -1;
bool                        g_last_drawn_mouse = false;
bool                        g_last_drawn_lmb = false;
bool                        g_has_base_frame = false;
bool                        g_base_frame_valid = false;
uint32_t                    g_base_frame_svc = VP_SERVICE_NONE;
std::vector<uint8_t>        g_base_frame;
std::vector<uint8_t>        g_comp_frame;
uint64_t                    g_splash_key = 0;
uint32_t                    g_splash_hash = 0;
uint32_t                    g_splash_svc = VP_SERVICE_NONE;
uint32_t                    g_splash_counter = 0;

// Queued command from key thread -> script tick thread
std::atomic<uint32_t>       g_pending_action{0};
enum PendingAction : uint32_t {
    ACT_NONE = 0,
    ACT_TOGGLE_QUICK,
    ACT_CLOSE,
    ACT_NEXT,
    ACT_PREV,
    ACT_TOGGLE_PLAY,
    ACT_TOGGLE_MUTE,
    ACT_LIKE,
    ACT_CYCLE_SVC,
    ACT_TOGGLE_YT_MODE,
    ACT_GO_BACK,
    ACT_TOGGLE_ZOOM,
    ACT_TOGGLE_HINTS,
    ACT_RELOAD,
    ACT_TOGGLE_LOGIN,
    ACT_TOGGLE_MOUSE,
};

// Render thread (on_hud) DX12 fallback / Zoom view canvas state
uint32_t                    g_canvas_id = 0;
uint32_t                    g_last_hud_seq = 0;
uint32_t                    g_last_hud_svc = VP_SERVICE_NONE;
bool                        g_has_hud_frame = false;
std::atomic<bool>           g_canvas_needs_destroy{false};

// Gamepad (XInput) edge detection
typedef struct {
    uint16_t wButtons;
    uint8_t  bLeftTrigger;
    uint8_t  bRightTrigger;
    int16_t  sThumbLX;
    int16_t  sThumbLY;
    int16_t  sThumbRX;
    int16_t  sThumbRY;
} VP_XINPUT_GAMEPAD;

typedef struct {
    uint32_t          dwPacketNumber;
    VP_XINPUT_GAMEPAD Gamepad;
} VP_XINPUT_STATE;

using XInputGetStateFn = uint32_t (WINAPI*)(uint32_t, VP_XINPUT_STATE*);
XInputGetStateFn            g_xinput_get_state = nullptr;
uint16_t                    g_prev_pad_buttons = 0;
bool                        g_pad_stick_up_latched = false;
bool                        g_pad_stick_down_latched = false;

// ---------------------------------------------------------------------------
// Helpers & Localization
// ---------------------------------------------------------------------------
void log_info(std::string_view msg) {
    if (g_host) g_host.log(VISE_LOG_INFO, msg);
}

void log_warn(std::string_view msg) {
    if (g_host) g_host.log(VISE_LOG_WARN, msg);
}

bool is_ru() {
    return g_cfg.language != "en";
}

std::string get_module_dir(HMODULE mod) {
    char buf[MAX_PATH] = {};
    DWORD len = GetModuleFileNameA(mod, buf, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return ".";
    std::string path(buf, len);
    size_t pos = path.find_last_of("\\/");
    return (pos == std::string::npos) ? "." : path.substr(0, pos);
}

std::string trim_str(std::string_view s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return std::string(s.substr(a, b - a));
}

void try_inherit_vc_console_language() {
    std::string vc_ini = g_plugin_dir + "\\vc_console.ini";
    FILE* f = std::fopen(vc_ini.c_str(), "rb");
    if (!f) return;
    char line[256];
    while (std::fgets(line, sizeof(line), f)) {
        std::string s = trim_str(line);
        if (s.empty() || s[0] == '#' || s[0] == ';' || s[0] == '[') continue;
        size_t eq = s.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trim_str(std::string_view(s).substr(0, eq));
        std::string val = trim_str(std::string_view(s).substr(eq + 1));
        if (key == "language") {
            g_cfg.language = (val == "en" || val == "EN") ? "en" : "ru";
            break;
        }
    }
    std::fclose(f);
}

void load_or_create_config() {
    try_inherit_vc_console_language();

    std::string ini_path = g_plugin_dir + "\\vice_phone.ini";
    FILE* f = std::fopen(ini_path.c_str(), "rb");
    if (!f) {
        FILE* wf = std::fopen(ini_path.c_str(), "wb");
        if (wf) {
            std::fprintf(wf,
                "# VicePhone — TikTok & YouTube on Jason's 3D Phone (Slim WebView2)\n"
                "[vice_phone]\n"
                "language = %s\n"
                "tiktok_url = https://www.tiktok.com/foryou\n"
                "shorts_url = https://www.youtube.com/shorts\n"
                "youtube_url = https://m.youtube.com\n"
                "youtube_start_shorts = 1\n"
                "proxy_server =\n"
                "use_gpu = 1\n"
                "toggle_key = 0x78\n"
                "login_key = 0x79\n"
                "mouse_key = 0x76\n"
                "mouse_sens = 0.75\n"
                "zoom_scale = 1.55\n"
                "show_hints = 1\n"
                "show_perf = 0\n"
                "rect_off_x = 0.0\n"
                "rect_off_y = 0.0\n"
                "rect_off_w = 0.0\n"
                "rect_off_h = 0.0\n",
                g_cfg.language.c_str());
            std::fclose(wf);
        }
        return;
    }

    char line[512];
    while (std::fgets(line, sizeof(line), f)) {
        std::string s = trim_str(line);
        if (s.empty() || s[0] == '#' || s[0] == ';' || s[0] == '[') continue;
        size_t eq = s.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trim_str(std::string_view(s).substr(0, eq));
        std::string val = trim_str(std::string_view(s).substr(eq + 1));

        if (key == "language" && !val.empty()) g_cfg.language = (val == "en" || val == "EN") ? "en" : "ru";
        else if (key == "tiktok_url" && !val.empty()) g_cfg.tiktok_url = val;
        else if (key == "shorts_url" && !val.empty()) g_cfg.shorts_url = val;
        else if (key == "youtube_url" && !val.empty()) g_cfg.youtube_url = val;
        else if (key == "youtube_start_shorts") g_cfg.youtube_start_shorts = std::atoi(val.c_str()) != 0 ? 1 : 0;
        else if (key == "proxy_server") g_cfg.proxy_server = val;
        else if (key == "use_gpu") g_cfg.use_gpu = std::atoi(val.c_str()) != 0 ? 1 : 0;
        else if (key == "toggle_key") g_cfg.toggle_vk = static_cast<int>(std::strtol(val.c_str(), nullptr, 0));
        else if (key == "login_key") g_cfg.login_vk = static_cast<int>(std::strtol(val.c_str(), nullptr, 0));
        else if (key == "mouse_key") g_cfg.mouse_vk = static_cast<int>(std::strtol(val.c_str(), nullptr, 0));
        else if (key == "mouse_sens") g_cfg.mouse_sens = std::clamp(static_cast<float>(std::atof(val.c_str())), 0.15f, 3.0f);
        else if (key == "zoom_scale") g_cfg.zoom_scale = std::clamp(static_cast<float>(std::atof(val.c_str())), 1.0f, 2.5f);
        else if (key == "show_hints") g_cfg.show_hints = std::atoi(val.c_str());
        else if (key == "show_perf") g_cfg.show_perf = std::atoi(val.c_str());
        else if (key == "rect_off_x") g_cfg.rect_off_x = static_cast<float>(std::atof(val.c_str()));
        else if (key == "rect_off_y") g_cfg.rect_off_y = static_cast<float>(std::atof(val.c_str()));
        else if (key == "rect_off_w") g_cfg.rect_off_w = static_cast<float>(std::atof(val.c_str()));
        else if (key == "rect_off_h") g_cfg.rect_off_h = static_cast<float>(std::atof(val.c_str()));
    }
    std::fclose(f);
    g_show_hints.store(g_cfg.show_hints != 0);
}

// ---------------------------------------------------------------------------
// Procedural Anti-Aliased SDF Phone App Icons & 3D Splash Screens
// ---------------------------------------------------------------------------
static float sdf_rounded_box(float px, float py, float bx, float by, float r) {
    float qx = std::fabs(px) - bx + r;
    float qy = std::fabs(py) - by + r;
    float out_d = std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f));
    float in_d = std::min(std::max(qx, qy), 0.0f);
    return out_d + in_d - r;
}

static float sdf_segment(float px, float py, float ax, float ay, float bx, float by) {
    float pax = px - ax, pay = py - ay;
    float bax = bx - ax, bay = by - ay;
    float denom = bax * bax + bay * bay;
    float h = (denom > 1e-6f) ? std::clamp((pax * bax + pay * bay) / denom, 0.0f, 1.0f) : 0.0f;
    return std::hypot(pax - bax * h, pay - bay * h);
}

static float sdf_tiktok_note(float x, float y) {
    float d_stem = sdf_segment(x, y, 0.08f, -0.52f, 0.08f, 0.24f) - 0.105f;
    float d_loop_c = std::hypot(x - (-0.12f), y - 0.24f);
    float d_loop = std::fabs(d_loop_c - 0.205f) - 0.10f;
    if (x > 0.02f && y < 0.16f) d_loop = 1.0f;
    float d_flag_c = std::hypot(x - 0.42f, y - (-0.48f));
    float d_flag = std::fabs(d_flag_c - 0.34f) - 0.10f;
    if (x < 0.04f || y < -0.56f || y > -0.10f || x > 0.46f) d_flag = 1.0f;
    return std::min({d_stem, d_loop, d_flag});
}

static float sdf_triangle(float px, float py, float ax, float ay, float bx, float by, float cx, float cy) {
    float d0 = sdf_segment(px, py, ax, ay, bx, by);
    float d1 = sdf_segment(px, py, bx, by, cx, cy);
    float d2 = sdf_segment(px, py, cx, cy, ax, ay);
    float d = std::min({d0, d1, d2});
    auto cross = [](float x1, float y1, float x2, float y2, float x3, float y3) {
        return (x1 - x3) * (y2 - y3) - (x2 - x3) * (y1 - y3);
    };
    float c1 = cross(px, py, ax, ay, bx, by);
    float c2 = cross(px, py, bx, by, cx, cy);
    float c3 = cross(px, py, cx, cy, ax, ay);
    bool inside = !(((c1 < 0) || (c2 < 0) || (c3 < 0)) && ((c1 > 0) || (c2 > 0) || (c3 > 0)));
    return inside ? -d : d;
}

static void blend_over(uint8_t* dst, float r, float g, float b, float a) {
    a = std::clamp(a, 0.0f, 1.0f);
    float dr = dst[0] / 255.0f;
    float dg = dst[1] / 255.0f;
    float db = dst[2] / 255.0f;
    float da = dst[3] / 255.0f;
    float out_a = a + da * (1.0f - a);
    if (out_a > 1e-5f) {
        dst[0] = static_cast<uint8_t>(std::clamp((r * a + dr * da * (1.0f - a)) / out_a, 0.0f, 1.0f) * 255.0f);
        dst[1] = static_cast<uint8_t>(std::clamp((g * a + dg * da * (1.0f - a)) / out_a, 0.0f, 1.0f) * 255.0f);
        dst[2] = static_cast<uint8_t>(std::clamp((b * a + db * da * (1.0f - a)) / out_a, 0.0f, 1.0f) * 255.0f);
    }
    dst[3] = static_cast<uint8_t>(std::clamp(out_a, 0.0f, 1.0f) * 255.0f);
}

static std::vector<uint8_t> make_tiktok_icon(uint32_t sz = 128) {
    std::vector<uint8_t> px(sz * sz * 4, 0);
    for (uint32_t y = 0; y < sz; ++y) {
        for (uint32_t x = 0; x < sz; ++x) {
            float nx = (static_cast<float>(x) + 0.5f) / sz * 2.0f - 1.0f;
            float ny = (static_cast<float>(y) + 0.5f) / sz * 2.0f - 1.0f;
            uint8_t* p = &px[(y * sz + x) * 4];

            float d_bg = sdf_rounded_box(nx, ny, 0.92f, 0.92f, 0.36f);
            float bg_a = std::clamp(0.5f - d_bg * (sz * 0.35f), 0.0f, 1.0f);
            if (bg_a <= 0.001f) continue;

            float grad = (ny + 1.0f) * 0.5f;
            blend_over(p, 0.05f + 0.03f * grad, 0.05f + 0.03f * grad, 0.08f + 0.04f * grad, bg_a);

            float aa = sz * 0.35f;
            float d_cyan = sdf_tiktok_note(nx + 0.065f, ny + 0.055f);
            float d_pink = sdf_tiktok_note(nx - 0.065f, ny - 0.055f);
            float d_main = sdf_tiktok_note(nx, ny);

            float a_cyan = std::clamp(0.5f - d_cyan * aa, 0.0f, 1.0f) * bg_a;
            float a_pink = std::clamp(0.5f - d_pink * aa, 0.0f, 1.0f) * bg_a;
            float a_main = std::clamp(0.5f - d_main * aa, 0.0f, 1.0f) * bg_a;

            if (a_cyan > 0.0f) blend_over(p, 0.145f, 0.957f, 0.933f, a_cyan);
            if (a_pink > 0.0f) blend_over(p, 0.996f, 0.173f, 0.333f, a_pink);
            if (a_main > 0.0f) blend_over(p, 1.0f, 1.0f, 1.0f, a_main);
        }
    }
    return px;
}

static std::vector<uint8_t> make_youtube_icon(uint32_t sz = 128) {
    std::vector<uint8_t> px(sz * sz * 4, 0);
    float aa = sz * 0.35f;
    for (uint32_t y = 0; y < sz; ++y) {
        for (uint32_t x = 0; x < sz; ++x) {
            float nx = (static_cast<float>(x) + 0.5f) / sz * 2.0f - 1.0f;
            float ny = (static_cast<float>(y) + 0.5f) / sz * 2.0f - 1.0f;
            uint8_t* p = &px[(y * sz + x) * 4];

            float d_bg = sdf_rounded_box(nx, ny, 0.92f, 0.92f, 0.36f);
            float bg_a = std::clamp(0.5f - d_bg * aa, 0.0f, 1.0f);
            if (bg_a <= 0.001f) continue;

            float g = (ny + 1.0f) * 0.5f;
            blend_over(p, 0.98f - 0.05f * g, 0.98f - 0.05f * g, 0.99f - 0.04f * g, bg_a);

            float d_pill = sdf_rounded_box(nx, ny, 0.68f, 0.48f, 0.22f);
            float a_pill = std::clamp(0.5f - d_pill * aa, 0.0f, 1.0f) * bg_a;
            if (a_pill > 0.0f) {
                blend_over(p, 1.0f - 0.08f * g, 0.02f, 0.08f, a_pill);
            }

            float d_tri = sdf_triangle(nx, ny, -0.15f, -0.22f, -0.15f, 0.22f, 0.27f, 0.0f);
            float a_tri = std::clamp(0.5f - d_tri * aa, 0.0f, 1.0f) * bg_a;
            if (a_tri > 0.0f) {
                blend_over(p, 1.0f, 1.0f, 1.0f, a_tri);
            }
        }
    }
    return px;
}

static std::vector<uint8_t> make_splash_screen(uint32_t svc) {
    constexpr uint32_t W = 180, H = 320;
    std::vector<uint8_t> px(W * H * 4, 0);
    for (uint32_t y = 0; y < H; ++y) {
        float fy = static_cast<float>(y) / H;
        for (uint32_t x = 0; x < W; ++x) {
            uint8_t* p = &px[(y * W + x) * 4];
            p[0] = static_cast<uint8_t>(10 + fy * 12);
            p[1] = static_cast<uint8_t>(10 + fy * 10);
            p[2] = static_cast<uint8_t>(14 + fy * 16);
            p[3] = 255;
        }
    }
    auto icon = (svc == VP_SERVICE_TIKTOK) ? make_tiktok_icon(96) : make_youtube_icon(96);
    uint32_t ox = (W - 96) / 2;
    uint32_t oy = (H - 96) / 2;
    for (uint32_t y = 0; y < 96; ++y) {
        for (uint32_t x = 0; x < 96; ++x) {
            const uint8_t* s = &icon[(y * 96 + x) * 4];
            uint8_t* d = &px[((oy + y) * W + (ox + x)) * 4];
            blend_over(d, s[0] / 255.0f, s[1] / 255.0f, s[2] / 255.0f, s[3] / 255.0f);
        }
    }
    return px;
}

// ---------------------------------------------------------------------------
// Shared Memory & Asynchronous Host Process Lifecycle (0ms script-thread hitch!)
// ---------------------------------------------------------------------------
VicePhoneHeader* shm_header() {
    return reinterpret_cast<VicePhoneHeader*>(g_shm_view);
}

const uint8_t* shm_active_pixels() {
    auto* hdr = shm_header();
    if (!hdr) return nullptr;
    uint32_t idx = hdr->active_buf & 1u;
    return g_shm_view + VP_HEADER_BYTES + idx * VP_FRAME_BYTES;
}

bool ensure_shm() {
    if (g_shm_view) return true;
    g_shm_handle = CreateFileMappingA(
        INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
        0, VP_SHM_TOTAL_BYTES, VP_SHM_NAME);
    if (!g_shm_handle) {
        log_warn("VicePhone: CreateFileMappingA failed");
        return false;
    }
    g_shm_view = static_cast<uint8_t*>(
        MapViewOfFile(g_shm_handle, FILE_MAP_ALL_ACCESS, 0, 0, VP_SHM_TOTAL_BYTES));
    if (!g_shm_view) {
        CloseHandle(g_shm_handle);
        g_shm_handle = nullptr;
        log_warn("VicePhone: MapViewOfFile failed");
        return false;
    }
    auto* hdr = shm_header();
    if (hdr->magic != VP_SHM_MAGIC || hdr->version != VP_SHM_VERSION) {
        std::memset(hdr, 0, VP_HEADER_BYTES);
        hdr->magic   = VP_SHM_MAGIC;
        hdr->version = VP_SHM_VERSION;
        hdr->width   = VP_FRAME_W;
        hdr->height  = VP_FRAME_H;
    }
    hdr->plugin_heartbeat_ms = GetTickCount64();
    return true;
}

bool is_host_alive_locked() {
    if (g_host_proc) {
        DWORD code = 0;
        if (GetExitCodeProcess(g_host_proc, &code) && code == STILL_ACTIVE) {
            return true;
        }
        CloseHandle(g_host_proc);
        g_host_proc = nullptr;
    }
    if (auto* hdr = shm_header()) {
        uint64_t hb = hdr->host_heartbeat_ms;
        uint64_t now = GetTickCount64();
        if (hdr->host_pid != 0 && hb != 0 && now >= hb && (now - hb) < 5000) {
            return true;
        }
    }
    return false;
}

DWORD WINAPI spawn_host_thread_proc(LPVOID) {
    std::string exe_path = g_plugin_dir + "\\VicePhoneWeb.exe";
    if (GetFileAttributesA(exe_path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        log_warn("VicePhone: VicePhoneWeb.exe not found next to vice_phone.asi");
        if (auto* hdr = shm_header()) {
            hdr->host_state = VP_STATE_ERROR;
            std::snprintf(hdr->status_text, sizeof(hdr->status_text), "VicePhoneWeb.exe missing in plugins\\");
        }
        g_spawning_host.store(false);
        return 1;
    }

    std::string cmd = "\"" + exe_path + "\"";
    cmd += " --parent-pid=" + std::to_string(GetCurrentProcessId());
    if (g_cfg.use_gpu) cmd += " --gpu";
    if (!g_cfg.proxy_server.empty()) cmd += " \"--proxy-server=" + g_cfg.proxy_server + "\"";
    if (!g_cfg.tiktok_url.empty()) cmd += " \"--tiktok-url=" + g_cfg.tiktok_url + "\"";
    if (!g_cfg.shorts_url.empty()) cmd += " \"--shorts-url=" + g_cfg.shorts_url + "\"";
    if (!g_cfg.youtube_url.empty()) cmd += " \"--youtube-url=" + g_cfg.youtube_url + "\"";

    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_SHOWNOACTIVATE;

    PROCESS_INFORMATION pi{};
    std::vector<char> cmd_mut(cmd.begin(), cmd.end());
    cmd_mut.push_back('\0');

    if (!CreateProcessA(
            exe_path.c_str(), cmd_mut.data(), nullptr, nullptr, FALSE,
            CREATE_NO_WINDOW,
            nullptr, g_plugin_dir.c_str(), &si, &pi)) {
        log_warn("VicePhone: failed to spawn VicePhoneWeb.exe");
        if (auto* hdr = shm_header()) {
            hdr->host_state = VP_STATE_ERROR;
            std::snprintf(hdr->status_text, sizeof(hdr->status_text), "Failed to launch VicePhoneWeb.exe");
        }
        g_spawning_host.store(false);
        return 1;
    }

    AcquireSRWLockExclusive(&g_proc_lock);
    if (g_shutting_down.load()) {
        ReleaseSRWLockExclusive(&g_proc_lock);
        TerminateProcess(pi.hProcess, 0);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        g_spawning_host.store(false);
        return 0;
    }

    if (!g_job_handle) {
        g_job_handle = CreateJobObjectA(nullptr, nullptr);
        if (g_job_handle) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli{};
            jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            SetInformationJobObject(g_job_handle, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));
        }
    }
    if (g_job_handle) {
        AssignProcessToJobObject(g_job_handle, pi.hProcess);
    }
    if (g_host_proc) CloseHandle(g_host_proc);
    g_host_proc = pi.hProcess;
    ReleaseSRWLockExclusive(&g_proc_lock);

    CloseHandle(pi.hThread);
    log_info("VicePhone: spawned slim WebView2 host asynchronously (0ms game hitch)");
    g_spawning_host.store(false);
    return 0;
}

bool ensure_host_running_async() {
    if (!ensure_shm()) return false;

    AcquireSRWLockExclusive(&g_proc_lock);
    bool alive = is_host_alive_locked();
    ReleaseSRWLockExclusive(&g_proc_lock);
    if (alive) return true;

    bool expected = false;
    if (g_spawning_host.compare_exchange_strong(expected, true)) {
        if (auto* hdr = shm_header()) {
            hdr->host_state = VP_STATE_STARTING;
            std::snprintf(hdr->status_text, sizeof(hdr->status_text),
                          is_ru() ? "Запуск WebView2..." : "Starting slim WebView2...");
        }
        HANDLE hThread = CreateThread(nullptr, 0, spawn_host_thread_proc, nullptr, 0, nullptr);
        if (hThread) {
            CloseHandle(hThread);
        } else {
            g_spawning_host.store(false);
            return false;
        }
    }
    return true;
}

void send_cmd(uint32_t cmd, int32_t arg0 = 0, int32_t arg1 = 0) {
    auto* hdr = shm_header();
    if (!hdr) return;
    // Never let playback/nav commands overwrite a pending Open before WebView2 finishes booting!
    if (hdr->host_state == VP_STATE_STARTING &&
        (cmd == VP_CMD_NEXT_VIDEO || cmd == VP_CMD_PREV_VIDEO ||
         cmd == VP_CMD_TOGGLE_PLAY || cmd == VP_CMD_TOGGLE_MUTE ||
         cmd == VP_CMD_LIKE || cmd == VP_CMD_RELOAD || cmd == VP_CMD_SCROLL)) {
        return;
    }
    hdr->cmd_type = cmd;
    hdr->cmd_arg0 = arg0;
    hdr->cmd_arg1 = arg1;
    MemoryBarrier();
    hdr->cmd_seq = hdr->cmd_seq + 1u;
}

// ---------------------------------------------------------------------------
// Zero-Stall Asynchronous Windows.Graphics.Capture (WGC) + D3D11 3-Slot Staging
// Captures VicePhoneWeb.exe directly from DWM off-thread so WebView2 never stalls on PrintWindow!
// ---------------------------------------------------------------------------
namespace phone_wgc {

struct SizeInt32 { int32_t Width; int32_t Height; };
using HSTRING_HANDLE = void*;

struct IInspectableAbi : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetIids(ULONG*, IID**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetRuntimeClassName(HSTRING_HANDLE*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetTrustLevel(int32_t*) = 0;
};
struct IClosableAbi : public IInspectableAbi {
    virtual HRESULT STDMETHODCALLTYPE Close() = 0;
};
struct IGraphicsCaptureItemInteropAbi : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE CreateForWindow(HWND, REFIID, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateForMonitor(HMONITOR, REFIID, void**) = 0;
};
struct IGraphicsCaptureItemAbi : public IInspectableAbi {
    virtual HRESULT STDMETHODCALLTYPE get_DisplayName(HSTRING_HANDLE*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Size(SizeInt32*) = 0;
};
struct IDirect3D11CaptureFrameAbi : public IInspectableAbi {
    virtual HRESULT STDMETHODCALLTYPE get_Surface(IInspectableAbi**) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_SystemRelativeTime(int64_t*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ContentSize(SizeInt32*) = 0;
};
struct IDirect3D11CaptureFramePoolAbi : public IInspectableAbi {
    virtual HRESULT STDMETHODCALLTYPE Recreate(IInspectableAbi*, int32_t, int32_t, SizeInt32) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryGetNextFrame(IDirect3D11CaptureFrameAbi**) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_FrameArrived(void*, int64_t*) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_FrameArrived(int64_t) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateCaptureSession(IGraphicsCaptureItemAbi*, IInspectableAbi**) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_DispatcherQueue(IInspectableAbi**) = 0;
};
struct IDirect3D11CaptureFramePoolStatics2Abi : public IInspectableAbi {
    virtual HRESULT STDMETHODCALLTYPE CreateFreeThreaded(IInspectableAbi*, int32_t, int32_t, SizeInt32,
                                                         IDirect3D11CaptureFramePoolAbi**) = 0;
};
struct IGraphicsCaptureSessionAbi : public IInspectableAbi {
    virtual HRESULT STDMETHODCALLTYPE StartCapture() = 0;
};
struct IGraphicsCaptureSession2Abi : public IInspectableAbi {
    virtual HRESULT STDMETHODCALLTYPE get_IsCursorCaptureEnabled(uint8_t*) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_IsCursorCaptureEnabled(uint8_t) = 0;
};
struct IGraphicsCaptureSession3Abi : public IInspectableAbi {
    virtual HRESULT STDMETHODCALLTYPE get_IsBorderRequired(uint8_t*) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_IsBorderRequired(uint8_t) = 0;
};
struct IGraphicsCaptureSession5Abi : public IInspectableAbi {
    virtual HRESULT STDMETHODCALLTYPE get_MinUpdateInterval(int64_t*) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_MinUpdateInterval(int64_t) = 0;
};
struct IDirect3DDxgiInterfaceAccessAbi : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetInterface(REFIID, void**) = 0;
};

static constexpr GUID kIidIDXGIDevice = {0x54ec77fa,0x1377,0x44e6,{0x8c,0x32,0x88,0xfd,0x5f,0x44,0xc8,0x4c}};
static constexpr GUID kIidID3D11Texture2D = {0x6f15aaf2,0xd208,0x4e89,{0x9a,0xb4,0x48,0x95,0x35,0xd3,0x4f,0x9c}};
static constexpr GUID kIidIClosable = {0x30d5a829,0x7fa4,0x4026,{0x83,0xbb,0xd7,0x5b,0xae,0x4e,0xa9,0x9e}};
static constexpr GUID kIidIGraphicsCaptureItemInterop = {0x3628e81b,0x3cac,0x4c60,{0xb7,0xf4,0x23,0xce,0x0e,0x0c,0x33,0x56}};
static constexpr GUID kIidIGraphicsCaptureItem = {0x79c3f95b,0x31f7,0x4ec2,{0xa4,0x64,0x63,0x2e,0xf5,0xd3,0x07,0x60}};
static constexpr GUID kIidIDirect3D11CaptureFramePoolStatics2 = {0x589b103f,0x6bbc,0x5df5,{0xa9,0x91,0x02,0xe2,0x8b,0x3b,0x66,0xd5}};
static constexpr GUID kIidIGraphicsCaptureSession = {0x814e42a9,0xf70f,0x4ad7,{0x93,0x9b,0xfd,0xdc,0xc6,0xeb,0x88,0x0d}};
static constexpr GUID kIidIGraphicsCaptureSession2 = {0x2c39ae40,0x7d2e,0x5044,{0x80,0x4e,0x8b,0x67,0x99,0xd4,0xcf,0x9e}};
static constexpr GUID kIidIGraphicsCaptureSession3 = {0xf2cdd966,0x22ae,0x5ea1,{0x95,0x96,0x3a,0x28,0x93,0x44,0xc3,0xbe}};
static constexpr GUID kIidIGraphicsCaptureSession5 = {0x67c0ea62,0x1f85,0x5061,{0x92,0x5a,0x23,0x9b,0xe0,0xac,0x09,0xcb}};
static constexpr GUID kIidIDirect3DDxgiInterfaceAccess = {0xa9b3d012,0x3df2,0x4ee3,{0xb8,0xd1,0x86,0x95,0xf4,0x57,0xd3,0xc1}};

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
static constexpr int32_t kPixelFormatBgra8 = 87;

// SSE2 BGRA -> RGBA (alpha=0xFF) copy into 360x640 destination, returning whether pixels changed
// and how many sampled pixels are non-black (to auto-verify WGC produces bright frames).
static bool bgra_to_rgba_sse2_phone(uint8_t* dst_rgba, const uint8_t* prev_rgba,
                                    const uint8_t* src_bgra, uint32_t src_w, uint32_t src_h,
                                    uint32_t src_pitch, bool force_changed, uint32_t& out_non_black) {
    const uint32_t cw = std::min<uint32_t>(src_w, VP_FRAME_W);
    const uint32_t ch = std::min<uint32_t>(src_h, VP_FRAME_H);
    const __m128i mask_r = _mm_set1_epi32(0x00FF0000);
    const __m128i mask_g = _mm_set1_epi32(0x0000FF00);
    const __m128i mask_b = _mm_set1_epi32(0x000000FF);
    const __m128i mask_a = _mm_set1_epi32(static_cast<int>(0xFF000000u));
    const uint32_t vec_end = cw & ~3u;
    bool changed = force_changed;
    uint32_t nb = 0;

    if (cw < VP_FRAME_W || ch < VP_FRAME_H) {
        std::memset(dst_rgba, 0, VP_FRAME_BYTES);
    }

    for (uint32_t y = 0; y < ch; ++y) {
        const uint32_t* s = reinterpret_cast<const uint32_t*>(src_bgra + static_cast<size_t>(y) * src_pitch);
        uint32_t* d = reinterpret_cast<uint32_t*>(dst_rgba + static_cast<size_t>(y) * VP_FRAME_STRIDE);
        const uint32_t* prev = reinterpret_cast<const uint32_t*>(prev_rgba + static_cast<size_t>(y) * VP_FRAME_STRIDE);
        uint32_t x = 0;
        for (; x < vec_end; x += 4u) {
            __m128i p = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s + x));
            __m128i r = _mm_srli_epi32(_mm_and_si128(p, mask_r), 16);
            __m128i g = _mm_and_si128(p, mask_g);
            __m128i b = _mm_slli_epi32(_mm_and_si128(p, mask_b), 16);
            __m128i out = _mm_or_si128(_mm_or_si128(r, g), _mm_or_si128(b, mask_a));
            _mm_storeu_si128(reinterpret_cast<__m128i*>(d + x), out);
            if (!changed) {
                __m128i oldv = _mm_loadu_si128(reinterpret_cast<const __m128i*>(prev + x));
                if (_mm_movemask_epi8(_mm_cmpeq_epi8(out, oldv)) != 0xFFFF) changed = true;
            }
        }
        for (; x < cw; ++x) {
            uint32_t p = s[x];
            uint32_t out = ((p & 0x00FF0000u) >> 16) | (p & 0x0000FF00u) | ((p & 0x000000FFu) << 16) | 0xFF000000u;
            d[x] = out;
            if (!changed && prev[x] != out) changed = true;
        }
        if ((y & 7u) == 0u) {
            for (uint32_t sx = 0; sx < cw; sx += 8u) {
                uint32_t px = d[sx];
                if ((px & 0xFFu) > 8u || ((px >> 8) & 0xFFu) > 8u || ((px >> 16) & 0xFFu) > 8u) nb++;
            }
        }
    }
    out_non_black = nb;
    return changed;
}

class Capturer {
public:
    ~Capturer() { shutdown(); }

    bool init(HWND hwnd) {
        shutdown();
        if (!hwnd || !IsWindow(hwnd)) return false;

        d3d11_mod_ = LoadLibraryW(L"d3d11.dll");
        combase_mod_ = LoadLibraryW(L"combase.dll");
        if (!d3d11_mod_ || !combase_mod_) return false;

        auto pD3D11CreateDevice = reinterpret_cast<FnD3D11CreateDevice>(GetProcAddress(d3d11_mod_, "D3D11CreateDevice"));
        auto pCreateD3DWinRT = reinterpret_cast<FnCreateDirect3D11DeviceFromDXGIDevice>(GetProcAddress(d3d11_mod_, "CreateDirect3D11DeviceFromDXGIDevice"));
        auto pRoInit = reinterpret_cast<FnRoInitialize>(GetProcAddress(combase_mod_, "RoInitialize"));
        ro_uninit_ = reinterpret_cast<FnRoUninitialize>(GetProcAddress(combase_mod_, "RoUninitialize"));
        auto pRoGetFactory = reinterpret_cast<FnRoGetActivationFactory>(GetProcAddress(combase_mod_, "RoGetActivationFactory"));
        auto pWinCreateStr = reinterpret_cast<FnWindowsCreateString>(GetProcAddress(combase_mod_, "WindowsCreateString"));
        auto pWinDeleteStr = reinterpret_cast<FnWindowsDeleteString>(GetProcAddress(combase_mod_, "WindowsDeleteString"));
        if (!pD3D11CreateDevice || !pCreateD3DWinRT || !pRoInit || !pRoGetFactory || !pWinCreateStr || !pWinDeleteStr) {
            shutdown();
            return false;
        }

        HRESULT hr = pRoInit(1 /*RO_INIT_MULTITHREADED*/);
        if (SUCCEEDED(hr)) ro_inited_ = true;
        else if (hr != RPC_E_CHANGED_MODE) { shutdown(); return false; }

        const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
        hr = pD3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 2, D3D11_SDK_VERSION,
                                &device_, nullptr, &ctx_);
        if (FAILED(hr) || !device_ || !ctx_) { shutdown(); return false; }

        IDXGIDevice* dxgi_dev = nullptr;
        hr = device_->QueryInterface(kIidIDXGIDevice, reinterpret_cast<void**>(&dxgi_dev));
        if (FAILED(hr) || !dxgi_dev) { shutdown(); return false; }
        dxgi_dev->SetGPUThreadPriority(7);
        hr = pCreateD3DWinRT(dxgi_dev, &winrt_device_);
        dxgi_dev->Release();
        if (FAILED(hr) || !winrt_device_) { shutdown(); return false; }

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
        if (FAILED(hr) || sz.Width < 16 || sz.Height < 16) { shutdown(); return false; }
        pool_size_ = sz;

        const wchar_t kPoolClass[] = L"Windows.Graphics.Capture.Direct3D11CaptureFramePool";
        HSTRING_HANDLE hPoolClass = nullptr;
        hr = pWinCreateStr(kPoolClass, static_cast<UINT32>(wcslen(kPoolClass)), &hPoolClass);
        if (FAILED(hr)) { shutdown(); return false; }
        IDirect3D11CaptureFramePoolStatics2Abi* pool_statics = nullptr;
        hr = pRoGetFactory(hPoolClass, kIidIDirect3D11CaptureFramePoolStatics2, reinterpret_cast<void**>(&pool_statics));
        pWinDeleteStr(hPoolClass);
        if (FAILED(hr) || !pool_statics) { shutdown(); return false; }
        hr = pool_statics->CreateFreeThreaded(winrt_device_, kPixelFormatBgra8, kStagingSlots, pool_size_, &pool_);
        pool_statics->Release();
        if (FAILED(hr) || !pool_) { shutdown(); return false; }

        IInspectableAbi* sess_unk = nullptr;
        hr = pool_->CreateCaptureSession(item_, &sess_unk);
        if (FAILED(hr) || !sess_unk) { shutdown(); return false; }
        hr = sess_unk->QueryInterface(kIidIGraphicsCaptureSession, reinterpret_cast<void**>(&session_));
        if (SUCCEEDED(hr) && session_) {
            IGraphicsCaptureSession2Abi* s2 = nullptr;
            if (SUCCEEDED(sess_unk->QueryInterface(kIidIGraphicsCaptureSession2, reinterpret_cast<void**>(&s2))) && s2) {
                s2->put_IsCursorCaptureEnabled(0);
                s2->Release();
            }
            IGraphicsCaptureSession3Abi* s3 = nullptr;
            if (SUCCEEDED(sess_unk->QueryInterface(kIidIGraphicsCaptureSession3, reinterpret_cast<void**>(&s3))) && s3) {
                s3->put_IsBorderRequired(0);
                s3->Release();
            }
            IGraphicsCaptureSession5Abi* s5 = nullptr;
            if (SUCCEEDED(sess_unk->QueryInterface(kIidIGraphicsCaptureSession5, reinterpret_cast<void**>(&s5))) && s5) {
                s5->put_MinUpdateInterval(160000LL); // ~60 Hz cap
                s5->Release();
            }
        }
        sess_unk->Release();
        if (FAILED(hr) || !session_) { shutdown(); return false; }
        if (FAILED(session_->StartCapture())) { shutdown(); return false; }

        target_hwnd_ = hwnd;
        active_ = true;
        return true;
    }

    bool poll_to_phone_shm(uint8_t* shm_base, uint32_t svc, bool commit_to_shm, bool& out_got_bright, uint32_t& out_copy_us) {
        out_got_bright = false;
        out_copy_us = 0;
        if (!active_ || !pool_ || !ctx_ || !device_ || !shm_base) return false;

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
                if (SUCCEEDED(surface->QueryInterface(kIidIDirect3DDxgiInterfaceAccess, reinterpret_cast<void**>(&access))) && access) {
                    ID3D11Texture2D* src_tex = nullptr;
                    if (SUCCEEDED(access->GetInterface(kIidID3D11Texture2D, reinterpret_cast<void**>(&src_tex))) && src_tex) {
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
                pool_->Recreate(winrt_device_, kPixelFormatBgra8, kStagingSlots, content_sz);
                pool_size_ = content_sz;
            }
        }

        auto* hdr = reinterpret_cast<VicePhoneHeader*>(shm_base);
        for (int age = 0; age < kStagingSlots; ++age) {
            int idx = (write_idx_ + kStagingSlots - 1 - age) % kStagingSlots;
            if (!pending_[idx] || !staging_[idx]) continue;

            LARGE_INTEGER t0{}, t1{}, freq{};
            QueryPerformanceFrequency(&freq);
            QueryPerformanceCounter(&t0);

            D3D11_MAPPED_SUBRESOURCE mapped{};
            HRESULT hr = ctx_->Map(staging_[idx], 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
            if (hr == DXGI_ERROR_WAS_STILL_DRAWING) continue;
            if (FAILED(hr) || !mapped.pData) { pending_[idx] = false; continue; }

            if (!commit_to_shm) {
                // Probe-only pass: verify WGC captures bright pixels before taking exclusive SHM ownership!
                uint32_t cw = std::min<uint32_t>(pending_w_[idx], VP_FRAME_W);
                uint32_t ch = std::min<uint32_t>(pending_h_[idx], VP_FRAME_H);
                uint32_t nb = 0;
                const uint8_t* src = static_cast<const uint8_t*>(mapped.pData);
                for (uint32_t y = 0; y < ch; y += 8u) {
                    const uint32_t* row = reinterpret_cast<const uint32_t*>(src + static_cast<size_t>(y) * mapped.RowPitch);
                    for (uint32_t x = 0; x < cw; x += 8u) {
                        uint32_t p = row[x];
                        if ((p & 0xFFu) > 8u || ((p >> 8) & 0xFFu) > 8u || ((p >> 16) & 0xFFu) > 8u) nb++;
                    }
                }
                ctx_->Unmap(staging_[idx], 0);
                out_got_bright = (nb >= 16u);
                for (int older = age; older < kStagingSlots; ++older) {
                    int oidx = (write_idx_ + kStagingSlots - 1 - older) % kStagingSlots;
                    pending_[oidx] = false;
                }
                return false;
            }

            uint32_t cur_buf = hdr->active_buf & 1u;
            uint32_t next_buf = cur_buf ^ 1u;
            uint8_t* prev_px = shm_base + VP_HEADER_BYTES + cur_buf * VP_FRAME_BYTES;
            uint8_t* dst_px  = shm_base + VP_HEADER_BYTES + next_buf * VP_FRAME_BYTES;
            uint32_t nb = 0;
            bool force_chg = (hdr->frame_service != svc || hdr->frame_seq == 0);
            bool changed = bgra_to_rgba_sse2_phone(
                dst_px, prev_px, static_cast<const uint8_t*>(mapped.pData),
                pending_w_[idx], pending_h_[idx], mapped.RowPitch, force_chg, nb);
            ctx_->Unmap(staging_[idx], 0);

            QueryPerformanceCounter(&t1);
            if (freq.QuadPart > 0) {
                out_copy_us = static_cast<uint32_t>(((t1.QuadPart - t0.QuadPart) * 1000000LL) / freq.QuadPart);
            }
            out_got_bright = (nb >= 16u);

            for (int older = age; older < kStagingSlots; ++older) {
                int oidx = (write_idx_ + kStagingSlots - 1 - older) % kStagingSlots;
                pending_[oidx] = false;
            }

            if (out_got_bright && changed) {
                MemoryBarrier();
                hdr->frame_service = svc;
                hdr->active_buf = next_buf;
                hdr->frame_seq = hdr->frame_seq + 1u;
                return true;
            }
            return false;
        }
        return false;
    }

    HWND target_hwnd() const { return target_hwnd_; }
    bool is_active() const { return active_; }

    void shutdown() {
        active_ = false;
        target_hwnd_ = nullptr;
        release_staging();
        if (session_) {
            IClosableAbi* cl = nullptr;
            if (SUCCEEDED(session_->QueryInterface(kIidIClosable, reinterpret_cast<void**>(&cl))) && cl) { cl->Close(); cl->Release(); }
            session_->Release();
            session_ = nullptr;
        }
        if (pool_) {
            IClosableAbi* cl = nullptr;
            if (SUCCEEDED(pool_->QueryInterface(kIidIClosable, reinterpret_cast<void**>(&cl))) && cl) { cl->Close(); cl->Release(); }
            pool_->Release();
            pool_ = nullptr;
        }
        if (item_) { item_->Release(); item_ = nullptr; }
        if (winrt_device_) { winrt_device_->Release(); winrt_device_ = nullptr; }
        if (ctx_) { ctx_->Release(); ctx_ = nullptr; }
        if (device_) { device_->Release(); device_ = nullptr; }
        if (ro_inited_ && ro_uninit_) { ro_uninit_(); ro_inited_ = false; }
        if (combase_mod_) { FreeLibrary(combase_mod_); combase_mod_ = nullptr; }
        if (d3d11_mod_) { FreeLibrary(d3d11_mod_); d3d11_mod_ = nullptr; }
    }

private:
    bool ensure_staging(uint32_t w, uint32_t h, DXGI_FORMAT fmt) {
        if (staging_[0] && stg_w_ == w && stg_h_ == h && stg_fmt_ == fmt) return true;
        release_staging();
        D3D11_TEXTURE2D_DESC sd{};
        sd.Width = w; sd.Height = h; sd.MipLevels = 1; sd.ArraySize = 1;
        sd.Format = fmt; sd.SampleDesc.Count = 1;
        sd.Usage = D3D11_USAGE_STAGING; sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        for (int i = 0; i < kStagingSlots; ++i) {
            if (FAILED(device_->CreateTexture2D(&sd, nullptr, &staging_[i])) || !staging_[i]) {
                release_staging();
                return false;
            }
            pending_[i] = false;
        }
        stg_w_ = w; stg_h_ = h; stg_fmt_ = fmt; write_idx_ = 0;
        return true;
    }

    void release_staging() {
        for (int i = 0; i < kStagingSlots; ++i) {
            if (staging_[i]) { staging_[i]->Release(); staging_[i] = nullptr; }
            pending_[i] = false; pending_w_[i] = 0; pending_h_[i] = 0;
        }
        stg_w_ = 0; stg_h_ = 0; stg_fmt_ = DXGI_FORMAT_UNKNOWN; write_idx_ = 0;
    }

    HMODULE d3d11_mod_ = nullptr;
    HMODULE combase_mod_ = nullptr;
    FnRoUninitialize ro_uninit_ = nullptr;
    bool ro_inited_ = false;
    bool active_ = false;
    HWND target_hwnd_ = nullptr;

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

} // namespace phone_wgc

DWORD WINAPI wgc_capture_thread_proc(LPVOID) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    phone_wgc::Capturer cap;
    uint64_t attach_time_ms = 0;
    bool verified_bright = false;
    bool wgc_blacklisted = false;
    uint64_t fps_win_ms = GetTickCount64();
    uint32_t fps_cnt = 0;

    while (!g_shutting_down.load(std::memory_order_relaxed)) {
        auto* hdr = shm_header();
        bool want = g_app_active.load(std::memory_order_relaxed) &&
                    hdr != nullptr &&
                    !wgc_blacklisted &&
                    hdr->login_window_visible == 0 &&
                    hdr->host_state == VP_STATE_PLAYING &&
                    hdr->host_hwnd != 0;

        if (!want) {
            if (hdr && hdr->wgc_active != 0) hdr->wgc_active = 0;
            if (cap.is_active()) {
                cap.shutdown();
                verified_bright = false;
            }
            Sleep(25);
            continue;
        }

        HWND hwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(hdr->host_hwnd));
        if (!IsWindow(hwnd)) {
            if (hdr->wgc_active != 0) hdr->wgc_active = 0;
            if (cap.is_active()) cap.shutdown();
            Sleep(40);
            continue;
        }

        if (!cap.is_active() || cap.target_hwnd() != hwnd) {
            verified_bright = false;
            if (cap.init(hwnd)) {
                attach_time_ms = GetTickCount64();
                log_info("VicePhone: WGC D3D11 3-slot async capture attached to WebView2 (0ms UI-thread stall)");
            } else {
                wgc_blacklisted = true;
                hdr->wgc_active = 0;
                log_warn("VicePhone: WGC attach unavailable; keeping PrintWindow fallback");
                Sleep(100);
                continue;
            }
        }

        bool bright = false;
        uint32_t copy_us = 0;
        uint32_t svc = g_active_service.load(std::memory_order_relaxed);
        bool published = cap.poll_to_phone_shm(g_shm_view, svc, verified_bright, bright, copy_us);

        if (bright) {
            if (!verified_bright) {
                verified_bright = true;
                hdr->wgc_active = 1; // Tell VicePhoneWeb.exe to STOP calling PrintWindow!
                Sleep(45);           // Let any in-flight PrintWindow finish before WGC takes exclusive SHM ownership
                log_info("VicePhone: WGC verified bright frames — PrintWindow disabled (smooth async D3D11 active)");
            } else if (published) {
                fps_cnt++;
                hdr->capture_us = copy_us;
            }
        } else if (!verified_bright && (GetTickCount64() - attach_time_ms) > 2500ULL) {
            // Automatic failover: if WGC didn't deliver a bright frame in 2.5s, fall back cleanly to PrintWindow
            wgc_blacklisted = true;
            hdr->wgc_active = 0;
            cap.shutdown();
            log_warn("VicePhone: WGC produced no bright frames in 2.5s; falling back to PrintWindow");
            continue;
        }

        uint64_t now_ms = GetTickCount64();
        if (verified_bright && (now_ms - fps_win_ms) >= 1000ULL) {
            hdr->capture_fps = fps_cnt;
            fps_cnt = 0;
            fps_win_ms = now_ms;
        }

        Sleep(8);
    }

    if (auto* hdr = shm_header()) hdr->wgc_active = 0;
    cap.shutdown();
    return 0;
}

void push_input_event(uint32_t type, int32_t x, int32_t y, int32_t arg) {
    auto* hdr = shm_header();
    if (!hdr) return;
    uint32_t w = hdr->evt_write;
    uint32_t r = hdr->evt_read;
    if ((w - r) >= VP_INPUT_RING_SIZE) {
        // Ring full: drop move events, overwrite oldest if needed
        if (type == VP_EVT_MOUSE_MOVE) return;
        hdr->evt_read = r + 1u;
    }
    uint32_t slot = w % VP_INPUT_RING_SIZE;
    hdr->evt_ring[slot].type = type;
    hdr->evt_ring[slot].x    = x;
    hdr->evt_ring[slot].y    = y;
    hdr->evt_ring[slot].arg  = arg;
    MemoryBarrier();
    hdr->evt_write = w + 1u;
}

std::string vk_short_name(int vk) {
    if (vk >= VK_F1 && vk <= VK_F12) return "F" + std::to_string(vk - VK_F1 + 1);
    if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) return std::string(1, static_cast<char>(vk));
    switch (vk) {
        case VK_TAB:    return "Tab";
        case VK_SPACE:  return "Space";
        case VK_MENU:   return "Alt";
        case VK_OEM_3:  return "~";
        case VK_MBUTTON:return "MMB";
        default: {
            char b[16];
            std::snprintf(b, sizeof(b), "0x%X", vk);
            return b;
        }
    }
}

// ---------------------------------------------------------------------------
// GTA VI Mouse Isolation & WndProc Subclass for 3D-Phone Mouse Mode
// ---------------------------------------------------------------------------
void resolve_input_suppress_exports() {
    if (!g_vise_set_input_capture) {
        if (HMODULE core = GetModuleHandleA("vise_core.dll")) {
            g_vise_set_input_capture = reinterpret_cast<PFN_ViseCoreSetInputCapture>(
                GetProcAddress(core, "vise_core_set_input_capture"));
        }
    }
    if (!g_vh_block_input) {
        if (HMODULE vh = GetModuleHandleA("ViceHook.dll")) {
            g_vh_block_input = reinterpret_cast<PFN_ViceHookBlockGameInput>(
                GetProcAddress(vh, "blockGameInput"));
        }
    }
}

void set_mouse_capture_suppressed(bool on) {
    resolve_input_suppress_exports();
    g_input_suppressed = on;
    if (g_vise_set_input_capture) g_vise_set_input_capture(on ? 1 : 0);
    if (g_vh_block_input) g_vh_block_input(on ? 0x07 : 0);
}

void set_mouse_mode(bool on) {
    bool prev = g_mouse_mode.exchange(on);
    if (prev == on) return;
    if (!on && g_game_hwnd) KillTimer(g_game_hwnd, kPhoneButtonTimer);
    for (int button : {0, 1}) {
        auto& held = button ? g_cur_rmb : g_cur_lmb;
        if (held.exchange(false) && !on) {
            // Cancel a drag without activating the control beneath the pointer.
            push_input_event(VP_EVT_MOUSE_UP, -1, -1, button);
        }
    }
    g_wnd_have_last_m = false;
    set_mouse_capture_suppressed(on);
    if (on) {
        if (g_game_hwnd) SetTimer(g_game_hwnd, kPhoneButtonTimer, 12, nullptr);
        // Center virtual pointer if it was somehow out of bounds
        float fx = std::clamp(g_cur_fx.load(), 4.0f, static_cast<float>(VP_FRAME_W - 5));
        float fy = std::clamp(g_cur_fy.load(), 4.0f, static_cast<float>(VP_FRAME_H - 5));
        g_cur_fx.store(fx);
        g_cur_fy.store(fy);
        push_input_event(VP_EVT_MOUSE_MOVE, static_cast<int32_t>(fx), static_cast<int32_t>(fy), 0);
        log_info("VicePhone: Mouse Mode ON (3D phone pointer active; GTA VI camera locked)");
    } else {
        log_info("VicePhone: Mouse Mode OFF");
    }
}

void move_virtual_cursor_by(float dx, float dy) {
    float sens = g_cfg.mouse_sens;
    float fx = std::clamp(g_cur_fx.load() + dx * sens, 0.0f, static_cast<float>(VP_FRAME_W - 1));
    float fy = std::clamp(g_cur_fy.load() + dy * sens, 0.0f, static_cast<float>(VP_FRAME_H - 1));
    g_cur_fx.store(fx);
    g_cur_fy.store(fy);
    push_input_event(VP_EVT_MOUSE_MOVE, static_cast<int32_t>(fx), static_cast<int32_t>(fy), 0);
}

// With absolute Windows input, the desktop cursor can hit its clip boundary
// while the phone cursor still has room to move. Only increase the gain when
// the remaining physical travel cannot cover that distance at normal speed.
float phone_mouse_delta(int from, int to, int lo, int hi, float pos, float last) {
    const int delta = to - from;
    if (!delta || hi <= lo) return static_cast<float>(delta);
    const int travel = delta < 0 ? from - lo : hi - from;
    if (travel <= 0) return static_cast<float>(delta);
    const float remaining = delta < 0 ? pos : last - pos;
    return delta * std::max(1.0f, remaining / (travel * g_cfg.mouse_sens));
}

void phone_button(int button, bool pressed, int32_t x, int32_t y) {
    auto& held = button ? g_cur_rmb : g_cur_lmb;
    if (held.exchange(pressed, std::memory_order_relaxed) == pressed) return;
    push_input_event(pressed ? VP_EVT_MOUSE_DOWN : VP_EVT_MOUSE_UP, x, y, button);
}

void poll_phone_buttons(HWND hwnd, int32_t x, int32_t y) {
    // Some input capture layers pass movement through but consume button events.
    // Only poll while the game has focus and the phone pointer is enabled.
    if (GetForegroundWindow() != hwnd) {
        phone_button(0, false, -1, -1);
        phone_button(1, false, -1, -1);
        return;
    }
    const bool swapped = GetSystemMetrics(SM_SWAPBUTTON) != 0;
    phone_button(0, (GetAsyncKeyState(swapped ? VK_RBUTTON : VK_LBUTTON) & 0x8000) != 0, x, y);
    phone_button(1, (GetAsyncKeyState(swapped ? VK_LBUTTON : VK_RBUTTON) & 0x8000) != 0, x, y);
}

LRESULT CALLBACK phone_wndproc_hook(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    bool active = g_app_active.load(std::memory_order_relaxed);
    bool mouse_on = active && g_mouse_mode.load(std::memory_order_relaxed);

    // Middle mouse button toggles Mouse Mode anytime TikTok / YouTube is open on the phone!
    if (active && msg == WM_MBUTTONDOWN) {
        g_pending_action.store(ACT_TOGGLE_MOUSE);
        return 0;
    }
    if (active && msg == WM_MBUTTONUP) {
        return 0;
    }
    // Mouse wheel scrolls videos directly even when Mouse Mode is off (swallowed so GTA VI doesn't open weapon wheel)
    if (active && !mouse_on && msg == WM_MOUSEWHEEL) {
        int16_t wd = GET_WHEEL_DELTA_WPARAM(wp);
        uint64_t now = GetTickCount64();
        if (wd != 0 && (now - g_last_wheel_nav_ms.load(std::memory_order_relaxed)) >= 180ULL) {
            g_last_wheel_nav_ms.store(now, std::memory_order_relaxed);
            g_pending_action.store(wd < 0 ? ACT_NEXT : ACT_PREV);
        }
        return 0;
    }

    if (mouse_on) {
        int32_t cx = static_cast<int32_t>(g_cur_fx.load(std::memory_order_relaxed));
        int32_t cy = static_cast<int32_t>(g_cur_fy.load(std::memory_order_relaxed));

        switch (msg) {
            case WM_TIMER:
                if (wp == kPhoneButtonTimer) {
                    poll_phone_buttons(hwnd, cx, cy);
                    return 0;
                }
                break;
            case WM_INPUT: {
                UINT sz = 0;
                GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, nullptr, &sz, sizeof(RAWINPUTHEADER));
                if (sz > 0 && sz <= 128) {
                    uint8_t buf[128] = {};
                    if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, buf, &sz, sizeof(RAWINPUTHEADER)) == sz) {
                        const auto* raw = reinterpret_cast<const RAWINPUT*>(buf);
                        if (raw->header.dwType == RIM_TYPEMOUSE) {
                            if ((raw->data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE) == 0 &&
                                (raw->data.mouse.lLastX != 0 || raw->data.mouse.lLastY != 0)) {
                                g_last_raw_mouse_ms.store(GetTickCount64(), std::memory_order_relaxed);
                                move_virtual_cursor_by(
                                    static_cast<float>(raw->data.mouse.lLastX),
                                    static_cast<float>(raw->data.mouse.lLastY));
                            }
                            // Some games register raw mice without legacy WM_LBUTTON messages.
                            const USHORT flags = raw->data.mouse.usButtonFlags;
                            if (flags & (RI_MOUSE_LEFT_BUTTON_DOWN | RI_MOUSE_LEFT_BUTTON_UP |
                                         RI_MOUSE_RIGHT_BUTTON_DOWN | RI_MOUSE_RIGHT_BUTTON_UP)) {
                                cx = static_cast<int32_t>(g_cur_fx.load());
                                cy = static_cast<int32_t>(g_cur_fy.load());
                                const int left = GetSystemMetrics(SM_SWAPBUTTON) ? 1 : 0;
                                if (flags & RI_MOUSE_LEFT_BUTTON_DOWN) phone_button(left, true, cx, cy);
                                if (flags & RI_MOUSE_LEFT_BUTTON_UP) phone_button(left, false, cx, cy);
                                if (flags & RI_MOUSE_RIGHT_BUTTON_DOWN) phone_button(1-left, true, cx, cy);
                                if (flags & RI_MOUSE_RIGHT_BUTTON_UP) phone_button(1-left, false, cx, cy);
                            }
                            return DefWindowProcW(hwnd, msg, wp, lp);
                        }
                    }
                }
                break;
            }
            case WM_MOUSEMOVE: {
                int mx = static_cast<int16_t>(LOWORD(lp));
                int my = static_cast<int16_t>(HIWORD(lp));
                uint64_t now = GetTickCount64();
                if (g_wnd_have_last_m && (now - g_last_raw_mouse_ms.load(std::memory_order_relaxed)) > 50ULL &&
                    (mx != g_wnd_last_mx || my != g_wnd_last_my)) {
                    RECT clip{}, client{}, bounds{};
                    POINT origin{};
                    if (GetClipCursor(&clip) && GetClientRect(hwnd, &client) && ClientToScreen(hwnd, &origin)) {
                        OffsetRect(&clip, -origin.x, -origin.y);
                        IntersectRect(&bounds, &clip, &client);
                    }
                    move_virtual_cursor_by(
                        phone_mouse_delta(g_wnd_last_mx, mx, bounds.left, bounds.right - 1, g_cur_fx.load(), VP_FRAME_W - 1),
                        phone_mouse_delta(g_wnd_last_my, my, bounds.top, bounds.bottom - 1, g_cur_fy.load(), VP_FRAME_H - 1));
                }
                g_wnd_last_mx = mx;
                g_wnd_last_my = my;
                g_wnd_have_last_m = true;
                return 0;
            }
            case WM_LBUTTONDOWN:
            case WM_LBUTTONDBLCLK:
                phone_button(0, true, cx, cy);
                return 0;
            case WM_LBUTTONUP:
                phone_button(0, false, cx, cy);
                return 0;
            case WM_RBUTTONDOWN:
            case WM_RBUTTONDBLCLK:
                phone_button(1, true, cx, cy);
                return 0;
            case WM_RBUTTONUP:
                phone_button(1, false, cx, cy);
                return 0;
            case WM_MOUSEWHEEL: {
                int16_t wd = GET_WHEEL_DELTA_WPARAM(wp);
                push_input_event(VP_EVT_MOUSE_WHEEL, cx, cy, -static_cast<int32_t>(wd));
                return 0;
            }
            case WM_CHAR: {
                uint32_t ch = static_cast<uint32_t>(wp);
                if (ch >= 0x20 && ch != 0x7F) {
                    push_input_event(VP_EVT_KEY_CHAR, 0, 0, static_cast<int32_t>(ch));
                }
                return 0;
            }
            case WM_KEYDOWN:
            case WM_SYSKEYDOWN: {
                int vk = static_cast<int>(wp);
                if (vk == g_cfg.mouse_vk || vk == VK_ESCAPE) {
                    g_pending_action.store(ACT_TOGGLE_MOUSE);
                    return 0;
                }
                if (vk == g_cfg.toggle_vk) {
                    g_pending_action.store(ACT_TOGGLE_QUICK);
                    return 0;
                }
                if (vk == g_cfg.login_vk) {
                    g_pending_action.store(ACT_TOGGLE_LOGIN);
                    return 0;
                }
                if (vk == VK_BACK || vk == VK_RETURN || vk == VK_DELETE ||
                    vk == VK_LEFT || vk == VK_RIGHT || vk == VK_UP || vk == VK_DOWN) {
                    if (vk != VK_RETURN || !(lp & (1LL << 30)))
                        push_input_event(VP_EVT_KEY_VK, cx, cy, vk);
                }
                // Swallow all keys while typing/clicking in Mouse Mode so Jason doesn't move/punch!
                return 0;
            }
            case WM_KEYUP:
            case WM_SYSKEYUP:
                return 0;
            default:
                break;
        }
    }

    if (g_orig_wndproc) {
        return g_wndproc_unicode
            ? CallWindowProcW(g_orig_wndproc, hwnd, msg, wp, lp)
            : CallWindowProcA(g_orig_wndproc, hwnd, msg, wp, lp);
    }
    return g_wndproc_unicode ? DefWindowProcW(hwnd, msg, wp, lp) : DefWindowProcA(hwnd, msg, wp, lp);
}

struct FindHostWndCtx {
    DWORD pid = 0;
    HWND  best = nullptr;
    LONG  best_area = 0;
};

BOOL CALLBACK enum_host_wnd_cb(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<FindHostWndCtx*>(lp);
    if (!IsWindowVisible(hwnd)) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != ctx->pid) return TRUE;
    RECT rc{};
    if (!GetClientRect(hwnd, &rc)) return TRUE;
    LONG area = (rc.right - rc.left) * (rc.bottom - rc.top);
    if (area > ctx->best_area) {
        ctx->best_area = area;
        ctx->best = hwnd;
    }
    return TRUE;
}

HWND find_game_window() {
    HWND fg = GetForegroundWindow();
    if (fg) {
        DWORD pid = 0;
        GetWindowThreadProcessId(fg, &pid);
        if (pid == GetCurrentProcessId()) return fg;
    }
    FindHostWndCtx ctx{};
    ctx.pid = GetCurrentProcessId();
    EnumWindows(enum_host_wnd_cb, reinterpret_cast<LPARAM>(&ctx));
    return ctx.best;
}

void install_phone_wndproc() {
    if (g_game_hwnd) return;
    HWND hwnd = find_game_window();
    if (!hwnd) return;
    g_game_hwnd = hwnd;
    g_wndproc_unicode = (IsWindowUnicode(hwnd) != FALSE);
    LONG_PTR prev = g_wndproc_unicode
        ? SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(phone_wndproc_hook))
        : SetWindowLongPtrA(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(phone_wndproc_hook));
    if (prev && reinterpret_cast<WNDPROC>(prev) != phone_wndproc_hook) {
        g_orig_wndproc = reinterpret_cast<WNDPROC>(prev);
    }
}

void remove_phone_wndproc() {
    if (!g_game_hwnd || !g_orig_wndproc) {
        g_game_hwnd = nullptr;
        g_orig_wndproc = nullptr;
        return;
    }
    if (IsWindow(g_game_hwnd)) {
        LONG_PTR cur = g_wndproc_unicode
            ? GetWindowLongPtrW(g_game_hwnd, GWLP_WNDPROC)
            : GetWindowLongPtrA(g_game_hwnd, GWLP_WNDPROC);
        if (cur == reinterpret_cast<LONG_PTR>(phone_wndproc_hook)) {
            if (g_wndproc_unicode) SetWindowLongPtrW(g_game_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_orig_wndproc));
            else                   SetWindowLongPtrA(g_game_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_orig_wndproc));
        }
    }
    g_game_hwnd = nullptr;
    g_orig_wndproc = nullptr;
}

// ---------------------------------------------------------------------------
// Crisp 14x20 3D-Phone Pointer Cursor Compositor (drawn directly on 360x640 RGBA!)
// ---------------------------------------------------------------------------
static void composite_cursor_rgba(uint8_t* rgba, int cx, int cy, bool pressed) {
    // Classic high-contrast pointer bitmap: '#' = black border, '@' = white fill, '.' = transparent
    static const char* kArrow[18] = {
        "#.............",
        "##............",
        "#@#...........",
        "#@@#..........",
        "#@@@#.........",
        "#@@@@#........",
        "#@@@@@#.......",
        "#@@@@@@#......",
        "#@@@@@@@#.....",
        "#@@@@@@@@#....",
        "#@@@@@@@@@#...",
        "#@@@@@@#####..",
        "#@@@#@@#......",
        "#@@#.#@@#.....",
        "#@#..#@@#.....",
        "##....#@@#....",
        "#.....#@@#....",
        ".......##.....",
    };

    // Subtle press ripple ring when left mouse button is held
    if (pressed) {
        for (int dy = -6; dy <= 6; ++dy) {
            for (int dx = -6; dx <= 6; ++dx) {
                int px = cx + dx, py = cy + dy;
                if (px < 0 || py < 0 || px >= static_cast<int>(VP_FRAME_W) || py >= static_cast<int>(VP_FRAME_H)) continue;
                int d2 = dx * dx + dy * dy;
                if (d2 >= 18 && d2 <= 36) {
                    uint8_t* p = &rgba[(py * VP_FRAME_W + px) * 4];
                    blend_over(p, 0.15f, 0.95f, 0.93f, 0.78f);
                }
            }
        }
    }

    for (int row = 0; row < 18; ++row) {
        int py = cy + row;
        if (py < 0 || py >= static_cast<int>(VP_FRAME_H)) continue;
        const char* line = kArrow[row];
        for (int col = 0; col < 14; ++col) {
            char c = line[col];
            if (c == '.') continue;
            int px = cx + col;
            if (px < 0 || px >= static_cast<int>(VP_FRAME_W)) continue;
            uint8_t* p = &rgba[(py * VP_FRAME_W + px) * 4];
            if (c == '#') {
                p[0] = 12; p[1] = 12; p[2] = 16; p[3] = 255;
            } else {
                p[0] = pressed ? 38 : 255;
                p[1] = pressed ? 244 : 255;
                p[2] = pressed ? 238 : 255;
                p[3] = 255;
            }
        }
    }
}

// ---------------------------------------------------------------------------
// GameUI bridge acquisition & phone app registration
// ---------------------------------------------------------------------------
template <typename FieldPtr>
bool gameui_has(size_t field_offset, size_t field_size, FieldPtr ptr) {
    return g_gameui_ready && g_gameui.ctx != nullptr &&
           g_gameui.size >= (field_offset + field_size) && ptr != nullptr;
}

#define GAMEUI_HAS(field) gameui_has(offsetof(vise_gameui_api_v1, field), sizeof(g_gameui.field), g_gameui.field)

bool try_acquire_gameui() {
    if (g_gameui_ready) return true;
    HMODULE core = GetModuleHandleA("vise_core.dll");
    if (!core) return false;

    using GetGameUiFn = int32_t (VISE_CALL*)(vise_gameui_api_v1*, uint32_t);
    auto fn = reinterpret_cast<GetGameUiFn>(GetProcAddress(core, "vise_core_get_gameui_api"));
    if (!fn) return false;

    vise_gameui_api_v1 tmp{};
    if (!fn(&tmp, sizeof(tmp))) return false;
    if (tmp.size < offsetof(vise_gameui_api_v1, phone_app_add) + sizeof(void*) || !tmp.available)
        return false;

    g_gameui = tmp;
    g_gameui_ready = true;
    log_info("VicePhone: acquired VISE GameUI bridge (phone ready)");
    return true;
}

void release_picture_key(uint64_t key) {
    if (key == 0 || !GAMEUI_HAS(picture_release)) return;
    if (g_gameui.picture_release(g_gameui.ctx, key) != VISE_OK) {
        g_unreleased_keys.push_back(key);
    }
}

void retry_picture_releases() {
    if (g_unreleased_keys.empty() || !GAMEUI_HAS(picture_release)) return;
    std::vector<uint64_t> still;
    still.reserve(g_unreleased_keys.size());
    for (uint64_t k : g_unreleased_keys) {
        if (g_gameui.picture_release(g_gameui.ctx, k) != VISE_OK) {
            still.push_back(k);
        }
    }
    g_unreleased_keys.swap(still);
}

void drop_all_rt_frames() {
    for (const auto& f : g_frame_ring) {
        release_picture_key(f.key);
    }
    g_frame_ring.clear();
    if (g_splash_key != 0) {
        release_picture_key(g_splash_key);
        g_splash_key = 0;
        g_splash_hash = 0;
        g_splash_svc = VP_SERVICE_NONE;
    }
}

void try_register_phone_apps(double dt) {
    if (g_apps_registered) return;
    if (!try_acquire_gameui()) return;

    g_reg_retry_timer -= dt;
    if (g_reg_retry_timer > 0.0) return;
    g_reg_retry_timer = 3.0;

    if (!GAMEUI_HAS(picture_rgba) || !GAMEUI_HAS(phone_app_add)) return;

    if (g_tiktok_icon_key == 0) {
        auto px = make_tiktok_icon(128);
        uint64_t key = 0;
        if (g_gameui.picture_rgba(g_gameui.ctx, "vice_phone_tiktok_icon", 128, 128, px.data(), px.size(), &key) == VISE_OK && key != 0) {
            g_tiktok_icon_key = key;
        }
    }
    if (g_youtube_icon_key == 0) {
        auto px = make_youtube_icon(128);
        uint64_t key = 0;
        if (g_gameui.picture_rgba(g_gameui.ctx, "vice_phone_youtube_icon", 128, 128, px.data(), px.size(), &key) == VISE_OK && key != 0) {
            g_youtube_icon_key = key;
        }
    }

    if (g_tiktok_icon_key != 0 && g_tiktok_app_id == 0) {
        uint32_t id = 0;
        auto st = g_gameui.phone_app_add(g_gameui.ctx, "vice_tiktok", "TikTok", g_tiktok_icon_key, &id);
        if ((st == VISE_OK || st == VISE_ERR_UNAVAILABLE) && id != 0) {
            g_tiktok_app_id = id;
            log_info("VicePhone: registered TikTok icon on Jason's phone");
        }
    }
    if (g_youtube_icon_key != 0 && g_youtube_app_id == 0) {
        uint32_t id = 0;
        auto st = g_gameui.phone_app_add(g_gameui.ctx, "vice_youtube", "YouTube", g_youtube_icon_key, &id);
        if ((st == VISE_OK || st == VISE_ERR_UNAVAILABLE) && id != 0) {
            g_youtube_app_id = id;
            log_info("VicePhone: registered YouTube icon on Jason's phone");
        }
    }

    if (g_tiktok_app_id != 0 && g_youtube_app_id != 0) {
        g_apps_registered = true;
    }
}

// ---------------------------------------------------------------------------
// Native 3D Phone Handset RenderTarget Swap (exact verified phone-kit sequence!)
// ---------------------------------------------------------------------------
vise::NativeHandle find_handset_entity(vise::game::NativeInvoker inv) {
    auto ped_opt = inv.try_call<vise::NativeHandle>(vise::natives::PLAYER::PLAYER_PED_ID);
    if (!ped_opt.has_value() || !ped_opt->valid()) return {};
    vise::NativeHandle ped = *ped_opt;

    auto model_opt = inv.try_call<uint32_t>(vise::natives::MOBILE::_GET_MOBILE_PHONE_MODEL_FOR_PED, ped);
    if (!model_opt.has_value() || *model_opt == 0u) return {};
    uint32_t phone_model = *model_opt;

    const uint64_t hand_natives[2] = {
        vise::natives::ENTITY::_GET_ENTITY_ATTACHED_TO_PED_RIGHT_HAND,
        vise::natives::ENTITY::_GET_ENTITY_ATTACHED_TO_PED_LEFT_HAND,
    };
    for (uint64_t nat : hand_natives) {
        auto ent_opt = inv.try_call<vise::NativeHandle>(nat, ped);
        if (!ent_opt.has_value() || !ent_opt->valid()) continue;
        auto em_opt = inv.try_call<uint32_t>(vise::natives::ENTITY::GET_ENTITY_MODEL, *ent_opt);
        if (em_opt.has_value() && *em_opt == phone_model) {
            return *ent_opt;
        }
    }
    return {};
}

int32_t get_entity_screen_rt(vise::game::NativeInvoker inv, vise::NativeHandle e) {
    auto r = inv.try_call<int32_t>(vise::natives::HUD::_GET_ENTITY_RENDER_TARGET_ID, e, static_cast<int32_t>(0));
    return r.has_value() ? *r : -1;
}

void set_entity_screen_rt(vise::game::NativeInvoker inv, vise::NativeHandle e, int32_t rt_id) {
    (void)inv.try_call<int32_t>(vise::natives::GRAPHICS::_UPDATE_RENDER_TARGET_ON_ENTITY, e, static_cast<int32_t>(0), rt_id);
}

// Returns true when the phone's original screen is restored, settled, and our RT deallocated.
bool give_back_handset_rt() {
    if (g_rt.id <= 0) {
        g_rt_on_handset.store(false);
        return true;
    }
    if (!g_host.has_natives()) {
        g_rt = {};
        g_rt_on_handset.store(false);
        return true;
    }

    vise::game::NativeInvoker inv(g_host);
    if (g_rt.attached && g_rt.entity.valid() && vise::game::Entity(inv, g_rt.entity).exists()) {
        int32_t now_rt = get_entity_screen_rt(inv, g_rt.entity);
        if (!g_rt.restoring && (now_rt == g_rt.id || now_rt == g_rt.original || now_rt <= 0)) {
            set_entity_screen_rt(inv, g_rt.entity, g_rt.original);
            g_rt.restoring = true;
            now_rt = get_entity_screen_rt(inv, g_rt.entity);
        }
        if (g_rt.restoring && now_rt != g_rt.original) {
            return false;
        }
    }

    g_rt_on_handset.store(false);
    uint64_t now_ms = GetTickCount64();
    if (g_rt.settle_at == 0) {
        g_rt.settle_at = now_ms + kSettleMs;
        return false;
    }
    if (now_ms < g_rt.settle_at) {
        return false;
    }

    inv.invoke_void(vise::natives::GRAPHICS::_DEALLOCATE_RENDER_TARGET, g_rt.id);
    log_info("VicePhone: restored original 3D phone display and deallocated RenderTarget");
    g_rt = {};
    return true;
}

void upload_latest_shm_frame_to_txd(uint32_t svc) {
    if (!GAMEUI_HAS(picture_rgba)) return;
    auto* hdr = shm_header();
    if (!hdr) return;

    bool host_err = (hdr->host_state == VP_STATE_ERROR);
    uint32_t seq = hdr->frame_seq;
    uint32_t fsvc = hdr->frame_service;
    bool new_shm_frame = !host_err && seq != 0 && seq != g_last_rt_seq &&
                         (fsvc == svc || fsvc == VP_SERVICE_NONE);

    bool mouse_on = g_mouse_mode.load(std::memory_order_relaxed);
    const uint8_t* live_pixels = shm_active_pixels();

    if (new_shm_frame && live_pixels) {
        g_last_rt_seq = seq;
        g_has_base_frame = true;
        g_base_frame_svc = fsvc;
        g_base_frame_valid = false; // lazy copy only if Mouse Mode needs cursor compositing
    }

    if (!g_has_base_frame || (g_base_frame_svc != svc && g_base_frame_svc != VP_SERVICE_NONE) || host_err) {
        return;
    }

    int cx = static_cast<int>(g_cur_fx.load(std::memory_order_relaxed));
    int cy = static_cast<int>(g_cur_fy.load(std::memory_order_relaxed));
    bool lmb = g_cur_lmb.load(std::memory_order_relaxed) || g_cur_rmb.load(std::memory_order_relaxed);

    bool cursor_changed = (mouse_on != g_last_drawn_mouse) ||
                          (mouse_on && (cx != g_last_drawn_cx || cy != g_last_drawn_cy || lmb != g_last_drawn_lmb));

    if (!new_shm_frame && !cursor_changed) {
        return;
    }

    const uint8_t* upload_ptr = live_pixels;
    if (mouse_on) {
        if (!g_base_frame_valid && live_pixels) {
            if (g_base_frame.size() != VP_FRAME_BYTES) g_base_frame.resize(VP_FRAME_BYTES);
            std::memcpy(g_base_frame.data(), live_pixels, VP_FRAME_BYTES);
            g_base_frame_valid = true;
        }
        if (!g_base_frame_valid) return;
        if (g_comp_frame.size() != VP_FRAME_BYTES) g_comp_frame.resize(VP_FRAME_BYTES);
        std::memcpy(g_comp_frame.data(), g_base_frame.data(), VP_FRAME_BYTES);
        composite_cursor_rgba(g_comp_frame.data(), cx, cy, lmb);
        upload_ptr = g_comp_frame.data();
    } else if (!upload_ptr) {
        return;
    }

    char name[40];
    std::snprintf(name, sizeof(name), "vp_f_%u", ++g_upload_counter);
    uint64_t key = 0;
    if (g_gameui.picture_rgba(g_gameui.ctx, name, VP_FRAME_W, VP_FRAME_H, upload_ptr, VP_FRAME_BYTES, &key) == VISE_OK && key != 0) {
        g_last_drawn_mouse = mouse_on;
        g_last_drawn_cx = cx;
        g_last_drawn_cy = cy;
        g_last_drawn_lmb = lmb;
        bool dup = false;
        for (const auto& f : g_frame_ring) {
            if (f.key == key) { dup = true; break; }
        }
        if (!dup) {
            g_frame_ring.push_back({ key, vise::game::joaat32(name), g_upload_counter, svc });
            while (g_frame_ring.size() > kKeepFrames + 1) {
                release_picture_key(g_frame_ring.front().key);
                g_frame_ring.pop_front();
            }
        }
    }
}

void ensure_splash_texture(uint32_t svc) {
    if (!GAMEUI_HAS(picture_rgba)) return;
    if (g_splash_key != 0 && g_splash_svc == svc) return;
    if (g_splash_key != 0) {
        release_picture_key(g_splash_key);
        g_splash_key = 0;
    }
    auto px = make_splash_screen(svc);
    char name[40];
    std::snprintf(name, sizeof(name), "vp_splash_%u", ++g_splash_counter);
    uint64_t key = 0;
    if (g_gameui.picture_rgba(g_gameui.ctx, name, 180, 320, px.data(), px.size(), &key) == VISE_OK && key != 0) {
        g_splash_key = key;
        g_splash_hash = vise::game::joaat32(name);
        g_splash_svc = svc;
    }
}

void close_app(const char* reason);

// Runs EVERY script tick while g_app_active is true: renders directly onto Jason's 3D smartphone display!
void render_on_3d_handset() {
    if (!g_host.has_natives()) return;
    vise::game::NativeInvoker inv(g_host);

    vise::NativeHandle e = find_handset_entity(inv);
    if (!e.valid()) {
        // When opened via F9 without phone in hand, let 2D HUD fallback handle it;
        // when opened from the phone grid, allow 1.5s for hand animation before closing.
        if (g_rt.id > 0) {
            close_app("phone left hand");
        } else if (g_opened_from_phone.load() && (GetTickCount64() - g_opened_tick_ms.load()) > 1500) {
            close_app("phone not in hand");
        }
        return;
    }
    if (g_rt.entity.valid() && !vise::game::handles_equal(g_rt.entity, e)) {
        close_app("phone entity changed");
        return;
    }

    // 1. Allocate native RAGE9 RenderTarget (690x1206 RGBA8)
    if (g_rt.id <= 0) {
        auto id_opt = inv.try_call<int32_t>(
            vise::natives::GRAPHICS::_ALLOCATE_RENDER_TARGET,
            kPhoneRtW, kPhoneRtH, kPhoneRtFormat, false);
        if (!id_opt.has_value() || *id_opt <= 0) {
            log_warn("VicePhone: _ALLOCATE_RENDER_TARGET failed; falling back to overlay");
            return;
        }
        g_rt.id = *id_opt;
        g_rt.entity = e;
        g_rt.draws = 0;
        g_rt.attached = false;
        g_rt.confirmed = false;
        g_rt.restoring = false;
        g_rt.settle_at = 0;
        char msg[128];
        std::snprintf(msg, sizeof(msg), "VicePhone: Allocated 3D phone RenderTarget rt_id=%d (%dx%d)",
                      g_rt.id, kPhoneRtW, kPhoneRtH);
        log_info(msg);
    }

    // 2. After kWarmDraws warmup frames, swap our RenderTarget onto Jason's 3D phone entity!
    if (g_rt.draws >= kWarmDraws) {
        if (!g_rt.attached) {
            int32_t orig = get_entity_screen_rt(inv, e);
            if (orig <= 0 || orig == g_rt.id) {
                char msg[128];
                std::snprintf(msg, sizeof(msg), "VicePhone: Phone screen RT unavailable (orig=%d)", orig);
                log_warn(msg);
                close_app("no phone screen rt");
                return;
            }
            g_rt.original = orig;
            g_rt.attached = true;
            set_entity_screen_rt(inv, e, g_rt.id);
            g_rt_on_handset.store(true);
            char msg[160];
            std::snprintf(msg, sizeof(msg), "VicePhone: Swapped 3D phone screen RT! orig=%d -> live=%d", orig, g_rt.id);
            log_info(msg);
        } else {
            int32_t cur = get_entity_screen_rt(inv, e);
            if (cur == g_rt.id) {
                g_rt.confirmed = true;
            } else if (g_rt.confirmed) {
                close_app("game reclaimed phone screen");
                return;
            }
        }
    }

    // 3. Upload newest WebView2 frame from SHM into TxdStore (zero disk I/O!)
    uint32_t svc = g_active_service.load();
    upload_latest_shm_frame_to_txd(svc);

    uint64_t draw_key = 0;
    uint32_t draw_hash = 0;
    auto* hdr = shm_header();
    bool host_err = hdr && hdr->host_state == VP_STATE_ERROR;
    if (!host_err && !g_frame_ring.empty() &&
        (g_frame_ring.back().svc == svc || g_frame_ring.back().svc == VP_SERVICE_NONE)) {
        draw_key = g_frame_ring.back().key;
        draw_hash = g_frame_ring.back().name_hash;
    } else {
        ensure_splash_texture(svc);
        draw_key = g_splash_key;
        draw_hash = g_splash_hash;
    }

    // 4. Draw full-bleed onto the 3D phone's RenderTarget!
    auto def_opt = inv.try_call<int32_t>(vise::natives::HUD::GET_DEFAULT_SCRIPT_RENDERTARGET_RENDER_ID);
    int32_t default_rt = def_opt.has_value() ? *def_opt : 1;

    inv.invoke_void(kHashSetScriptGfxDrawOrder, static_cast<int32_t>(4));
    inv.invoke_void(vise::natives::HUD::SET_TEXT_RENDER_ID, g_rt.id);
    if (draw_key != 0 && draw_hash != 0) {
        inv.invoke_void(kHashDrawScriptSpriteWithUv,
                        draw_key, draw_hash,
                        0.5f, 0.5f, 1.0f, 1.0f,
                        0.0f,
                        static_cast<int32_t>(255), static_cast<int32_t>(255),
                        static_cast<int32_t>(255), static_cast<int32_t>(255),
                        0.0f, 0.0f, 1.0f, 1.0f);
    }
    inv.invoke_void(vise::natives::HUD::SET_TEXT_RENDER_ID, default_rt);
    g_rt.draws++;
}

// ---------------------------------------------------------------------------
// Gamepad snapshot & control blocking
// ---------------------------------------------------------------------------
void init_xinput() {
    if (g_xinput_get_state) return;
    const char* candidates[] = { "xinput1_4_orig.dll", "xinput1_4.dll", "xinput9_1_0.dll" };
    for (const char* name : candidates) {
        HMODULE mod = GetModuleHandleA(name);
        if (!mod) mod = LoadLibraryA(name);
        if (mod) {
            auto fn = reinterpret_cast<XInputGetStateFn>(GetProcAddress(mod, "XInputGetState"));
            if (fn) {
                g_xinput_get_state = fn;
                return;
            }
        }
    }
}

void snapshot_gamepad_buttons() {
    init_xinput();
    if (!g_xinput_get_state) {
        g_prev_pad_buttons = 0;
        return;
    }
    VP_XINPUT_STATE st{};
    if (g_xinput_get_state(0, &st) == 0) {
        g_prev_pad_buttons = st.Gamepad.wButtons;
    }
}

void disable_phone_controls() {
    if (!g_host.has_natives()) return;
    vise::game::NativeInvoker inv(g_host);
    for (uint32_t ctrl_hash : kBlockedControls) {
        inv.invoke_void(kHashDisableControlAction, static_cast<int32_t>(0), ctrl_hash, false);
    }
}

// ---------------------------------------------------------------------------
// App open / close / overlay ownership
// ---------------------------------------------------------------------------
uint32_t service_to_open_cmd(uint32_t svc) {
    if (svc == VP_SERVICE_TIKTOK) return VP_CMD_OPEN_TIKTOK;
    if (svc == VP_SERVICE_YOUTUBE) return VP_CMD_OPEN_YOUTUBE;
    return VP_CMD_OPEN_SHORTS;
}

const char* service_label(uint32_t svc) {
    if (svc == VP_SERVICE_TIKTOK) return "TikTok";
    if (svc == VP_SERVICE_YOUTUBE) return "YouTube";
    return "YouTube Shorts";
}

void open_service(uint32_t svc, bool from_phone) {
    if (!ensure_shm()) return;

    // Write persistent desired state FIRST so playback keys/wheel during startup can NEVER overwrite Open!
    if (auto* hdr = shm_header()) {
        hdr->desired_service = svc;
        hdr->desired_active = 1;
        MemoryBarrier();
    }
    send_cmd(service_to_open_cmd(svc));
    ensure_host_running_async();

    if (!g_wgc_thread) {
        g_wgc_thread = CreateThread(nullptr, 0, wgc_capture_thread_proc, nullptr, 0, nullptr);
    }

    bool switching = g_app_active.load() && (g_active_service.load() != svc);
    g_active_service.store(svc);
    g_app_active.store(true);
    g_closing_rt = false;
    g_opened_from_phone.store(from_phone);
    g_opened_tick_ms.store(GetTickCount64());
    g_pending_action.store(ACT_NONE);
    if (switching) {
        g_last_rt_seq = 0;
        g_has_base_frame = false;
        g_base_frame_valid = false;
    }
    install_phone_wndproc();
    snapshot_gamepad_buttons();

    if (from_phone && GAMEUI_HAS(phone_overlay_set)) {
        uint32_t token = (svc == VP_SERVICE_TIKTOK) ? g_tiktok_app_id : g_youtube_app_id;
        if (token == 0) token = 0x5650484Eu;
        if (g_overlay_token != 0 && g_overlay_token != token) {
            g_gameui.phone_overlay_set(g_gameui.ctx, g_overlay_token, 0, nullptr);
        }
        g_overlay_token = token;
        g_gameui.phone_overlay_set(g_gameui.ctx, g_overlay_token, 1, service_label(svc));
    }

    char msg[128];
    std::snprintf(msg, sizeof(msg), "VicePhone: opened %s (from_phone=%d)", service_label(svc), from_phone ? 1 : 0);
    log_info(msg);
}

void close_app(const char* reason) {
    if (!g_app_active.exchange(false)) return;
    set_mouse_mode(false);
    remove_phone_wndproc();
    g_zoom_mode.store(false);
    g_opened_from_phone.store(false);
    g_pending_action.store(ACT_NONE);
    g_has_base_frame = false;
    g_base_frame_valid = false;
    g_closing_rt = true;
    g_block_until_ms = GetTickCount64() + kBlockAfterMs;

    if (g_overlay_token != 0 && GAMEUI_HAS(phone_overlay_set)) {
        g_gameui.phone_overlay_set(g_gameui.ctx, g_overlay_token, 0, nullptr);
        g_overlay_token = 0;
    }

    if (g_shm_view) {
        if (auto* hdr = shm_header()) {
            hdr->desired_active = 0;
            hdr->wgc_active = 0;
            MemoryBarrier();
        }
        send_cmd(VP_CMD_SLEEP);
    }

    char msg[128];
    std::snprintf(msg, sizeof(msg), "VicePhone: closed (%s)", reason ? reason : "user");
    log_info(msg);
}

// ---------------------------------------------------------------------------
// Input handling (Keyboard + Gamepad)
// ---------------------------------------------------------------------------
void VISE_CALL on_key(void*, uint32_t vk, int32_t down, uint32_t /*modifiers*/) {
    if (!down) return;

    if (static_cast<int>(vk) == g_cfg.toggle_vk) {
        g_pending_action.store(ACT_TOGGLE_QUICK);
        return;
    }

    if (!g_app_active.load()) return;

    if (static_cast<int>(vk) == g_cfg.login_vk) {
        g_pending_action.store(ACT_TOGGLE_LOGIN);
        return;
    }

    if (static_cast<int>(vk) == g_cfg.mouse_vk) {
        g_pending_action.store(ACT_TOGGLE_MOUSE);
        return;
    }

    // When Mouse Mode is active, keyboard input is handled by phone_wndproc_hook (typing in search, etc.)
    if (g_mouse_mode.load()) {
        if (vk == VK_ESCAPE) {
            g_pending_action.store(ACT_TOGGLE_MOUSE);
        }
        return;
    }

    uint64_t since_open = GetTickCount64() - g_opened_tick_ms.load();
    if (since_open < 280 && vk != VK_ESCAPE && vk != VK_BACK) {
        return;
    }

    switch (vk) {
        case VK_DOWN:
        case VK_NEXT:
            g_pending_action.store(ACT_NEXT);
            break;
        case VK_UP:
        case VK_PRIOR:
            g_pending_action.store(ACT_PREV);
            break;
        case VK_LEFT:
            g_pending_action.store(ACT_GO_BACK);
            break;
        case VK_SPACE:
        case VK_RETURN:
            g_pending_action.store(ACT_TOGGLE_PLAY);
            break;
        case 'M':
            g_pending_action.store(ACT_TOGGLE_MUTE);
            break;
        case 'L':
            g_pending_action.store(ACT_LIKE);
            break;
        case VK_TAB:
            g_pending_action.store(ACT_CYCLE_SVC);
            break;
        case 'Y':
            g_pending_action.store(ACT_TOGGLE_YT_MODE);
            break;
        case 'Z':
        case VK_F8:
            g_pending_action.store(ACT_TOGGLE_ZOOM);
            break;
        case 'H':
            g_pending_action.store(ACT_TOGGLE_HINTS);
            break;
        case 'R':
            g_pending_action.store(ACT_RELOAD);
            break;
        case VK_BACK:
        case VK_ESCAPE:
            g_pending_action.store(ACT_CLOSE);
            break;
        default:
            break;
    }
}

void poll_gamepad() {
    if (!g_app_active.load()) {
        g_prev_pad_buttons = 0;
        return;
    }
    init_xinput();
    if (!g_xinput_get_state) return;

    VP_XINPUT_STATE st{};
    if (g_xinput_get_state(0, &st) != 0) return;

    uint16_t cur = st.Gamepad.wButtons;
    uint16_t pressed = static_cast<uint16_t>(cur & ~g_prev_pad_buttons);
    g_prev_pad_buttons = cur;

    if (GetTickCount64() - g_opened_tick_ms.load() < 280) return;

    constexpr uint16_t DPAD_UP    = 0x0001;
    constexpr uint16_t DPAD_DOWN  = 0x0002;
    constexpr uint16_t DPAD_LEFT  = 0x0004;
    constexpr uint16_t BTN_LB     = 0x0100;
    constexpr uint16_t BTN_RB     = 0x0200;
    constexpr uint16_t BTN_A      = 0x1000;
    constexpr uint16_t BTN_B      = 0x2000;
    constexpr uint16_t BTN_X      = 0x4000;
    constexpr uint16_t BTN_Y      = 0x8000;

    if (pressed & DPAD_DOWN)  send_cmd(VP_CMD_NEXT_VIDEO);
    if (pressed & DPAD_UP)    send_cmd(VP_CMD_PREV_VIDEO);
    if (pressed & DPAD_LEFT)  send_cmd(VP_CMD_GO_BACK);
    if (pressed & BTN_A)      send_cmd(VP_CMD_TOGGLE_PLAY);
    if (pressed & BTN_X)      send_cmd(VP_CMD_LIKE);
    if (pressed & BTN_Y)      send_cmd(VP_CMD_TOGGLE_MUTE);
    if (pressed & BTN_RB) {
        uint32_t cur_svc = g_active_service.load();
        uint32_t next_svc = (cur_svc == VP_SERVICE_TIKTOK) ? VP_SERVICE_SHORTS
                          : (cur_svc == VP_SERVICE_SHORTS) ? VP_SERVICE_YOUTUBE
                          : VP_SERVICE_TIKTOK;
        open_service(next_svc, g_opened_from_phone.load());
    }
    if (pressed & BTN_LB) {
        uint32_t cur_svc = g_active_service.load();
        uint32_t prev_svc = (cur_svc == VP_SERVICE_TIKTOK) ? VP_SERVICE_YOUTUBE
                          : (cur_svc == VP_SERVICE_YOUTUBE) ? VP_SERVICE_SHORTS
                          : VP_SERVICE_TIKTOK;
        open_service(prev_svc, g_opened_from_phone.load());
    }
    if (pressed & BTN_B) {
        close_app("gamepad B");
    }

    if (st.Gamepad.sThumbRY < -22000) {
        if (!g_pad_stick_down_latched) {
            g_pad_stick_down_latched = true;
            send_cmd(VP_CMD_NEXT_VIDEO);
        }
    } else if (st.Gamepad.sThumbRY > -12000) {
        g_pad_stick_down_latched = false;
    }

    if (st.Gamepad.sThumbRY > 22000) {
        if (!g_pad_stick_up_latched) {
            g_pad_stick_up_latched = true;
            send_cmd(VP_CMD_PREV_VIDEO);
        }
    } else if (st.Gamepad.sThumbRY < 12000) {
        g_pad_stick_up_latched = false;
    }
}

// ---------------------------------------------------------------------------
// Script Tick (runs on GTA VI script thread)
// ---------------------------------------------------------------------------
void VISE_CALL on_tick(void*, double dt_seconds) {
    if (g_shm_view) {
        shm_header()->plugin_heartbeat_ms = GetTickCount64();
    }

    retry_picture_releases();
    try_register_phone_apps(dt_seconds);

    // Pre-warm slim WebView2 host silently in the background ~4s after phone UI registers
    // so opening TikTok or YouTube later has 0ms cold-start delay!
    if (g_apps_registered && !g_prewarm_done && !g_app_active.load()) {
        g_prewarm_timer -= dt_seconds;
        if (g_prewarm_timer <= 0.0) {
            g_prewarm_done = true;
            ensure_host_running_async();
        }
    }

    // Always poll phone tiles so presses while closing aren't queued for later
    uint32_t polled_svc = VP_SERVICE_NONE;
    if (g_apps_registered && GAMEUI_HAS(phone_app_poll)) {
        uint32_t opened_id = 0;
        if (g_tiktok_app_id != 0 &&
            g_gameui.phone_app_poll(g_gameui.ctx, g_tiktok_app_id, &opened_id) == VISE_OK &&
            opened_id != 0) {
            polled_svc = VP_SERVICE_TIKTOK;
        }
        opened_id = 0;
        if (g_youtube_app_id != 0 &&
            g_gameui.phone_app_poll(g_gameui.ctx, g_youtube_app_id, &opened_id) == VISE_OK &&
            opened_id != 0) {
            polled_svc = g_cfg.youtube_start_shorts ? VP_SERVICE_SHORTS : VP_SERVICE_YOUTUBE;
        }
    }

    // Keep phone controls blocked briefly after close so B/Bksp doesn't also dismiss the phone
    if (g_closing_rt || GetTickCount64() < g_block_until_ms) {
        disable_phone_controls();
    }

    // Finish restoring the phone's stock RenderTarget before opening anything new
    if (g_closing_rt) {
        if (give_back_handset_rt()) {
            g_closing_rt = false;
            drop_all_rt_frames();
        }
        return;
    }

    // Open app when clicked on Jason's phone home grid
    if (polled_svc != VP_SERVICE_NONE) {
        open_service(polled_svc, true);
    }

    // Auto-close cleanly when player puts Jason's phone away
    if (g_app_active.load() && g_opened_from_phone.load() && GAMEUI_HAS(phone_is_open)) {
        uint64_t elapsed = GetTickCount64() - g_opened_tick_ms.load();
        if (elapsed > 600) {
            int32_t is_open = 1;
            if (g_gameui.phone_is_open(g_gameui.ctx, &is_open) == VISE_OK && is_open == 0) {
                close_app("phone put away");
                return;
            }
        }
    }

    // Process queued keyboard actions
    uint32_t act = g_pending_action.exchange(ACT_NONE);
    switch (act) {
        case ACT_TOGGLE_QUICK:
            if (g_app_active.load()) {
                close_app("toggle hotkey");
            } else {
                uint32_t svc = g_active_service.load();
                if (svc == VP_SERVICE_NONE) {
                    svc = g_cfg.youtube_start_shorts ? VP_SERVICE_SHORTS : VP_SERVICE_YOUTUBE;
                }
                int32_t phone_open = 0;
                if (GAMEUI_HAS(phone_is_open)) g_gameui.phone_is_open(g_gameui.ctx, &phone_open);
                open_service(svc, phone_open != 0);
            }
            break;
        case ACT_CLOSE:
            close_app("escape/backspace");
            break;
        case ACT_NEXT:
            send_cmd(VP_CMD_NEXT_VIDEO);
            break;
        case ACT_PREV:
            send_cmd(VP_CMD_PREV_VIDEO);
            break;
        case ACT_GO_BACK:
            send_cmd(VP_CMD_GO_BACK);
            break;
        case ACT_TOGGLE_PLAY:
            send_cmd(VP_CMD_TOGGLE_PLAY);
            break;
        case ACT_TOGGLE_MUTE:
            send_cmd(VP_CMD_TOGGLE_MUTE);
            break;
        case ACT_LIKE:
            send_cmd(VP_CMD_LIKE);
            break;
        case ACT_CYCLE_SVC: {
            uint32_t cur = g_active_service.load();
            uint32_t next_svc = (cur == VP_SERVICE_TIKTOK) ? VP_SERVICE_SHORTS
                              : (cur == VP_SERVICE_SHORTS) ? VP_SERVICE_YOUTUBE
                              : VP_SERVICE_TIKTOK;
            open_service(next_svc, g_opened_from_phone.load());
            break;
        }
        case ACT_TOGGLE_YT_MODE: {
            uint32_t cur = g_active_service.load();
            uint32_t next_svc = (cur == VP_SERVICE_SHORTS) ? VP_SERVICE_YOUTUBE : VP_SERVICE_SHORTS;
            open_service(next_svc, g_opened_from_phone.load());
            break;
        }
        case ACT_TOGGLE_ZOOM:
            g_zoom_mode.store(!g_zoom_mode.load());
            break;
        case ACT_TOGGLE_HINTS:
            g_show_hints.store(!g_show_hints.load());
            break;
        case ACT_RELOAD:
            send_cmd(VP_CMD_RELOAD);
            break;
        case ACT_TOGGLE_LOGIN:
            set_mouse_mode(false);
            send_cmd(VP_CMD_TOGGLE_LOGIN_WIN);
            break;
        case ACT_TOGGLE_MOUSE:
            set_mouse_mode(!g_mouse_mode.load());
            break;
        default:
            break;
    }

    if (g_app_active.load()) {
        if (g_mouse_mode.load()) {
            // Re-assert input capture every tick so other plugins can't un-capture mouse while clicking phone!
            set_mouse_capture_suppressed(true);
        }
        disable_phone_controls();
        poll_gamepad();
        render_on_3d_handset();
    }
}

// ---------------------------------------------------------------------------
// Minimal HUD:
//   - When rendering on Jason's 3D phone handset: ONLY a compact GTA-style hint/status pill
//     at the bottom-right (ZERO floating duplicate video box!).
//   - When Zoomed (Z) or opened via F9 with phone put away: draws sleek 2D DX12 phone canvas.
// ---------------------------------------------------------------------------
static bool draw_has_canvas(const vise_draw_api_v1* draw) {
    return draw &&
           draw->size >= offsetof(vise_draw_api_v1, destroy_canvas) + sizeof(void*) &&
           draw->create_canvas && draw->update_canvas && draw->draw_canvas && draw->destroy_canvas &&
           draw->push_clip_rect && draw->pop_clip_rect;
}

static bool draw_has_text_px(const vise_draw_api_v1* draw) {
    return draw &&
           draw->size >= offsetof(vise_draw_api_v1, measure_text_px) + sizeof(void*) &&
           draw->draw_text_px != nullptr;
}

static void draw_label(const vise_draw_api_v1* draw, float x, float y, std::string_view text,
                       float px_size, int32_t weight, float r, float g, float b, float a, int32_t align) {
    if (draw_has_text_px(draw)) {
        draw->draw_text_px(draw->ctx, x, y, vise::view(text), px_size, weight, r, g, b, a, align);
    } else if (draw->draw_text) {
        draw->draw_text(draw->ctx, x, y, vise::view(text), px_size / 16.0f, r, g, b, a, align);
    }
}

static void measure_label(const vise_draw_api_v1* draw, std::string_view text,
                          float px_size, int32_t weight, float& out_w, float& out_h) {
    out_w = static_cast<float>(text.size()) * px_size * 0.56f;
    out_h = px_size;
    if (draw_has_text_px(draw) && draw->measure_text_px) {
        draw->measure_text_px(draw->ctx, vise::view(text), px_size, weight, &out_w, &out_h);
    } else if (draw->measure_text) {
        draw->measure_text(draw->ctx, vise::view(text), px_size / 16.0f, &out_w, &out_h);
    }
}

// Draws a single crisp GTA VI-style rounded white keycap badge (dark text on bright white pill).
// Returns the left edge X of the drawn keycap.
static float draw_gta_keycap(const vise_draw_api_v1* draw, float right_x, float center_y,
                             float s, std::string_view key_text, bool accent) {
    float cap_h = std::round(25.0f * s);
    float rounding = std::round(4.5f * s);
    float font_px = std::round(14.5f * s);

    float tw = 0.0f, th = 0.0f;
    measure_label(draw, key_text, font_px, VISE_TEXT_WEIGHT_BOLD, tw, th);

    float pad_x = std::round(11.0f * s);
    float cap_w = std::max(cap_h, std::ceil(tw + pad_x));
    float x = std::floor(right_x - cap_w);
    float y = std::floor(center_y - cap_h * 0.5f);

    // GTA VI subtle drop shadow behind the keycap
    draw->draw_rect(draw->ctx, x + 1.5f * s, y + 2.0f * s, cap_w, cap_h,
                    0.0f, 0.0f, 0.0f, 0.62f, rounding);

    // Keycap body: crisp GTA white, or electric cyan highlight when Mouse Mode is active
    if (accent) {
        draw->draw_rect(draw->ctx, x, y, cap_w, cap_h,
                        0.18f, 0.95f, 0.92f, 0.98f, rounding);
    } else {
        draw->draw_rect(draw->ctx, x, y, cap_w, cap_h,
                        0.96f, 0.96f, 0.96f, 0.96f, rounding);
    }

    // Vertically & horizontally centered dark charcoal key glyph
    float text_y = std::floor(y + (cap_h - th) * 0.5f - 0.5f * s);
    draw_label(draw, x + cap_w * 0.5f, text_y, key_text, font_px, VISE_TEXT_WEIGHT_BOLD,
               0.06f, 0.06f, 0.09f, 1.0f, VISE_TEXT_ALIGN_CENTER);

    return x;
}

// Draws one GTA VI-style bottom-right instructional prompt row:
//   ALL-CAPS BOLD LABEL (with crisp dark drop shadow)   [KEY1] [KEY2]
static void draw_gta_prompt_row(const vise_draw_api_v1* draw, float right_x, float center_y,
                                float s, std::string_view label,
                                std::string_view key1, std::string_view key2 = {},
                                bool accent = false) {
    float left_edge = right_x;
    if (!key2.empty()) {
        left_edge = draw_gta_keycap(draw, left_edge, center_y, s, key2, accent);
        left_edge -= std::round(6.0f * s);
    }
    if (!key1.empty()) {
        left_edge = draw_gta_keycap(draw, left_edge, center_y, s, key1, accent);
    }

    float label_px = std::round(19.0f * s);
    float lw = 0.0f, lh = 0.0f;
    measure_label(draw, label, label_px, VISE_TEXT_WEIGHT_BOLD, lw, lh);

    float lx = std::floor(left_edge - 12.0f * s);
    float ly = std::floor(center_y - lh * 0.5f - 0.5f * s);

    // Crisp multi-tap black drop shadow matching GTA VI native prompts (no ugly grey box!)
    draw_label(draw, lx + 1.8f * s, ly + 1.8f * s, label, label_px, VISE_TEXT_WEIGHT_BOLD,
               0.0f, 0.0f, 0.0f, 0.85f, VISE_TEXT_ALIGN_RIGHT);
    draw_label(draw, lx - 0.6f * s, ly + 1.2f * s, label, label_px, VISE_TEXT_WEIGHT_BOLD,
               0.0f, 0.0f, 0.0f, 0.65f, VISE_TEXT_ALIGN_RIGHT);

    // Main crisp white (or soft cyan when accent) uppercase label
    if (accent) {
        draw_label(draw, lx, ly, label, label_px, VISE_TEXT_WEIGHT_BOLD,
                   0.78f, 1.0f, 0.99f, 0.99f, VISE_TEXT_ALIGN_RIGHT);
    } else {
        draw_label(draw, lx, ly, label, label_px, VISE_TEXT_WEIGHT_BOLD,
                   1.0f, 1.0f, 1.0f, 0.98f, VISE_TEXT_ALIGN_RIGHT);
    }
}

void VISE_CALL on_hud(void*, const vise_draw_api_v1* draw) {
    if (!draw || !draw->draw_rect) return;
    const bool has_canvas = draw_has_canvas(draw);

    if (g_canvas_needs_destroy.load()) {
        if (has_canvas && g_canvas_id != 0) {
            draw->destroy_canvas(draw->ctx, g_canvas_id);
            g_canvas_id = 0;
        }
        g_canvas_needs_destroy.store(false);
        return;
    }

    if (!g_app_active.load()) return;

    float vw = (draw->viewport_width > 0.0f) ? draw->viewport_width : 1920.0f;
    float vh = (draw->viewport_height > 0.0f) ? draw->viewport_height : 1080.0f;
    uint32_t svc = g_active_service.load();
    auto* hdr = shm_header();
    uint32_t hstate = hdr ? hdr->host_state : VP_STATE_STARTING;
    bool on_3d_phone = g_rt_on_handset.load();
    bool zoomed = g_zoom_mode.load();

    // Case 1: Video is playing DIRECTLY on Jason's 3D smartphone display!
    // Draw authentic GTA VI-style right-edge button prompts cleanly stacked above the game's
    // native bottom-right prompts (НАПОМИНАНИЯ [R] / ВЫБРАТЬ [Space] / ВЫХОД [Ctrl]).
    if (on_3d_phone && !zoomed) {
        float s = std::clamp(vh / 1080.0f, 0.65f, 2.5f);
        float right_x   = std::floor(vw * (1.0f - 0.024f));
        float row_pitch = vh * 0.0504f;
        float cy        = vh * 0.818f; // Exact 1-row step above GTA VI's "НАПОМИНАНИЯ [R]"

        bool mouse_on = g_mouse_mode.load();
        std::string mk = vk_short_name(g_cfg.mouse_vk);
        // Make key label uppercase for authentic GTA VI keycap aesthetics
        for (char& c : mk) {
            if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        }
        std::string mmb = is_ru() ? "СКМ" : "MMB";

        if (mouse_on) {
            draw_gta_prompt_row(draw, right_x, cy, s,
                                is_ru() ? "ВЫКЛ. МЫШЬ" : "EXIT MOUSE", mk, mmb, true);
            cy -= row_pitch;
            draw_gta_prompt_row(draw, right_x, cy, s,
                                is_ru() ? "КЛИК" : "CLICK", is_ru() ? "ЛКМ" : "LMB");
            cy -= row_pitch;
            draw_gta_prompt_row(draw, right_x, cy, s,
                                is_ru() ? "СКРОЛЛ" : "SCROLL", is_ru() ? "КОЛЕСО" : "WHEEL");
            cy -= row_pitch;
            draw_gta_prompt_row(draw, right_x, cy, s,
                                is_ru() ? "ОТМЕНА" : "CANCEL", "ESC");
        } else if (g_show_hints.load()) {
            draw_gta_prompt_row(draw, right_x, cy, s,
                                is_ru() ? "МЫШЬ" : "MOUSE", mk, mmb, false);
            cy -= row_pitch;
            draw_gta_prompt_row(draw, right_x, cy, s,
                                is_ru() ? "СЕРВИС" : "SWITCH APP", "TAB");
            cy -= row_pitch;
            if (svc == VP_SERVICE_SHORTS || svc == VP_SERVICE_YOUTUBE) {
                draw_gta_prompt_row(draw, right_x, cy, s,
                                    "YT / SHORTS", "Y");
                cy -= row_pitch;
            }
            draw_gta_prompt_row(draw, right_x, cy, s,
                                is_ru() ? "ЗУМ" : "ZOOM", "Z");
        }

        if (hstate == VP_STATE_ERROR) {
            float bw = 420.0f * s, bh = 56.0f * s;
            float bx = (vw - bw) * 0.5f, by = vh - bh - 26.0f * s;
            draw->draw_rect(draw->ctx, bx, by, bw, bh, 0.06f, 0.06f, 0.09f, 0.88f, 10.0f * s);
            char err_buf[160];
            std::snprintf(err_buf, sizeof(err_buf), "%s: %s",
                          service_label(svc),
                          (hdr && hdr->status_text[0]) ? hdr->status_text : "Network error");
            draw_label(draw, bx + bw * 0.5f, by + 10.0f * s, err_buf, 12.5f * s, VISE_TEXT_WEIGHT_BOLD,
                       1.0f, 0.42f, 0.38f, 1.0f, VISE_TEXT_ALIGN_CENTER);
            draw_label(draw, bx + bw * 0.5f, by + 31.0f * s,
                       is_ru() ? "Включите VPN / proxy_server | R: повтор | Tab: переключить"
                               : "Enable VPN / proxy_server | R: retry | Tab: switch",
                       11.0f * s, VISE_TEXT_WEIGHT_REGULAR, 0.86f, 0.88f, 0.94f, 0.95f, VISE_TEXT_ALIGN_CENTER);
        }

        if (g_cfg.show_perf && hdr) {
            char pb[64];
            std::snprintf(pb, sizeof(pb), "%s  %ufps", service_label(svc), hdr->capture_fps);
            draw_label(draw, right_x, 24.0f * s, pb, 13.0f * s, VISE_TEXT_WEIGHT_SEMIBOLD,
                       0.92f, 0.95f, 1.0f, 0.85f, VISE_TEXT_ALIGN_RIGHT);
        }
        return;
    }

    // Case 2: Zoom mode (Z) OR quick-toggle F9 while Jason's phone is put away (2D DX12 phone view)
    // Wait briefly (300ms) when opened from phone so 3D RenderTarget attaches with zero 2D flash!
    if (!zoomed && g_opened_from_phone.load() && (GetTickCount64() - g_opened_tick_ms.load()) < 500) {
        return;
    }

    float rh = zoomed ? std::min(vh * 0.86f, vh * 0.485f * g_cfg.zoom_scale) : (vh * 0.54f);
    float rw = std::floor(rh * (static_cast<float>(VP_FRAME_W) / static_cast<float>(VP_FRAME_H)));
    rh = std::floor(rh);
    float rx = std::floor(vw - rw - vw * 0.04f);
    float ry = std::floor((vh - rh) * 0.5f);

    float bar_h = 26.0f;
    float hint_h = g_show_hints.load() ? 22.0f : 0.0f;
    float cy = ry + bar_h;
    float ch = std::max(80.0f, rh - bar_h - hint_h);

    if (has_canvas && g_canvas_id == 0) {
        g_canvas_id = draw->create_canvas(draw->ctx, VP_FRAME_W, VP_FRAME_H);
    }

    if (has_canvas && hdr && g_canvas_id != 0) {
        uint32_t seq = hdr->frame_seq;
        uint32_t fsvc = hdr->frame_service;
        if (seq != g_last_hud_seq && seq != 0 && (fsvc == svc || fsvc == VP_SERVICE_NONE)) {
            const uint8_t* pixels = shm_active_pixels();
            if (pixels) {
                draw->update_canvas(draw->ctx, g_canvas_id, pixels, VP_FRAME_BYTES, VP_FRAME_STRIDE);
                g_last_hud_seq = seq;
                g_last_hud_svc = fsvc;
                g_has_hud_frame = true;
            }
        }
    }

    bool frame_ok = g_has_hud_frame && (g_last_hud_svc == svc || g_last_hud_svc == VP_SERVICE_NONE);

    // Phone bezel
    draw->draw_rect(draw->ctx, rx - 8.0f, ry - 12.0f, rw + 16.0f, rh + 24.0f,
                    0.05f, 0.05f, 0.07f, 0.96f, 18.0f);
    if (draw->draw_rect_outline) {
        draw->draw_rect_outline(draw->ctx, rx - 8.0f, ry - 12.0f, rw + 16.0f, rh + 24.0f,
                                0.35f, 0.38f, 0.48f, 0.70f, 18.0f, 1.5f);
    }

    if (has_canvas) draw->push_clip_rect(draw->ctx, rx, ry, rw, rh);
    draw->draw_rect(draw->ctx, rx, ry, rw, rh, 0.02f, 0.02f, 0.03f, 1.0f, 0.0f);

    if (has_canvas && g_canvas_id != 0 && frame_ok && hstate != VP_STATE_ERROR) {
        draw->draw_canvas(draw->ctx, g_canvas_id, rx, cy, rw, ch, 1.0f, 1.0f, 1.0f, 1.0f);
    }

    // Draw crisp cursor marker in 2D Zoom mode when Mouse Mode is active
    if (g_mouse_mode.load()) {
        float px = rx + (g_cur_fx.load() / static_cast<float>(VP_FRAME_W)) * rw;
        float py = cy + (g_cur_fy.load() / static_cast<float>(VP_FRAME_H)) * ch;
        bool pressed = g_cur_lmb.load() || g_cur_rmb.load();
        draw->draw_rect(draw->ctx, px - 5.0f, py - 5.0f, 10.0f, 10.0f, 0.04f, 0.04f, 0.06f, 0.95f, 5.0f);
        draw->draw_rect(draw->ctx, px - 3.5f, py - 3.5f, 7.0f, 7.0f,
                        pressed ? 0.15f : 1.0f, pressed ? 0.95f : 1.0f, pressed ? 0.93f : 1.0f, 1.0f, 3.5f);
    }

    bool login_open = hdr && hdr->login_window_visible != 0;
    if (!frame_ok || hstate == VP_STATE_STARTING || hstate == VP_STATE_ERROR || login_open) {
        draw->draw_rect(draw->ctx, rx, cy, rw, ch, 0.04f, 0.04f, 0.06f, 0.90f, 0.0f);
        float tr = (svc == VP_SERVICE_TIKTOK) ? 0.15f : 1.0f;
        float tg = (svc == VP_SERVICE_TIKTOK) ? 0.95f : 0.18f;
        float tb = (svc == VP_SERVICE_TIKTOK) ? 0.93f : 0.24f;
        draw_label(draw, rx + rw * 0.5f, cy + ch * 0.40f, service_label(svc), 21.0f, VISE_TEXT_WEIGHT_BOLD,
                   tr, tg, tb, 1.0f, VISE_TEXT_ALIGN_CENTER);
        const char* st = (hdr && hdr->status_text[0]) ? hdr->status_text : (is_ru() ? "Загрузка..." : "Loading...");
        draw_label(draw, rx + rw * 0.5f, cy + ch * 0.50f, st, 11.5f, VISE_TEXT_WEIGHT_REGULAR,
                   0.84f, 0.86f, 0.92f, 0.95f, VISE_TEXT_ALIGN_CENTER);
    }

    draw->draw_rect(draw->ctx, rx, ry, rw, bar_h, 0.0f, 0.0f, 0.0f, 0.72f, 0.0f);
    draw_label(draw, rx + 8.0f, ry + 6.0f, service_label(svc), 12.0f, VISE_TEXT_WEIGHT_BOLD,
               (svc == VP_SERVICE_TIKTOK) ? 0.15f : 1.0f,
               (svc == VP_SERVICE_TIKTOK) ? 0.95f : 0.24f,
               (svc == VP_SERVICE_TIKTOK) ? 0.93f : 0.28f,
               0.98f, VISE_TEXT_ALIGN_LEFT);
    draw_label(draw, rx + rw - 8.0f, ry + 7.0f, "Tab | Y | Z", 10.5f, VISE_TEXT_WEIGHT_SEMIBOLD,
               0.85f, 0.87f, 0.92f, 0.90f, VISE_TEXT_ALIGN_RIGHT);

    if (g_show_hints.load()) {
        draw->draw_rect(draw->ctx, rx, ry + rh - hint_h, rw, hint_h, 0.0f, 0.0f, 0.0f, 0.76f, 0.0f);
        draw_label(draw, rx + rw * 0.5f, ry + rh - hint_h + 5.0f,
                   is_ru() ? "Up/Dn Видео | Spc Пауза | M Звук | Z Зум | Bksp"
                           : "Up/Dn Next | Spc Play | M Mute | Z Zoom | Bksp",
                   10.0f, VISE_TEXT_WEIGHT_REGULAR, 0.88f, 0.90f, 0.96f, 0.92f, VISE_TEXT_ALIGN_CENTER);
    }

    if (has_canvas) draw->pop_clip_rect(draw->ctx);
}

} // namespace

// ---------------------------------------------------------------------------
// VISE Plugin Entrypoints
// ---------------------------------------------------------------------------
BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self_module = hinst;
        DisableThreadLibraryCalls(hinst);
    }
    return TRUE;
}

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info) {
    const vise::Host api(host);
    if (const auto st = api.check(); st != VISE_OK)
        return st;
    if (g_host)
        return VISE_ERR_ALREADY_REGISTERED;
    if (!api.has_capability("script_tick"))
        return VISE_ERR_NOT_SUPPORTED;
    if (const auto st = vise::fill_info(info, "VicePhone", "1.3.0", "spermobak-dev"); st != VISE_OK)
        return st;

    g_host = api;
    g_shutting_down.store(false);
    g_plugin_dir = get_module_dir(g_self_module);
    load_or_create_config();

    if (const auto st = g_host.register_tick(on_tick, nullptr, &g_tick_handle); st != VISE_OK) {
        g_host = vise::Host(nullptr);
        return st;
    }

    if (g_host.has_capability("overlay_draw")) {
        g_host.register_hud(on_hud, nullptr, &g_hud_handle);
    }

    if (g_host.has_capability("keyboard")) {
        g_host.register_key(on_key, nullptr, &g_key_handle);
    }

    log_info("VicePhone 1.3.0 initialized (Native 3D Handset RenderTarget for TikTok & YouTube)");
    return VISE_OK;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host) {
    if (g_host.get() != host) return;

    g_shutting_down.store(true);
    close_app("shutdown");
    set_mouse_mode(false);
    remove_phone_wndproc();
    if (g_rt.id > 0 && g_host.has_natives()) {
        vise::game::NativeInvoker inv(g_host);
        if (g_rt.attached && g_rt.entity.valid()) {
            set_entity_screen_rt(inv, g_rt.entity, g_rt.original);
        }
        inv.invoke_void(vise::natives::GRAPHICS::_DEALLOCATE_RENDER_TARGET, g_rt.id);
        g_rt = {};
    }
    drop_all_rt_frames();
    retry_picture_releases();
    g_canvas_needs_destroy.store(true);

    if (g_shm_view) {
        if (auto* hdr = shm_header()) {
            hdr->desired_active = 0;
            hdr->wgc_active = 0;
        }
        send_cmd(VP_CMD_QUIT);
    }

    if (g_wgc_thread) {
        WaitForSingleObject(g_wgc_thread, 1000);
        CloseHandle(g_wgc_thread);
        g_wgc_thread = nullptr;
    }

    if (g_apps_registered && GAMEUI_HAS(phone_app_remove)) {
        if (g_tiktok_app_id != 0) g_gameui.phone_app_remove(g_gameui.ctx, g_tiktok_app_id);
        if (g_youtube_app_id != 0) g_gameui.phone_app_remove(g_gameui.ctx, g_youtube_app_id);
        g_tiktok_app_id = 0;
        g_youtube_app_id = 0;
        g_apps_registered = false;
    }

    if (vise_handle_valid(g_key_handle))  g_host.unregister_key(g_key_handle);
    if (vise_handle_valid(g_hud_handle))  g_host.unregister_hud(g_hud_handle);
    if (vise_handle_valid(g_tick_handle)) g_host.unregister_tick(g_tick_handle);

    AcquireSRWLockExclusive(&g_proc_lock);
    HANDLE proc = g_host_proc;
    HANDLE job = g_job_handle;
    g_host_proc = nullptr;
    g_job_handle = nullptr;
    ReleaseSRWLockExclusive(&g_proc_lock);

    if (proc) {
        if (WaitForSingleObject(proc, 1200) == WAIT_TIMEOUT) {
            TerminateProcess(proc, 0);
        }
        CloseHandle(proc);
    }
    if (job) {
        CloseHandle(job);
    }
    if (g_shm_view) {
        UnmapViewOfFile(g_shm_view);
        g_shm_view = nullptr;
    }
    if (g_shm_handle) {
        CloseHandle(g_shm_handle);
        g_shm_handle = nullptr;
    }

    g_host = vise::Host(nullptr);
}
