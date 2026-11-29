// Device test app: runs one probe or recording per launch, chosen by intent extras, writes its
// results under persistentDataPath/runs/<run>/ and quits. Driven by tools/device/run.sh over adb.
//
//   mode=probe                   encoder, codec list and Camera2 reports
//   mode=vrs_dummy               gaze, head and a synthetic stream (write-throughput test)
//   mode=heap                    managed allocation per frame with each part turned on in turn
//   mode=record                  gaze, head and RGB video
//     rgb=camera2|mlcamera|none  capture path (default camera2)
//     streams=cv,mr              which RGB streams (default cv,mr)
//     width, height, fps, bitrate, twin (save every Nth frame), duration (s), target (0/1)
//     text=0                     no text while recording, unless something fails
//     cues=1                     eye test: hold still, turn, nod, a third of the duration each
using System;
using System.Collections;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Text;
using System.Threading.Tasks;
using Ml2Rec.Native;
using UnityEngine;
using UnityEngine.XR;

namespace Ml2Rec.DeviceTest
{
    public sealed class DeviceTestApp : MonoBehaviour
    {
        Dictionary<string, string> args;
        string runDir;
        TextMesh status;
        Transform target;
        Camera cam;
        Recorder recorder;
        readonly List<MLCameraFrameSource> mlSources = new List<MLCameraFrameSource>();
        readonly List<(string label, int stream)> streams = new List<(string, int)>();
        readonly StringBuilder log = new StringBuilder();
        double startedAt;
        bool headTracking = true;

        void Awake()
        {
            Application.targetFrameRate = 60;
            QualitySettings.vSyncCount = 0;
            cam = Camera.main;
            BuildScene();
        }

        IEnumerator Start()
        {
            args = ReadIntentExtras();
            string mode = Arg("mode", "record");
            string run = DateTime.UtcNow.ToString("yyyyMMdd'T'HHmmss'Z'", CultureInfo.InvariantCulture) + "_" + mode;
            runDir = Path.Combine(Application.persistentDataPath, "runs", run);
            Directory.CreateDirectory(runDir);
            Log($"run {run} args {string.Join(" ", args)}");
            if (!NativeMethods.Available)
            {
                Show("ml2rec needs a Magic Leap 2 player build");
                yield break;
            }
            string abi = NativeMethods.CheckAbi();
            if (abi != null)
            {
                Finish("FAIL", "ABI mismatch: " + abi);
                yield break;
            }
            HashSet<string> granted = null;
            Permissions.Request(new[] { Permissions.Camera, Permissions.EyeTracking, Permissions.PupilSize }, g => granted = g);
            while (granted == null) yield return null;
            Log("granted: " + string.Join(",", granted));
            // Let the eye tracker start after the permission is granted.
            yield return new WaitForSeconds(1f);

            switch (mode)
            {
                case "probe":
                    yield return RunProbes();
                    break;
                case "heap":
                    yield return RunHeap();
                    break;
                case "vrs_dummy":
                case "record":
                    yield return RunRecording(mode);
                    break;
                default:
                    Finish("FAIL", "unknown mode " + mode);
                    break;
            }
        }

        IEnumerator RunProbes()
        {
            Show("probe: Camera2 and codec list");
            Try("camera2", () => Log("camera2 probe: " + Probes.Camera2(Path.Combine(runDir, "camera2.json"))));
            Try("codec_list", () => Probes.CodecList(Path.Combine(runDir, "media_codec_list.json")));
            Show("probe: encoders (about 2 minutes)");
            int result = int.MinValue;
            var thread = new System.Threading.Thread(() => result = Probes.Encoders(runDir));
            thread.Start();
            while (thread.IsAlive) yield return null;
            Log("encoder probe: " + result);
            Finish(result == 0 ? "DONE" : "FAIL", "probe finished");
        }

