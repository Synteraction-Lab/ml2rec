# M0 device tests

Spike tooling for the M0 feasibility stages (`docs/m0-plan.md`, kept local). Everything here runs
from the repo root with the headset on USB and `adb devices` showing it. Results go to
`artifacts/m0/<UTC>_<name>/` (git-ignored): `device/` is what the app wrote, plus `logcat.txt`
and `metrics.csv` (CPU per core, app CPU, memory, temperatures at 1 Hz).

## Setup (once)

    unity/build_native.sh                       # libml2rec.so into the Unity package
    Unity -batchmode -quit -projectPath unity -executeMethod Ml2Rec.ProjectSetup.Configure
    Unity -batchmode -quit -projectPath unity -executeMethod Ml2Rec.ProjectSetup.BuildApk
    adb install -r unity/Builds/ml2rec-m0-probe.apk
    source python/.venv/bin/activate            # pyvrs, PyAV, OpenCV, projectaria-tools, Rerun

The first launch asks for camera, eye-tracking and pupil-size permissions on the headset; accept
all three (or `adb shell pm grant io.github.frostyalien.ml2rec.sample android.permission.CAMERA`
and the same for `com.magicleap.permission.EYE_TRACKING` and `com.magicleap.permission.PUPIL_SIZE`).

## Stages

Each line is one run. Look at `log.txt` in the pulled folder first: it records permissions, start
status and final per-stream counts.

| Stage | Command | Then |
|---|---|---|
| S3 encoder + Camera2 probe (2-3 min, desk) | `tools/m0/run.sh probe mode probe` | `python tools/m0/encoder_report.py <run>/device`; read `camera2.json` and `media_codec_list.json` |
| S2 VRS on the device (10 min, desk) | `tools/m0/run.sh s2 mode vrs_dummy duration 600` | `python tools/m0/report.py <run>`; `ml2rec check <run>/device/recording.vrs` |
| S2 kill test | `tools/m0/run.sh s2kill mode vrs_dummy duration 600 --kill-after 60` | `ml2rec check` on the pulled file: it must open and hold ~57 s |
| S4 Camera2, CV only (2 min) | `tools/m0/run.sh s4c2cv mode record rgb camera2 streams cv duration 120` | `report.py`; `ml2rec view` |
| S4 Camera2, CV + MR (2 min) | `tools/m0/run.sh s4c2 mode record rgb camera2 streams cv,mr duration 120` | as above |
| S4 MLCamera fallback, CV + MR (2 min) | `tools/m0/run.sh s4ml mode record rgb mlcamera streams cv,mr duration 120` | compare CPU, drops and timing with the Camera2 run |
| S5 eye data (on head, 3 min) | `tools/m0/run.sh s5 mode record rgb none duration 180` | fixate the white dot, turn the head slowly left-right, then nod; `python tools/m0/field_table.py <run>/device/recording.vrs` |
| S6 frame accuracy (2 min, desk) | open the timecode page full screen at 60 Hz, aim the headset at it, then `tools/m0/run.sh s6 mode record rgb camera2 streams cv twin 10 duration 120` | `python tools/m0/frame_accuracy.py <run>` |
| S7 integration (10 min, on head) | `tools/m0/run.sh s7 mode record rgb camera2 streams cv,mr duration 600` | `report.py`, `ml2rec check`, `ml2rec view` |
| S7 kill test | `tools/m0/run.sh s7kill mode record rgb camera2 streams cv,mr duration 600 --kill-after 90` | the file opens; video decodes up to the kill |

Make the timecode page with `python tools/m0/timecode_page.py timecode.html`. If Camera2 fails
in S4, repeat S6 and S7 with `rgb mlcamera`.

Other options for `mode record`: `width`, `height` (default 1440x1080), `fps` (30), `bitrate` (bps,
default about 4.7 Mb/s), `codec h264`, `target 0` (hide the fixation dot), `quit 0` (stay open).

## What each stage answers

- **S3:** codec names and whether they are hardware; presentation times exact and in order; delay
  in frames; whether keyframes carry parameter sets; whether `request-sync` gives a keyframe; CQ,
  VBR, CBR support; size per bitrate; how many encoders start at once; CPU per encoder. The
  decoded sample streams must show every frame index in order.
- **S2:** P/Invoke and write cost (`native write_frame`, `capture code on main thread`), write
  MB/s, managed heap growth (must stay flat), and what survives a force-stop.
- **S4:** for each path: CPU, drops, capture-to-metadata delay, intrinsics and frame pose filled or
  not, and the offset between the raw and converted capture times. The logcat line
  `VCamTimestamp is in microseconds` settles the unit of MLCamera's timestamp. Camera2 works only
  if the six conditions in the plan hold.
- **S5:** which eye fields are filled (constants show as `constant`), unique samples per second,
  display-minus-sample latency, and whether head-frame gaze changes with head speed when
  re-located at the sample time.
- **S6:** the four pass conditions in the design, printed as PASS or FAIL.
- **S7:** the M0 "done when" list. projectaria_tools cannot open files with our gaze stream (it
  needs an Aria calibration for gaze); that is an open format question, not a test failure.

## Known gaps

- Nothing here has run on a headset yet. Expect fixes on the first day.
- Frame poses come from `MLCVCameraGetFramePose` in ML's perception world, which is not the
  OpenXR app space the gaze and head pose use. Relating the two is M1 work.
- `gc_allocated_bytes` is the managed heap size, not an allocation counter; a flat line means no
  per-frame allocation.
