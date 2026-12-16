"""Create the animated pixel-art WiFiScope README banner.

The banner is drawn at a low logical resolution (440x125) with integer pixels and
nearest-neighbour upscaled 2x.  It uses a hand-drawn 5x7-style bitmap font and a
small fixed palette, so the result is crisp, reproducible and has no third-party
font or image dependencies.
"""
from __future__ import annotations

import math
from pathlib import Path

from PIL import Image, ImageDraw

BASE = Path(__file__).resolve().parent.parent
FIGURES = BASE / "docs" / "figures"
FIGURES.mkdir(parents=True, exist_ok=True)

LOGICAL_W, LOGICAL_H = 440, 125
SCALE = 2
FRAMES = 12
FRAME_MS = 120

# ---------------------------------------------------------------------------
# Palette (kept small so the GIF has a stable, flicker-free global palette)
# ---------------------------------------------------------------------------
BG = (6, 10, 18)
BG2 = (10, 17, 29)
GRID = (12, 22, 37)
BORDER = (32, 52, 78)
PANEL = (14, 25, 41)
PANEL_HI = (23, 42, 64)
SHADOW = (9, 24, 38)
STAR = (31, 48, 70)
STAR_BRIGHT = (72, 98, 128)
SLATE_DARK = (64, 82, 105)
SLATE = (110, 126, 150)
SLATE_LIGHT = (162, 177, 197)
WHITE = (241, 245, 249)
CYAN_DIM = (17, 94, 117)
CYAN = (34, 211, 238)
CYAN_BRIGHT = (165, 243, 252)
GREEN_DIM = (22, 101, 52)
GREEN = (52, 211, 153)
AMBER_DIM = (120, 53, 15)
AMBER = (251, 191, 36)
PINK_DIM = (131, 24, 67)
PINK = (244, 114, 182)
PURPLE = (167, 139, 250)
SWEEP = (14, 37, 53)
RADAR_GRID = (18, 48, 64)

PALETTE = [
    BG, BG2, GRID, BORDER, PANEL, PANEL_HI, SHADOW, STAR, STAR_BRIGHT, SLATE_DARK, SLATE,
    SLATE_LIGHT, WHITE, CYAN_DIM, CYAN, CYAN_BRIGHT, GREEN_DIM, GREEN, AMBER_DIM, AMBER,
    PINK_DIM, PINK, PURPLE, SWEEP, RADAR_GRID,
]

# ---------------------------------------------------------------------------
# 5x9 bitmap font.  Capital letters and digits occupy rows 0..6; lowercase
# letters use rows 2..6 (the "p" descender occupies rows 7..8).
# ---------------------------------------------------------------------------
_EMPTY = ("....." ,) * 9

