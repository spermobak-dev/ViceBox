#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mmsystem.h>
#include <emmintrin.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../common/vc_ipc.h"

namespace {

typedef HRESULT (WINAPI *PFN_CreateDXGIFactory)(REFIID, void**);
typedef HRESULT (WINAPI *PFN_CreateDXGIFactory1)(REFIID, void**);
typedef HRESULT (WINAPI *PFN_CreateDXGIFactory2)(UINT, REFIID, void**);
typedef HRESULT (WINAPI *PFN_DXGIGetDebugInterface1)(UINT, REFIID, void**);
typedef HRESULT (WINAPI *PFN_DXGIDeclareAdapterRemovalSupport)(void);
typedef HRESULT (WINAPI *PFN_Generic6)(void*, void*, void*, void*, void*, void*);

typedef HRESULT (WINAPI *PFN_CreateSwapChain)(IDXGIFactory*, IUnknown*, DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**);
typedef HRESULT (WINAPI *PFN_CreateSwapChainForHwnd)(IDXGIFactory2*, IUnknown*, HWND, const DXGI_SWAP_CHAIN_DESC1*,
                                                     const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*, IDXGISwapChain1**);
typedef HRESULT (WINAPI *PFN_Present)(IDXGISwapChain*, UINT, UINT);
typedef HRESULT (WINAPI *PFN_Present1)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
typedef HRESULT (WINAPI *PFN_ResizeBuffers)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);

INIT_ONCE g_dxgi_once = INIT_ONCE_STATIC_INIT;
HMODULE g_real_dxgi = nullptr;
PFN_CreateDXGIFactory  g_real_CreateDXGIFactory  = nullptr;
PFN_CreateDXGIFactory1 g_real_CreateDXGIFactory1 = nullptr;
PFN_CreateDXGIFactory2 g_real_CreateDXGIFactory2 = nullptr;
PFN_DXGIGetDebugInterface1 g_real_DXGIGetDebugInterface1 = nullptr;
PFN_DXGIDeclareAdapterRemovalSupport g_real_DXGIDeclareAdapterRemovalSupport = nullptr;

bool g_embedded = false;
bool g_embedded_checked = false;

HANDLE g_frame_map = nullptr;
HANDLE g_input_map = nullptr;
VcFrameShm* g_frame = nullptr;
VcInputShm* g_input = nullptr;

PFN_CreateSwapChain        g_orig_CreateSwapChain = nullptr;
PFN_CreateSwapChainForHwnd g_orig_CreateSwapChainForHwnd = nullptr;
PFN_Present                g_orig_Present = nullptr;
PFN_Present1               g_orig_Present1 = nullptr;
PFN_ResizeBuffers          g_orig_ResizeBuffers = nullptr;

constexpr uint64_t   kDx11StagingCount = 3;
IDXGISwapChain*      g_swapchain = nullptr;
ID3D11Device*        g_d3d11_dev = nullptr;
ID3D11DeviceContext* g_d3d11_ctx = nullptr;
ID3D11Texture2D*     g_staging[kDx11StagingCount] = {};
bool                 g_staging_busy[kDx11StagingCount] = {};
uint64_t             g_staging_in = 0;
uint64_t             g_staging_out = 0;
ID3D11Texture2D*     g_resolve = nullptr;
UINT                 g_staging_w = 0;
UINT                 g_staging_h = 0;
DXGI_FORMAT          g_staging_fmt = DXGI_FORMAT_UNKNOWN;

HWND    g_game_hwnd = nullptr;
WNDPROC g_orig_wndproc = nullptr;
bool    g_wndproc_unicode = false;
bool    g_iat_installed = false;
bool    g_input_pump_started = false;
bool    g_fg_sent = false;
bool    g_logged_first_frame = false;
bool    g_logged_first_key = false;
bool    g_cursor_locked = false;
POINT   g_lock_anchor = { 480, 270 };
POINT   g_virt_cursor = { 480, 270 };
UINT    g_win_w = 960;
UINT    g_win_h = 540;

CRITICAL_SECTION g_lock;
bool g_lock_init = false;
CRITICAL_SECTION g_inp_lock;
bool g_inp_lock_init = false;

uint8_t g_prev_vk[256] = {};
uint8_t g_prev_mb[3] = {};
uint32_t g_frame_counter = 0;

// Synthetic Win32 Raw Input ring buffer for Unity 2022 <RI> (GetRawInputData + WM_INPUT)
constexpr uintptr_t kFakeRawBase = 0x56430000ULL;
constexpr uint32_t  kFakeRawMask = 0xFFu; // 256 slots
RAWINPUT g_fake_raw[256] = {};
LONG     g_fake_raw_head = 0;
HANDLE   g_real_kbd_hdev = nullptr;
HANDLE   g_real_mouse_hdev = nullptr;
bool     g_logged_first_ri_read = false;

typedef UINT (WINAPI *PFN_GetRawInputData)(HRAWINPUT, UINT, LPVOID, PUINT, UINT);
typedef UINT (WINAPI *PFN_GetRawInputBuffer)(PRAWINPUT, PUINT, UINT);
PFN_GetRawInputData   g_orig_GetRawInputData = nullptr;
PFN_GetRawInputBuffer g_orig_GetRawInputBuffer = nullptr;

void log_msg(const char* fmt, ...);

void discover_real_raw_devices() {
    if (g_real_kbd_hdev && g_real_mouse_hdev) return;
    UINT count = 0;
    if (GetRawInputDeviceList(nullptr, &count, sizeof(RAWINPUTDEVICELIST)) != 0 || count == 0) return;
    if (count > 64) count = 64;
    RAWINPUTDEVICELIST list[64] = {};
    UINT got = GetRawInputDeviceList(list, &count, sizeof(RAWINPUTDEVICELIST));
    if (got == static_cast<UINT>(-1)) return;
    for (UINT i = 0; i < got; ++i) {
        if (list[i].dwType == RIM_TYPEKEYBOARD && !g_real_kbd_hdev) g_real_kbd_hdev = list[i].hDevice;
        if (list[i].dwType == RIM_TYPEMOUSE && !g_real_mouse_hdev) g_real_mouse_hdev = list[i].hDevice;
    }
    log_msg("Discovered real RawInput handles: kbd=%p mouse=%p", g_real_kbd_hdev, g_real_mouse_hdev);
}

void post_synthetic_raw_input(HWND hwnd, const RAWINPUT& ri) {
    LONG idx = InterlockedIncrement(&g_fake_raw_head) & static_cast<LONG>(kFakeRawMask);
    g_fake_raw[idx] = ri;
    HRAWINPUT fake_h = reinterpret_cast<HRAWINPUT>(kFakeRawBase + static_cast<uintptr_t>(idx));
    PostMessageW(hwnd, WM_INPUT, RIM_INPUT, reinterpret_cast<LPARAM>(fake_h));
}
int g_fps_limit = 30;
LARGE_INTEGER g_qpc_freq{};
LARGE_INTEGER g_last_present_qpc{};
bool g_timer_period_set = false;

