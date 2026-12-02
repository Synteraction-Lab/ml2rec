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
        Full = -7,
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
        /// <summary>Times that a sample came much later than the stream's rate says.</summary>
        public ulong Gaps;
        /// <summary>Samples written per second, over the last second.</summary>
        public float RateHz;
        public StreamState State;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct Health
    {
        /// <summary>Bytes due to be written and not written yet.</summary>
        public ulong WriterBacklogBytes;
        /// <summary>From here on video is dropped.</summary>
        public ulong WriterLimitBytes;
        public uint FileFailed;
        /// <summary>1 once a sync to the disk has failed: a power cut may lose data.</summary>
        public uint SyncFailed;
    }

    [StructLayout(LayoutKind.Sequential)]
    public unsafe struct NativeGazeSample
    {
        public long TNs;
        public fixed float OriginInHeadM[3];
        public fixed float DirectionInHead[3];
        public fixed float OriginInWorldM[3];
        public fixed float DirectionInWorld[3];
        public fixed float Openness[2];
        public fixed float PupilDiameter[2];
        public uint Flags;
        public uint Confidence;
    }

    /// <summary>A leased live frame, as ml2rec_live_frame. Poses are in OpenXR's axes, NaN where unknown.</summary>
    [StructLayout(LayoutKind.Sequential)]
    public unsafe struct NativeLiveFrame
    {
        public long TNs;
        public long RawCaptureTimeNs;
        public long CaptureMlTimeNs;
        public long ArrivalTNs;
        public ulong FrameNumber;
        public ulong Lease;
        public byte* Data;
        public uint Width;
        public uint Height;
        public uint CaptureTimeSource;
        public uint IntrinsicsValid;
        /// <summary>width, height, fx, fy, cx, cy, fov_deg, k1, k2, p1, p2, k3.</summary>
        public fixed float Intrinsics[12];
        public double ExposureS;
        public double Gain;
        public uint PoseValid;
        public uint Reserved0;
        public fixed float TMlworldCameraTxyzM[3];
        public fixed float TMlworldCameraQxyzw[4];
        public fixed float TWorldHeadTxyzM[3];
        public fixed float TWorldHeadQxyzw[4];
        public fixed float TMlworldHeadTxyzM[3];
        public fixed float TMlworldHeadQxyzw[4];
        public fixed float TWorldCameraTxyzM[3];
        public fixed float TWorldCameraQxyzw[4];
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct LiveFrameStats
    {
        /// <summary>Frames the reader gave.</summary>
        public ulong FramesIn;
        /// <summary>Copied, with their capture time, for the app.</summary>
        public ulong FramesPublished;
        /// <summary>Not copied: the app held every other slot.</summary>
        public ulong FramesSkipped;
        /// <summary>Copied, but no capture result came for them.</summary>
        public ulong FramesUnmatched;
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
