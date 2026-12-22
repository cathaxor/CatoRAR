import math
import os
import struct
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ICONS_DIR = os.path.join(ROOT, "assets", "icons")
BRAND_DIR = os.path.join(ROOT, "assets", "branding")
os.makedirs(ICONS_DIR, exist_ok=True)
os.makedirs(BRAND_DIR, exist_ok=True)

# 1. Clean 24x24 Fluent-style geometric SVG icons (stroke-based, tintable)
ICONS = {
    "add": '<path d="M12 5v14M5 12h14"/><rect x="3" y="3" width="18" height="18" rx="4"/>',
    "extract": '<path d="M12 15V4M7 9l5-5 5 5"/><path d="M4 15v4a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2v-4"/>',
    "test": '<path d="M12 2l7 4v6c0 5-3.5 8.5-7 10-3.5-1.5-7-5-7-10V6l7-4z"/><path d="M9 12l2 2 4-4"/>',
    "view": '<path d="M2 12s3.5-6 10-6 10 6 10 6-3.5 6-10 6-10-6-10-6z"/><circle cx="12" cy="12" r="3"/>',
    "delete": '<path d="M3 6h18M8 6V4a1 1 0 0 1 1-1h6a1 1 0 0 1 1 1v2M6 6l1 14a2 2 0 0 0 2 2h6a2 2 0 0 0 2-2l1-14"/><path d="M10 11v6M14 11v6"/>',
    "find": '<circle cx="11" cy="11" r="7"/><path d="M20 20l-4.2-4.2"/>',
    "repair": '<path d="M14.7 6.3a4 4 0 0 0-5.4 5.4L4 17l3 3 5.3-5.3a4 4 0 0 0 5.4-5.4l-2.3 2.3-2.5-2.5 1.8-2.8z"/>',
    "info": '<circle cx="12" cy="12" r="9"/><path d="M12 16v-4M12 8h.01"/>',
    "back": '<path d="M19 12H5M11 6l-6 6 6 6"/>',
    "forward": '<path d="M5 12h14M13 6l6 6-6 6"/>',
    "up": '<path d="M12 19V5M6 11l6-6 6 6"/>',
    "refresh": '<path d="M20 12a8 8 0 1 1-2.3-5.7L20 9"/><path d="M20 4v5h-5"/>',
    "home": '<path d="M3 11l9-8 9 8"/><path d="M5 10v9a1 1 0 0 0 1 1h12a1 1 0 0 0 1-1v-9"/>',
    "folder": '<path d="M3 7a2 2 0 0 1 2-2h4l2 2h8a2 2 0 0 1 2 2v9a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V7z"/>',
    "archive": '<rect x="3" y="4" width="18" height="16" rx="3"/><path d="M3 9h18M12 9v11M10 12h2M12 15h2"/>',
    "drive": '<rect x="3" y="6" width="18" height="12" rx="2"/><path d="M3 13h18M17 16h.01"/>',
    "star": '<polygon points="12 3 15 9 21 10 16.5 14.5 17.5 21 12 17.8 6.5 21 7.5 14.5 3 10 9 9 12 3"/>',
    "clock": '<circle cx="12" cy="12" r="9"/><path d="M12 7v5l3 2"/>',
    "settings": '<circle cx="12" cy="12" r="3"/><path d="M19.4 15a1.65 1.65 0 0 0 .33 1.82l.06.06a2 2 0 1 1-2.83 2.83l-.06-.06a1.65 1.65 0 0 0-1.82-.33 1.65 1.65 0 0 0-1 1.51V21a2 2 0 1 1-4 0v-.09a1.65 1.65 0 0 0-1-1.51 1.65 1.65 0 0 0-1.82.33l-.06.06a2 2 0 1 1-2.83-2.83l.06-.06a1.65 1.65 0 0 0 .33-1.82 1.65 1.65 0 0 0-1.51-1H3a2 2 0 1 1 0-4h.09a1.65 1.65 0 0 0 1.51-1 1.65 1.65 0 0 0-.33-1.82l-.06-.06a2 2 0 1 1 2.83-2.83l.06.06a1.65 1.65 0 0 0 1.82.33h.01a1.65 1.65 0 0 0 1-1.51V3a2 2 0 1 1 4 0v.09a1.65 1.65 0 0 0 1 1.51h.01a1.65 1.65 0 0 0 1.82-.33l.06-.06a2 2 0 1 1 2.83 2.83l-.06.06a1.65 1.65 0 0 0-.33 1.82v.01a1.65 1.65 0 0 0 1.51 1H21a2 2 0 1 1 0 4h-.09a1.65 1.65 0 0 0-1.51 1z"/>',
    "lock": '<rect x="5" y="11" width="14" height="10" rx="2"/><path d="M8 11V7a4 4 0 0 1 8 0v4"/>',
    "convert": '<path d="M17 3l4 4-4 4"/><path d="M3 7h18M7 21l-4-4 4-4"/><path d="M21 17H3"/>',
    "benchmark": '<path d="M4 19h16M7 16v-5M12 16V7M17 16v-8"/>',
    "hash": '<path d="M4 9h16M4 15h16M10 3L8 21M16 3l-2 18"/>',
    "preview": '<rect x="3" y="4" width="18" height="16" rx="2"/><path d="M14 4v16"/>',
    "sun": '<circle cx="12" cy="12" r="4"/><path d="M12 2v2M12 20v2M4.93 4.93l1.41 1.41M17.66 17.66l1.41 1.41M2 12h2M20 12h2M4.93 19.07l1.41-1.41M17.66 6.34l1.41-1.41"/>',
    "moon": '<path d="M21 12.8A9 9 0 1 1 11.2 3a7 7 0 0 0 9.8 9.8z"/>',
    "file": '<path d="M6 3h8l5 5v13a1 1 0 0 1-1 1H6a1 1 0 0 1-1-1V4a1 1 0 0 1 1-1z"/><path d="M14 3v5h5"/>',
    "plus": '<path d="M12 5v14M5 12h14"/>',
    "close": '<path d="M6 6l12 12M18 6L6 18"/>',
}