void log_msg(const char* fmt, ...) {
    char path[MAX_PATH] = {};
    DWORD n = GetTempPathA(MAX_PATH, path);
    if (n == 0 || n >= MAX_PATH - 32) return;
    lstrcatA(path, "mod4vc_dx11.log");
    HANDLE h = CreateFileA(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char line[1024];
    int prefix = wsprintfA(line, "[%02u:%02u:%02u.%03u][pid=%lu] ",
                           st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
                           (unsigned long)GetCurrentProcessId());
    va_list ap;
    va_start(ap, fmt);
    int body = vsnprintf(line + prefix, sizeof(line) - prefix - 2, fmt, ap);
    va_end(ap);
    if (body < 0) body = 0;
    int total = prefix + body;
    if (total > static_cast<int>(sizeof(line)) - 2) total = static_cast<int>(sizeof(line)) - 2;
    line[total++] = '\r';
    line[total++] = '\n';
    DWORD written = 0;
    WriteFile(h, line, static_cast<DWORD>(total), &written, nullptr);
    CloseHandle(h);
}

BOOL CALLBACK load_real_dxgi(PINIT_ONCE, PVOID, PVOID*) {
    wchar_t sysdir[MAX_PATH] = {};
    UINT len = GetSystemDirectoryW(sysdir, MAX_PATH);
    if (len > 0 && len < MAX_PATH - 16) {
        wcscat(sysdir, L"\\dxgi.dll");
        g_real_dxgi = LoadLibraryW(sysdir);
    }
    if (g_real_dxgi) {
        g_real_CreateDXGIFactory  = reinterpret_cast<PFN_CreateDXGIFactory>(GetProcAddress(g_real_dxgi, "CreateDXGIFactory"));
        g_real_CreateDXGIFactory1 = reinterpret_cast<PFN_CreateDXGIFactory1>(GetProcAddress(g_real_dxgi, "CreateDXGIFactory1"));
        g_real_CreateDXGIFactory2 = reinterpret_cast<PFN_CreateDXGIFactory2>(GetProcAddress(g_real_dxgi, "CreateDXGIFactory2"));
        g_real_DXGIGetDebugInterface1 = reinterpret_cast<PFN_DXGIGetDebugInterface1>(GetProcAddress(g_real_dxgi, "DXGIGetDebugInterface1"));
        g_real_DXGIDeclareAdapterRemovalSupport = reinterpret_cast<PFN_DXGIDeclareAdapterRemovalSupport>(GetProcAddress(g_real_dxgi, "DXGIDeclareAdapterRemovalSupport"));
    }
    return TRUE;
}

void ensure_real_dxgi() {
    InitOnceExecuteOnce(&g_dxgi_once, load_real_dxgi, nullptr, nullptr);
}

bool is_embedded() {
    if (!g_embedded_checked) {
        char buf[16] = {};
        DWORD n = GetEnvironmentVariableA("MOD4VC_EMBEDDED", buf, sizeof(buf));
        g_embedded = (n == 1 && buf[0] == '1');
        g_embedded_checked = true;
    }
    return g_embedded;
}

void ensure_ipc() {
    if (!g_frame) {
        g_frame_map = OpenFileMappingA(FILE_MAP_ALL_ACCESS, FALSE, VC_IPC_FRAME_MAP_NAME);
        if (!g_frame_map) {
            g_frame_map = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                             static_cast<DWORD>(sizeof(VcFrameShm)), VC_IPC_FRAME_MAP_NAME);
        }
        if (g_frame_map) {
            g_frame = static_cast<VcFrameShm*>(MapViewOfFile(g_frame_map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(VcFrameShm)));
            if (g_frame) {
                g_frame->magic = VC_IPC_FRAME_MAGIC;
                g_frame->version = VC_IPC_VERSION;
                g_frame->vc_pid = static_cast<int32_t>(GetCurrentProcessId());
            }
        }
    }
    if (!g_input) {
        g_input_map = OpenFileMappingA(FILE_MAP_ALL_ACCESS, FALSE, VC_IPC_INPUT_MAP_NAME);
        if (!g_input_map) {
            g_input_map = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                             static_cast<DWORD>(sizeof(VcInputShm)), VC_IPC_INPUT_MAP_NAME);
        }
        if (g_input_map) {
            g_input = static_cast<VcInputShm*>(MapViewOfFile(g_input_map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(VcInputShm)));
            if (g_input && g_input->magic != VC_IPC_INPUT_MAGIC) {
                g_input->magic = VC_IPC_INPUT_MAGIC;
                g_input->version = VC_IPC_VERSION;
            }
        }
    }
}

void* patch_vtable_slot(void* obj, size_t index, void* detour) {
    if (!obj) return nullptr;
    void** vtbl = *reinterpret_cast<void***>(obj);
    if (!vtbl || vtbl[index] == detour) return detour;
    DWORD old_prot = 0;
    if (!VirtualProtect(&vtbl[index], sizeof(void*), PAGE_EXECUTE_READWRITE, &old_prot)) return nullptr;
    void* orig = vtbl[index];
    vtbl[index] = detour;
    VirtualProtect(&vtbl[index], sizeof(void*), old_prot, &old_prot);
    return orig;
}

// --- Focus / Cursor / Keyboard IAT hooks for Unity / DX11 games ---
HWND WINAPI hook_GetForegroundWindow() { return g_game_hwnd ? g_game_hwnd : GetDesktopWindow(); }
HWND WINAPI hook_GetActiveWindow()     { return g_game_hwnd ? g_game_hwnd : nullptr; }
HWND WINAPI hook_GetFocus()            { return g_game_hwnd ? g_game_hwnd : nullptr; }
BOOL WINAPI hook_SetForegroundWindow(HWND) { return TRUE; }
int  WINAPI hook_ShowCursor(BOOL)      { return 0; }
BOOL WINAPI hook_IsIconic(HWND)        { return FALSE; }

BOOL WINAPI hook_ClipCursor(const RECT* rc) {
    g_cursor_locked = (rc != nullptr);
    return TRUE;
}

BOOL WINAPI hook_SetCursorPos(int x, int y) {
    g_lock_anchor.x = x;
    g_lock_anchor.y = y;
    g_virt_cursor.x = x;
    g_virt_cursor.y = y;
    g_cursor_locked = true;
    return TRUE;
}

BOOL WINAPI hook_GetCursorPos(LPPOINT lpPoint) {
    if (!lpPoint) return FALSE;
    *lpPoint = g_virt_cursor;
    return TRUE;
}

BOOL WINAPI hook_RegisterRawInputDevices(PCRAWINPUTDEVICE, UINT, UINT) {
    // Pretend Raw Input registration succeeded so Unity initializes <RI> cleanly without touching real hardware!
    discover_real_raw_devices();
    return TRUE;
}

UINT WINAPI hook_GetRawInputData(HRAWINPUT hRawInput, UINT uiCommand, LPVOID pData, PUINT pcbSize, UINT cbSizeHeader) {
    uintptr_t hv = reinterpret_cast<uintptr_t>(hRawInput);
    if (hv >= kFakeRawBase && hv <= (kFakeRawBase + kFakeRawMask)) {
        if (!pcbSize || cbSizeHeader != sizeof(RAWINPUTHEADER)) return static_cast<UINT>(-1);
        const RAWINPUT& ri = g_fake_raw[hv - kFakeRawBase];
        UINT need = (uiCommand == RID_HEADER) ? static_cast<UINT>(sizeof(RAWINPUTHEADER)) : static_cast<UINT>(sizeof(RAWINPUT));
        if (!pData) {
            *pcbSize = need;
            return 0;
        }
        if (*pcbSize < need) {
            *pcbSize = need;
            return static_cast<UINT>(-1);
        }
        memcpy(pData, &ri, need);
        *pcbSize = need;
        if (!g_logged_first_ri_read) {
            g_logged_first_ri_read = true;
            log_msg("Unity read first synthetic RawInput event! type=%lu", (unsigned long)ri.header.dwType);
        }
        return need;
    }
    // Block stray real hardware events while embedded
    if (pcbSize) *pcbSize = 0;
    return 0;
}

