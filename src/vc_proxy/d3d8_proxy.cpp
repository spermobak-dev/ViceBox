#include <windows.h>
#include <mmsystem.h>
#include <emmintrin.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../common/vc_ipc.h"

namespace {

// Minimal Direct3D 8 definitions (matches d3d8.h binary layout on x86)
constexpr DWORD D3DFMT_A8R8G8B8 = 21;
constexpr DWORD D3DFMT_X8R8G8B8 = 22;
constexpr DWORD D3DFMT_R5G6B5   = 23;
constexpr DWORD D3DFMT_X1R5G5B5 = 24;
constexpr DWORD D3DFMT_A1R5G5B5 = 25;
constexpr DWORD D3DFMT_D24S8    = 75;
constexpr DWORD D3DFMT_D24X8    = 77;
constexpr DWORD D3DFMT_D16      = 80;
constexpr DWORD D3DSWAPEFFECT_DISCARD = 1;
constexpr DWORD D3DPRESENTFLAG_LOCKABLE_BACKBUFFER = 1;
constexpr DWORD D3DLOCK_READONLY = 0x00000010;
constexpr DWORD D3DBACKBUFFER_TYPE_MONO = 0;

struct D3DDISPLAYMODE8 {
    UINT Width;
    UINT Height;
    UINT RefreshRate;
    DWORD Format;
};

struct D3DPRESENT_PARAMETERS8 {
    UINT BackBufferWidth;
    UINT BackBufferHeight;
    DWORD BackBufferFormat;
    UINT BackBufferCount;
    DWORD MultiSampleType;
    DWORD SwapEffect;
    HWND hDeviceWindow;
    BOOL Windowed;
    BOOL EnableAutoDepthStencil;
    DWORD AutoDepthStencilFormat;
    DWORD Flags;
    UINT FullScreen_RefreshRateInHz;
    UINT FullScreen_PresentationInterval;
};

struct D3DSURFACE_DESC8 {
    DWORD Format;
    DWORD Type;
    DWORD Usage;
    DWORD Pool;
    UINT Size;
    DWORD MultiSampleType;
    UINT Width;
    UINT Height;
};

struct D3DLOCKED_RECT8 {
    INT Pitch;
    void* pBits;
};

struct IDirect3DSurface8;
struct IDirect3DDevice8;
struct IDirect3D8;

typedef HRESULT (WINAPI *PFN_QueryInterface)(void*, REFIID, void**);
typedef ULONG   (WINAPI *PFN_AddRef)(void*);
typedef ULONG   (WINAPI *PFN_Release)(void*);

typedef UINT    (WINAPI *PFN_GetAdapterModeCount)(IDirect3D8*, UINT);
typedef HRESULT (WINAPI *PFN_EnumAdapterModes)(IDirect3D8*, UINT, UINT, D3DDISPLAYMODE8*);
typedef HRESULT (WINAPI *PFN_GetAdapterDisplayMode)(IDirect3D8*, UINT, D3DDISPLAYMODE8*);
typedef HRESULT (WINAPI *PFN_CheckDeviceType)(IDirect3D8*, UINT, DWORD, DWORD, DWORD, BOOL);
typedef HRESULT (WINAPI *PFN_CheckDepthStencilMatch)(IDirect3D8*, UINT, DWORD, DWORD, DWORD, DWORD);
typedef HRESULT (WINAPI *PFN_CreateDevice)(IDirect3D8*, UINT, DWORD, HWND, DWORD, D3DPRESENT_PARAMETERS8*, IDirect3DDevice8**);

typedef HRESULT (WINAPI *PFN_Reset)(IDirect3DDevice8*, D3DPRESENT_PARAMETERS8*);
typedef HRESULT (WINAPI *PFN_Present)(IDirect3DDevice8*, const RECT*, const RECT*, HWND, const RGNDATA*);
typedef HRESULT (WINAPI *PFN_GetBackBuffer)(IDirect3DDevice8*, UINT, DWORD, IDirect3DSurface8**);
typedef HRESULT (WINAPI *PFN_CreateImageSurface)(IDirect3DDevice8*, UINT, UINT, DWORD, IDirect3DSurface8**);
typedef HRESULT (WINAPI *PFN_CopyRects)(IDirect3DDevice8*, IDirect3DSurface8*, const RECT*, UINT, IDirect3DSurface8*, const POINT*);

typedef HRESULT (WINAPI *PFN_SurfaceGetDesc)(IDirect3DSurface8*, D3DSURFACE_DESC8*);
typedef HRESULT (WINAPI *PFN_SurfaceLockRect)(IDirect3DSurface8*, D3DLOCKED_RECT8*, const RECT*, DWORD);
typedef HRESULT (WINAPI *PFN_SurfaceUnlockRect)(IDirect3DSurface8*);

typedef IDirect3D8* (WINAPI *PFN_Direct3DCreate8)(UINT);
typedef void        (WINAPI *PFN_DebugSetMute)(BOOL);
typedef INT         (WINAPI *PFN_EnableMaxShim)(INT);
typedef HRESULT     (WINAPI *PFN_ValidatePixelShader)(const DWORD*, const void*, BOOL, char**);
typedef HRESULT     (WINAPI *PFN_ValidateVertexShader)(const DWORD*, const DWORD*, const void*, BOOL, char**);

// Global state
INIT_ONCE g_d3d8_init_once = INIT_ONCE_STATIC_INIT;
HMODULE g_real_d3d8 = nullptr;
PFN_Direct3DCreate8 g_real_Direct3DCreate8 = nullptr;
PFN_DebugSetMute g_real_DebugSetMute = nullptr;
PFN_EnableMaxShim g_real_EnableMaxShim = nullptr;
PFN_ValidatePixelShader g_real_ValidatePixelShader = nullptr;
PFN_ValidateVertexShader g_real_ValidateVertexShader = nullptr;

bool g_embedded = false;
bool g_embedded_checked = false;

HANDLE g_frame_map = nullptr;
HANDLE g_input_map = nullptr;
VcFrameShm* g_frame = nullptr;
VcInputShm* g_input = nullptr;

PFN_GetAdapterModeCount g_orig_GetAdapterModeCount = nullptr;
PFN_EnumAdapterModes g_orig_EnumAdapterModes = nullptr;
PFN_CheckDeviceType g_orig_CheckDeviceType = nullptr;
PFN_CreateDevice g_orig_CreateDevice = nullptr;
PFN_Release g_orig_DeviceRelease = nullptr;
PFN_Reset g_orig_Reset = nullptr;
PFN_Present g_orig_Present = nullptr;

IDirect3DDevice8* g_vc_device = nullptr;
IDirect3DSurface8* g_staging = nullptr;
UINT g_staging_w = 0;
UINT g_staging_h = 0;
DWORD g_staging_fmt = 0;

// Per-5s D3D8 capture/present telemetry
LARGE_INTEGER g_perf_start_qpc{};
uint32_t g_perf_frames = 0;
uint64_t g_perf_copy_us = 0;
uint64_t g_perf_lock_us = 0;
uint64_t g_perf_present_us = 0;
uint64_t g_perf_max_frame_us = 0;

HWND g_vc_hwnd = nullptr;
WNDPROC g_orig_wndproc = nullptr;
bool g_wndproc_unicode = false;
bool g_iat_installed = false;
CRITICAL_SECTION g_lock;
bool g_lock_init = false;
CRITICAL_SECTION g_kbd_lock;
bool g_kbd_lock_init = false;
uint8_t g_prev_vc_vk[256] = {};
uint8_t g_prev_vc_mb[3] = {};
bool g_kbd_pump_started = false;
bool g_fg_msg_sent = false;
bool g_logged_first_key = false;
uint32_t g_frame_counter = 0;
bool g_logged_first_frame = false;
int g_fps_limit = 30;
LARGE_INTEGER g_qpc_freq{};
LARGE_INTEGER g_last_present_qpc{};
bool g_timer_period_set = false;

void log_msg(const char* fmt, ...) {
    char path[MAX_PATH] = {};
    DWORD n = GetTempPathA(MAX_PATH, path);
    if (n == 0 || n >= MAX_PATH - 32) return;
    lstrcatA(path, "mod4vc_d3d8.log");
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

BOOL CALLBACK load_real_d3d8(PINIT_ONCE, PVOID, PVOID*) {
    wchar_t sysdir[MAX_PATH] = {};
    UINT len = GetSystemWow64DirectoryW(sysdir, MAX_PATH);
    if (len == 0 || len >= MAX_PATH - 16) {
        len = GetSystemDirectoryW(sysdir, MAX_PATH);
    }
    if (len > 0 && len < MAX_PATH - 16) {
        wcscat(sysdir, L"\\d3d8.dll");
        g_real_d3d8 = LoadLibraryW(sysdir);
    }
    if (g_real_d3d8) {
        g_real_Direct3DCreate8 = reinterpret_cast<PFN_Direct3DCreate8>(GetProcAddress(g_real_d3d8, "Direct3DCreate8"));
        g_real_DebugSetMute = reinterpret_cast<PFN_DebugSetMute>(GetProcAddress(g_real_d3d8, "DebugSetMute"));
        g_real_EnableMaxShim = reinterpret_cast<PFN_EnableMaxShim>(GetProcAddress(g_real_d3d8, "Direct3D8EnableMaximizedWindowedModeShim"));
        g_real_ValidatePixelShader = reinterpret_cast<PFN_ValidatePixelShader>(GetProcAddress(g_real_d3d8, "ValidatePixelShader"));
        g_real_ValidateVertexShader = reinterpret_cast<PFN_ValidateVertexShader>(GetProcAddress(g_real_d3d8, "ValidateVertexShader"));
    }
    return TRUE;
}

void ensure_real_d3d8() {
    InitOnceExecuteOnce(&g_d3d8_init_once, load_real_d3d8, nullptr, nullptr);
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
    void** vtbl = *reinterpret_cast<void***>(obj);
    if (vtbl[index] == detour) return detour;
    DWORD old_prot = 0;
    if (!VirtualProtect(&vtbl[index], sizeof(void*), PAGE_EXECUTE_READWRITE, &old_prot)) {
        return nullptr;
    }
    void* orig = vtbl[index];
    vtbl[index] = detour;
    VirtualProtect(&vtbl[index], sizeof(void*), old_prot, &old_prot);
    return orig;
}

// --- Focus / Cursor / KeyState IAT hooks ---
HWND WINAPI hook_GetForegroundWindow() {
    return g_vc_hwnd ? g_vc_hwnd : GetDesktopWindow();
}
HWND WINAPI hook_GetActiveWindow() {
    return g_vc_hwnd ? g_vc_hwnd : nullptr;
}
BOOL WINAPI hook_SetForegroundWindow(HWND) { return TRUE; }
int WINAPI hook_ShowCursor(BOOL) { return 0; }
BOOL WINAPI hook_ClipCursor(const RECT*) { return TRUE; }
BOOL WINAPI hook_SetCursorPos(int, int) { return TRUE; }
BOOL WINAPI hook_IsIconic(HWND) { return FALSE; }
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

bool is_extended_vk(int vk) {
    switch (vk) {
        case VK_UP: case VK_DOWN: case VK_LEFT: case VK_RIGHT:
        case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT:
        case VK_INSERT: case VK_DELETE: case VK_DIVIDE:
        case VK_RCONTROL: case VK_RMENU:
            return true;
        default:
            return false;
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
        case VK_INSERT:   return 0x52;
        case VK_DELETE:   return 0x53;
        case VK_HOME:     return 0x47;
        case VK_END:      return 0x4F;
        case VK_PRIOR:    return 0x49;
        case VK_NEXT:     return 0x51;
        default: {
            UINT sc = MapVirtualKeyA(static_cast<UINT>(vk), MAPVK_VK_TO_VSC);
            return sc & 0xFFu;
        }
    }
}

void post_vc_key_event(HWND hwnd, int vk, bool down) {
    int msg_vk = vk;
    bool is_sys = false;
    if (vk == VK_LSHIFT || vk == VK_RSHIFT) {
        msg_vk = VK_SHIFT;
    } else if (vk == VK_LCONTROL || vk == VK_RCONTROL) {
        msg_vk = VK_CONTROL;
    } else if (vk == VK_LMENU || vk == VK_RMENU) {
        msg_vk = VK_MENU;
        is_sys = true;
    }
    UINT sc = vk_to_scancode_fallback(vk);
    bool ext = is_extended_vk(vk);
    LPARAM lp = static_cast<LPARAM>(1u | ((sc & 0xFFu) << 16) | (ext ? (1u << 24) : 0u));
    if (!down) {
        lp |= static_cast<LPARAM>(0xC0000000u);
    }
    UINT msg = is_sys ? (down ? WM_SYSKEYDOWN : WM_SYSKEYUP) : (down ? WM_KEYDOWN : WM_KEYUP);
    PostMessageA(hwnd, msg, static_cast<WPARAM>(msg_vk), lp);
    if (!g_logged_first_key && down) {
        g_logged_first_key = true;
        log_msg("First keyboard WM_KEYDOWN forwarded to gta-vc.exe: vk=0x%02X msg_vk=0x%02X sc=0x%02X ext=%d",
                vk, msg_vk, sc, ext ? 1 : 0);
    }
}

void sync_vc_keyboard_messages() {
    if (!g_kbd_lock_init) return;
    HWND hwnd = g_vc_hwnd;
    if (!hwnd || !IsWindow(hwnd)) return;

    // Fast lock-free skip when kbd_pump_thread is already pumping
    if (!TryEnterCriticalSection(&g_kbd_lock)) return;
    if (!g_fg_msg_sent) {
        g_fg_msg_sent = true;
        PostMessageA(hwnd, WM_ACTIVATEAPP, TRUE, 0);
        PostMessageA(hwnd, WM_ACTIVATE, WA_ACTIVE, 0);
        PostMessageA(hwnd, WM_SETFOCUS, 0, 0);
    }

    uint8_t cur[256] = {};
    if (g_input && g_input->active) {
        memcpy(cur, g_input->vk_keys, 256);
        if ((cur[VK_SHIFT] & 0x80) && !((cur[VK_LSHIFT] | cur[VK_RSHIFT]) & 0x80)) {
            cur[VK_LSHIFT] = 0x80;
        }
        if ((cur[VK_CONTROL] & 0x80) && !((cur[VK_LCONTROL] | cur[VK_RCONTROL]) & 0x80)) {
            cur[VK_LCONTROL] = 0x80;
        }
        if ((cur[VK_MENU] & 0x80) && !((cur[VK_LMENU] | cur[VK_RMENU]) & 0x80)) {
            cur[VK_LMENU] = 0x80;
        }
    }

    for (int vk = 8; vk < 256; ++vk) {
        if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU) continue;
        uint8_t state = (cur[vk] & 0x80) ? 0x80 : 0x00;
        if (state != g_prev_vc_vk[vk]) {
            post_vc_key_event(hwnd, vk, state != 0);
            g_prev_vc_vk[vk] = state;
        }
    }

    // Also mirror mouse button transitions as Win32 messages (supports menus & WndProc handlers)
    uint8_t cur_mb[3] = {};
    if (g_input && g_input->active) {
        for (int b = 0; b < 3; ++b) cur_mb[b] = (g_input->mouse_buttons[b] & 0x80) ? 0x80 : 0x00;
    }
    static constexpr UINT kDownMsg[3] = { WM_LBUTTONDOWN, WM_RBUTTONDOWN, WM_MBUTTONDOWN };
    static constexpr UINT kUpMsg[3]   = { WM_LBUTTONUP,   WM_RBUTTONUP,   WM_MBUTTONUP };
    static constexpr WPARAM kMkFlag[3] = { MK_LBUTTON, MK_RBUTTON, MK_MBUTTON };
    LPARAM mpos = MAKELPARAM(320, 240);
    for (int b = 0; b < 3; ++b) {
        if (cur_mb[b] != g_prev_vc_mb[b]) {
            WPARAM wf = 0;
            if (cur_mb[0]) wf |= MK_LBUTTON;
            if (cur_mb[1]) wf |= MK_RBUTTON;
            if (cur_mb[2]) wf |= MK_MBUTTON;
            PostMessageA(hwnd, cur_mb[b] ? kDownMsg[b] : kUpMsg[b], cur_mb[b] ? (wf | kMkFlag[b]) : wf, mpos);
            g_prev_vc_mb[b] = cur_mb[b];
        }
    }
    LeaveCriticalSection(&g_kbd_lock);
}

DWORD WINAPI kbd_pump_thread(LPVOID) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    while (true) {
        if (g_frame && g_frame->vc_shutdown_req != 0) break;
        if (g_frame && g_frame->vc_ready != 0) {
            sync_vc_keyboard_messages();
        }
        Sleep(2);
    }
    return 0;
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

void install_user32_iat_hooks() {
    if (g_iat_installed) return;
    g_iat_installed = true;
    HMODULE exe = GetModuleHandleA(nullptr);
    int count = 0;
    count += patch_iat_entry(exe, "USER32.dll", "GetForegroundWindow", reinterpret_cast<void*>(hook_GetForegroundWindow));
    count += patch_iat_entry(exe, "USER32.dll", "GetActiveWindow", reinterpret_cast<void*>(hook_GetActiveWindow));
    count += patch_iat_entry(exe, "USER32.dll", "SetForegroundWindow", reinterpret_cast<void*>(hook_SetForegroundWindow));
    count += patch_iat_entry(exe, "USER32.dll", "ShowCursor", reinterpret_cast<void*>(hook_ShowCursor));
    count += patch_iat_entry(exe, "USER32.dll", "ClipCursor", reinterpret_cast<void*>(hook_ClipCursor));
    count += patch_iat_entry(exe, "USER32.dll", "SetCursorPos", reinterpret_cast<void*>(hook_SetCursorPos));
    count += patch_iat_entry(exe, "USER32.dll", "IsIconic", reinterpret_cast<void*>(hook_IsIconic));
    count += patch_iat_entry(exe, "USER32.dll", "GetAsyncKeyState", reinterpret_cast<void*>(hook_GetAsyncKeyState));
    count += patch_iat_entry(exe, "USER32.dll", "GetKeyState", reinterpret_cast<void*>(hook_GetKeyState));
    count += patch_iat_entry(exe, "USER32.dll", "GetKeyboardState", reinterpret_cast<void*>(hook_GetKeyboardState));
    log_msg("Installed %d user32 IAT hooks", count);
}

LRESULT CALLBACK vc_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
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
    if (g_vc_hwnd != hwnd) {
        g_vc_hwnd = hwnd;
        g_wndproc_unicode = (IsWindowUnicode(hwnd) != FALSE);
        LONG_PTR prev = g_wndproc_unicode
            ? SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(vc_wndproc))
            : SetWindowLongPtrA(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(vc_wndproc));
        if (prev && reinterpret_cast<WNDPROC>(prev) != vc_wndproc) {
            g_orig_wndproc = reinterpret_cast<WNDPROC>(prev);
        }
    }
    LONG_PTR style = GetWindowLongPtrA(hwnd, GWL_STYLE);
    style &= ~(WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU | WS_BORDER);
    style |= WS_POPUP;
    SetWindowLongPtrA(hwnd, GWL_STYLE, style);

    LONG_PTR ex = GetWindowLongPtrA(hwnd, GWL_EXSTYLE);
    ex |= (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT);
    ex &= ~WS_EX_APPWINDOW;
    SetWindowLongPtrA(hwnd, GWL_EXSTYLE, ex);
    SetLayeredWindowAttributes(hwnd, 0, 0, LWA_ALPHA);

    UINT rw = (w > 0 && w <= VC_IPC_MAX_W) ? w : 640;
    UINT rh = (h > 0 && h <= VC_IPC_MAX_H) ? h : 480;
    SetWindowPos(hwnd, HWND_BOTTOM, 0, 0, static_cast<int>(rw), static_cast<int>(rh),
                 SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
}

