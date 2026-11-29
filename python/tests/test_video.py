"""Frames come back at the configured size, whatever size the encoder padded them to."""

import struct

import numpy as np
import pytest

from ml2rec.reader import Recording
from ml2rec.testing import read_code, write_packets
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


def test_a_frame_smaller_than_configured_is_an_error(tmp_path):
    with pytest.raises(ValueError, match="672x480"):
        decoder(tmp_path, 700, 480).frame(0)


def test_the_stream_crops_to_its_configuration(synthetic, monkeypatch):
    original = Recording.configuration
    monkeypatch.setattr(
        Recording, "configuration", lambda s, label: {**original(s, label), "image_width": 600}
    )
    assert Recording(synthetic).video("rgb_cv").frame(3).shape == (480, 600, 3)
