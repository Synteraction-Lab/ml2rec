# Device tests

Scripts that run the device test app on a Magic Leap 2 and check what it recorded. Run them from
the repo root with the headset on USB, `adb devices` showing it, and the Python venv active
(`source python/.venv/bin/activate`).

`tools/device/run.sh NAME [key value ...] [--kill-after SECONDS]` force-stops the app, launches
one run with the key/value pairs as intent extras, waits for it to finish, and pulls the results
into `artifacts/device/<UTC>_<NAME>/` (git-ignored). It exits 0 only if the app reported DONE, or was
killed as asked, and the results were pulled:

- `device/`: what the app wrote: `log.txt` (permissions, start status, final per-stream counts),
  `recording.vrs` and any probe reports. Read `log.txt` first.
- `logcat.txt`, and `metrics.csv` with CPU per core, app CPU, memory and temperatures at 1 Hz.

## Setup

    unity/build_native.sh                       # libml2rec.so into the Unity package
    Unity -batchmode -quit -projectPath unity -executeMethod Ml2Rec.ProjectSetup.Configure
    Unity -batchmode -quit -projectPath unity -executeMethod Ml2Rec.ProjectSetup.BuildApk
    adb install -r unity/Builds/ml2rec-device-test.apk
    for p in android.permission.CAMERA com.magicleap.permission.EYE_TRACKING com.magicleap.permission.PUPIL_SIZE; do
      adb shell pm grant io.github.frostyalien.ml2rec.sample $p; done

Granting the permissions up front keeps a prompt from stalling the first runs. The last test
checks the prompt itself.

## Test plan (about 40 minutes)

Run the tests in order; each assumes the ones before it passed. `<run>` is the folder `run.sh`
prints at the end.

| # | Test | Command | Pass when |
|---|---|---|---|
| 1 | Smoke (30 s, desk) | `tools/device/run.sh smoke mode record rgb none duration 30` | `log.txt` shows `start: Ok`; gaze and head counts are above zero; `ml2rec check <run>/device/recording.vrs` opens the file |
| 2 | Encoder and camera probe (3 min, desk) | `tools/device/run.sh probe mode probe` | `python tools/device/encoder_report.py <run>/device` lists a hardware H.265 encoder; `camera2.json` lists camera ids 1 and 3 |
| 3 | Write throughput (2 min, desk) | `tools/device/run.sh write mode vrs_dummy duration 120` | `python tools/device/report.py <run>`: no drops |
| 3b | Managed allocation (1 min, desk) | `tools/device/run.sh heap mode heap` | `log.txt`: `WriteFrame` and `GetStats` allocate 0 B per call, and the control shows more than 100 B |
| 4 | Kill during writing (1 min, desk) | `tools/device/run.sh writekill mode vrs_dummy duration 600 --kill-after 60` | the pulled file opens, and its data ends within 3 s of the kill (recording starts about 7 s after launch, so it holds about 50 s) |
| 5 | Video, Camera2 (2 min, desk) | `tools/device/run.sh camera2 mode record rgb camera2 streams cv,mr duration 120` | both streams decode in `ml2rec view`; drops under 1 %; intrinsics and frame poses filled |
| 6 | Video, MLCamera (2 min, desk) | `tools/device/run.sh mlcamera mode record rgb mlcamera streams cv,mr duration 120` | as test 5; compare CPU, drops and timing with it |
| 7 | Eye data (45 s, on head) | `tools/device/run.sh eye mode record rgb none duration 45 cues 1` | follow the instructions on screen, eyes on the white dot; `python tools/device/field_table.py <run>/device/recording.vrs` shows the filled fields, the unique samples per second, and the gaze-to-dot angle for each part |
| 8 | Frame accuracy (30 s, desk) | `python tools/device/timecode_page.py timecode.html`, open it full screen (any refresh rate from 60 Hz), aim the headset at it, then `tools/device/run.sh frames mode record rgb camera2 streams cv twin 10 duration 30` | `python tools/device/frame_accuracy.py <run>` prints PASS: frame times, counters, raw copies and timecode |
| 9 | Full recording (3 min, on head) | `tools/device/run.sh full mode record rgb camera2 streams cv,mr duration 180` | `ml2rec check` gives PASS or WARN; temperatures in `metrics.csv` stay stable |
| 10 | Kill during video (1 min, on head) | `tools/device/run.sh fullkill mode record rgb camera2 streams cv,mr duration 600 --kill-after 45` | the file opens; video decodes to within 3 s of the kill (about 35 s of data) |
| 11 | Permission prompt (1 min) | `adb shell pm revoke io.github.frostyalien.ml2rec.sample <permission>` for each permission in Setup, then test 1 again | the prompt appears; denying it ends the run cleanly instead of hanging |

`ml2rec check` fails the killed recordings of tests 4 and 10 (they were not stopped cleanly) and the
eye gaze of desk runs (an unworn headset gives only low confidence). Both are expected.

If Camera2 fails in test 5, run tests 8–10 with `rgb mlcamera`. Test 9 is too short to show heat
build-up or slow memory growth; before long study sessions, repeat it once with `duration 600`
(the desk is fine). After test 11, grant the permissions again as in Setup. Denying the camera on the
headset also blocks it in app-ops, which `adb shell appops set --uid io.github.frostyalien.ml2rec.sample CAMERA allow` undoes.

## Options

`mode probe`, `mode heap` (managed allocation; `phase` seconds per step), `mode vrs_dummy` (gaze, head and a synthetic stream; `dummy_hz`, `dummy_bytes`) or
`mode record` (gaze, head and RGB video) with:

- `rgb camera2|mlcamera|none`, `streams cv`, `mr` or `cv,mr`
- `width`, `height` (default 1440x1080), `fps` (30), `bitrate` (bps, default 10 Mb/s at 1440x1080)
- `twin N` saves every Nth CV frame as raw NV12 next to the video. With `rgb camera2` it needs
  `streams cv`: the raw frames come from a second camera that the MR camera evicts
- `duration` in seconds (default 600), `target 0` hides the fixation dot, `text 0` hides the
  text while recording unless something fails, `quit 0` keeps the app open after the run

## What the tests measure

- **Probe:** codec names and whether they are hardware; presentation times exact and in order;
  delay in frames; whether keyframes carry parameter sets; whether `request-sync` gives a
  keyframe; CQ, VBR, CBR support; size per bitrate; how many encoders start at once; CPU per
  encoder. The decoded sample streams must show every frame index in order.
- **Write throughput and kill:** P/Invoke and write cost (`native write_frame`, `capture code on
  main thread`), write MB/s, managed heap growth, and what survives a force-stop.
- **Video:** for each capture path: CPU, drops, capture-to-metadata delay, intrinsics and frame
  pose filled or not, and the offset between the raw and converted capture times. The logcat
  line `VCamTimestamp is in microseconds` settles the unit of MLCamera's timestamp.
- **Eye data:** which eye fields are filled (constants show as `constant`), unique samples per
  second, poll-minus-sample latency, and whether the runtime's gaze in the world is placed with the head pose
  at the sample time.
- **Frame accuracy:** the four pass conditions in `docs/design.md`; misread markers are counted and limited to 10%, printed as PASS or FAIL.

## Known gaps

- Frame poses come from `MLCVCameraGetFramePose` in ML's perception world, which is not the
  OpenXR app space the gaze and head pose use. Relating the two comes later.
- `gc_allocated_bytes` is the managed heap size, not an allocation counter. Unity and its packages
  allocate about 1 KB per frame by themselves, so it is never flat; `mode heap` tests the recorder's
  own calls.
