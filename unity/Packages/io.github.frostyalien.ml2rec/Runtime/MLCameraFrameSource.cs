using System;
using Ml2Rec.Native;
using UnityEngine.XR.MagicLeap;

namespace Ml2Rec
{
    /// <summary>
    /// The fallback RGB path: the SDK's MLCamera, with frames taken on the camera's own thread
    /// (OnRawVideoFrameAvailable_NativeCallbackThread) and handed to the native encoder. Never
    /// subscribes to the main-thread event, which copies every frame into a managed array.
    /// </summary>
    public sealed unsafe class MLCameraFrameSource : IDisposable
    {
        readonly Recorder recorder;
        readonly int stream;
        readonly VideoOptions options;
        MLCamera camera;
        ImageFrame frame;  // reused; only the camera thread writes it

        public string Error { get; private set; }

        public MLCameraFrameSource(Recorder recorder, int stream, in VideoOptions options)
        {
            this.recorder = recorder;
            this.stream = stream;
            this.options = options;
        }

        public bool Start()
        {
            bool mr = options.Kind == VideoKind.RgbMr;
            var connect = MLCamera.ConnectContext.Create();
            connect.CamId = mr ? MLCamera.Identifier.Main : MLCamera.Identifier.CV;
            connect.Flags = mr ? MLCamera.ConnectFlag.MR : MLCamera.ConnectFlag.CamOnly;
            connect.EnableVideoStabilization = false;
            if (mr)
            {
                var info = MLCamera.MRConnectInfo.Create();
                info.MRQuality = MLCamera.MRQuality._1440x1080;
                info.MRBlendType = MLCamera.MRBlendType.Additive;
                info.FrameRate = MLCamera.CaptureFrameRate._30FPS;
                connect.MixedRealityConnectInfo = info;
            }
            camera = MLCamera.CreateAndConnect(connect);
            if (camera == null)
            {
                Error = "MLCamera connect failed";
                return false;
            }
            var config = new MLCamera.CaptureConfig
            {
                CaptureFrameRate = MLCamera.CaptureFrameRate._30FPS,
                StreamConfigs = new[]
                {
                    new MLCamera.CaptureStreamConfig
                    {
                        CaptureType = MLCamera.CaptureType.Video,
                        Width = options.Width,
                        Height = options.Height,
                        OutputFormat = MLCamera.OutputFormat.YUV_420_888,
                    },
                },
            };
            MLResult result = camera.PrepareCapture(config, out MLCamera.Metadata _);
            if (!result.IsOk)
            {
                Error = "PrepareCapture: " + result;
                return false;
            }
            camera.PreCaptureAEAWB();
            camera.OnRawVideoFrameAvailable_NativeCallbackThread += OnFrame;
            result = camera.CaptureVideoStart();
            if (!result.IsOk)
            {
                Error = "CaptureVideoStart: " + result;
                return false;
            }
            return true;
        }

        void OnFrame(MLCamera.CameraOutput output, MLCamera.ResultExtras extras, MLCamera.Metadata metadata)
        {
            if (!recorder.IsRunning || output.Planes == null || output.Planes.Length == 0) return;
            frame.RawCaptureTimeNs = extras.VCamTimestamp;
            frame.FrameNumber = (ulong)extras.FrameNumber;
            frame.Width = output.Planes[0].Width;
            frame.Height = output.Planes[0].Height;
            frame.PixelFormat = PixelFormat.Yuv420_888;
            frame.TimeSource = TimeSource.MLTime;
            int planes = Math.Min(output.Planes.Length, 3);
            for (int i = 0; i < 3; ++i)
            {
                bool has = i < planes;
                IntPtr data = has ? output.Planes[i].DataPtr : IntPtr.Zero;
                if (i == 0) frame.Plane0 = data;
                else if (i == 1) frame.Plane1 = data;
                else frame.Plane2 = data;
                frame.PlaneRowStride[i] = has ? output.Planes[i].Stride : 0;
                frame.PlanePixelStride[i] = has ? output.Planes[i].PixelStride : 0;
                frame.PlaneSize[i] = has ? output.Planes[i].Size : 0;
            }
            if (extras.Intrinsics.HasValue)
            {
                var k = extras.Intrinsics.Value;
                frame.IntrinsicsValid = 1;
                frame.Intrinsics[0] = k.Width;
                frame.Intrinsics[1] = k.Height;
                frame.Intrinsics[2] = k.FocalLength.x;
                frame.Intrinsics[3] = k.FocalLength.y;
                frame.Intrinsics[4] = k.PrincipalPoint.x;
                frame.Intrinsics[5] = k.PrincipalPoint.y;
                frame.Intrinsics[6] = k.FOV;
                for (int i = 0; i < 5; ++i)
                    frame.Intrinsics[7 + i] = k.Distortion != null && i < k.Distortion.Length ? (float)k.Distortion[i] : 0f;
            }
            else
            {
                frame.IntrinsicsValid = 0;
            }
            frame.ExposureS = double.NaN;
            frame.Gain = double.NaN;
            fixed (ImageFrame* f = &frame)
            {
                NativeMethods.ml2rec_video_submit_frame(recorder.NativeSession, stream, f);
            }
        }

        public void Dispose()
        {
            if (camera == null) return;
            camera.OnRawVideoFrameAvailable_NativeCallbackThread -= OnFrame;
            camera.CaptureVideoStop();
            camera.Disconnect();
            camera = null;
        }
    }
}
