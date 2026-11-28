"""A minimal Rerun view: RGB video, gaze and head pose on one timeline (t_ns, MONOTONIC).

Gaze is drawn as a ray from the head in the app (world) space. Drawing the gaze point on the RGB
frames needs the camera's pose in that same space, which M0 is still measuring; the full viewer is
M1 work.
"""

from __future__ import annotations

import numpy as np

from .reader import Recording


def view(path: str, max_frames: int = 0, save: str | None = None) -> None:
    import rerun as rr

    rec = Recording(path)
    rr.init("ml2rec", spawn=save is None)
    if save:
        rr.save(save)
    rr.log("world", rr.ViewCoordinates.RIGHT_HAND_Y_UP, static=True)

    def set_time(t_ns: int) -> None:
        if hasattr(rr, "set_time"):
            rr.set_time("t", timestamp=np.datetime64(int(t_ns), "ns"))
        else:
            rr.set_time_nanos("t", int(t_ns))

    if rec.has("head_pose"):
        h = rec.table("head_pose")
        for t, p, q in zip(
            h["capture_timestamp_ns"],
            h["txyz_odometry_device"],
            h["qxyzw_odometry_device"],
            strict=False,
        ):
            set_time(t)
            rr.log("world/head", rr.Transform3D(translation=p, rotation=rr.Quaternion(xyzw=q)))
    if rec.has("eye_gaze"):
        g = rec.table("eye_gaze")
        for i, t in enumerate(g["tracker_timestamp_ns"]):
            set_time(t)
            if g["gaze_in_world_valid"][i]:
                rr.log(
                    "world/gaze",
                    rr.Arrows3D(
                        origins=[g["gaze_origin_in_world_meter_xyz"][i]],
                        vectors=[g["gaze_direction_in_world_normalized_xyz"][i]],
                    ),
                )
            rr.log(
                "gaze/confidence",
                rr.Scalars(float(g["gaze_confidence"][i]))
                if hasattr(rr, "Scalars")
                else rr.Scalar(float(g["gaze_confidence"][i])),
            )
    for s in rec.streams:
        if not s.stream_id.startswith("214-"):
            continue
        video = rec.video(s.label)
        n = len(video) if max_frames <= 0 else min(max_frames, len(video))
        for i in range(n):
            set_time(video.timestamps_ns[i])
            rr.log(f"camera/{s.label}", rr.Image(video.frame(i)))
