"""What the eye tracker actually fills, and how eye poses behave in time.

Prints, for every eye-gaze field: how often it is valid or non-zero, its range, whether it is
constant, and the unique sample rate. Then the pose-timing check: whether the gaze in the world is
placed with the head pose at the tracker's sample time or at the poll time.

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


def rotate(q: np.ndarray, v: np.ndarray) -> np.ndarray:
    u, w = q[:, :3], q[:, 3:]
    return v + 2 * np.cross(u, np.cross(u, v) + w * v)


def head_rotation_at(rec: Recording, t: np.ndarray) -> np.ndarray:
    """Head orientations (xyzw) interpolated to the times t, which must lie inside the stream."""
    h = rec.table("head_pose")
    ht, q = h["capture_timestamp_ns"], np.asarray(h["T_world_head_qxyzw"], float)
    i = np.clip(np.searchsorted(ht, t), 1, len(ht) - 1)
    a, b = q[i - 1], q[i]
    b = np.where(np.sum(a * b, axis=1, keepdims=True) < 0, -b, b)
    f = ((t - ht[i - 1]) / (ht[i] - ht[i - 1]))[:, None]
    q = a * (1 - f) + b * f
    return q / np.linalg.norm(q, axis=1, keepdims=True)


def world_placement(rec: Recording, g: dict) -> None:
    """Which head pose places the gaze in the world: the one at the sample or at the poll time."""
    h = rec.table("head_pose")
    ht = h["capture_timestamp_ns"]
    head_speed = np.degrees(np.linalg.norm(h["angular_velocity_in_world_rad_per_s"], axis=1))
    inside = (g["tracker_timestamp_ns"] > ht[0]) & (g["query_timestamp_ns"] < ht[-1])
    fast = inside & (np.interp(g["tracker_timestamp_ns"], ht, head_speed) > 20)
    ok = fast & np.asarray(g["gaze_in_world_valid"], bool)
    if not ok.any():
        print("\nthe head never turned faster than 20 deg/s: gaze placement not checked")
        return
    gaze, world = g["gaze_direction_in_head"][ok], g["gaze_direction_in_world"][ok]
    print(
        "\ngaze in the world against head pose x head-frame gaze, "
        f"head above 20 deg/s ({ok.sum()} samples):"
    )
    for name in ("tracker", "query"):
        error = angle_deg(rotate(head_rotation_at(rec, g[f"{name}_timestamp_ns"][ok]), gaze), world)
        print(f"  head pose at the {name} time: median {np.median(error):.3f} deg")


def eye_test_parts(rec: Recording, g: dict, target: np.ndarray) -> None:
    """The three cues of `cues 1`: hold still, turn, nod, a third of the recording each."""
    h = rec.table("head_pose")
    speed = np.degrees(np.linalg.norm(h["angular_velocity_in_world_rad_per_s"], axis=1))
    t = g["tracker_timestamp_ns"]
    third = (t - t[0]) / (t[-1] - t[0] + 1) * 3
    to_target = target - g["gaze_origin_in_world_m"]
    error = angle_deg(g["gaze_direction_in_world"], to_target)
    valid = np.asarray(g["gaze_in_world_valid"], bool)
    print("\n| part | head speed (median, deg/s) | gaze to dot (median, p90, deg) |\n|---|---|---|")
    for i, name in enumerate(("hold still", "turn", "nod")):
        k = valid & (third >= i) & (third < i + 1)
        if not k.any():
            continue
        s = np.interp(t[k], h["capture_timestamp_ns"], speed)
        print(
            f"| {name} | {np.median(s):.1f} | {np.median(error[k]):.2f}, "
            f"{np.percentile(error[k], 90):.2f} |"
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
        f"\nquery (poll) time - tracker sample time: median {np.median(lag_ms):.1f} ms, "
        f"p5 {np.percentile(lag_ms, 5):.1f}, p95 {np.percentile(lag_ms, 95):.1f}"
    )
    if rec.has("head_pose"):
        world_placement(rec, g)
    target = target_in_app_space(rec)
    if target is not None and rec.has("head_pose"):
        eye_test_parts(rec, g, target)
    if rec.has("gaze_behavior"):
        b = rec.table("gaze_behavior")
        types, counts = np.unique(b["behavior_type"], return_counts=True)
        print(
            "\ngaze behaviour types:",
            dict(zip(types.tolist(), counts.tolist(), strict=False)),
        )


if __name__ == "__main__":
    main()
