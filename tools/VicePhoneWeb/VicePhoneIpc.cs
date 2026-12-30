using System.IO.MemoryMappedFiles;
using System.Runtime.InteropServices;
using System.Runtime.Intrinsics;
using System.Runtime.Intrinsics.X86;
using System.Text;

namespace VicePhoneWeb;

internal enum VicePhoneState : uint
{
    Starting = 0,
    Idle = 1,
    Loading = 2,
    Playing = 3,
    Sleeping = 4,
    Error = 5,
}

internal enum VicePhoneService : uint
{
    None = 0,
    TikTok = 1,
    Shorts = 2,
    YouTube = 3,
}

internal enum VicePhoneCmd : uint
{
    None = 0,
    OpenTikTok = 1,
    OpenShorts = 2,
    NextVideo = 3,
    PrevVideo = 4,
    TogglePlay = 5,
    ToggleMute = 6,
    Like = 7,
    Sleep = 8,
    Wake = 9,
    Reload = 10,
    ToggleLoginWin = 11,
    ClickNorm = 12,
    Scroll = 13,
    OpenYouTube = 14,
    GoBack = 15,
    Quit = 99,
}

internal enum VicePhoneInputEventType : uint
{
    None = 0,
    MouseMove = 1,
    MouseDown = 2,
    MouseUp = 3,
    MouseWheel = 4,
    KeyChar = 5,
    KeyVk = 6,
}

[StructLayout(LayoutKind.Sequential, Pack = 1)]
internal struct VicePhoneInputEvent
{
    public VicePhoneInputEventType Type;
    public int X;
    public int Y;
    public int Arg;
}

internal sealed unsafe class VicePhoneShm : IDisposable
{
    public const string ShmName = "Local\\VicePhone_SHM_v1";
    public const uint ShmMagic = 0x5650484Eu;
    public const uint ShmVersion = 3u;

    public const int FrameW = 360;
    public const int FrameH = 640;
    public const int FrameStride = FrameW * 4;
    public const int FrameBytes = FrameStride * FrameH;
    public const int HeaderBytes = 4096;
    public const int TotalBytes = HeaderBytes + FrameBytes * 2;
    public const int InputRingSize = 32;

    // Exact header byte offsets matching vice_phone_ipc.h
    private const int OffMagic = 0;
    private const int OffVersion = 4;
    private const int OffWidth = 8;
    private const int OffHeight = 12;
    private const int OffFrameSeq = 16;
    private const int OffActiveBuf = 20;
    private const int OffHostPid = 24;
    private const int OffHostState = 28;
    private const int OffActiveService = 32;
    private const int OffIsMuted = 36;
    private const int OffIsPaused = 40;
    private const int OffLoginWinVis = 44;
    private const int OffCaptureFps = 48;
    private const int OffCaptureUs = 52;
    private const int OffCmdSeq = 56;
    private const int OffCmdAck = 60;
    private const int OffCmdType = 64;
    private const int OffCmdArg0 = 68;
    private const int OffCmdArg1 = 72;
    private const int OffFrameService = 76;
    private const int OffPluginHeartbeat = 80;
    private const int OffHostHeartbeat = 88;
    private const int OffStatusText = 96;
    private const int OffEvtWrite = 224;
    private const int OffEvtRead = 228;
    private const int OffEvtRing = 232;
    private const int OffDesiredService = 744;
    private const int OffDesiredActive = 748;
    private const int OffHostHwnd = 752;
    private const int OffWgcActive = 760;

    private readonly MemoryMappedFile _mmf;
    private readonly MemoryMappedViewAccessor _accessor;
    private byte* _basePtr;
    private bool _hasPublished;
    private VicePhoneService _lastPublishedService = VicePhoneService.None;