void fixup_present_params(IDirect3D8* d3d, D3DPRESENT_PARAMETERS8* pp) {
    if (!d3d || !pp) return;
    void** vtbl = *reinterpret_cast<void***>(d3d);
    auto get_mode = reinterpret_cast<PFN_GetAdapterDisplayMode>(vtbl[8]);
    auto check_ds = reinterpret_cast<PFN_CheckDepthStencilMatch>(vtbl[12]);

    D3DDISPLAYMODE8 dm{};
    HRESULT hr_dm = get_mode(d3d, 0, &dm);
    DWORD adapter_fmt = SUCCEEDED(hr_dm) ? dm.Format : D3DFMT_X8R8G8B8;

    log_msg("fixup_present_params: orig %ux%u fmt=%lu win=%d ds=%d dsfmt=%lu refresh=%u interval=%u dm_fmt=%lu",
            pp->BackBufferWidth, pp->BackBufferHeight, (unsigned long)pp->BackBufferFormat,
            pp->Windowed, pp->EnableAutoDepthStencil, (unsigned long)pp->AutoDepthStencilFormat,
            pp->FullScreen_RefreshRateInHz, pp->FullScreen_PresentationInterval, (unsigned long)adapter_fmt);

    if (pp->BackBufferWidth == 0) pp->BackBufferWidth = (dm.Width ? dm.Width : 800);
    if (pp->BackBufferHeight == 0) pp->BackBufferHeight = (dm.Height ? dm.Height : 600);
    if (g_input && g_input->desired_w > 0 && g_input->desired_h > 0 &&
        g_input->desired_w <= VC_IPC_MAX_W && g_input->desired_h <= VC_IPC_MAX_H) {
        pp->BackBufferWidth = g_input->desired_w;
        pp->BackBufferHeight = g_input->desired_h;
    }

    pp->Windowed = TRUE;
    pp->BackBufferFormat = adapter_fmt;
    pp->BackBufferCount = 1;
    pp->SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp->MultiSampleType = 0;
    pp->Flags |= D3DPRESENTFLAG_LOCKABLE_BACKBUFFER;
    pp->FullScreen_RefreshRateInHz = 0;
    pp->FullScreen_PresentationInterval = 0;

    if (pp->EnableAutoDepthStencil) {
        const DWORD candidates[] = { pp->AutoDepthStencilFormat, D3DFMT_D24S8, D3DFMT_D24X8, D3DFMT_D16 };
        for (DWORD fmt : candidates) {
            if (fmt == 0) continue;
            if (SUCCEEDED(check_ds(d3d, 0, 1 /* D3DDEVTYPE_HAL */, adapter_fmt, adapter_fmt, fmt))) {
                pp->AutoDepthStencilFormat = fmt;
                break;
            }
        }
    }
    log_msg("fixup_present_params: final %ux%u fmt=%lu dsfmt=%lu flags=0x%lx",
            pp->BackBufferWidth, pp->BackBufferHeight, (unsigned long)pp->BackBufferFormat,
            (unsigned long)pp->AutoDepthStencilFormat, (unsigned long)pp->Flags);
}

