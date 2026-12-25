import ctypes
import mmap
import os
import struct
import subprocess
import sys
import time
import zlib

ROOT_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VC_EXE = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT_DIR, "Grand Theft Auto Vice City", "gta-vc.exe")
VC_DIR = os.path.dirname(VC_EXE)
OUT_PNG = os.path.join(ROOT_DIR, "build", "test_frame.png")

MAX_W = 1920
MAX_H = 1080
SLOT_BYTES = MAX_W * MAX_H * 4
FRAME_HDR_FMT = "<IIiiIIIIiiiIII"  # 12 fields? let's compute carefully:
# magic(4) version(4) write_seq(4) active_slot(4) slot_w[2](8) slot_h[2](8) vc_pid(4) vc_ready(4) vc_shutdown_req(4) frame_count(4) capture_method(4) last_hr(4) = 56? Wait!
# Let's check exact struct size from vc_ipc.h:
# uint32 magic(0), version(4)
# int32 write_seq(8), active_slot(12)
# uint32 slot_w[2](16,20), slot_h[2](24,28)
# int32 vc_pid(32), vc_ready(36), vc_shutdown_req(40)
# uint32 frame_count(44), capture_method(48), last_hr(52) -> total header = 56? Wait! static_assert in vc_ipc.h says 48u! Let's recount!
# 0:magic, 4:version, 8:write_seq, 12:active_slot, 16:slot_w0, 20:slot_w1, 24:slot_h0, 28:slot_h1, 32:vc_pid, 36:vc_ready, 40:vc_shutdown_req, 44:frame_count, 48:capture_method, 52:last_hr => 56 bytes!

FRAME_HDR_SIZE = 56
FRAME_TOTAL = FRAME_HDR_SIZE + 2 * SLOT_BYTES
INPUT_TOTAL = 16 + 256 + 256 + 12 + 8 + 16 + 32

def write_png_rgba(path, w, h, rgba):
    def chunk(ctype, data):
        c = ctype + data
        return struct.pack(">I", len(data)) + c + struct.pack(">I", zlib.crc32(c) & 0xFFFFFFFF)
    raw = bytearray()
    stride = w * 4
    for y in range(h):
        raw.append(0)
        raw.extend(rgba[y * stride : (y + 1) * stride])
    ihdr = struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", ihdr))
        f.write(chunk(b"IDAT", zlib.compress(bytes(raw), 6)))
        f.write(chunk(b"IEND", b""))

def main():
    fm = mmap.mmap(-1, FRAME_TOTAL, tagname=r"Local\Mod4ViceCity_FrameBuf_v1", access=mmap.ACCESS_WRITE)
    im = mmap.mmap(-1, INPUT_TOTAL, tagname=r"Local\Mod4ViceCity_Input_v1", access=mmap.ACCESS_WRITE)

    # Zero headers and set active input
    fm.seek(0)
    fm.write(struct.pack("<IIiiIIIIiiiIII",
        0x56434642, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0))
    im.seek(0)
    im.write(struct.pack("<IIii", 0x5643494E, 1, 1, 1))

    env = os.environ.copy()
    env["MOD4VC_EMBEDDED"] = "1"
    print("Launching gta-vc.exe with MOD4VC_EMBEDDED=1 ...")
    proc = subprocess.Popen([VC_EXE], cwd=VC_DIR, env=env)
    print(f"Spawned PID={proc.pid}")

    try:
        t0 = time.time()
        ready = False
        while time.time() - t0 < 20.0:
            if proc.poll() is not None:
                print(f"ERROR: gta-vc.exe exited early with code {proc.returncode}")
                return 1
            fm.seek(0)
            hdr = struct.unpack("<IIiiIIIIiiiIII", fm.read(FRAME_HDR_SIZE))
            magic, ver, wseq, slot, sw0, sw1, sh0, sh1, pid, vc_ready, sreq, fcnt, meth, hr = hdr
            if vc_ready and wseq > 5:
                print(f"READY at {time.time()-t0:.2f}s! seq={wseq} slot={slot} size={(sw0,sh0) if slot==0 else (sw1,sh1)} method={meth} hr=0x{hr:08x}")
                ready = True
                break
            time.sleep(0.1)

        if not ready:
            fm.seek(0)
            hdr = struct.unpack("<IIiiIIIIiiiIII", fm.read(FRAME_HDR_SIZE))
            print(f"TIMEOUT waiting for frames! hdr={hdr}")
            return 2

        # Send SPACE/RETURN pulses to skip intro movies
        for key_dik in (0x39, 0x1C, 0x39, 0x1C):
            im.seek(16 + key_dik)
            im.write(b"\x80")
            time.sleep(0.15)
            im.seek(16 + key_dik)
            im.write(b"\x00")
            time.sleep(0.6)

        time.sleep(1.5)
        fm.seek(0)
        hdr = struct.unpack("<IIiiIIIIiiiIII", fm.read(FRAME_HDR_SIZE))
        magic, ver, wseq, slot, sw0, sw1, sh0, sh1, pid, vc_ready, sreq, fcnt, meth, hr = hdr
        slot &= 1
        w = sw0 if slot == 0 else sw1
        h = sh0 if slot == 0 else sh1
        fm.seek(FRAME_HDR_SIZE + slot * SLOT_BYTES)
        rgba = fm.read(w * h * 4)

        # Sample brightness
        nonblack = 0
        total_sum = 0
        step = max(4, (len(rgba) // 4 // 1000) * 4)
        samples = 0
        for i in range(0, len(rgba), step):
            r, g, b, a = rgba[i], rgba[i+1], rgba[i+2], rgba[i+3]
            if r + g + b > 10:
                nonblack += 1
            total_sum += r + g + b
            samples += 1
        avg = total_sum / max(1, samples * 3)
        print(f"Captured {w}x{h}, seq={wseq}, frames={fcnt}, avg_rgb={avg:.1f}, nonblack={nonblack}/{samples}")
        write_png_rgba(OUT_PNG, w, h, rgba)
        print(f"Saved {OUT_PNG}")

        # Request clean shutdown
        fm.seek(40)
        fm.write(struct.pack("<i", 1))
        try:
            proc.wait(timeout=3.0)
            print(f"Clean shutdown! exit_code={proc.returncode}")
        except subprocess.TimeoutExpired:
            print("Shutdown timed out, terminating...")
            proc.kill()
        return 0
    finally:
        if proc.poll() is None:
            proc.kill()
        fm.close()
        im.close()

if __name__ == "__main__":
    sys.exit(main())