    public VicePhoneShm(string? shmName = null)
    {
        _mmf = MemoryMappedFile.CreateOrOpen(shmName ?? ShmName, TotalBytes, MemoryMappedFileAccess.ReadWrite);
        _accessor = _mmf.CreateViewAccessor(0, TotalBytes, MemoryMappedFileAccess.ReadWrite);
        byte* ptr = null;
        _accessor.SafeMemoryMappedViewHandle.AcquirePointer(ref ptr);
        _basePtr = ptr;

        if (ReadU32(OffMagic) != ShmMagic || ReadU32(OffVersion) != ShmVersion)
        {
            new Span<byte>(_basePtr, HeaderBytes).Clear();
            WriteU32(OffMagic, ShmMagic);
            WriteU32(OffVersion, ShmVersion);
            WriteU32(OffWidth, FrameW);
            WriteU32(OffHeight, FrameH);
        }

        WriteU32(OffHostPid, (uint)Environment.ProcessId);
        WriteU32(OffHostState, (uint)VicePhoneState.Starting);
        TouchHostHeartbeat();
    }

    private uint ReadU32(int offset) => Volatile.Read(ref *(uint*)(_basePtr + offset));
    private int ReadI32(int offset) => Volatile.Read(ref *(int*)(_basePtr + offset));
    private ulong ReadU64(int offset) => Volatile.Read(ref *(ulong*)(_basePtr + offset));

    private void WriteU32(int offset, uint val) => Volatile.Write(ref *(uint*)(_basePtr + offset), val);
    private void WriteU64(int offset, ulong val) => Volatile.Write(ref *(ulong*)(_basePtr + offset), val);

    public void SetState(VicePhoneState state) => WriteU32(OffHostState, (uint)state);
    public void SetService(VicePhoneService svc) => WriteU32(OffActiveService, (uint)svc);
    public void SetMuted(bool muted) => WriteU32(OffIsMuted, muted ? 1u : 0u);
    public void SetPaused(bool paused) => WriteU32(OffIsPaused, paused ? 1u : 0u);
    public void SetLoginWindowVisible(bool vis) => WriteU32(OffLoginWinVis, vis ? 1u : 0u);
    public void SetPerf(uint fps, uint captureUs)
    {
        WriteU32(OffCaptureFps, fps);
        WriteU32(OffCaptureUs, captureUs);
    }

    public void TouchHostHeartbeat() => WriteU64(OffHostHeartbeat, (ulong)Environment.TickCount64);
    public ulong PluginHeartbeatMs => ReadU64(OffPluginHeartbeat);
    public VicePhoneService DesiredService => (VicePhoneService)ReadU32(OffDesiredService);
    public bool DesiredActive => ReadU32(OffDesiredActive) != 0;
    public bool WgcActive => ReadU32(OffWgcActive) != 0;
    public void SetHostHwnd(ulong hwnd) => WriteU64(OffHostHwnd, hwnd);

    public void SetStatus(string text)
    {
        var bytes = Encoding.UTF8.GetBytes(text);
        int len = Math.Min(bytes.Length, 127);
        var dst = new Span<byte>(_basePtr + OffStatusText, 128);
        dst.Clear();
        bytes.AsSpan(0, len).CopyTo(dst);
    }

    public bool TryPollCommand(out VicePhoneCmd cmd, out int arg0, out int arg1)
    {
        uint seq = ReadU32(OffCmdSeq);
        uint ack = ReadU32(OffCmdAck);
        if (seq != ack)
        {
            cmd = (VicePhoneCmd)ReadU32(OffCmdType);
            arg0 = ReadI32(OffCmdArg0);
            arg1 = ReadI32(OffCmdArg1);
            WriteU32(OffCmdAck, seq);
            return true;
        }
        cmd = VicePhoneCmd.None;
        arg0 = 0;
        arg1 = 0;
        return false;
    }

    public bool TryPopInputEvent(out VicePhoneInputEvent evt)
    {
        uint r = ReadU32(OffEvtRead);
        uint w = ReadU32(OffEvtWrite);
        if (r != w)
        {
            uint slot = r % InputRingSize;
            evt = *(VicePhoneInputEvent*)(_basePtr + OffEvtRing + (int)(slot * 16));
            Thread.MemoryBarrier();
            WriteU32(OffEvtRead, r + 1u);
            return true;
        }
        evt = default;
        return false;
    }

