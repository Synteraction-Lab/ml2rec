"""Decoding image/video streams. pyvrs returns the encoded bytes; frames are decoded here."""

from __future__ import annotations

from collections.abc import Callable

import av
import numpy as np


class VideoDecoder:
    """Decodes frame i by starting at its keyframe and decoding forward.

    Sequential reads reuse the decoder, so playing a stream decodes each frame once.
    """

    def __init__(
        self,
        codec_name: str,
        packet: Callable[[int], bytes],
        key_index: np.ndarray,
        width: int,
        height: int,
    ):
        self._codec_name = {"H.265": "hevc", "H.264": "h264"}.get(codec_name, codec_name)
        self._packet = packet
        self._key_index = np.asarray(key_index)
        self._width = width
        self._height = height
        self._ctx: av.CodecContext | None = None
        self._next = -1  # index of the frame the decoder would produce next

    def keyframe_of(self, i: int) -> int:
        return i - int(self._key_index[i])

    def frame(self, i: int) -> np.ndarray:
        """RGB uint8 array of frame i."""
        start = self.keyframe_of(i)
        if self._ctx is None or not (start <= self._next <= i):
            self._ctx = av.CodecContext.create(self._codec_name, "r")
            self._ctx.thread_type = "NONE"  # one frame out per packet, in order
            self._next = start
        image = None
        while self._next <= i:
            frames = self._ctx.decode(av.Packet(self._packet(self._next)))
            if self._next == i and frames:
                image = self._crop(frames[-1])
            self._next += 1
        if image is None:
            # The decoder held the picture back; flushing releases it but ends the stream.
            frames = self._ctx.decode(None)
            self._ctx = None
            if not frames:
                raise RuntimeError(f"decoder produced no picture for frame {i}")
            image = self._crop(frames[-1])
        return image

    def _crop(self, frame: av.VideoFrame) -> np.ndarray:
        # The recorder marks the encoder's padding for cropping, so decoded frames already have the
        # configured size. This covers frames that another encoder padded; the picture starts at the
        # top left, so intrinsics need no shift.
        if frame.width < self._width or frame.height < self._height:
            raise ValueError(
                f"decoded a {frame.width}x{frame.height} frame, "
                f"smaller than the configured {self._width}x{self._height}"
            )
        rgb = frame.to_ndarray(format="rgb24")
        return np.ascontiguousarray(rgb[: self._height, : self._width])
