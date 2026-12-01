using System;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Threading.Tasks;
using Ml2Rec.Native;
using UnityEngine;

namespace Ml2Rec
{
    /// <summary>Options for one RGB video stream.</summary>
    public struct VideoOptions
    {
        public VideoKind Kind;
        public int Width;
        public int Height;
        public float Fps;
        /// <summary>The encoder's target in bits per second; 0 picks a default for the size and rate.</summary>
        public int BitrateBps;
        /// <summary>Mixed reality only: 0 mixed reality, 1 virtual only, 2 camera only.</summary>
        public int MrCaptureMode;
        public string Label;

        public static VideoOptions Cv() => new VideoOptions
        {
            Kind = VideoKind.RgbCv,
            Width = 1440, Height = 1080, Fps = 30, Label = "rgb_cv",
        };

        public static VideoOptions Mr() => new VideoOptions
        {
            Kind = VideoKind.RgbMr,
            Width = 1440, Height = 1080, Fps = 30, Label = "rgb_mr",
        };
    }

    /// <summary>
    /// One recording session: a VRS file and its streams. Configure, Start, call WriteFrame once
    /// per Unity frame (RecorderDriver does this), then Stop.
    /// </summary>
    public sealed unsafe class Recorder : IDisposable
    {
        IntPtr session;
        volatile bool running;
        Task stopping;
        long lastCaptureTicks;
        long heapBytes;
        double nextHeapRead;
        readonly FrameTiming[] timings = new FrameTiming[1];

        public bool IsRunning => running;

        /// <summary>
        /// True once a write to the file has failed, for example because the disk is full. Every stream
        /// is then Failed and nothing more is recorded. Known about a second after the write.
        /// </summary>
        public bool FileFailed { get; private set; }

        public Recorder()
        {
            if (!NativeMethods.Available) throw new PlatformNotSupportedException("ml2rec runs on Magic Leap 2 only");
            string abi = NativeMethods.CheckAbi();
            if (abi != null) throw new InvalidOperationException("ml2rec ABI mismatch: " + abi);
            Check(NativeMethods.ml2rec_session_create(out session), "create");
        }

        public void SetTag(string key, string value) => Check(NativeMethods.ml2rec_session_set_tag(session, key, value), "set_tag");

        public void EnableXrStreams(XrStreams streams) => Check(NativeMethods.ml2rec_session_enable_xr_streams(session, (uint)streams), "enable_xr_streams");

        /// <summary>Head poses per second, 1 to 1000. 60 by default.</summary>
        public void SetHeadPoseRate(double hz) => Check(NativeMethods.ml2rec_session_set_head_pose_rate(session, hz), "set_head_pose_rate");

        /// <summary>The headset's accelerometers and gyroscopes, left and right, at 1024 Hz.</summary>
        public void EnableImu() => Check(NativeMethods.ml2rec_session_enable_imu(session), "enable_imu");

        public int AddVideo(in VideoOptions o)
        {
            if (o.BitrateBps < 0) throw new ArgumentOutOfRangeException(nameof(o), o.BitrateBps, "BitrateBps must not be negative");
            IntPtr label = Marshal.StringToHGlobalAnsi(o.Label ?? "");
            try
            {
                var c = new VideoConfig
                {
                    Kind = o.Kind,
                    Source = VideoSource.Camera2,
                    Codec = Codec.H265,
                    Width = (uint)o.Width,
                    Height = (uint)o.Height,
                    Fps = o.Fps,
                    BitrateBps = (uint)o.BitrateBps,
                    MrCaptureMode = (uint)o.MrCaptureMode,
                    Label = label,
                };
                Check(NativeMethods.ml2rec_session_add_video(session, ref c, out int stream), "add_video");
                return stream;
            }
            finally
            {
                Marshal.FreeHGlobal(label);
            }
        }

        /// <summary>
        /// Opens the file. Returns the first stream failure (the session still runs), or Ok. A
        /// camera opens in the background: check its stream's state for StreamState.Failed.
        /// One recording at a time: throws until another recorder's Stop, or the task of its StopAsync,
        /// has completed.
        /// </summary>
        public Status Start(string vrsPath)
        {
            var status = (Status)NativeMethods.ml2rec_session_start(session, vrsPath);
            if (status == Status.IO || status == Status.State || status == Status.InvalidArg || status == Status.Internal)
                throw new InvalidOperationException($"start: {status} {NativeMethods.LastError()}");
            running = true;
            return status;
        }