    public bool PublishBgraFrame(byte* srcBgra, VicePhoneService frameService)
    {
        uint curBuf = ReadU32(OffActiveBuf) & 1u;
        uint nextBuf = curBuf ^ 1u;
        byte* prev = _basePtr + HeaderBytes + (curBuf * FrameBytes);
        byte* dst = _basePtr + HeaderBytes + (nextBuf * FrameBytes);

        bool changed = !_hasPublished || _lastPublishedService != frameService;
        int i = 0;

        if (Avx2.IsSupported)
        {
            var shuf = Vector256.Create(
                (byte)2, 1, 0, 3, 6, 5, 4, 7, 10, 9, 8, 11, 14, 13, 12, 15,
                2, 1, 0, 3, 6, 5, 4, 7, 10, 9, 8, 11, 14, 13, 12, 15);
            var alphaMask = Vector256.Create(0xFF000000u).AsByte();
            int vecEnd = FrameBytes - 31;
            for (; i < vecEnd; i += 32)
            {
                var bgra = Avx.LoadVector256(srcBgra + i);
                var rgba = Avx2.Or(Avx2.Shuffle(bgra, shuf), alphaMask);
                Avx.Store(dst + i, rgba);
                if (!changed)
                {
                    var oldv = Avx.LoadVector256(prev + i);
                    if (Avx2.MoveMask(Avx2.CompareEqual(rgba, oldv)) != -1)
                        changed = true;
                }
            }
        }
        else if (Ssse3.IsSupported)
        {
            var shuf = Vector128.Create(
                (byte)2, 1, 0, 3, 6, 5, 4, 7, 10, 9, 8, 11, 14, 13, 12, 15);
            var alphaMask = Vector128.Create(0xFF000000u).AsByte();
            int vecEnd = FrameBytes - 15;
            for (; i < vecEnd; i += 16)
            {
                var bgra = Sse2.LoadVector128(srcBgra + i);
                var rgba = Sse2.Or(Ssse3.Shuffle(bgra, shuf), alphaMask);
                Sse2.Store(dst + i, rgba);
                if (!changed)
                {
                    var oldv = Sse2.LoadVector128(prev + i);
                    if (Sse2.MoveMask(Sse2.CompareEqual(rgba, oldv)) != 0xFFFF)
                        changed = true;
                }
            }
        }

        uint* s32 = (uint*)(srcBgra + i);
        uint* d32 = (uint*)(dst + i);
        uint* p32 = (uint*)(prev + i);
        int rem = (FrameBytes - i) / 4;
        for (int k = 0; k < rem; k++)
        {
            uint px = s32[k];
            uint outPx = 0xFF000000u | ((px & 0x000000FFu) << 16) | (px & 0x0000FF00u) | ((px >> 16) & 0x000000FFu);
            d32[k] = outPx;
            if (!changed && p32[k] != outPx)
                changed = true;
        }

        if (!changed)
            return false;

        _hasPublished = true;
        _lastPublishedService = frameService;
        Thread.MemoryBarrier();
        WriteU32(OffFrameService, (uint)frameService);
        WriteU32(OffActiveBuf, nextBuf);
        WriteU32(OffFrameSeq, ReadU32(OffFrameSeq) + 1u);
        return true;
    }

    public byte[] CopyLatestRgba()
    {
        uint cur = ReadU32(OffActiveBuf) & 1u;
        byte[] copy = new byte[FrameBytes];
        Marshal.Copy((IntPtr)(_basePtr + HeaderBytes + cur * FrameBytes), copy, 0, FrameBytes);
        return copy;
    }

    public void Dispose()
    {
        if (_basePtr != null)
        {
            WriteU32(OffHostState, (uint)VicePhoneState.Idle);
            WriteU32(OffHostPid, 0);
            _accessor.SafeMemoryMappedViewHandle.ReleasePointer();
            _basePtr = null;
        }
        _accessor.Dispose();
        _mmf.Dispose();
    }
}