UINT WINAPI hook_GetRawInputBuffer(PRAWINPUT, PUINT pcbSize, UINT) {
    if (pcbSize) *pcbSize = 0;
    return 0;
}

SHORT WINAPI hook_GetAsyncKeyState(int vk) {
    if (!g_input || !g_input->active) return 0;
    int idx = vk & 0xFF;
    if (idx == VK_LBUTTON) return (g_input->mouse_buttons[0] & 0x80) ? static_cast<SHORT>(0x8000) : 0;
    if (idx == VK_RBUTTON) return (g_input->mouse_buttons[1] & 0x80) ? static_cast<SHORT>(0x8000) : 0;
    if (idx == VK_MBUTTON) return (g_input->mouse_buttons[2] & 0x80) ? static_cast<SHORT>(0x8000) : 0;
    bool down = (g_input->vk_keys[idx] & 0x80) != 0;
    if (!down && idx == VK_SHIFT)   down = ((g_input->vk_keys[VK_LSHIFT] | g_input->vk_keys[VK_RSHIFT]) & 0x80) != 0;
    if (!down && idx == VK_CONTROL) down = ((g_input->vk_keys[VK_LCONTROL] | g_input->vk_keys[VK_RCONTROL]) & 0x80) != 0;
    if (!down && idx == VK_MENU)    down = ((g_input->vk_keys[VK_LMENU] | g_input->vk_keys[VK_RMENU]) & 0x80) != 0;
    return down ? static_cast<SHORT>(0x8000) : 0;
}

SHORT WINAPI hook_GetKeyState(int vk) {
    return hook_GetAsyncKeyState(vk);
}

BOOL WINAPI hook_GetKeyboardState(PBYTE lpKeyState) {
    if (!lpKeyState) return FALSE;
    memset(lpKeyState, 0, 256);
    if (g_input && g_input->active) {
        memcpy(lpKeyState, g_input->vk_keys, 256);
        lpKeyState[VK_LBUTTON] = (g_input->mouse_buttons[0] & 0x80) ? 0x80 : 0x00;
        lpKeyState[VK_RBUTTON] = (g_input->mouse_buttons[1] & 0x80) ? 0x80 : 0x00;
        lpKeyState[VK_MBUTTON] = (g_input->mouse_buttons[2] & 0x80) ? 0x80 : 0x00;
        if ((lpKeyState[VK_LSHIFT] | lpKeyState[VK_RSHIFT]) & 0x80) lpKeyState[VK_SHIFT] = 0x80;
        if ((lpKeyState[VK_LCONTROL] | lpKeyState[VK_RCONTROL]) & 0x80) lpKeyState[VK_CONTROL] = 0x80;
        if ((lpKeyState[VK_LMENU] | lpKeyState[VK_RMENU]) & 0x80) lpKeyState[VK_MENU] = 0x80;
    }
    return TRUE;
}

bool patch_iat_entry(HMODULE mod, const char* dll_name, const char* func_name, void* new_fn) {
    if (!mod) return false;
    uint8_t* base = reinterpret_cast<uint8_t*>(mod);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return false;

    auto* imp = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress);
    for (; imp->Name; ++imp) {
        const char* cur_dll = reinterpret_cast<const char*>(base + imp->Name);
        if (_stricmp(cur_dll, dll_name) != 0) continue;
        auto* orig_thunk = reinterpret_cast<IMAGE_THUNK_DATA*>(
            base + (imp->OriginalFirstThunk ? imp->OriginalFirstThunk : imp->FirstThunk));
        auto* iat_thunk = reinterpret_cast<IMAGE_THUNK_DATA*>(base + imp->FirstThunk);
        for (; orig_thunk->u1.AddressOfData; ++orig_thunk, ++iat_thunk) {
            if (IMAGE_SNAP_BY_ORDINAL(orig_thunk->u1.Ordinal)) continue;
            auto* by_name = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + orig_thunk->u1.AddressOfData);
            if (strcmp(reinterpret_cast<const char*>(by_name->Name), func_name) == 0) {
                DWORD old_prot = 0;
                if (VirtualProtect(&iat_thunk->u1.Function, sizeof(ULONG_PTR), PAGE_READWRITE, &old_prot)) {
                    iat_thunk->u1.Function = reinterpret_cast<ULONG_PTR>(new_fn);
                    VirtualProtect(&iat_thunk->u1.Function, sizeof(ULONG_PTR), old_prot, &old_prot);
                    return true;
                }
            }
        }
    }
    return false;
}

int install_iat_hooks_on_module(HMODULE mod) {
    if (!mod) return 0;
    int c = 0;
    c += patch_iat_entry(mod, "USER32.dll", "GetForegroundWindow", reinterpret_cast<void*>(hook_GetForegroundWindow));
    c += patch_iat_entry(mod, "USER32.dll", "GetActiveWindow", reinterpret_cast<void*>(hook_GetActiveWindow));
    c += patch_iat_entry(mod, "USER32.dll", "GetFocus", reinterpret_cast<void*>(hook_GetFocus));
    c += patch_iat_entry(mod, "USER32.dll", "SetForegroundWindow", reinterpret_cast<void*>(hook_SetForegroundWindow));
    c += patch_iat_entry(mod, "USER32.dll", "ShowCursor", reinterpret_cast<void*>(hook_ShowCursor));
    c += patch_iat_entry(mod, "USER32.dll", "ClipCursor", reinterpret_cast<void*>(hook_ClipCursor));
    c += patch_iat_entry(mod, "USER32.dll", "SetCursorPos", reinterpret_cast<void*>(hook_SetCursorPos));
    c += patch_iat_entry(mod, "USER32.dll", "GetCursorPos", reinterpret_cast<void*>(hook_GetCursorPos));
    c += patch_iat_entry(mod, "USER32.dll", "IsIconic", reinterpret_cast<void*>(hook_IsIconic));
    c += patch_iat_entry(mod, "USER32.dll", "GetAsyncKeyState", reinterpret_cast<void*>(hook_GetAsyncKeyState));
    c += patch_iat_entry(mod, "USER32.dll", "GetKeyState", reinterpret_cast<void*>(hook_GetKeyState));
    c += patch_iat_entry(mod, "USER32.dll", "GetKeyboardState", reinterpret_cast<void*>(hook_GetKeyboardState));
    c += patch_iat_entry(mod, "USER32.dll", "RegisterRawInputDevices", reinterpret_cast<void*>(hook_RegisterRawInputDevices));
    c += patch_iat_entry(mod, "USER32.dll", "GetRawInputData", reinterpret_cast<void*>(hook_GetRawInputData));
    c += patch_iat_entry(mod, "USER32.dll", "GetRawInputBuffer", reinterpret_cast<void*>(hook_GetRawInputBuffer));
    return c;
}

void install_user32_iat_hooks() {
    if (g_iat_installed) return;
    g_iat_installed = true;
    int c1 = install_iat_hooks_on_module(GetModuleHandleA(nullptr));
    int c2 = install_iat_hooks_on_module(GetModuleHandleA("UnityPlayer.dll"));
    log_msg("Installed user32 IAT hooks: exe=%d UnityPlayer=%d", c1, c2);
}

LRESULT CALLBACK game_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_ACTIVATEAPP:
            if (wp == FALSE) return 0;
            break;
        case WM_KILLFOCUS:
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE) return 0;
            break;
        case WM_SYSCOMMAND:
            if ((wp & 0xFFF0) == SC_MINIMIZE) return 0;
            break;
        case WM_SETCURSOR:
            return TRUE;
        default:
            break;
    }
    if (g_orig_wndproc) {
        return g_wndproc_unicode ? CallWindowProcW(g_orig_wndproc, hwnd, msg, wp, lp)
                                 : CallWindowProcA(g_orig_wndproc, hwnd, msg, wp, lp);
    }
    return g_wndproc_unicode ? DefWindowProcW(hwnd, msg, wp, lp) : DefWindowProcA(hwnd, msg, wp, lp);
}

