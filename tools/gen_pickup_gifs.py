#!/usr/bin/env python3
"""
Generate style-matched pixel-art sprites for Hachimi Deskpet:
  - assets/06_picked.gif  (100x104, anchorX=36, 8 frames loop)
    Pinched scruff tuft at top center, drooping ears, downward-looking eyes,
    drooping swaying tail, and 4 short legs swinging smoothly left & right.
  - assets/07_falling.gif (108x92, anchorX=40, 12 frames: 4 airborne + 8 landing)
    Frames 0..3: airborne windblown ears, downward eyes, paddling legs, trailing tail.
    Frames 4..11: touchdown, cushioned squash with retracted short limbs, soft rebound,
    and smooth settle back into the exact 01_idle standing silhouette.

Uses an exact 1 art px = 2 native px = 4 orig px grid and the exact lavender
palette sampled from assets/01_idle.gif, so bake_assets.py packs them losslessly.
"""

from pathlib import Path
from PIL import Image, ImageSequence

ROOT = Path(__file__).resolve().parent.parent
ASSETS_DIR = ROOT / "assets"

# Exact palette sampled from 01_idle.gif
PALETTE = [
    (0, 0, 0, 0),         # 0: transparent
    (144, 125, 210, 255), # 1 'O': main lavender body
    (125, 107, 195, 255), # 2 '#': body shadow / inner leg
    (111, 92, 177, 255),  # 3 'D': deep shadow / tail base
    (167, 150, 217, 255), # 4 '+': tail mid highlight
    (196, 180, 244, 255), # 5 '*': tail tip highlight
    (33, 25, 46, 255),    # 6 '@': eyes
]

CHAR_TO_IDX = {".": 0, "O": 1, "#": 2, "D": 3, "+": 4, "*": 5, "@": 6}


def make_grid(w: int, h: int) -> list[list[int]]:
    return [[0 for _ in range(w)] for _ in range(h)]


def put(g: list[list[int]], x: int, y: int, c: int) -> None:
    if 0 <= y < len(g) and 0 <= x < len(g[0]):
        g[y][x] = c


def fill(g: list[list[int]], x0: int, y0: int, w: int, h: int, c: int) -> None:
    for yy in range(y0, y0 + h):
        for xx in range(x0, x0 + w):
            put(g, xx, yy, c)


def draw_leg(g: list[list[int]], x_top: int, y_top: int, length: int, tip_dx: int, is_back: bool) -> None:
    """Draw a 2-art-px-wide leg shearing smoothly by tip_dx from hip to paw."""
    if length <= 0:
        return
    base_col = 2 if is_back else 1
    for i in range(length):
        if length == 1:
            dx = 0
        else:
            dx = int(round(tip_dx * (i / (length - 1))))
        col = 2 if (i == 0 or (i == 1 and length >= 4 and is_back)) else base_col
        put(g, x_top + dx, y_top + i, col)
        put(g, x_top + dx + 1, y_top + i, col)


def grid_to_pframe(g: list[list[int]], art_scale: int = 4) -> Image.Image:
    ah = len(g)
    aw = len(g[0])
    img = Image.new("P", (aw * art_scale, ah * art_scale), 0)
    flat_pal = []
    for r, g_, b, _a in PALETTE:
        flat_pal.extend([r, g_, b])
    while len(flat_pal) < 256 * 3:
        flat_pal.extend([0, 0, 0])
    img.putpalette(flat_pal)

    px = img.load()
    for y in range(ah):
        for x in range(aw):
            idx = g[y][x]
            if idx:
                for dy in range(art_scale):
                    for dx in range(art_scale):
                        px[x * art_scale + dx, y * art_scale + dy] = idx
    return img


