// Mirrors of the structs in native/include/ml2rec/ml2rec.h. Field order, types and padding are
// part of the ABI; NativeMethods.CheckAbi() compares every size with the native library's.
using System;
using System.Runtime.InteropServices;

namespace Ml2Rec.Native
{
    public enum Status
    {
        Ok = 0,
        InvalidArg = -1,
        State = -2,
        IO = -3,
        Unsupported = -4,
        Device = -5,
        Internal = -6,
    }

    [Flags]
    public enum XrStreams : uint
    {
        None = 0,
        EyeGaze = 1u << 0,
        GazeBehavior = 1u << 1,
        HeadPose = 1u << 2,
        TimePairs = 1u << 3,
        All = EyeGaze | GazeBehavior | HeadPose | TimePairs,
    }

    public enum VideoKind : uint
    {
        RgbCv = 1,
        RgbMr = 2,
    }

    public enum VideoSource : uint
    {
        Encoded = 0,
        Buffer = 1,
        Camera2 = 2,
    }

    public enum Codec : uint
    {
        H265 = 1,
    }

    public enum PixelFormat : uint
    {
        Yuv420_888 = 1,
        Nv12 = 2,
    }

    public enum TimeSource : uint
    {
        Monotonic = 0,
        MLTime = 1,
        Boottime = 2,
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct VideoConfig
    {
        public VideoKind Kind;
        public VideoSource Source;
        public Codec Codec;
        public uint Width;
        public uint Height;
        public uint BitrateBps;
        public float Fps;
        public uint MrCaptureMode;
        public uint TwinEveryN;
        public uint KeyframeIntervalFrames;
        public IntPtr Label;
        public IntPtr TwinDir;
    }

    [StructLayout(LayoutKind.Sequential)]
    public unsafe struct ImageFrame
    {
        public long RawCaptureTimeNs;
        public ulong FrameNumber;
        public IntPtr Plane0;
        public IntPtr Plane1;
        public IntPtr Plane2;
        public fixed uint PlaneRowStride[3];
        public fixed uint PlanePixelStride[3];
        public fixed uint PlaneSize[3];
        public uint Width;
        public uint Height;
        public PixelFormat PixelFormat;
        public TimeSource TimeSource;
        public uint IntrinsicsValid;
        public fixed float Intrinsics[12];
        public double ExposureS;
        public double Gain;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct EncodedFrame
    {
        public long CaptureTNs;
        public long RawCaptureTimeNs;
        public ulong FrameNumber;
        public IntPtr Data;
        public uint Size;
        public uint IsKeyframe;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct FrameInput
    {
        public long UnityFrameCount;
        public double UnityRealtimeS;
        public float UnityDeltaTimeS;
        public float CpuMainThreadMs;
        public float CpuRenderThreadMs;
        public float GpuFrameMs;
        public float MainThreadCaptureMs;
        public uint Reserved0;
        public long GcAllocatedBytes;
    }

    public enum StreamState : uint
    {
        /// <summary>Not started, or stopped without a problem.</summary>
        Idle = 0,
        Running = 1,
        /// <summary>Did not start, or its camera or encoder failed. Stays so.</summary>
        Failed = 2,
        /// <summary>Started, but nothing was written for about 2 s or more.</summary>
        NoData = 3,
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct StreamStats
    {
        public ulong FramesIn;
        public ulong FramesWritten;
        public ulong FramesDropped;
        public ulong BytesWritten;
        public long LastTNs;
        public StreamState State;
        public uint Reserved0;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct XrHandles
    {
        public ulong Instance;
        public ulong Session;
        public ulong AppSpace;
        public ulong Reserved;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct DummyConfig
    {
        public float RateHz;
        public uint BytesPerRecord;
    }
}
