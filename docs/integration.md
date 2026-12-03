# Recording from your own app

This guide takes a Unity app from nothing to a recording that you read in Python. Every stream and
option is in [the configuration reference](configuration.md), every call in the API pages
([C#](api/csharp.md), [Python](api/python.md)), and what a field means in
[the recording format](format.md); why things are as they are is in [the design](design.md).

## 1. Set up the project

- Unity 6000.0 with the Android build target, the Magic Leap Unity SDK 2.6.0 and OpenXR 1.14.3, set up for
  Magic Leap 2 as Magic Leap's own guide describes.
- Build the native library once, on macOS: `unity/build_native.sh`. It needs CMake, Ninja, the Android
  NDK that Unity 6000.0.37f1 ships (or set `ANDROID_NDK`) and the Magic Leap C SDK 1.12.0, whose OpenXR
  headers it reads from `~/MagicLeap/mlsdk/v1.12.0` (or set `ML2REC_MLSDK_DIR`). It puts `libml2rec.so` into the package.
- Then add the package by path, from the checkout where you built the library: in *Window > Package
  Manager*, *+ > Install package from disk*, pick
  `unity/Packages/io.github.frostyalien.ml2rec/package.json`. Or add this line to the dependencies in
  your project's `Packages/manifest.json`:
  `"io.github.frostyalien.ml2rec": "file:<checkout>/unity/Packages/io.github.frostyalien.ml2rec"`.
  A git URL does not work yet: the library is built into your checkout and is not in git. The package
  brings Unity's Newtonsoft JSON package with it.
- In *Project Settings > XR Plug-in Management > OpenXR*, enable the features *Magic Leap 2* and
  *ml2rec recorder*. The second hands the runtime to the recorder and asks for the extensions it needs.

## 2. Choose what to record

Start from a preset and change it:

| Preset | Records |
|---|---|
| `cv_mr` | the camera image, the mixed reality view, gaze, head pose and the IMU |
| `cv_only` | the camera image, gaze, head pose and the IMU; your app may open the main camera |
| `gaze_only` | gaze, head pose and the IMU |

Every recording also has the clocks' time pairs, the app's frames, which space `world` is, device
status, events and the recorder's own statistics.

```csharp
using Ml2Rec;

var config = RecordingConfig.FromPreset("cv_mr")
    .Disable(Streams.RgbMr)                     // no mixed reality view
    .Set(Streams.HeadPose, "rate_hz", 120)
    .Set(Streams.RgbCv, "bitrate_bps", 20000000)
    .Want("gaze_point_in_rgb_cv");              // fails now if the recording could not support it
ResolvedConfig resolved = config.Resolve();     // throws a ConfigException that lists every mistake
```

The same configuration can be JSON (`RecordingConfig.FromJson`), for example from a file:

```json
{"version": 1, "preset": "cv_mr", "streams": {"rgb_mr": {"enabled": false}, "head_pose": {"rate_hz": 120}}}
```

To check such a file on your computer before you build, run `ml2rec resolve config.json` (with `--json` for
everything the resolver gives). It lists the streams, what it added and why, and the outputs the
recording can support. If the configuration cannot be recorded, it lists every mistake and exits with 2.

[The configuration reference](configuration.md) lists every stream with its options and limits. The
resolver adds what a stream or a wanted output needs (it says why in `resolved.Added`), but it never
switches on a camera or the eye tracker by itself: it tells you to.

## 3. Ask for the permissions

```csharp
Permissions.Request(resolved.Permissions, granted => { /* start when they are granted */ });
```

If the wearer denies the camera, Android also blocks it in its app-ops. This undoes that:

```bash
adb shell appops set --uid <your.package.name> CAMERA allow
```

## 4. Record

Check the headset first: [before each session](#before-each-session).

```csharp
var recorder = new Recorder();
recorder.SetConsent(Consent.Obtained, "my-protocol-2026");   // Start throws without it
recorder.SetTag("participant", "p01");                       // any tags you need
recorder.Configure(resolved);
recorder.StartSession(Application.persistentDataPath, "p01");
var driver = gameObject.AddComponent<RecorderDriver>();
driver.Recorder = recorder;                                  // one call per frame, no allocation
```

`StartSession` makes a folder named after the time, the app and the label, with `recording.vrs` and
`session.json`. Large recordings are split into `recording.vrs_1` and so on; readers open them by the
first. The file is synced to the disk every second.

Stop on a background thread so the app keeps drawing, then free the recorder:

```csharp
await recorder.StopAsync();    // or recorder.DiscardAsync() to delete everything, also after a stop
recorder.Dispose();
```

The driver also stops the recording when the app quits. The recorder runs on the headset only: in the
Editor `new Recorder()` throws `PlatformNotSupportedException`.

When the app pauses, for the home menu for example, the recording goes on: the pause is a gap in the same
file, and `ml2rec check` counts the samples missing there apart from drops. A sleep of the headset ends
the recording instead. At the resume the driver closes the file without waiting for the cameras, marks it
as ended by a sleep (in the file and in `session.json`), and then tells your app:

```csharp
driver.EndedBySleep += end => Debug.Log($"a sleep of {end.AsleepS:F0} s ended the recording");
```

With `RecordingConfig.ResumeAfterSleep()` (`"resume_after_sleep": true` in JSON, a checkbox in the
Inspector) the recording goes on instead, in `recording_2.vrs` of the same folder, then `recording_3.vrs`
and so on: the same configuration and tags, and the tag `continues_file` naming the file before.
`end.Resumed` says whether it did. Its counters start again from zero.

One recording at a time. The driver keeps the headset awake while it records (`Screen.sleepTimeout`); a
sleep forced with the power button still comes.

## 5. Mark what happens

```csharp
// Something drawn: its time is when the frame is shown.
recorder.Mark("stimulus_on", "{\"id\": 3}", Clock.PredictedDisplayTimeNs);
long trial = recorder.BeginSpan("trial", "{\"condition\": \"A\"}");
// ...
recorder.EndSpan(trial, "{\"answer\": 2}");
```

Marks and spans take any thread and allocate nothing. An event's time must be within a second of
`Clock.NowNs`. The driver records the app's pauses and focus changes by itself. Events are written
even when the storage falls behind, up to 64 MiB of them waiting; past that, `Mark` returns false and
the event is counted as dropped. So is a span begun while 4096 are open.

## 6. Use the gaze live

```csharp
// xrOrigin: the scene's XR Origin (Unity.XR.CoreUtils), or null if the camera has none
driver.GazeArrived += gaze => {
    if (gaze.Valid && gaze.WorldValid
        && WorldSpace.TryToUnity(new Ray(gaze.OriginInWorld, gaze.DirectionInWorld), xrOrigin, out Ray ray))
        Debug.DrawRay(ray.origin, ray.direction);
};
recorder.TryGetGazeAt(frameTimeNs, out GazeSample atFrame);   // between the samples around a time
```

Samples have the recording's numbers: OpenXR's axes, and the world ray in `world`. To draw at one,
`WorldSpace.TryToUnity` puts it in Unity's world through your XR Origin (pass null without one). Do not
open the eye tracker yourself.

## 7. Use the camera image live

While the CV video records, the library can hand your app the newest camera frame. Ask for it in the
configuration; it needs the library to own the main camera and cannot be used with the mixed reality view:

```csharp
var config = RecordingConfig.FromPreset("cv_mr")
    .Disable(Streams.RgbMr)
    .Set(Streams.RgbCv, "live_frame_interval_frames", 1);   // every frame; 3 for every third
```

```csharp
if (recorder.TryAcquireLatestFrame(out LiveFrame frame)) {
    using (frame) {
        // frame.Y and frame.UV: NV12 pixels in the library's memory, read-only, no copy
        recorder.TryGetGazeAt(frame.TNs, out GazeSample gaze);       // the gaze at the exposure
        if (frame.CameraPoseValid) { /* frame.CameraPositionInWorld, frame.CameraRotationInWorld */ }
    }
}
```

`frame.TNs` is the capture time the recorded frame has, and `frame.Native` holds the rest: the sensor
timestamp, the intrinsics and the poses. The camera's pose is in `world` with OpenXR's axes, like the
live gaze, so the two go together; `WorldSpace.TryToUnity` puts either in Unity's world. Dispose each frame soon. The frames sit
in a ring of four: while your app holds three older ones, newer frames are skipped for it, and
`TryGetLiveFrameStats` counts them.
The recording never loses a frame to the ring. A frame may be held past `Stop`; the recorder's `Dispose`
frees the session once the last frame is back. Copying the pixels into a managed array is up to you
(`frame.Y.CopyTo(array)`), and costs a copy per frame. Without the option no reader is opened and nothing is
copied.

## 8. Watch the recording's health

```csharp
driver.StreamChanged += (label, before, now) => Debug.Log($"{label}: {before} -> {now}");
for (int i = 0; i < recorder.StreamCount; ++i) {
    StreamStats s = recorder.GetStats(i);   // rate, gaps, drops, state
}
recorder.TryGetHealth(out Health health);  // how far the file's writer is behind
```

A stream is `Waiting` until its first sample, `Lost` if samples stop for about 2 s, and `Failed` if it
cannot come back in this recording.

## 9. Read the recording

```bash
pip install -e "python[view]"
ml2rec check <session>/recording.vrs           # PASS, WARN or FAIL; details in <session>/derived/check
ml2rec view <session>/recording.vrs --save view.rrd
ml2rec export <session>/recording.vrs           # each stream as a table, in <session>/derived/tables
```

```python
from ml2rec.reader import Recording
from ml2rec.gaze import gaze_in_world, gaze_in_video
from ml2rec.events import marks, spans

rec = Recording("recording.vrs")
rays = gaze_in_world(rec)                # gaze rays in the world, at the eye tracker's times
points = gaze_in_video(rec, "rgb_cv")    # the gaze point in each frame, in pixels (see below)
for trial in spans(rec, "trial"):
    image, i = rec.video("rgb_cv").frame_at(trial.begin_ns)
```

The gaze point in the video is not yet verified on the headset. It assumes that OpenXR's head frame and
Magic Leap's are the same; if they are not, every point is off by a constant amount.

A folder that went on after a sleep reads as one recording, with the sleep a gap:

```python
from ml2rec import Session
from ml2rec.lifecycle import not_worn

session = Session("<session>")           # recording.vrs, recording_2.vrs, ...
gaze = session.table("eye_gaze")
gaps = session.gaps()                    # pauses, losses of focus, and the sleeps between the files
off = not_worn(session.recordings[0])    # when the headset was off the head
```

`ml2rec check <session>` checks each file of a folder.

Times are nanoseconds on the headset's CLOCK_MONOTONIC. `rec.get(label, t_ns, domain, query)` also takes
UTC, the boot clock, OpenXR's and Unity's times.

## Before each session

- **Calibrate the eyes** in the headset's settings (Custom Fit) for each wearer. On the test headset,
  with one wearer looking at one dot, gaze was about 3 degrees off without it and about 1 degree with
  it. `ml2rec check` warns when the calibration was missing or coarse, or the headset sat badly.
- **Keep the headset awake.** A sleep ends the recording's file. The driver keeps the headset awake
  while it records. Before that, the headset sleeps after the time set in *Settings > Display*, and the
  power button puts it to sleep at any time.
- **Light the room.** Tracking needs light. In a dark room the headset shows "head pose lost", and XR
  apps wait at their start.
- **Grant the permissions** before the first recording, or be ready to answer the prompts in the
  headset (step 3). After the camera was denied, run the `appops` command of step 3 too.

## Try the recorder sample

The package comes with a sample: a recorder app on a panel that you point at with the controller. Import it
from *Package Manager > ml2rec > Samples > Recorder*, open `RecorderSample.unity` and build it for the headset.
It also needs:

- the *Unity UI* and *Input System* packages, with *Project Settings > Player > Active Input Handling* set to
  *Input System Package* or *Both*;
- the OpenXR feature *Magic Leap 2 Controller Interaction Profile*, next to the two of step 1.

Point the controller at the panel and pull the trigger to press a button; the menu button brings the panel in
front of you. The panel offers the presets and the config assets listed on `RecorderSample` (an example comes with
it), says what each records, what it costs and which permissions it asks for, and shows a light per stream and one
for the file's writer. Set the consent and the protocol on `RecorderSample`, where your app would set them from its
study protocol. `RecorderSample.cs` holds every call to ml2rec; `RecorderPanel` and `ControllerPointer` only draw
the panel and point at it. The sample also starts and stops over adb, with broadcasts that a small receiver
(`Plugins/Android/CommandReceiver.java`) keeps for it: a broadcast does not pause the app, as a second
`am start` would (`tools/device/README.md`). A pause of the app, for the home menu, leaves the recording
running; the panel says when a sleep of the headset ended it.
