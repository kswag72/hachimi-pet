/*
 * Pure-C offline asset baker for hachimi-deskpet-win (zero Python / Pillow).
 * Decodes assets/01_idle.gif .. 07_falling.gif via built-in GIF89a + LZW decoder,
 * validates exact 2x2 pixel blocks, packs palettes + frame table + deduplicated
 * 1-byte/pixel pool into a Windows native LZMS blob (cabinet.dll) with round-trip
 * verification, writes src/pet_assets.h, and generates assets/tray.ico (16+32).
 */

#include <windows.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STAGE_W                 132
#define STAGE_H                 140
#define ANCHOR_X                64
#define ANCHOR_Y                140
#define NATIVE_SCALE            2
#define NATIVE_W                (STAGE_W / NATIVE_SCALE) /* 66 */
#define NATIVE_H                (STAGE_H / NATIVE_SCALE) /* 70 */
#define COMPRESS_ALGORITHM_LZMS 5u
#define SCRUFF_STAGE_X          64
#define SCRUFF_STAGE_Y          ((STAGE_H - 108) + 4) /* 36 */
#define FALL_AIR_FRAMES         4u
#define NUM_STATES              7

typedef struct StateSpec {
    const char *name;
    const char *stem;
    int         anchor_x;
} StateSpec;

static const StateSpec g_states[NUM_STATES] = {
    { "idle",     "01_idle",     36 },
    { "thinking", "02_thinking", 44 },
    { "typing",   "03_typing",   64 },
    { "happy",    "04_happy",    60 },
    { "sleeping", "05_sleeping", 34 },
    { "picked",   "06_picked",   42 },
    { "falling",  "07_falling",  40 },
};

typedef struct RgbaFrame {
    int      w, h;
    int      delay_ms;
    uint8_t *rgba; /* w * h * 4 */
} RgbaFrame;

typedef struct GifAnim {
    int        w, h;
    int        count;
    int        cap;
    RgbaFrame *frames;
} GifAnim;

typedef struct PackedFrame {
    uint32_t pixel_offset;
    uint8_t  crop_x, crop_y, crop_w, crop_h;
    uint16_t delay_ms;
    uint16_t _pad;
} PackedFrame;

typedef struct DedupEntry {
    int      state_idx;
    int      cw, ch;
    uint32_t offset;
    uint32_t hash;
    uint8_t *pixels;
} DedupEntry;

static void Die(const char *msg) {
    fprintf(stderr, "ERROR: %s\n", msg);
    exit(1);
}

static uint16_t ReadU16LE(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint8_t *ReadWholeFile(const char *path, size_t *out_len) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    if (sz <= 0) { fclose(fp); return NULL; }
    fseek(fp, 0, SEEK_SET);
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) { fclose(fp); return NULL; }
    size_t got = fread(buf, 1, (size_t)sz, fp);
    fclose(fp);
    if (got != (size_t)sz) { free(buf); return NULL; }
    *out_len = got;
    return buf;
}

static uint32_t PremulBgra(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (a == 0) return 0u;
    if (a == 255) return (255u << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    uint32_t pr = ((uint32_t)r * a + 127u) / 255u;
    uint32_t pg = ((uint32_t)g * a + 127u) / 255u;
    uint32_t pb = ((uint32_t)b * a + 127u) / 255u;
    return ((uint32_t)a << 24) | (pr << 16) | (pg << 8) | pb;
}

static uint32_t HashBytes(const uint8_t *data, size_t len) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; ++i) {
        h ^= data[i];
        h *= 16777619u;
    }
    return h;
}

/* ============================================================================
 * Minimal GIF89a + Variable-Width LZW Decoder
 * ============================================================================ */

