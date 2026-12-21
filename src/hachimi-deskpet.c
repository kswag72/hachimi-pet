/*
 * Hachimi Deskpet (Pure Win32 C)
 * Ultra-lightweight pixel cat desktop pet synchronized with Antigravity hooks
 * over 127.0.0.1:47832 (Windows local + WSL2 Ubuntu + SSH RemoteForward).
 *
 * Zero Electron / Qt / .NET / WebView2 / GDI+ / Python runtime dependencies.
 */

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "pet_assets.h"

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "advapi32.lib")

/* Resource & Window Constants */
#define IDI_APPICON             101
#define WM_APP_TRAYICON         (WM_APP + 1)
#define WM_APP_HOOK_EVENT       (WM_APP + 2)
#define WM_APP_SHOW             (WM_APP + 3)

#define TIMER_ANIM              1
#define TIMER_BOUNCE            2
#define TIMER_STATE_CHECK       3

/* Stage padding in 132x140 logical units so squash/stretch never clips */
#define STAGE_PAD_LEFT          8
#define STAGE_PAD_RIGHT         8
#define STAGE_PAD_TOP           8
#define STAGE_PAD_BOTTOM        0
#define CANVAS_LOGICAL_W        (PET_STAGE_W + STAGE_PAD_LEFT + STAGE_PAD_RIGHT) /* 148 */
#define CANVAS_LOGICAL_H        (PET_STAGE_H + STAGE_PAD_TOP  + STAGE_PAD_BOTTOM)/* 148 */
#define CANVAS_ANCHOR_X         (PET_ANCHOR_X + STAGE_PAD_LEFT)                  /* 72  */
#define CANVAS_ANCHOR_Y         (PET_ANCHOR_Y + STAGE_PAD_TOP)                   /* 148 */

/* Bounce animation: 0.26s, 5 keyframes */
#define BOUNCE_DURATION_MS      260

/* Sessions & IPC limits */
#define MAX_SESSIONS            64
#define MAX_SRC_LEN             48
#define MAX_CID_LEN             96
#define MAX_EVENT_LEN           32
#define MAX_REASON_LEN          48
#define MAX_RX_BUF              4096

/* Menu IDs */
#define IDM_STATUS_SUMMARY      1001
#define IDM_TOGGLE_VISIBLE      1002
#define IDM_TOGGLE_TOPMOST      1003
#define IDM_TOGGLE_CLICKTHROUGH 1004
#define IDM_SCALE_075           1010
#define IDM_SCALE_100           1011
#define IDM_SCALE_125           1012
#define IDM_SCALE_150           1013
#define IDM_SCALE_200           1014
#define IDM_PREVIEW_AUTO        1020
#define IDM_PREVIEW_IDLE        1021
#define IDM_PREVIEW_THINKING    1022
#define IDM_PREVIEW_TYPING      1023
#define IDM_PREVIEW_HAPPY       1024
#define IDM_PREVIEW_SLEEPING    1025
#define IDM_TOGGLE_AUTORUN      1030
#define IDM_EXIT                1099

static const wchar_t *WND_CLASS_NAME = L"HachimiDeskpetClass";
static const wchar_t *MUTEX_NAME     = L"Local\\HachimiDeskpetWinSingleInstance";
static const wchar_t *RUN_REG_PATH   = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t *RUN_REG_NAME   = L"HachimiDeskpet";

typedef enum SessionKind {
    SESSION_NONE = 0,
    SESSION_THINKING = 1,
    SESSION_TYPING = 2
} SessionKind;

typedef struct SessionEntry {
    bool        active;
    SessionKind kind;
    ULONGLONG   last_seen_ms;
    char        src[MAX_SRC_LEN];
    char        cid[MAX_CID_LEN];
} SessionEntry;

typedef struct HookEventMsg {
    char event[MAX_EVENT_LEN];
    char cid[MAX_CID_LEN];
    char reason[MAX_REASON_LEN];
    char src[MAX_SRC_LEN];
} HookEventMsg;

/* Global state */
static HINSTANCE        g_hInst = NULL;
static HWND             g_hwnd = NULL;
static HWND             g_tooltip = NULL;
static UINT             g_msgTaskbarCreated = 0;
static HICON            g_appIcon = NULL;
static wchar_t          g_exePath[MAX_PATH];
static wchar_t          g_iniPath[MAX_PATH];

/* Decompressed pixel pool */
static uint8_t         *g_pixel_pool = NULL;

/* Config & window geometry */
static int              g_win_x = 0;
static int              g_win_y = 0;
static bool             g_has_saved_pos = false;
static float            g_scale = 1.0f;
static UINT             g_dpi = 96;
static bool             g_topmost = true;
static bool             g_clickthrough = false;
static bool             g_visible = true;
static int              g_port = 47832;
static DWORD            g_idle_to_sleep_sec = 300;
static DWORD            g_stale_session_sec = 180;

/* DIB surface */
static HDC              g_mem_dc = NULL;
static HBITMAP          g_dib = NULL;
static HGDIOBJ          g_old_bmp = NULL;
static uint32_t        *g_dib_bits = NULL;
static int              g_buf_w = 0;
static int              g_buf_h = 0;
static int              g_anchor_px_x = 0;
static int              g_anchor_px_y = 0;
static int             *g_x_lut = NULL;
static int              g_x_lut_cap = 0;

/* Animation & bounce */
static PetAnimState     g_cur_state = PET_STATE_IDLE;
static int              g_preview_state = -1; /* -1 = auto */
static uint16_t         g_frame_idx = 0;
static bool             g_bouncing = false;
static ULONGLONG        g_bounce_start_ms = 0;

/* Mouse interaction */
static bool             g_mouse_down = false;
static bool             g_dragging = false;
static POINT            g_drag_start_cursor = {0, 0};
static int              g_drag_start_win_x = 0;
static int              g_drag_start_win_y = 0;
static bool             g_tracking_mouse = false;
static bool             g_tooltip_visible = false;

/* State machine */
static SessionEntry     g_sessions[MAX_SESSIONS];
static ULONGLONG        g_last_activity_ms = 0;
static ULONGLONG        g_happy_until_ms = 0;
static char             g_happy_src[MAX_SRC_LEN] = {0};

/* Status snapshot shared with TCP GET /status thread */
static SRWLOCK          g_status_lock = SRWLOCK_INIT;
static char             g_status_json[320] = "{\"state\":\"idle\",\"sessions\":0,\"sources\":[],\"visible\":true}";
static wchar_t          g_status_tip[256] = L"发呆 · 待命";
static wchar_t          g_menu_summary[256] = L"状态: 发呆 (待命)";

/* Winsock listener thread */
static volatile LONG    g_stop_server = 0;
static SOCKET           g_listen_sock = INVALID_SOCKET;
static HANDLE           g_server_thread = NULL;

/* ============================================================================
 * Helpers
 * ============================================================================ */

static const wchar_t *StateLabelZh(PetAnimState st) {
    switch (st) {
        case PET_STATE_IDLE:     return L"发呆";
        case PET_STATE_THINKING: return L"思考中";
        case PET_STATE_TYPING:   return L"打字中";
        case PET_STATE_HAPPY:    return L"开心";
        case PET_STATE_SLEEPING: return L"睡觉中";
        default:                 return L"发呆";
    }
}

