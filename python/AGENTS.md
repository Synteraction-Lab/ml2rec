# Python instructions

This directory holds the `ml2rec` Python package:
- a reader on top of pyvrs, with time queries modelled on projectaria_tools' data provider;
- sync, which resamples any stream onto another's timestamps;
- geometry: camera models, projection, gaze ray hits;
- the health check (`ml2rec check`);
- the Rerun viewer.

## Rules
- Python 3.10–3.12. pyvrs wheels exist only for 3.9–3.12, on macOS arm64 and Linux x86-64.
- Never load a whole video stream into memory. Decode lazily.
- Decode video forward from the keyframe a record names, and cache. Tests compare random-access decoding with sequential decoding frame by frame.
- Time queries take a time domain and BEFORE, AFTER or CLOSEST, and behave like projectaria_tools at the edges (before the first sample, after the last).
- `project()` returns NaN plus a flag outside the image or field of view. It never clamps.
- Thresholds (gaze confidence, health limits) are applied here, never at capture time. Health-check thresholds live in versioned JSON files.
- Lossy exports (MP4) always write a frame-to-`t_ns` table next to the file.

## Style
- Type hints on public functions.
- ruff for linting and formatting, pytest for tests. The config is added with the package.
- Follow the root comment policy. Public functions get docstrings; avoid inline narration.
