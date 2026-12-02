// What the recorder reports to the app: status codes, stream state and counters, the writer's health,
// live frame counts. The structs mirror native/include/ml2rec/ml2rec.h: field order, types and padding
// are part of the ABI, and NativeMethods.CheckAbi() compares every size with the native library's.
using System;
using System.Runtime.InteropServices;

namespace Ml2Rec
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
}