static const char *StateNameEn(PetAnimState st) {
    switch (st) {
        case PET_STATE_IDLE:     return "idle";
        case PET_STATE_THINKING: return "thinking";
        case PET_STATE_TYPING:   return "typing";
        case PET_STATE_HAPPY:    return "happy";
        case PET_STATE_SLEEPING: return "sleeping";
        default:                 return "idle";
    }
}

static void CopyStrSafe(char *dst, size_t dst_cap, const char *src) {
    if (dst_cap == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t len = strlen(src);
    if (len >= dst_cap) len = dst_cap - 1;
    memcpy(dst, src, len);
    dst[len] = '\0';
}

static void Utf8ToWide(const char *src, wchar_t *dst, int dst_cap) {
    if (!dst || dst_cap <= 0) return;
    if (!src || !src[0]) {
        dst[0] = L'\0';
        return;
    }
    int n = MultiByteToWideChar(CP_UTF8, 0, src, -1, dst, dst_cap);
    if (n <= 0) dst[0] = L'\0';
    dst[dst_cap - 1] = L'\0';
}

static void LzssDecompress(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_len) {
    size_t si = 0, di = 0;
    while (di < dst_len && si < src_len) {
        uint8_t flags = src[si++];
        for (int bit = 0; bit < 8 && di < dst_len; ++bit) {
            if (flags & (1u << bit)) {
                if (si + 2 > src_len) return;
                uint16_t tok = (uint16_t)src[si] | ((uint16_t)src[si + 1] << 8);
                si += 2;
                size_t dist = (size_t)(tok >> 4) + 1;
                size_t len  = (size_t)(tok & 0x0Fu) + 3;
                if (dist > di) return;
                for (size_t k = 0; k < len && di < dst_len; ++k) {
                    dst[di] = dst[di - dist];
                    ++di;
                }
            } else {
                if (si >= src_len) return;
                dst[di++] = src[si++];
            }
        }
    }
}

/* ============================================================================
 * INI Config & Autorun
 * ============================================================================ */

static void InitPaths(void) {
    GetModuleFileNameW(NULL, g_exePath, MAX_PATH);
    wcsncpy_s(g_iniPath, MAX_PATH, g_exePath, _TRUNCATE);
    wchar_t *slash = wcsrchr(g_iniPath, L'\\');
    if (slash) {
        wcscpy_s(slash + 1, MAX_PATH - (size_t)(slash + 1 - g_iniPath), L"hachimi-deskpet.ini");
    } else {
        wcscpy_s(g_iniPath, MAX_PATH, L"hachimi-deskpet.ini");
    }
}

static void LoadConfig(void) {
    wchar_t buf[64];

    if (GetPrivateProfileStringW(L"Settings", L"X", L"", buf, 64, g_iniPath) > 0) {
        g_win_x = _wtoi(buf);
        if (GetPrivateProfileStringW(L"Settings", L"Y", L"", buf, 64, g_iniPath) > 0) {
            g_win_y = _wtoi(buf);
            g_has_saved_pos = true;
        }
    }

    if (GetPrivateProfileStringW(L"Settings", L"Scale", L"1.0", buf, 64, g_iniPath) > 0) {
        float s = (float)_wtof(buf);
        if (s >= 0.5f && s <= 3.0f) g_scale = s;
    }

    g_topmost      = GetPrivateProfileIntW(L"Settings", L"AlwaysOnTop", 1, g_iniPath) != 0;
    g_clickthrough = GetPrivateProfileIntW(L"Settings", L"ClickThrough", 0, g_iniPath) != 0;

    int port = (int)GetPrivateProfileIntW(L"Settings", L"Port", 47832, g_iniPath);
    if (port > 0 && port <= 65535) g_port = port;

    DWORD envLen = GetEnvironmentVariableW(L"HACHIMI_PORT", buf, 64);
    if (envLen > 0 && envLen < 64) {
        int ep = _wtoi(buf);
        if (ep > 0 && ep <= 65535) g_port = ep;
    }

    DWORD sleepSec = (DWORD)GetPrivateProfileIntW(L"Settings", L"IdleToSleepTimeout", 300, g_iniPath);
    if (sleepSec >= 5 && sleepSec <= 86400) g_idle_to_sleep_sec = sleepSec;

    DWORD staleSec = (DWORD)GetPrivateProfileIntW(L"Settings", L"StaleSessionTimeout", 180, g_iniPath);
    if (staleSec >= 5 && staleSec <= 86400) g_stale_session_sec = staleSec;
}

static void SaveConfig(void) {
    wchar_t buf[64];
    swprintf_s(buf, 64, L"%d", g_win_x);
    WritePrivateProfileStringW(L"Settings", L"X", buf, g_iniPath);
    swprintf_s(buf, 64, L"%d", g_win_y);
    WritePrivateProfileStringW(L"Settings", L"Y", buf, g_iniPath);
    swprintf_s(buf, 64, L"%.2f", g_scale);
    WritePrivateProfileStringW(L"Settings", L"Scale", buf, g_iniPath);
    WritePrivateProfileStringW(L"Settings", L"AlwaysOnTop", g_topmost ? L"1" : L"0", g_iniPath);
    WritePrivateProfileStringW(L"Settings", L"ClickThrough", g_clickthrough ? L"1" : L"0", g_iniPath);
}

static bool IsAutorunEnabled(void) {
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_REG_PATH, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0, cb = 0;
    LONG rc = RegQueryValueExW(hKey, RUN_REG_NAME, NULL, &type, NULL, &cb);
    RegCloseKey(hKey);
    return (rc == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ) && cb > 0);
}

static void ToggleAutorun(void) {
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_REG_PATH, 0, KEY_WRITE, &hKey) != ERROR_SUCCESS) {
        return;
    }
    if (IsAutorunEnabled()) {
        RegDeleteValueW(hKey, RUN_REG_NAME);
    } else {
        wchar_t val[MAX_PATH + 4];
        swprintf_s(val, MAX_PATH + 4, L"\"%s\"", g_exePath);
        DWORD cb = (DWORD)((wcslen(val) + 1) * sizeof(wchar_t));
        RegSetValueExW(hKey, RUN_REG_NAME, 0, REG_SZ, (const BYTE *)val, cb);
    }
    RegCloseKey(hKey);
}

/* ============================================================================
 * DPI, DIB Surface & Pixel Renderer
 * ============================================================================ */

