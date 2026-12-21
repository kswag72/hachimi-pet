#!/usr/bin/env python3
"""
Bake the 5 Hachimi animated WebP sprites into a compact, zero-runtime-dep
C header (src/pet_assets.h) with per-state 256-entry premultiplied BGRA
palettes, cropped bounding boxes, deduplicated 1-byte/pixel frame pool,
and byte-aligned LZSS compression (self-verified).
Also generates assets/tray.ico (16x16 + 32x32) and plugin/assets/logo.png (128x128).
"""

import io
import os
import struct
import sys
import urllib.request
from pathlib import Path
from PIL import Image, ImageSequence

ROOT = Path(__file__).resolve().parent.parent
ASSETS_DIR = ROOT / "assets"
SRC_DIR = ROOT / "src"
PLUGIN_ASSETS_DIR = ROOT / "plugin" / "assets"

RAW_BASE = "https://raw.githubusercontent.com/Miaoshroom/hachimi-cats/main"

STAGE_W = 132
STAGE_H = 140
ANCHOR_X = 64
ANCHOR_Y = 140
NATIVE_SCALE = 2
NATIVE_W = STAGE_W // NATIVE_SCALE   # 66
NATIVE_H = STAGE_H // NATIVE_SCALE   # 70

STATES = [
    ("idle",     "01_idle.webp",     36),
    ("thinking", "02_thinking.webp", 44),
    ("typing",   "03_typing.webp",   64),
    ("happy",    "04_happy.webp",    60),
    ("sleeping", "05_sleeping.webp", 34),
]


def ensure_assets() -> None:
    ASSETS_DIR.mkdir(parents=True, exist_ok=True)
    for _name, fname, _ax in STATES:
        path = ASSETS_DIR / fname
        if not path.exists() or path.stat().st_size == 0:
            url = f"{RAW_BASE}/{fname}"
            print(f"[download] {url} -> {path}")
            req = urllib.request.Request(url, headers={"User-Agent": "hachimi-deskpet-builder"})
            with urllib.request.urlopen(req, timeout=30) as resp:
                path.write_bytes(resp.read())


def is_exact_2x2(rgba: Image.Image) -> bool:
    w, h = rgba.size
    if (w & 1) or (h & 1):
        return False
    px = rgba.load()
    for y in range(0, h, 2):
        for x in range(0, w, 2):
            c = px[x, y]
            if px[x + 1, y] != c or px[x, y + 1] != c or px[x + 1, y + 1] != c:
                return False
    return True


def premul_bgra(r: int, g: int, b: int, a: int) -> int:
    if a == 0:
        return 0
    if a == 255:
        return (255 << 24) | (r << 16) | (g << 8) | b
    pr = (r * a + 127) // 255
    pg = (g * a + 127) // 255
    pb = (b * a + 127) // 255
    return (a << 24) | (pr << 16) | (pg << 8) | pb


def build_state_palette(frames_rgba: list[Image.Image]) -> tuple[list[int], dict[tuple[int, int, int, int], int]]:
    # Collect all non-transparent pixels to build palette[1..N], palette[0] = transparent.
    opaque_pixels: list[tuple[int, int, int, int]] = []
    unique_opaque: dict[tuple[int, int, int, int], None] = {}
    for fr in frames_rgba:
        data = fr.get_flattened_data() if hasattr(fr, "get_flattened_data") else list(fr.getdata())
        for px in data:
            if px[3] > 0:
                opaque_pixels.append(px)
                unique_opaque[px] = None

    palette_rgba: list[tuple[int, int, int, int]] = [(0, 0, 0, 0)]
    if len(unique_opaque) <= 255:
        palette_rgba.extend(unique_opaque.keys())
    else:
        # Pack opaque pixels into a strip image for Pillow FASTOCTREE quantization
        n = len(opaque_pixels)
        sw = 256
        sh = (n + sw - 1) // sw
        strip = Image.new("RGBA", (sw, sh), (0, 0, 0, 0))
        padded = opaque_pixels + [opaque_pixels[0]] * (sw * sh - n)
        strip.putdata(padded)
        q = strip.quantize(colors=255, method=Image.Quantize.FASTOCTREE, dither=Image.Dither.NONE)
        raw_pal = q.getpalette("RGBA")
        used = sorted({b for b in q.tobytes()})
        for idx in used:
            if len(palette_rgba) >= 256:
                break
            r, g, b, a = raw_pal[idx * 4 : idx * 4 + 4]
            if a == 0:
                continue
            palette_rgba.append((r, g, b, a))

    # Pad palette to 256 entries
    while len(palette_rgba) < 256:
        palette_rgba.append((0, 0, 0, 0))

    active_count = 1
    for i in range(1, 256):
        if palette_rgba[i][3] > 0:
            active_count = i + 1

    palette_u32 = [premul_bgra(*c) for c in palette_rgba]

    # Map every unique opaque pixel to its nearest palette entry in 1..active_count-1
    lut: dict[tuple[int, int, int, int], int] = {}
    pal_entries = palette_rgba[1:active_count]
    for c in unique_opaque.keys():
        r, g, b, a = c
        best_idx = 1
        best_dist = 1 << 30
        for i, pr in enumerate(pal_entries, start=1):
            dr = r - pr[0]
            dg = g - pr[1]
            db = b - pr[2]
            da = a - pr[3]
            d = dr * dr + dg * dg + db * db + da * da
            if d < best_dist:
                best_dist = d
                best_idx = i
                if d == 0:
                    break
        lut[c] = best_idx

    return palette_u32, lut