        // Managed bytes allocated per frame, with one part switched on at a time.
        IEnumerator RunHeap()
        {
            float seconds = ArgF("phase", 8);
            var report = new StringBuilder();
            headTracking = false;
            Show("");
            yield return new WaitForSeconds(2f);
            yield return Measure("nothing", seconds, report);
            headTracking = true;
            yield return Measure("head tracking camera", seconds, report);
            recorder = new Recorder();
            recorder.EnableXrStreams(XrStreams.All);
            Log("start: " + recorder.Start(Path.Combine(runDir, "recording.vrs")));
            yield return Measure("+ recorder, no WriteFrame", seconds, report);
            var driver = gameObject.AddComponent<RecorderDriver>();
            driver.Recorder = recorder;
            yield return Measure("+ WriteFrame", seconds, report);
            yield return Measure("+ status text", seconds, report, true);
            driver.enabled = false;
            // Other code allocates too, so the recorder's own calls are measured without any frame between
            // them. The control allocates on purpose, to show that the measure sees it.
            report.Append(CallBytes("WriteFrame", 2000, () => recorder.WriteFrame()));
            report.Append(CallBytes("GetStats", 2000, () => recorder.GetStats(0)));
            report.Append(CallBytes("control: new byte[100]", 2000, () => { allocated = new byte[100]; }));
            string problems = StopRecording();
            Log("heap bytes per frame\n" + report);
            Finish(problems.Length > 0 ? "FAIL" : "DONE", "heap measured");
        }

        byte[] allocated;

        static string CallBytes(string what, int calls, Action action)
        {
            action();
            GC.Collect();
            long before = GC.GetTotalMemory(false);
            int collections = GC.CollectionCount(0);
            for (int i = 0; i < calls; ++i) action();
            long grown = GC.GetTotalMemory(false) - before;
            return $"{what}: {(double)grown / calls:F1} B/call over {calls} calls in a row, {GC.CollectionCount(0) - collections} collections\n";
        }

        IEnumerator Measure(string what, float seconds, StringBuilder report, bool text = false)
        {
            long previous = GC.GetTotalMemory(false), grown = 0;
            int frames = 0, collections = GC.CollectionCount(0), shown = 0;
            double end = Time.realtimeSinceStartupAsDouble + seconds;
            while (Time.realtimeSinceStartupAsDouble < end)
            {
                long now = GC.GetTotalMemory(false);
                if (now > previous) grown += now - previous;
                previous = now;
                ++frames;
                if (text && (int)(Time.realtimeSinceStartupAsDouble * 2) != shown)
                {
                    shown = (int)(Time.realtimeSinceStartupAsDouble * 2);
                    Show("status " + shown);
                }
                yield return null;
            }
            report.Append($"{what}: {(double)grown / frames:F0} B/frame over {frames} frames, {GC.CollectionCount(0) - collections} collections\n");
        }

