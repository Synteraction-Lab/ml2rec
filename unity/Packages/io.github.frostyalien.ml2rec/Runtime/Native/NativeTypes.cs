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
