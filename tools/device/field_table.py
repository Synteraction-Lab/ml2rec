"""What the eye tracker actually fills, and how eye poses behave in time.

Prints, for every eye-gaze field: how often it is valid or non-zero, its range, whether it is
constant, and the unique sample rate. Then the pose-timing check: the angle between the gaze
located at the query (display) time and at the tracker's own sample time, against head speed.

usage: python tools/device/field_table.py RUN_DIR/device/recording.vrs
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
        rng = ", ".join(f"{x:.4g}..{y:.4g}" for x, y in zip(lo, hi, strict=False))
        return (
            f"| {name} | {a.dtype} | {nonzero.mean():.1%} non-zero, {finite.mean():.1%} finite | "
            f"{rng} | {'constant' if constant else ''} |"
        )
    return f"| {name} | {type(values[0]).__name__} | | | |"


def angle_deg(a: np.ndarray, b: np.ndarray) -> np.ndarray:
    dot = np.sum(a * b, axis=1) / (np.linalg.norm(a, axis=1) * np.linalg.norm(b, axis=1))
    return np.degrees(np.arccos(np.clip(dot, -1, 1)))


def target_in_app_space(rec: Recording) -> np.ndarray | None:
    tag = rec.file_tags.get("target_position_unity_m")
    if tag is None:
        return None
    x, y, z = map(float, tag.split(","))
    return np.array([x, y, -z])  # Unity is left-handed, OpenXR right-handed


def eye_test_parts(rec: Recording, g: dict, target: np.ndarray) -> None:
    """The three cues of `cues 1`: hold still, turn, nod, a third of the recording each."""
    h = rec.table("head_pose")
    speed = np.degrees(np.linalg.norm(h["angular_velocity_in_world_rad_per_s"], axis=1))
    t = g["tracker_timestamp_ns"]
    third = (t - t[0]) / (t[-1] - t[0] + 1) * 3
    to_target = target - g["gaze_origin_in_world_m"]
    error = angle_deg(g["gaze_direction_in_world"], to_target)
    diff = angle_deg(g["gaze_direction_in_head"], g["gaze_direction_at_sample_time_in_head"])
    valid = np.asarray(g["gaze_in_world_valid"], bool) & np.asarray(
        g["gaze_at_sample_time_valid"], bool
    )
    print(
        "\n| part | head speed (median, deg/s) | gaze to dot (median, p90, deg) | "
        "query vs sample (median, p95, deg) |\n|---|---|---|---|"
    )
    for i, name in enumerate(("hold still", "turn", "nod")):
        k = valid & (third >= i) & (third < i + 1)
        if not k.any():
            continue
        s = np.interp(t[k], h["capture_timestamp_ns"], speed)
        print(
            f"| {name} | {np.median(s):.1f} | {np.median(error[k]):.2f}, "
            f"{np.percentile(error[k], 90):.2f} | {np.median(diff[k]):.2f}, "
            f"{np.percentile(diff[k], 95):.2f} |"
        )


def main() -> None:
    rec = Recording(sys.argv[1])
    g = rec.table("eye_gaze")
    t = g["tracker_timestamp_ns"]
    duration = (t[-1] - t[0]) * 1e-9
    unique = len(np.unique(t))
    print(
        f"eye_gaze: {len(t)} records, {unique} unique tracker times over {duration:.1f} s "
        f"= {unique / duration:.1f} unique samples/s\n"
    )
    print("| field | type | filled | range | note |\n|---|---|---|---|---|")
    for key, values in g.items():
        if key == "record_timestamp_s":
            continue
        print(describe(key, values))
    lag_ms = (g["query_timestamp_ns"] - t) * 1e-6
    print(
        f"\nquery (display) time - tracker sample time: median {np.median(lag_ms):.1f} ms, "
        f"p5 {np.percentile(lag_ms, 5):.1f}, p95 {np.percentile(lag_ms, 95):.1f}"
    )
    ok = np.asarray(g["gaze_at_sample_time_valid"], dtype=bool)
    if ok.any():
        at_query = g["gaze_direction_in_head"][ok]
        at_sample = g["gaze_direction_at_sample_time_in_head"][ok]
        diff = angle_deg(at_query, at_sample)
        print(
            f"\nhead-frame gaze, query time vs sample time: median {np.median(diff):.3f} deg, "
            f"p95 {np.percentile(diff, 95):.3f}, max {diff.max():.3f} ({ok.sum()} samples)"
        )
        if rec.has("head_pose"):
            h = rec.table("head_pose")
            speed = np.degrees(np.linalg.norm(h["angular_velocity_in_world_rad_per_s"], axis=1))
            speed_at = np.interp(t[ok], h["capture_timestamp_ns"], speed)
            if np.std(speed_at) > 0 and np.std(diff) > 0:
                r = np.corrcoef(speed_at, diff)[0, 1]
                print(
                    f"correlation with head angular speed: r = {r:.2f}. If head-frame gaze "
                    "differs with head speed, the runtime re-locates eye poses at the query time."
                )
    else:
        print("\nno sample-time poses: the runtime returned the same time for query and sample")
    target = target_in_app_space(rec)
    if target is not None and rec.has("head_pose"):
        eye_test_parts(rec, g, target)
    if rec.has("gaze_behavior"):
        b = rec.table("gaze_behavior")
        types, counts = np.unique(b["behavior_type"], return_counts=True)
        print("\ngaze behaviour types:", dict(zip(types.tolist(), counts.tolist(), strict=False)))


if __name__ == "__main__":
    main()