void prepare_hidden_window(HWND hwnd, UINT w, UINT h) {
    if (!hwnd || !IsWindow(hwnd)) return;
    if (w > 0 && w <= VC_IPC_MAX_W) g_win_w = w;
    if (h > 0 && h <= VC_IPC_MAX_H) g_win_h = h;
    if (g_game_hwnd != hwnd) {
        g_game_hwnd = hwnd;
        g_wndproc_unicode = (IsWindowUnicode(hwnd) != FALSE);
        LONG_PTR prev = g_wndproc_unicode
            ? SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(game_wndproc))
            : SetWindowLongPtrA(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(game_wndproc));
        if (prev && reinterpret_cast<WNDPROC>(prev) != game_wndproc) {
            g_orig_wndproc = reinterpret_cast<WNDPROC>(prev);
        }
    }
    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    style &= ~(WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU | WS_BORDER);
    style |= WS_POPUP;
    SetWindowLongPtrW(hwnd, GWL_STYLE, style);

    LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    ex |= (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT);
    ex &= ~WS_EX_APPWINDOW;
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex);
    SetLayeredWindowAttributes(hwnd, 0, 0, LWA_ALPHA);

    SetWindowPos(hwnd, HWND_BOTTOM, 0, 0, static_cast<int>(g_win_w), static_cast<int>(g_win_h),
                 SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
}

bool is_extended_vk(int vk) {
    switch (vk) {
        case VK_UP: case VK_DOWN: case VK_LEFT: case VK_RIGHT:
        case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT:
        case VK_INSERT: case VK_DELETE: case VK_DIVIDE:
        case VK_RCONTROL: case VK_RMENU:
            return true;
        default: return false;
    }
}

UINT vk_to_scancode_fallback(int vk) {
    switch (vk) {
        case VK_LSHIFT:   return 0x2A;
        case VK_RSHIFT:   return 0x36;
        case VK_LCONTROL: return 0x1D;
        case VK_RCONTROL: return 0x1D;
        case VK_LMENU:    return 0x38;
        case VK_RMENU:    return 0x38;
        case VK_RETURN:   return 0x1C;
        case VK_SPACE:    return 0x39;
        case VK_ESCAPE:   return 0x01;
        case VK_BACK:     return 0x0E;
        case VK_TAB:      return 0x0F;
        case VK_UP:       return 0x48;
        case VK_DOWN:     return 0x50;
        case VK_LEFT:     return 0x4B;
        case VK_RIGHT:    return 0x4D;
        default: return MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC) & 0xFFu;
    }
}

void post_key_event(HWND hwnd, int vk, bool down) {
    int msg_vk = vk;
    bool is_sys = false;
    if (vk == VK_LSHIFT || vk == VK_RSHIFT) msg_vk = VK_SHIFT;
    else if (vk == VK_LCONTROL || vk == VK_RCONTROL) msg_vk = VK_CONTROL;
    else if (vk == VK_LMENU || vk == VK_RMENU) { msg_vk = VK_MENU; is_sys = true; }
    UINT sc = vk_to_scancode_fallback(vk);
    bool ext = is_extended_vk(vk);
    LPARAM lp = static_cast<LPARAM>(1u | ((sc & 0xFFu) << 16) | (ext ? (1u << 24) : 0u));
    if (!down) lp |= static_cast<LPARAM>(0xC0000000u);
    UINT msg = is_sys ? (down ? WM_SYSKEYDOWN : WM_SYSKEYUP) : (down ? WM_KEYDOWN : WM_KEYUP);
    PostMessageW(hwnd, msg, static_cast<WPARAM>(msg_vk), lp);

    // Also emit synthetic RawInput keyboard packet for Unity <RI> (Input.GetKey / GetAxis / InputSystem)
    discover_real_raw_devices();
    RAWINPUT ri{};
    ri.header.dwType = RIM_TYPEKEYBOARD;
    ri.header.dwSize = sizeof(RAWINPUT);
    ri.header.hDevice = g_real_kbd_hdev;
    ri.header.wParam = RIM_INPUT;
    ri.data.keyboard.MakeCode = static_cast<USHORT>(sc);
    ri.data.keyboard.Flags = static_cast<USHORT>((down ? RI_KEY_MAKE : RI_KEY_BREAK) | (ext ? RI_KEY_E0 : 0));
    ri.data.keyboard.VKey = static_cast<USHORT>(msg_vk);
    ri.data.keyboard.Message = msg;
    post_synthetic_raw_input(hwnd, ri);

    if (!g_logged_first_key && down) {
        g_logged_first_key = true;
        log_msg("First keyboard WM_KEYDOWN+WM_INPUT forwarded to DX11 game: vk=0x%02X sc=0x%02X", vk, sc);
    }
}