static bool LzwDecode(const uint8_t *src, size_t src_len, int min_code_size,
                      uint8_t *out, size_t out_len) {
    if (min_code_size < 2 || min_code_size > 11) return false;
    int clear_code = 1 << min_code_size;
    int eoi_code   = clear_code + 1;
    int code_size  = min_code_size + 1;
    int next_code  = eoi_code + 1;

    static int16_t prefix[4096];
    static uint8_t suffix[4096];
    static uint8_t stack[4096];

    for (int i = 0; i < clear_code; ++i) {
        prefix[i] = -1;
        suffix[i] = (uint8_t)i;
    }

    size_t bit_pos = 0;
    size_t max_bits = src_len * 8;
    size_t out_pos = 0;
    int prev_code = -1;
    uint8_t first_char = 0;

    while (bit_pos + (size_t)code_size <= max_bits) {
        uint32_t code = 0;
        for (int b = 0; b < code_size; ++b) {
            size_t bp = bit_pos + (size_t)b;
            code |= (uint32_t)((src[bp >> 3] >> (bp & 7)) & 1u) << b;
        }
        bit_pos += (size_t)code_size;

        if ((int)code == clear_code) {
            code_size = min_code_size + 1;
            next_code = eoi_code + 1;
            prev_code = -1;
            continue;
        }
        if ((int)code == eoi_code) break;

        int cur = (int)code;
        int top = 0;
        if (prev_code < 0) {
            if (cur >= next_code) return false;
            stack[top++] = suffix[cur];
            first_char = suffix[cur];
        } else {
            if (cur < next_code) {
                int k = cur;
                while (k >= 0 && top < 4096) {
                    stack[top++] = suffix[k];
                    k = prefix[k];
                }
                first_char = stack[top - 1];
            } else if (cur == next_code) {
                stack[top++] = first_char;
                int k = prev_code;
                while (k >= 0 && top < 4096) {
                    stack[top++] = suffix[k];
                    k = prefix[k];
                }
                first_char = stack[top - 1];
            } else {
                return false;
            }
            if (next_code < 4096) {
                prefix[next_code] = (int16_t)prev_code;
                suffix[next_code] = first_char;
                next_code++;
                if (next_code == (1 << code_size) && code_size < 12) code_size++;
            }
        }

        while (top > 0) {
            if (out_pos >= out_len) return true;
            out[out_pos++] = stack[--top];
        }
        prev_code = cur;
    }
    return true;
}