        IEnumerator RunRecording(string mode)
        {
            float duration = ArgF("duration", 600);
            recorder = new Recorder();
            recorder.SetTag("app", "ml2rec_device_test");
            recorder.SetTag("test_mode", mode);
            recorder.SetTag("test_args", string.Join(" ", args));
            recorder.EnableXrStreams(XrStreams.All);
            if (mode == "vrs_dummy")
            {
                streams.Add(("dummy", recorder.AddDummy(ArgF("dummy_hz", 30), ArgI("dummy_bytes", 120000))));
            }
            string rgb = Arg("rgb", "camera2");
            var source = rgb == "mlcamera" ? VideoSource.Buffer : VideoSource.Camera2;
            var videoOptions = new List<VideoOptions>();
            if (mode == "record" && rgb != "none")
            {
                foreach (string s in Arg("streams", "cv,mr").Split(','))
                {
                    VideoOptions o = s == "mr" ? VideoOptions.Mr(source) : VideoOptions.Cv(source);
                    o.Width = ArgI("width", 1440);
                    o.Height = ArgI("height", 1080);
                    o.Fps = ArgF("fps", 30);
                    o.BitrateBps = ArgI("bitrate", 0);
                    o.TwinEveryN = s == "cv" ? ArgI("twin", 0) : 0;
                    o.TwinDir = Path.Combine(runDir, "twin_" + o.Label);
                    videoOptions.Add(o);
                    try
                    {
                        streams.Add((o.Label, recorder.AddVideo(o)));
                    }
                    catch (Exception e)
                    {
                        Finish("FAIL", $"{o.Label}: {e.Message}".Replace("\"", "'"));
                        yield break;
                    }
                }
            }
            if (ArgI("target", 1) != 0)
            {
                // At eye level, 1.5 m ahead of where the head faces now.
                Vector3 ahead = Vector3.ProjectOnPlane(cam.transform.forward, Vector3.up).normalized;
                target.position = cam.transform.position + ahead * 1.5f;
                target.gameObject.SetActive(true);
                Vector3 p = target.position;
                recorder.SetTag("target_position_unity_m", string.Format(CultureInfo.InvariantCulture, "{0:F4},{1:F4},{2:F4}", p.x, p.y, p.z));
            }
            string vrsPath = Path.Combine(runDir, "recording.vrs");
            double startMs = Time.realtimeSinceStartupAsDouble * 1000;
            Status startStatus = recorder.Start(vrsPath);
            startMs = Time.realtimeSinceStartupAsDouble * 1000 - startMs;
            Log($"start: {startStatus} {NativeMethods.LastError()} took {startMs:F0} ms");
            gameObject.AddComponent<RecorderDriver>().Recorder = recorder;
            if (source == VideoSource.Buffer)
            {
                for (int i = 0; i < videoOptions.Count; ++i)
                {
                    var src = new MLCameraFrameSource(recorder, streams[streams.Count - videoOptions.Count + i].stream, videoOptions[i]);
                    bool ok = src.Start();
                    Log($"mlcamera {videoOptions[i].Label}: {(ok ? "started" : src.Error)}");
                    mlSources.Add(src);
                }
            }
            startedAt = Time.realtimeSinceStartupAsDouble;
            var sb = new StringBuilder(256);
            while (Time.realtimeSinceStartupAsDouble - startedAt < duration)
            {
                sb.Clear();
                double elapsed = Time.realtimeSinceStartupAsDouble - startedAt;
                if (ArgI("cues", 0) != 0)
                {
                    string[] cues = { "LOOK AT THE DOT, HOLD STILL", "LOOK AT THE DOT, TURN YOUR HEAD SLOWLY LEFT AND RIGHT", "LOOK AT THE DOT, NOD SLOWLY" };
                    sb.Append(cues[Math.Min(2, (int)(elapsed / duration * 3))]).Append("\n\n");
                }
                sb.Append(mode).Append("  ").Append((int)(Time.realtimeSinceStartupAsDouble - startedAt)).Append(" / ").Append((int)duration).Append(" s\n");
                bool problem = recorder.FileFailed;
                if (problem) sb.Append("THE FILE CANNOT BE WRITTEN\n");
                for (int i = 0; i < recorder.StreamCount; ++i)
                {
                    StreamStats st = recorder.GetStats(i);
                    bool bad = st.State == StreamState.Failed || st.State == StreamState.NoData;
                    problem |= bad;
                    string label = recorder.GetLabel(i);
                    if (!bad && !IsDataStream(label)) continue;
                    sb.Append(label).Append(": ").Append(st.FramesWritten).Append(" written, ").Append(st.FramesDropped).Append(" dropped");
                    if (bad) sb.Append(st.State == StreamState.Failed ? "  FAILED" : "  NO DATA");
                    sb.Append('\n');
                }
                status.color = problem ? Color.red : Color.white;
                Show(problem || ArgI("text", 1) != 0 ? sb.ToString() : "");
                yield return new WaitForSeconds(0.5f);
            }
            foreach (var s in mlSources) s.Dispose();
            mlSources.Clear();
            string problems = FinalStats();
            double began = Time.realtimeSinceStartupAsDouble, longestMs = 0;
            Task stop = recorder.StopAsync();
            while (!stop.IsCompleted)
            {
                yield return null;
                longestMs = Math.Max(longestMs, Time.unscaledDeltaTime * 1000);
            }
            Log($"stop took {(Time.realtimeSinceStartupAsDouble - began) * 1000:F0} ms, longest Unity frame {longestMs:F0} ms");
            if (stop.IsFaulted)
            {
                Log("stop failed: " + stop.Exception.GetBaseException().Message);
                problems += " stop";
            }
            Try("dispose", recorder.Dispose);  // throws again what a failed stop threw
            recorder = null;
            if (problems.Length > 0) Finish("FAIL", "streams without data: " + problems);
            else Finish("DONE", "recording finished");
        }

        static bool IsDataStream(string label) => !label.StartsWith("time_") && label != "stats" && label != "unity_frame";

        /// <summary>Logs every stream's counts. Returns the streams that failed or recorded nothing.</summary>
        string FinalStats()
        {
            var sb = new StringBuilder();
            var problems = new List<string>();
            for (int i = 0; i < recorder.StreamCount; ++i)
            {
                string label = recorder.GetLabel(i);
                StreamStats st = recorder.GetStats(i);
                sb.Append($"{label}: in {st.FramesIn} written {st.FramesWritten} dropped {st.FramesDropped} bytes {st.BytesWritten} state {st.State}\n");
                if (st.State == StreamState.Failed || st.State == StreamState.NoData || st.FramesWritten == 0) problems.Add(label);
            }
            Log("final stats\n" + sb);
            return string.Join(", ", problems);
        }