GLYPHS: dict[str, tuple[str, ...]] = {
    " ": _EMPTY,
    "A": ("01110", "10001", "10001", "11111", "10001", "10001", "10001", ".....", "....."),
    "B": ("11110", "10001", "10001", "11110", "10001", "10001", "11110", ".....", "....."),
    "C": ("01110", "10001", "10000", "10000", "10000", "10001", "01110", ".....", "....."),
    "D": ("11100", "10010", "10001", "10001", "10001", "10010", "11100", ".....", "....."),
    "E": ("11111", "10000", "10000", "11110", "10000", "10000", "11111", ".....", "....."),
    "F": ("11111", "10000", "10000", "11110", "10000", "10000", "10000", ".....", "....."),
    "G": ("01110", "10001", "10000", "10111", "10001", "10001", "01110", ".....", "....."),
    "H": ("10001", "10001", "10001", "11111", "10001", "10001", "10001", ".....", "....."),
    "I": ("11111", "00100", "00100", "00100", "00100", "00100", "11111", ".....", "....."),
    "J": ("00111", "00010", "00010", "00010", "00010", "10010", "01100", ".....", "....."),
    "K": ("10001", "10010", "10100", "11000", "10100", "10010", "10001", ".....", "....."),
    "L": ("10000", "10000", "10000", "10000", "10000", "10000", "11111", ".....", "....."),
    "M": ("10001", "11011", "10101", "10101", "10001", "10001", "10001", ".....", "....."),
    "N": ("10001", "11001", "10101", "10101", "10011", "10001", "10001", ".....", "....."),
    "O": ("01110", "10001", "10001", "10001", "10001", "10001", "01110", ".....", "....."),
    "P": ("11110", "10001", "10001", "11110", "10000", "10000", "10000", ".....", "....."),
    "Q": ("01110", "10001", "10001", "10001", "10101", "10010", "01101", ".....", "....."),
    "R": ("11110", "10001", "10001", "11110", "10100", "10010", "10001", ".....", "....."),
    "S": ("01111", "10000", "10000", "01110", "00001", "00001", "11110", ".....", "....."),
    "T": ("11111", "00100", "00100", "00100", "00100", "00100", "00100", ".....", "....."),
    "U": ("10001", "10001", "10001", "10001", "10001", "10001", "01110", ".....", "....."),
    "V": ("10001", "10001", "10001", "10001", "10001", "01010", "00100", ".....", "....."),
    "W": ("10001", "10001", "10101", "10101", "10101", "11011", "10001", ".....", "....."),
    "X": ("10001", "10001", "01010", "00100", "01010", "10001", "10001", ".....", "....."),
    "Y": ("10001", "10001", "01010", "00100", "00100", "00100", "00100", ".....", "....."),
    "Z": ("11111", "00001", "00010", "00100", "01000", "10000", "11111", ".....", "....."),
    "0": ("01110", "10001", "10011", "10101", "11001", "10001", "01110", ".....", "....."),
    "1": ("00100", "01100", "00100", "00100", "00100", "00100", "11111", ".....", "....."),
    "2": ("01110", "10001", "00001", "00010", "00100", "01000", "11111", ".....", "....."),
    "3": ("01110", "10001", "00001", "00110", "00001", "10001", "01110", ".....", "....."),
    "4": ("00010", "00110", "01010", "10010", "11111", "00010", "00010", ".....", "....."),
    "5": ("11111", "10000", "11110", "00001", "00001", "10001", "01110", ".....", "....."),
    "6": ("01110", "10000", "10000", "11110", "10001", "10001", "01110", ".....", "....."),
    "7": ("11111", "00001", "00010", "00100", "01000", "01000", "01000", ".....", "....."),
    "8": ("01110", "10001", "10001", "01110", "10001", "10001", "01110", ".....", "....."),
    "9": ("01110", "10001", "10001", "01111", "00001", "00001", "01110", ".....", "....."),
    # Lowercase letters used in the wordmark and in general text.
    "a": (".....", ".....", ".###.", "....#", ".####", "#...#", ".####", ".....", "....."),
    "b": ("#....", "#....", "####.", "#...#", "#...#", "#...#", "####.", ".....", "....."),
    "c": (".....", ".....", ".###.", "#...#", "#....", "#...#", ".###.", ".....", "....."),
    "d": ("....#", "....#", ".####", "#...#", "#...#", "#...#", ".####", ".....", "....."),
    "e": (".....", ".....", ".###.", "#...#", "#####", "#....", ".###.", ".....", "....."),
    "f": ("..##.", ".#...", "####.", ".#...", ".#...", ".#...", ".#...", ".....", "....."),
    "g": (".....", ".....", ".####", "#...#", "#...#", ".####", "....#", ".###.", "....."),
    "h": ("#....", "#....", "####.", "#...#", "#...#", "#...#", "#...#", ".....", "....."),
    "i": ("..#..", ".....", "..#..", "..#..", "..#..", "..#..", "..#..", ".....", "....."),
    "j": ("...#.", ".....", "...#.", "...#.", "...#.", "...#.", "...#.", "#..#.", ".##.."),
    "k": ("#....", "#....", "#..#.", "#.#..", "##...", "#.#..", "#..#.", ".....", "....."),
    "l": ("..#..", "..#..", "..#..", "..#..", "..#..", "..#..", "..#..", ".....", "....."),
    "m": (".....", ".....", "##.#.", "#.#.#", "#.#.#", "#.#.#", "#.#.#", ".....", "....."),
    "n": (".....", ".....", "####.", "#...#", "#...#", "#...#", "#...#", ".....", "....."),
    "o": (".....", ".....", ".###.", "#...#", "#...#", "#...#", ".###.", ".....", "....."),
    "p": (".....", ".....", "####.", "#...#", "#...#", "#...#", "####.", "#....", "#...."),
    "r": (".....", ".....", "#.##.", "##...", "#....", "#....", "#....", ".....", "....."),
    "s": (".....", ".....", ".####", "#....", ".###.", "....#", "####.", ".....", "....."),
    "t": (".#...", ".#...", "####.", ".#...", ".#...", ".#...", "..###", ".....", "....."),
    "u": (".....", ".....", "#...#", "#...#", "#...#", "#...#", ".####", ".....", "....."),
    "v": (".....", ".....", "#...#", "#...#", "#...#", ".#.#.", "..#..", ".....", "....."),
    "w": (".....", ".....", "#...#", "#...#", "#.#.#", "#.#.#", ".#.#.", ".....", "....."),
    "x": (".....", ".....", "#...#", ".#.#.", "..#..", ".#.#.", "#...#", ".....", "....."),
    "y": (".....", ".....", "#...#", "#...#", "#...#", ".####", "....#", ".###.", "....."),
    "z": (".....", ".....", "#####", "...#.", "..#..", ".#...", "#####", ".....", "....."),
    "/": ("....#", "...#.", "...#.", "..#..", ".#...", ".#...", "#....", ".....", "....."),
    "-": (".....", ".....", ".....", "#####", ".....", ".....", ".....", ".....", "....."),
    "+": (".....", "..#..", "..#..", "#####", "..#..", "..#..", ".....", ".....", "....."),
    ".": (".....", ".....", ".....", ".....", ".....", ".....", "..#..", ".....", "....."),
    ":": (".....", ".....", "..#..", ".....", ".....", "..#..", ".....", ".....", "....."),
    "_": (".....", ".....", ".....", ".....", ".....", ".....", ".....", ".....", "#####"),
}

