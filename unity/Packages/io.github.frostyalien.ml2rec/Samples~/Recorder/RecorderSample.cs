using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Threading.Tasks;
using Ml2Rec.Native;
using UnityEngine;

namespace Ml2Rec.Samples
{
    /// <summary>
    /// A recorder app in one component: choose what to record, ask for its permissions, start, stop or discard, and
    /// watch every stream. RecorderPanel draws the panel; the code here is the ml2rec API.
    /// </summary>
    [RequireComponent(typeof(RecorderPanel))]
    public sealed class RecorderSample : MonoBehaviour
    {
        // An app sets these from its study protocol. Recorder.Start throws without them: the library never assumes
        // consent.
        [Header("Consent")]
        [Tooltip("Obtained when the people recorded agreed; NotRequired for a test without participants.")]
        [SerializeField] Consent consent = Consent.NotRequired;
        [Tooltip("The protocol the recording belongs to. The file keeps it.")]
        [SerializeField] string protocolId = "ml2rec-sample";

        [Header("Recording")]
        [Tooltip("Offered after the registry's presets.")]
        [SerializeField] RecordingConfigAsset[] configs = Array.Empty<RecordingConfigAsset>();
        [Tooltip("Ends the name of each recording's folder.")]
        [SerializeField] string label = "sample";

        RecorderPanel panel;
        RecorderDriver driver;
        ConfigChoices choices;
        int choice;
        ResolvedConfig resolved;
        // The recording, or the last one until the next starts, so that Discard can still delete it.
        Recorder recorder;
        // Asking for permissions, or stopping.
        bool busy;
        double startedAt, nextLook, nextCommand;
        ulong[] dropped = Array.Empty<ulong>();

        bool Recording => recorder != null && recorder.IsRunning;

        void Awake()
        {
            panel = GetComponent<RecorderPanel>();
            // Calls Recorder.WriteFrame once per frame, records pauses and focus, and checks the streams once a second.
            driver = gameObject.AddComponent<RecorderDriver>();
            driver.StreamChanged += OnStreamChanged;
            choices = new ConfigChoices(RecordingConfig.Presets, configs);
            panel.Previous.onClick.AddListener(() => Choose(choice - 1));
            panel.Next.onClick.AddListener(() => Choose(choice + 1));
            panel.StartButton.onClick.AddListener(() => StartRecording(label, "panel"));
            panel.StopButton.onClick.AddListener(() => StopRecording(""));
            panel.DiscardButton.onClick.AddListener(Discard);
            panel.ShowConsent($"Consent {(consent == Consent.Obtained ? "obtained" : "not required")}, protocol {protocolId}");
            panel.ShowStreams(Array.Empty<string>());
            Choose(0);
        }

        void Update()
        {
            panel.Enable(!Recording && !busy, !Recording && !busy && resolved != null, Recording && !busy, recorder != null && !busy);
            panel.ShowRecording(Recording, Time.realtimeSinceStartupAsDouble - startedAt);
            if (recorder != null && Time.realtimeSinceStartupAsDouble >= nextLook)
            {
                nextLook = Time.realtimeSinceStartupAsDouble + 0.5;
                Look();
            }
            if (Time.realtimeSinceStartupAsDouble >= nextCommand)
            {
                nextCommand = Time.realtimeSinceStartupAsDouble + 0.5;
                TakeAdbCommand();
            }
        }

        // adb shell am start -n <package>/com.unity3d.player.UnityPlayerActivity -e ml2rec_cmd start -e preset cv_mr
        // (tools/device/sample.sh). It launches the app, or reaches it while it runs.
        void TakeAdbCommand()
        {
            if (!LaunchIntent.TryTake(out AdbCommand command, out string error))
            {
                if (error != null) Say(error);
                return;
            }
            switch (command.What)
            {
                case AdbCommand.Kind.Start:
                    int index = command.Preset == null ? choice : choices.IndexOf(command.Preset);
                    if (index < 0)
                    {
                        Say($"Not started: no preset or config asset is named {command.Preset}.");
                        break;
                    }
                    if (!Recording && !busy) Choose(index);
                    StartRecording(command.Label ?? label, "adb");
                    break;
                case AdbCommand.Kind.Stop:
                    StopRecording("");
                    break;
                case AdbCommand.Kind.Discard:
                    Discard();
                    break;
            }
        }

        void Choose(int index)
        {
            choice = (index % choices.Count + choices.Count) % choices.Count;
            try
            {
                resolved = choices.Config(choice).Resolve();
                panel.ShowChoice(choices.Name(choice), ConfigChoices.Describe(resolved));
            }
            catch (Exception e)
            {
                // A ConfigException lists every mistake.
                resolved = null;
                panel.ShowChoice(choices.Name(choice), "Cannot be recorded:\n" + e.Message);
            }
        }

        void StartRecording(string sessionLabel, string by)
        {
            if (Recording || busy)
            {
                Say(Recording ? "Already recording." : "Wait: the permissions or a stop are under way.");
                return;
            }
            if (resolved == null)
            {
                Say("Choose a configuration that can be recorded.");
                return;
            }
            StartCoroutine(Record(resolved, sessionLabel, by));
        }