void release_staging() {
    if (g_staging) {
        void** vtbl = *reinterpret_cast<void***>(g_staging);
        reinterpret_cast<PFN_Release>(vtbl[2])(g_staging);
        g_staging = nullptr;
    }
    g_staging_w = 0;
    g_staging_h = 0;
    g_staging_fmt = 0;
}

void convert_surface_to_rgba(const uint8_t* src, INT pitch, DWORD fmt, UINT w, UINT h, uint8_t* dst) {
    if (fmt == D3DFMT_X8R8G8B8 || fmt == D3DFMT_A8R8G8B8) {
        const __m128i vMaskG  = _mm_set1_epi32(0x0000FF00);
        const __m128i vMaskRB = _mm_set1_epi32(0x00FF00FF);
        const __m128i vAlpha  = _mm_set1_epi32(static_cast<int>(0xFF000000u));
        for (UINT y = 0; y < h; ++y) {
            const uint32_t* s32 = reinterpret_cast<const uint32_t*>(src + static_cast<ptrdiff_t>(y) * pitch);
            uint32_t* d32 = reinterpret_cast<uint32_t*>(dst + y * w * 4u);
            UINT x = 0;
            for (; x + 4u <= w; x += 4u) {
                __m128i p  = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s32 + x));
                __m128i rb = _mm_and_si128(p, vMaskRB);
                __m128i sw = _mm_or_si128(_mm_slli_epi32(rb, 16), _mm_srli_epi32(rb, 16));
                __m128i out = _mm_or_si128(_mm_or_si128(_mm_and_si128(sw, vMaskRB), _mm_and_si128(p, vMaskG)), vAlpha);
                _mm_storeu_si128(reinterpret_cast<__m128i*>(d32 + x), out);
            }
            for (; x < w; ++x) {
                uint32_t p = s32[x];
                d32[x] = ((p & 0x00FF0000u) >> 16) | (p & 0x0000FF00u) | ((p & 0x000000FFu) << 16) | 0xFF000000u;
            }
        }
    } else if (fmt == D3DFMT_R5G6B5) {
        for (UINT y = 0; y < h; ++y) {
            const uint16_t* srow = reinterpret_cast<const uint16_t*>(src + static_cast<ptrdiff_t>(y) * pitch);
            uint8_t* drow = dst + y * w * 4u;
            for (UINT x = 0; x < w; ++x) {
                uint16_t p = srow[x];
                drow[x * 4u + 0] = static_cast<uint8_t>(((p >> 11) & 0x1F) * 255 / 31);
                drow[x * 4u + 1] = static_cast<uint8_t>(((p >> 5) & 0x3F) * 255 / 63);
                drow[x * 4u + 2] = static_cast<uint8_t>((p & 0x1F) * 255 / 31);
                drow[x * 4u + 3] = 255;
            }
        }
    } else if (fmt == D3DFMT_X1R5G5B5 || fmt == D3DFMT_A1R5G5B5) {
        for (UINT y = 0; y < h; ++y) {
            const uint16_t* srow = reinterpret_cast<const uint16_t*>(src + static_cast<ptrdiff_t>(y) * pitch);
            uint8_t* drow = dst + y * w * 4u;
            for (UINT x = 0; x < w; ++x) {
                uint16_t p = srow[x];
                drow[x * 4u + 0] = static_cast<uint8_t>(((p >> 10) & 0x1F) * 255 / 31);
                drow[x * 4u + 1] = static_cast<uint8_t>(((p >> 5) & 0x1F) * 255 / 31);
                drow[x * 4u + 2] = static_cast<uint8_t>((p & 0x1F) * 255 / 31);
                drow[x * 4u + 3] = 255;
            }
        }
    }
}

