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
        /// <summary>The poses the app rendered with. Not part of All.</summary>
        RenderedPose = 1u << 4,
        /// <summary>Sleep until the next gaze sample is due, for fewer wakeups. Not a stream, not part of All.</summary>
        PredictGaze = 1u << 5,
        All = EyeGaze | GazeBehavior | HeadPose | TimePairs,
    }

    public enum VideoKind : uint
    {
        RgbCv = 1,
        RgbMr = 2,
    }

    public enum VideoSource : uint
    {
        Camera2 = 2,
    }

    public enum Codec : uint
    {
        H265 = 1,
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
        public uint KeyframeIntervalFrames;
        public IntPtr Label;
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
        /// <summary>Gave samples, but none for about 2 s or more. May come back.</summary>
        Lost = 3,
        /// <summary>Started, no sample yet.</summary>
        Waiting = 4,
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
}
