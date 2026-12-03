using System;
using Ml2Rec.Native;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ml2Rec
{
    /// <summary>
    /// A leased frame of the RGB camera, from Recorder.TryAcquireLatestFrame. The pixels are the library's
    /// own memory, not a copy: read them, then Dispose the lease to give its slot back. Any thread.
    /// </summary>
    public unsafe struct LiveFrame : IDisposable
    {
        Recorder recorder;
        INativeSession session;
#if ENABLE_UNITY_COLLECTIONS_CHECKS
        AtomicSafetyHandle safety;
#endif

        /// <summary>The frame as the core gives it: times, intrinsics and poses in OpenXR's axes.</summary>
        public NativeLiveFrame Native;

        /// <summary>The luma, Height rows of Width bytes.</summary>
        public NativeArray<byte>.ReadOnly Y;

        /// <summary>The chroma, Height / 2 rows of Width bytes: U and V in turn (NV12), full range.</summary>
        public NativeArray<byte>.ReadOnly UV;

        /// <summary>The picture's size in pixels, as the rgb_cv stream records it.</summary>
        public int Width => (int)Native.Width;
        public int Height => (int)Native.Height;

        /// <summary>The capture time on Clock's clock, as the recorded frame's: pass it to TryGetGazeAt.</summary>
        public long TNs => Native.TNs;

        /// <summary>Whether CameraPosition and CameraRotation are known.</summary>
        public bool CameraPoseValid => !float.IsNaN(Native.TWorldCameraQxyzw[3]);

        /// <summary>
        /// The camera at the exposure in `world`, the recording's OpenXR space, turned into Unity's axes. That
        /// is not the tracking space that GazeSample uses: `world` is the core's own space, which
        /// WorldSpace.TryFromUnity converts into.
        /// </summary>
        public Vector3 CameraPosition
        {
            get
            {
                fixed (float* t = Native.TWorldCameraTxyzM) return Coordinates.FromOpenXr(t);
            }
        }

        /// <summary>Like CameraPosition. The camera looks down its -z axis in OpenXR's axes, +z in Unity's.</summary>
        public Quaternion CameraRotation
        {
            get
            {
                fixed (float* q = Native.TWorldCameraQxyzw) return Coordinates.Convert(new Quaternion(q[0], q[1], q[2], q[3]));
            }
        }

        internal LiveFrame(Recorder recorder, INativeSession session, in NativeLiveFrame native)
        {
            this.recorder = recorder;
            this.session = session;
            Native = native;
            int luma = (int)(native.Width * native.Height);
            var y = NativeArrayUnsafeUtility.ConvertExistingDataToNativeArray<byte>(native.Data, luma, Allocator.None);
            var uv = NativeArrayUnsafeUtility.ConvertExistingDataToNativeArray<byte>(native.Data + luma, luma / 2, Allocator.None);
#if ENABLE_UNITY_COLLECTIONS_CHECKS
            safety = AtomicSafetyHandle.Create();
            NativeArrayUnsafeUtility.SetAtomicSafetyHandle(ref y, safety);
            NativeArrayUnsafeUtility.SetAtomicSafetyHandle(ref uv, safety);
#endif
            Y = y.AsReadOnly();
            UV = uv.AsReadOnly();
        }

        /// <summary>Gives the frame back. Its pixels must not be read afterwards. Once per lease.</summary>
        public void Dispose()
        {
            if (recorder == null) return;
#if ENABLE_UNITY_COLLECTIONS_CHECKS
            AtomicSafetyHandle.Release(safety);
#endif
            recorder.ReleaseFrame(session, Native.Lease);
            recorder = null;
            session = null;
        }
    }
}