for name, body in ICONS.items():
    svg = (
        '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" '
        'fill="none" stroke="#F5F7FF" stroke-width="1.85" '
        'stroke-linecap="round" stroke-linejoin="round">'
        + body + "</svg>\n"
    )
    with open(os.path.join(ICONS_DIR, f"{name}.svg"), "w", encoding="utf-8") as f:
        f.write(svg)

# 2. Pure-Python antialiased rasterizer for the geometric Cat Archive Box logo -> PNG + multi-res ICO
def make_png(width, height, rgba_bytes):
    def chunk(ctype, data):
        c = ctype + data
        return struct.pack(">I", len(data)) + c + struct.pack(">I", zlib.crc32(c) & 0xFFFFFFFF)
    raw = bytearray()
    stride = width * 4
    for y in range(height):
        raw.append(0)
        raw.extend(rgba_bytes[y * stride : (y + 1) * stride])
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b"")

def inside_rounded_rect(x, y, rx0, ry0, rw, rh, rad):
    cx = max(rx0 + rad, min(x, rx0 + rw - rad))
    cy = max(ry0 + rad, min(y, ry0 + rh - rad))
    dx = x - cx
    dy = y - cy
    return (dx * dx + dy * dy) <= (rad * rad)

def point_in_tri(px, py, ax, ay, bx, by, cx, cy):
    def sign(x1, y1, x2, y2, x3, y3):
        return (x1 - x3) * (y2 - y3) - (x2 - x3) * (y1 - y3)
    d1 = sign(px, py, ax, ay, bx, by)
    d2 = sign(px, py, bx, by, cx, cy)
    d3 = sign(px, py, cx, cy, ax, ay)
    has_neg = (d1 < 0) or (d2 < 0) or (d3 < 0)
    has_pos = (d1 > 0) or (d2 > 0) or (d3 > 0)
    return not (has_neg and has_pos)

