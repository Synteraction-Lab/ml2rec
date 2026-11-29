using System;
using System.Runtime.InteropServices;

namespace Ml2Rec.Native
{
    /// <summary>The native core's C ABI. Only available in Android players.</summary>
    public static unsafe class NativeMethods
    {
        const string Lib = "ml2rec";

#if UNITY_ANDROID && !UNITY_EDITOR
        public const bool Available = true;
#else
        public const bool Available = false;
#endif

        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] public static extern uint ml2rec_abi_version();
        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] public static extern IntPtr ml2rec_version_string();
        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] public static extern IntPtr ml2rec_last_error();
        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] public static extern uint ml2rec_struct_size(uint structId);
        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] public static extern long ml2rec_clock_monotonic_ns();
        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] public static extern long ml2rec_clock_boottime_ns();

        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] public static extern IntPtr ml2rec_xr_hook_get_instance_proc_addr(IntPtr runtimeGetInstanceProcAddr);
        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] public static extern int ml2rec_xr_set_handles(ref XrHandles handles);
        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] public static extern int ml2rec_xr_predicted_display_time(out long xrTime, out long tNs);

        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] public static extern int ml2rec_session_create(out IntPtr session);
        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] public static extern void ml2rec_session_destroy(IntPtr session);
        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] public static extern int ml2rec_session_set_tag(IntPtr session, [MarshalAs(UnmanagedType.LPStr)] string key, [MarshalAs(UnmanagedType.LPStr)] string value);
        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] public static extern int ml2rec_session_enable_xr_streams(IntPtr session, uint flags);
        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] public static extern int ml2rec_session_add_video(IntPtr session, ref VideoConfig config, out int stream);
        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] public static extern int ml2rec_session_add_dummy(IntPtr session, ref DummyConfig config, out int stream);
        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] public static extern int ml2rec_session_start(IntPtr session, [MarshalAs(UnmanagedType.LPStr)] string path);
        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] public static extern int ml2rec_session_stop(IntPtr session);
        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] public static extern int ml2rec_session_write_frame(IntPtr session, FrameInput* input);
        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] public static extern int ml2rec_video_submit_frame(IntPtr session, int stream, ImageFrame* frame);
        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] public static extern int ml2rec_session_stream_count(IntPtr session);
        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] public static extern int ml2rec_session_stream_label(IntPtr session, int stream, byte* label, uint capacity);
        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] public static extern int ml2rec_session_get_stats(IntPtr session, int stream, out StreamStats stats);

        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] public static extern int ml2rec_probe_encoders([MarshalAs(UnmanagedType.LPStr)] string outDir);
        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)] public static extern int ml2rec_probe_camera2([MarshalAs(UnmanagedType.LPStr)] string outJsonPath);

        public static string LastError() => Marshal.PtrToStringAnsi(ml2rec_last_error()) ?? "";

        /// <summary>Compares every mirrored struct's size with the native library's. Returns the first mismatch, or null.</summary>
        public static string CheckAbi()
        {
            if (ml2rec_abi_version() != 1) return $"ABI version {ml2rec_abi_version()}, expected 1";
            (uint id, int size, string name)[] checks =
            {
                (1, sizeof(VideoConfig), nameof(VideoConfig)),
                (2, sizeof(ImageFrame), nameof(ImageFrame)),
                (3, sizeof(EncodedFrame), nameof(EncodedFrame)),
                (4, sizeof(FrameInput), nameof(FrameInput)),
                (5, sizeof(StreamStats), nameof(StreamStats)),
                (6, sizeof(XrHandles), nameof(XrHandles)),
                (7, sizeof(DummyConfig), nameof(DummyConfig)),
            };
            foreach (var (id, size, name) in checks)
            {
                uint native = ml2rec_struct_size(id);
                if (native != size) return $"{name}: C# {size} bytes, native {native}";
            }
            return null;
        }
    }
}