def lzss_compress(data: bytes) -> bytes:
    """
    Byte-aligned LZSS:
      Block = 1 flag byte + 8 tokens (LSB-first).
      bit 0: 1 literal byte
      bit 1: uint16_t LE token = ((dist - 1) << 4) | (len - 3)
             dist in [1..4096], len in [3..18]
    """
    n = len(data)
    out = bytearray()
    window = 4096
    min_len = 3
    max_len = 18

    # Hash-chain index on 3-byte sequences
    head: dict[bytes, list[int]] = {}
    pos = 0
    while pos < n:
        flag_pos = len(out)
        out.append(0)
        flags = 0
        for bit in range(8):
            if pos >= n:
                break
            best_len = 0
            best_dist = 0
            if pos + min_len <= n:
                key = data[pos : pos + 3]
                cands = head.get(key)
                if cands:
                    limit = max(0, pos - window)
                    # Check most recent up to 48 candidates
                    checked = 0
                    for idx in range(len(cands) - 1, -1, -1):
                        cand = cands[idx]
                        if cand < limit:
                            break
                        ml = 0
                        max_m = min(max_len, n - pos)
                        while ml < max_m and data[cand + ml] == data[pos + ml]:
                            ml += 1
                        if ml > best_len:
                            best_len = ml
                            best_dist = pos - cand
                            if best_len == max_len:
                                break
                        checked += 1
                        if checked >= 48:
                            break

            if best_len >= min_len:
                flags |= 1 << bit
                tok = ((best_dist - 1) << 4) | (best_len - 3)
                out.append(tok & 0xFF)
                out.append((tok >> 8) & 0xFF)
                for k in range(best_len):
                    p = pos + k
                    if p + 3 <= n:
                        hk = data[p : p + 3]
                        lst = head.setdefault(hk, [])
                        lst.append(p)
                        if len(lst) > 96:
                            del lst[:32]
                pos += best_len
            else:
                out.append(data[pos])
                if pos + 3 <= n:
                    hk = data[pos : pos + 3]
                    lst = head.setdefault(hk, [])
                    lst.append(pos)
                    if len(lst) > 96:
                        del lst[:32]
                pos += 1
        out[flag_pos] = flags
    return bytes(out)


def lzss_decompress(comp: bytes, raw_size: int) -> bytes:
    out = bytearray()
    i = 0
    n = len(comp)
    while len(out) < raw_size and i < n:
        flags = comp[i]
        i += 1
        for bit in range(8):
            if len(out) >= raw_size:
                break
            if flags & (1 << bit):
                tok = comp[i] | (comp[i + 1] << 8)
                i += 2
                dist = (tok >> 4) + 1
                length = (tok & 0x0F) + 3
                start = len(out) - dist
                for k in range(length):
                    out.append(out[start + k])
            else:
                out.append(comp[i])
                i += 1
    return bytes(out)