void sync_input_messages() {
    if (!g_inp_lock_init) return;
    HWND hwnd = g_game_hwnd;
    if (!hwnd || !IsWindow(hwnd)) return;

    EnterCriticalSection(&g_inp_lock);
    if (!g_fg_sent) {
        g_fg_sent = true;
        PostMessageW(hwnd, WM_ACTIVATEAPP, TRUE, 0);
        PostMessageW(hwnd, WM_ACTIVATE, WA_ACTIVE, 0);
        PostMessageW(hwnd, WM_SETFOCUS, 0, 0);
    }

    uint8_t cur[256] = {};
    uint8_t cur_mb[3] = {};
    LONG dx = 0, dy = 0, dz = 0;
    if (g_input && g_input->active) {
        memcpy(cur, g_input->vk_keys, 256);
        if ((cur[VK_SHIFT] & 0x80) && !((cur[VK_LSHIFT] | cur[VK_RSHIFT]) & 0x80)) cur[VK_LSHIFT] = 0x80;
        if ((cur[VK_CONTROL] & 0x80) && !((cur[VK_LCONTROL] | cur[VK_RCONTROL]) & 0x80)) cur[VK_LCONTROL] = 0x80;
        if ((cur[VK_MENU] & 0x80) && !((cur[VK_LMENU] | cur[VK_RMENU]) & 0x80)) cur[VK_LMENU] = 0x80;
        for (int b = 0; b < 3; ++b) cur_mb[b] = (g_input->mouse_buttons[b] & 0x80) ? 0x80 : 0x00;
        dx = InterlockedExchange(reinterpret_cast<volatile LONG*>(&g_input->mouse_dx), 0);
        dy = InterlockedExchange(reinterpret_cast<volatile LONG*>(&g_input->mouse_dy), 0);
        dz = InterlockedExchange(reinterpret_cast<volatile LONG*>(&g_input->mouse_dz), 0);
    }

    for (int vk = 8; vk < 256; ++vk) {
        if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU) continue;
        uint8_t st = (cur[vk] & 0x80) ? 0x80 : 0x00;
        if (st != g_prev_vk[vk]) {
            post_key_event(hwnd, vk, st != 0);
            g_prev_vk[vk] = st;
        }
    }

    // Update virtual cursor (supports both absolute UI clicking and relative FPS mouse-look)
    RECT wr{};
    GetClientRect(hwnd, &wr);
    int cw = (wr.right - wr.left) > 10 ? (wr.right - wr.left) : static_cast<int>(g_win_w);
    int ch = (wr.bottom - wr.top) > 10 ? (wr.bottom - wr.top) : static_cast<int>(g_win_h);
    POINT origin{0, 0};
    ClientToScreen(hwnd, &origin);

    int cx = cw / 2, cy = ch / 2;
    if (g_cursor_locked) {
        g_virt_cursor.x += dx;
        g_virt_cursor.y += dy;
        cx = g_virt_cursor.x - origin.x;
        cy = g_virt_cursor.y - origin.y;
        if (dx != 0 || dy != 0) {
            WPARAM wf = (cur_mb[0] ? MK_LBUTTON : 0) | (cur_mb[1] ? MK_RBUTTON : 0) | (cur_mb[2] ? MK_MBUTTON : 0);
            PostMessageW(hwnd, WM_MOUSEMOVE, wf, MAKELPARAM(cx, cy));
        }
    } else if (g_input && g_input->active && g_input->reserved[3] != 0) {
        // Normalized 0..10000 mouse position mapped onto the game's client area
        cx = static_cast<int>((static_cast<int64_t>(g_input->reserved[1]) * cw) / 10000);
        cy = static_cast<int>((static_cast<int64_t>(g_input->reserved[2]) * ch) / 10000);
        if (cx < 0) cx = 0;
        if (cx >= cw) cx = cw - 1;
        if (cy < 0) cy = 0;
        if (cy >= ch) cy = ch - 1;
        int sx = origin.x + cx;
        int sy = origin.y + cy;
        if (sx != g_virt_cursor.x || sy != g_virt_cursor.y || dx != 0 || dy != 0) {
            g_virt_cursor.x = sx;
            g_virt_cursor.y = sy;
            WPARAM wf = (cur_mb[0] ? MK_LBUTTON : 0) | (cur_mb[1] ? MK_RBUTTON : 0) | (cur_mb[2] ? MK_MBUTTON : 0);
            PostMessageW(hwnd, WM_MOUSEMOVE, wf, MAKELPARAM(cx, cy));
        }
    }

    static constexpr UINT kDownMsg[3] = { WM_LBUTTONDOWN, WM_RBUTTONDOWN, WM_MBUTTONDOWN };
    static constexpr UINT kUpMsg[3]   = { WM_LBUTTONUP,   WM_RBUTTONUP,   WM_MBUTTONUP };
    static constexpr WPARAM kMkFlag[3] = { MK_LBUTTON, MK_RBUTTON, MK_MBUTTON };
    static constexpr USHORT kRiDown[3] = { RI_MOUSE_LEFT_BUTTON_DOWN, RI_MOUSE_RIGHT_BUTTON_DOWN, RI_MOUSE_MIDDLE_BUTTON_DOWN };
    static constexpr USHORT kRiUp[3]   = { RI_MOUSE_LEFT_BUTTON_UP,   RI_MOUSE_RIGHT_BUTTON_UP,   RI_MOUSE_MIDDLE_BUTTON_UP };
    USHORT ri_btn_flags = 0;
    LPARAM mpos = MAKELPARAM(cx, cy);
    for (int b = 0; b < 3; ++b) {
        if (cur_mb[b] != g_prev_mb[b]) {
            WPARAM wf = (cur_mb[0] ? MK_LBUTTON : 0) | (cur_mb[1] ? MK_RBUTTON : 0) | (cur_mb[2] ? MK_MBUTTON : 0);
            PostMessageW(hwnd, cur_mb[b] ? kDownMsg[b] : kUpMsg[b], cur_mb[b] ? (wf | kMkFlag[b]) : wf, mpos);
            ri_btn_flags |= cur_mb[b] ? kRiDown[b] : kRiUp[b];
            g_prev_mb[b] = cur_mb[b];
        }
    }
    if (dz != 0) {
        WPARAM wf = (cur_mb[0] ? MK_LBUTTON : 0) | (cur_mb[1] ? MK_RBUTTON : 0) | (cur_mb[2] ? MK_MBUTTON : 0);
        PostMessageW(hwnd, WM_MOUSEWHEEL, MAKEWPARAM(wf, static_cast<SHORT>(dz)), MAKELPARAM(g_virt_cursor.x, g_virt_cursor.y));
        ri_btn_flags |= RI_MOUSE_WHEEL;
    }

    // Emit synthetic RawInput mouse packet whenever mouse moved, clicked, or scrolled!
    if (dx != 0 || dy != 0 || dz != 0 || ri_btn_flags != 0) {
        discover_real_raw_devices();
        RAWINPUT ri{};
        ri.header.dwType = RIM_TYPEMOUSE;
        ri.header.dwSize = sizeof(RAWINPUT);
        ri.header.hDevice = g_real_mouse_hdev;
        ri.header.wParam = RIM_INPUT;
        ri.data.mouse.usFlags = MOUSE_MOVE_RELATIVE;
        ri.data.mouse.usButtonFlags = ri_btn_flags;
        ri.data.mouse.usButtonData = static_cast<USHORT>(static_cast<SHORT>(dz));
        ri.data.mouse.lLastX = dx;
        ri.data.mouse.lLastY = dy;
        post_synthetic_raw_input(hwnd, ri);
    }
    LeaveCriticalSection(&g_inp_lock);
}

DWORD WINAPI input_pump_thread(LPVOID) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    while (true) {
        if (g_frame && g_frame->vc_shutdown_req != 0) break;
        if (g_frame && g_frame->vc_ready != 0) {
            sync_input_messages();
        }
        Sleep(2);
    }
    return 0;
}

void release_staging() {
    for (uint64_t i = 0; i < kDx11StagingCount; ++i) {
        if (g_staging[i]) { g_staging[i]->Release(); g_staging[i] = nullptr; }
        g_staging_busy[i] = false;
    }
    g_staging_in = 0;
    g_staging_out = 0;
    if (g_resolve) { g_resolve->Release(); g_resolve = nullptr; }
    g_staging_w = 0;
    g_staging_h = 0;
    g_staging_fmt = DXGI_FORMAT_UNKNOWN;
}

