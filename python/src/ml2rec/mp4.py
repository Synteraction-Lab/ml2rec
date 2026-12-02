"""Video streams as MP4 files, each with a table of its frames' times."""

from __future__ import annotations

import csv
import io
import itertools
import sys
from collections.abc import Iterator, Sequence
from fractions import Fraction
from pathlib import Path

import av
import numpy as np
from av.bitstream import BitStreamFilterContext
from av.video.reformatter import ColorRange, Colorspace

from .export import file_names
from .gaze import GazePoints, UnsupportedError, gaze_in_video, without_mltime
from .reader import Recording, VideoStream
from .timequery import TimeDomain

MICROSECONDS = Fraction(1, 1_000_000)
# The distance looked at is reliable, or not: see GazePoints.
GAZE_COLOURS = {True: (60, 220, 60), False: (255, 150, 0)}


def export_mp4(
    rec: Recording,
    out_dir: str | Path,
    streams: Sequence[str] | None = None,
    gaze: bool = False,
) -> list[Path]:
    """Writes `<label>.mp4` and `<label>_frames.csv` for each video stream; returns the files.

    The recorded pictures are copied, not encoded again, and each has its own time: that of its
    capture, in microseconds since the first frame. The table has one row per frame, with the MP4's
    `pts_us`.

    With `gaze`, the gaze point is drawn into the pictures, which encodes them again, and the files
    are `<label>_gaze.mp4` and `<label>_gaze_frames.csv`. Raises UnsupportedError, before anything
    is written, if the recording lacks what that needs. Frames without an MLTime get no gaze, and
    how many there are is said on stderr.
    """
    if streams is None:
        streams = [s.label for s in rec.streams if s.is_video]
    for label in streams:
        if not rec.stream(label).is_video:
            raise UnsupportedError(f"{label} is not a video stream")
    streams = [label for label in streams if rec.count(label)]
    videos = [rec.video(label) for label in streams]
    points = [gaze_in_video(rec, label) if gaze else None for label in streams]
    names = file_names(streams)
    out_dir = Path(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    paths = []
    for video, point, name in zip(videos, points, names, strict=True):
        missing = int(np.sum(without_mltime(rec, video.label))) if gaze else 0
        if missing:
            print(
                f"ml2rec export-mp4: {video.label}: {missing} of {len(video)} frames have no "
                "MLTime, so no gaze is drawn in them",
                file=sys.stderr,
            )
        pts = _pts_us(video)
        last = pts[-1] - pts[-2] if len(pts) > 1 else round(1e6 / video.config["nominal_rate_hz"])
        duration = np.append(np.diff(pts), last)
        path = out_dir / f"{name}{'_gaze' if gaze else ''}.mp4"
        table = path.with_name(f"{path.stem}_frames.csv")
        with av.open(path, "w", options={"video_track_timescale": "1000000"}) as out:
            packets = _copied(out, video) if point is None else _with_gaze(out, video, point, pts)
            for i, packet in enumerate(packets):
                packet.pts = packet.dts = int(pts[i])
                packet.time_base = MICROSECONDS
                packet.duration = int(duration[i])
                out.mux(packet)
        _write_table(table, rec, video, pts)
        paths += [path, table]
    return paths


def _pts_us(video: VideoStream) -> np.ndarray:
    t = video.timestamps_ns
    pts = (t - t[0] + 500) // 1000
    if np.any(np.diff(pts) <= 0):
        i = int(np.flatnonzero(np.diff(pts) <= 0)[0]) + 1
        raise ValueError(f"{video.label}: frame {i} is not later than the frame before it")
    return pts


def _copied(out: av.container.OutputContainer, video: VideoStream) -> Iterator[av.Packet]:
    """The recorded packets, for a new stream of `out`."""
    packets = _cropped(video)
    first = next(packets)
    with av.open(io.BytesIO(first), format="hevc") as source:
        stream = out.add_stream_from_template(source.streams.video[0])
    stream.codec_tag = "hvc1"  # QuickTime does not play hev1, ffmpeg's default
    stream.time_base = MICROSECONDS
    for key_index, data in zip(
        video.table["image_key_frame_index"], itertools.chain([first], packets), strict=True
    ):
        packet = av.Packet(data)
        packet.stream = stream
        packet.is_keyframe = bool(key_index == 0)
        # The file holds one set of them, and hvc1 has none in the packets.
        if packet.is_keyframe and _parameter_sets(data) != _parameter_sets(first):
            raise ValueError(f"{video.label}: the encoder's settings change during the recording")
        yield packet


def _parameter_sets(data: bytes) -> list[bytes]:
    units = [u.rstrip(b"\0") for u in data.split(b"\0\0\1")[1:]]
    return [u for u in units if u[0] >> 1 & 0x3F in (32, 33, 34)]  # VPS, SPS, PPS


def _cropped(video: VideoStream) -> Iterator[bytes]:
    """The recorded packets; if the encoder left its padding uncropped, they are marked to crop."""
    with av.open(io.BytesIO(video.packet(0)), format="hevc") as source:
        stream = source.streams.video[0]
        width, height = video.config["image_width"], video.config["image_height"]
        if (stream.width, stream.height) == (width, height):
            crop = None
        else:
            next(source.decode(stream))  # the encoder's own size is known only then
            coded = stream.codec_context
            crop = BitStreamFilterContext(
                f"hevc_metadata=crop_right={coded.coded_width - width}"
                f":crop_bottom={coded.coded_height - height}",
                in_stream=stream,
            )
        for i in range(len(video)):
            data = video.packet(i)
            if crop is None:
                yield data
                continue
            packet = av.Packet(data)
            packet.pts = packet.dts = i
            yield from map(bytes, crop.filter(packet))


def _with_gaze(
    out: av.container.OutputContainer, video: VideoStream, points: GazePoints, pts_us: np.ndarray
) -> Iterator[av.Packet]:
    """The pictures with the gaze point drawn in, encoded for a new stream of `out`."""
    stream = out.add_stream("libx264", options={"crf": "18", "preset": "veryfast"})
    stream.width, stream.height = video.config["image_width"], video.config["image_height"]
    stream.pix_fmt = "yuv420p"
    stream.codec_context.time_base = MICROSECONDS
    stream.codec_context.max_b_frames = 0
    # As the recorded pictures: full range BT.601.
    stream.codec_context.color_range = ColorRange.JPEG
    stream.codec_context.colorspace = Colorspace.SMPTE170M
    for i in range(len(video)):
        image = video.frame(i)
        draw_gaze(image, points.pixel[i], bool(points.distance_reliable[i]))
        frame = av.VideoFrame.from_ndarray(image, format="rgb24").reformat(
            format="yuv420p", dst_colorspace=Colorspace.SMPTE170M, dst_color_range=ColorRange.JPEG
        )
        frame.pts, frame.time_base = int(pts_us[i]), MICROSECONDS
        yield from stream.encode(frame)
    yield from stream.encode(None)


def draw_gaze(image: np.ndarray, pixel: np.ndarray, reliable: bool) -> None:
    """Draws a ring around a pixel: green, or orange if the distance looked at is not reliable.

    Nothing is drawn for a pixel that is NaN.
    """
    if not np.isfinite(pixel).all():
        return
    radius = max(8, image.shape[1] / 60)
    x0, y0 = (max(0, int(c - radius - 5)) for c in pixel)
    window = image[y0 : int(pixel[1] + radius + 6), x0 : int(pixel[0] + radius + 6)]
    y, x = np.ogrid[y0 : y0 + window.shape[0], x0 : x0 + window.shape[1]]
    distance = np.hypot(x - pixel[0], y - pixel[1])
    window[np.abs(distance - radius) < 4] = 0
    window[np.abs(distance - radius) < 2.5] = GAZE_COLOURS[reliable]
    window[distance < 2.5] = GAZE_COLOURS[reliable]


def _write_table(path: Path, rec: Recording, video: VideoStream, pts_us: np.ndarray) -> None:
    table = {
        "frame": range(len(pts_us)),
        "pts_us": pts_us.tolist(),
        "capture_timestamp_ns": video.timestamps_ns.tolist(),
        "frame_number": video.table["frame_number"].tolist(),
    }
    if rec.has("time_REALTIME") and rec.count("time_REALTIME"):
        utc = rec.from_monotonic(TimeDomain.UTC, video.timestamps_ns)
        table["utc_timestamp_ns"] = utc.tolist()
    with open(path, "w", newline="") as f:
        out = csv.writer(f)
        out.writerow(table)
        out.writerows(zip(*table.values(), strict=True))