static bool DecodeGif(const char *path, GifAnim *anim) {
    memset(anim, 0, sizeof(*anim));
    size_t len = 0;
    uint8_t *data = ReadWholeFile(path, &len);
    if (!data || len < 13) { free(data); return false; }
    if (memcmp(data, "GIF87a", 6) != 0 && memcmp(data, "GIF89a", 6) != 0) { free(data); return false; }

    int gw = ReadU16LE(data + 6);
    int gh = ReadU16LE(data + 8);
    uint8_t packed = data[10];
    size_t pos = 13;

    uint8_t gct[256 * 3];
    int gct_size = 0;
    if (packed & 0x80u) {
        gct_size = 1 << ((packed & 0x07u) + 1);
        if (pos + (size_t)gct_size * 3 > len) { free(data); return false; }
        memcpy(gct, data + pos, (size_t)gct_size * 3);
        pos += (size_t)gct_size * 3;
    }

    size_t canvas_sz = (size_t)gw * (size_t)gh * 4;
    uint8_t *canvas = (uint8_t *)calloc(1, canvas_sz);
    uint8_t *prev_canvas = (uint8_t *)calloc(1, canvas_sz);
    if (!canvas || !prev_canvas) { free(canvas); free(prev_canvas); free(data); return false; }

    anim->w = gw;
    anim->h = gh;

    int disposal = 0;
    bool has_trans = false;
    int trans_idx = 0;
    int delay_ms = 80;

    while (pos < len) {
        uint8_t intro = data[pos++];
        if (intro == 0x3Bu) break; /* trailer */
        if (intro == 0x21u) { /* extension */
            if (pos >= len) break;
            uint8_t label = data[pos++];
            if (label == 0xF9u && pos + 5 < len) {
                uint8_t bsz = data[pos++];
                if (bsz >= 4 && pos + bsz <= len) {
                    uint8_t gp = data[pos];
                    disposal  = (gp >> 2) & 0x07;
                    has_trans = (gp & 0x01u) != 0;
                    int dcs   = ReadU16LE(data + pos + 1);
                    delay_ms  = dcs > 0 ? dcs * 10 : 80;
                    if (delay_ms < 20) delay_ms = 20;
                    trans_idx = data[pos + 3];
                }
                pos += bsz;
                while (pos < len && data[pos] != 0) pos += 1 + data[pos];
                if (pos < len) pos++;
            } else {
                while (pos < len && data[pos] != 0) pos += 1 + data[pos];
                if (pos < len) pos++;
            }
            continue;
        }
        if (intro != 0x2Cu) break;
        if (pos + 9 > len) break;

        int left = ReadU16LE(data + pos);
        int top  = ReadU16LE(data + pos + 2);
        int iw   = ReadU16LE(data + pos + 4);
        int ih   = ReadU16LE(data + pos + 6);
        uint8_t ip = data[pos + 8];
        pos += 9;

        const uint8_t *ct = gct;
        int ct_size = gct_size;
        uint8_t lct[256 * 3];
        if (ip & 0x80u) {
            ct_size = 1 << ((ip & 0x07u) + 1);
            if (pos + (size_t)ct_size * 3 > len) break;
            memcpy(lct, data + pos, (size_t)ct_size * 3);
            ct = lct;
            pos += (size_t)ct_size * 3;
        }
        bool interlaced = (ip & 0x40u) != 0;
        if (pos >= len) break;
        int min_code = data[pos++];

        /* Concatenate sub-blocks */
        size_t sub_cap = 4096, sub_len = 0;
        uint8_t *sub = (uint8_t *)malloc(sub_cap);
        if (!sub) break;
        while (pos < len) {
            uint8_t n = data[pos++];
            if (n == 0) break;
            if (pos + n > len) { n = (uint8_t)(len - pos); }
            if (sub_len + n > sub_cap) {
                while (sub_len + n > sub_cap) sub_cap *= 2;
                sub = (uint8_t *)realloc(sub, sub_cap);
                if (!sub) break;
            }
            memcpy(sub + sub_len, data + pos, n);
            sub_len += n;
            pos += n;
        }

        size_t idx_count = (size_t)iw * (size_t)ih;
        uint8_t *idx_buf = (uint8_t *)calloc(1, idx_count);
        if (!sub || !idx_buf || !LzwDecode(sub, sub_len, min_code, idx_buf, idx_count)) {
            free(sub); free(idx_buf);
            free(canvas); free(prev_canvas); free(data);
            return false;
        }
        free(sub);

        if (disposal == 3) memcpy(prev_canvas, canvas, canvas_sz);

        static const int i_start[4] = { 0, 4, 2, 1 };
        static const int i_step[4]  = { 8, 8, 4, 2 };
        size_t src_row = 0;
        if (interlaced) {
            for (int pass = 0; pass < 4; ++pass) {
                for (int y = i_start[pass]; y < ih; y += i_step[pass], ++src_row) {
                    int cy = top + y;
                    if (cy < 0 || cy >= gh) continue;
                    for (int x = 0; x < iw; ++x) {
                        int cx = left + x;
                        if (cx < 0 || cx >= gw) continue;
                        uint8_t ci = idx_buf[src_row * (size_t)iw + (size_t)x];
                        if (has_trans && ci == trans_idx) continue;
                        if (ci >= ct_size) continue;
                        uint8_t *dst = canvas + ((size_t)cy * (size_t)gw + (size_t)cx) * 4;
                        dst[0] = ct[ci * 3 + 0];
                        dst[1] = ct[ci * 3 + 1];
                        dst[2] = ct[ci * 3 + 2];
                        dst[3] = 255;
                    }
                }
            }
        } else {
            for (int y = 0; y < ih; ++y) {
                int cy = top + y;
                if (cy < 0 || cy >= gh) continue;
                for (int x = 0; x < iw; ++x) {
                    int cx = left + x;
                    if (cx < 0 || cx >= gw) continue;
                    uint8_t ci = idx_buf[(size_t)y * (size_t)iw + (size_t)x];
                    if (has_trans && ci == trans_idx) continue;
                    if (ci >= ct_size) continue;
                    uint8_t *dst = canvas + ((size_t)cy * (size_t)gw + (size_t)cx) * 4;
                    dst[0] = ct[ci * 3 + 0];
                    dst[1] = ct[ci * 3 + 1];
                    dst[2] = ct[ci * 3 + 2];
                    dst[3] = 255;
                }
            }
        }
        free(idx_buf);

        if (anim->count == anim->cap) {
            anim->cap = anim->cap ? anim->cap * 2 : 32;
            anim->frames = (RgbaFrame *)realloc(anim->frames, (size_t)anim->cap * sizeof(RgbaFrame));
        }
        RgbaFrame *rf = &anim->frames[anim->count++];
        rf->w = gw;
        rf->h = gh;
        rf->delay_ms = delay_ms;
        rf->rgba = (uint8_t *)malloc(canvas_sz);
        memcpy(rf->rgba, canvas, canvas_sz);

        /* Apply disposal for next frame */
        if (disposal == 2) {
            for (int y = 0; y < ih; ++y) {
                int cy = top + y;
                if (cy < 0 || cy >= gh) continue;
                for (int x = 0; x < iw; ++x) {
                    int cx = left + x;
                    if (cx < 0 || cx >= gw) continue;
                    uint8_t *dst = canvas + ((size_t)cy * (size_t)gw + (size_t)cx) * 4;
                    dst[0] = dst[1] = dst[2] = dst[3] = 0;
                }
            }
        } else if (disposal == 3) {
            memcpy(canvas, prev_canvas, canvas_sz);
        }

        disposal = 0;
        has_trans = false;
        delay_ms = 80;
    }

    free(canvas);
    free(prev_canvas);
    free(data);
    return anim->count > 0;
}

static bool IsExact2x2(const RgbaFrame *fr) {
    if ((fr->w & 1) || (fr->h & 1)) return false;
    for (int y = 0; y < fr->h; y += 2) {
        for (int x = 0; x < fr->w; x += 2) {
            const uint8_t *c00 = fr->rgba + ((size_t)y * fr->w + x) * 4;
            const uint8_t *c10 = c00 + 4;
            const uint8_t *c01 = c00 + (size_t)fr->w * 4;
            const uint8_t *c11 = c01 + 4;
            if (memcmp(c00, c10, 4) != 0 || memcmp(c00, c01, 4) != 0 || memcmp(c00, c11, 4) != 0)
                return false;
        }
    }
    return true;
}