void capture_dx11_frame(IDXGISwapChain* sc) {
    if (!g_frame || !sc || !g_d3d11_dev || !g_d3d11_ctx) return;

    ID3D11Texture2D* bb = nullptr;
    HRESULT hr = sc->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&bb));
    if (FAILED(hr) || !bb) {
        g_frame->last_hr = static_cast<uint32_t>(hr);
        return;
    }

    D3D11_TEXTURE2D_DESC desc{};
    bb->GetDesc(&desc);
    if (desc.Width == 0 || desc.Height == 0) {
        bb->Release();
        return;
    }

    if (!g_staging[0] || g_staging_w != desc.Width || g_staging_h != desc.Height || g_staging_fmt != desc.Format) {
        release_staging();
        D3D11_TEXTURE2D_DESC sd{};
        sd.Width = desc.Width;
        sd.Height = desc.Height;
        sd.MipLevels = 1;
        sd.ArraySize = 1;
        sd.Format = desc.Format;
        sd.SampleDesc.Count = 1;
        sd.Usage = D3D11_USAGE_STAGING;
        sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        uint64_t created = 0;
        for (uint64_t i = 0; i < kDx11StagingCount; ++i) {
            if (SUCCEEDED(g_d3d11_dev->CreateTexture2D(&sd, nullptr, &g_staging[i])) && g_staging[i]) {
                created++;
            } else {
                g_staging[i] = nullptr;
            }
        }
        if (created > 0) {
            g_staging_w = desc.Width;
            g_staging_h = desc.Height;
            g_staging_fmt = desc.Format;
            if (desc.SampleDesc.Count > 1) {
                D3D11_TEXTURE2D_DESC rd = sd;
                rd.Usage = D3D11_USAGE_DEFAULT;
                rd.CPUAccessFlags = 0;
                g_d3d11_dev->CreateTexture2D(&rd, nullptr, &g_resolve);
            }
            log_msg("Allocated %llu/%llu async DX11 staging surfaces (%ux%u fmt=%u, DO_NOT_WAIT)",
                    static_cast<unsigned long long>(created), static_cast<unsigned long long>(kDx11StagingCount),
                    desc.Width, desc.Height, static_cast<unsigned>(desc.Format));
        }
    }

    // 3-slot non-blocking async readback ring:
    // 1. Enqueue GPU copy into next free slot & flush.
    // 2. Scan backwards from newest submitted slot with D3D11_MAP_FLAG_DO_NOT_WAIT (ZERO GPU stall!).
    uint64_t active_cnt = 0;
    for (uint64_t i = 0; i < kDx11StagingCount; ++i) if (g_staging[i]) active_cnt++;

    if (active_cnt > 0) {
        uint64_t wr = g_staging_in % active_cnt;
        if (g_staging_busy[wr]) {
            D3D11_MAPPED_SUBRESOURCE drain{};
            if (SUCCEEDED(g_d3d11_ctx->Map(g_staging[wr], 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &drain))) {
                g_d3d11_ctx->Unmap(g_staging[wr], 0);
                g_staging_busy[wr] = false;
                if (g_staging_out + active_cnt <= g_staging_in) g_staging_out = g_staging_in + 1 - active_cnt;
            }
        }
        if (!g_staging_busy[wr]) {
            if (desc.SampleDesc.Count > 1 && g_resolve) {
                g_d3d11_ctx->ResolveSubresource(g_resolve, 0, bb, 0, desc.Format);
                g_d3d11_ctx->CopyResource(g_staging[wr], g_resolve);
            } else {
                g_d3d11_ctx->CopyResource(g_staging[wr], bb);
            }
            g_d3d11_ctx->Flush();
            g_staging_busy[wr] = true;
            g_staging_in++;
        }

        UINT map_flags = g_logged_first_frame ? D3D11_MAP_FLAG_DO_NOT_WAIT : 0u;
        for (uint64_t n = g_staging_in; n > g_staging_out; --n) {
            uint64_t idx = (n - 1) % active_cnt;
            if (!g_staging_busy[idx] || !g_staging[idx]) continue;
            D3D11_MAPPED_SUBRESOURCE mapped{};
            hr = g_d3d11_ctx->Map(g_staging[idx], 0, D3D11_MAP_READ, map_flags, &mapped);
            if (FAILED(hr) || !mapped.pData) continue;

            UINT cw = desc.Width <= VC_IPC_MAX_W ? desc.Width : VC_IPC_MAX_W;
            UINT ch = desc.Height <= VC_IPC_MAX_H ? desc.Height : VC_IPC_MAX_H;
            int32_t slot = (g_frame->active_slot ^ 1) & 1;
            uint8_t* dst = g_frame->pixels[slot];
            const uint8_t* src = static_cast<const uint8_t*>(mapped.pData);

            bool is_bgra = (desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM ||
                            desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB ||
                            desc.Format == DXGI_FORMAT_B8G8R8X8_UNORM ||
                            desc.Format == DXGI_FORMAT_B8G8R8X8_UNORM_SRGB);
            bool is_r10 = (desc.Format == DXGI_FORMAT_R10G10B10A2_UNORM);
            const __m128i vMaskG  = _mm_set1_epi32(0x0000FF00);
            const __m128i vMaskRB = _mm_set1_epi32(0x00FF00FF);
            const __m128i vAlpha  = _mm_set1_epi32(static_cast<int>(0xFF000000u));

            for (UINT y = 0; y < ch; ++y) {
                UINT sy = (ch == desc.Height) ? y : (y * desc.Height) / ch;
                const uint32_t* s32 = reinterpret_cast<const uint32_t*>(src + static_cast<size_t>(sy) * mapped.RowPitch);
                uint32_t* d32 = reinterpret_cast<uint32_t*>(dst + static_cast<size_t>(y) * cw * 4u);
                if (cw == desc.Width) {
                    if (is_bgra) {
                        UINT x = 0;
                        for (; x + 4u <= cw; x += 4u) {
                            __m128i p  = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s32 + x));
                            __m128i rb = _mm_and_si128(p, vMaskRB);
                            __m128i sw = _mm_or_si128(_mm_slli_epi32(rb, 16), _mm_srli_epi32(rb, 16));
                            __m128i out = _mm_or_si128(_mm_or_si128(_mm_and_si128(sw, vMaskRB), _mm_and_si128(p, vMaskG)), vAlpha);
                            _mm_storeu_si128(reinterpret_cast<__m128i*>(d32 + x), out);
                        }
                        for (; x < cw; ++x) {
                            uint32_t p = s32[x];
                            d32[x] = ((p & 0x00FF0000u) >> 16) | (p & 0x0000FF00u) | ((p & 0x000000FFu) << 16) | 0xFF000000u;
                        }
                    } else if (is_r10) {
                        for (UINT x = 0; x < cw; ++x) {
                            uint32_t p = s32[x];
                            uint32_t r = (p & 0x3FFu) >> 2;
                            uint32_t g = ((p >> 10) & 0x3FFu) >> 2;
                            uint32_t b = ((p >> 20) & 0x3FFu) >> 2;
                            d32[x] = r | (g << 8) | (b << 16) | 0xFF000000u;
                        }
                    } else {
                        UINT x = 0;
                        for (; x + 4u <= cw; x += 4u) {
                            __m128i p = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s32 + x));
                            _mm_storeu_si128(reinterpret_cast<__m128i*>(d32 + x), _mm_or_si128(p, vAlpha));
                        }
                        for (; x < cw; ++x) {
                            d32[x] = s32[x] | 0xFF000000u;
                        }
                    }
                } else {
                    for (UINT x = 0; x < cw; ++x) {
                        UINT sx = (x * desc.Width) / cw;
                        uint32_t p = s32[sx];
                        if (is_bgra) {
                            d32[x] = ((p & 0x00FF0000u) >> 16) | (p & 0x0000FF00u) | ((p & 0x000000FFu) << 16) | 0xFF000000u;
                        } else {
                            d32[x] = p | 0xFF000000u;
                        }
                    }
                }
            }
            g_d3d11_ctx->Unmap(g_staging[idx], 0);
            for (uint64_t k = g_staging_out; k < n; ++k) g_staging_busy[k % active_cnt] = false;
            g_staging_out = n;

            g_frame->slot_w[slot] = cw;
            g_frame->slot_h[slot] = ch;
            g_frame->capture_method = 11;
            g_frame->last_hr = 0;
            g_frame->frame_count = ++g_frame_counter;
            MemoryBarrier();
            g_frame->active_slot = slot;
            g_frame->vc_ready = 1;
            InterlockedIncrement(reinterpret_cast<volatile LONG*>(&g_frame->write_seq));

            if (!g_logged_first_frame) {
                g_logged_first_frame = true;
                log_msg("First DX11 frame captured: %ux%u fmt=%u pitch=%u", cw, ch,
                        static_cast<unsigned>(desc.Format), mapped.RowPitch);
            }
            break;
        }
    }

    bb->Release();
}