static UINT QueryWindowDpi(HWND hwnd) {
    typedef UINT(WINAPI *PFN_GetDpiForWindow)(HWND);
    static PFN_GetDpiForWindow pGetDpiForWindow = NULL;
    static bool resolved = false;
    if (!resolved) {
        pGetDpiForWindow = (PFN_GetDpiForWindow)GetProcAddress(
            GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
        resolved = true;
    }
    if (pGetDpiForWindow && hwnd) {
        UINT d = pGetDpiForWindow(hwnd);
        if (d >= 72 && d <= 480) return d;
    }
    HDC hdc = GetDC(NULL);
    UINT d = hdc ? (UINT)GetDeviceCaps(hdc, LOGPIXELSX) : 96;
    if (hdc) ReleaseDC(NULL, hdc);
    return d ? d : 96;
}

static void EnablePerMonitorDpiV2(void) {
    typedef BOOL(WINAPI *PFN_SetProcessDpiAwarenessContext)(DPI_AWARENESS_CONTEXT);
    PFN_SetProcessDpiAwarenessContext pSetCtx =
        (PFN_SetProcessDpiAwarenessContext)GetProcAddress(
            GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext");
    if (pSetCtx) {
        if (pSetCtx((DPI_AWARENESS_CONTEXT)-4)) return; /* DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 */
    }
    SetProcessDPIAware();
}

static void FreeSurface(void) {
    if (g_mem_dc && g_old_bmp) {
        SelectObject(g_mem_dc, g_old_bmp);
        g_old_bmp = NULL;
    }
    if (g_dib) {
        DeleteObject(g_dib);
        g_dib = NULL;
    }
    if (g_mem_dc) {
        DeleteDC(g_mem_dc);
        g_mem_dc = NULL;
    }
    g_dib_bits = NULL;
    g_buf_w = 0;
    g_buf_h = 0;
}

static bool EnsureSurface(void) {
    float renderScale = g_scale * ((float)g_dpi / 96.0f);
    int w = (int)(CANVAS_LOGICAL_W * renderScale + 0.5f);
    int h = (int)(CANVAS_LOGICAL_H * renderScale + 0.5f);
    if (w < 32) w = 32;
    if (h < 32) h = 32;

    if (g_dib && g_buf_w == w && g_buf_h == h) {
        return true;
    }

    FreeSurface();

    HDC screenDC = GetDC(NULL);
    g_mem_dc = CreateCompatibleDC(screenDC);
    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = w;
    bmi.bmiHeader.biHeight      = -h; /* top-down */
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void *bits = NULL;
    g_dib = CreateDIBSection(screenDC, &bmi, DIB_RGB_COLORS, &bits, NULL, 0);
    ReleaseDC(NULL, screenDC);

    if (!g_dib || !g_mem_dc || !bits) {
        FreeSurface();
        return false;
    }
    g_old_bmp = SelectObject(g_mem_dc, g_dib);
    g_dib_bits = (uint32_t *)bits;
    g_buf_w = w;
    g_buf_h = h;
    g_anchor_px_x = (int)(CANVAS_ANCHOR_X * renderScale + 0.5f);
    g_anchor_px_y = (int)(CANVAS_ANCHOR_Y * renderScale + 0.5f);

    if (w > g_x_lut_cap) {
        int *nlut = (int *)realloc(g_x_lut, (size_t)w * sizeof(int));
        if (nlut) {
            g_x_lut = nlut;
            g_x_lut_cap = w;
        }
    }
    return true;
}

static void GetBounceScale(float *out_sx, float *out_sy) {
    *out_sx = 1.0f;
    *out_sy = 1.0f;
    if (!g_bouncing) return;

    ULONGLONG elapsed = GetTickCount64() - g_bounce_start_ms;
    if (elapsed >= BOUNCE_DURATION_MS) {
        g_bouncing = false;
        if (g_hwnd) KillTimer(g_hwnd, TIMER_BOUNCE);
        return;
    }

    static const float kt[5]  = { 0.00f, 0.20f, 0.54f, 0.80f, 1.00f };
    static const float ksx[5] = { 1.00f, 1.08f, 0.97f, 1.02f, 1.00f };
    static const float ksy[5] = { 1.00f, 0.84f, 1.04f, 0.99f, 1.00f };

    float t = (float)elapsed / (float)BOUNCE_DURATION_MS;
    int i = 0;
    while (i < 3 && t > kt[i + 1]) ++i;
    float span = kt[i + 1] - kt[i];
    float f = span > 0.0f ? (t - kt[i]) / span : 0.0f;
    *out_sx = ksx[i] + (ksx[i + 1] - ksx[i]) * f;
    *out_sy = ksy[i] + (ksy[i + 1] - ksy[i]) * f;
}

static void ClampToMonitor(int *px, int *py, int w, int h) {
    RECT rc = { *px, *py, *px + w, *py + h };
    HMONITOR hMon = MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi;
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hMon, &mi)) return;

    const RECT *wa = &mi.rcWork;
    if (*px + w > wa->right)  *px = wa->right - w;
    if (*py + h > wa->bottom) *py = wa->bottom - h;
    if (*px < wa->left)       *px = wa->left;
    if (*py < wa->top)        *py = wa->top;
}

static void RenderCurrentFrame(void) {
    if (!g_hwnd || !g_visible || !g_pixel_pool) return;
    if (!EnsureSurface() || !g_dib_bits || !g_x_lut) return;

    /* Clear canvas to fully transparent */
    memset(g_dib_bits, 0, (size_t)g_buf_w * (size_t)g_buf_h * sizeof(uint32_t));

    const PetAnim *anim = &g_pet_anims[g_cur_state];
    if (g_frame_idx >= anim->frame_count) g_frame_idx = 0;
    const PetFrame *fr = &anim->frames[g_frame_idx];

    if (fr->crop_w > 0 && fr->crop_h > 0) {
        float sx = 1.0f, sy = 1.0f;
        GetBounceScale(&sx, &sy);

        float baseScale = g_scale * ((float)g_dpi / 96.0f);
        /* Effective pixel-to-screen scale from native (half-res) grid */
        float effX = baseScale * (float)PET_NATIVE_SCALE * sx;
        float effY = baseScale * (float)PET_NATIVE_SCALE * sy;
        float invX = 1.0f / effX;
        float invY = 1.0f / effY;

        /* Native frame rect relative to native foot anchor */
        const float natAnchorX = (float)(PET_ANCHOR_X / PET_NATIVE_SCALE);
        const float natAnchorY = (float)(PET_ANCHOR_Y / PET_NATIVE_SCALE);

        float fx0 = (float)fr->crop_x - natAnchorX;
        float fx1 = (float)(fr->crop_x + fr->crop_w) - natAnchorX;
        float fy0 = (float)fr->crop_y - natAnchorY;
        float fy1 = (float)(fr->crop_y + fr->crop_h) - natAnchorY;

        float ax = (float)g_anchor_px_x;
        float ay = (float)g_anchor_px_y;

        int dx0 = (int)(ax + fx0 * effX);
        int dx1 = (int)(ax + fx1 * effX + 0.9999f);
        int dy0 = (int)(ay + fy0 * effY);
        int dy1 = (int)(ay + fy1 * effY + 0.9999f);

        if (dx0 < 0) dx0 = 0;
        if (dx1 > g_buf_w) dx1 = g_buf_w;
        if (dy0 < 0) dy0 = 0;
        if (dy1 > g_buf_h) dy1 = g_buf_h;

        /* Precompute source X index LUT for tight horizontal span */
        int validX0 = dx1, validX1 = dx0;
        for (int dx = dx0; dx < dx1; ++dx) {
            float natX = ((float)dx + 0.5f - ax) * invX + natAnchorX;
            int rx = (int)(natX >= 0.0f ? natX : -1.0f) - (int)fr->crop_x;
            if (rx >= 0 && rx < (int)fr->crop_w) {
                g_x_lut[dx] = rx;
                if (dx < validX0) validX0 = dx;
                if (dx + 1 > validX1) validX1 = dx + 1;
            } else {
                g_x_lut[dx] = -1;
            }
        }

        if (validX0 < validX1) {
            const uint8_t *srcBase = g_pixel_pool + fr->pixel_offset;
            const uint32_t *pal = anim->palette;
            int cw = (int)fr->crop_w;
            int ch = (int)fr->crop_h;

            for (int dy = dy0; dy < dy1; ++dy) {
                float natY = ((float)dy + 0.5f - ay) * invY + natAnchorY;
                int ry = (int)(natY >= 0.0f ? natY : -1.0f) - (int)fr->crop_y;
                if (ry < 0 || ry >= ch) continue;

                const uint8_t *srcRow = srcBase + (size_t)ry * (size_t)cw;
                uint32_t *dstRow = g_dib_bits + (size_t)dy * (size_t)g_buf_w;

                for (int dx = validX0; dx < validX1; ++dx) {
                    int rx = g_x_lut[dx];
                    if (rx >= 0) {
                        uint8_t idx = srcRow[rx];
                        if (idx) dstRow[dx] = pal[idx];
                    }
                }
            }
        }
    }

    POINT ptDst  = { g_win_x, g_win_y };
    SIZE  szWnd  = { g_buf_w, g_buf_h };
    POINT ptSrc  = { 0, 0 };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };

    HDC screenDC = GetDC(NULL);
    UpdateLayeredWindow(g_hwnd, screenDC, &ptDst, &szWnd, g_mem_dc, &ptSrc, 0, &bf, ULW_ALPHA);
    ReleaseDC(NULL, screenDC);
}