void capture_frame(IDirect3DDevice8* dev) {
    if (!g_frame || !dev) return;
    void** dvtbl = *reinterpret_cast<void***>(dev);
    auto get_bb = reinterpret_cast<PFN_GetBackBuffer>(dvtbl[16]);
    auto create_img = reinterpret_cast<PFN_CreateImageSurface>(dvtbl[27]);
    auto copy_rects = reinterpret_cast<PFN_CopyRects>(dvtbl[28]);

    IDirect3DSurface8* bb = nullptr;
    HRESULT hr = get_bb(dev, 0, D3DBACKBUFFER_TYPE_MONO, &bb);
    if (FAILED(hr) || !bb) {
        g_frame->last_hr = static_cast<uint32_t>(hr);
        return;
    }

    void** svtbl = *reinterpret_cast<void***>(bb);
    auto get_desc = reinterpret_cast<PFN_SurfaceGetDesc>(svtbl[8]);
    auto surf_release = reinterpret_cast<PFN_Release>(svtbl[2]);

    D3DSURFACE_DESC8 desc{};
    hr = get_desc(bb, &desc);
    if (FAILED(hr) || desc.Width == 0 || desc.Height == 0) {
        g_frame->last_hr = static_cast<uint32_t>(hr);
        surf_release(bb);
        return;
    }

    UINT cw = desc.Width <= VC_IPC_MAX_W ? desc.Width : VC_IPC_MAX_W;
    UINT ch = desc.Height <= VC_IPC_MAX_H ? desc.Height : VC_IPC_MAX_H;
    uint32_t method = 0;

    if (!g_staging || g_staging_w != desc.Width || g_staging_h != desc.Height || g_staging_fmt != desc.Format) {
        release_staging();
        if (SUCCEEDED(create_img(dev, desc.Width, desc.Height, desc.Format, &g_staging)) && g_staging) {
            g_staging_w = desc.Width;
            g_staging_h = desc.Height;
            g_staging_fmt = desc.Format;
            log_msg("Allocated staging surface (%ux%u fmt=%lu, zero-lag readback)",
                    desc.Width, desc.Height, (unsigned long)desc.Format);
        } else {
            g_staging = nullptr;
        }
    }

    // D3D8 CopyRects(VRAM backbuffer -> D3DPOOL_SYSTEMMEM) completes synchronously on WDDM,
    // so read the freshly copied surface immediately (0-frame latency instead of 3-frame FIFO lag!).
    LARGE_INTEGER t0{}, t1{}, t2{};
    if (g_qpc_freq.QuadPart > 0) QueryPerformanceCounter(&t0);

    IDirect3DSurface8* target = nullptr;
    if (g_staging) {
        HRESULT hr_cp = copy_rects(dev, bb, nullptr, 0, g_staging, nullptr);
        if (SUCCEEDED(hr_cp)) {
            target = g_staging;
            method = 1;
        } else {
            g_frame->last_hr = static_cast<uint32_t>(hr_cp);
        }
    }
    if (!target) {
        target = bb;
        method = 2;
    }

    if (g_qpc_freq.QuadPart > 0) QueryPerformanceCounter(&t1);

    void** tvtbl = *reinterpret_cast<void***>(target);
    auto lock_rect = reinterpret_cast<PFN_SurfaceLockRect>(tvtbl[9]);
    auto unlock_rect = reinterpret_cast<PFN_SurfaceUnlockRect>(tvtbl[10]);

    D3DLOCKED_RECT8 lr{};
    hr = lock_rect(target, &lr, nullptr, D3DLOCK_READONLY);
    if (SUCCEEDED(hr) && lr.pBits) {
        int32_t slot = (g_frame->active_slot ^ 1) & 1;
        convert_surface_to_rgba(static_cast<const uint8_t*>(lr.pBits), lr.Pitch, desc.Format, cw, ch, g_frame->pixels[slot]);
        unlock_rect(target);

        g_frame->slot_w[slot] = cw;
        g_frame->slot_h[slot] = ch;
        g_frame->capture_method = method;
        g_frame->last_hr = 0;
        g_frame->frame_count = ++g_frame_counter;
        MemoryBarrier();
        g_frame->active_slot = slot;
        g_frame->vc_ready = 1;
        InterlockedIncrement(reinterpret_cast<volatile LONG*>(&g_frame->write_seq));

        if (!g_logged_first_frame) {
            g_logged_first_frame = true;
            log_msg("First frame captured: %ux%u fmt=%lu method=%u pitch=%d (zero-lag)", cw, ch,
                    (unsigned long)desc.Format, method, lr.Pitch);
        }
    } else {
        g_frame->last_hr = static_cast<uint32_t>(hr);
    }

    if (g_qpc_freq.QuadPart > 0) {
        QueryPerformanceCounter(&t2);
        g_perf_copy_us += static_cast<uint64_t>(((t1.QuadPart - t0.QuadPart) * 1000000LL) / g_qpc_freq.QuadPart);
        g_perf_lock_us += static_cast<uint64_t>(((t2.QuadPart - t1.QuadPart) * 1000000LL) / g_qpc_freq.QuadPart);
    }

    surf_release(bb);
}

