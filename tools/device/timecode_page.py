"""Writes timecode.html, a page that shows a counter running at 60 per second, for the
frame-accuracy test. Open it full screen on a display refreshing at 60 Hz or more and point the RGB
camera at it. The counter follows the clock, not the refresh rate.

The counter n is shown by two ArUco markers (DICT_6X6_1000) and in text. One marker shows the latest
even value and the other the latest odd one, so they change in turn and each keeps still for two
counts. An exposure as long as a display frame blends the marker that changes, but not the other.

usage: python tools/device/timecode_page.py out.html
"""

import json
import sys

import cv2

DICTIONARY = cv2.aruco.DICT_6X6_1000
CELLS = 6
PERIOD = 1000  # counts until the markers repeat


def marker_ids(n: int) -> tuple[int, int]:
    """The markers for count n: the latest even value (ids 0-499) and odd value (ids 500-999)."""
    return (n // 2) % 500, 500 + ((n - 1) // 2) % 500


HTML = """<!doctype html><html><head><meta charset="utf-8"><title>ml2rec timecode</title>
<style>html,body{margin:0;background:#fff;height:100%;overflow:hidden}canvas{display:block}</style>
</head><body><canvas id="c"></canvas><script>
const BITS = __BITS__, CELLS = __CELLS__;
const c = document.getElementById('c'), g = c.getContext('2d');
function size(){ c.width = innerWidth; c.height = innerHeight; }
addEventListener('resize', size); size();
function marker(id, x, y, s) {
  const cell = s / (CELLS + 2);
  g.fillStyle = '#000'; g.fillRect(x, y, s, s);
  g.fillStyle = '#fff';
  for (let r = 0; r < CELLS; r++) for (let k = 0; k < CELLS; k++)
    if (BITS[id][r][k]) g.fillRect(x + (k + 1) * cell, y + (r + 1) * cell, cell + 0.5, cell + 0.5);
}
function frame(now) {
  const n = Math.floor(now * 60 / 1000) + 1;  // from 1, so the odd marker's index is never negative
  g.fillStyle = '#fff'; g.fillRect(0, 0, c.width, c.height);
  const s = Math.min(c.width / 2.6, c.height * 0.7);
  marker(Math.floor(n / 2) % 500, c.width / 2 - s * 1.1, c.height * 0.08, s);
  marker(500 + Math.floor((n - 1) / 2) % 500, c.width / 2 + s * 0.1, c.height * 0.08, s);
  g.fillStyle = '#000'; g.font = (c.height * 0.12) + 'px monospace'; g.textAlign = 'center';
  g.fillText(String(n), c.width / 2, c.height * 0.95);
  requestAnimationFrame(frame);
}
requestAnimationFrame(frame);
</script></body></html>"""


def main() -> None:
    d = cv2.aruco.getPredefinedDictionary(DICTIONARY)
    bits = [
        cv2.aruco.Dictionary.getBitsFromByteList(d.bytesList[i : i + 1], CELLS).astype(int).tolist()
        for i in range(1000)
    ]
    html = HTML.replace("__BITS__", json.dumps(bits)).replace("__CELLS__", str(CELLS))
    with open(sys.argv[1], "w") as f:
        f.write(html)
    print("wrote", sys.argv[1])


if __name__ == "__main__":
    main()