def build_picked_frames() -> tuple[list[Image.Image], list[int]]:
    """
    27 x 27 art px -> 108 x 108 orig px, anchorX = 42 (exact center of body at art x=10).
    Sharp pointed scruff peak at art (x=10, y=0..1) -> orig (42, 4).
    Triangular cat ears splayed outward on left/right corners.
    """
    aw, ah = 27, 27
    leg_swings = [0, 1, 2, 1, 0, -1, -2, -1]
    tail_sways = [0, 1, 1, 0, 0, -1, -1, 0]
    frames: list[Image.Image] = []
    durs: list[int] = []

    for i in range(8):
        g = make_grid(aw, ah)
        sw = leg_swings[i]
        ts = tail_sways[i]

        # Back legs (slightly darker, swinging slightly out of phase)
        back_sw = leg_swings[(i + 1) % 8]
        draw_leg(g, 6, 17, 4, back_sw, is_back=True)
        draw_leg(g, 13, 17, 4, back_sw, is_back=True)

        # Front legs
        draw_leg(g, 3, 17, 4, sw, is_back=False)
        draw_leg(g, 16, 17, 4, sw, is_back=False)

        # Drooping tail from right hip (x=19, y=14) hanging down to y=22
        put(g, 19, 14, 3)
        put(g, 20, 14, 3)
        for step in range(8):
            ty = 15 + step
            tx = 20 + (1 if step >= 1 else 0) + int(round(ts * (step / 7.0)))
            if step <= 1:
                col = 3
            elif step <= 5:
                col = 4
            else:
                col = 5
            put(g, tx, ty, col)
            put(g, tx + 1, ty, col)

        # Body (17 art px wide, x=2..18, centered at x=10, y=5..16)
        fill(g, 2, 5, 17, 12, 1)
        fill(g, 2, 16, 17, 1, 2)  # belly shadow
        put(g, 2, 15, 2)
        put(g, 18, 15, 2)

        # Sharp triangular cat ears splayed outward (↖ and ↗)
        # Left ear
        put(g, 0, 2, 1)
        fill(g, 0, 3, 3, 1, 1)
        fill(g, 1, 4, 4, 1, 1)
        put(g, 2, 4, 2)  # subtle inner-ear shadow fold
        # Right ear (mirror across x=10)
        put(g, 20, 2, 1)
        fill(g, 18, 3, 3, 1, 1)
        fill(g, 16, 4, 4, 1, 1)
        put(g, 18, 4, 2)

        # Sharp pointed scruff pinch dead center at x=10
        put(g, 10, 0, 1)
        put(g, 10, 1, 4)          # pinched tip highlight
        fill(g, 9, 2, 3, 1, 1)
        fill(g, 8, 3, 5, 1, 1)
        fill(g, 7, 4, 7, 1, 1)
        put(g, 8, 3, 2)           # pinch crease left
        put(g, 12, 3, 2)          # pinch crease right
        put(g, 9, 4, 4)           # subtle tension ridge
        put(g, 11, 4, 4)

        # Eyes looking slightly downward (symmetric across x=10)
        fill(g, 5, 11, 2, 3, 6)
        fill(g, 14, 11, 2, 3, 6)

        frames.append(grid_to_pframe(g))
        durs.append(85)

    return frames, durs


def draw_up_tail(g: list[list[int]], base_x: int, base_y: int, sway: int, droop: int = 0) -> None:
    """Draw the signature upward-curled tail matching 01_idle.gif."""
    # Base (deep shadow) connected right against body edge
    fill(g, base_x, base_y, 2, 2, 3)
    # Elbow curve
    put(g, base_x + 1, base_y - 1 + droop, 4)
    put(g, base_x + 2, base_y - 1 + droop, 4)
    put(g, base_x + 2, base_y + droop, 4)
    put(g, base_x + 3, base_y - 1 + droop, 4)
    # Rising shaft
    for s in range(1, 5):
        tx = base_x + 3 + (sway if s >= 3 else 0)
        ty = base_y - 1 - s + droop
        col = 4 if s <= 2 else 5
        put(g, tx, ty, col)
        put(g, tx + 1, ty, col)


