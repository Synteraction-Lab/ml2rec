"""Frames come back at the configured size, whatever size the encoder padded them to."""

import struct
from fractions import Fraction

import av
import numpy as np
import pytest
from synthetic_clips import frame_with_code, read_code, write_packets

from ml2rec.reader import Recording
from ml2rec.video import VideoDecoder


def read_packets(path):
    data = path.read_bytes()
    packets, at = [], 0
    while at < len(data):
        size, _ = struct.unpack_from("<IB", data, at)
        packets.append(data[at + 5 : at + 5 + size])
        at += 5 + size
    return packets


def decoder(tmp_path, width, height):
    # The encoder's own size is 672x480: 32 columns wider than the picture, like ML2's H.265.
    write_packets(tmp_path / "p.bin", 10, width=672, height=480, gop=5)
    packets = read_packets(tmp_path / "p.bin")
    return VideoDecoder("H.265", lambda i: packets[i], np.arange(10) % 5, width, height)


def test_padding_is_cropped_from_the_right(tmp_path):
    full = decoder(tmp_path, 672, 480).frame(7)
    cropped = decoder(tmp_path, 640, 480).frame(7)
    assert full.shape == (480, 672, 3)
    assert cropped.shape == (480, 640, 3)
    np.testing.assert_array_equal(cropped, full[:, :640])
    assert read_code(cropped) == 7
    assert cropped.flags["C_CONTIGUOUS"]


def test_other_codecs_are_an_error():
    with pytest.raises(ValueError, match="H.264"):
        VideoDecoder("H.264", lambda i: b"", np.zeros(1), 640, 480)


def test_a_frame_smaller_than_configured_is_an_error(tmp_path):
    with pytest.raises(ValueError, match="672x480"):
        decoder(tmp_path, 700, 480).frame(0)


def test_the_stream_crops_to_its_configuration(synthetic, monkeypatch):
    original = Recording.configuration
    monkeypatch.setattr(
        Recording, "configuration", lambda s, label: {**original(s, label), "image_width": 600}
    )
    assert Recording(synthetic).video("rgb_cv").frame(3).shape == (480, 600, 3)


def test_a_stream_that_allows_reordering_gives_the_right_frames():
    codec = av.CodecContext.create("libx265", "w")
    codec.width, codec.height, codec.pix_fmt = 640, 480, "yuv420p"
    codec.time_base, codec.framerate = Fraction(1, 30), Fraction(30, 1)
    # B-frames allowed, so the decoder holds a picture back, but never chosen.
    params = "keyint=15:min-keyint=15:bframes=1:b-adapt=1:bframe-bias=-100:scenecut=0"
    codec.options = {"x265-params": f"{params}:repeat-headers=1:log-level=error"}
    out = []
    for i in range(30):
        f = av.VideoFrame.from_ndarray(frame_with_code(i, 640, 480), format="rgb24")
        f.pts = i
        out += codec.encode(f)
    out += codec.encode(None)
    assert [p.pts for p in out] == list(range(30))
    packets = [bytes(p) for p in out]
    keys = [i for i, p in enumerate(out) if p.is_keyframe]
    index = [i - max(k for k in keys if k <= i) for i in range(30)]
    decoder = VideoDecoder("H.265", lambda i: packets[i], np.array(index), 640, 480)
    for i in [*range(30), 20, 7, 3, 29, 28, 0, 14, 15]:
        assert read_code(decoder.frame(i)) == i


@pytest.mark.parametrize(("label", "expected"), [("full", 16), ("limited", 0)])
def test_colours_follow_the_range_label(label, expected):
    codec = av.CodecContext.create("libx265", "w")
    codec.width, codec.height, codec.pix_fmt = 640, 480, "yuv420p"
    codec.time_base, codec.framerate = Fraction(1, 30), Fraction(30, 1)
    codec.options = {"x265-params": f"range={label}:repeat-headers=1:log-level=error"}
    yuv = np.full((720, 640), 128, np.uint8)
    yuv[:480] = 16  # dark grey in full range, black in limited range
    source = av.VideoFrame.from_ndarray(yuv, format="yuv420p")
    source.pts = 0
    packet = b"".join(bytes(p) for p in codec.encode(source) + codec.encode(None))
    frame = VideoDecoder("H.265", lambda i: packet, np.zeros(1), 640, 480).frame(0)
    assert abs(float(frame.mean()) - expected) < 2


@pytest.mark.parametrize(
    "damage", [lambda p: p[: len(p) // 2], lambda p: b"not H.265", lambda p: b""]
)
def test_a_damaged_frame_and_those_that_need_it_fail(tmp_path, damage):
    write_packets(tmp_path / "p.bin", 10, gop=5)
    packets = read_packets(tmp_path / "p.bin")
    packets[6] = damage(packets[6])
    d = VideoDecoder("H.265", lambda i: packets[i], np.arange(10) % 5, 640, 480)
    assert read_code(d.frame(5)) == 5
    for i in (6, 7, 6, 9):
        with pytest.raises(RuntimeError):
            d.frame(i)
    assert read_code(d.frame(5)) == 5
    assert read_code(d.frame(4)) == 4
