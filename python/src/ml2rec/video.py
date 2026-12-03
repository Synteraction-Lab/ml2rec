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
        if codec_name != "H.265":
            raise ValueError(f"cannot decode {codec_name} video: ml2rec records H.265")
        self._packet = packet
        self._key_index = np.asarray(key_index)
        self._width = width
        self._height = height
        self._ctx: av.CodecContext | None = None
        self._next = -1  # index of the frame the decoder would produce next

    def keyframe_of(self, i: int) -> int:
        """The index of the keyframe that frame i is decoded from."""
        return i - int(self._key_index[i])

    def frame(self, i: int) -> np.ndarray:
        """RGB uint8 array of frame i."""
        start = self.keyframe_of(i)
        if self._ctx is None or not (start <= self._next <= i):
            self._ctx = av.CodecContext.create("hevc", "r")
            self._ctx.thread_type = "NONE"  # one frame out per packet, in order
            self._ctx.options = {"err_detect": "explode"}  # fail instead of concealing damage
            self._next = start
        image = None
        try:
            while self._next <= i:
                packet = av.Packet(self._packet(self._next))
                # A picture carries its packet's number. A stream may allow reordering without using
                # it; the decoder then returns each picture late.
                packet.pts = packet.dts = self._next
                image = self._find(self._ctx.decode(packet), i)
                self._next += 1
            if image is None:
                # The decoder held the picture back; flushing releases it but ends the stream.
                image = self._find(self._ctx.decode(None), i)
                self._ctx = None
        except av.error.FFmpegError as e:
            # The frames after a damaged one depend on it: the next read starts at a keyframe.
            self._ctx = None
            raise RuntimeError(f"frame {i} cannot be decoded: {e}") from e
        if image is None:
            raise RuntimeError(f"decoder produced no picture for frame {i}")
        return self._crop(image)

    @staticmethod
    def _find(frames: list[av.VideoFrame], i: int) -> av.VideoFrame | None:
        return next((f for f in frames if f.pts == i), None)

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