/* ============================================================================
 * Icon Writer (assets/tray.ico: 16x16 + 32x32 32-bit BGRA DIBs)
 * ============================================================================ */

static void BuildSquareIconRgba(const uint8_t *src, int sw, int sh, int size, float margin_frac, uint8_t *out) {
    memset(out, 0, (size_t)size * (size_t)size * 4);
    int bx0 = sw, by0 = sh, bx1 = 0, by1 = 0;
    for (int y = 0; y < sh; ++y) {
        for (int x = 0; x < sw; ++x) {
            if (src[((size_t)y * sw + x) * 4 + 3] > 0) {
                if (x < bx0) bx0 = x;
                if (y < by0) by0 = y;
                if (x + 1 > bx1) bx1 = x + 1;
                if (y + 1 > by1) by1 = y + 1;
            }
        }
    }
    if (bx0 >= bx1 || by0 >= by1) { bx0 = 0; by0 = 0; bx1 = sw; by1 = sh; }
    int cw = bx1 - bx0, ch = by1 - by0;
    int inner = (int)((float)size * (1.0f - 2.0f * margin_frac) + 0.5f);
    if (inner < 1) inner = 1;
    float scx = (float)inner / (float)cw, scy = (float)inner / (float)ch;
    float sc = scx < scy ? scx : scy;
    int nw = (int)((float)cw * sc + 0.5f); if (nw < 1) nw = 1;
    int nh = (int)((float)ch * sc + 0.5f); if (nh < 1) nh = 1;
    int ox = (size - nw) / 2, oy = (size - nh) / 2;
    for (int y = 0; y < nh; ++y) {
        int sy = by0 + (y * ch) / nh;
        for (int x = 0; x < nw; ++x) {
            int sx = bx0 + (x * cw) / nw;
            memcpy(out + ((size_t)(oy + y) * size + (ox + x)) * 4,
                   src + ((size_t)sy * sw + sx) * 4, 4);
        }
    }
}

static void WriteU16(FILE *fp, uint16_t v) { fwrite(&v, 2, 1, fp); }
static void WriteU32(FILE *fp, uint32_t v) { fwrite(&v, 4, 1, fp); }

static void WriteIcoEntryData(FILE *fp, const uint8_t *rgba, int size) {
    /* Lossless 8-bit paletted DIB when <=256 colors (saves ~3.6 KB in .rsrc), else 32-bit BGRA */
    uint8_t pal[256][4];
    int pal_cnt = 1; /* slot 0 = transparent */
    memset(pal, 0, sizeof(pal));
    bool use_idx = true;
    for (int i = 0; i < size * size; ++i) {
        const uint8_t *p = rgba + i * 4;
        if (p[3] == 0) continue;
        bool found = false;
        for (int k = 1; k < pal_cnt; ++k) {
            if (pal[k][0] == p[2] && pal[k][1] == p[1] && pal[k][2] == p[0]) { found = true; break; }
        }
        if (!found) {
            if (pal_cnt >= 256) { use_idx = false; break; }
            pal[pal_cnt][0] = p[2]; pal[pal_cnt][1] = p[1]; pal[pal_cnt][2] = p[0]; pal[pal_cnt][3] = 0;
            pal_cnt++;
        }
    }

    uint32_t mask_stride = (uint32_t)(((size + 31) / 32) * 4);
    uint32_t and_size = mask_stride * (uint32_t)size;
    if (use_idx) {
        uint32_t xor_size = (uint32_t)(size * size);
        WriteU32(fp, 40);
        WriteU32(fp, (uint32_t)size);
        WriteU32(fp, (uint32_t)(size * 2));
        WriteU16(fp, 1);
        WriteU16(fp, 8);
        WriteU32(fp, 0);
        WriteU32(fp, xor_size + and_size);
        WriteU32(fp, 0); WriteU32(fp, 0);
        WriteU32(fp, (uint32_t)pal_cnt); WriteU32(fp, (uint32_t)pal_cnt);
        fwrite(pal, 4, (size_t)pal_cnt, fp);
        for (int y = size - 1; y >= 0; --y) {
            for (int x = 0; x < size; ++x) {
                const uint8_t *p = rgba + ((size_t)y * size + x) * 4;
                uint8_t idx = 0;
                if (p[3] > 0) {
                    for (int k = 1; k < pal_cnt; ++k) {
                        if (pal[k][0] == p[2] && pal[k][1] == p[1] && pal[k][2] == p[0]) { idx = (uint8_t)k; break; }
                    }
                }
                fwrite(&idx, 1, 1, fp);
            }
        }
    } else {
        uint32_t xor_size = (uint32_t)(size * size * 4);
        WriteU32(fp, 40);
        WriteU32(fp, (uint32_t)size);
        WriteU32(fp, (uint32_t)(size * 2));
        WriteU16(fp, 1);
        WriteU16(fp, 32);
        WriteU32(fp, 0);
        WriteU32(fp, xor_size + and_size);
        WriteU32(fp, 0); WriteU32(fp, 0); WriteU32(fp, 0); WriteU32(fp, 0);
        for (int y = size - 1; y >= 0; --y) {
            for (int x = 0; x < size; ++x) {
                const uint8_t *p = rgba + ((size_t)y * size + x) * 4;
                uint8_t bgra[4] = { p[2], p[1], p[0], p[3] };
                fwrite(bgra, 4, 1, fp);
            }
        }
    }
    uint8_t *mask = (uint8_t *)calloc(1, and_size);
    for (int y = size - 1; y >= 0; --y) {
        uint8_t *row = mask + (size_t)(size - 1 - y) * mask_stride;
        for (int x = 0; x < size; ++x) {
            if (rgba[((size_t)y * size + x) * 4 + 3] == 0) row[x >> 3] |= (uint8_t)(0x80u >> (x & 7));
        }
    }
    fwrite(mask, 1, and_size, fp);
    free(mask);
}