        /// <summary>One call per Unity frame, on the main thread. Allocates nothing.</summary>
        public void WriteFrame()
        {
            if (!running) return;
            long start = Stopwatch.GetTimestamp();
            FrameTimingManager.CaptureFrameTimings();
            uint n = FrameTimingManager.GetLatestTimings(1, timings);
            FrameInput input;
            input.UnityFrameCount = Time.frameCount;
            input.UnityDeltaTimeS = Time.unscaledDeltaTime;
            input.CpuMainThreadMs = n > 0 ? (float)timings[0].cpuMainThreadFrameTime : float.NaN;
            // ML2 reports 0 for these: that means not measured.
            input.CpuRenderThreadMs = n > 0 && timings[0].cpuRenderThreadFrameTime > 0 ? (float)timings[0].cpuRenderThreadFrameTime : float.NaN;
            input.GpuFrameMs = n > 0 && timings[0].gpuFrameTime > 0 ? (float)timings[0].gpuFrameTime : float.NaN;
            input.MainThreadCaptureMs = (float)(lastCaptureTicks * 1000.0 / Stopwatch.Frequency);
            input.Reserved0 = 0;
            input.GcAllocatedBytes = HeapBytes();
            // Last, so that it is as close as possible to the core's CLOCK_MONOTONIC read.
            input.UnityRealtimeS = Time.realtimeSinceStartupAsDouble;
            if (NativeMethods.ml2rec_session_write_frame(session, &input) == (int)Status.IO) FileFailed = true;
            lastCaptureTicks = Stopwatch.GetTimestamp() - start;
        }

        // Too slow to read on every frame.
        long HeapBytes()
        {
            double now = Time.realtimeSinceStartupAsDouble;
            if (now >= nextHeapRead)
            {
                nextHeapRead = now + 1;
                heapBytes = GC.GetTotalMemory(false);
            }
            return heapBytes;
        }

        /// <summary>Every stream of the session. The eye, head and housekeeping streams exist after Start.</summary>
        public int StreamCount => NativeMethods.ml2rec_session_stream_count(session);

        public string GetLabel(int stream)
        {
            byte* label = stackalloc byte[128];
            Check(NativeMethods.ml2rec_session_stream_label(session, stream, label, 128), "stream_label");
            return Marshal.PtrToStringAnsi((IntPtr)label);
        }

        public StreamStats GetStats(int stream)
        {
            NativeMethods.ml2rec_session_get_stats(session, stream, out StreamStats s);
            return s;
        }

        /// <summary>
        /// Stops capture and closes the file, blocking for most of a second when cameras run.
        /// </summary>
        public void Stop()
        {
            StopAsync().GetAwaiter().GetResult();
        }

        /// <summary>
        /// Like Stop, but on a background thread. The task completes when the file is closed. GetStats and
        /// GetLabel stay usable; WriteFrame does nothing from here on.
        /// </summary>
        public Task StopAsync()
        {
            if (!running) return stopping ?? Task.CompletedTask;
            running = false;
            stopping = Task.Run(() => Check(NativeMethods.ml2rec_session_stop(session), "stop"));
            return stopping;
        }

        public void Dispose()
        {
            if (session == IntPtr.Zero) return;
            try
            {
                Stop();
            }
            finally
            {
                NativeMethods.ml2rec_session_destroy(session);
                session = IntPtr.Zero;
            }
        }

        static void Check(int status, string what)
        {
            if (status != 0) throw new InvalidOperationException($"ml2rec {what}: {(Status)status} {NativeMethods.LastError()}");
        }
    }

    /// <summary>Calls Recorder.WriteFrame once per frame.</summary>
    [DefaultExecutionOrder(-1000)]
    public sealed class RecorderDriver : MonoBehaviour
    {
        public Recorder Recorder;

        void Update() => Recorder?.WriteFrame();
    }
}
