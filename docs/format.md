# ml2rec recording format

Version 1, 2026-11-29. A recording is one VRS file. This page specifies every stream's layout; the
code that writes them is `native/src/layouts.h`, and a test reads every field back. A layout never
changes a field's type, unit or meaning: new fields are added and the layout's version goes up.

## Conventions

- **Time.** Every `*_timestamp_ns` is CLOCK_MONOTONIC on the headset, in nanoseconds, unless the name
  says otherwise (`*_xr_time_ns` is OpenXR's XrTime, 0 without OpenXR). A record's VRS timestamp is its sample time in
  seconds on the same clock. Time-pair streams map the other clocks.
- **Names** are snake_case with units (`_ns`, `_s`, `_m`, `_px`, `_deg`, `_m_per_s`, `_rad_per_s`).
- **Tags.** File tags: `device_type` = `MagicLeap2`, `ml2rec_version`, `time_domain`, and what the app
  sets. Every stream has a `label` tag, which readers use to find it, and tags for its timestamp
  meaning.

## Streams

| Label | Stream ID | Flavor | Configuration | Data |
|---|---|---|---|---|
| `time_<DOMAIN>` | 285-n | `magicleap2/time` | `TimeSyncConfig` | `TimeSyncData` |
| `unity_frame` | 320-n | `ml2rec/unity_frame` | none | `UnityFrame` |
| `stats` | 320-n | `ml2rec/stats` | `StatsConfig` | `Stats` (once a second; vectors are indexed like `stream_labels`) |

Time domains: `BOOTTIME`, `REALTIME` (UTC), `UNITY_REALTIME` (`Time.realtimeSinceStartupAsDouble`). Stream IDs within a class are assigned in the order streams are added; find streams by
their `label`.

## Layouts

### TimeSyncConfig (version 1)

| Field | Type | Notes |
|---|---|---|
| `domain` | string |  |
| `sample_rate_hz` | float64 |  |

### TimeSyncData (version 1)

| Field | Type | Notes |
|---|---|---|
| `monotonic_timestamp_ns` | int64 |  |
| `domain_timestamp_ns` | int64 |  |

### UnityFrame (version 1)

| Field | Type | Notes |
|---|---|---|
| `capture_timestamp_ns` | int64 |  |
| `unity_frame_count` | int64 |  |
| `unity_realtime_s` | float64 |  |
| `delta_time_s` | float32 |  |
| `predicted_display_timestamp_ns` | int64 |  |
| `predicted_display_xr_time_ns` | int64 |  |
| `cpu_main_thread_ms` | float32 |  |
| `cpu_render_thread_ms` | float32 |  |
| `gpu_frame_ms` | float32 |  |
| `main_thread_capture_ms` | float32 |  |
| `native_write_frame_ms` | float32 |  |
| `gc_allocated_bytes` | int64 |  |

### StatsConfig (version 1)

| Field | Type | Notes |
|---|---|---|
| `stream_labels` | vector<string> |  |

### Stats (version 1)

| Field | Type | Notes |
|---|---|---|
| `capture_timestamp_ns` | int64 |  |
| `frames_in` | vector<uint64> |  |
| `frames_written` | vector<uint64> | Records handed to the file's writer, which writes them about 2 s later. After a kill or a write error the file holds fewer. |
| `frames_dropped` | vector<uint64> |  |
| `bytes_written` | vector<uint64> | The records' contents, before compression. |
| `writer_queue_bytes` | uint64 | Bytes handed to the writer thread and not yet written. Records younger than 2 s wait elsewhere and are not counted. |
| `process_user_cpu_s` | float64 |  |
| `process_system_cpu_s` | float64 |  |
| `process_max_rss_kb` | int64 |  |
| `clean_stop` | bool | True only in the record written when the recording was stopped. A file without one was cut off (a crash, a kill, a full disk). |