        /// <summary>Stops the session at once, for shutdown. Returns the streams that failed or recorded nothing.</summary>
        string StopRecording()
        {
            foreach (var s in mlSources) s.Dispose();
            mlSources.Clear();
            if (recorder == null) return "";
            string problems = FinalStats();
            Try("dispose", recorder.Dispose);
            recorder = null;
            return problems;
        }

        void Update()
        {
            if (!headTracking) return;
            // Head pose drives the camera, so the fixation target stays fixed in the world.
            InputDevice head = InputDevices.GetDeviceAtXRNode(XRNode.Head);
            if (head.TryGetFeatureValue(CommonUsages.devicePosition, out Vector3 p)) cam.transform.localPosition = p;
            if (head.TryGetFeatureValue(CommonUsages.deviceRotation, out Quaternion q)) cam.transform.localRotation = q;
        }

        void OnApplicationQuit()
        {
            StopRecording();
        }

        void OnApplicationPause(bool paused)
        {
            Log("pause " + paused);
        }

        void BuildScene()
        {
            var text = new GameObject("Status");
            text.transform.SetParent(cam.transform, false);
            text.transform.localPosition = new Vector3(0, -0.12f, 1.0f);
            status = text.AddComponent<TextMesh>();
            status.font = Resources.GetBuiltinResource<Font>("LegacyRuntime.ttf");
            text.GetComponent<MeshRenderer>().sharedMaterial = status.font.material;
            status.characterSize = 0.004f;
            status.fontSize = 48;
            status.anchor = TextAnchor.MiddleCenter;
            status.color = Color.white;

            target = GameObject.CreatePrimitive(PrimitiveType.Sphere).transform;
            target.name = "FixationTarget";
            Destroy(target.GetComponent<Collider>());
            // The default material's shader is not in the build and draws pink; the text shader is.
            target.GetComponent<MeshRenderer>().sharedMaterial = new Material(status.font.material.shader)
            {
                mainTexture = Texture2D.whiteTexture,
                color = Color.white,
            };
            target.localScale = Vector3.one * 0.02f;
            target.gameObject.SetActive(false);
        }

        void Show(string message) => status.text = message;

        void Log(string message)
        {
            string line = $"{Time.realtimeSinceStartupAsDouble:F3} {message}";
            Debug.Log("[ml2rec] " + line);
            log.AppendLine(line);
        }

        void Try(string what, Action action)
        {
            try { action(); }
            catch (Exception e) { Log($"{what} failed: {e}"); }
        }

        void Finish(string result, string message)
        {
            Log(message);
            Show(result + ": " + message);
            File.WriteAllText(Path.Combine(runDir, "log.txt"), log.ToString());
            File.WriteAllText(Path.Combine(runDir, "done.json"),
                $"{{\"result\":\"{result}\",\"message\":\"{message}\",\"utc\":\"{DateTime.UtcNow:o}\"}}");
            if (ArgI("quit", 1) != 0) StartCoroutine(QuitSoon());
        }

        IEnumerator QuitSoon()
        {
            yield return new WaitForSeconds(2f);
            Application.Quit();
        }

        string Arg(string key, string fallback) => args.TryGetValue(key, out string v) && v.Length > 0 ? v : fallback;
        int ArgI(string key, int fallback) => int.TryParse(Arg(key, ""), NumberStyles.Integer, CultureInfo.InvariantCulture, out int v) ? v : fallback;
        float ArgF(string key, float fallback) => float.TryParse(Arg(key, ""), NumberStyles.Float, CultureInfo.InvariantCulture, out float v) ? v : fallback;

        static readonly string[] Keys =
        {
            "mode", "rgb", "streams", "width", "height", "fps", "bitrate", "twin",
            "duration", "phase", "target", "text", "cues", "dummy_hz", "dummy_bytes", "quit",
        };

        // adb shell am start ... -e key value passes string extras.
        static Dictionary<string, string> ReadIntentExtras()
        {
            var result = new Dictionary<string, string>();
#if UNITY_ANDROID && !UNITY_EDITOR
            using (var player = new AndroidJavaClass("com.unity3d.player.UnityPlayer"))
            using (AndroidJavaObject activity = player.GetStatic<AndroidJavaObject>("currentActivity"))
            using (AndroidJavaObject intent = activity.Call<AndroidJavaObject>("getIntent"))
            {
                foreach (string key in Keys)
                {
                    string value = intent.Call<string>("getStringExtra", key);
                    if (!string.IsNullOrEmpty(value)) result[key] = value;
                }
            }
#endif
            return result;
        }
    }
}