static void ScheduleAnimTimer(void) {
    if (!g_hwnd || !g_visible) return;
    const PetAnim *anim = &g_pet_anims[g_cur_state];
    if (g_frame_idx >= anim->frame_count) g_frame_idx = 0;
    UINT delay = anim->frames[g_frame_idx].delay_ms;
    if (delay < 20) delay = 20;
    SetTimer(g_hwnd, TIMER_ANIM, delay, NULL);
}

static void StartBounce(void) {
    if (!g_visible) return;
    g_bouncing = true;
    g_bounce_start_ms = GetTickCount64();
    SetTimer(g_hwnd, TIMER_BOUNCE, 16, NULL);
    RenderCurrentFrame();
}

static void SetScaleAnchored(float newScale) {
    int oldFootX = g_win_x + g_anchor_px_x;
    int oldFootY = g_win_y + g_anchor_px_y;

    g_scale = newScale;
    EnsureSurface();
    g_win_x = oldFootX - g_anchor_px_x;
    g_win_y = oldFootY - g_anchor_px_y;
    ClampToMonitor(&g_win_x, &g_win_y, g_buf_w, g_buf_h);

    if (g_visible) {
        RenderCurrentFrame();
    } else {
        SetWindowPos(g_hwnd, NULL, g_win_x, g_win_y, g_buf_w, g_buf_h,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSENDCHANGING);
    }
    SaveConfig();
}