ULONG WINAPI hook_DeviceRelease(IDirect3DDevice8* self) {
    if (self == g_vc_device) {
        EnterCriticalSection(&g_lock);
        if (g_staging) {
            void** vtbl = *reinterpret_cast<void***>(self);
            ULONG rc = reinterpret_cast<PFN_AddRef>(vtbl[1])(self);
            // If rc == 2, then self is at refcount 1 before this Release
            if (rc <= 2) {
                release_staging();
                g_vc_device = nullptr;
            }
            g_orig_DeviceRelease(self); // undo AddRef
        }
        LeaveCriticalSection(&g_lock);
    }
    return g_orig_DeviceRelease(self);
}

HRESULT WINAPI hook_Reset(IDirect3DDevice8* self, D3DPRESENT_PARAMETERS8* pp) {
    if (self == g_vc_device) {
        EnterCriticalSection(&g_lock);
        release_staging();
        IDirect3D8* d3d = nullptr;
        void** vtbl = *reinterpret_cast<void***>(self);
        typedef HRESULT (WINAPI *PFN_GetD3D)(IDirect3DDevice8*, IDirect3D8**);
        if (SUCCEEDED(reinterpret_cast<PFN_GetD3D>(vtbl[6])(self, &d3d)) && d3d) {
            fixup_present_params(d3d, pp);
            void** d3d_vtbl = *reinterpret_cast<void***>(d3d);
            reinterpret_cast<PFN_Release>(d3d_vtbl[2])(d3d);
        }
        if (pp && pp->hDeviceWindow) prepare_hidden_window(pp->hDeviceWindow, pp->BackBufferWidth, pp->BackBufferHeight);
        else if (g_vc_hwnd && pp) prepare_hidden_window(g_vc_hwnd, pp->BackBufferWidth, pp->BackBufferHeight);
        HRESULT hr = g_orig_Reset(self, pp);
        log_msg("Reset -> hr=0x%08lx", (unsigned long)hr);
        LeaveCriticalSection(&g_lock);
        return hr;
    }
    return g_orig_Reset(self, pp);
}