def build_falling_frames() -> tuple[list[Image.Image], list[int]]:
    """
    27 x 23 art px -> 108 x 92 orig px, anchorX = 40 (cat center = x 10 art px).
    Frames 0..3: airborne loop (windblown ears, downward eyes, paddling legs, trailing tail).
    Frames 4..11: landing sequence with cushioned squash & limb retraction, soft bounce,
                  and smooth settle to exact 01_idle standing pose.
    """
    aw, ah = 27, 23
    frames: list[Image.Image] = []
    durs: list[int] = []

    # ── Airborne frames 0..3 ──
    air_leg_offsets = [
        (0, 1, 1, 0),
        (1, 0, 0, 1),
        (0, -1, -1, 0),
        (-1, 0, 0, -1),
    ]
    air_tail_sway = [0, 1, 0, -1]
    for i in range(4):
        g = make_grid(aw, ah)
        lo = air_leg_offsets[i]
        ts = air_tail_sway[i]

        # Legs reaching downward while falling
        draw_leg(g, 2, 15, 4, lo[0], is_back=False)
        draw_leg(g, 6, 15, 4, lo[1], is_back=True)
        draw_leg(g, 12, 15, 4, lo[2], is_back=True)
        draw_leg(g, 16, 15, 4, lo[3], is_back=False)

        # Tail streaming straight up behind (connected to right hip!)
        fill(g, 19, 11, 2, 2, 3)
        put(g, 20, 10, 4)
        put(g, 21, 10, 4)
        put(g, 21, 9, 4)
        put(g, 22, 9, 4)
        for s in range(6):
            tx = 22 + (ts if s >= 3 else 0)
            ty = 8 - s
            col = 4 if s < 3 else 5
            put(g, tx, ty, col)
            put(g, tx + 1, ty, col)

        # Body raised off ground (x=1..18, y=3..14)
        fill(g, 1, 3, 18, 12, 1)
        fill(g, 1, 14, 18, 1, 2)

        # Tall windblown ears
        fill(g, 1, 0, 2, 3, 1)
        fill(g, 3, 2, 2, 1, 1)
        fill(g, 17, 0, 2, 3, 1)
        fill(g, 15, 2, 2, 1, 1)

        # Wide eyes looking slightly downward
        fill(g, 4, 8, 2, 3, 6)
        fill(g, 14, 8, 2, 3, 6)

        frames.append(grid_to_pframe(g))
        durs.append(75)

    # ── Landing sequence frames 4..11 ──
    # Tuple: (body_x, body_y, body_w, body_h, ear_h, leg_len, eye_mode, tail_droop, tail_sway, dur_ms)
    # Bottom of canvas is y=23 (ground line at y=22 inclusive).
    # In idle: body (1, 7, 18, 12), ear_h=3 (y=4..6), leg_len=4 (y=19..22).
    land_specs = [
        # 4: Paws touch ground (normal upright)
        (1,  7, 18, 12, 3, 4, "down",   0,  0,  55),
        # 5: Impact crouch - body widens & drops, legs retract to 2 art px!
        (0, 11, 20, 10, 2, 2, "squint", 2,  0,  75),
        # 6: Max cushion squish - lowest point, legs fully retracted to 1 art px!
        (0, 12, 20, 10, 1, 1, "squint", 3,  1,  90),
        # 7: Spring rebound - body springs tall & narrow, legs extend back
        (1,  6, 18, 13, 3, 4, "open",   0,  0,  80),
        # 8: Secondary small cushion dip - legs slightly retract to 3 art px
        (0,  9, 20, 11, 2, 3, "open",   1,  0,  75),
        # 9: Rising settle
        (1,  7, 18, 12, 3, 4, "open",   0,  1,  75),
        # 10: Gentle tail settle
        (1,  7, 18, 12, 3, 4, "open",   0,  0,  75),
        # 11: Exact 01_idle standing pose
        (1,  7, 18, 12, 3, 4, "idle",   0,  0,  80),
    ]

    for bx, by, bw, bh, ear_h, leg_len, eye_mode, t_droop, t_sway, dur in land_specs:
        g = make_grid(aw, ah)
        leg_y = 23 - leg_len
        # Place legs symmetrically under the body
        if bw == 20:
            lx = [1, 5, 13, 17]
        else:
            lx = [2, 6, 12, 16]

        draw_leg(g, lx[0], leg_y, leg_len, 0, is_back=False)
        draw_leg(g, lx[1], leg_y, leg_len, 0, is_back=True)
        draw_leg(g, lx[2], leg_y, leg_len, 0, is_back=True)
        draw_leg(g, lx[3], leg_y, leg_len, 0, is_back=False)

        # Tail attached to right edge of body (connected at hip!)
        draw_up_tail(g, bx + bw, by + bh - 3, t_sway, min(t_droop, 1))

        # Body + belly shadow
        fill(g, bx, by, bw, bh, 1)
        fill(g, bx, by + bh - 1, bw, 1, 2)

        # Ears
        fill(g, bx, by - ear_h, 2, ear_h, 1)
        fill(g, bx + 2, by - 1, 2, 1, 1)
        fill(g, bx + bw - 2, by - ear_h, 2, ear_h, 1)
        fill(g, bx + bw - 4, by - 1, 2, 1, 1)

        # Eyes
        ex_l = bx + 3 if bw == 18 else bx + 4
        ex_r = bx + bw - 5 if bw == 18 else bx + bw - 6
        if eye_mode == "squint":
            fill(g, ex_l, by + bh - 5, 2, 1, 6)
            fill(g, ex_r, by + bh - 5, 2, 1, 6)
        elif eye_mode == "down":
            fill(g, ex_l, by + bh - 7, 2, 3, 6)
            fill(g, ex_r, by + bh - 7, 2, 3, 6)
        else:
            fill(g, ex_l, by + bh - 8, 2, 3, 6)
            fill(g, ex_r, by + bh - 8, 2, 3, 6)

        frames.append(grid_to_pframe(g))
        durs.append(dur)

    return frames, durs


