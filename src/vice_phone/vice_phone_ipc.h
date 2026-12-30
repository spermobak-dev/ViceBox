#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VP_SHM_NAME          "Local\\VicePhone_SHM_v1"
#define VP_SHM_MAGIC         0x5650484Eu /* 'VPHN' */
#define VP_SHM_VERSION       3u

#define VP_FRAME_W           360u
#define VP_FRAME_H           640u
#define VP_FRAME_STRIDE      (VP_FRAME_W * 4u)
#define VP_FRAME_BYTES       (VP_FRAME_STRIDE * VP_FRAME_H) /* 921600 bytes (~0.9 MB) */
#define VP_HEADER_BYTES      4096u
#define VP_SHM_TOTAL_BYTES   (VP_HEADER_BYTES + VP_FRAME_BYTES * 2u)
#define VP_INPUT_RING_SIZE   32u

enum VicePhoneState : uint32_t {
    VP_STATE_STARTING = 0,
    VP_STATE_IDLE     = 1,
    VP_STATE_LOADING  = 2,
    VP_STATE_PLAYING  = 3,
    VP_STATE_SLEEPING = 4,
    VP_STATE_ERROR    = 5
};

enum VicePhoneService : uint32_t {
    VP_SERVICE_NONE    = 0,
    VP_SERVICE_TIKTOK  = 1,
    VP_SERVICE_SHORTS  = 2,
    VP_SERVICE_YOUTUBE = 3
};

enum VicePhoneCmd : uint32_t {
    VP_CMD_NONE             = 0,
    VP_CMD_OPEN_TIKTOK      = 1,
    VP_CMD_OPEN_SHORTS      = 2,
    VP_CMD_NEXT_VIDEO       = 3,
    VP_CMD_PREV_VIDEO       = 4,
    VP_CMD_TOGGLE_PLAY      = 5,
    VP_CMD_TOGGLE_MUTE      = 6,
    VP_CMD_LIKE             = 7,
    VP_CMD_SLEEP            = 8,
    VP_CMD_WAKE             = 9,
    VP_CMD_RELOAD           = 10,
    VP_CMD_TOGGLE_LOGIN_WIN = 11,
    VP_CMD_CLICK_NORM       = 12,
    VP_CMD_SCROLL           = 13,
    VP_CMD_OPEN_YOUTUBE     = 14,
    VP_CMD_GO_BACK          = 15,
    VP_CMD_QUIT             = 99
};

enum VicePhoneInputEventType : uint32_t {
    VP_EVT_NONE        = 0,
    VP_EVT_MOUSE_MOVE  = 1, /* x, y in 0..360, 0..640 */
    VP_EVT_MOUSE_DOWN  = 2, /* x, y, arg = button (0=left, 1=right) */
    VP_EVT_MOUSE_UP    = 3, /* x, y, arg = button */
    VP_EVT_MOUSE_WHEEL = 4, /* x, y, arg = deltaY (positive = scroll down) */
    VP_EVT_KEY_CHAR    = 5, /* arg = Unicode codepoint */
    VP_EVT_KEY_VK      = 6  /* arg = Win32 VK (Backspace=8, Enter=13, Escape=27, arrows) */
};

#pragma pack(push, 1)
typedef struct VicePhoneInputEvent {
    uint32_t type; /* VicePhoneInputEventType */
    int32_t  x;    /* 0..VP_FRAME_W */
    int32_t  y;    /* 0..VP_FRAME_H */
    int32_t  arg;  /* button / wheel delta / codepoint / vk */
} VicePhoneInputEvent;

typedef struct VicePhoneHeader {
    uint32_t magic;                 /* offset 0   */
    uint32_t version;               /* offset 4   */
    uint32_t width;                 /* offset 8   */
    uint32_t height;                /* offset 12  */

    volatile uint32_t frame_seq;    /* offset 16  */
    volatile uint32_t active_buf;   /* offset 20  (0 or 1) */
    volatile uint32_t host_pid;     /* offset 24  */
    volatile uint32_t host_state;   /* offset 28  (VicePhoneState) */

    volatile uint32_t active_service;       /* offset 32 (VicePhoneService) */
    volatile uint32_t is_muted;             /* offset 36 */
    volatile uint32_t is_paused;            /* offset 40 */
    volatile uint32_t login_window_visible; /* offset 44 */

    volatile uint32_t capture_fps;  /* offset 48  */
    volatile uint32_t capture_us;   /* offset 52  */
    volatile uint32_t cmd_seq;      /* offset 56  */
    volatile uint32_t cmd_ack;      /* offset 60  */

    volatile uint32_t cmd_type;     /* offset 64  (VicePhoneCmd) */
    volatile int32_t  cmd_arg0;     /* offset 68  */
    volatile int32_t  cmd_arg1;     /* offset 72  */
    volatile uint32_t frame_service;/* offset 76  (VicePhoneService) */

    volatile uint64_t plugin_heartbeat_ms; /* offset 80 */
    volatile uint64_t host_heartbeat_ms;   /* offset 88 */

    char status_text[128];          /* offset 96..223 */

    /* SPSC mouse & keyboard event ring (plugin -> WebView2 host) */
    volatile uint32_t evt_write;    /* offset 224 */
    volatile uint32_t evt_read;     /* offset 228 */
    VicePhoneInputEvent evt_ring[VP_INPUT_RING_SIZE]; /* offset 232..743 (32 * 16 = 512 bytes) */

    /* Persistent state sync + zero-stall WGC capture handoff (backward-compatible with v3) */
    volatile uint32_t desired_service; /* offset 744 (VicePhoneService) */
    volatile uint32_t desired_active;  /* offset 748 (0=sleep, 1=open) */
    volatile uint64_t host_hwnd;       /* offset 752 (VicePhoneWeb top-level HWND for WGC) */
    volatile uint32_t wgc_active;      /* offset 760 (1=plugin WGC capturing -> host skips PrintWindow) */
    volatile uint32_t reserved_pad;    /* offset 764 */

    uint8_t padding[VP_HEADER_BYTES - 768];
} VicePhoneHeader;
#pragma pack(pop)

#ifdef __cplusplus
static_assert(sizeof(VicePhoneInputEvent) == 16, "VicePhoneInputEvent must be 16 bytes");
static_assert(sizeof(VicePhoneHeader) == VP_HEADER_BYTES, "VicePhoneHeader must be 4096 bytes");
#endif

#ifdef __cplusplus
}
#endif
