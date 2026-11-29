"""Writes timecode.html, a page that shows a counter running at 60 per second as two ArUco markers
(DICT_4X4_1000: low = n % 1000, high = n // 1000) plus the number in text. Open it full screen on
a display refreshing at 60 Hz or more and point the RGB camera at it. The counter follows the
clock, not the refresh rate.

usage: python tools/device/timecode_page.py out.html
"""

import json
import sys

import cv2

d = cv2.aruco.getPredefinedDictionary(cv2.aruco.DICT_4X4_1000)
bits = [
    cv2.aruco.Dictionary.getBitsFromByteList(d.bytesList[i : i + 1], 4).astype(int).tolist()
    for i in range(1000)
]
html = """<!doctype html><html><head><meta charset="utf-8"><title>ml2rec timecode</title>
<style>html,body{margin:0;background:#fff;height:100%;overflow:hidden}canvas{display:block}</style>
</head><body><canvas id="c"></canvas><script>
const BITS = __BITS__;
const c = document.getElementById('c'), g = c.getContext('2d');
function size(){ c.width = innerWidth; c.height = innerHeight; }
addEventListener('resize', size); size();
function marker(id, x, y, s) {
  const cell = s / 6;
  g.fillStyle = '#000'; g.fillRect(x, y, s, s);
  g.fillStyle = '#fff';
  for (let r = 0; r < 4; r++) for (let k = 0; k < 4; k++)
    if (BITS[id][r][k]) g.fillRect(x + (k + 1) * cell, y + (r + 1) * cell, cell, cell);
}
let n = 0;
function frame(now) {
  n = Math.floor(now * 60 / 1000);
  g.fillStyle = '#fff'; g.fillRect(0, 0, c.width, c.height);
  const s = Math.min(c.width / 2.6, c.height * 0.7);
  marker(n % 1000, c.width / 2 - s * 1.1, c.height * 0.08, s);
  marker(Math.floor(n / 1000) % 1000, c.width / 2 + s * 0.1, c.height * 0.08, s);
  g.fillStyle = '#000'; g.font = (c.height * 0.12) + 'px monospace'; g.textAlign = 'center';
  g.fillText(String(n), c.width / 2, c.height * 0.95);
  requestAnimationFrame(frame);
}
requestAnimationFrame(frame);
</script></body></html>""".replace("__BITS__", json.dumps(bits))
open(sys.argv[1], "w").write(html)
print("wrote", sys.argv[1])