def save_gif(path: Path, frames: list[Image.Image], durs: list[int]) -> None:
    rgba_frames = []
    for pf in frames:
        rgba = pf.convert("RGBA")
        # Force palette index 0 pixels strictly to (0,0,0,0)
        data = pf.tobytes()
        px = rgba.load()
        w, h = rgba.size
        for y in range(h):
            off = y * w
            for x in range(w):
                if data[off + x] == 0:
                    px[x, y] = (0, 0, 0, 0)
        rgba_frames.append(rgba)

    frames[0].save(
        path,
        format="GIF",
        save_all=True,
        append_images=frames[1:],
        duration=durs,
        loop=0,
        transparency=0,
        disposal=2,
        optimize=False,
    )
    print(f"[gen] wrote {path.name}: {path.stat().st_size} B, {len(frames)} frames, size={frames[0].size}")


def render_preview_sheet(out_path: Path, picked: list[Image.Image], falling: list[Image.Image]) -> None:
    def p_to_rgba(pf: Image.Image) -> Image.Image:
        rgba = pf.convert("RGBA")
        raw = pf.tobytes()
        px = rgba.load()
        w, h = rgba.size
        for y in range(h):
            off = y * w
            for x in range(w):
                if raw[off + x] == 0:
                    px[x, y] = (0, 0, 0, 0)
        return rgba

    idle0 = next(ImageSequence.Iterator(Image.open(ASSETS_DIR / "01_idle.gif"))).convert("RGBA")
    sc = 2
    pad = 10
    row1 = [idle0] + [p_to_rgba(f) for f in picked]
    row2 = [p_to_rgba(f) for f in falling]

    w1 = sum(im.width * sc + pad for im in row1) + pad
    w2 = sum(im.width * sc + pad for im in row2) + pad
    h1 = max(im.height * sc for im in row1)
    h2 = max(im.height * sc for im in row2)

    sheet = Image.new("RGBA", (max(w1, w2), h1 + h2 + pad * 3), (225, 229, 236, 255))
    # Draw ground reference line for row 2
    x = pad
    for im in row1:
        up = im.resize((im.width * sc, im.height * sc), Image.Resampling.NEAREST)
        sheet.paste(up, (x, pad + h1 - up.height), up)
        x += up.width + pad

    x = pad
    gy = pad * 2 + h1 + h2
    for idx, im in enumerate(row2):
        up = im.resize((im.width * sc, im.height * sc), Image.Resampling.NEAREST)
        sheet.paste(up, (x, gy - up.height), up)
        # draw red baseline pixel below each frame
        for px in range(x, x + up.width):
            sheet.putpixel((px, gy + 1), (220, 80, 80, 255))
        x += up.width + pad

    out_path.parent.mkdir(parents=True, exist_ok=True)
    sheet.save(out_path)
    print(f"[preview] saved {out_path}")


def main() -> None:
    ASSETS_DIR.mkdir(parents=True, exist_ok=True)
    picked, picked_durs = build_picked_frames()
    falling, falling_durs = build_falling_frames()

    save_gif(ASSETS_DIR / "06_picked.gif", picked, picked_durs)
    save_gif(ASSETS_DIR / "07_falling.gif", falling, falling_durs)

    preview = Path(r"C:\Users\Administrator\.gemini\antigravity\brain\2e1d0f68-5127-4405-828c-d78f6ed4bf09\scratch\pickup_fall_preview.png")
    render_preview_sheet(preview, picked, falling)


if __name__ == "__main__":
    main()
