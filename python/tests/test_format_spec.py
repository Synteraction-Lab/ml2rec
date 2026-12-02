"""docs/format.md must list exactly the fields the native core writes."""

import re
from pathlib import Path

import pytest

from ml2rec.reader import Recording

SPEC = Path(__file__).resolve().parents[2] / "docs" / "format.md"


def spec_fields() -> dict[str, list[str]]:
    layouts, current = {}, None
    for line in SPEC.read_text().splitlines():
        heading = re.match(r"### (\w+)", line)
        if heading:
            current = layouts.setdefault(heading.group(1), [])
            continue
        field = re.match(r"\| `([^`]+)` \|", line)
        if current is not None and field:
            current.append(field.group(1))
    return layouts


def expand(layout: str, layouts: dict) -> set[str]:
    out = set()
    for name in layouts[layout]:
        if name.endswith("/*"):
            out |= {f"{name[:-2]}/{f}" for f in layouts["EyeSide"]}
        else:
            out.add(name)
    return out


@pytest.mark.parametrize(
    "label,layout",
    [
        ("eye_gaze", "EyeGaze"),
        ("gaze_behavior", "GazeBehavior"),
        ("events", "Event"),
        ("device_status", "DeviceStatus"),
        ("calibration", "Calibration"),
        ("world_space", "WorldSpace"),
        ("head_pose", "HeadPose"),
        ("rendered_pose", "RenderedPose"),
        ("rgb_cv", "ImageData"),
        ("imu_left_accelerometer", "ImuAccelerometer"),
        ("imu_right_gyroscope", "ImuGyroscope"),
        ("time_BOOTTIME", "TimeSyncData"),
        ("unity_frame", "UnityFrame"),
        ("stats", "Stats"),
    ],
)
def test_data_fields_match_the_spec(synthetic, label, layout):
    written = set(Recording(synthetic).table(label)) - {"record_timestamp_s"}
    assert written == expand(layout, spec_fields())


@pytest.mark.parametrize(
    "label,layout",
    [
        ("eye_gaze", "EyeGazeConfig"),
        ("head_pose", "HeadPoseConfig"),
        ("rgb_cv", "ImageConfig"),
        ("imu_left_accelerometer", "ImuConfig"),
        ("time_BOOTTIME", "TimeSyncConfig"),
    ],
)
def test_configuration_fields_match_the_spec(synthetic, label, layout):
    written = set(Recording(synthetic).configuration(label))
    assert written == expand(layout, spec_fields())