void pace_frame() {
    int eff_fps = g_fps_limit;
    if (g_input) {
        uint32_t dyn = g_input->reserved[0];
        if (dyn == 999u) eff_fps = 0;
        else if (dyn >= 10u && dyn <= 240u) eff_fps = static_cast<int>(dyn);
    }
    if (eff_fps <= 0 || g_qpc_freq.QuadPart <= 0) return;
    double target_s = 1.0 / static_cast<double>(eff_fps);
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    if (g_last_present_qpc.QuadPart == 0) {
        g_last_present_qpc = now;
        return;
    }
    double elapsed_s = static_cast<double>(now.QuadPart - g_last_present_qpc.QuadPart) / static_cast<double>(g_qpc_freq.QuadPart);
    while (elapsed_s < target_s) {
        double rem_ms = (target_s - elapsed_s) * 1000.0;
        if (rem_ms > 2.0) Sleep(1);
        else SwitchToThread();
        QueryPerformanceCounter(&now);
        elapsed_s = static_cast<double>(now.QuadPart - g_last_present_qpc.QuadPart) / static_cast<double>(g_qpc_freq.QuadPart);
    }
    if (elapsed_s > target_s * 2.0) g_last_present_qpc = now;
    else g_last_present_qpc.QuadPart += static_cast<LONGLONG>(target_s * static_cast<double>(g_qpc_freq.QuadPart));
}

void on_before_present(IDXGISwapChain* self) {
    if (self != g_swapchain) return;
    if (g_frame && g_frame->vc_shutdown_req != 0) {
        log_msg("Shutdown requested via IPC, exiting cleanly");
        release_staging();
        ExitProcess(0);
    }
    if (g_lock_init) EnterCriticalSection(&g_lock);
    capture_dx11_frame(self);
    if (g_lock_init) LeaveCriticalSection(&g_lock);
    sync_input_messages();
}

HRESULT WINAPI hook_Present(IDXGISwapChain* self, UINT sync, UINT flags) {
    on_before_present(self);
    HRESULT hr = g_orig_Present ? g_orig_Present(self, 0, flags) : S_OK;
    if (self == g_swapchain) pace_frame();
    return hr;
}

HRESULT WINAPI hook_Present1(IDXGISwapChain1* self, UINT sync, UINT flags, const DXGI_PRESENT_PARAMETERS* params) {
    on_before_present(self);
    HRESULT hr = g_orig_Present1 ? g_orig_Present1(self, 0, flags, params) : S_OK;
    if (self == g_swapchain) pace_frame();
    return hr;
}

HRESULT WINAPI hook_ResizeBuffers(IDXGISwapChain* self, UINT count, UINT w, UINT h, DXGI_FORMAT fmt, UINT flags) {
    if (self == g_swapchain) {
        if (g_lock_init) EnterCriticalSection(&g_lock);
        release_staging();
        if (g_lock_init) LeaveCriticalSection(&g_lock);
        if (g_game_hwnd && w > 0 && h > 0) prepare_hidden_window(g_game_hwnd, w, h);
    }
    return g_orig_ResizeBuffers ? g_orig_ResizeBuffers(self, count, w, h, fmt, flags) : S_OK;
}

void attach_swapchain(IUnknown* pDevice, HWND hwnd, UINT w, UINT h, IDXGISwapChain* sc) {
    if (!sc) return;
    ensure_ipc();
    install_user32_iat_hooks();
    if (hwnd) prepare_hidden_window(hwnd, w, h);

    if (pDevice) {
        ID3D11Device* d11 = nullptr;
        if (SUCCEEDED(pDevice->QueryInterface(__uuidof(ID3D11Device), reinterpret_cast<void**>(&d11))) && d11) {
            if (g_d3d11_ctx) { g_d3d11_ctx->Release(); g_d3d11_ctx = nullptr; }
            if (g_d3d11_dev) { g_d3d11_dev->Release(); g_d3d11_dev = nullptr; }
            g_d3d11_dev = d11;
            g_d3d11_dev->GetImmediateContext(&g_d3d11_ctx);
            IDXGIDevice* dxgi_dev = nullptr;
            if (SUCCEEDED(g_d3d11_dev->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgi_dev))) && dxgi_dev) {
                dxgi_dev->SetGPUThreadPriority(7);
                dxgi_dev->Release();
            }
        }
    }

    g_swapchain = sc;
    void* o = patch_vtable_slot(sc, 8, reinterpret_cast<void*>(hook_Present));
    if (o && o != reinterpret_cast<void*>(hook_Present) && !g_orig_Present) {
        g_orig_Present = reinterpret_cast<PFN_Present>(o);
    }
    o = patch_vtable_slot(sc, 13, reinterpret_cast<void*>(hook_ResizeBuffers));
    if (o && o != reinterpret_cast<void*>(hook_ResizeBuffers) && !g_orig_ResizeBuffers) {
        g_orig_ResizeBuffers = reinterpret_cast<PFN_ResizeBuffers>(o);
    }
    IDXGISwapChain1* sc1 = nullptr;
    if (SUCCEEDED(sc->QueryInterface(__uuidof(IDXGISwapChain1), reinterpret_cast<void**>(&sc1))) && sc1) {
        o = patch_vtable_slot(sc1, 22, reinterpret_cast<void*>(hook_Present1));
        if (o && o != reinterpret_cast<void*>(hook_Present1) && !g_orig_Present1) {
            g_orig_Present1 = reinterpret_cast<PFN_Present1>(o);
        }
        sc1->Release();
    }

    if (!g_input_pump_started) {
        g_input_pump_started = true;
        HANDLE th = CreateThread(nullptr, 0, input_pump_thread, nullptr, 0, nullptr);
        if (th) CloseHandle(th);
    }
    log_msg("Attached DX11 SwapChain=%p hwnd=%p size=%ux%u dev=%p", sc, hwnd, w, h, g_d3d11_dev);
}

HRESULT WINAPI hook_CreateSwapChain(IDXGIFactory* self, IUnknown* pDevice, DXGI_SWAP_CHAIN_DESC* pDesc, IDXGISwapChain** ppSC) {
    HWND hwnd = nullptr;
    UINT w = 960, h = 540;
    if (pDesc) {
        pDesc->Windowed = TRUE;
        hwnd = pDesc->OutputWindow;
        w = pDesc->BufferDesc.Width;
        h = pDesc->BufferDesc.Height;
        if (hwnd) prepare_hidden_window(hwnd, w, h);
    }
    HRESULT hr = g_orig_CreateSwapChain(self, pDevice, pDesc, ppSC);
    if (SUCCEEDED(hr) && ppSC && *ppSC) {
        attach_swapchain(pDevice, hwnd, w, h, *ppSC);
    }
    return hr;
}

HRESULT WINAPI hook_CreateSwapChainForHwnd(IDXGIFactory2* self, IUnknown* pDevice, HWND hWnd,
                                           const DXGI_SWAP_CHAIN_DESC1* pDesc,
                                           const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* pFsDesc,
                                           IDXGIOutput* pRestrict, IDXGISwapChain1** ppSC) {
    DXGI_SWAP_CHAIN_FULLSCREEN_DESC fs_local{};
    const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* use_fs = pFsDesc;
    if (pFsDesc) {
        fs_local = *pFsDesc;
        fs_local.Windowed = TRUE;
        use_fs = &fs_local;
    }
    UINT w = pDesc ? pDesc->Width : 960;
    UINT h = pDesc ? pDesc->Height : 540;
    if (hWnd) prepare_hidden_window(hWnd, w, h);
    HRESULT hr = g_orig_CreateSwapChainForHwnd(self, pDevice, hWnd, pDesc, use_fs, pRestrict, ppSC);
    if (SUCCEEDED(hr) && ppSC && *ppSC) {
        attach_swapchain(pDevice, hWnd, w, h, *ppSC);
    }
    return hr;
}