void pace_frame() {
    int eff_fps = g_fps_limit;
    if (g_input) {
        uint32_t dyn = g_input->reserved[0];
        if (dyn == 999u) {
            eff_fps = 0; // unlimited
        } else if (dyn >= 10u && dyn <= 240u) {
            eff_fps = static_cast<int>(dyn);
        }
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
        if (rem_ms > 2.0) {
            Sleep(1);
        } else {
            SwitchToThread();
        }
        QueryPerformanceCounter(&now);
        elapsed_s = static_cast<double>(now.QuadPart - g_last_present_qpc.QuadPart) / static_cast<double>(g_qpc_freq.QuadPart);
    }
    if (elapsed_s > target_s * 2.0) {
        g_last_present_qpc = now;
    } else {
        g_last_present_qpc.QuadPart += static_cast<LONGLONG>(target_s * static_cast<double>(g_qpc_freq.QuadPart));
    }
}

// Raise CPU + WDDM GPU scheduling priority for embedded gta-vc.exe so its tiny DX8 frames
// never starve behind GTA VI's 100%-CPU Priority-12 threads or heavy DX12+DLSS GPU frames!
void boost_gpu_scheduling_priority() {
    BOOL cpu_ok = SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
    BOOL thr_ok = SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    log_msg("CPU priority boost: HIGH_PRIORITY_CLASS=%d render_thread_ABOVE_NORMAL=%d",
            cpu_ok ? 1 : 0, thr_ok ? 1 : 0);

    HMODULE gdi = GetModuleHandleA("gdi32.dll");
    if (!gdi) gdi = LoadLibraryA("gdi32.dll");
    if (!gdi) return;
    typedef LONG (WINAPI *PFN_D3DKMTSetProcPrio)(HANDLE, int);
    auto fn = reinterpret_cast<PFN_D3DKMTSetProcPrio>(
        GetProcAddress(gdi, "D3DKMTSetProcessSchedulingPriorityClass"));
    if (!fn) return;
    // 4 = HIGH, 3 = ABOVE_NORMAL
    LONG st = fn(GetCurrentProcess(), 4);
    int used = 4;
    if (st != 0) {
        st = fn(GetCurrentProcess(), 3);
        used = 3;
    }
    log_msg("D3DKMTSetProcessSchedulingPriorityClass(cls=%d) -> 0x%08lx", used, (unsigned long)st);
}

HRESULT WINAPI hook_Present(IDirect3DDevice8* self, const RECT* src, const RECT* dst, HWND ovr, const RGNDATA* dirty) {
    LARGE_INTEGER tp0{}, tp1{}, tp2{};
    if (self == g_vc_device) {
        if (g_frame && g_frame->vc_shutdown_req != 0) {
            log_msg("Shutdown requested via IPC, exiting cleanly");
            release_staging();
            ExitProcess(0);
        }
        if (g_qpc_freq.QuadPart > 0) QueryPerformanceCounter(&tp0);
        EnterCriticalSection(&g_lock);
        capture_frame(self);
        LeaveCriticalSection(&g_lock);
        sync_vc_keyboard_messages();
        if (g_qpc_freq.QuadPart > 0) QueryPerformanceCounter(&tp1);
    }
    // Skip redundant DWM/WS_EX_LAYERED Present blits on the invisible (alpha=0) window!
    // Calling Present() every frame on a layered HWND forced a 10-40ms DWM sync stall on RTX 5060.
    // Present once on warmup frames and every 120 frames to keep the D3D8 runtime housekeeping healthy.
    HRESULT hr = S_OK;
    if (self != g_vc_device || g_frame_counter <= 2 || (g_frame_counter % 120u) == 0u) {
        hr = g_orig_Present(self, src, dst, ovr, dirty);
    }
    if (self == g_vc_device) {
        if (g_qpc_freq.QuadPart > 0) {
            QueryPerformanceCounter(&tp2);
            uint64_t pres_us = static_cast<uint64_t>(((tp2.QuadPart - tp1.QuadPart) * 1000000LL) / g_qpc_freq.QuadPart);
            uint64_t tot_us  = static_cast<uint64_t>(((tp2.QuadPart - tp0.QuadPart) * 1000000LL) / g_qpc_freq.QuadPart);
            g_perf_present_us += pres_us;
            if (tot_us > g_perf_max_frame_us) g_perf_max_frame_us = tot_us;
            g_perf_frames++;
            if (g_perf_start_qpc.QuadPart == 0) {
                g_perf_start_qpc = tp2;
            } else {
                double dt = static_cast<double>(tp2.QuadPart - g_perf_start_qpc.QuadPart) / static_cast<double>(g_qpc_freq.QuadPart);
                if (dt >= 5.0 && g_perf_frames > 0) {
                    log_msg("[D3D8 PERF] fps=%.1f avg_lock_us=%llu avg_copy_us=%llu avg_present_us=%llu max_hook_us=%llu",
                            static_cast<double>(g_perf_frames) / dt,
                            (unsigned long long)(g_perf_lock_us / g_perf_frames),
                            (unsigned long long)(g_perf_copy_us / g_perf_frames),
                            (unsigned long long)(g_perf_present_us / g_perf_frames),
                            (unsigned long long)g_perf_max_frame_us);
                    g_perf_start_qpc = tp2;
                    g_perf_frames = 0;
                    g_perf_lock_us = 0;
                    g_perf_copy_us = 0;
                    g_perf_present_us = 0;
                    g_perf_max_frame_us = 0;
                }
            }
        }
        pace_frame();
    }
    return hr;
}