def sample_logo(u, v):
    # u, v in [0, 256]
    if not inside_rounded_rect(u, v, 12, 12, 232, 232, 52):
        return (0, 0, 0, 0)
    # Outer purple border
    if not inside_rounded_rect(u, v, 18, 18, 220, 220, 46):
        return (124, 92, 252, 255)
    # Deep navy gradient base
    t = (u + v) / 512.0
    r = int(30 * (1 - t) + 15 * t)
    g = int(27 * (1 - t) + 23 * t)
    b = int(75 * (1 - t) + 42 * t)
    col = (r, g, b, 255)

    # Cat ears
    in_left_ear = point_in_tri(u, v, 58, 98, 58, 46, 108, 78)
    in_right_ear = point_in_tri(u, v, 198, 98, 198, 46, 148, 78)
    if in_left_ear or in_right_ear:
        col = (139, 108, 255, 255)
        if point_in_tri(u, v, 67, 88, 67, 60, 94, 80) or point_in_tri(u, v, 189, 88, 189, 60, 162, 80):
            col = (44, 38, 102, 255)

    # Archive box border & body
    if inside_rounded_rect(u, v, 44, 80, 168, 132, 24):
        col = (124, 92, 252, 255)
        if inside_rounded_rect(u, v, 52, 88, 152, 116, 17):
            col = (24, 28, 42, 255)
            if v < 118:
                col = (43, 40, 112, 255)
            elif v < 123:
                col = (124, 92, 252, 255)

    # Zipper track
    if 118 <= u <= 138 and 84 <= v <= 208:
        col = (16, 18, 24, 255)
        # Teeth
        row = int((v - 90) // 8)
        if 0 <= row < 8:
            if (row % 2 == 0 and 120 <= u <= 127) or (row % 2 == 1 and 129 <= u <= 136):
                if ((v - 90) % 8) < 5:
                    col = (167, 139, 250, 255)

    # Zipper pull clasp
    if inside_rounded_rect(u, v, 112, 156, 32, 34, 9):
        col = (135, 102, 255, 255)
        if (u - 128) ** 2 + (v - 175) ** 2 <= 25:
            col = (16, 18, 24, 255)

    # Minimalist cat eyes
    if inside_rounded_rect(u, v, 72, 140, 24, 11, 5) or inside_rounded_rect(u, v, 160, 140, 24, 11, 5):
        col = (245, 247, 255, 255)

    # Whisker lines
    if (66 <= u <= 94 and 166 <= v <= 170) or (162 <= u <= 190 and 166 <= v <= 170):
        col = (120, 135, 165, 255)
    if (72 <= u <= 94 and 177 <= v <= 181) or (162 <= u <= 184 and 177 <= v <= 181):
        col = (120, 135, 165, 255)

    return col

def render_logo(size):
    buf = bytearray(size * size * 4)
    ss = 2  # 2x2 supersampling for crisp edges
    for y in range(size):
        for x in range(size):
            sr = sg = sb = sa = 0
            for sy in range(ss):
                for sx in range(ss):
                    u = (x + (sx + 0.5) / ss) * 256.0 / size
                    v = (y + (sy + 0.5) / ss) * 256.0 / size
                    r, g, b, a = sample_logo(u, v)
                    sr += r * a
                    sg += g * a
                    sb += b * a
                    sa += a
            idx = (y * size + x) * 4
            if sa > 0:
                buf[idx] = sr // sa
                buf[idx + 1] = sg // sa
                buf[idx + 2] = sb // sa
                buf[idx + 3] = sa // (ss * ss)
    return make_png(size, size, buf)

sizes = [16, 24, 32, 48, 64, 128, 256]
png_blobs = {}
for sz in sizes:
    blob = render_logo(sz)
    png_blobs[sz] = blob
    with open(os.path.join(BRAND_DIR, f"catorar-{sz}.png"), "wb") as f:
        f.write(blob)

# Build multi-resolution Windows ICO (PNG-encoded entries, supported natively since Vista/Win10/11)
ico = bytearray()
ico.extend(struct.pack("<HHH", 0, 1, len(sizes)))
offset = 6 + 16 * len(sizes)
for sz in sizes:
    blob = png_blobs[sz]
    w_byte = 0 if sz == 256 else sz
    h_byte = 0 if sz == 256 else sz
    ico.extend(struct.pack("<BBBBHHII", w_byte, h_byte, 0, 0, 1, 32, len(blob), offset))
    offset += len(blob)
for sz in sizes:
    ico.extend(png_blobs[sz])

with open(os.path.join(BRAND_DIR, "catorar.ico"), "wb") as f:
    f.write(ico)

print(f"Generated {len(ICONS)} SVG icons, {len(sizes)} PNGs, and catorar.ico ({len(ico)} bytes)")