ADVANCE = 6  # 5 pixel glyph + 1 pixel tracking


def draw_glyph(draw: ImageDraw.ImageDraw, char: str, x: int, y: int, scale: int, color) -> None:
    rows = GLYPHS.get(char)
    if rows is None:
        rows = GLYPHS[" "]
    for row_index, row in enumerate(rows):
        for col_index, cell in enumerate(row):
            if cell in ("#", "1"):
                x0 = x + col_index * scale
                y0 = y + row_index * scale
                draw.rectangle([x0, y0, x0 + scale - 1, y0 + scale - 1], fill=color)


def runs_width(runs, scale=1):
    total = 0
    for text, _ in runs:
        total += len(text) * ADVANCE * scale
    return total - scale


def draw_runs(draw, x, y, runs, scale=1, shadow=None):
    if shadow is not None:
        dx, dy, color = shadow
        cx = x
        for text, _ in runs:
            for ch in text:
                draw_glyph(draw, ch, cx + dx, y + dy, scale, color)
                cx += ADVANCE * scale
    cx = x
    for text, color in runs:
        for ch in text:
            draw_glyph(draw, ch, cx, y, scale, color)
            cx += ADVANCE * scale


def draw_centered(draw, y, runs, scale=1, width=LOGICAL_W, shadow=None):
    total = runs_width(runs, scale)
    x = (width - total) // 2
    draw_runs(draw, x, y, runs, scale, shadow=shadow)
    return x, total


def rect(draw, x, y, w, h, color):
    draw.rectangle([x, y, x + w - 1, y + h - 1], fill=color)


# Deterministic star field: (x, y, phase, base_brightness)
STARS = [
    (18, 18, 1, 1), (38, 36, 7, 1), (88, 14, 3, 2), (118, 32, 9, 1), (150, 18, 4, 2),
    (182, 34, 2, 1), (204, 14, 8, 1), (246, 28, 5, 1), (282, 16, 10, 2), (310, 33, 6, 1),
    (338, 15, 11, 2), (368, 26, 3, 1), (402, 13, 8, 2), (424, 30, 5, 1), (12, 52, 6, 1),
    (16, 90, 10, 2), (104, 58, 2, 1), (128, 92, 6, 1), (152, 106, 11, 2), (286, 108, 4, 1),
    (318, 86, 9, 1), (340, 110, 0, 2), (352, 50, 3, 1), (424, 82, 4, 2), (427, 108, 7, 1),
    (126, 12, 2, 1), (268, 10, 5, 1),
]


def draw_background(draw: ImageDraw.ImageDraw, frame: int) -> None:
    draw.rectangle([0, 0, LOGICAL_W - 1, LOGICAL_H - 1], fill=BG)
    # Blueprint grid, deliberately low contrast.
    for x in range(12, LOGICAL_W - 4, 12):
        draw.line([(x, 5), (x, LOGICAL_H - 5)], fill=GRID)
    for y in range(12, LOGICAL_H - 4, 12):
        draw.line([(5, y), (LOGICAL_W - 5, y)], fill=GRID)
    # Twinkling pixel stars.
    for x, y, phase, bright in STARS:
        twinkle = (phase + frame) % FRAMES
        if twinkle in (0, 1):
            color = STAR_BRIGHT if bright == 2 else STAR
        elif twinkle == 2 and bright == 2:
            color = STAR
        else:
            color = STAR
        rect(draw, x, y, 1, 1, color)
    # A couple of tiny plus-shaped sparkles.
    for x, y, phase in ((70, 20, 4), (132, 84, 9), (414, 48, 1), (338, 104, 6)):
        if (phase + frame) % FRAMES in (0, 1):
            rect(draw, x - 1, y, 3, 1, STAR_BRIGHT)
            rect(draw, x, y - 1, 1, 3, STAR_BRIGHT)
    # Frame border and corner brackets.
    draw.rectangle([4, 4, LOGICAL_W - 5, LOGICAL_H - 5], outline=BORDER)
    for cx, cy, sx, sy in ((4, 4, 1, 1), (LOGICAL_W - 5, 4, -1, 1),
                           (4, LOGICAL_H - 5, 1, -1), (LOGICAL_W - 5, LOGICAL_H - 5, -1, -1)):
        draw.line([(cx, cy), (cx + 10 * sx, cy)], fill=SLATE_DARK)
        draw.line([(cx, cy), (cx, cy + 10 * sy)], fill=SLATE_DARK)