// Synthetic windowed display modes so GTA Vice City never fails with "Cannot find 640x480 video mode"
struct SynthMode { UINT w; UINT h; DWORD fmt; };
constexpr SynthMode kSynthModes[] = {
    { 640, 480, D3DFMT_X8R8G8B8 },
    { 640, 480, D3DFMT_R5G6B5 },
    { 800, 600, D3DFMT_X8R8G8B8 },
    { 800, 600, D3DFMT_R5G6B5 },
    { 1024, 768, D3DFMT_X8R8G8B8 },
    { 1024, 768, D3DFMT_R5G6B5 },
    { 1280, 720, D3DFMT_X8R8G8B8 },
    { 1280, 720, D3DFMT_R5G6B5 },
    { 1280, 800, D3DFMT_X8R8G8B8 },
    { 1366, 768, D3DFMT_X8R8G8B8 },
    { 1600, 900, D3DFMT_X8R8G8B8 },
    { 1920, 1080, D3DFMT_X8R8G8B8 },
};
constexpr UINT kSynthModeCount = sizeof(kSynthModes) / sizeof(kSynthModes[0]);
constexpr HRESULT D3DERR_INVALIDCALL_VAL = static_cast<HRESULT>(0x8876086C);

UINT WINAPI hook_GetAdapterModeCount(IDirect3D8* self, UINT adapter) {
    log_msg("GetAdapterModeCount(adapter=%u) -> %u", adapter, (adapter == 0) ? kSynthModeCount : 0);
    if (adapter == 0) return kSynthModeCount;
    return g_orig_GetAdapterModeCount ? g_orig_GetAdapterModeCount(self, adapter) : 0;
}

HRESULT WINAPI hook_EnumAdapterModes(IDirect3D8* self, UINT adapter, UINT mode, D3DDISPLAYMODE8* pMode) {
    if (adapter == 0) {
        if (!pMode || mode >= kSynthModeCount) return D3DERR_INVALIDCALL_VAL;
        pMode->Width = kSynthModes[mode].w;
        pMode->Height = kSynthModes[mode].h;
        pMode->RefreshRate = 60;
        pMode->Format = kSynthModes[mode].fmt;
        log_msg("EnumAdapterModes(mode=%u) -> %ux%u fmt=%lu", mode, pMode->Width, pMode->Height, (unsigned long)pMode->Format);
        return S_OK;
    }
    return g_orig_EnumAdapterModes ? g_orig_EnumAdapterModes(self, adapter, mode, pMode) : D3DERR_INVALIDCALL_VAL;
}

HRESULT WINAPI hook_CheckDeviceType(IDirect3D8* self, UINT adapter, DWORD dev_type, DWORD display_fmt,
                                    DWORD backbuf_fmt, BOOL windowed) {
    HRESULT hr = E_FAIL;
    if (adapter == 0 && dev_type == 1 /* D3DDEVTYPE_HAL */ &&
        (display_fmt == D3DFMT_X8R8G8B8 || display_fmt == D3DFMT_A8R8G8B8 || display_fmt == D3DFMT_R5G6B5) &&
        (backbuf_fmt == D3DFMT_X8R8G8B8 || backbuf_fmt == D3DFMT_A8R8G8B8 || backbuf_fmt == D3DFMT_R5G6B5)) {
        hr = S_OK;
    } else {
        hr = g_orig_CheckDeviceType ? g_orig_CheckDeviceType(self, adapter, dev_type, display_fmt, backbuf_fmt, windowed) : E_FAIL;
    }
    log_msg("CheckDeviceType(ad=%u type=%lu dfmt=%lu bfmt=%lu win=%d) -> hr=0x%08lx",
            adapter, (unsigned long)dev_type, (unsigned long)display_fmt, (unsigned long)backbuf_fmt, windowed, (unsigned long)hr);
    return hr;
}

struct SkipMovieCtx {
    DWORD pid;
    int sent;
};

BOOL CALLBACK skip_movie_enum_cb(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<SkipMovieCtx*>(lp);
    DWORD wpid = 0;
    GetWindowThreadProcessId(hwnd, &wpid);
    if (wpid != ctx->pid) return TRUE;
    char cls[64] = {};
    char title[64] = {};
    GetClassNameA(hwnd, cls, sizeof(cls));
    GetWindowTextA(hwnd, title, sizeof(title));
    if (hwnd == g_vc_hwnd ||
        strcmp(cls, "FilterGraphWindow") == 0 ||
        strstr(title, "ActiveMovie") != nullptr) {
        PostMessageA(hwnd, WM_KEYDOWN, VK_SPACE, 0x00390001);
        PostMessageA(hwnd, WM_KEYUP, VK_SPACE, 0xC0390001);
        PostMessageA(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(10, 10));
        PostMessageA(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(10, 10));
        ctx->sent++;
    }
    return TRUE;
}

DWORD WINAPI intro_skip_thread(LPVOID) {
    Sleep(400);
    DWORD my_pid = GetCurrentProcessId();
    int total_sent = 0;
    for (int i = 0; i < 40; ++i) {
        if (g_frame && g_frame->vc_ready != 0) {
            break;
        }
        if (g_input) {
            g_input->active = 1;
            g_input->dik_keys[0x39 /* DIK_SPACE */] = 0x80;
            g_input->vk_keys[VK_SPACE] = 0x80;
            g_input->mouse_buttons[0] = 0x80;
        }
        SkipMovieCtx ctx{my_pid, 0};
        EnumWindows(skip_movie_enum_cb, reinterpret_cast<LPARAM>(&ctx));
        total_sent += ctx.sent;
        Sleep(120);
        if (g_input) {
            g_input->dik_keys[0x39 /* DIK_SPACE */] = 0x00;
            g_input->vk_keys[VK_SPACE] = 0x00;
            g_input->mouse_buttons[0] = 0x00;
        }
        if (g_frame && g_frame->vc_ready != 0) {
            break;
        }
        Sleep(250);
    }
    log_msg("intro_skip_thread done (ready=%d, waves_sent=%d)",
            g_frame ? static_cast<int>(g_frame->vc_ready) : -1, total_sent);
    return 0;
}

bool g_intro_skip_started = false;

