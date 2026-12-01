"""What the eye tracker actually fills, and how eye poses behave in time.

Prints, for every eye-gaze field: how often it is valid or non-zero, its range, whether it is
constant, and the unique sample rate. Then the pose-timing check: whether the gaze in the world is
placed with the head pose at the tracker's sample time or at the poll time.

usage: python tools/device/field_table.py RUN_DIR/device/recording.vrs
"""

import sys

import numpy as np

from ml2rec import Recording
from ml2rec.gaze import gaze_in_world
from ml2rec.geometry import rotate
from ml2rec.sync import resample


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
    a = a / np.linalg.norm(a, axis=1, keepdims=True)
    b = b / np.linalg.norm(b, axis=1, keepdims=True)
    # From the chord: the arc cosine of a 32-bit direction is exact only to 0.03 deg.
    return np.degrees(2 * np.arcsin(np.clip(np.linalg.norm(a - b, axis=1) / 2, 0, 1)))


def target_in_app_space(rec: Recording) -> np.ndarray | None:
    tag = rec.file_tags.get("target_position_unity_m")
    if tag is None:
        return None
    x, y, z = map(float, tag.split(","))
    return np.array([x, y, -z])  # Unity is left-handed, OpenXR right-handed


def world_placement(rec: Recording, g: dict) -> None:
    """The headset's gaze in the world against the one rebuilt offline, for the head pose at the
    sample time and at the poll time."""

    def angular_error(head_at: str) -> np.ndarray:
        turn = resample(rec, "head_pose", "T_world_head_qxyzw", g[f"{head_at}_timestamp_ns"])
        return angle_deg(rotate(turn.values, g["gaze_direction_in_head"]), world)

    world = g["gaze_direction_in_world"]
    errors = {name: angular_error(name) for name in ("tracker", "query")}
    velocity = resample(
        rec, "head_pose", "angular_velocity_in_world_rad_per_s", rec.times_ns("eye_gaze")
    ).values
    speed = np.degrees(np.linalg.norm(velocity, axis=1))
    ok = gaze_in_world(rec).valid & np.asarray(g["gaze_in_world_valid"], bool)
    print("\ngaze in the world against head pose x head-frame gaze (deg):")
    for part, k in (("all", ok), ("head above 20 deg/s", ok & (speed > 20))):
        print(f"  {part}: {k.sum()} samples")
        for name, error in errors.items():
            e = error[k & np.isfinite(error)]
            if len(e):
                print(
                    f"    head pose at the {name} time: median {np.median(e):.4f}, "
                    f"p99 {np.percentile(e, 99):.4f}, worst {e.max():.4f}"
                )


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