static void WriteTrayIco(const uint8_t *idle_half, int hw, int hh) {
    uint8_t img16[16 * 16 * 4], img32[32 * 32 * 4];
    BuildSquareIconRgba(idle_half, hw, hh, 16, 0.00f, img16);
    BuildSquareIconRgba(idle_half, hw, hh, 32, 0.04f, img32);

    FILE *fp = fopen("assets\\tray.ico", "wb");
    if (!fp) Die("Cannot write assets\\tray.ico");
    WriteU16(fp, 0); WriteU16(fp, 1); WriteU16(fp, 2);
    uint8_t e16[16] = { 16, 16, 0, 0, 1, 0, 8, 0 };
    uint8_t e32[16] = { 32, 32, 0, 0, 1, 0, 8, 0 };
    fwrite(e16, 1, 16, fp);
    fwrite(e32, 1, 16, fp);

    long off16 = ftell(fp);
    WriteIcoEntryData(fp, img16, 16);
    long off32 = ftell(fp);
    uint32_t sz16 = (uint32_t)(off32 - off16);
    WriteIcoEntryData(fp, img32, 32);
    long total = ftell(fp);
    uint32_t sz32 = (uint32_t)(total - off32);

    uint32_t uoff16 = (uint32_t)off16, uoff32 = (uint32_t)off32;
    fseek(fp, 6 + 8, SEEK_SET);
    fwrite(&sz16, 4, 1, fp); fwrite(&uoff16, 4, 1, fp);
    fseek(fp, 6 + 16 + 8, SEEK_SET);
    fwrite(&sz32, 4, 1, fp); fwrite(&uoff32, 4, 1, fp);
    fclose(fp);
    printf("[icon] wrote assets\\tray.ico (%ld bytes)\n", total);
}

/* ============================================================================
 * Windows Native cabinet.dll LZMS Compression + Round-Trip Verify
 * ============================================================================ */

static uint8_t *CabinetLzmsCompress(const uint8_t *raw, size_t raw_len, size_t *out_comp_len) {
    typedef BOOL(WINAPI *PFN_Create)(DWORD, LPVOID, PVOID *);
    typedef BOOL(WINAPI *PFN_Op)(PVOID, LPCVOID, SIZE_T, PVOID, SIZE_T, PSIZE_T);
    typedef BOOL(WINAPI *PFN_Close)(PVOID);

    HMODULE hCab = LoadLibraryW(L"cabinet.dll");
    if (!hCab) Die("Failed to load cabinet.dll");
    PFN_Create pCC = (PFN_Create)GetProcAddress(hCab, "CreateCompressor");
    PFN_Op     pC  = (PFN_Op)GetProcAddress(hCab, "Compress");
    PFN_Close  pXC = (PFN_Close)GetProcAddress(hCab, "CloseCompressor");
    PFN_Create pCD = (PFN_Create)GetProcAddress(hCab, "CreateDecompressor");
    PFN_Op     pD  = (PFN_Op)GetProcAddress(hCab, "Decompress");
    PFN_Close  pXD = (PFN_Close)GetProcAddress(hCab, "CloseDecompressor");
    if (!pCC || !pC || !pXC || !pCD || !pD || !pXD) Die("Missing cabinet.dll exports");

    PVOID hc = NULL;
    if (!pCC(COMPRESS_ALGORITHM_LZMS, NULL, &hc) || !hc) Die("CreateCompressor(LZMS) failed");
    SIZE_T need = 0;
    pC(hc, raw, raw_len, NULL, 0, &need);
    uint8_t *comp = (uint8_t *)malloc(need);
    SIZE_T comp_len = 0;
    if (!comp || !pC(hc, raw, raw_len, comp, need, &comp_len)) Die("Compress(LZMS) failed");
    pXC(hc);

    /* Round-trip verify */
    PVOID hd = NULL;
    if (!pCD(COMPRESS_ALGORITHM_LZMS, NULL, &hd) || !hd) Die("CreateDecompressor(LZMS) failed");
    uint8_t *dec = (uint8_t *)malloc(raw_len);
    SIZE_T dec_len = 0;
    if (!dec || !pD(hd, comp, comp_len, dec, raw_len, &dec_len) ||
        dec_len != raw_len || memcmp(dec, raw, raw_len) != 0) {
        Die("LZMS round-trip verification failed!");
    }
    pXD(hd);
    free(dec);
    FreeLibrary(hCab);
    *out_comp_len = (size_t)comp_len;
    return comp;
}

