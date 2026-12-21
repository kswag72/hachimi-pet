#!/usr/bin/env python3
"""
Bake the 5 Hachimi animated WebP sprites into a compact, zero-runtime-dep
C header (src/pet_assets.h) packing palettes, frame tables, and the
deduplicated 1-byte/pixel pool into a single Windows native LZMS-compressed
blob (unpacked once at startup via cabinet.dll, then FreeLibrary).
Also generates assets/tray.ico (16x16 + 32x32) and plugin/assets/logo.png (128x128).
"""

import ctypes
import struct
from pathlib import Path
from PIL import Image, ImageSequence

ROOT = Path(__file__).resolve().parent.parent
ASSETS_DIR = ROOT / "assets"
SRC_DIR = ROOT / "src"
PLUGIN_ASSETS_DIR = ROOT / "plugin" / "assets"

STAGE_W = 132
STAGE_H = 140
ANCHOR_X = 64
ANCHOR_Y = 140
NATIVE_SCALE = 2
NATIVE_W = STAGE_W // NATIVE_SCALE   # 66
NATIVE_H = STAGE_H // NATIVE_SCALE   # 70

COMPRESS_ALGORITHM_LZMS = 5

STATES = [
    ("idle",     "01_idle",     36),
    ("thinking", "02_thinking", 44),
    ("typing",   "03_typing",   64),
    ("happy",    "04_happy",    60),
    ("sleeping", "05_sleeping", 34),
    ("picked",   "06_picked",   36),
    ("falling",  "07_falling",  40),
]

# Stage coords of the pinched scruff tuft in 06_picked.gif (100x104, anchorX=36, art center x=9->36, y=1.5->6)
SCRUFF_STAGE_X = 64
SCRUFF_STAGE_Y = (STAGE_H - 104) + 6  # 42
FALL_AIR_FRAMES = 4


def resolve_asset(stem: str) -> Path:
    for ext in (".gif", ".webp"):
        p = ASSETS_DIR / f"{stem}{ext}"
        if p.exists() and p.stat().st_size > 0:
            return p
    raise FileNotFoundError(f"Missing local sprite asset for '{stem}' (.gif or .webp) in {ASSETS_DIR}")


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

    while len(palette_rgba) < 256:
        palette_rgba.append((0, 0, 0, 0))

    active_count = 1
    for i in range(1, 256):
        if palette_rgba[i][3] > 0:
            active_count = i + 1

    palette_u32 = [premul_bgra(*c) for c in palette_rgba]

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


def cabinet_lzms_compress(data: bytes) -> bytes:
    cab = ctypes.WinDLL("cabinet.dll")
    h_comp = ctypes.c_void_p()
    if not cab.CreateCompressor(COMPRESS_ALGORITHM_LZMS, None, ctypes.byref(h_comp)):
        raise RuntimeError("cabinet.dll CreateCompressor(LZMS) failed")
    try:
        need = ctypes.c_size_t(0)
        cab.Compress(h_comp, data, len(data), None, 0, ctypes.byref(need))
        out_buf = (ctypes.c_ubyte * need.value)()
        out_sz = ctypes.c_size_t(0)
        if not cab.Compress(h_comp, data, len(data), out_buf, need.value, ctypes.byref(out_sz)):
            raise RuntimeError("cabinet.dll Compress(LZMS) failed")
        comp = bytes(out_buf[: out_sz.value])
    finally:
        cab.CloseCompressor(h_comp)

    # Round-trip verify with Decompress
    h_dec = ctypes.c_void_p()
    if not cab.CreateDecompressor(COMPRESS_ALGORITHM_LZMS, None, ctypes.byref(h_dec)):
        raise RuntimeError("cabinet.dll CreateDecompressor(LZMS) failed")
    try:
        dec_buf = (ctypes.c_ubyte * len(data))()
        dec_sz = ctypes.c_size_t(0)
        if not cab.Decompress(h_dec, comp, len(comp), dec_buf, len(data), ctypes.byref(dec_sz)):
            raise RuntimeError("cabinet.dll Decompress(LZMS) failed")
        assert bytes(dec_buf[: dec_sz.value]) == data, "LZMS round-trip verification failed!"
    finally:
        cab.CloseDecompressor(h_dec)
    return comp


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
    ico_path = ASSETS_DIR / "tray.ico"
    img32 = make_square_icon(idle_frame0_half, 32, 0.04)
    img16 = make_square_icon(idle_frame0_half, 16, 0.0)
    img32.save(ico_path, format="ICO", sizes=[(16, 16), (32, 32)], append_images=[img16])
    print(f"[icon] wrote {ico_path} ({ico_path.stat().st_size} bytes)")

    PLUGIN_ASSETS_DIR.mkdir(parents=True, exist_ok=True)
    logo_path = PLUGIN_ASSETS_DIR / "logo.png"
    logo = make_square_icon(idle_frame0_half, 128, 0.10)
    logo.save(logo_path, format="PNG")
    print(f"[logo] wrote {logo_path} ({logo_path.stat().st_size} bytes)")