def make_square_icon(img: Image.Image, size: int, margin_frac: float = 0.0) -> Image.Image:
    bbox = img.getbbox()
    cropped = img.crop(bbox) if bbox else img
    cw, ch = cropped.size
    inner = max(1, int(round(size * (1.0 - 2.0 * margin_frac))))
    scale = min(inner / cw, inner / ch)
    nw = max(1, int(round(cw * scale)))
    nh = max(1, int(round(ch * scale)))
    resized = cropped.resize((nw, nh), Image.Resampling.NEAREST)
    canvas = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    canvas.paste(resized, ((size - nw) // 2, (size - nh) // 2), resized)
    return canvas


def write_icons(idle_frame0_half: Image.Image) -> None:
    # Multi-size tray ICO (16x16 + 32x32)
    ico_path = ASSETS_DIR / "tray.ico"
    img32 = make_square_icon(idle_frame0_half, 32, 0.04)
    img16 = make_square_icon(idle_frame0_half, 16, 0.0)
    img32.save(ico_path, format="ICO", sizes=[(16, 16), (32, 32)], append_images=[img16])
    print(f"[icon] wrote {ico_path} ({ico_path.stat().st_size} bytes)")

    # Plugin logo PNG (128x128 with ~10% transparent margin)
    PLUGIN_ASSETS_DIR.mkdir(parents=True, exist_ok=True)
    logo_path = PLUGIN_ASSETS_DIR / "logo.png"
    logo = make_square_icon(idle_frame0_half, 128, 0.10)
    logo.save(logo_path, format="PNG")
    print(f"[logo] wrote {logo_path} ({logo_path.stat().st_size} bytes)")


def main() -> None:
    ensure_assets()
    SRC_DIR.mkdir(parents=True, exist_ok=True)

    palettes: list[list[int]] = []
    all_state_frames: list[list[tuple[int, int, int, int, int, int]]] = []
    raw_pool = bytearray()
    dedup_map: dict[tuple[int, int, int, bytes], int] = {}
    idle_frame0_half: Image.Image | None = None

    total_frames = 0
    dedup_hits = 0

    for state_idx, (name, fname, anchor_x) in enumerate(STATES):
        path = ASSETS_DIR / fname
        im = Image.open(path)
        orig_w, orig_h = im.size
        if (anchor_x & 1) or (orig_h & 1):
            raise ValueError(f"{fname}: odd anchor_x={anchor_x} or orig_h={orig_h}")

        half_frames: list[Image.Image] = []
        durations: list[int] = []
        for fr in ImageSequence.Iterator(im):
            rgba = fr.convert("RGBA")
            if not is_exact_2x2(rgba):
                raise ValueError(f"{fname}: frame {len(half_frames)} is not an exact 2x2 grid!")
            half = rgba.resize((rgba.width // 2, rgba.height // 2), Image.Resampling.NEAREST)
            half_frames.append(half)
            dur = int(fr.info.get("duration", 80) or 80)
            durations.append(max(20, dur))

        if state_idx == 0:
            idle_frame0_half = half_frames[0]

        pal_u32, lut = build_state_palette(half_frames)
        palettes.append(pal_u32)

        dx_native = (ANCHOR_X - anchor_x) // NATIVE_SCALE
        dy_native = (STAGE_H - orig_h) // NATIVE_SCALE

        state_frames: list[tuple[int, int, int, int, int, int]] = []
        for half, dur in zip(half_frames, durations):
            total_frames += 1
            bbox = half.getbbox()
            if not bbox:
                state_frames.append((0, 0, 0, 0, 0, dur))
                continue
            bx0, by0, bx1, by1 = bbox
            crop = half.crop(bbox)
            cw, ch = crop.size
            cx = dx_native + bx0
            cy = dy_native + by0
            if cx < 0 or cy < 0 or cx + cw > NATIVE_W or cy + ch > NATIVE_H:
                raise ValueError(
                    f"{fname}: frame out of stage bounds ({cx},{cy},{cx+cw},{cy+ch}) vs ({NATIVE_W},{NATIVE_H})"
                )
            data = crop.get_flattened_data() if hasattr(crop, "get_flattened_data") else list(crop.getdata())
            buf = bytes(0 if px[3] == 0 else lut[px] for px in data)
            key = (state_idx, cw, ch, buf)
            if key in dedup_map:
                offset = dedup_map[key]
                dedup_hits += 1
            else:
                offset = len(raw_pool)
                dedup_map[key] = offset
                raw_pool.extend(buf)
            state_frames.append((offset, cx, cy, cw, ch, dur))

        all_state_frames.append(state_frames)
        print(
            f"[bake] {name:8s}: orig={orig_w:3d}x{orig_h:3d} anchor_x={anchor_x:2d} "
            f"dx={dx_native:2d} dy={dy_native:2d} frames={len(state_frames):2d}"
        )

    assert idle_frame0_half is not None
    write_icons(idle_frame0_half)

    raw_bytes = bytes(raw_pool)
    comp_bytes = lzss_compress(raw_bytes)
    verify = lzss_decompress(comp_bytes, len(raw_bytes))
    assert verify == raw_bytes, "LZSS round-trip verification failed!"

    print(
        f"[bake] total_frames={total_frames} dedup_hits={dedup_hits} "
        f"raw_pool={len(raw_bytes)} bytes, lzss_comp={len(comp_bytes)} bytes "
        f"({100.0 * len(comp_bytes) / max(1, len(raw_bytes)):.1f}%)"
    )

    out_path = SRC_DIR / "pet_assets.h"
    lines: list[str] = []
    lines.append("/* Auto-generated by tools/bake_assets.py - do not edit manually. */")
    lines.append("#pragma once")
    lines.append("#include <stdint.h>")
    lines.append("")
    lines.append(f"#define PET_STAGE_W          {STAGE_W}")
    lines.append(f"#define PET_STAGE_H          {STAGE_H}")
    lines.append(f"#define PET_ANCHOR_X         {ANCHOR_X}")
    lines.append(f"#define PET_ANCHOR_Y         {ANCHOR_Y}")
    lines.append(f"#define PET_NATIVE_SCALE     {NATIVE_SCALE}")
    lines.append(f"#define PET_NATIVE_W         {NATIVE_W}")
    lines.append(f"#define PET_NATIVE_H         {NATIVE_H}")
    lines.append(f"#define PET_PIXELS_RAW_SIZE  {len(raw_bytes)}u")
    lines.append(f"#define PET_PIXELS_COMP_SIZE {len(comp_bytes)}u")
    lines.append("")
    lines.append("typedef enum PetAnimState {")
    for idx, (name, _fn, _ax) in enumerate(STATES):
        lines.append(f"    PET_STATE_{name.upper()} = {idx},")
    lines.append(f"    PET_STATE_COUNT = {len(STATES)}")
    lines.append("} PetAnimState;")
    lines.append("")
    lines.append("typedef struct PetFrame {")
    lines.append("    uint32_t pixel_offset;")
    lines.append("    uint8_t  crop_x;")
    lines.append("    uint8_t  crop_y;")
    lines.append("    uint8_t  crop_w;")
    lines.append("    uint8_t  crop_h;")
    lines.append("    uint16_t delay_ms;")
    lines.append("} PetFrame;")
    lines.append("")
    lines.append("typedef struct PetAnim {")
    lines.append("    const PetFrame *frames;")
    lines.append("    uint16_t        frame_count;")
    lines.append("    const uint32_t *palette;")
    lines.append("} PetAnim;")
    lines.append("")

    # Palettes
    lines.append(f"static const uint32_t g_pet_palettes[{len(STATES)}][256] = {{")
    for state_idx, (name, _fn, _ax) in enumerate(STATES):
        lines.append(f"    /* {name} */ {{")
        pal = palettes[state_idx]
        for i in range(0, 256, 8):
            chunk = ", ".join(f"0x{v:08X}u" for v in pal[i : i + 8])
            lines.append(f"        {chunk},")
        lines.append("    },")
    lines.append("};")
    lines.append("")

    # Frames
    for state_idx, (name, _fn, _ax) in enumerate(STATES):
        frames = all_state_frames[state_idx]
        lines.append(f"static const PetFrame g_pet_frames_{state_idx}[{len(frames)}] = {{ /* {name} */")
        for off, cx, cy, cw, ch, dur in frames:
            lines.append(f"    {{ {off:6d}u, {cx:2d}, {cy:2d}, {cw:2d}, {ch:2d}, {dur:3d} }},")
        lines.append("};")
        lines.append("")

    # Anim table
    lines.append(f"static const PetAnim g_pet_anims[{len(STATES)}] = {{")
    for state_idx, (name, _fn, _ax) in enumerate(STATES):
        frames = all_state_frames[state_idx]
        lines.append(
            f"    {{ g_pet_frames_{state_idx}, {len(frames)}, g_pet_palettes[{state_idx}] }}, /* {name} */"
        )
    lines.append("};")
    lines.append("")

    # Compressed pixel pool
    lines.append(f"static const uint8_t g_pet_pixels_comp[{len(comp_bytes)}] = {{")
    for i in range(0, len(comp_bytes), 16):
        chunk = ", ".join(f"0x{b:02X}" for b in comp_bytes[i : i + 16])
        lines.append(f"    {chunk},")
    lines.append("};")
    lines.append("")

    out_path.write_text("\n".join(lines), encoding="utf-8")
    print(f"[bake] wrote {out_path} ({out_path.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