HRESULT WINAPI hook_CreateDevice(IDirect3D8* self, UINT adapter, DWORD dev_type, HWND hFocus,
                                 DWORD behavior, D3DPRESENT_PARAMETERS8* pp, IDirect3DDevice8** ppDev) {
    ensure_ipc();
    install_user32_iat_hooks();

    if (pp) {
        fixup_present_params(self, pp);
        if (hFocus) prepare_hidden_window(hFocus, pp->BackBufferWidth, pp->BackBufferHeight);
        if (pp->hDeviceWindow && pp->hDeviceWindow != hFocus) {
            prepare_hidden_window(pp->hDeviceWindow, pp->BackBufferWidth, pp->BackBufferHeight);
        }
    }

    HRESULT hr = g_orig_CreateDevice(self, adapter, dev_type, hFocus, behavior, pp, ppDev);
    log_msg("CreateDevice(adapter=%u, type=%lu, behavior=0x%lx) -> hr=0x%08lx",
            adapter, (unsigned long)dev_type, (unsigned long)behavior, (unsigned long)hr);

    if (SUCCEEDED(hr) && ppDev && *ppDev) {
        g_vc_device = *ppDev;
        void* orig_rel = patch_vtable_slot(*ppDev, 2, reinterpret_cast<void*>(hook_DeviceRelease));
        if (orig_rel && orig_rel != reinterpret_cast<void*>(hook_DeviceRelease)) {
            g_orig_DeviceRelease = reinterpret_cast<PFN_Release>(orig_rel);
        }
        void* orig_res = patch_vtable_slot(*ppDev, 14, reinterpret_cast<void*>(hook_Reset));
        if (orig_res && orig_res != reinterpret_cast<void*>(hook_Reset)) {
            g_orig_Reset = reinterpret_cast<PFN_Reset>(orig_res);
        }
        void* orig_pre = patch_vtable_slot(*ppDev, 15, reinterpret_cast<void*>(hook_Present));
        if (orig_pre && orig_pre != reinterpret_cast<void*>(hook_Present)) {
            g_orig_Present = reinterpret_cast<PFN_Present>(orig_pre);
        }
        log_msg("Hooked IDirect3DDevice8 Release/Reset/Present");
        boost_gpu_scheduling_priority();
        if (!g_intro_skip_started) {
            g_intro_skip_started = true;
            HANDLE h = CreateThread(nullptr, 0, intro_skip_thread, nullptr, 0, nullptr);
            if (h) CloseHandle(h);
        }
        if (!g_kbd_pump_started) {
            g_kbd_pump_started = true;
            HANDLE h = CreateThread(nullptr, 0, kbd_pump_thread, nullptr, 0, nullptr);
            if (h) CloseHandle(h);
        }
    }
    return hr;
}

} // namespace

extern "C" {

IDirect3D8* WINAPI Direct3DCreate8(UINT sdk_version) {
    ensure_real_d3d8();
    if (!g_real_Direct3DCreate8) return nullptr;
    IDirect3D8* d3d = g_real_Direct3DCreate8(sdk_version);
    if (d3d && is_embedded()) {
        ensure_ipc();
        log_msg("Direct3DCreate8(%u) embedded mode active", sdk_version);
        void* orig_cnt = patch_vtable_slot(d3d, 6, reinterpret_cast<void*>(hook_GetAdapterModeCount));
        if (orig_cnt && orig_cnt != reinterpret_cast<void*>(hook_GetAdapterModeCount)) {
            g_orig_GetAdapterModeCount = reinterpret_cast<PFN_GetAdapterModeCount>(orig_cnt);
        }
        void* orig_enum = patch_vtable_slot(d3d, 7, reinterpret_cast<void*>(hook_EnumAdapterModes));
        if (orig_enum && orig_enum != reinterpret_cast<void*>(hook_EnumAdapterModes)) {
            g_orig_EnumAdapterModes = reinterpret_cast<PFN_EnumAdapterModes>(orig_enum);
        }
        void* orig_cdt = patch_vtable_slot(d3d, 9, reinterpret_cast<void*>(hook_CheckDeviceType));
        if (orig_cdt && orig_cdt != reinterpret_cast<void*>(hook_CheckDeviceType)) {
            g_orig_CheckDeviceType = reinterpret_cast<PFN_CheckDeviceType>(orig_cdt);
        }
        void* orig = patch_vtable_slot(d3d, 15, reinterpret_cast<void*>(hook_CreateDevice));
        if (orig && orig != reinterpret_cast<void*>(hook_CreateDevice)) {
            g_orig_CreateDevice = reinterpret_cast<PFN_CreateDevice>(orig);
        }
    }
    return d3d;
}

void WINAPI DebugSetMute(BOOL mute) {
    ensure_real_d3d8();
    if (g_real_DebugSetMute) g_real_DebugSetMute(mute);
}

INT WINAPI Direct3D8EnableMaximizedWindowedModeShim(INT enable) {
    ensure_real_d3d8();
    return g_real_EnableMaxShim ? g_real_EnableMaxShim(enable) : 0;
}

HRESULT WINAPI ValidatePixelShader(const DWORD* pPS, const void* pCaps, BOOL fReturnErr, char** ppErr) {
    ensure_real_d3d8();
    return g_real_ValidatePixelShader ? g_real_ValidatePixelShader(pPS, pCaps, fReturnErr, ppErr) : E_FAIL;
}

HRESULT WINAPI ValidateVertexShader(const DWORD* pVS, const DWORD* pDecl, const void* pCaps, BOOL fReturnErr, char** ppErr) {
    ensure_real_d3d8();
    return g_real_ValidateVertexShader ? g_real_ValidateVertexShader(pVS, pDecl, pCaps, fReturnErr, ppErr) : E_FAIL;
}

BOOL APIENTRY DllMain(HMODULE hMod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hMod);
        InitializeCriticalSection(&g_lock);
        g_lock_init = true;
        InitializeCriticalSection(&g_kbd_lock);
        g_kbd_lock_init = true;
        bool emb = is_embedded();
        if (emb) {
            SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
            char fps_buf[32] = {};
            DWORD n = GetEnvironmentVariableA("MOD4VC_FPS_LIMIT", fps_buf, sizeof(fps_buf));
            if (n > 0 && n < sizeof(fps_buf)) {
                int v = atoi(fps_buf);
                if (v == 0) g_fps_limit = 0;
                else if (v < 15) g_fps_limit = 15;
                else if (v > 120) g_fps_limit = 120;
                else g_fps_limit = v;
            } else {
                g_fps_limit = 30;
            }
            QueryPerformanceFrequency(&g_qpc_freq);
            if (g_fps_limit > 0) {
                timeBeginPeriod(1);
                g_timer_period_set = true;
            }
        }
        log_msg("d3d8.dll ATTACH embedded=%d fps_limit=%d", emb ? 1 : 0, g_fps_limit);
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_timer_period_set) {
            timeEndPeriod(1);
            g_timer_period_set = false;
        }
        if (g_frame) { UnmapViewOfFile(g_frame); g_frame = nullptr; }
        if (g_input) { UnmapViewOfFile(g_input); g_input = nullptr; }
        if (g_frame_map) { CloseHandle(g_frame_map); g_frame_map = nullptr; }
        if (g_input_map) { CloseHandle(g_input_map); g_input_map = nullptr; }
        if (g_kbd_lock_init) { DeleteCriticalSection(&g_kbd_lock); g_kbd_lock_init = false; }
        if (g_lock_init) { DeleteCriticalSection(&g_lock); g_lock_init = false; }
    }
    return TRUE;
}

} // extern "C"