void hook_factory(void* factory_obj) {
    if (!factory_obj || !is_embedded()) return;
    ensure_ipc();
    install_user32_iat_hooks();

    auto* unk = static_cast<IUnknown*>(factory_obj);
    IDXGIFactory* f0 = nullptr;
    if (SUCCEEDED(unk->QueryInterface(__uuidof(IDXGIFactory), reinterpret_cast<void**>(&f0))) && f0) {
        void* o = patch_vtable_slot(f0, 10, reinterpret_cast<void*>(hook_CreateSwapChain));
        if (o && o != reinterpret_cast<void*>(hook_CreateSwapChain) && !g_orig_CreateSwapChain) {
            g_orig_CreateSwapChain = reinterpret_cast<PFN_CreateSwapChain>(o);
        }
        f0->Release();
    }
    IDXGIFactory2* f2 = nullptr;
    if (SUCCEEDED(unk->QueryInterface(__uuidof(IDXGIFactory2), reinterpret_cast<void**>(&f2))) && f2) {
        void* o = patch_vtable_slot(f2, 15, reinterpret_cast<void*>(hook_CreateSwapChainForHwnd));
        if (o && o != reinterpret_cast<void*>(hook_CreateSwapChainForHwnd) && !g_orig_CreateSwapChainForHwnd) {
            g_orig_CreateSwapChainForHwnd = reinterpret_cast<PFN_CreateSwapChainForHwnd>(o);
        }
        f2->Release();
    }
}

HRESULT forward_generic(const char* name, void* a, void* b, void* c, void* d, void* e, void* f) {
    ensure_real_dxgi();
    if (!g_real_dxgi) return E_FAIL;
    auto fn = reinterpret_cast<PFN_Generic6>(GetProcAddress(g_real_dxgi, name));
    return fn ? fn(a, b, c, d, e, f) : E_NOTIMPL;
}

} // namespace

extern "C" {

HRESULT WINAPI CreateDXGIFactory(REFIID riid, void** ppFactory) {
    ensure_real_dxgi();
    if (!g_real_CreateDXGIFactory) return E_FAIL;
    HRESULT hr = g_real_CreateDXGIFactory(riid, ppFactory);
    if (SUCCEEDED(hr) && ppFactory && *ppFactory) hook_factory(*ppFactory);
    return hr;
}

HRESULT WINAPI CreateDXGIFactory1(REFIID riid, void** ppFactory) {
    ensure_real_dxgi();
    if (!g_real_CreateDXGIFactory1) return E_FAIL;
    HRESULT hr = g_real_CreateDXGIFactory1(riid, ppFactory);
    if (SUCCEEDED(hr) && ppFactory && *ppFactory) hook_factory(*ppFactory);
    return hr;
}

HRESULT WINAPI CreateDXGIFactory2(UINT Flags, REFIID riid, void** ppFactory) {
    ensure_real_dxgi();
    if (!g_real_CreateDXGIFactory2) return E_FAIL;
    HRESULT hr = g_real_CreateDXGIFactory2(Flags, riid, ppFactory);
    if (SUCCEEDED(hr) && ppFactory && *ppFactory) hook_factory(*ppFactory);
    return hr;
}

HRESULT WINAPI DXGIGetDebugInterface1(UINT Flags, REFIID riid, void** pDebug) {
    ensure_real_dxgi();
    return g_real_DXGIGetDebugInterface1 ? g_real_DXGIGetDebugInterface1(Flags, riid, pDebug) : E_NOTIMPL;
}

HRESULT WINAPI DXGIDeclareAdapterRemovalSupport(void) {
    ensure_real_dxgi();
    return g_real_DXGIDeclareAdapterRemovalSupport ? g_real_DXGIDeclareAdapterRemovalSupport() : S_OK;
}

HRESULT WINAPI DXGIDisableVBlankVirtualization(void) { return forward_generic("DXGIDisableVBlankVirtualization", 0,0,0,0,0,0); }
HRESULT WINAPI DXGID3D10CreateDevice(void* a, void* b, void* c, void* d, void* e, void* f) { return forward_generic("DXGID3D10CreateDevice", a,b,c,d,e,f); }
HRESULT WINAPI DXGID3D10CreateLayeredDevice(void* a, void* b, void* c, void* d, void* e) { return forward_generic("DXGID3D10CreateLayeredDevice", a,b,c,d,e,0); }
HRESULT WINAPI DXGID3D10GetLayeredDeviceSize(void* a, void* b) { return forward_generic("DXGID3D10GetLayeredDeviceSize", a,b,0,0,0,0); }
HRESULT WINAPI DXGID3D10RegisterLayers(void* a, void* b) { return forward_generic("DXGID3D10RegisterLayers", a,b,0,0,0,0); }
HRESULT WINAPI ApplyCompatResolutionQuirking(void* a, void* b) { return forward_generic("ApplyCompatResolutionQuirking", a,b,0,0,0,0); }
HRESULT WINAPI CompatString(void* a, void* b, void* c, void* d) { return forward_generic("CompatString", a,b,c,d,0,0); }
HRESULT WINAPI CompatValue(void* a, void* b) { return forward_generic("CompatValue", a,b,0,0,0,0); }
HRESULT WINAPI SetAppCompatStringPointer(void* a, void* b) { return forward_generic("SetAppCompatStringPointer", a,b,0,0,0,0); }
HRESULT WINAPI UpdateHMDEmulationStatus(void* a) { return forward_generic("UpdateHMDEmulationStatus", a,0,0,0,0,0); }
HRESULT WINAPI DXGIReportAdapterConfiguration(void* a) { return forward_generic("DXGIReportAdapterConfiguration", a,0,0,0,0,0); }
HRESULT WINAPI DXGIDumpJournal(void* a) { return forward_generic("DXGIDumpJournal", a,0,0,0,0,0); }
HRESULT WINAPI PIXBeginCapture(void* a, void* b) { return forward_generic("PIXBeginCapture", a,b,0,0,0,0); }
HRESULT WINAPI PIXEndCapture(void) { return forward_generic("PIXEndCapture", 0,0,0,0,0,0); }
HRESULT WINAPI PIXGetCaptureState(void) { return forward_generic("PIXGetCaptureState", 0,0,0,0,0,0); }

BOOL APIENTRY DllMain(HMODULE hMod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hMod);
        InitializeCriticalSection(&g_lock);
        g_lock_init = true;
        InitializeCriticalSection(&g_inp_lock);
        g_inp_lock_init = true;
        bool emb = is_embedded();
        if (emb) {
            SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
            QueryPerformanceFrequency(&g_qpc_freq);
            timeBeginPeriod(1);
            g_timer_period_set = true;
            log_msg("dxgi.dll ATTACH embedded=1 (HIGH_PRIORITY_CLASS)");
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_timer_period_set) { timeEndPeriod(1); g_timer_period_set = false; }
        release_staging();
        if (g_d3d11_ctx) { g_d3d11_ctx->Release(); g_d3d11_ctx = nullptr; }
        if (g_d3d11_dev) { g_d3d11_dev->Release(); g_d3d11_dev = nullptr; }
        if (g_frame) { UnmapViewOfFile(g_frame); g_frame = nullptr; }
        if (g_input) { UnmapViewOfFile(g_input); g_input = nullptr; }
        if (g_frame_map) { CloseHandle(g_frame_map); g_frame_map = nullptr; }
        if (g_input_map) { CloseHandle(g_input_map); g_input_map = nullptr; }
        if (g_inp_lock_init) { DeleteCriticalSection(&g_inp_lock); g_inp_lock_init = false; }
        if (g_lock_init) { DeleteCriticalSection(&g_lock); g_lock_init = false; }
    }
    return TRUE;
}

} // extern "C"
