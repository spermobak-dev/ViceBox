#ifndef MOD4VC_IPC_H
#define MOD4VC_IPC_H

#include <stdint.h>

#define VC_IPC_FRAME_MAP_NAME "Local\\Mod4ViceCity_FrameBuf_v1"
#define VC_IPC_INPUT_MAP_NAME "Local\\Mod4ViceCity_Input_v1"

#define VC_IPC_FRAME_MAGIC 0x56434642u /* "VCFB" */
#define VC_IPC_INPUT_MAGIC 0x5643494Eu /* "VCIN" */
#define VC_IPC_VERSION     1u

#define VC_IPC_MAX_W      1920u
#define VC_IPC_MAX_H      1080u
#define VC_IPC_SLOT_BYTES (VC_IPC_MAX_W * VC_IPC_MAX_H * 4u)

#pragma pack(push, 4)

struct VcFrameShm {
    uint32_t magic;
    uint32_t version;
    volatile int32_t write_seq;
    volatile int32_t active_slot;
    uint32_t slot_w[2];
    uint32_t slot_h[2];
    volatile int32_t vc_pid;
    volatile int32_t vc_ready;
    volatile int32_t vc_shutdown_req;
    uint32_t frame_count;
    uint32_t capture_method; /* 1=CopyRects, 2=LockBackBuffer, 3=GDI, 4=PrintWindow, 5=WGC, 11=DX11 */
    uint32_t last_hr;
    uint8_t pixels[2][VC_IPC_SLOT_BYTES];
};

struct VcInputShm {
    uint32_t magic;
    uint32_t version;
    volatile int32_t seq;
    volatile int32_t active;
    uint8_t dik_keys[256];
    uint8_t vk_keys[256];
    volatile int32_t mouse_dx;
    volatile int32_t mouse_dy;
    volatile int32_t mouse_dz;
    uint8_t mouse_buttons[8];
    int32_t cursor_x;
    int32_t cursor_y;
    uint32_t desired_w;
    uint32_t desired_h;
    uint32_t reserved[8];
};

#pragma pack(pop)

#ifdef __cplusplus
static_assert(sizeof(VcFrameShm) == 56u + 2u * VC_IPC_SLOT_BYTES, "VcFrameShm size mismatch");
static_assert(sizeof(VcInputShm) == 16u + 256u + 256u + 12u + 8u + 16u + 32u, "VcInputShm size mismatch");
#endif

#endif /* MOD4VC_IPC_H */