def draw_wifi_icon(draw: ImageDraw.ImageDraw, frame: int) -> None:
    cx, cy = 58, 92
    radii = [9, 18, 27]
    for radius in radii:
        bbox = [cx - radius, cy - radius, cx + radius, cy + radius]
        draw.arc(bbox, start=225, end=315, fill=CYAN_DIM, width=2)
    bright_index = (frame // 4) % 3
    radius = radii[bright_index]
    draw.arc([cx - radius, cy - radius, cx + radius, cy + radius], start=225, end=315,
             fill=CYAN_BRIGHT, width=2)
    # Wi-Fi "dot" and small glints.
    rect(draw, cx - 2, cy - 2, 4, 4, CYAN_BRIGHT)
    if (frame % 6) < 2:
        rect(draw, cx - 3, cy - 3, 1, 1, CYAN)
        rect(draw, cx + 2, cy - 3, 1, 1, CYAN)
    # Small access-point base.
    draw.rectangle([28, 98, 88, 106], fill=PANEL, outline=BORDER)
    rect(draw, 30, 100, 56, 1, PANEL_HI)
    led_colors = [GREEN, AMBER, CYAN]
    for i in range(3):
        active = (frame // 2 + i) % 3
        color = led_colors[i] if active != 0 else SLATE_DARK
        rect(draw, 34 + i * 6, 102, 2, 2, color)
    for i in range(4):
        rect(draw, 66 + i * 5, 102, 2, 2, SLATE_DARK)


def dashed_circle(draw: ImageDraw.ImageDraw, cx: int, cy: int, radius: int, color) -> None:
    for start in range(0, 360, 45):
        draw.arc([cx - radius, cy - radius, cx + radius, cy + radius],
                 start=start, end=start + 24, fill=color, width=1)


def draw_radar(draw: ImageDraw.ImageDraw, frame: int) -> None:
    cx, cy, radius = 391, 68, 30
    # Grid and range rings.
    draw.line([(cx - radius + 3, cy), (cx + radius - 3, cy)], fill=RADAR_GRID)
    draw.line([(cx, cy - radius + 3), (cx, cy + radius - 3)], fill=RADAR_GRID)
    dashed_circle(draw, cx, cy, 20, RADAR_GRID)
    dashed_circle(draw, cx, cy, 10, RADAR_GRID)
    # Sweep direction: clockwise from 12 o'clock.
    sweep = (270 + frame * (360 // FRAMES)) % 360
    draw.pieslice([cx - radius + 2, cy - radius + 2, cx + radius - 2, cy + radius - 2],
                  start=sweep - 44, end=sweep, fill=SWEEP)
    # Sweep line with a soft glow.
    angle = math.radians(sweep)
    ex = cx + int(round((radius - 2) * math.cos(angle)))
    ey = cy + int(round((radius - 2) * math.sin(angle)))
    draw.line([(cx, cy), (ex, ey)], fill=CYAN_DIM, width=3)
    draw.line([(cx, cy), (ex, ey)], fill=CYAN_BRIGHT, width=1)
    # BSS blips; each flashes as the sweep passes over it.
    blips = [
        (-14, -11, CYAN, CYAN_DIM),
        (11, 11, GREEN, GREEN_DIM),
        (8, -19, AMBER, AMBER_DIM),
        (-21, 6, PINK, PINK_DIM),
        (21, -4, GREEN, GREEN_DIM),
        (-4, 16, CYAN, CYAN_DIM),
        (18, 18, PURPLE, SLATE_DARK),
    ]
    for bx, by, bright, dim in blips:
        blip_angle = math.degrees(math.atan2(by, bx)) % 360
        delta = (sweep - blip_angle) % 360
        is_bright = delta < 34
        x = cx + bx
        y = cy + by
        if is_bright:
            rect(draw, x - 1, y - 1, 3, 3, bright)
            rect(draw, x, y, 1, 1, WHITE)
        else:
            rect(draw, x, y, 2, 2, dim)
    # Scope rim, centring mark and cardinal ticks.
    draw.ellipse([cx - radius, cy - radius, cx + radius, cy + radius], outline=CYAN_DIM, width=2)
    rect(draw, cx - 1, cy - 1, 2, 2, SLATE_LIGHT)
    for dx, dy in ((0, -radius - 3), (0, radius + 2), (-radius - 3, 0), (radius + 2, 0)):
        if dx == 0:
            draw.line([(cx, cy + dy), (cx, cy + dy + (2 if dy < 0 else -2))], fill=SLATE_DARK)
        else:
            draw.line([(cx + dx, cy), (cx + dx + (2 if dx < 0 else -2), cy)], fill=SLATE_DARK)


def draw_title(draw: ImageDraw.ImageDraw, frame: int) -> None:
    runs = [("WiFi", CYAN), ("Scope", WHITE)]
    total = runs_width(runs, 4)
    x = (LOGICAL_W - total) // 2
    y = 36
    draw_runs(draw, x, y, runs, 4, shadow=(3, 3, SHADOW))
    # Terminal cursor after the wordmark.
    if (frame // 3) % 2 == 0:
        rect(draw, x + total + 8, y + 32, 10, 4, CYAN_BRIGHT)
    # A thin scanning bar under the title.
    bar_x0, bar_x1, bar_y = x, x + total - 1, 81
    draw.line([(bar_x0, bar_y), (bar_x1, bar_y)], fill=BORDER)
    for tick in range(bar_x0, bar_x1 + 1, 26):
        rect(draw, tick, bar_y - 1, 1, 3, BORDER)
    highlight_width = 34
    progress = (total - highlight_width) * frame // (FRAMES - 1)
    highlight_x = bar_x0 + progress
    start = max(bar_x0, highlight_x)
    end = min(bar_x1, highlight_x + highlight_width - 1)
    if end >= start:
        draw.line([(start, bar_y), (end, bar_y)], fill=CYAN)
        rect(draw, end, bar_y - 1, 1, 3, CYAN_BRIGHT)


def draw_texts(draw: ImageDraw.ImageDraw) -> None:
    # Top kicker and bottom tagline, both in uppercase bitmap letters.
    draw_centered(draw, 18, [("CROSS-PLATFORM WIFI SCANNER", SLATE_LIGHT)], scale=1)
    tagline = [
        ("SCAN", CYAN),
        (" / ", SLATE),
        ("DECODE", GREEN),
        (" / ", SLATE),
        ("OBSERVE", AMBER),
    ]
    draw_centered(draw, 104, tagline, scale=1)


def make_frame(frame: int) -> Image.Image:
    img = Image.new("RGB", (LOGICAL_W, LOGICAL_H), BG)
    draw = ImageDraw.Draw(img)
    draw_background(draw, frame)
    draw_wifi_icon(draw, frame)
    draw_radar(draw, frame)
    draw_title(draw, frame)
    draw_texts(draw)
    return img


def upscale(img: Image.Image) -> Image.Image:
    return img.resize((LOGICAL_W * SCALE, LOGICAL_H * SCALE), Image.Resampling.NEAREST)


def fixed_palette_image() -> Image.Image:
    flat = [component for color in PALETTE for component in color]
    pal = Image.new("P", (1, 1))
    pal.putpalette(flat + [0] * (768 - len(flat)))
    return pal


def main() -> None:
    palette_img = fixed_palette_image()
    rgb_frames = [upscale(make_frame(i)) for i in range(FRAMES)]
    p_frames = [frame.quantize(palette=palette_img, dither=Image.Dither.NONE) for frame in rgb_frames]
    gif_path = FIGURES / "banner.gif"
    p_frames[0].save(
        gif_path,
        save_all=True,
        append_images=p_frames[1:],
        duration=FRAME_MS,
        loop=0,
        optimize=False,
        disposal=2,
    )
    # A still poster for previews/social cards: pick a frame with the cursor visible.
    rgb_frames[8].save(FIGURES / "banner.png")
    print(f"wrote {gif_path} ({gif_path.stat().st_size} bytes, {len(p_frames)} frames, "
          f"{rgb_frames[0].width}x{rgb_frames[0].height})")
    print(f"wrote {FIGURES / 'banner.png'}")


if __name__ == "__main__":
    main()