def main() -> None:
    SRC_DIR.mkdir(parents=True, exist_ok=True)

    palettes: list[list[int]] = []
    flat_frames: list[tuple[int, int, int, int, int, int]] = []
    frame_starts: list[int] = []
    frame_counts: list[int] = []
    raw_pool = bytearray()
    dedup_map: dict[tuple[int, int, int, bytes], int] = {}
    idle_frame0_half: Image.Image | None = None

    dedup_hits = 0

    for state_idx, (name, stem, anchor_x) in enumerate(STATES):
        path = resolve_asset(stem)
        fname = path.name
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

        frame_starts.append(len(flat_frames))
        for half, dur in zip(half_frames, durations):
            bbox = half.getbbox()
            if not bbox:
                flat_frames.append((0, 0, 0, 0, 0, dur))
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
            flat_frames.append((offset, cx, cy, cw, ch, dur))

        count = len(flat_frames) - frame_starts[-1]
        frame_counts.append(count)
        print(
            f"[bake] {name:8s}: orig={orig_w:3d}x{orig_h:3d} anchor_x={anchor_x:2d} "
            f"dx={dx_native:2d} dy={dy_native:2d} frames={count:2d}"
        )

    assert idle_frame0_half is not None
    write_icons(idle_frame0_half)

    # Pack single aligned blob: [palettes][frames][pixels]
    pal_bytes = bytearray()
    for pal in palettes:
        for v in pal:
            pal_bytes.extend(struct.pack("<I", v))

    frm_bytes = bytearray()
    for off, cx, cy, cw, ch, dur in flat_frames:
        # Matches C struct PetFrame (12 bytes): uint32_t + 4*uint8_t + uint16_t + 2 bytes pad
        frm_bytes.extend(struct.pack("<IBBBBH2x", off, cx, cy, cw, ch, dur))

    pal_off = 0
    frm_off = len(pal_bytes)
    px_off = frm_off + len(frm_bytes)
    raw_blob = bytes(pal_bytes) + bytes(frm_bytes) + bytes(raw_pool)

    comp_blob = cabinet_lzms_compress(raw_blob)
    print(
        f"[bake] total_frames={len(flat_frames)} dedup_hits={dedup_hits} "
        f"palettes={len(pal_bytes)}B frames={len(frm_bytes)}B pixels={len(raw_pool)}B "
        f"raw_blob={len(raw_blob)}B -> lzms={len(comp_blob)}B "
        f"({100.0 * len(comp_blob) / max(1, len(raw_blob)):.1f}%)"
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
    lines.append(f"#define PET_TOTAL_FRAMES     {len(flat_frames)}u")
    lines.append(f"#define PET_COMPRESS_ALGO    {COMPRESS_ALGORITHM_LZMS}u /* COMPRESS_ALGORITHM_LZMS */")
    lines.append(f"#define PET_SCRUFF_STAGE_X   {SCRUFF_STAGE_X}")
    lines.append(f"#define PET_SCRUFF_STAGE_Y   {SCRUFF_STAGE_Y}")
    lines.append(f"#define PET_FALL_AIR_FRAMES  {FALL_AIR_FRAMES}u")
    lines.append(f"#define PET_PALETTES_OFFSET  {pal_off}u")
    lines.append(f"#define PET_FRAMES_OFFSET    {frm_off}u")
    lines.append(f"#define PET_PIXELS_OFFSET    {px_off}u")
    lines.append(f"#define PET_BLOB_RAW_SIZE    {len(raw_blob)}u")
    lines.append(f"#define PET_BLOB_COMP_SIZE   {len(comp_blob)}u")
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
    lines.append("    uint16_t _pad;")
    lines.append("} PetFrame;")
    lines.append("")
    lines.append(f"static const uint16_t g_pet_frame_starts[{len(STATES)}] = {{ " + ", ".join(str(x) for x in frame_starts) + " };")
    lines.append(f"static const uint16_t g_pet_frame_counts[{len(STATES)}] = {{ " + ", ".join(str(x) for x in frame_counts) + " };")
    lines.append("")
    lines.append(f"static const uint8_t g_pet_blob_comp[{len(comp_blob)}] = {{")
    for i in range(0, len(comp_blob), 16):
        chunk = ", ".join(f"0x{b:02X}" for b in comp_blob[i : i + 16])
        lines.append(f"    {chunk},")
    lines.append("};")
    lines.append("")

    out_path.write_text("\n".join(lines), encoding="utf-8")
    print(f"[bake] wrote {out_path} ({out_path.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