static void ApplyWindowExStyles(void) {
    LONG_PTR ex = WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
    if (g_topmost)      ex |= WS_EX_TOPMOST;
    if (g_clickthrough) ex |= WS_EX_TRANSPARENT;
    SetWindowLongPtrW(g_hwnd, GWL_EXSTYLE, ex);
    SetWindowPos(g_hwnd, g_topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
                 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

/* ============================================================================
 * Tooltip
 * ============================================================================ */

static void HideTooltip(void) {
    if (!g_tooltip || !g_tooltip_visible) return;
    TTTOOLINFOW ti;
    memset(&ti, 0, sizeof(ti));
    ti.cbSize = sizeof(ti);
    ti.hwnd = g_hwnd;
    ti.uId = 1;
    SendMessageW(g_tooltip, TTM_TRACKACTIVATE, FALSE, (LPARAM)&ti);
    g_tooltip_visible = false;
}

static void UpdateTooltipText(void) {
    if (!g_tooltip) return;
    wchar_t tipCopy[256];
    AcquireSRWLockShared(&g_status_lock);
    wcscpy_s(tipCopy, 256, g_status_tip);
    ReleaseSRWLockShared(&g_status_lock);

    TTTOOLINFOW ti;
    memset(&ti, 0, sizeof(ti));
    ti.cbSize = sizeof(ti);
    ti.hwnd = g_hwnd;
    ti.uId = 1;
    ti.lpszText = tipCopy;
    SendMessageW(g_tooltip, TTM_UPDATETIPTEXTW, 0, (LPARAM)&ti);
}

static void ShowTooltipNearPet(void) {
    if (!g_tooltip || !g_visible) return;
    UpdateTooltipText();

    TTTOOLINFOW ti;
    memset(&ti, 0, sizeof(ti));
    ti.cbSize = sizeof(ti);
    ti.hwnd = g_hwnd;
    ti.uId = 1;

    int tx = g_win_x + g_anchor_px_x;
    int ty = g_win_y - 24;
    if (ty < 8) ty = g_win_y + g_buf_h + 6;
    SendMessageW(g_tooltip, TTM_TRACKPOSITION, 0, MAKELPARAM(tx, ty));
    SendMessageW(g_tooltip, TTM_TRACKACTIVATE, TRUE, (LPARAM)&ti);
    g_tooltip_visible = true;
}

/* ============================================================================
 * Tray Icon & Show/Hide
 * ============================================================================ */

static void AddOrUpdateTrayIcon(bool add) {
    NOTIFYICONDATAW nid;
    memset(&nid, 0, sizeof(nid));
    nid.cbSize = sizeof(nid);
    nid.hWnd = g_hwnd;
    nid.uID = 1;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = WM_APP_TRAYICON;
    nid.hIcon = g_appIcon;

    wchar_t tipCopy[128];
    AcquireSRWLockShared(&g_status_lock);
    wcsncpy_s(tipCopy, 128, g_status_tip, _TRUNCATE);
    ReleaseSRWLockShared(&g_status_lock);
    wcsncpy_s(nid.szTip, 128, tipCopy, _TRUNCATE);

    Shell_NotifyIconW(add ? NIM_ADD : NIM_MODIFY, &nid);
}

static void RemoveTrayIcon(void) {
    NOTIFYICONDATAW nid;
    memset(&nid, 0, sizeof(nid));
    nid.cbSize = sizeof(nid);
    nid.hWnd = g_hwnd;
    nid.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &nid);
}

static void HideToTray(void) {
    if (!g_visible) return;
    g_visible = false;
    HideTooltip();
    g_bouncing = false;
    g_tracking_mouse = false;
    KillTimer(g_hwnd, TIMER_ANIM);
    KillTimer(g_hwnd, TIMER_BOUNCE);
    ShowWindow(g_hwnd, SW_HIDE);
}

static void ShowFromTray(void) {
    EnsureSurface();
    ClampToMonitor(&g_win_x, &g_win_y, g_buf_w, g_buf_h);
    g_visible = true;
    ShowWindow(g_hwnd, SW_SHOWNOACTIVATE);
    SetWindowPos(g_hwnd, g_topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
                 g_win_x, g_win_y, g_buf_w, g_buf_h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    RenderCurrentFrame();
    ScheduleAnimTimer();
}

/* ============================================================================
 * State Machine
 * ============================================================================ */

static void AppendUniqueSource(char sources[][MAX_SRC_LEN], int *count, int maxCount, const char *src) {
    if (!src || !src[0]) return;
    for (int i = 0; i < *count; ++i) {
        if (strcmp(sources[i], src) == 0) return;
    }
    if (*count < maxCount) {
        CopyStrSafe(sources[*count], MAX_SRC_LEN, src);
        (*count)++;
    }
}

static void RecomputeState(void) {
    ULONGLONG now = GetTickCount64();
    ULONGLONG staleMs = (ULONGLONG)g_stale_session_sec * 1000ULL;
    ULONGLONG sleepMs = (ULONGLONG)g_idle_to_sleep_sec * 1000ULL;

    int activeCount = 0;
    bool hasTyping = false;
    bool hasThinking = false;
    char sources[16][MAX_SRC_LEN];
    int srcCount = 0;
    ULONGLONG nextDeadline = 0;

    for (int i = 0; i < MAX_SESSIONS; ++i) {
        if (!g_sessions[i].active) continue;
        ULONGLONG expire = g_sessions[i].last_seen_ms + staleMs;
        if (now >= expire) {
            g_sessions[i].active = false;
            continue;
        }
        if (nextDeadline == 0 || expire < nextDeadline) nextDeadline = expire;
        activeCount++;
        if (g_sessions[i].kind == SESSION_TYPING) hasTyping = true;
        else if (g_sessions[i].kind == SESSION_THINKING) hasThinking = true;
        AppendUniqueSource(sources, &srcCount, 16, g_sessions[i].src);
    }

    PetAnimState autoState = PET_STATE_IDLE;
    if (hasTyping) {
        autoState = PET_STATE_TYPING;
    } else if (hasThinking) {
        autoState = PET_STATE_THINKING;
    } else if (now < g_happy_until_ms) {
        autoState = PET_STATE_HAPPY;
        if (nextDeadline == 0 || g_happy_until_ms < nextDeadline) nextDeadline = g_happy_until_ms;
        AppendUniqueSource(sources, &srcCount, 16, g_happy_src);
    } else if (now >= g_last_activity_ms + sleepMs) {
        autoState = PET_STATE_SLEEPING;
    } else {
        ULONGLONG sleepAt = g_last_activity_ms + sleepMs;
        if (nextDeadline == 0 || sleepAt < nextDeadline) nextDeadline = sleepAt;
    }

    /* Schedule exact next deadline timer (zero polling!) */
    if (nextDeadline > now) {
        ULONGLONG wait = nextDeadline - now;
        if (wait > 0x7FFFFFF0ULL) wait = 0x7FFFFFF0ULL;
        SetTimer(g_hwnd, TIMER_STATE_CHECK, (UINT)wait + 20, NULL);
    } else {
        KillTimer(g_hwnd, TIMER_STATE_CHECK);
    }

    PetAnimState target = (g_preview_state >= 0 && g_preview_state < PET_STATE_COUNT)
                              ? (PetAnimState)g_preview_state
                              : autoState;

    /* Build joined source string */
    char joinedUtf8[256] = {0};
    char jsonSources[256] = {0};
    size_t jpos = 0, spos = 0;
    for (int i = 0; i < srcCount; ++i) {
        int wn = snprintf(joinedUtf8 + jpos, sizeof(joinedUtf8) - jpos,
                          i == 0 ? "%s" : ", %s", sources[i]);
        if (wn > 0 && jpos + (size_t)wn < sizeof(joinedUtf8)) jpos += (size_t)wn;

        wn = snprintf(jsonSources + spos, sizeof(jsonSources) - spos,
                      i == 0 ? "\"%s\"" : ",\"%s\"", sources[i]);
        if (wn > 0 && spos + (size_t)wn < sizeof(jsonSources)) spos += (size_t)wn;
    }

    wchar_t joinedW[256];
    Utf8ToWide(joinedUtf8, joinedW, 256);

    const wchar_t *label = StateLabelZh(target);
    wchar_t newTip[256];
    wchar_t newSummary[256];

    if (g_preview_state >= 0) {
        swprintf_s(newTip, 256, L"%s · 预览模式", label);
        swprintf_s(newSummary, 256, L"状态: %s (预览模式)", label);
    } else if (srcCount > 0) {
        swprintf_s(newTip, 256, L"%s · %s", label, joinedW);
        if (activeCount > 0) {
            swprintf_s(newSummary, 256, L"状态: %s (%d个会话 · %s)", label, activeCount, joinedW);
        } else {
            swprintf_s(newSummary, 256, L"状态: %s (%s)", label, joinedW);
        }
    } else {
        swprintf_s(newTip, 256, L"%s · 待命", label);
        swprintf_s(newSummary, 256, L"状态: %s (待命)", label);
    }

    AcquireSRWLockExclusive(&g_status_lock);
    wcscpy_s(g_status_tip, 256, newTip);
    wcscpy_s(g_menu_summary, 256, newSummary);
    snprintf(g_status_json, sizeof(g_status_json),
             "{\"state\":\"%s\",\"sessions\":%d,\"sources\":[%s],\"visible\":%s}",
             StateNameEn(target), activeCount, jsonSources, g_visible ? "true" : "false");
    ReleaseSRWLockExclusive(&g_status_lock);

    SetWindowTextW(g_hwnd, newTip);
    AddOrUpdateTrayIcon(false);
    if (g_tooltip_visible) {
        UpdateTooltipText();
    }

    if (target != g_cur_state) {
        g_cur_state = target;
        g_frame_idx = 0;
        if (g_visible) {
            RenderCurrentFrame();
            ScheduleAnimTimer();
        }
    }
}

static int FindOrAllocSession(const char *src, const char *cid, bool create) {
    int freeIdx = -1;
    for (int i = 0; i < MAX_SESSIONS; ++i) {
        if (g_sessions[i].active) {
            if (strcmp(g_sessions[i].src, src) == 0 && strcmp(g_sessions[i].cid, cid) == 0) {
                return i;
            }
        } else if (freeIdx < 0) {
            freeIdx = i;
        }
    }
    if (!create || freeIdx < 0) return -1;
    g_sessions[freeIdx].active = true;
    g_sessions[freeIdx].kind = SESSION_NONE;
    CopyStrSafe(g_sessions[freeIdx].src, MAX_SRC_LEN, src);
    CopyStrSafe(g_sessions[freeIdx].cid, MAX_CID_LEN, cid);
    return freeIdx;
}

static void HandleHookEvent(const HookEventMsg *msg) {
    if (!msg || !msg->event[0]) return;
    ULONGLONG now = GetTickCount64();
    const char *src = msg->src[0] ? msg->src : "win";
    const char *cid = msg->cid[0] ? msg->cid : "default";

    g_last_activity_ms = now;

    if (strcmp(msg->event, "SessionStart") == 0) {
        int idx = FindOrAllocSession(src, cid, false);
        if (idx >= 0) g_sessions[idx].last_seen_ms = now;
    } else if (strcmp(msg->event, "PreInvocation") == 0) {
        int idx = FindOrAllocSession(src, cid, true);
        if (idx >= 0) {
            g_sessions[idx].kind = SESSION_THINKING;
            g_sessions[idx].last_seen_ms = now;
        }
    } else if (strcmp(msg->event, "PreToolUse") == 0) {
        int idx = FindOrAllocSession(src, cid, true);
        if (idx >= 0) {
            g_sessions[idx].kind = SESSION_TYPING;
            g_sessions[idx].last_seen_ms = now;
        }
    } else if (strcmp(msg->event, "Stop") == 0) {
        int idx = FindOrAllocSession(src, cid, false);
        if (idx >= 0) g_sessions[idx].active = false;
        if (strcmp(msg->reason, "NO_TOOL_CALL") == 0) {
            g_happy_until_ms = now + 6000ULL;
            CopyStrSafe(g_happy_src, MAX_SRC_LEN, src);
        }
    }

    RecomputeState();
}

/* ============================================================================
 * Minimal Top-Level JSON String Parser & Winsock2 Server Thread
 * ============================================================================ */

static bool ExtractJsonString(const char *json, size_t len, const char *key, char *out, size_t out_cap) {
    size_t klen = strlen(key);
    size_t i = 0;
    int depth = 0;
    bool inStr = false;
    bool esc = false;

    while (i < len) {
        char c = json[i];
        if (inStr) {
            if (esc) {
                esc = false;
            } else if (c == '\\') {
                esc = true;
            } else if (c == '"') {
                inStr = false;
            }
            ++i;
            continue;
        }

        if (c == '{' || c == '[') {
            depth++;
            ++i;
            continue;
        }
        if (c == '}' || c == ']') {
            depth--;
            ++i;
            continue;
        }
        if (c == '"' && depth == 1) {
            /* Read key */
            size_t kstart = ++i;
            while (i < len) {
                char kc = json[i];
                if (esc) { esc = false; }
                else if (kc == '\\') { esc = true; }
                else if (kc == '"') { break; }
                ++i;
            }
            size_t kend = i;
            if (i < len) ++i; /* closing quote */
            while (i < len && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n')) ++i;
            if (i < len && json[i] == ':') {
                ++i;
                while (i < len && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n')) ++i;
                bool match = (kend - kstart == klen) && (memcmp(json + kstart, key, klen) == 0);
                if (match && i < len && json[i] == '"') {
                    ++i;
                    size_t o = 0;
                    bool ves = false;
                    while (i < len) {
                        char vc = json[i++];
                        if (ves) {
                            ves = false;
                            if (o + 1 < out_cap) {
                                switch (vc) {
                                    case 'n': out[o++] = '\n'; break;
                                    case 'r': out[o++] = '\r'; break;
                                    case 't': out[o++] = '\t'; break;
                                    default:  out[o++] = vc;   break;
                                }
                            }
                        } else if (vc == '\\') {
                            ves = true;
                        } else if (vc == '"') {
                            break;
                        } else {
                            if (o + 1 < out_cap) out[o++] = vc;
                        }
                    }
                    if (out_cap > 0) out[o] = '\0';
                    return true;
                }
            }
            continue;
        }
        if (c == '"') {
            inStr = true;
            esc = false;
        }
        ++i;
    }
    return false;
}

static DWORD WINAPI ServerThreadProc(LPVOID param) {
    (void)param;
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 1;

    SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (ls == INVALID_SOCKET) {
        WSACleanup();
        return 1;
    }

    int yes = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, (const char *)&yes, sizeof(yes));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons((u_short)g_port);

    if (bind(ls, (struct sockaddr *)&addr, sizeof(addr)) == SOCKET_ERROR ||
        listen(ls, 16) == SOCKET_ERROR) {
        closesocket(ls);
        WSACleanup();
        return 1;
    }

    g_listen_sock = ls;

    char buf[MAX_RX_BUF + 1];
    while (!InterlockedCompareExchange(&g_stop_server, 0, 0)) {
        SOCKET cs = accept(ls, NULL, NULL);
        if (cs == INVALID_SOCKET) {
            if (InterlockedCompareExchange(&g_stop_server, 0, 0)) break;
            Sleep(10);
            continue;
        }

        DWORD rcvTimeout = 200;
        setsockopt(cs, SOL_SOCKET, SO_RCVTIMEO, (const char *)&rcvTimeout, sizeof(rcvTimeout));
        setsockopt(cs, SOL_SOCKET, SO_SNDTIMEO, (const char *)&rcvTimeout, sizeof(rcvTimeout));

        int total = 0;
        while (total < MAX_RX_BUF) {
            int n = recv(cs, buf + total, MAX_RX_BUF - total, 0);
            if (n <= 0) break;
            total += n;
            buf[total] = '\0';
            if (memchr(buf, '\n', (size_t)total)) {
                /* Wait for HTTP body if header just arrived */
                if (strncmp(buf, "POST ", 5) == 0) {
                    const char *sep = strstr(buf, "\r\n\r\n");
                    if (sep && strchr(sep + 4, '}')) break;
                } else {
                    break;
                }
            }
        }

        if (total > 0) {
            buf[total] = '\0';
            bool isHttp = (strncmp(buf, "POST ", 5) == 0 || strncmp(buf, "GET ", 4) == 0);

            if (strncmp(buf, "GET /status", 11) == 0) {
                char jcopy[320];
                AcquireSRWLockShared(&g_status_lock);
                strcpy_s(jcopy, sizeof(jcopy), g_status_json);
                ReleaseSRWLockShared(&g_status_lock);

                char resp[512];
                int rlen = snprintf(resp, sizeof(resp),
                                    "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
                                    "Content-Length: %zu\r\nConnection: close\r\n\r\n%s",
                                    strlen(jcopy), jcopy);
                if (rlen > 0) send(cs, resp, rlen, 0);
                closesocket(cs);
                continue;
            }

            const char *json = buf;
            if (isHttp) {
                const char *sep = strstr(buf, "\r\n\r\n");
                json = sep ? (sep + 4) : buf;
                const char *ok = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
                                 "Content-Length: 2\r\nConnection: close\r\n\r\n{}";
                send(cs, ok, (int)strlen(ok), 0);
            }

            size_t jlen = strlen(json);
            HookEventMsg *msg = (HookEventMsg *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(HookEventMsg));
            if (msg) {
                if (!ExtractJsonString(json, jlen, "event", msg->event, MAX_EVENT_LEN)) {
                    ExtractJsonString(json, jlen, "hookEventName", msg->event, MAX_EVENT_LEN);
                }
                if (!ExtractJsonString(json, jlen, "cid", msg->cid, MAX_CID_LEN)) {
                    ExtractJsonString(json, jlen, "conversationId", msg->cid, MAX_CID_LEN);
                }
                if (!ExtractJsonString(json, jlen, "reason", msg->reason, MAX_REASON_LEN)) {
                    ExtractJsonString(json, jlen, "terminationReason", msg->reason, MAX_REASON_LEN);
                }
                ExtractJsonString(json, jlen, "src", msg->src, MAX_SRC_LEN);

                if (msg->event[0]) {
                    if (!PostMessageW(g_hwnd, WM_APP_HOOK_EVENT, 0, (LPARAM)msg)) {
                        HeapFree(GetProcessHeap(), 0, msg);
                    }
                } else {
                    HeapFree(GetProcessHeap(), 0, msg);
                }
            }
        }
        closesocket(cs);
    }

    closesocket(ls);
    g_listen_sock = INVALID_SOCKET;
    WSACleanup();
    return 0;
}

/* ============================================================================
 * Context Menu (Shared by Pet Right-Click & Tray Right-Click)
 * ============================================================================ */

static bool ScaleEq(float a, float b) {
    float d = a - b;
    return (d < 0 ? -d : d) < 0.02f;
}

static void ShowContextMenu(void) {
    HideTooltip();
    HMENU hMenu = CreatePopupMenu();
    HMENU hScale = CreatePopupMenu();
    HMENU hPreview = CreatePopupMenu();
    if (!hMenu || !hScale || !hPreview) return;

    wchar_t summary[256];
    AcquireSRWLockShared(&g_status_lock);
    wcscpy_s(summary, 256, g_menu_summary);
    ReleaseSRWLockShared(&g_status_lock);

    AppendMenuW(hMenu, MF_STRING | MF_GRAYED | MF_DISABLED, IDM_STATUS_SUMMARY, summary);
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hMenu, MF_STRING, IDM_TOGGLE_VISIBLE, g_visible ? L"隐藏到托盘" : L"显示桌宠");
    AppendMenuW(hMenu, MF_STRING | (g_topmost ? MF_CHECKED : 0), IDM_TOGGLE_TOPMOST, L"始终置顶");
    AppendMenuW(hMenu, MF_STRING | (g_clickthrough ? MF_CHECKED : 0), IDM_TOGGLE_CLICKTHROUGH, L"鼠标穿透");

    /* Scale submenu */
    AppendMenuW(hScale, MF_STRING, IDM_SCALE_075, L"0.75×");
    AppendMenuW(hScale, MF_STRING, IDM_SCALE_100, L"1.0×");
    AppendMenuW(hScale, MF_STRING, IDM_SCALE_125, L"1.25×");
    AppendMenuW(hScale, MF_STRING, IDM_SCALE_150, L"1.5×");
    AppendMenuW(hScale, MF_STRING, IDM_SCALE_200, L"2.0×");
    UINT scaleCheck = IDM_SCALE_100;
    if (ScaleEq(g_scale, 0.75f)) scaleCheck = IDM_SCALE_075;
    else if (ScaleEq(g_scale, 1.00f)) scaleCheck = IDM_SCALE_100;
    else if (ScaleEq(g_scale, 1.25f)) scaleCheck = IDM_SCALE_125;
    else if (ScaleEq(g_scale, 1.50f)) scaleCheck = IDM_SCALE_150;
    else if (ScaleEq(g_scale, 2.00f)) scaleCheck = IDM_SCALE_200;
    CheckMenuRadioItem(hScale, IDM_SCALE_075, IDM_SCALE_200, scaleCheck, MF_BYCOMMAND);
    AppendMenuW(hMenu, MF_POPUP, (UINT_PTR)hScale, L"缩放倍率");

    /* State preview submenu */
    AppendMenuW(hPreview, MF_STRING, IDM_PREVIEW_AUTO, L"恢复自动");
    AppendMenuW(hPreview, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hPreview, MF_STRING, IDM_PREVIEW_IDLE, L"发呆");
    AppendMenuW(hPreview, MF_STRING, IDM_PREVIEW_THINKING, L"思考");
    AppendMenuW(hPreview, MF_STRING, IDM_PREVIEW_TYPING, L"打字");
    AppendMenuW(hPreview, MF_STRING, IDM_PREVIEW_HAPPY, L"开心");
    AppendMenuW(hPreview, MF_STRING, IDM_PREVIEW_SLEEPING, L"睡觉");
    UINT prevCheck = IDM_PREVIEW_AUTO;
    if (g_preview_state >= 0 && g_preview_state < PET_STATE_COUNT) {
        prevCheck = IDM_PREVIEW_IDLE + (UINT)g_preview_state;
    }
    CheckMenuRadioItem(hPreview, IDM_PREVIEW_AUTO, IDM_PREVIEW_SLEEPING, prevCheck, MF_BYCOMMAND);
    AppendMenuW(hMenu, MF_POPUP, (UINT_PTR)hPreview, L"状态预览");

    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hMenu, MF_STRING | (IsAutorunEnabled() ? MF_CHECKED : 0), IDM_TOGGLE_AUTORUN, L"开机自启");
    AppendMenuW(hMenu, MF_STRING, IDM_EXIT, L"退出");

    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(g_hwnd);
    UINT cmd = TrackPopupMenu(hMenu, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY,
                              pt.x, pt.y, 0, g_hwnd, NULL);
    PostMessageW(g_hwnd, WM_NULL, 0, 0);
    DestroyMenu(hMenu);

    switch (cmd) {
        case IDM_TOGGLE_VISIBLE:
            if (g_visible) HideToTray();
            else ShowFromTray();
            RecomputeState();
            break;
        case IDM_TOGGLE_TOPMOST:
            g_topmost = !g_topmost;
            ApplyWindowExStyles();
            SaveConfig();
            break;
        case IDM_TOGGLE_CLICKTHROUGH:
            g_clickthrough = !g_clickthrough;
            ApplyWindowExStyles();
            SaveConfig();
            break;
        case IDM_SCALE_075: SetScaleAnchored(0.75f); break;
        case IDM_SCALE_100: SetScaleAnchored(1.00f); break;
        case IDM_SCALE_125: SetScaleAnchored(1.25f); break;
        case IDM_SCALE_150: SetScaleAnchored(1.50f); break;
        case IDM_SCALE_200: SetScaleAnchored(2.00f); break;
        case IDM_PREVIEW_AUTO:     g_preview_state = -1; RecomputeState(); break;
        case IDM_PREVIEW_IDLE:     g_preview_state = PET_STATE_IDLE; RecomputeState(); break;
        case IDM_PREVIEW_THINKING: g_preview_state = PET_STATE_THINKING; RecomputeState(); break;
        case IDM_PREVIEW_TYPING:   g_preview_state = PET_STATE_TYPING; RecomputeState(); break;
        case IDM_PREVIEW_HAPPY:    g_preview_state = PET_STATE_HAPPY; RecomputeState(); break;
        case IDM_PREVIEW_SLEEPING: g_preview_state = PET_STATE_SLEEPING; RecomputeState(); break;
        case IDM_TOGGLE_AUTORUN:
            ToggleAutorun();
            break;
        case IDM_EXIT:
            DestroyWindow(g_hwnd);
            break;
    }
}

/* ============================================================================
 * Window Procedure
 * ============================================================================ */

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == g_msgTaskbarCreated && g_msgTaskbarCreated != 0) {
        AddOrUpdateTrayIcon(true);
        return 0;
    }

    switch (msg) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;

        case WM_LBUTTONDOWN:
            HideTooltip();
            g_mouse_down = true;
            g_dragging = false;
            GetCursorPos(&g_drag_start_cursor);
            g_drag_start_win_x = g_win_x;
            g_drag_start_win_y = g_win_y;
            SetCapture(hwnd);
            return 0;

        case WM_MOUSEMOVE:
            if (g_mouse_down) {
                POINT pt;
                GetCursorPos(&pt);
                int dx = pt.x - g_drag_start_cursor.x;
                int dy = pt.y - g_drag_start_cursor.y;
                if (!g_dragging && (dx * dx + dy * dy >= 25)) {
                    g_dragging = true;
                }
                if (g_dragging) {
                    g_win_x = g_drag_start_win_x + dx;
                    g_win_y = g_drag_start_win_y + dy;
                    SetWindowPos(hwnd, NULL, g_win_x, g_win_y, 0, 0,
                                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                }
            } else if (!g_tracking_mouse) {
                TRACKMOUSEEVENT tme;
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_HOVER | TME_LEAVE;
                tme.hwndTrack = hwnd;
                tme.dwHoverTime = 350;
                if (TrackMouseEvent(&tme)) g_tracking_mouse = true;
            }
            return 0;

        case WM_LBUTTONUP:
            if (g_mouse_down) {
                g_mouse_down = false;
                ReleaseCapture();
                if (g_dragging) {
                    g_dragging = false;
                    ClampToMonitor(&g_win_x, &g_win_y, g_buf_w, g_buf_h);
                    SetWindowPos(hwnd, NULL, g_win_x, g_win_y, 0, 0,
                                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                    SaveConfig();
                } else {
                    StartBounce();
                }
            }
            return 0;

        case WM_RBUTTONUP:
            ShowContextMenu();
            return 0;

        case WM_MOUSEHOVER:
            if (!g_dragging) ShowTooltipNearPet();
            return 0;

        case WM_MOUSELEAVE:
            g_tracking_mouse = false;
            HideTooltip();
            return 0;

        case WM_TIMER:
            if (wParam == TIMER_ANIM) {
                KillTimer(hwnd, TIMER_ANIM);
                if (g_visible) {
                    const PetAnim *anim = &g_pet_anims[g_cur_state];
                    g_frame_idx = (uint16_t)((g_frame_idx + 1) % anim->frame_count);
                    RenderCurrentFrame();
                    ScheduleAnimTimer();
                }
            } else if (wParam == TIMER_BOUNCE) {
                if (g_visible) RenderCurrentFrame();
                else KillTimer(hwnd, TIMER_BOUNCE);
            } else if (wParam == TIMER_STATE_CHECK) {
                RecomputeState();
            }
            return 0;

        case WM_APP_TRAYICON:
            if (lParam == WM_LBUTTONUP) {
                if (g_visible) HideToTray();
                else ShowFromTray();
                RecomputeState();
            } else if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU) {
                ShowContextMenu();
            }
            return 0;

        case WM_APP_SHOW:
            ShowFromTray();
            RecomputeState();
            return 0;

        case WM_APP_HOOK_EVENT: {
            HookEventMsg *hm = (HookEventMsg *)lParam;
            if (hm) {
                HandleHookEvent(hm);
                HeapFree(GetProcessHeap(), 0, hm);
            }
            return 0;
        }

        case WM_DPICHANGED: {
            UINT newDpi = HIWORD(wParam);
            if (newDpi >= 72 && newDpi <= 480) {
                int oldFootX = g_win_x + g_anchor_px_x;
                int oldFootY = g_win_y + g_anchor_px_y;
                g_dpi = newDpi;
                EnsureSurface();
                g_win_x = oldFootX - g_anchor_px_x;
                g_win_y = oldFootY - g_anchor_px_y;
                ClampToMonitor(&g_win_x, &g_win_y, g_buf_w, g_buf_h);
                if (g_visible) RenderCurrentFrame();
            }
            return 0;
        }

        case WM_DISPLAYCHANGE:
            ClampToMonitor(&g_win_x, &g_win_y, g_buf_w, g_buf_h);
            if (g_visible) RenderCurrentFrame();
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, TIMER_ANIM);
            KillTimer(hwnd, TIMER_BOUNCE);
            KillTimer(hwnd, TIMER_STATE_CHECK);
            HideTooltip();
            RemoveTrayIcon();
            SaveConfig();
            PostQuitMessage(0);
            return 0;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

