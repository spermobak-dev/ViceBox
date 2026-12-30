#include <windows.h>
#include <math.h>
#include <stdint.h>
#include <string.h>
#include "../common/vc_ipc.h"

namespace {

constexpr HRESULT DI_OK_VAL = 0;
constexpr DWORD DISCL_EXCLUSIVE_VAL     = 0x00000001;
constexpr DWORD DISCL_NONEXCLUSIVE_VAL  = 0x00000002;
constexpr DWORD DISCL_FOREGROUND_VAL    = 0x00000004;
constexpr DWORD DISCL_BACKGROUND_VAL    = 0x00000008;
constexpr DWORD DIGDD_PEEK_VAL          = 0x00000001;

// Standard DirectInput8 GUIDs
const GUID kGUID_SysMouse = { 0x6F1D2B60, 0xD5A0, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
const GUID kGUID_SysKeyboard = { 0x6F1D2B61, 0xD5A0, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };

struct DIDEVICEOBJECTDATA8 {
    DWORD dwOfs;
    DWORD dwData;
    DWORD dwTimeStamp;
    DWORD dwSequence;
    UINT_PTR uAppData;
};

struct DIMOUSESTATE8 {
    LONG lX;
    LONG lY;
    LONG lZ;
    BYTE rgbButtons[4];
};

struct DIMOUSESTATE2_8 {
    LONG lX;
    LONG lY;
    LONG lZ;
    BYTE rgbButtons[8];
};

// DirectInput8 Joystick state structures (exact x86 binary layout: 80 bytes & 272 bytes)
struct DIJOYSTATE8 {
    LONG  lX;
    LONG  lY;
    LONG  lZ;
    LONG  lRx;
    LONG  lRy;
    LONG  lRz;
    LONG  rglSlider[2];
    DWORD rgdwPOV[4];
    BYTE  rgbButtons[32];
};
static_assert(sizeof(DIJOYSTATE8) == 80, "DIJOYSTATE8 size mismatch");

struct DIJOYSTATE2_8 {
    LONG  lX;
    LONG  lY;
    LONG  lZ;
    LONG  lRx;
    LONG  lRy;
    LONG  lRz;
    LONG  rglSlider[2];
    DWORD rgdwPOV[4];
    BYTE  rgbButtons[128];
    LONG  lVX, lVY, lVZ, lVRx, lVRy, lVRz;
    LONG  rglVSlider[2];
    LONG  lAX, lAY, lAZ, lARx, lARy, lARz;
    LONG  rglASlider[2];
    LONG  lFX, lFY, lFZ, lFRx, lFRy, lFRz;
    LONG  rglFSlider[2];
};
static_assert(sizeof(DIJOYSTATE2_8) == 272, "DIJOYSTATE2_8 size mismatch");

struct DIPROPHEADER8 {
    DWORD dwSize;
    DWORD dwHeaderSize;
    DWORD dwObj;
    DWORD dwHow;
};

struct DIPROPRANGE8 {
    DIPROPHEADER8 diph;
    LONG lMin;
    LONG lMax;
};

enum DevKind : int {
    DEV_UNKNOWN = 0,
    DEV_KEYBOARD = 1,
    DEV_MOUSE = 2,
    DEV_JOYSTICK = 3,
};

struct TrackedDevice {
    void* ptr;
    DevKind kind;
    uint8_t prev_keys[256];
    uint8_t prev_btns[8];
    DWORD seq;
    LONG axis_min;
    LONG axis_max;
    bool rstick_probed;
    bool rstick_uses_z_rz;
};

typedef HRESULT (WINAPI *PFN_DI8Create)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
typedef HRESULT (WINAPI *PFN_DllCanUnloadNow)(void);
typedef HRESULT (WINAPI *PFN_DllGetClassObject)(REFCLSID, REFIID, LPVOID*);
typedef HRESULT (WINAPI *PFN_DllReg)(void);
typedef const void* (WINAPI *PFN_GetdfDIJoystick)(void);

typedef HRESULT (WINAPI *PFN_CreateDevice)(void*, REFGUID, void**, LPUNKNOWN);
typedef HRESULT (WINAPI *PFN_SetProperty)(void*, REFGUID, const DIPROPHEADER8*);
typedef HRESULT (WINAPI *PFN_Acquire)(void*);
typedef HRESULT (WINAPI *PFN_Unacquire)(void*);
typedef HRESULT (WINAPI *PFN_Poll)(void*);
typedef HRESULT (WINAPI *PFN_SetCoop)(void*, HWND, DWORD);
typedef HRESULT (WINAPI *PFN_GetDeviceState)(void*, DWORD, LPVOID);
typedef HRESULT (WINAPI *PFN_GetDeviceData)(void*, DWORD, DIDEVICEOBJECTDATA8*, LPDWORD, DWORD);

INIT_ONCE g_init_once = INIT_ONCE_STATIC_INIT;
HMODULE g_real_di8 = nullptr;
PFN_DI8Create g_real_DirectInput8Create = nullptr;
PFN_DllCanUnloadNow g_real_DllCanUnloadNow = nullptr;
PFN_DllGetClassObject g_real_DllGetClassObject = nullptr;
PFN_DllReg g_real_DllRegisterServer = nullptr;
PFN_DllReg g_real_DllUnregisterServer = nullptr;
PFN_GetdfDIJoystick g_real_GetdfDIJoystick = nullptr;

bool g_embedded = false;
bool g_embedded_checked = false;
HANDLE g_input_map = nullptr;
VcInputShm* g_input = nullptr;

CRITICAL_SECTION g_lock;
bool g_lock_init = false;
TrackedDevice g_devs[16] = {};

// Smooth frame-rate-independent Right Stick -> Mouse Look converter (for GTA: Vice City Standard Controls)
LARGE_INTEGER g_qpc_freq = {};
LARGE_INTEGER g_last_rstick_qpc = {};
float g_rstick_acc_x = 0.0f;
float g_rstick_acc_y = 0.0f;
// Fallback right-stick state captured from raw DirectInput (e.g. native DualSense/DualShock without XInput)
volatile LONG g_di_rstick_packed = 0; // low 16 = int16 rx, high 16 = int16 ry (+up)
volatile DWORD g_di_rstick_ts_ms = 0;

PFN_CreateDevice g_orig_CreateDevice = nullptr;
PFN_SetProperty g_orig_SetProperty = nullptr;
PFN_Acquire g_orig_Acquire = nullptr;
PFN_Unacquire g_orig_Unacquire = nullptr;
PFN_Poll g_orig_Poll = nullptr;
PFN_SetCoop g_orig_SetCoop = nullptr;
PFN_GetDeviceState g_orig_GetDeviceState = nullptr;
PFN_GetDeviceData g_orig_GetDeviceData = nullptr;

BOOL CALLBACK load_real_di8(PINIT_ONCE, PVOID, PVOID*) {
    wchar_t sysdir[MAX_PATH] = {};
    UINT len = GetSystemWow64DirectoryW(sysdir, MAX_PATH);
    if (len == 0 || len >= MAX_PATH - 20) {
        len = GetSystemDirectoryW(sysdir, MAX_PATH);
    }
    if (len > 0 && len < MAX_PATH - 20) {
        wcscat(sysdir, L"\\dinput8.dll");
        g_real_di8 = LoadLibraryW(sysdir);
    }
    if (g_real_di8) {
        g_real_DirectInput8Create = reinterpret_cast<PFN_DI8Create>(GetProcAddress(g_real_di8, "DirectInput8Create"));
        g_real_DllCanUnloadNow = reinterpret_cast<PFN_DllCanUnloadNow>(GetProcAddress(g_real_di8, "DllCanUnloadNow"));
        g_real_DllGetClassObject = reinterpret_cast<PFN_DllGetClassObject>(GetProcAddress(g_real_di8, "DllGetClassObject"));
        g_real_DllRegisterServer = reinterpret_cast<PFN_DllReg>(GetProcAddress(g_real_di8, "DllRegisterServer"));
        g_real_DllUnregisterServer = reinterpret_cast<PFN_DllReg>(GetProcAddress(g_real_di8, "DllUnregisterServer"));
        g_real_GetdfDIJoystick = reinterpret_cast<PFN_GetdfDIJoystick>(GetProcAddress(g_real_di8, "GetdfDIJoystick"));
    }
    return TRUE;
}

void ensure_real_di8() {
    InitOnceExecuteOnce(&g_init_once, load_real_di8, nullptr, nullptr);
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
    if (g_input) return;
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

TrackedDevice* find_device(void* ptr) {
    for (auto& d : g_devs) {
        if (d.ptr == ptr) return &d;
    }
    return nullptr;
}

void track_device(void* ptr, DevKind kind) {
    EnterCriticalSection(&g_lock);
    for (auto& d : g_devs) {
        if (d.ptr == ptr) {
            d.kind = kind;
            memset(d.prev_keys, 0, sizeof(d.prev_keys));
            memset(d.prev_btns, 0, sizeof(d.prev_btns));
            d.axis_min = 0;
            d.axis_max = 65535;
            d.rstick_probed = false;
            d.rstick_uses_z_rz = false;
            LeaveCriticalSection(&g_lock);
            return;
        }
    }
    for (auto& d : g_devs) {
        if (!d.ptr) {
            d.ptr = ptr;
            d.kind = kind;
            memset(d.prev_keys, 0, sizeof(d.prev_keys));
            memset(d.prev_btns, 0, sizeof(d.prev_btns));
            d.seq = 1;
            d.axis_min = 0;
            d.axis_max = 65535;
            d.rstick_probed = false;
            d.rstick_uses_z_rz = false;
            break;
        }
    }
    LeaveCriticalSection(&g_lock);
}

void fill_neutral_joystick(DWORD cbData, LPVOID lpvData, LONG axis_min, LONG axis_max) {
    memset(lpvData, 0, cbData);
    LONG center = (axis_min + axis_max) / 2;
    if (cbData >= sizeof(DIJOYSTATE8)) {
        auto* js = reinterpret_cast<DIJOYSTATE8*>(lpvData);
        js->lX = center; js->lY = center; js->lZ = center;
        js->lRx = center; js->lRy = center; js->lRz = center;
        js->rglSlider[0] = center; js->rglSlider[1] = center;
        js->rgdwPOV[0] = 0xFFFFFFFFu; js->rgdwPOV[1] = 0xFFFFFFFFu;
        js->rgdwPOV[2] = 0xFFFFFFFFu; js->rgdwPOV[3] = 0xFFFFFFFFu;
    }
}

void fill_joystick_from_ipc(DWORD cbData, LPVOID lpvData, LONG axis_min, LONG axis_max) {
    fill_neutral_joystick(cbData, lpvData, axis_min, axis_max);
    if (!g_input || !g_input->active || (g_input->reserved[7] & 1u) == 0 || cbData < sizeof(DIJOYSTATE8)) return;

    uint32_t r4 = g_input->reserved[4];
    uint32_t r5 = g_input->reserved[5];
    uint32_t r6 = g_input->reserved[6];
    uint16_t btns = static_cast<uint16_t>(r4 & 0xFFFFu);
    uint8_t lt = static_cast<uint8_t>((r4 >> 16) & 0xFFu);
    uint8_t rt = static_cast<uint8_t>((r4 >> 24) & 0xFFu);
    int16_t lx = static_cast<int16_t>(r5 & 0xFFFFu);
    int16_t ly = static_cast<int16_t>((r5 >> 16) & 0xFFFFu);
    int16_t rx = static_cast<int16_t>(r6 & 0xFFFFu);
    int16_t ry = static_cast<int16_t>((r6 >> 16) & 0xFFFFu);

    auto scale_axis = [&](int32_t v) -> LONG {
        double norm = (static_cast<double>(v) + 32768.0) / 65535.0;
        if (norm < 0.0) norm = 0.0;
        if (norm > 1.0) norm = 1.0;
        return axis_min + static_cast<LONG>(norm * static_cast<double>(axis_max - axis_min) + 0.5);
    };

    auto* js = reinterpret_cast<DIJOYSTATE8*>(lpvData);
    js->lX  = scale_axis(lx);
    js->lY  = scale_axis(-static_cast<int32_t>(ly)); // DirectInput Y is inverted vs XInput
    js->lRx = scale_axis(rx);
    js->lRy = scale_axis(-static_cast<int32_t>(ry));
    // Combined triggers on Z axis by default, or Right Stick X/Y on Z/Rz when triggers are idle
    // (GTA: Vice City Classic Controls reads lZ/lRz for right stick!).
    bool triggers_idle = (lt < 25 && rt < 25);
    bool rstick_moved = (rx > 5200 || rx < -5200 || ry > 5200 || ry < -5200);
    if (triggers_idle && rstick_moved) {
        js->lZ  = scale_axis(rx);
        js->lRz = scale_axis(-static_cast<int32_t>(ry));
    } else {
        int32_t z_val = (static_cast<int32_t>(lt) - static_cast<int32_t>(rt)) * 128;
        js->lZ  = scale_axis(z_val);
        js->lRz = js->lRy;
    }

    // D-Pad -> POV hat (hundredths of a degree, 0=N, 9000=E, 18000=S, 27000=W)
    bool du = (btns & 0x0001u) != 0;
    bool dd = (btns & 0x0002u) != 0;
    bool dl = (btns & 0x0004u) != 0;
    bool dr = (btns & 0x0008u) != 0;
    if (du && dr)      js->rgdwPOV[0] = 4500u;
    else if (dd && dr) js->rgdwPOV[0] = 13500u;
    else if (dd && dl) js->rgdwPOV[0] = 22500u;
    else if (du && dl) js->rgdwPOV[0] = 31500u;
    else if (du)       js->rgdwPOV[0] = 0u;
    else if (dr)       js->rgdwPOV[0] = 9000u;
    else if (dd)       js->rgdwPOV[0] = 18000u;
    else if (dl)       js->rgdwPOV[0] = 27000u;

    // Standard Xbox DirectInput button numbering (0=A, 1=B, 2=X, 3=Y, 4=LB, 5=RB, 6=Back, 7=Start, 8=LS, 9=RS)
    js->rgbButtons[0] = (btns & 0x1000u) ? 0x80 : 0; // A
    js->rgbButtons[1] = (btns & 0x2000u) ? 0x80 : 0; // B
    js->rgbButtons[2] = (btns & 0x4000u) ? 0x80 : 0; // X
    js->rgbButtons[3] = (btns & 0x8000u) ? 0x80 : 0; // Y
    js->rgbButtons[4] = (btns & 0x0100u) ? 0x80 : 0; // LB
    js->rgbButtons[5] = (btns & 0x0200u) ? 0x80 : 0; // RB
    js->rgbButtons[6] = (btns & 0x0020u) ? 0x80 : 0; // Back
    js->rgbButtons[7] = (btns & 0x0010u) ? 0x80 : 0; // Start
    js->rgbButtons[8] = (btns & 0x0040u) ? 0x80 : 0; // LS
    js->rgbButtons[9] = (btns & 0x0080u) ? 0x80 : 0; // RS
}

HRESULT WINAPI hook_SetProperty(void* self, REFGUID rguidProp, const DIPROPHEADER8* pdiph) {
    // DIPROP_RANGE == MAKEINTRESOURCE(4) (pointer value 4)
    if (reinterpret_cast<uintptr_t>(&rguidProp) == 4u && pdiph && pdiph->dwSize >= sizeof(DIPROPRANGE8)) {
        if (TrackedDevice* dev = find_device(self)) {
            const auto* rng = reinterpret_cast<const DIPROPRANGE8*>(pdiph);
            if (rng->lMax > rng->lMin) {
                dev->axis_min = rng->lMin;
                dev->axis_max = rng->lMax;
            }
        }
    }
    return g_orig_SetProperty ? g_orig_SetProperty(self, rguidProp, pdiph) : DI_OK_VAL;
}

HRESULT WINAPI hook_Acquire(void* self) {
    TrackedDevice* dev = find_device(self);
    if (dev && dev->kind == DEV_JOYSTICK && g_orig_Acquire) {
        g_orig_Acquire(self);
    }
    return DI_OK_VAL;
}
HRESULT WINAPI hook_Unacquire(void*) { return DI_OK_VAL; }
HRESULT WINAPI hook_Poll(void* self) {
    TrackedDevice* dev = find_device(self);
    if (dev && dev->kind == DEV_JOYSTICK && g_orig_Poll) {
        g_orig_Poll(self);
    }
    return DI_OK_VAL;
}

HRESULT WINAPI hook_SetCoop(void* self, HWND hwnd, DWORD flags) {
    flags &= ~(DISCL_EXCLUSIVE_VAL | DISCL_FOREGROUND_VAL);
    flags |= (DISCL_NONEXCLUSIVE_VAL | DISCL_BACKGROUND_VAL);
    if (g_orig_SetCoop) {
        g_orig_SetCoop(self, hwnd, flags);
    }
    return DI_OK_VAL;
}

void add_right_stick_to_mouse(LONG& dx, LONG& dy) {
    // Only apply in DirectInput / Native mode (bit 1 of reserved[7]).
    // In KBM Emulation mode (bit 1 == 0), vc_console.cpp already feeds right stick into mouse_dx/dy.
    if (!g_input || !g_input->active || (g_input->reserved[7] & 2u) == 0) {
        g_rstick_acc_x = 0.0f;
        g_rstick_acc_y = 0.0f;
        g_last_rstick_qpc.QuadPart = 0;
        return;
    }

    int16_t raw_rx = 0;
    int16_t raw_ry = 0;
    bool have_stick = false;
    if ((g_input->reserved[7] & 1u) != 0) {
        uint32_t r6 = g_input->reserved[6];
        raw_rx = static_cast<int16_t>(r6 & 0xFFFFu);
        raw_ry = static_cast<int16_t>((r6 >> 16) & 0xFFFFu);
        have_stick = true;
    } else {
        DWORD now_ms = GetTickCount();
        DWORD ts = static_cast<DWORD>(InterlockedCompareExchange(reinterpret_cast<volatile LONG*>(&g_di_rstick_ts_ms), 0, 0));
        if (ts != 0 && (now_ms - ts) < 150u) {
            uint32_t packed = static_cast<uint32_t>(InterlockedCompareExchange(&g_di_rstick_packed, 0, 0));
            raw_rx = static_cast<int16_t>(packed & 0xFFFFu);
            raw_ry = static_cast<int16_t>((packed >> 16) & 0xFFFFu);
            have_stick = true;
        }
    }

    if (!have_stick) {
        g_rstick_acc_x = 0.0f;
        g_rstick_acc_y = 0.0f;
        g_last_rstick_qpc.QuadPart = 0;
        return;
    }

    if (g_qpc_freq.QuadPart == 0) QueryPerformanceFrequency(&g_qpc_freq);
    LARGE_INTEGER now_qpc{};
    QueryPerformanceCounter(&now_qpc);
    double dt = 0.016;
    if (g_last_rstick_qpc.QuadPart != 0 && g_qpc_freq.QuadPart > 0) {
        dt = static_cast<double>(now_qpc.QuadPart - g_last_rstick_qpc.QuadPart) / static_cast<double>(g_qpc_freq.QuadPart);
        if (dt < 0.0) dt = 0.0;
        if (dt > 0.05) dt = 0.05;
    }
    g_last_rstick_qpc = now_qpc;

    float rx = static_cast<float>(raw_rx) / 32767.0f;
    float ry = static_cast<float>(raw_ry) / 32767.0f;
    float mag = sqrtf(rx * rx + ry * ry);
    constexpr float kDeadzone = 0.16f;
    if (mag <= kDeadzone) {
        g_rstick_acc_x = 0.0f;
        g_rstick_acc_y = 0.0f;
        return;
    }

    float norm = (mag - kDeadzone) / (1.0f - kDeadzone);
    if (norm > 1.0f) norm = 1.0f;
    // Smooth non-linear curve: fine aiming at small tilts, crisp turning at full deflection
    float curved = norm * (0.35f + 0.65f * norm);
    float dir_x = rx / mag;
    float dir_y = -ry / mag; // +ry (stick UP) -> negative mouse lY (look UP)

    constexpr float kSpeedX = 950.0f; // DirectInput mouse counts/sec
    constexpr float kSpeedY = 720.0f;
    g_rstick_acc_x += dir_x * curved * kSpeedX * static_cast<float>(dt);
    g_rstick_acc_y += dir_y * curved * kSpeedY * static_cast<float>(dt);

    LONG ix = static_cast<LONG>(g_rstick_acc_x);
    LONG iy = static_cast<LONG>(g_rstick_acc_y);
    g_rstick_acc_x -= static_cast<float>(ix);
    g_rstick_acc_y -= static_cast<float>(iy);
    dx += ix;
    dy += iy;
}

HRESULT WINAPI hook_GetDeviceState(void* self, DWORD cbData, LPVOID lpvData) {
    ensure_ipc();
    if (!lpvData) return E_POINTER;
    TrackedDevice* dev = find_device(self);
    DevKind kind = dev ? dev->kind : DEV_UNKNOWN;

    if (kind == DEV_KEYBOARD || (kind == DEV_UNKNOWN && cbData == 256)) {
        if (g_input && g_input->active && cbData == 256) {
            memcpy(lpvData, g_input->dik_keys, 256);
        } else {
            memset(lpvData, 0, cbData);
        }
        return DI_OK_VAL;
    }

    if (kind == DEV_MOUSE || (kind == DEV_UNKNOWN && (cbData == sizeof(DIMOUSESTATE8) || cbData == sizeof(DIMOUSESTATE2_8)))) {
        memset(lpvData, 0, cbData);
        if (g_input && g_input->active) {
            LONG dx = InterlockedExchange(reinterpret_cast<volatile LONG*>(&g_input->mouse_dx), 0);
            LONG dy = InterlockedExchange(reinterpret_cast<volatile LONG*>(&g_input->mouse_dy), 0);
            LONG dz = InterlockedExchange(reinterpret_cast<volatile LONG*>(&g_input->mouse_dz), 0);
            add_right_stick_to_mouse(dx, dy);
            auto* ms = reinterpret_cast<DIMOUSESTATE8*>(lpvData);
            ms->lX = dx;
            ms->lY = dy;
            ms->lZ = dz;
            if (cbData >= sizeof(DIMOUSESTATE2_8)) {
                auto* ms2 = reinterpret_cast<DIMOUSESTATE2_8*>(lpvData);
                memcpy(ms2->rgbButtons, g_input->mouse_buttons, 8);
            } else if (cbData >= sizeof(DIMOUSESTATE8)) {
                memcpy(ms->rgbButtons, g_input->mouse_buttons, 4);
            }
        }
        return DI_OK_VAL;
    }

    if (kind == DEV_JOYSTICK || (kind == DEV_UNKNOWN && (cbData == sizeof(DIJOYSTATE8) || cbData == sizeof(DIJOYSTATE2_8)))) {
        LONG amin = dev ? dev->axis_min : 0;
        LONG amax = dev ? dev->axis_max : 65535;
        if (!g_input || !g_input->active) {
            fill_neutral_joystick(cbData, lpvData, amin, amax);
            return DI_OK_VAL;
        }
        // Try genuine hardware DirectInput8 first (with DISCL_BACKGROUND | DISCL_NONEXCLUSIVE)!
        if (g_orig_GetDeviceState) {
            if (g_orig_Poll) g_orig_Poll(self);
            HRESULT hr = g_orig_GetDeviceState(self, cbData, lpvData);
            if (FAILED(hr) && g_orig_Acquire) {
                g_orig_Acquire(self);
                if (g_orig_Poll) g_orig_Poll(self);
                hr = g_orig_GetDeviceState(self, cbData, lpvData);
            }
            if (SUCCEEDED(hr)) {
                if (cbData >= sizeof(DIJOYSTATE8)) {
                    auto* js = reinterpret_cast<DIJOYSTATE8*>(lpvData);
                    if ((g_input->reserved[7] & 1u) != 0) {
                        // XInput controller connected: ensure Classic Controls (lZ/lRz) ALSO sees the right stick
                        // when LT/RT triggers are idle (Xbox DirectInput normally leaves lRz dead!).
                        uint32_t r4 = g_input->reserved[4];
                        uint32_t r6 = g_input->reserved[6];
                        uint8_t lt = static_cast<uint8_t>((r4 >> 16) & 0xFFu);
                        uint8_t rt = static_cast<uint8_t>((r4 >> 24) & 0xFFu);
                        int16_t rx = static_cast<int16_t>(r6 & 0xFFFFu);
                        int16_t ry = static_cast<int16_t>((r6 >> 16) & 0xFFFFu);
                        if (lt < 25 && rt < 25 && (rx > 5200 || rx < -5200 || ry > 5200 || ry < -5200)) {
                            auto scale_axis = [&](int32_t v) -> LONG {
                                double norm = (static_cast<double>(v) + 32768.0) / 65535.0;
                                if (norm < 0.0) norm = 0.0;
                                if (norm > 1.0) norm = 1.0;
                                return amin + static_cast<LONG>(norm * static_cast<double>(amax - amin) + 0.5);
                            };
                            js->lZ  = scale_axis(rx);
                            js->lRz = scale_axis(-static_cast<int32_t>(ry));
                        }
                    } else if (amax > amin) {
                        // Pure DirectInput controller (e.g. native DualSense / DualShock without XInput):
                        // auto-detect right-stick axis pair (PS4/PS5 HID uses lZ/lRz with lRx/lRy triggers at amin)
                        LONG center = (amin + amax) / 2;
                        LONG half = (amax - amin) / 2;
                        if (half > 0) {
                            if (dev && !dev->rstick_probed) {
                                bool rx_near_min = (js->lRx - amin) < (half / 3);
                                bool ry_near_min = (js->lRy - amin) < (half / 3);
                                bool z_near_ctr  = abs(js->lZ  - center) < (half / 2);
                                bool rz_near_ctr = abs(js->lRz - center) < (half / 2);
                                dev->rstick_uses_z_rz = (rx_near_min && ry_near_min && z_near_ctr && rz_near_ctr) ||
                                                        (z_near_ctr && rz_near_ctr && !(abs(js->lRx - center) < (half / 2) && abs(js->lRy - center) < (half / 2)));
                                dev->rstick_probed = true;
                            }
                            bool use_z_rz = dev ? dev->rstick_uses_z_rz : false;
                            LONG ax = use_z_rz ? js->lZ  : js->lRx;
                            LONG ay = use_z_rz ? js->lRz : js->lRy;
                            double nx = static_cast<double>(ax - center) / static_cast<double>(half);
                            double ny = -static_cast<double>(ay - center) / static_cast<double>(half); // +up
                            if (nx < -1.0) nx = -1.0; else if (nx > 1.0) nx = 1.0;
                            if (ny < -1.0) ny = -1.0; else if (ny > 1.0) ny = 1.0;
                            int16_t rx16 = static_cast<int16_t>(nx * 32767.0);
                            int16_t ry16 = static_cast<int16_t>(ny * 32767.0);
                            uint32_t packed = static_cast<uint32_t>(static_cast<uint16_t>(rx16)) |
                                              (static_cast<uint32_t>(static_cast<uint16_t>(ry16)) << 16);
                            InterlockedExchange(&g_di_rstick_packed, static_cast<LONG>(packed));
                            InterlockedExchange(reinterpret_cast<volatile LONG*>(&g_di_rstick_ts_ms), static_cast<LONG>(GetTickCount()));
                        }
                    }
                }
                return DI_OK_VAL;
            }
        }
        // Fallback: synthesize exact DirectInput8 joystick state from IPC raw XInput
        fill_joystick_from_ipc(cbData, lpvData, amin, amax);
        return DI_OK_VAL;
    }

    return g_orig_GetDeviceState ? g_orig_GetDeviceState(self, cbData, lpvData) : DI_OK_VAL;
}

HRESULT WINAPI hook_GetDeviceData(void* self, DWORD cbObjectData, DIDEVICEOBJECTDATA8* rgdod, LPDWORD pdwInOut, DWORD dwFlags) {
    ensure_ipc();
    if (!pdwInOut) return E_POINTER;
    TrackedDevice* dev = find_device(self);
    if (!dev || (dev->kind != DEV_KEYBOARD && dev->kind != DEV_MOUSE)) {
        return g_orig_GetDeviceData ? g_orig_GetDeviceData(self, cbObjectData, rgdod, pdwInOut, dwFlags) : DI_OK_VAL;
    }

    DWORD max_out = *pdwInOut;
    bool peek = (dwFlags & DIGDD_PEEK_VAL) != 0;
    DWORD written = 0;
    DWORD now = GetTickCount();

    if (dev->kind == DEV_KEYBOARD) {
        uint8_t cur[256] = {};
        if (g_input && g_input->active) memcpy(cur, g_input->dik_keys, 256);
        for (DWORD k = 0; k < 256; ++k) {
            uint8_t c = (cur[k] & 0x80) ? 0x80 : 0x00;
            if (c != dev->prev_keys[k]) {
                if (rgdod && max_out > 0 && written < max_out && cbObjectData >= 16) {
                    uint8_t* slot = reinterpret_cast<uint8_t*>(rgdod) + written * cbObjectData;
                    memset(slot, 0, cbObjectData);
                    auto* ev = reinterpret_cast<DIDEVICEOBJECTDATA8*>(slot);
                    ev->dwOfs = k;
                    ev->dwData = c;
                    ev->dwTimeStamp = now;
                    ev->dwSequence = dev->seq++;
                    written++;
                    if (!peek) dev->prev_keys[k] = c;
                } else if (!rgdod) {
                    written++;
                    if (!peek) dev->prev_keys[k] = c;
                }
            }
        }
    } else if (dev->kind == DEV_MOUSE) {
        uint8_t cur[8] = {};
        if (g_input && g_input->active) memcpy(cur, g_input->mouse_buttons, 8);
        for (DWORD b = 0; b < 8; ++b) {
            uint8_t c = (cur[b] & 0x80) ? 0x80 : 0x00;
            if (c != dev->prev_btns[b]) {
                if (rgdod && max_out > 0 && written < max_out && cbObjectData >= 16) {
                    uint8_t* slot = reinterpret_cast<uint8_t*>(rgdod) + written * cbObjectData;
                    memset(slot, 0, cbObjectData);
                    auto* ev = reinterpret_cast<DIDEVICEOBJECTDATA8*>(slot);
                    ev->dwOfs = 12 + b; // DIMOFS_BUTTON0 == 12
                    ev->dwData = c;
                    ev->dwTimeStamp = now;
                    ev->dwSequence = dev->seq++;
                    written++;
                    if (!peek) dev->prev_btns[b] = c;
                } else if (!rgdod) {
                    written++;
                    if (!peek) dev->prev_btns[b] = c;
                }
            }
        }
    }

    *pdwInOut = written;
    return DI_OK_VAL;
}

HRESULT WINAPI hook_CreateDevice(void* self, REFGUID rguid, void** ppDev, LPUNKNOWN pUnk) {
    HRESULT hr = g_orig_CreateDevice(self, rguid, ppDev, pUnk);
    if (SUCCEEDED(hr) && ppDev && *ppDev) {
        DevKind kind = DEV_JOYSTICK;
        if (IsEqualGUID(rguid, kGUID_SysKeyboard)) kind = DEV_KEYBOARD;
        else if (IsEqualGUID(rguid, kGUID_SysMouse)) kind = DEV_MOUSE;
        track_device(*ppDev, kind);

        void* o;
        o = patch_vtable_slot(*ppDev, 6, reinterpret_cast<void*>(hook_SetProperty));
        if (o && o != reinterpret_cast<void*>(hook_SetProperty) && !g_orig_SetProperty) g_orig_SetProperty = reinterpret_cast<PFN_SetProperty>(o);
        o = patch_vtable_slot(*ppDev, 7, reinterpret_cast<void*>(hook_Acquire));
        if (o && o != reinterpret_cast<void*>(hook_Acquire) && !g_orig_Acquire) g_orig_Acquire = reinterpret_cast<PFN_Acquire>(o);
        o = patch_vtable_slot(*ppDev, 8, reinterpret_cast<void*>(hook_Unacquire));
        if (o && o != reinterpret_cast<void*>(hook_Unacquire) && !g_orig_Unacquire) g_orig_Unacquire = reinterpret_cast<PFN_Unacquire>(o);
        o = patch_vtable_slot(*ppDev, 9, reinterpret_cast<void*>(hook_GetDeviceState));
        if (o && o != reinterpret_cast<void*>(hook_GetDeviceState) && !g_orig_GetDeviceState) g_orig_GetDeviceState = reinterpret_cast<PFN_GetDeviceState>(o);
        o = patch_vtable_slot(*ppDev, 10, reinterpret_cast<void*>(hook_GetDeviceData));
        if (o && o != reinterpret_cast<void*>(hook_GetDeviceData) && !g_orig_GetDeviceData) g_orig_GetDeviceData = reinterpret_cast<PFN_GetDeviceData>(o);
        o = patch_vtable_slot(*ppDev, 13, reinterpret_cast<void*>(hook_SetCoop));
        if (o && o != reinterpret_cast<void*>(hook_SetCoop) && !g_orig_SetCoop) g_orig_SetCoop = reinterpret_cast<PFN_SetCoop>(o);
        o = patch_vtable_slot(*ppDev, 25, reinterpret_cast<void*>(hook_Poll));
        if (o && o != reinterpret_cast<void*>(hook_Poll) && !g_orig_Poll) g_orig_Poll = reinterpret_cast<PFN_Poll>(o);
    }
    return hr;
}

} // namespace

extern "C" {

HRESULT WINAPI DirectInput8Create(HINSTANCE hinst, DWORD dwVersion, REFIID riidltf, LPVOID* ppvOut, LPUNKNOWN punkOuter) {
    ensure_real_di8();
    if (!g_real_DirectInput8Create) return E_FAIL;
    HRESULT hr = g_real_DirectInput8Create(hinst, dwVersion, riidltf, ppvOut, punkOuter);
    if (SUCCEEDED(hr) && ppvOut && *ppvOut && is_embedded()) {
        ensure_ipc();
        void* orig = patch_vtable_slot(*ppvOut, 3, reinterpret_cast<void*>(hook_CreateDevice));
        if (orig && orig != reinterpret_cast<void*>(hook_CreateDevice) && !g_orig_CreateDevice) {
            g_orig_CreateDevice = reinterpret_cast<PFN_CreateDevice>(orig);
        }
    }
    return hr;
}

HRESULT WINAPI DllCanUnloadNow(void) {
    ensure_real_di8();
    return g_real_DllCanUnloadNow ? g_real_DllCanUnloadNow() : S_FALSE;
}

HRESULT WINAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID* ppv) {
    ensure_real_di8();
    return g_real_DllGetClassObject ? g_real_DllGetClassObject(rclsid, riid, ppv) : E_FAIL;
}

HRESULT WINAPI DllRegisterServer(void) {
    ensure_real_di8();
    return g_real_DllRegisterServer ? g_real_DllRegisterServer() : E_FAIL;
}

HRESULT WINAPI DllUnregisterServer(void) {
    ensure_real_di8();
    return g_real_DllUnregisterServer ? g_real_DllUnregisterServer() : E_FAIL;
}

const void* WINAPI GetdfDIJoystick(void) {
    ensure_real_di8();
    return g_real_GetdfDIJoystick ? g_real_GetdfDIJoystick() : nullptr;
}

BOOL APIENTRY DllMain(HMODULE hMod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hMod);
        InitializeCriticalSection(&g_lock);
        g_lock_init = true;
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_input) { UnmapViewOfFile(g_input); g_input = nullptr; }
        if (g_input_map) { CloseHandle(g_input_map); g_input_map = nullptr; }
        if (g_lock_init) { DeleteCriticalSection(&g_lock); g_lock_init = false; }
    }
    return TRUE;
}

} // extern "C"
