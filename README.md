# ml2rec

A research data recorder for Magic Leap 2. It captures ML2 sensor streams through the SDK, stamps every sample on one clock, and writes them to [VRS](https://github.com/facebookresearch/vrs) files. Python tools read, sync, check and view the recordings.

It is modelled on Meta's Project Aria tooling (recording profiles, VRS, a time-query data provider, a health check, Rerun viewers), rebuilt for ML2.

**Status: pre-release.** Milestone M0 (VRS on the headset, hardware video encoding, the native core) is in progress. Nothing here is usable yet.

## Planned first release (v0.1)

- Streams: eye gaze (every field the SDK gives), eye calibration and headset fit, head pose, RGB video (pure world and mixed reality), device status.
- Core:
  - one clock (CLOCK_MONOTONIC) for every stream, with time-pair streams for the other clocks;
  - tested recording presets;
  - live per-stream health;
  - an event API for apps;
  - crash-safe VRS files.
- Tools: a Python reader with time queries, gaze-to-frame sync and projection, a health check, and a Rerun viewer.

More streams (depth, world and eye cameras, IMU, hands, audio, mesh and others) follow in tiers after v0.1. See [docs/design.md](docs/design.md).

## Layout

| Path | Contents |
|---|---|
| `unity/` | Unity package (`Packages/`) and the sample recorder app |
| `native/` | C++ core: VRS writer, encoders, queues, native capture (Android x86-64) |
| `python/` | Reader, sync, geometry, health check, viewer |
| `docs/` | Design, decisions, data format |

## Target platform

Magic Leap 2 on OS 1.12.1 with Unity 6000.0.37f1, Magic Leap Unity SDK 2.6.0, OpenXR plugin 1.14.3. These are the last releases, and the project pins them.

## License

[Apache License 2.0](LICENSE).

The native core builds on [VRS](https://github.com/facebookresearch/vrs) (Apache-2.0) and [libopus](https://opus-codec.org/) (BSD-3-Clause). The Magic Leap SDK is not included; install it from Magic Leap.