        IEnumerator Record(ResolvedConfig config, string sessionLabel, string by)
        {
            busy = true;
            // The answer comes on Android's thread; the coroutine waits for it.
            HashSet<string> granted = null;
            Permissions.Request(config.Permissions, g => granted = g);
            bool asked = granted == null;
            if (asked) Say("Asking for the permissions...");
            while (granted == null) yield return null;
            var denied = new List<string>();
            foreach (string permission in config.Permissions)
                if (!granted.Contains(permission)) denied.Add(ConfigChoices.PermissionName(permission));
            if (denied.Count > 0)
            {
                busy = false;
                Say($"Not started: permission denied for {string.Join(", ", denied)}. Allow it in Settings > Apps, or with adb shell pm grant.");
                yield break;
            }
            // The eye tracker starts a moment after its permission is granted.
            if (asked) yield return new WaitForSeconds(1);
            busy = false;
            Begin(config, sessionLabel, by);
        }

        void Begin(ResolvedConfig config, string sessionLabel, string by)
        {
            recorder?.Dispose();
            recorder = null;
            try
            {
                recorder = new Recorder();
                recorder.SetConsent(consent, protocolId);
                recorder.Configure(config);
                Status status = recorder.StartSession(Path.Combine(Application.persistentDataPath, "recordings"), sessionLabel);
                Say(status == Status.Ok ? "Recording into " + recorder.FolderPath : $"Recording, but a stream did not start: {status}");
            }
            catch (Exception e)
            {
                Say("Not started: " + e.Message);
                recorder?.Dispose();
                recorder = null;
                return;
            }
            recorder.Mark("recording_started", $"{{\"by\": \"{by}\"}}");
            driver.Recorder = recorder;
            // A sleeping headset stops the cameras.
            Screen.sleepTimeout = SleepTimeout.NeverSleep;
            startedAt = Time.realtimeSinceStartupAsDouble;
            var labels = new string[recorder.StreamCount];
            for (int i = 0; i < labels.Length; ++i) labels[i] = recorder.GetLabel(i);
            dropped = new ulong[labels.Length];
            panel.ShowStreams(labels);
        }

        void StopRecording(string why)
        {
            if (!Recording || busy)
            {
                if (why.Length == 0) Say(busy ? "Wait: the permissions or a stop are under way." : "Not recording.");
                return;
            }
            StartCoroutine(Finish(recorder.StopAsync(), why + "Saved in " + recorder.FolderPath, false));
        }

        void Discard()
        {
            if (recorder == null || busy)
            {
                Say(busy ? "Wait: the permissions or a stop are under way." : "Nothing to discard.");
                return;
            }
            StartCoroutine(Finish(recorder.DiscardAsync(), "Discarded: the recording and its folder are deleted.", true));
        }

        // Stop and discard run on a background thread, so the app keeps drawing.
        IEnumerator Finish(Task stopping, string done, bool discarded)
        {
            busy = true;
            Screen.sleepTimeout = SleepTimeout.SystemSetting;
            Say("Stopping...");
            while (!stopping.IsCompleted) yield return null;
            busy = false;
            Say(stopping.IsFaulted ? "The stop failed: " + stopping.Exception.GetBaseException().Message : done);
            Look();
            if (!discarded) yield break;
            recorder.Dispose();
            recorder = null;
            dropped = Array.Empty<ulong>();
            panel.ShowStreams(Array.Empty<string>());
            panel.ShowWriter(Lamp.Off, "not writing");
        }

        // Each stream's counters, and how far the file's writer is behind.
        void Look()
        {
            for (int i = 0; i < dropped.Length; ++i)
            {
                StreamStats stats = recorder.GetStats(i);
                panel.ShowStream(i, Lamps.ForStream(stats.State, stats.FramesDropped - dropped[i]), Lamps.StreamText(stats));
                dropped[i] = stats.FramesDropped;
            }
            Health? health = recorder.TryGetHealth(out Health h) ? h : (Health?)null;
            panel.ShowWriter(Lamps.ForWriter(health, recorder.FileFailed), Lamps.WriterText(health, recorder.FileFailed));
        }

        void OnStreamChanged(string stream, StreamState before, StreamState now)
        {
            Debug.Log($"[ml2rec sample] {stream}: {before} -> {now}");
            if (now == StreamState.Lost || now == StreamState.Failed) Say($"{stream} {now.ToString().ToLowerInvariant()}");
        }

        // Unity pauses when the app is hidden, for example by the home menu or when the headset sleeps. The sensors
        // stop then, so the recording is closed cleanly instead of being left open.
        void OnApplicationPause(bool paused)
        {
            if (paused) StopRecording("Stopped when the app paused. ");
        }

        // Stops a recording that still runs, and frees the session. Unity does not call it when Android kills the app.
        void OnDestroy()
        {
            Screen.sleepTimeout = SleepTimeout.SystemSetting;
            try
            {
                recorder?.Dispose();
            }
            catch (Exception e)
            {
                Debug.LogException(e);
            }
        }

        void Say(string message)
        {
            Debug.Log("[ml2rec sample] " + message);
            panel.Say(message);
        }
    }
}
