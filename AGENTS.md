# Global instructions

ml2rec records Magic Leap 2 sensor streams on one clock into VRS files, and ships Python tools to read, sync, check and view them. The design and every settled decision are in `docs/design.md`. Read the relevant sections before you change data formats, timing, threading or encoding.

Before you edit, review or investigate files under any of the following directories, read the `AGENTS.md` at the top of each listed directory that contains them, outermost first:
 - `unity/`
 - `native/`
 - `python/`

## Hard requirements

Performance, timing and data integrity come before features. A change that breaks one of them is wrong, even if the feature works.

### Performance
ML2 has 4 Zen 2 cores, shared with Unity rendering at 60 Hz and with the ML perception stack. The recorder must not drop app frames, starve perception, or overheat the device.
- Pixels and audio samples never enter managed (C#) memory. They go from the SDK's native buffer to the native core with at most one copy.
- No managed allocation per sample or per frame in steady state. That means no LINQ, boxing, string formatting, or lambdas created per sample in the capture path.
- Low-rate streams cross into native code as packed blittable structs, in one P/Invoke per Unity frame, never one per field or per sample.
- The Unity main thread spends at most 0.5 ms per frame on recording.
- Sensor callbacks never block. Every stream has a bounded queue; when it is full, drop the frame and count it.
- Video goes to the AMD hardware encoder (H.265 via NDK `AMediaCodec`) within the session budget. Never software-encode video on the device.
- A performance claim needs a device measurement: CPU per core, main-thread ms, app fps, temperature over the run, write MB/s, drops. Put the numbers in the commit or PR.

### Timing
- Every sample carries `t_ns` (CLOCK_MONOTONIC), derived from the source's own timestamp, plus the raw source time and the name of its clock. Never stamp a sample with "now" when the source provides a time.
- Convert XrTime with `MagicLeapFeature.ConvertXrTimeToSystemTime`, and MLTime (Camera2's vendor tags, the headset IMU) with `MLTimeConvertMLTimeToSystemTime` when the sample arrives: they are different clocks. Never store an offset between clocks in code; it changes with every boot. Never use `MLTime.ConvertSystemTimeToMLTime`: SDK 2.6.0 has a nanosecond bug in it.
- Never infer a frame's time from its position in a sequence. Encoded frames are matched to their capture metadata by presentation time. No B-frames.
- Sync between streams happens offline, by interpolation to the target timestamps. Never pair "latest sample" with "current frame" on the device.

### Configuration
- Every stream is optional except those marked `always` in the registry, which are in every recording (today `world_space`, `unity_frame`, the time pairs of BOOTTIME, REALTIME and Unity's clock, `device_status`, `events` and `stats`). Code never assumes any other stream is being recorded: check the resolved config, and handle its absence.
- A new stream or derived output declares its requirements, enhancers and capture-time items in the shared dependency registry (`docs/design.md`, section 4.6). The Unity and Python sides read the same registry; never write a dependency, conflict or requirement into code.
- The resolver is the one exception to "write it once": it exists in C# and in Python as a small function over the registry. A change to one is a change to both, with a case added to the shared resolver cases that both test suites run.
- The resolver may add non-sensitive requirements (settings, metadata, head pose). It never enables RGB/MR video, eye images or audio by itself.
- After a change to `registry/registry.json` or `registry/presets.json`, copy both into `python/src/ml2rec/data/` and `unity/Packages/io.github.frostyalien.ml2rec/Runtime/Resources/ml2rec/`, and run `python tools/registry_doc.py`, which writes `docs/configuration.md`. Tests fail on a stale copy or page. Every stream, option, session option and output has a `description`.

### Data
- Recordings are VRS files with ml2rec's own layouts, specified in `docs/format.md`. Keep VRS's standard stream class IDs and its DataLayout conventions for image, codec and key-frame fields.
- Never change the type, unit or meaning of an existing field. VRS matches fields by type and label, so add a new field instead. This holds from the first tagged release, 0.1.0; files written before it are not read.
- Field labels are lowercase snake_case with units in the name (`t_ns`, `depth_m`, `rate_hz`). Transforms are named `T_a_b` (maps b into a). Quaternion order is part of the name (`qxyzw`).
- Store positions, directions and poses in OpenXR's axes. Convert Unity coordinates before they are stored (`docs/design.md`, decision 21).
- Keep `device_type` = `MagicLeap2`. Never write tags or flavors that claim an Aria device.
- Recordings, eye images, audio and any other participant data never go into git.

### Public content
- Docs, comments and commit messages are public. Never name or describe earlier internal projects, their code, issues or recordings, or unpublished research. Say only that ml2rec grew from earlier internal capture code. One exception: the README intro may say that code is part of the owner's project at Synteraction Lab, with a link to https://synteraction.org/.

## Code style and comments
Keep comments to a strict minimum.
- Write doc comments on public types and their members, and on functions whose arguments aren't self-explanatory.
- On non-obvious code (clock conversions, SDK workarounds, codec settings), write a short comment saying *why*, and name the SDK function or file it relies on.
- Never narrate what the code does.
- Do not remove existing comments unless they are directly related to what you are changing.

Each language's rules are in its directory's `AGENTS.md`.

## Referring to code
Commit messages, issues and docs outlive the code. Cite a function, type, field or file by name. Avoid line numbers and positional phrasing ("the block above").

## Platform
Tested on ML2 OS 1.12.0, Unity 6000.0.37f1, Magic Leap Unity SDK 2.6.0, OpenXR plugin 1.14.3, Android API 29, x86-64. If you test another version, record it with the results.

## Workflow
- Build commands are in `native/AGENTS.md` and `unity/AGENTS.md`; on-device tests are in `tools/device/README.md`.
- Unity builds, NDK builds and device runs are slow. Redirect their output to a file in `artifacts/` (gitignored) and read that file. Never pipe it through `tail`, `grep` or `head`; that forces a rerun to see anything else.
- Never push, tag, publish a release, or change the repository's visibility without explicit approval from the user.

## Commits
- A commit is one complete change. Size test: its subject fits one line without "and", reverting it removes exactly that change, and the build and tests pass at it. If it only makes sense together with the next commit, it is too small; if the subject needs "and", it is too big.
- Commit when the change is done, not partway through. Never rewrite history that is already pushed.
- Keep refactors, formatting, dependency changes and features in separate commits. Code and its tests go together.
- A recording-format change (layout, writer, reader, spec) lands in one commit.
- Vendored code (VRS, libopus) gets its own `build` commit with its version; our patches to it are separate.
- Spike code stays on `spike/*` branches. Only findings (`docs/measurements/`) and production code reach `main`.
- Messages follow [Conventional Commits](https://www.conventionalcommits.org/): `type(scope): subject`.
  - Types: `feat`, `fix`, `perf`, `refactor`, `test`, `docs`, `build`, `ci`, `chore`.
  - Scopes: `unity`, `native`, `python`, `format`, `docs`, `agents`.
  - Subject: imperative, lowercase, at most 72 characters. The body says why.
  - A breaking format change gets `!` and a `BREAKING CHANGE:` footer.
