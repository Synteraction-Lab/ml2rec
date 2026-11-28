"""S5: what the eye tracker actually fills, and how eye poses behave in time.

Prints, for every eye-gaze field: how often it is valid or non-zero, its range, whether it is
constant, and the unique sample rate. Then the pose-timing check: the angle between the gaze
located at the query (display) time and at the tracker's own sample time, against head speed.

usage: python tools/m0/field_table.py RUN_DIR/device/recording.vrs
"""

import sys

import numpy as np

from ml2rec.reader import Recording


def describe(name: str, values) -> str:
    a = np.asarray(values)
    if a.dtype == bool:
        return f"| {name} | bool | {a.mean():.1%} true | | |"
    if a.dtype.kind in "if":
        flat = a.reshape(len(a), -1)
        finite = np.isfinite(flat).all(axis=1)
        nonzero = (np.abs(flat) > 0).any(axis=1)
        constant = bool(np.all(flat == flat[0])) if len(flat) else True
        lo = np.nanmin(flat, axis=0)
        hi = np.nanmax(flat, axis=0)
        rng = ", ".join(f"{x:.4g}..{y:.4g}" for x, y in zip(lo, hi))
        return (f"| {name} | {a.dtype} | {nonzero.mean():.1%} non-zero, {finite.mean():.1%} finite | "
                f"{rng} | {'constant' if constant else ''} |")
    return f"| {name} | {type(values[0]).__name__} | | | |"


def angle_deg(a: np.ndarray, b: np.ndarray) -> np.ndarray:
    dot = np.sum(a * b, axis=1) / (np.linalg.norm(a, axis=1) * np.linalg.norm(b, axis=1))
    return np.degrees(np.arccos(np.clip(dot, -1, 1)))


def main() -> None:
    rec = Recording(sys.argv[1])
    g = rec.table("eye_gaze")
    t = g["tracker_timestamp_ns"]
    duration = (t[-1] - t[0]) * 1e-9
    unique = len(np.unique(t))
    print(f"eye_gaze: {len(t)} records, {unique} unique tracker times over {duration:.1f} s "
          f"= {unique / duration:.1f} unique samples/s\n")
    print("| field | type | filled | range | note |\n|---|---|---|---|---|")
    for key, values in g.items():
        if key == "record_timestamp_s":
            continue
        print(describe(key, values))
    lag_ms = (g["poses_query_timestamp_ns"] - t) * 1e-6
    print(f"\nquery (display) time - tracker sample time: median {np.median(lag_ms):.1f} ms, "
          f"p5 {np.percentile(lag_ms, 5):.1f}, p95 {np.percentile(lag_ms, 95):.1f}")
    ok = np.asarray(g["gaze_at_sample_time_valid"], dtype=bool)
    if ok.any():
        at_query = g["gaze_direction_combined_in_device_normalized_xyz"][ok]
        at_sample = g["gaze_direction_at_sample_time_in_device_normalized_xyz"][ok]
        diff = angle_deg(at_query, at_sample)
        print(f"\nhead-frame gaze, query time vs sample time: median {np.median(diff):.3f} deg, "
              f"p95 {np.percentile(diff, 95):.3f}, max {diff.max():.3f} ({ok.sum()} samples)")
        if rec.has("head_pose"):
            h = rec.table("head_pose")
            speed = np.degrees(np.linalg.norm(h["angular_velocity_device"], axis=1))
            speed_at = np.interp(t[ok], h["capture_timestamp_ns"], speed)
            if np.std(speed_at) > 0 and np.std(diff) > 0:
                r = np.corrcoef(speed_at, diff)[0, 1]
                print(f"correlation with head angular speed: r = {r:.2f}. If head-frame gaze "
                      "differs with head speed, the runtime re-locates eye poses at the query time.")
    else:
        print("\nno sample-time poses: the runtime returned the same time for query and sample")
    if rec.has("gaze_behavior"):
        b = rec.table("gaze_behavior")
        types, counts = np.unique(b["behavior_type"], return_counts=True)
        print("\ngaze behaviour types:", dict(zip(types.tolist(), counts.tolist())))


if __name__ == "__main__":
    main()
