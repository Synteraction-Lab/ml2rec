# Python instructions

This directory holds the `ml2rec` Python package (`src/ml2rec`, described in `docs/api/python.md`):
- a reader on top of pyvrs, with time queries modelled on projectaria_tools' data provider, and session folders read as one timeline;
- sync, which resamples any stream onto another's timestamps;
- geometry: the camera model, projection, gaze in the world and in the video;
- the health check (`ml2rec check`), the resolver (`ml2rec resolve`), table and MP4 export;
- the Rerun viewer.

## Rules
- Python 3.10–3.12. pyvrs wheels exist only for 3.9–3.12, on macOS arm64 and Linux x86-64.
- Never load a whole video stream into memory. Decode lazily.
- Decode video forward from the keyframe a record names, and cache. Tests compare random-access decoding with sequential decoding frame by frame.
- Time queries take a time domain and BEFORE, AFTER or CLOSEST, and behave like projectaria_tools at the edges (before the first sample, after the last).
- `project()` returns NaN plus a flag outside the image or field of view. It never clamps.
- Thresholds (gaze confidence, health limits) are applied here, never at capture time. Health-check thresholds live in versioned JSON files.
- Lossy exports (MP4) always write a frame-to-`t_ns` table next to the file.

## Tests
Build the native host target first (`native/AGENTS.md`): the tests write their synthetic recording with `native/build/host/ml2rec_write_synthetic`, and skip what needs it otherwise. From `python/`:
- `PYTHONPATH=src python -m pytest -q`
- `ruff check .` and `ruff format --check .`

## Style
- Type hints on public functions.
- ruff for linting and formatting, pytest for tests; the config is in `pyproject.toml`.
- Follow the root comment policy. Public functions get docstrings; avoid inline narration.
