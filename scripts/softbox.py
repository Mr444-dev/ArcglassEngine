"""Generate a small linear Radiance studio panorama for the IBL example."""
from math import cos, sin, pi, frexp
from pathlib import Path
import sys


def pixel(u, v):
    x, y, z = cos(u) * sin(v), cos(v), sin(u) * sin(v)
    key = 6 * max(0, -0.65*x + 0.6*y + 0.46*z)**24
    rim = 9 * max(0, 0.6*x + 0.4*y - 0.69*z)**52
    ambient = 0.045 + 0.11 * max(0, y)
    rgb = (ambient + key + 0.23*rim, ambient + 0.8*key + 0.67*rim,
           1.4*ambient + 0.5*key + rim)
    _, exponent = frexp(max(rgb))
    return bytes([int(value * 2**(8-exponent)) for value in rgb] + [128+exponent])


with Path(sys.argv[1]).open("wb") as stream:
    stream.write(b"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 128 +X 256\n")
    for row in range(128):
        for col in range(256):
            stream.write(pixel((col+0.5)*pi/128-pi, (row+0.5)*pi/128))