int main(void) {
    uint32_t palettes[NUM_STATES][256];
    memset(palettes, 0, sizeof(palettes));

    PackedFrame *flat_frames = NULL;
    int flat_count = 0, flat_cap = 0;
    uint16_t frame_starts[NUM_STATES] = {0};
    uint16_t frame_counts[NUM_STATES] = {0};

    uint8_t *raw_pool = NULL;
    size_t pool_len = 0, pool_cap = 0;
    DedupEntry *dedup = NULL;
    int dedup_count = 0, dedup_cap = 0, dedup_hits = 0;

    uint8_t *idle_half = NULL;
    int idle_hw = 0, idle_hh = 0;

    for (int s = 0; s < NUM_STATES; ++s) {
        char path[MAX_PATH];
        snprintf(path, sizeof(path), "assets\\%s.gif", g_states[s].stem);
        GifAnim anim;
        if (!DecodeGif(path, &anim)) {
            fprintf(stderr, "ERROR: Failed to decode %s\n", path);
            return 1;
        }
        int ax = g_states[s].anchor_x;
        if ((ax & 1) || (anim.h & 1) || (anim.w & 1)) Die("Odd sprite dimension or anchorX");

        int hw = anim.w / 2, hh = anim.h / 2;
        uint8_t **halves = (uint8_t **)malloc((size_t)anim.count * sizeof(uint8_t *));
        uint8_t pal_rgba[256][4];
        memset(pal_rgba, 0, sizeof(pal_rgba));
        int pal_cnt = 1; /* index 0 is transparent */

        for (int f = 0; f < anim.count; ++f) {
            if (!IsExact2x2(&anim.frames[f])) {
                fprintf(stderr, "ERROR: %s frame %d is not an exact 2x2 grid\n", path, f);
                return 1;
            }
            uint8_t *hf = (uint8_t *)malloc((size_t)hw * (size_t)hh * 4);
            for (int y = 0; y < hh; ++y) {
                for (int x = 0; x < hw; ++x) {
                    const uint8_t *src = anim.frames[f].rgba + ((size_t)(y * 2) * anim.w + (x * 2)) * 4;
                    uint8_t *dst = hf + ((size_t)y * hw + x) * 4;
                    memcpy(dst, src, 4);
                    if (dst[3] > 0) {
                        bool found = false;
                        for (int k = 1; k < pal_cnt; ++k) {
                            if (memcmp(pal_rgba[k], dst, 4) == 0) { found = true; break; }
                        }
                        if (!found && pal_cnt < 256) {
                            memcpy(pal_rgba[pal_cnt++], dst, 4);
                        }
                    }
                }
            }
            halves[f] = hf;
        }

        if (s == 0) {
            idle_hw = hw; idle_hh = hh;
            idle_half = (uint8_t *)malloc((size_t)hw * (size_t)hh * 4);
            memcpy(idle_half, halves[0], (size_t)hw * (size_t)hh * 4);
        }

        for (int k = 1; k < pal_cnt; ++k) {
            palettes[s][k] = PremulBgra(pal_rgba[k][0], pal_rgba[k][1], pal_rgba[k][2], pal_rgba[k][3]);
        }

        int dx_nat = (ANCHOR_X - ax) / NATIVE_SCALE;
        int dy_nat = (STAGE_H - anim.h) / NATIVE_SCALE;
        frame_starts[s] = (uint16_t)flat_count;

        for (int f = 0; f < anim.count; ++f) {
            const uint8_t *hf = halves[f];
            int bx0 = hw, by0 = hh, bx1 = 0, by1 = 0;
            for (int y = 0; y < hh; ++y) {
                for (int x = 0; x < hw; ++x) {
                    if (hf[((size_t)y * hw + x) * 4 + 3] > 0) {
                        if (x < bx0) bx0 = x;
                        if (y < by0) by0 = y;
                        if (x + 1 > bx1) bx1 = x + 1;
                        if (y + 1 > by1) by1 = y + 1;
                    }
                }
            }
            if (flat_count == flat_cap) {
                flat_cap = flat_cap ? flat_cap * 2 : 256;
                flat_frames = (PackedFrame *)realloc(flat_frames, (size_t)flat_cap * sizeof(PackedFrame));
            }
            PackedFrame *pf = &flat_frames[flat_count++];
            memset(pf, 0, sizeof(*pf));
            pf->delay_ms = (uint16_t)anim.frames[f].delay_ms;
            if (bx0 >= bx1 || by0 >= by1) continue;

            int cw = bx1 - bx0, ch = by1 - by0;
            int cx = dx_nat + bx0, cy = dy_nat + by0;
            if (cx < 0 || cy < 0 || cx + cw > NATIVE_W || cy + ch > NATIVE_H) {
                fprintf(stderr, "ERROR: %s frame %d out of stage bounds\n", path, f);
                return 1;
            }
            size_t bsz = (size_t)cw * (size_t)ch;
            uint8_t *buf = (uint8_t *)malloc(bsz);
            for (int y = 0; y < ch; ++y) {
                for (int x = 0; x < cw; ++x) {
                    const uint8_t *px = hf + ((size_t)(by0 + y) * hw + (bx0 + x)) * 4;
                    if (px[3] == 0) { buf[(size_t)y * cw + x] = 0; continue; }
                    int best = 1, best_d = 1 << 30;
                    for (int k = 1; k < pal_cnt; ++k) {
                        int dr = (int)px[0] - pal_rgba[k][0];
                        int dg = (int)px[1] - pal_rgba[k][1];
                        int db = (int)px[2] - pal_rgba[k][2];
                        int da = (int)px[3] - pal_rgba[k][3];
                        int d = dr * dr + dg * dg + db * db + da * da;
                        if (d < best_d) { best_d = d; best = k; if (d == 0) break; }
                    }
                    buf[(size_t)y * cw + x] = (uint8_t)best;
                }
            }

            uint32_t h = HashBytes(buf, bsz);
            uint32_t offset = 0;
            bool hit = false;
            for (int d = 0; d < dedup_count; ++d) {
                if (dedup[d].state_idx == s && dedup[d].cw == cw && dedup[d].ch == ch &&
                    dedup[d].hash == h && memcmp(dedup[d].pixels, buf, bsz) == 0) {
                    offset = dedup[d].offset;
                    hit = true;
                    dedup_hits++;
                    break;
                }
            }
            if (!hit) {
                offset = (uint32_t)pool_len;
                if (pool_len + bsz > pool_cap) {
                    pool_cap = pool_cap ? pool_cap * 2 : 65536;
                    while (pool_len + bsz > pool_cap) pool_cap *= 2;
                    raw_pool = (uint8_t *)realloc(raw_pool, pool_cap);
                }
                memcpy(raw_pool + pool_len, buf, bsz);
                pool_len += bsz;

                if (dedup_count == dedup_cap) {
                    dedup_cap = dedup_cap ? dedup_cap * 2 : 256;
                    dedup = (DedupEntry *)realloc(dedup, (size_t)dedup_cap * sizeof(DedupEntry));
                }
                dedup[dedup_count].state_idx = s;
                dedup[dedup_count].cw = cw;
                dedup[dedup_count].ch = ch;
                dedup[dedup_count].offset = offset;
                dedup[dedup_count].hash = h;
                dedup[dedup_count].pixels = buf;
                dedup_count++;
            } else {
                free(buf);
            }

            pf->pixel_offset = offset;
            pf->crop_x = (uint8_t)cx; pf->crop_y = (uint8_t)cy;
            pf->crop_w = (uint8_t)cw; pf->crop_h = (uint8_t)ch;
        }

        frame_counts[s] = (uint16_t)(flat_count - frame_starts[s]);
        printf("[bake] %-8s: orig=%3dx%3d anchor_x=%2d dx=%2d dy=%2d frames=%2u colors=%2d\n",
               g_states[s].name, anim.w, anim.h, ax, dx_nat, dy_nat, frame_counts[s], pal_cnt - 1);

        for (int f = 0; f < anim.count; ++f) { free(halves[f]); free(anim.frames[f].rgba); }
        free(halves);
        free(anim.frames);
    }

    if (idle_half) { WriteTrayIco(idle_half, idle_hw, idle_hh); free(idle_half); }

    size_t pal_bytes = sizeof(palettes);
    size_t frm_bytes = (size_t)flat_count * sizeof(PackedFrame);
    size_t raw_size  = pal_bytes + frm_bytes + pool_len;
    uint8_t *raw_blob = (uint8_t *)malloc(raw_size);
    memcpy(raw_blob, palettes, pal_bytes);
    memcpy(raw_blob + pal_bytes, flat_frames, frm_bytes);
    memcpy(raw_blob + pal_bytes + frm_bytes, raw_pool, pool_len);

    size_t comp_size = 0;
    uint8_t *comp_blob = CabinetLzmsCompress(raw_blob, raw_size, &comp_size);
    printf("[bake] total_frames=%d dedup_hits=%d palettes=%zuB frames=%zuB pixels=%zuB raw_blob=%zuB -> lzms=%zuB (%.1f%%)\n",
           flat_count, dedup_hits, pal_bytes, frm_bytes, pool_len, raw_size, comp_size,
           100.0 * (double)comp_size / (double)(raw_size ? raw_size : 1));

    FILE *fp = fopen("src\\pet_assets.h", "wb");
    if (!fp) Die("Cannot write src\\pet_assets.h");
    fprintf(fp, "/* Auto-generated by tools/bake_assets.c - do not edit manually. */\n");
    fprintf(fp, "#pragma once\n#include <stdint.h>\n\n");
    fprintf(fp, "#define PET_STAGE_W          %d\n", STAGE_W);
    fprintf(fp, "#define PET_STAGE_H          %d\n", STAGE_H);
    fprintf(fp, "#define PET_ANCHOR_X         %d\n", ANCHOR_X);
    fprintf(fp, "#define PET_ANCHOR_Y         %d\n", ANCHOR_Y);
    fprintf(fp, "#define PET_NATIVE_SCALE     %d\n", NATIVE_SCALE);
    fprintf(fp, "#define PET_NATIVE_W         %d\n", NATIVE_W);
    fprintf(fp, "#define PET_NATIVE_H         %d\n", NATIVE_H);
    fprintf(fp, "#define PET_TOTAL_FRAMES     %du\n", flat_count);
    fprintf(fp, "#define PET_COMPRESS_ALGO    %uu /* COMPRESS_ALGORITHM_LZMS */\n", COMPRESS_ALGORITHM_LZMS);
    fprintf(fp, "#define PET_SCRUFF_STAGE_X   %d\n", SCRUFF_STAGE_X);
    fprintf(fp, "#define PET_SCRUFF_STAGE_Y   %d\n", SCRUFF_STAGE_Y);
    fprintf(fp, "#define PET_FALL_AIR_FRAMES  %uu\n", FALL_AIR_FRAMES);
    fprintf(fp, "#define PET_PALETTES_OFFSET  0u\n");
    fprintf(fp, "#define PET_FRAMES_OFFSET    %zuu\n", pal_bytes);
    fprintf(fp, "#define PET_PIXELS_OFFSET    %zuu\n", pal_bytes + frm_bytes);
    fprintf(fp, "#define PET_BLOB_RAW_SIZE    %zuu\n", raw_size);
    fprintf(fp, "#define PET_BLOB_COMP_SIZE   %zuu\n\n", comp_size);
    fprintf(fp, "typedef enum PetAnimState {\n");
    fprintf(fp, "    PET_STATE_IDLE = 0,\n    PET_STATE_THINKING = 1,\n    PET_STATE_TYPING = 2,\n");
    fprintf(fp, "    PET_STATE_HAPPY = 3,\n    PET_STATE_SLEEPING = 4,\n    PET_STATE_PICKED = 5,\n");
    fprintf(fp, "    PET_STATE_FALLING = 6,\n    PET_STATE_COUNT = 7\n} PetAnimState;\n\n");
    fprintf(fp, "typedef struct PetFrame {\n    uint32_t pixel_offset;\n    uint8_t  crop_x;\n");
    fprintf(fp, "    uint8_t  crop_y;\n    uint8_t  crop_w;\n    uint8_t  crop_h;\n");
    fprintf(fp, "    uint16_t delay_ms;\n    uint16_t _pad;\n} PetFrame;\n\n");
    fprintf(fp, "static const uint16_t g_pet_frame_starts[%d] = { ", NUM_STATES);
    for (int i = 0; i < NUM_STATES; ++i) fprintf(fp, "%u%s", frame_starts[i], i + 1 < NUM_STATES ? ", " : " };\n");
    fprintf(fp, "static const uint16_t g_pet_frame_counts[%d] = { ", NUM_STATES);
    for (int i = 0; i < NUM_STATES; ++i) fprintf(fp, "%u%s", frame_counts[i], i + 1 < NUM_STATES ? ", " : " };\n\n");
    fprintf(fp, "static const uint8_t g_pet_blob_comp[%zu] = {\n", comp_size);
    for (size_t i = 0; i < comp_size; i += 16) {
        fprintf(fp, "    ");
        for (size_t j = 0; j < 16 && i + j < comp_size; ++j) {
            fprintf(fp, "0x%02X,%s", comp_blob[i + j], (j + 1 < 16 && i + j + 1 < comp_size) ? " " : "");
        }
        fprintf(fp, "\n");
    }
    fprintf(fp, "};\n");
    long hdr_sz = ftell(fp);
    fclose(fp);
    printf("[bake] wrote src\\pet_assets.h (%ld bytes)\n", hdr_sz);

    for (int d = 0; d < dedup_count; ++d) free(dedup[d].pixels);
    free(dedup); free(raw_pool); free(flat_frames); free(raw_blob); free(comp_blob);
    return 0;
}