/* ============================================================================
 * Entry Point
 * ============================================================================ */

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPWSTR lpCmdLine, int nCmdShow) {
    (void)hPrevInstance; (void)lpCmdLine; (void)nCmdShow;
    g_hInst = hInstance;

    EnablePerMonitorDpiV2();

    HANDLE hMutex = CreateMutexW(NULL, TRUE, MUTEX_NAME);
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(WND_CLASS_NAME, NULL);
        if (existing) PostMessageW(existing, WM_APP_SHOW, 0, 0);
        if (hMutex) CloseHandle(hMutex);
        return 0;
    }

    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_WIN95_CLASSES };
    InitCommonControlsEx(&icc);

    InitPaths();
    LoadConfig();

    /* Unpack pixel pool once at startup */
    g_pixel_pool = (uint8_t *)HeapAlloc(GetProcessHeap(), 0, PET_PIXELS_RAW_SIZE);
    if (!g_pixel_pool) {
        if (hMutex) CloseHandle(hMutex);
        return 1;
    }
    LzssDecompress(g_pet_pixels_comp, PET_PIXELS_COMP_SIZE, g_pixel_pool, PET_PIXELS_RAW_SIZE);

    g_appIcon = (HICON)LoadImageW(hInstance, MAKEINTRESOURCEW(IDI_APPICON),
                                  IMAGE_ICON, 0, 0, LR_DEFAULTSIZE);
    if (!g_appIcon) g_appIcon = LoadIconW(NULL, IDI_APPLICATION);

    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize        = sizeof(wc);
    wc.style         = 0;
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInstance;
    wc.hIcon         = g_appIcon;
    wc.hCursor       = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = WND_CLASS_NAME;
    if (!RegisterClassExW(&wc)) {
        HeapFree(GetProcessHeap(), 0, g_pixel_pool);
        if (hMutex) CloseHandle(hMutex);
        return 1;
    }

    g_dpi = QueryWindowDpi(NULL);
    EnsureSurface();

    if (!g_has_saved_pos) {
        RECT wa;
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
        g_win_x = wa.right - g_buf_w - 24;
        g_win_y = wa.bottom - g_buf_h - 24;
    }
    ClampToMonitor(&g_win_x, &g_win_y, g_buf_w, g_buf_h);

    DWORD exStyle = WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
    if (g_topmost)      exStyle |= WS_EX_TOPMOST;
    if (g_clickthrough) exStyle |= WS_EX_TRANSPARENT;

    g_hwnd = CreateWindowExW(exStyle, WND_CLASS_NAME, L"发呆 · 待命",
                             WS_POPUP, g_win_x, g_win_y, g_buf_w, g_buf_h,
                             NULL, NULL, hInstance, NULL);
    if (!g_hwnd) {
        FreeSurface();
        HeapFree(GetProcessHeap(), 0, g_pixel_pool);
        if (hMutex) CloseHandle(hMutex);
        return 1;
    }

    /* Update DPI accurately for the created window */
    UINT wDpi = QueryWindowDpi(g_hwnd);
    if (wDpi != g_dpi) {
        g_dpi = wDpi;
        EnsureSurface();
        ClampToMonitor(&g_win_x, &g_win_y, g_buf_w, g_buf_h);
    }

    /* Create native non-activating tracking tooltip */
    g_tooltip = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                                TOOLTIPS_CLASSW, NULL,
                                WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP,
                                CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                                g_hwnd, NULL, hInstance, NULL);
    if (g_tooltip) {
        TTTOOLINFOW ti;
        memset(&ti, 0, sizeof(ti));
        ti.cbSize = sizeof(ti);
        ti.uFlags = TTF_TRACK | TTF_ABSOLUTE;
        ti.hwnd = g_hwnd;
        ti.uId = 1;
        ti.lpszText = L"发呆 · 待命";
        SendMessageW(g_tooltip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
    }

    g_last_activity_ms = GetTickCount64();
    AddOrUpdateTrayIcon(true);
    RecomputeState();

    ShowWindow(g_hwnd, SW_SHOWNOACTIVATE);
    RenderCurrentFrame();
    ScheduleAnimTimer();

    /* Start background Winsock2 listener on 127.0.0.1:<port> */
    g_server_thread = CreateThread(NULL, 64 * 1024, ServerThreadProc, NULL, 0, NULL);

    /* Event-driven message loop (0% CPU when idle/hidden) */
    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }

    /* Clean shutdown of listener thread */
    InterlockedExchange(&g_stop_server, 1);
    if (g_listen_sock != INVALID_SOCKET) {
        closesocket(g_listen_sock);
        g_listen_sock = INVALID_SOCKET;
    }
    if (g_server_thread) {
        WaitForSingleObject(g_server_thread, 500);
        CloseHandle(g_server_thread);
        g_server_thread = NULL;
    }

    FreeSurface();
    if (g_x_lut) free(g_x_lut);
    if (g_pixel_pool) HeapFree(GetProcessHeap(), 0, g_pixel_pool);
    if (hMutex) CloseHandle(hMutex);
    return 0;
}
