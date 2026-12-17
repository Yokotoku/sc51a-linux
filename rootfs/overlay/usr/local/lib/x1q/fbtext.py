# SC-51A: draw large ASCII text straight into the framebuffer (Claude, 2026-11-26, user request: bigger text).
# The kernel has only the 8x16/8x8 console fonts, so the 8x16 glyphs (ASCII 32..126, data from the kernel's
# lib/fonts/font_8x16.c, GPL-2.0) are scaled by SCALE. fbcon must be UNBOUND (x1q-screen off does that),
# otherwise the console may draw over the page. Format: simplefb 1440x3200, 32 bpp (B,G,R,X), stride 5760.
import base64
W, H, STRIDE = 1440, 3200, 5760
FONT = base64.b64decode("AAAAAAAAAAAAAAAAAAAAAAAAGDw8PBgYGAAYGAAAAAAAZmZmJAAAAAAAAAAAAAAAAAAAbGz+bGxs/mxsAAAAABgYfMbCwHwGBobGfBgYAAAAAAAAwsYMGDBgxoYAAAAAAAA4bGw4dtzMzMx2AAAAAAAwMDBgAAAAAAAAAAAAAAAAAAwYMDAwMDAwGAwAAAAAAAAwGAwMDAwMDBgwAAAAAAAAAAAAZjz/PGYAAAAAAAAAAAAAABgYfhgYAAAAAAAAAAAAAAAAAAAAGBgYMAAAAAAAAAAAAAD+AAAAAAAAAAAAAAAAAAAAAAAAGBgAAAAAAAAAAAIGDBgwYMCAAAAAAAAAOGzGxtbWxsZsOAAAAAAAABg4eBgYGBgYGH4AAAAAAAB8xgYMGDBgwMb+AAAAAAAAfMYGBjwGBgbGfAAAAAAAAAwcPGzM/gwMDB4AAAAAAAD+wMDA/AYGBsZ8AAAAAAAAOGDAwPzGxsbGfAAAAAAAAP7GBgYMGDAwMDAAAAAAAAB8xsbGfMbGxsZ8AAAAAAAAfMbGxn4GBgYMeAAAAAAAAAAAGBgAAAAYGAAAAAAAAAAAABgYAAAAGBgwAAAAAAAAAAYMGDBgMBgMBgAAAAAAAAAAAH4AAH4AAAAAAAAAAAAAYDAYDAYMGDBgAAAAAAAAfMbGDBgYGAAYGAAAAAAAAAB8xsbe3t7cwHwAAAAAAAAQOGzGxv7GxsbGAAAAAAAA/GZmZnxmZmZm/AAAAAAAADxmwsDAwMDCZjwAAAAAAAD4bGZmZmZmZmz4AAAAAAAA/mZiaHhoYGJm/gAAAAAAAP5mYmh4aGBgYPAAAAAAAAA8ZsLAwN7GxmY6AAAAAAAAxsbGxv7GxsbGxgAAAAAAADwYGBgYGBgYGDwAAAAAAAAeDAwMDAzMzMx4AAAAAAAA5mZmbHh4bGZm5gAAAAAAAPBgYGBgYGBiZv4AAAAAAADG7v7+1sbGxsbGAAAAAAAAxub2/t7OxsbGxgAAAAAAAHzGxsbGxsbGxnwAAAAAAAD8ZmZmfGBgYGDwAAAAAAAAfMbGxsbGxtbefAwOAAAAAPxmZmZ8bGZmZuYAAAAAAAB8xsZgOAwGxsZ8AAAAAAAAfn5aGBgYGBgYPAAAAAAAAMbGxsbGxsbGxnwAAAAAAADGxsbGxsbGbDgQAAAAAAAAxsbGxtbW1v7ubAAAAAAAAMbGbHw4OHxsxsYAAAAAAABmZmZmPBgYGBg8AAAAAAAA/saGDBgwYMLG/gAAAAAAADwwMDAwMDAwMDwAAAAAAAAAgMDgcDgcDgYCAAAAAAAAPAwMDAwMDAwMPAAAAAAQOGzGAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAP8AAAAwGAwAAAAAAAAAAAAAAAAAAAAAAHgMfMzMzHYAAAAAAADgYGB4bGZmZmZ8AAAAAAAAAAAAfMbAwMDGfAAAAAAAABwMDDxszMzMzHYAAAAAAAAAAAB8xv7AwMZ8AAAAAAAAHDYyMHgwMDAweAAAAAAAAAAAAHbMzMzMzHwMzHgAAADgYGBsdmZmZmbmAAAAAAAAGBgAOBgYGBgYPAAAAAAAAAYGAA4GBgYGBgZmZjwAAADgYGBmbHh4bGbmAAAAAAAAOBgYGBgYGBgYPAAAAAAAAAAAAOz+1tbW1sYAAAAAAAAAAADcZmZmZmZmAAAAAAAAAAAAfMbGxsbGfAAAAAAAAAAAANxmZmZmZnxgYPAAAAAAAAB2zMzMzMx8DAweAAAAAAAA3HZmYGBg8AAAAAAAAAAAAHzGYDgMxnwAAAAAAAAQMDD8MDAwMDYcAAAAAAAAAAAAzMzMzMzMdgAAAAAAAAAAAMbGxsbGbDgAAAAAAAAAAADGxtbW1v5sAAAAAAAAAAAAxmw4ODhsxgAAAAAAAAAAAMbGxsbGxn4GDPgAAAAAAAD+zBgwYMb+AAAAAAAADhgYGHAYGBgYDgAAAAAAABgYGBgYGBgYGBgAAAAAAABwGBgYDhgYGBhwAAAAAAB23AAAAAAAAAAAAAAAAAA=")
FG = b"\xff\xff\xff\x00"; BG = b"\x00\x00\x00\x00"
_cache = {}

def _glyph_rows(ch, s):
    k = (ch, s)
    if k not in _cache:
        i = ord(ch) - 32 if 32 <= ord(ch) <= 126 else ord("?") - 32
        rows = []
        for r in range(16):
            bits = FONT[i * 16 + r]
            rows.append(b"".join((FG if bits & (0x80 >> c) else BG) * s for c in range(8)))
        _cache[k] = rows
    return _cache[k]

def wrap(lines, cols):
    out = []
    for l in lines:
        l = str(l)
        while len(l) > cols:
            out.append(l[:cols]); l = "  " + l[cols:]
        out.append(l)
    return out

def render(lines, scale=4, margin_x=24, margin_y=120, gap=1.25):
    """Return a full-screen frame (bytes) with the lines drawn. Long lines wrap."""
    cw, chh = 8 * scale, 16 * scale
    cols = (W - 2 * margin_x) // cw
    blank = BG * W
    fb = bytearray(blank * H)
    y = margin_y
    for line in wrap(lines, cols):
        if y + chh > H: break
        if line:
            rows = [_glyph_rows(c, scale) for c in line]
            for r in range(16):
                row = b"".join(g[r] for g in rows)
                row = BG * margin_x + row
                row = row + BG * (W - len(row) // 4)
                for dy in range(scale):
                    off = (y + r * scale + dy) * STRIDE
                    fb[off:off + STRIDE] = row[:STRIDE]
        y += int(chh * gap)
    return bytes(fb)

def show(lines, scale=4):
    data = render(lines, scale)
    with open("/dev/fb0", "r+b", buffering=0) as f:
        f.write(data)

def clear():
    with open("/dev/fb0", "r+b", buffering=0) as f:
        f.write(b"\x00" * (STRIDE * H))
