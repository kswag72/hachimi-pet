/*
 * Hachimi Deskpet (Zero-CRT Pure Win32 C)
 * Ultra-lightweight pixel cat desktop pet synchronized with Antigravity hooks
 * over 127.0.0.1:47832 (Windows local + WSL2 Ubuntu + SSH RemoteForward).
 *
 * Linked with /NODEFAULTLIB: zero CRT DLLs, zero Electron / Qt / .NET / WebView2 / GDI+ / Python.
 * Assets packed as a single Windows native LZMS blob (unpacked once at startup via cabinet.dll).
 */

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <intrin.h>
#include <stdint.h>
#include <stdbool.h>

#include "pet_assets.h"

/* Required by MSVC x64 when using floating-point without CRT */
int _fltused = 0x9875;

#pragma function(memset, memcpy)
void *memset(void *dst, int val, size_t n) {
    __stosb((unsigned char *)dst, (unsigned char)val, n);
    return dst;
}
void *memcpy(void *dst, const void *src, size_t n) {
    __movsb((unsigned char *)dst, (const unsigned char *)src, n);
    return dst;
}

/* Resource & Window Constants */
#define IDI_APPICON             101
#define WM_APP_TRAYICON         (WM_APP + 1)
#define WM_APP_HOOK_EVENT       (WM_APP + 2)
#define WM_APP_SHOW             (WM_APP + 3)

#define TIMER_ANIM              1
#define TIMER_BOUNCE            2
#define TIMER_STATE_CHECK       3
#define TIMER_PHYSICS           4
#define TIMER_PARTICLES         5

/* Stage padding in 132x140 logical units so squash/stretch never clips */
#define STAGE_PAD_LEFT          8
#define STAGE_PAD_RIGHT         8
#define STAGE_PAD_TOP           8
#define STAGE_PAD_BOTTOM        0
#define CANVAS_LOGICAL_W        (PET_STAGE_W + STAGE_PAD_LEFT + STAGE_PAD_RIGHT) /* 148 */
#define CANVAS_LOGICAL_H        (PET_STAGE_H + STAGE_PAD_TOP  + STAGE_PAD_BOTTOM)/* 148 */
#define CANVAS_ANCHOR_X         (PET_ANCHOR_X + STAGE_PAD_LEFT)                  /* 72  */
#define CANVAS_ANCHOR_Y         (PET_ANCHOR_Y + STAGE_PAD_TOP)                   /* 148 */

/* Bounce animations: click (0.26s), landing cushion (0.30s), scruff glide (0.11s) */
#define BOUNCE_DURATION_MS      260
#define LAND_BOUNCE_DURATION_MS 300
#define GRAB_GLIDE_DURATION_MS  110

/* Random consecutive clicks to wake up from sleeping */
#define WAKE_CLICKS_MIN         3
#define WAKE_CLICKS_MAX         7
#define WAKE_CLICK_WINDOW_MS    1500

/* Particles & velocity history */
#define MAX_PARTICLES           10
#define VEL_HIST_N              4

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
#define IDM_TOGGLE_GRAVITY      1005
#define IDM_TOGGLE_FLIP         1006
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
#define IDM_PREVIEW_PICKED      1026
#define IDM_PREVIEW_FALLING     1027
#define IDM_TOGGLE_AUTORUN      1030
#define IDM_EXIT                1099

static const wchar_t *WND_CLASS_NAME    = L"HachimiDeskpetClass";
static const wchar_t *SHADOW_CLASS_NAME = L"HachimiShadowClass";
static const wchar_t *MUTEX_NAME        = L"Local\\HachimiDeskpetWinSingleInstance";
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

typedef enum PhysMode {
    PHYS_NONE = 0,
    PHYS_PICKED = 1,
    PHYS_FALLING = 2,
    PHYS_LANDING = 3,
    PHYS_SLIDING = 4
} PhysMode;

typedef enum ParticleKind {
    PT_NONE  = 0,
    PT_ZZZ_S = 1,
    PT_ZZZ_L = 2,
    PT_HEART = 3,
    PT_STAR  = 4
} ParticleKind;

typedef struct Particle {
    ParticleKind kind;
    float        x, y;
    float        vx, vy;
    ULONGLONG    born_ms;
    DWORD        life_ms;
} Particle;

typedef struct VelSample {
    POINT     pt;
    ULONGLONG t_ms;
} VelSample;

/* Global state */
static HWND             g_hwnd = NULL;
static HWND             g_shadow_hwnd = NULL;
static HWND             g_tooltip = NULL;
static UINT             g_msgTaskbarCreated = 0;
static HICON            g_appIcon = NULL;
static wchar_t          g_exePath[MAX_PATH];
static wchar_t          g_iniPath[MAX_PATH];

/* Unpacked single asset blob: [palettes][frames][pixels] */
static uint8_t         *g_asset_blob = NULL;
static const uint32_t  *g_palettes = NULL;
static const PetFrame  *g_frames = NULL;
static const uint8_t   *g_pixel_pool = NULL;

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
static DWORD            g_min_state_hold_ms = 650;
static bool             g_gravity_drop = false;
static bool             g_flip_x = false;
static DWORD            g_long_task_sec = 60;
static ULONGLONG        g_busy_start_ms = 0;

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

/* Landing-spot shadow surface */
static HDC              g_sh_dc = NULL;
static HBITMAP          g_sh_dib = NULL;
static HGDIOBJ          g_sh_old_bmp = NULL;
static uint32_t        *g_sh_bits = NULL;
static int              g_sh_w = 0;
static int              g_sh_h = 0;
static bool             g_sh_visible = false;
static bool             g_sh_dark_bg = false;
static ULONGLONG        g_sh_last_sample_ms = 0;
static int              g_sh_last_sx = -99999;
static int              g_sh_last_sy = -99999;

/* Pick-up origin & smooth scruff glide */
static int              g_grab_orig_x = 0;
static int              g_grab_orig_y = 0;
static int              g_grab_off_x = 0;
static int              g_grab_off_y = 0;
static int              g_last_drag_dx = 0;
static int              g_last_drag_dy = 0;
static ULONGLONG        g_grab_start_ms = 0;
static bool             g_grab_gliding = false;
static bool             g_in_place_locked = false;

/* Animation & bounce */
static PetAnimState     g_cur_state = PET_STATE_IDLE;
static ULONGLONG        g_state_entered_ms = 0;
static int              g_preview_state = -1; /* -1 = auto */
static uint16_t         g_frame_idx = 0;
static bool             g_bouncing = false;
static bool             g_landing_bounce = false;
static ULONGLONG        g_bounce_start_ms = 0;

/* Pick-up & gravity fall physics */
static PhysMode         g_phys_mode = PHYS_NONE;
static float            g_fall_x = 0.0f;
static float            g_fall_y = 0.0f;
static float            g_fall_vx = 0.0f;
static float            g_fall_vy = 0.0f;
static int              g_fall_ground_y = 0;
static ULONGLONG        g_fall_last_ms = 0;
static VelSample        g_vel_hist[VEL_HIST_N];
static int              g_vel_idx = 0;
static int              g_vel_cnt = 0;

/* Procedural pixel particles & petting */
static Particle         g_particles[MAX_PARTICLES];
static ULONGLONG        g_last_zzz_ms = 0;
static int              g_pet_last_x = 0;
static int              g_pet_accum_dx = 0;
static int              g_pet_dir = 0;
static int              g_pet_reversals = 0;
static ULONGLONG        g_pet_last_ms = 0;
static ULONGLONG        g_pet_cooldown_until_ms = 0;

/* Mouse interaction */
static bool             g_mouse_down = false;
static bool             g_dragging = false;
static POINT            g_drag_start_cursor = {0, 0};
static int              g_drag_start_win_x = 0;
static int              g_drag_start_win_y = 0;
static bool             g_tracking_mouse = false;
static bool             g_tooltip_visible = false;
static uint32_t         g_rng_state = 0;
static int              g_wake_click_count = 0;
static int              g_wake_clicks_needed = 0;
static ULONGLONG        g_wake_last_click_ms = 0;

/* State machine */
static SessionEntry     g_sessions[MAX_SESSIONS];
static ULONGLONG        g_last_activity_ms = 0;
static ULONGLONG        g_happy_until_ms = 0;
static char             g_happy_src[MAX_SRC_LEN];

/* Status snapshot shared with TCP GET /status thread */
static SRWLOCK          g_status_lock = SRWLOCK_INIT;
static char             g_status_json[384];
static wchar_t          g_status_tip[256];
static wchar_t          g_menu_summary[256];

/* Winsock listener thread */
static volatile LONG    g_stop_server = 0;
static SOCKET           g_listen_sock = INVALID_SOCKET;
static HANDLE           g_server_thread = NULL;

/* ============================================================================
 * Minimal Zero-CRT Helpers
 * ============================================================================ */

static size_t StrLenA(const char *s) {
    size_t n = 0;
    while (s[n]) ++n;
    return n;
}

static bool MemEq(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        if (a[i] != b[i]) return false;
    }
    return true;
}

static bool StrEqA(const char *a, const char *b) {
    while (*a && *b) {
        if (*a != *b) return false;
        ++a; ++b;
    }
    return (*a == *b);
}

static bool StrStartsWithA(const char *s, const char *prefix) {
    while (*prefix) {
        if (*s++ != *prefix++) return false;
    }
    return true;
}

static const char *MemChrA(const char *s, char ch, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        if (s[i] == ch) return s + i;
    }
    return NULL;
}

static const char *StrChrA(const char *s, char ch) {
    while (*s) {
        if (*s == ch) return s;
        ++s;
    }
    return NULL;
}

static const char *StrStrA(const char *hay, const char *needle) {
    size_t nlen = StrLenA(needle);
    if (nlen == 0) return hay;
    for (; *hay; ++hay) {
        if (*hay == *needle && MemEq(hay, needle, nlen)) return hay;
    }
    return NULL;
}

static void CopyStrSafeA(char *dst, size_t dst_cap, const char *src) {
    if (dst_cap == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t i = 0;
    while (src[i] && i + 1 < dst_cap) {
        dst[i] = src[i];
        ++i;
    }
    dst[i] = '\0';
}

static size_t AppendStrA(char *dst, size_t cap, size_t pos, const char *s) {
    while (*s && pos + 1 < cap) dst[pos++] = *s++;
    if (pos < cap) dst[pos] = '\0';
    return pos;
}

static size_t AppendUintA(char *dst, size_t cap, size_t pos, unsigned int v) {
    char tmp[16];
    int len = 0;
    if (v == 0) {
        tmp[len++] = '0';
    } else {
        while (v > 0 && len < 16) {
            tmp[len++] = (char)('0' + (v % 10));
            v /= 10;
        }
    }
    while (len > 0 && pos + 1 < cap) dst[pos++] = tmp[--len];
    if (pos < cap) dst[pos] = '\0';
    return pos;
}

static int ParseIntW(const wchar_t *s) {
    int sign = 1;
    int v = 0;
    while (*s == L' ' || *s == L'\t') ++s;
    if (*s == L'-') { sign = -1; ++s; }
    else if (*s == L'+') { ++s; }
    while (*s >= L'0' && *s <= L'9') {
        v = v * 10 + (int)(*s - L'0');
        ++s;
    }
    return sign * v;
}

static float ParseScaleW(const wchar_t *s) {
    float v = 0.0f;
    while (*s == L' ' || *s == L'\t') ++s;
    while (*s >= L'0' && *s <= L'9') {
        v = v * 10.0f + (float)(*s - L'0');
        ++s;
    }
    if (*s == L'.') {
        ++s;
        float place = 0.1f;
        while (*s >= L'0' && *s <= L'9') {
            v += (float)(*s - L'0') * place;
            place *= 0.1f;
            ++s;
        }
    }
    return v;
}

static void FormatScaleW(wchar_t *buf, float s) {
    int hundredths = (int)(s * 100.0f + 0.5f);
    wsprintfW(buf, L"%d.%02d", hundredths / 100, hundredths % 100);
}

static void CopyStrSafeW(wchar_t *dst, int cap, const wchar_t *src) {
    if (cap <= 0) return;
    if (!src) { dst[0] = L'\0'; return; }
    lstrcpynW(dst, src, cap);
}

static void Utf8ToWide(const char *src, wchar_t *dst, int dst_cap) {
    if (!dst || dst_cap <= 0) return;
    if (!src || !src[0]) { dst[0] = L'\0'; return; }
    int n = MultiByteToWideChar(CP_UTF8, 0, src, -1, dst, dst_cap);
    if (n <= 0) dst[0] = L'\0';
    dst[dst_cap - 1] = L'\0';
}

static uint32_t NextRand32(void) {
    uint32_t x = g_rng_state;
    if (x == 0) {
        x = (uint32_t)(GetTickCount64() ^ __rdtsc() ^ ((uint64_t)GetCurrentProcessId() << 16));
        if (x == 0) x = 0x9E3779B9u;
    }
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rng_state = x;
    return x;
}

static int RollWakeClicks(void) {
    g_rng_state ^= (uint32_t)(GetTickCount64() ^ __rdtsc());
    return WAKE_CLICKS_MIN + (int)(NextRand32() % (uint32_t)(WAKE_CLICKS_MAX - WAKE_CLICKS_MIN + 1));
}

static const wchar_t *StateLabelZh(PetAnimState st) {
    switch (st) {
        case PET_STATE_IDLE:     return L"发呆";
        case PET_STATE_THINKING: return L"思考中";
        case PET_STATE_TYPING:   return L"打字中";
        case PET_STATE_HAPPY:    return L"开心";
        case PET_STATE_SLEEPING: return L"睡觉中";
        case PET_STATE_PICKED:   return L"被拎起";
        case PET_STATE_FALLING:  return L"下落中";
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
        case PET_STATE_PICKED:   return "picked";
        case PET_STATE_FALLING:  return "falling";
        default:                 return "idle";
    }
}

/* ============================================================================
 * Startup Asset Decompression (Windows native cabinet.dll LZMS)
 * ============================================================================ */

static bool UnpackAssetBlob(void) {
    typedef BOOL(WINAPI *PFN_CreateDecompressor)(DWORD, LPVOID, PVOID *);
    typedef BOOL(WINAPI *PFN_Decompress)(PVOID, LPCVOID, SIZE_T, PVOID, SIZE_T, PSIZE_T);
    typedef BOOL(WINAPI *PFN_CloseDecompressor)(PVOID);

    g_asset_blob = (uint8_t *)HeapAlloc(GetProcessHeap(), 0, PET_BLOB_RAW_SIZE);
    if (!g_asset_blob) return false;

    HMODULE hCab = LoadLibraryW(L"cabinet.dll");
    if (!hCab) return false;

    PFN_CreateDecompressor pCreate = (PFN_CreateDecompressor)GetProcAddress(hCab, "CreateDecompressor");
    PFN_Decompress         pDecomp = (PFN_Decompress)GetProcAddress(hCab, "Decompress");
    PFN_CloseDecompressor  pClose  = (PFN_CloseDecompressor)GetProcAddress(hCab, "CloseDecompressor");

    bool ok = false;
    if (pCreate && pDecomp && pClose) {
        PVOID hDec = NULL;
        if (pCreate(PET_COMPRESS_ALGO, NULL, &hDec) && hDec) {
            SIZE_T outSize = 0;
            if (pDecomp(hDec, g_pet_blob_comp, PET_BLOB_COMP_SIZE,
                        g_asset_blob, PET_BLOB_RAW_SIZE, &outSize) &&
                outSize == PET_BLOB_RAW_SIZE) {
                ok = true;
            }
            pClose(hDec);
        }
    }
    FreeLibrary(hCab);

    if (ok) {
        g_palettes   = (const uint32_t *)(g_asset_blob + PET_PALETTES_OFFSET);
        g_frames     = (const PetFrame *)(g_asset_blob + PET_FRAMES_OFFSET);
        g_pixel_pool = g_asset_blob + PET_PIXELS_OFFSET;
    }
    return ok;
}

/* ============================================================================
 * INI Config & Autorun
 * ============================================================================ */

static void InitPaths(void) {
    DWORD len = GetModuleFileNameW(NULL, g_exePath, MAX_PATH);
    if (len >= MAX_PATH) len = MAX_PATH - 1;
    g_exePath[len] = L'\0';
    CopyStrSafeW(g_iniPath, MAX_PATH, g_exePath);

    wchar_t *slash = NULL;
    for (wchar_t *p = g_iniPath; *p; ++p) {
        if (*p == L'\\') slash = p;
    }
    if (slash) {
        CopyStrSafeW(slash + 1, MAX_PATH - (int)(slash + 1 - g_iniPath), L"hachimi-deskpet.ini");
    } else {
        CopyStrSafeW(g_iniPath, MAX_PATH, L"hachimi-deskpet.ini");
    }
}

static void LoadConfig(void) {
    wchar_t buf[64];

    if (GetPrivateProfileStringW(L"Settings", L"X", L"", buf, 64, g_iniPath) > 0) {
        g_win_x = ParseIntW(buf);
        if (GetPrivateProfileStringW(L"Settings", L"Y", L"", buf, 64, g_iniPath) > 0) {
            g_win_y = ParseIntW(buf);
            g_has_saved_pos = true;
        }
    }

    if (GetPrivateProfileStringW(L"Settings", L"Scale", L"1.0", buf, 64, g_iniPath) > 0) {
        float s = ParseScaleW(buf);
        if (s >= 0.5f && s <= 3.0f) g_scale = s;
    }

    g_topmost      = GetPrivateProfileIntW(L"Settings", L"AlwaysOnTop", 1, g_iniPath) != 0;
    g_clickthrough = GetPrivateProfileIntW(L"Settings", L"ClickThrough", 0, g_iniPath) != 0;

    int port = (int)GetPrivateProfileIntW(L"Settings", L"Port", 47832, g_iniPath);
    if (port > 0 && port <= 65535) g_port = port;

    DWORD envLen = GetEnvironmentVariableW(L"HACHIMI_PORT", buf, 64);
    if (envLen > 0 && envLen < 64) {
        int ep = ParseIntW(buf);
        if (ep > 0 && ep <= 65535) g_port = ep;
    }

    DWORD sleepSec = (DWORD)GetPrivateProfileIntW(L"Settings", L"IdleToSleepTimeout", 300, g_iniPath);
    if (sleepSec >= 5 && sleepSec <= 86400) g_idle_to_sleep_sec = sleepSec;

    DWORD staleSec = (DWORD)GetPrivateProfileIntW(L"Settings", L"StaleSessionTimeout", 180, g_iniPath);
    if (staleSec >= 5 && staleSec <= 86400) g_stale_session_sec = staleSec;

    DWORD holdMs = (DWORD)GetPrivateProfileIntW(L"Settings", L"MinStateHoldMs", 650, g_iniPath);
    if (holdMs <= 5000) g_min_state_hold_ms = holdMs;

    g_gravity_drop = GetPrivateProfileIntW(L"Settings", L"GravityDrop", 0, g_iniPath) != 0;
    g_flip_x       = GetPrivateProfileIntW(L"Settings", L"FlipX", 0, g_iniPath) != 0;

    DWORD longSec = (DWORD)GetPrivateProfileIntW(L"Settings", L"LongTaskSec", 60, g_iniPath);
    if (longSec <= 3600) g_long_task_sec = longSec;
}

static void SaveConfig(void) {
    wchar_t buf[64];
    wsprintfW(buf, L"%d", g_win_x);
    WritePrivateProfileStringW(L"Settings", L"X", buf, g_iniPath);
    wsprintfW(buf, L"%d", g_win_y);
    WritePrivateProfileStringW(L"Settings", L"Y", buf, g_iniPath);
    FormatScaleW(buf, g_scale);
    WritePrivateProfileStringW(L"Settings", L"Scale", buf, g_iniPath);
    WritePrivateProfileStringW(L"Settings", L"AlwaysOnTop", g_topmost ? L"1" : L"0", g_iniPath);
    WritePrivateProfileStringW(L"Settings", L"ClickThrough", g_clickthrough ? L"1" : L"0", g_iniPath);
    WritePrivateProfileStringW(L"Settings", L"GravityDrop", g_gravity_drop ? L"1" : L"0", g_iniPath);
    WritePrivateProfileStringW(L"Settings", L"FlipX", g_flip_x ? L"1" : L"0", g_iniPath);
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
        wsprintfW(val, L"\"%s\"", g_exePath);
        DWORD cb = (DWORD)((lstrlenW(val) + 1) * sizeof(wchar_t));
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
        if (pSetCtx((DPI_AWARENESS_CONTEXT)-4)) return;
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

    if (g_dib && g_buf_w == w && g_buf_h == h) return true;

    FreeSurface();

    HDC screenDC = GetDC(NULL);
    g_mem_dc = CreateCompatibleDC(screenDC);
    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = w;
    bmi.bmiHeader.biHeight      = -h;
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
        int *nlut = g_x_lut
            ? (int *)HeapReAlloc(GetProcessHeap(), 0, g_x_lut, (SIZE_T)w * sizeof(int))
            : (int *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)w * sizeof(int));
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

    ULONGLONG dur = g_landing_bounce ? LAND_BOUNCE_DURATION_MS : BOUNCE_DURATION_MS;
    ULONGLONG elapsed = GetTickCount64() - g_bounce_start_ms;
    if (elapsed >= dur) {
        g_bouncing = false;
        g_landing_bounce = false;
        if (g_hwnd) KillTimer(g_hwnd, TIMER_BOUNCE);
        return;
    }

    static const float kt[5]   = { 0.00f, 0.20f, 0.54f, 0.80f, 1.00f };
    static const float ksx[5]  = { 1.00f, 1.08f, 0.97f, 1.02f, 1.00f };
    static const float ksy[5]  = { 1.00f, 0.84f, 1.04f, 0.99f, 1.00f };
    static const float lsx[5]  = { 1.00f, 1.10f, 0.95f, 1.03f, 1.00f };
    static const float lsy[5]  = { 1.00f, 0.82f, 1.06f, 0.97f, 1.00f };

    const float *psx = g_landing_bounce ? lsx : ksx;
    const float *psy = g_landing_bounce ? lsy : ksy;

    float t = (float)elapsed / (float)dur;
    int i = 0;
    while (i < 3 && t > kt[i + 1]) ++i;
    float span = kt[i + 1] - kt[i];
    float f = span > 0.0f ? (t - kt[i]) / span : 0.0f;
    *out_sx = psx[i] + (psx[i + 1] - psx[i]) * f;
    *out_sy = psy[i] + (psy[i + 1] - psy[i]) * f;
}

static void GetScruffOffsetPx(int *ox, int *oy) {
    float renderScale = g_scale * ((float)g_dpi / 96.0f);
    *ox = (int)((PET_SCRUFF_STAGE_X + STAGE_PAD_LEFT) * renderScale + 0.5f);
    *oy = (int)((PET_SCRUFF_STAGE_Y + STAGE_PAD_TOP)  * renderScale + 0.5f);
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

static void FreeShadowSurface(void) {
    if (g_sh_dc && g_sh_old_bmp) {
        SelectObject(g_sh_dc, g_sh_old_bmp);
        g_sh_old_bmp = NULL;
    }
    if (g_sh_dib) {
        DeleteObject(g_sh_dib);
        g_sh_dib = NULL;
    }
    if (g_sh_dc) {
        DeleteDC(g_sh_dc);
        g_sh_dc = NULL;
    }
    g_sh_bits = NULL;
    g_sh_w = 0;
    g_sh_h = 0;
}

static bool EnsureShadowSurface(void) {
    float renderScale = g_scale * ((float)g_dpi / 96.0f);
    int w = (int)(84.0f * renderScale + 0.5f);
    int h = (int)(16.0f * renderScale + 0.5f);
    if (w < 24) w = 24;
    if (h < 6)  h = 6;
    if (g_sh_dib && g_sh_w == w && g_sh_h == h) return true;

    FreeShadowSurface();
    HDC screenDC = GetDC(NULL);
    g_sh_dc = CreateCompatibleDC(screenDC);
    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = w;
    bmi.bmiHeader.biHeight      = -h;
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void *bits = NULL;
    g_sh_dib = CreateDIBSection(screenDC, &bmi, DIB_RGB_COLORS, &bits, NULL, 0);
    ReleaseDC(NULL, screenDC);
    if (!g_sh_dib || !g_sh_dc || !bits) {
        FreeShadowSurface();
        return false;
    }
    g_sh_old_bmp = SelectObject(g_sh_dc, g_sh_dib);
    g_sh_bits = (uint32_t *)bits;
    g_sh_w = w;
    g_sh_h = h;
    return true;
}

static void ComputeLandingTarget(int winX, int winY, int *outX, int *outY) {
    int tx = winX;
    int ty = winY;
    ClampToMonitor(&tx, &ty, g_buf_w, g_buf_h);

    if (g_gravity_drop) {
        RECT rc = { tx, ty, tx + g_buf_w, ty + g_buf_h };
        HMONITOR hMon = MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi;
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(hMon, &mi)) {
            ty = mi.rcWork.bottom - g_buf_h;
        }
    } else if (g_phys_mode == PHYS_PICKED || g_phys_mode == PHYS_FALLING) {
        if (g_in_place_locked) {
            tx = g_grab_orig_x;
            ty = g_grab_orig_y;
        }
    }
    *outX = tx;
    *outY = ty;
}

static void HideDropShadow(void) {
    if (!g_shadow_hwnd || !g_sh_visible) return;
    ShowWindow(g_shadow_hwnd, SW_HIDE);
    g_sh_visible = false;
}

static void UpdateDropShadow(void) {
    if (!g_shadow_hwnd || !g_visible) return;
    if (!EnsureShadowSurface() || !g_sh_bits) return;

    int targetX = g_win_x, targetY = g_win_y;
    ComputeLandingTarget(g_win_x, g_win_y, &targetX, &targetY);

    int sx = targetX + g_anchor_px_x - g_sh_w / 2;
    int sy = targetY + g_anchor_px_y - g_sh_h / 2 - 2;

    /* Throttled background luminance check for adaptive light/dark contrast */
    ULONGLONG now = GetTickCount64();
    int dsx = sx - g_sh_last_sx; if (dsx < 0) dsx = -dsx;
    int dsy = sy - g_sh_last_sy; if (dsy < 0) dsy = -dsy;
    if (!g_sh_visible || (now - g_sh_last_sample_ms >= 80) || dsx >= 8 || dsy >= 8) {
        g_sh_last_sample_ms = now;
        g_sh_last_sx = sx;
        g_sh_last_sy = sy;
        HDC sdc = GetDC(NULL);
        if (sdc) {
            int sampleY = sy + g_sh_h / 2;
            int xs[2] = { sx - 6, sx + g_sh_w + 6 };
            int sum = 0, cnt = 0;
            for (int i = 0; i < 2; ++i) {
                COLORREF c = GetPixel(sdc, xs[i], sampleY);
                if (c != CLR_INVALID) {
                    int lum = ((int)GetRValue(c) * 77 + (int)GetGValue(c) * 150 + (int)GetBValue(c) * 29) >> 8;
                    sum += lum;
                    cnt++;
                }
            }
            ReleaseDC(NULL, sdc);
            if (cnt > 0) {
                int avg = sum / cnt;
                if (avg < 105)      g_sh_dark_bg = true;
                else if (avg > 130) g_sh_dark_bg = false;
            }
        }
    }

    float dpiScale = (float)g_dpi / 96.0f;
    float dist = (float)(targetY - g_win_y);
    if (dist < 0.0f) dist = 0.0f;
    float maxDist = 500.0f * dpiScale;
    float frac = dist / maxDist;
    if (frac > 1.0f) frac = 1.0f;
    float prox = 1.0f - 0.35f * frac;

    float cx = (float)g_sh_w * 0.5f;
    float cy = (float)g_sh_h * 0.5f;
    float rx = (float)g_sh_w * 0.44f * (0.74f + 0.26f * prox);
    float ry = (float)g_sh_h * 0.44f * (0.74f + 0.26f * prox);
    float invRx2 = 1.0f / (rx * rx);
    float invRy2 = 1.0f / (ry * ry);

    /* Dark bg -> soft pale-lavender glow; Light bg -> soft dark-lavender shadow */
    uint32_t baseR = g_sh_dark_bg ? 212u : 42u;
    uint32_t baseG = g_sh_dark_bg ? 198u : 32u;
    uint32_t baseB = g_sh_dark_bg ? 255u : 74u;
    float peakAlpha = (g_sh_dark_bg ? 76.0f : 68.0f) * prox;

    memset(g_sh_bits, 0, (size_t)g_sh_w * (size_t)g_sh_h * sizeof(uint32_t));
    for (int y = 0; y < g_sh_h; ++y) {
        float dy = (float)y + 0.5f - cy;
        float dy2 = dy * dy * invRy2;
        if (dy2 >= 1.0f) continue;
        uint32_t *row = g_sh_bits + (size_t)y * (size_t)g_sh_w;
        for (int x = 0; x < g_sh_w; ++x) {
            float dx = (float)x + 0.5f - cx;
            float d2 = dx * dx * invRx2 + dy2;
            if (d2 < 1.0f) {
                float f = 1.0f - d2;
                uint32_t a = (uint32_t)(f * f * peakAlpha);
                if (a > 0) {
                    uint32_t r = (baseR * a + 127u) / 255u;
                    uint32_t g = (baseG * a + 127u) / 255u;
                    uint32_t b = (baseB * a + 127u) / 255u;
                    row[x] = (a << 24) | (r << 16) | (g << 8) | b;
                }
            }
        }
    }

    POINT ptDst = { sx, sy };
    SIZE  szWnd = { g_sh_w, g_sh_h };
    POINT ptSrc = { 0, 0 };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };

    HDC screenDC = GetDC(NULL);
    UpdateLayeredWindow(g_shadow_hwnd, screenDC, &ptDst, &szWnd, g_sh_dc, &ptSrc, 0, &bf, ULW_ALPHA);
    ReleaseDC(NULL, screenDC);

    g_sh_visible = true;
    SetWindowPos(g_shadow_hwnd, g_hwnd, sx, sy, g_sh_w, g_sh_h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

static void UpdatePickedPositionFromCursor(void) {
    POINT pt;
    GetCursorPos(&pt);
    ULONGLONG now = GetTickCount64();
    g_vel_hist[g_vel_idx].pt = pt;
    g_vel_hist[g_vel_idx].t_ms = now;
    g_vel_idx = (g_vel_idx + 1) % VEL_HIST_N;
    if (g_vel_cnt < VEL_HIST_N) g_vel_cnt++;

    int dxC = pt.x - g_drag_start_cursor.x;
    int dyC = pt.y - g_drag_start_cursor.y;
    g_last_drag_dx = dxC;
    g_last_drag_dy = dyC;

    int sx = 0, sy = 0;
    GetScruffOffsetPx(&sx, &sy);
    int targetX = pt.x - sx;
    int targetY = pt.y - sy;

    int snapX = (int)(30.0f * (float)g_dpi / 96.0f + 0.5f);
    int downDeadzone = (int)(24.0f * (float)g_dpi / 96.0f + 0.5f);
    int adx = dxC < 0 ? -dxC : dxC;
    if (g_in_place_locked && (adx > snapX || dyC > downDeadzone)) {
        g_in_place_locked = false;
    }
    bool keepFloor = g_in_place_locked;
    if (keepFloor && targetY > g_grab_orig_y) {
        targetY = g_grab_orig_y;
    }

    float remain = 0.0f;
    if (g_grab_gliding) {
        ULONGLONG elapsed = GetTickCount64() - g_grab_start_ms;
        if (elapsed >= GRAB_GLIDE_DURATION_MS) {
            g_grab_gliding = false;
            if (g_hwnd) KillTimer(g_hwnd, TIMER_PHYSICS);
        } else {
            float t = (float)elapsed / (float)GRAB_GLIDE_DURATION_MS;
            float inv = 1.0f - t;
            remain = inv * inv * inv; /* ease-out cubic */
        }
    }

    g_win_x = targetX + (int)((float)g_grab_off_x * remain);
    g_win_y = targetY + (int)((float)g_grab_off_y * remain);
    if (keepFloor && g_win_y > g_grab_orig_y) {
        g_win_y = g_grab_orig_y;
    }
    ClampToMonitor(&g_win_x, &g_win_y, g_buf_w, g_buf_h);

    SetWindowPos(g_hwnd, NULL, g_win_x, g_win_y, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    UpdateDropShadow();
}

static void ComputeReleaseVelocity(float *outVx, float *outVy) {
    *outVx = 0.0f;
    *outVy = 0.0f;
    if (g_vel_cnt < 2) return;
    int newestIdx = (g_vel_idx + VEL_HIST_N - 1) % VEL_HIST_N;
    VelSample newest = g_vel_hist[newestIdx];
    if (GetTickCount64() - newest.t_ms > 100ULL) return;

    VelSample older = newest;
    bool found = false;
    for (int i = 1; i < g_vel_cnt; ++i) {
        int idx = (newestIdx + VEL_HIST_N - i) % VEL_HIST_N;
        VelSample s = g_vel_hist[idx];
        ULONGLONG dtMs = newest.t_ms - s.t_ms;
        if (dtMs <= 95ULL && dtMs >= 12ULL) {
            older = s;
            found = true;
        }
    }
    if (!found) return;
    float dt = (float)(newest.t_ms - older.t_ms) * 0.001f;
    *outVx = (float)(newest.pt.x - older.pt.x) / dt;
    *outVy = (float)(newest.pt.y - older.pt.y) / dt;
}

static void ClearParticles(void) {
    memset(g_particles, 0, sizeof(g_particles));
    if (g_hwnd) KillTimer(g_hwnd, TIMER_PARTICLES);
}

static int CountActiveParticles(ULONGLONG now) {
    int cnt = 0;
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        if (g_particles[i].kind == PT_NONE) continue;
        if (now >= g_particles[i].born_ms + (ULONGLONG)g_particles[i].life_ms) {
            g_particles[i].kind = PT_NONE;
        } else {
            cnt++;
        }
    }
    return cnt;
}

static void SpawnParticle(ParticleKind kind, float x, float y, float vx, float vy, DWORD life_ms) {
    if (!g_visible || !g_hwnd || kind == PT_NONE) return;
    ULONGLONG now = GetTickCount64();
    int slot = -1;
    int oldest = 0;
    ULONGLONG oldestBorn = ~0ULL;
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        if (g_particles[i].kind == PT_NONE) { slot = i; break; }
        if (g_particles[i].born_ms < oldestBorn) {
            oldestBorn = g_particles[i].born_ms;
            oldest = i;
        }
    }
    if (slot < 0) slot = oldest;
    g_particles[slot].kind = kind;
    g_particles[slot].x = x;
    g_particles[slot].y = y;
    g_particles[slot].vx = vx;
    g_particles[slot].vy = vy;
    g_particles[slot].born_ms = now;
    g_particles[slot].life_ms = life_ms;
    SetTimer(g_hwnd, TIMER_PARTICLES, 40, NULL);
}

static void SpawnParticleBurst(ParticleKind kind, int count) {
    for (int i = 0; i < count; ++i) {
        float x = (float)CANVAS_ANCHOR_X + (float)((int)(NextRand32() % 49u) - 24);
        float y = 44.0f + (float)(NextRand32() % 19u);
        float vx = (float)((int)(NextRand32() % 37u) - 18);
        float vy = -(28.0f + (float)(NextRand32() % 21u));
        DWORD life = 900u + (NextRand32() % 351u);
        SpawnParticle(kind, x, y, vx, vy, life);
    }
}

static void BlendPixelPremul(uint32_t *dst, uint32_t r, uint32_t g, uint32_t b, uint32_t a) {
    if (a == 0) return;
    uint32_t d = *dst;
    uint32_t da = d >> 24;
    uint32_t dr = (d >> 16) & 0xFFu;
    uint32_t dg = (d >> 8) & 0xFFu;
    uint32_t db = d & 0xFFu;
    uint32_t inv = 255u - a;
    uint32_t outA = a + (da * inv + 127u) / 255u;
    uint32_t outR = (r * a + 127u) / 255u + (dr * inv + 127u) / 255u;
    uint32_t outG = (g * a + 127u) / 255u + (dg * inv + 127u) / 255u;
    uint32_t outB = (b * a + 127u) / 255u + (db * inv + 127u) / 255u;
    if (outA > 255u) outA = 255u;
    if (outR > outA) outR = outA;
    if (outG > outA) outG = outA;
    if (outB > outA) outB = outA;
    *dst = (outA << 24) | (outR << 16) | (outG << 8) | outB;
}

static void DrawGlyphBlock(int x0, int y0, int blk, uint32_t r, uint32_t g, uint32_t b, uint32_t a) {
    int x1 = x0 + blk;
    int y1 = y0 + blk;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > g_buf_w) x1 = g_buf_w;
    if (y1 > g_buf_h) y1 = g_buf_h;
    for (int py = y0; py < y1; ++py) {
        uint32_t *row = g_dib_bits + (size_t)py * (size_t)g_buf_w;
        for (int px = x0; px < x1; ++px) {
            BlendPixelPremul(&row[px], r, g, b, a);
        }
    }
}

static void RenderParticles(void) {
    ULONGLONG now = GetTickCount64();
    if (CountActiveParticles(now) == 0) return;

    float baseScale = g_scale * ((float)g_dpi / 96.0f);
    int blk = (int)(baseScale * (float)PET_NATIVE_SCALE + 0.5f);
    if (blk < 1) blk = 1;

    static const uint8_t mZzzS[4] = { 0x0F, 0x02, 0x04, 0x0F };
    static const uint8_t mZzzL[5] = { 0x1F, 0x02, 0x04, 0x08, 0x1F };
    static const uint8_t mHeart[6] = { 0x36, 0x7F, 0x7F, 0x3E, 0x1C, 0x08 };
    static const uint8_t mStar[5] = { 0x04, 0x0E, 0x1F, 0x0E, 0x04 };

    for (int i = 0; i < MAX_PARTICLES; ++i) {
        Particle *pt = &g_particles[i];
        if (pt->kind == PT_NONE) continue;

        float elapsedSec = (float)(now - pt->born_ms) * 0.001f;
        float t = (float)(now - pt->born_ms) / (float)pt->life_ms;
        float alphaF = 1.0f;
        if (t < 0.15f) alphaF = t / 0.15f;
        else if (t > 0.65f) alphaF = (1.0f - t) / 0.35f;
        if (alphaF < 0.0f) alphaF = 0.0f;
        if (alphaF > 1.0f) alphaF = 1.0f;

        uint32_t aMain = (uint32_t)(alphaF * 245.0f + 0.5f);
        uint32_t aShad = aMain >> 1;
        if (aMain == 0) continue;

        const uint8_t *mask = mStar;
        int gw = 5, gh = 5;
        uint32_t fr = 255, fg = 214, fb = 72;
        uint32_t sr = 128, sg = 86, sb = 16;

        if (pt->kind == PT_ZZZ_S) {
            mask = mZzzS; gw = 4; gh = 4;
            fr = 172; fg = 156; fb = 250; sr = 58; sg = 46; sb = 112;
        } else if (pt->kind == PT_ZZZ_L) {
            mask = mZzzL; gw = 5; gh = 5;
            fr = 172; fg = 156; fb = 250; sr = 58; sg = 46; sb = 112;
        } else if (pt->kind == PT_HEART) {
            mask = mHeart; gw = 7; gh = 6;
            fr = 255; fg = 110; fb = 148; sr = 112; sg = 30; sb = 56;
        }

        int ox = (int)((pt->x + pt->vx * elapsedSec) * baseScale + 0.5f) - (gw * blk) / 2;
        int oy = (int)((pt->y + pt->vy * elapsedSec) * baseScale + 0.5f) - (gh * blk) / 2;

        for (int r = 0; r < gh; ++r) {
            uint8_t bits = mask[r];
            for (int c = 0; c < gw; ++c) {
                if (bits & (1u << (gw - 1 - c))) {
                    DrawGlyphBlock(ox + (c + 1) * blk, oy + (r + 1) * blk, blk, sr, sg, sb, aShad);
                }
            }
        }
        for (int r = 0; r < gh; ++r) {
            uint8_t bits = mask[r];
            for (int c = 0; c < gw; ++c) {
                if (bits & (1u << (gw - 1 - c))) {
                    DrawGlyphBlock(ox + c * blk, oy + r * blk, blk, fr, fg, fb, aMain);
                }
            }
        }
    }
}

static void RenderCurrentFrame(void) {
    if (!g_hwnd || !g_visible || !g_pixel_pool) return;
    if (!EnsureSurface() || !g_dib_bits || !g_x_lut) return;

    memset(g_dib_bits, 0, (size_t)g_buf_w * (size_t)g_buf_h * sizeof(uint32_t));

    uint16_t fcount = g_pet_frame_counts[g_cur_state];
    if (g_frame_idx >= fcount) g_frame_idx = 0;
    const PetFrame *fr = &g_frames[g_pet_frame_starts[g_cur_state] + g_frame_idx];
    const uint32_t *pal = g_palettes + ((size_t)g_cur_state * 256u);

    if (fr->crop_w > 0 && fr->crop_h > 0) {
        float sx = 1.0f, sy = 1.0f;
        GetBounceScale(&sx, &sy);

        float baseScale = g_scale * ((float)g_dpi / 96.0f);
        float effX = baseScale * (float)PET_NATIVE_SCALE * sx;
        float effY = baseScale * (float)PET_NATIVE_SCALE * sy;
        float invX = 1.0f / effX;
        float invY = 1.0f / effY;

        const float natAnchorX = (float)(PET_ANCHOR_X / PET_NATIVE_SCALE);
        const float natAnchorY = (float)(PET_ANCHOR_Y / PET_NATIVE_SCALE);

        float fx0 = g_flip_x ? (natAnchorX - (float)(fr->crop_x + fr->crop_w)) : ((float)fr->crop_x - natAnchorX);
        float fx1 = g_flip_x ? (natAnchorX - (float)fr->crop_x)                : ((float)(fr->crop_x + fr->crop_w) - natAnchorX);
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

        int validX0 = dx1, validX1 = dx0;
        for (int dx = dx0; dx < dx1; ++dx) {
            float offX = ((float)dx + 0.5f - ax) * invX;
            float natX = g_flip_x ? (natAnchorX - offX) : (natAnchorX + offX);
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

    RenderParticles();

    POINT ptDst = { g_win_x, g_win_y };
    SIZE  szWnd = { g_buf_w, g_buf_h };
    POINT ptSrc = { 0, 0 };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };

    HDC screenDC = GetDC(NULL);
    UpdateLayeredWindow(g_hwnd, screenDC, &ptDst, &szWnd, g_mem_dc, &ptSrc, 0, &bf, ULW_ALPHA);
    ReleaseDC(NULL, screenDC);
}

static void ScheduleAnimTimer(void) {
    if (!g_hwnd || !g_visible) return;
    uint16_t fcount = g_pet_frame_counts[g_cur_state];
    if (g_frame_idx >= fcount) g_frame_idx = 0;
    UINT delay = g_frames[g_pet_frame_starts[g_cur_state] + g_frame_idx].delay_ms;
    if (delay < 20) delay = 20;
    SetTimer(g_hwnd, TIMER_ANIM, delay, NULL);
}

static void StartBounce(void) {
    if (!g_visible) return;
    g_bouncing = true;
    g_landing_bounce = false;
    g_bounce_start_ms = GetTickCount64();
    SetTimer(g_hwnd, TIMER_BOUNCE, 16, NULL);
    RenderCurrentFrame();
}

static void StartLandingBounce(void) {
    if (!g_visible) return;
    g_bouncing = true;
    g_landing_bounce = true;
    g_bounce_start_ms = GetTickCount64();
    SetTimer(g_hwnd, TIMER_BOUNCE, 16, NULL);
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
    if (g_shadow_hwnd) {
        LONG_PTR sex = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
        if (g_topmost) sex |= WS_EX_TOPMOST;
        SetWindowLongPtrW(g_shadow_hwnd, GWL_EXSTYLE, sex);
        SetWindowPos(g_shadow_hwnd, g_hwnd, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
}

/* ============================================================================
 * Tooltip
 * ============================================================================ */

static void HideTooltip(void) {
    if (!g_tooltip || !g_tooltip_visible) return;
    TTTOOLINFOW ti;
    memset(&ti, 0, sizeof(ti));
    ti.cbSize = TTTOOLINFOW_V1_SIZE;
    ti.hwnd = g_hwnd;
    ti.uId = 1;
    SendMessageW(g_tooltip, TTM_TRACKACTIVATE, FALSE, (LPARAM)&ti);
    g_tooltip_visible = false;
}

static void UpdateTooltipText(void) {
    if (!g_tooltip) return;
    wchar_t tipCopy[256];
    AcquireSRWLockShared(&g_status_lock);
    CopyStrSafeW(tipCopy, 256, g_status_tip);
    ReleaseSRWLockShared(&g_status_lock);

    TTTOOLINFOW ti;
    memset(&ti, 0, sizeof(ti));
    ti.cbSize = TTTOOLINFOW_V1_SIZE;
    ti.hwnd = g_hwnd;
    ti.uId = 1;
    ti.lpszText = tipCopy;
    SendMessageW(g_tooltip, TTM_UPDATETIPTEXTW, 0, (LPARAM)&ti);
}

static void ShowTooltipNearPet(void) {
    if (!g_tooltip || !g_visible) return;
    UpdateTooltipText();

    POINT cp;
    GetCursorPos(&cp);
    int tx = cp.x + 12;
    int ty = cp.y - 28;

    RECT rc = { g_win_x, g_win_y, g_win_x + g_buf_w, g_win_y + g_buf_h };
    HMONITOR hMon = MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi;
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(hMon, &mi)) {
        if (tx > mi.rcWork.right - 160) tx = cp.x - 160;
        if (tx < mi.rcWork.left + 4)    tx = mi.rcWork.left + 4;
        if (ty < mi.rcWork.top + 4)     ty = cp.y + 20;
        if (ty > mi.rcWork.bottom - 24) ty = mi.rcWork.bottom - 24;
    }

    TTTOOLINFOW ti;
    memset(&ti, 0, sizeof(ti));
    ti.cbSize = TTTOOLINFOW_V1_SIZE;
    ti.hwnd = g_hwnd;
    ti.uId = 1;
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

    AcquireSRWLockShared(&g_status_lock);
    CopyStrSafeW(nid.szTip, 128, g_status_tip);
    ReleaseSRWLockShared(&g_status_lock);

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
    HideDropShadow();
    g_bouncing = false;
    g_landing_bounce = false;
    g_phys_mode = PHYS_NONE;
    g_tracking_mouse = false;
    KillTimer(g_hwnd, TIMER_ANIM);
    KillTimer(g_hwnd, TIMER_BOUNCE);
    KillTimer(g_hwnd, TIMER_PHYSICS);
    ClearParticles();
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
        if (StrEqA(sources[i], src)) return;
    }
    if (*count < maxCount) {
        CopyStrSafeA(sources[*count], MAX_SRC_LEN, src);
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

    if (activeCount == 0) {
        g_busy_start_ms = 0;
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

    PetAnimState target;
    bool isPhys = false;
    bool isPreview = false;
    if (g_phys_mode == PHYS_PICKED) {
        target = PET_STATE_PICKED;
        isPhys = true;
    } else if (g_phys_mode == PHYS_FALLING || g_phys_mode == PHYS_LANDING || g_phys_mode == PHYS_SLIDING) {
        target = PET_STATE_FALLING;
        isPhys = true;
    } else if (g_preview_state >= 0 && g_preview_state < PET_STATE_COUNT) {
        target = (PetAnimState)g_preview_state;
        isPreview = true;
    } else {
        target = autoState;
    }

    /* Minimum state dwell time so rapid hook bursts don't cause 1-frame flashes */
    if (!isPhys && !isPreview && target != g_cur_state && g_min_state_hold_ms > 0) {
        bool wakingUp = ((g_cur_state == PET_STATE_IDLE || g_cur_state == PET_STATE_SLEEPING) &&
                         (target == PET_STATE_THINKING || target == PET_STATE_TYPING || target == PET_STATE_HAPPY)) ||
                        (g_cur_state == PET_STATE_SLEEPING && target == PET_STATE_IDLE);
        bool leavingPhys = (g_cur_state == PET_STATE_PICKED || g_cur_state == PET_STATE_FALLING);
        if (!wakingUp && !leavingPhys) {
            ULONGLONG holdUntil = g_state_entered_ms + (ULONGLONG)g_min_state_hold_ms;
            if (now < holdUntil) {
                target = g_cur_state;
                if (nextDeadline == 0 || holdUntil < nextDeadline) nextDeadline = holdUntil;
            }
        }
    }

    if (nextDeadline > now) {
        ULONGLONG wait = nextDeadline - now;
        if (wait > 0x7FFFFFF0ULL) wait = 0x7FFFFFF0ULL;
        SetTimer(g_hwnd, TIMER_STATE_CHECK, (UINT)wait + 20, NULL);
    } else {
        KillTimer(g_hwnd, TIMER_STATE_CHECK);
    }

    char joinedUtf8[256];
    char jsonSources[256];
    joinedUtf8[0] = '\0';
    jsonSources[0] = '\0';
    size_t jpos = 0, spos = 0;
    for (int i = 0; i < srcCount; ++i) {
        if (i > 0) {
            jpos = AppendStrA(joinedUtf8, sizeof(joinedUtf8), jpos, ", ");
            spos = AppendStrA(jsonSources, sizeof(jsonSources), spos, ",");
        }
        jpos = AppendStrA(joinedUtf8, sizeof(joinedUtf8), jpos, sources[i]);
        spos = AppendStrA(jsonSources, sizeof(jsonSources), spos, "\"");
        spos = AppendStrA(jsonSources, sizeof(jsonSources), spos, sources[i]);
        spos = AppendStrA(jsonSources, sizeof(jsonSources), spos, "\"");
    }

    wchar_t joinedW[256];
    Utf8ToWide(joinedUtf8, joinedW, 256);

    const wchar_t *label = StateLabelZh(target);
    wchar_t newTip[256];
    wchar_t newSummary[256];

    if (g_preview_state >= 0) {
        wsprintfW(newTip, L"%s · 预览模式", label);
        wsprintfW(newSummary, L"状态: %s (预览模式)", label);
    } else if (srcCount > 0) {
        wsprintfW(newTip, L"%s · %s", label, joinedW);
        if (activeCount > 0) {
            wsprintfW(newSummary, L"状态: %s (%d个会话 · %s)", label, activeCount, joinedW);
        } else {
            wsprintfW(newSummary, L"状态: %s (%s)", label, joinedW);
        }
    } else {
        wsprintfW(newTip, L"%s · 待命", label);
        wsprintfW(newSummary, L"状态: %s (待命)", label);
    }

    if (target != g_cur_state) {
        g_cur_state = target;
        g_state_entered_ms = now;
        g_frame_idx = 0;
        if (target == PET_STATE_SLEEPING) {
            g_wake_click_count = 0;
            g_wake_clicks_needed = RollWakeClicks();
            g_last_zzz_ms = now;
        } else {
            g_wake_click_count = 0;
            g_wake_clicks_needed = 0;
            if (target == PET_STATE_HAPPY && g_visible && g_phys_mode == PHYS_NONE) {
                SpawnParticleBurst(PT_HEART, 3);
            }
        }
        if (g_visible) {
            RenderCurrentFrame();
            ScheduleAnimTimer();
        }
    }

    char newJson[384];
    size_t p = 0;
    p = AppendStrA(newJson, sizeof(newJson), p, "{\"state\":\"");
    p = AppendStrA(newJson, sizeof(newJson), p, StateNameEn(target));
    p = AppendStrA(newJson, sizeof(newJson), p, "\",\"sessions\":");
    p = AppendUintA(newJson, sizeof(newJson), p, (unsigned int)activeCount);
    p = AppendStrA(newJson, sizeof(newJson), p, ",\"sources\":[");
    p = AppendStrA(newJson, sizeof(newJson), p, jsonSources);
    p = AppendStrA(newJson, sizeof(newJson), p, "],\"visible\":");
    p = AppendStrA(newJson, sizeof(newJson), p, g_visible ? "true" : "false");
    p = AppendStrA(newJson, sizeof(newJson), p, ",\"flip\":");
    p = AppendStrA(newJson, sizeof(newJson), p, g_flip_x ? "true" : "false");
    p = AppendStrA(newJson, sizeof(newJson), p, ",\"particles\":");
    p = AppendUintA(newJson, sizeof(newJson), p, (unsigned int)CountActiveParticles(now));
    AppendStrA(newJson, sizeof(newJson), p, "}");

    AcquireSRWLockExclusive(&g_status_lock);
    CopyStrSafeW(g_status_tip, 256, newTip);
    CopyStrSafeW(g_menu_summary, 256, newSummary);
    CopyStrSafeA(g_status_json, sizeof(g_status_json), newJson);
    ReleaseSRWLockExclusive(&g_status_lock);

    SetWindowTextW(g_hwnd, newTip);
    AddOrUpdateTrayIcon(false);
    if (g_tooltip_visible) UpdateTooltipText();
}

static int FindOrAllocSession(const char *src, const char *cid, bool create) {
    int freeIdx = -1;
    for (int i = 0; i < MAX_SESSIONS; ++i) {
        if (g_sessions[i].active) {
            if (StrEqA(g_sessions[i].src, src) && StrEqA(g_sessions[i].cid, cid)) return i;
        } else if (freeIdx < 0) {
            freeIdx = i;
        }
    }
    if (!create || freeIdx < 0) return -1;
    g_sessions[freeIdx].active = true;
    g_sessions[freeIdx].kind = SESSION_NONE;
    CopyStrSafeA(g_sessions[freeIdx].src, MAX_SRC_LEN, src);
    CopyStrSafeA(g_sessions[freeIdx].cid, MAX_CID_LEN, cid);
    return freeIdx;
}

static void HandleHookEvent(const HookEventMsg *msg) {
    if (!msg || !msg->event[0]) return;
    ULONGLONG now = GetTickCount64();
    const char *src = msg->src[0] ? msg->src : "win";
    const char *cid = msg->cid[0] ? msg->cid : "default";

    g_last_activity_ms = now;

    bool longTaskDone = false;
    if (StrEqA(msg->event, "SessionStart")) {
        int idx = FindOrAllocSession(src, cid, false);
        if (idx >= 0) g_sessions[idx].last_seen_ms = now;
    } else if (StrEqA(msg->event, "PreInvocation")) {
        if (g_busy_start_ms == 0) g_busy_start_ms = now;
        int idx = FindOrAllocSession(src, cid, true);
        if (idx >= 0) {
            g_sessions[idx].kind = SESSION_THINKING;
            g_sessions[idx].last_seen_ms = now;
        }
    } else if (StrEqA(msg->event, "PreToolUse")) {
        if (g_busy_start_ms == 0) g_busy_start_ms = now;
        int idx = FindOrAllocSession(src, cid, true);
        if (idx >= 0) {
            g_sessions[idx].kind = SESSION_TYPING;
            g_sessions[idx].last_seen_ms = now;
        }
    } else if (StrEqA(msg->event, "Stop")) {
        int idx = FindOrAllocSession(src, cid, false);
        if (idx >= 0) g_sessions[idx].active = false;
        bool anyActive = false;
        for (int i = 0; i < MAX_SESSIONS; ++i) {
            if (g_sessions[i].active) { anyActive = true; break; }
        }
        if (!anyActive && g_busy_start_ms > 0) {
            if (g_long_task_sec > 0 && (now - g_busy_start_ms) >= (ULONGLONG)g_long_task_sec * 1000ULL) {
                longTaskDone = true;
            }
            g_busy_start_ms = 0;
        }
        if (StrEqA(msg->reason, "NO_TOOL_CALL")) {
            g_happy_until_ms = now + 6000ULL;
            CopyStrSafeA(g_happy_src, MAX_SRC_LEN, src);
        }
    }

    RecomputeState();
    if (longTaskDone && g_visible && g_phys_mode == PHYS_NONE) {
        StartLandingBounce();
        SpawnParticleBurst(PT_STAR, 4);
        RenderCurrentFrame();
    }
}

/* ============================================================================
 * Minimal Top-Level JSON String Parser & Winsock2 Server Thread
 * ============================================================================ */

static bool ExtractJsonString(const char *json, size_t len, const char *key, char *out, size_t out_cap) {
    size_t klen = StrLenA(key);
    size_t i = 0;
    int depth = 0;
    bool inStr = false;
    bool esc = false;

    while (i < len) {
        char c = json[i];
        if (inStr) {
            if (esc) { esc = false; }
            else if (c == '\\') { esc = true; }
            else if (c == '"') { inStr = false; }
            ++i;
            continue;
        }
        if (c == '{' || c == '[') { depth++; ++i; continue; }
        if (c == '}' || c == ']') { depth--; ++i; continue; }
        if (c == '"' && depth == 1) {
            size_t kstart = ++i;
            while (i < len) {
                char kc = json[i];
                if (esc) { esc = false; }
                else if (kc == '\\') { esc = true; }
                else if (kc == '"') { break; }
                ++i;
            }
            size_t kend = i;
            if (i < len) ++i;
            while (i < len && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n')) ++i;
            if (i < len && json[i] == ':') {
                ++i;
                while (i < len && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n')) ++i;
                bool match = (kend - kstart == klen) && MemEq(json + kstart, key, klen);
                if (match && i < len && json[i] == '"') {
                    ++i;
                    size_t o = 0;
                    bool ves = false;
                    while (i < len) {
                        char vc = json[i++];
                        if (ves) {
                            ves = false;
                            if (o + 1 < out_cap) {
                                if (vc == 'n' || vc == 'r' || vc == 't') out[o++] = ' ';
                                else out[o++] = vc;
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
        if (c == '"') { inStr = true; esc = false; }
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
            if (MemChrA(buf, '\n', (size_t)total)) {
                if (StrStartsWithA(buf, "POST ")) {
                    const char *sep = StrStrA(buf, "\r\n\r\n");
                    if (sep && StrChrA(sep + 4, '}')) break;
                } else {
                    break;
                }
            }
        }

        if (total > 0) {
            buf[total] = '\0';
            bool isHttp = StrStartsWithA(buf, "POST ") || StrStartsWithA(buf, "GET ");

            if (StrStartsWithA(buf, "GET /status")) {
                char jcopy[384];
                AcquireSRWLockShared(&g_status_lock);
                CopyStrSafeA(jcopy, sizeof(jcopy), g_status_json);
                ReleaseSRWLockShared(&g_status_lock);

                char resp[576];
                size_t p = 0;
                p = AppendStrA(resp, sizeof(resp), p,
                               "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: ");
                p = AppendUintA(resp, sizeof(resp), p, (unsigned int)StrLenA(jcopy));
                p = AppendStrA(resp, sizeof(resp), p, "\r\nConnection: close\r\n\r\n");
                p = AppendStrA(resp, sizeof(resp), p, jcopy);
                send(cs, resp, (int)p, 0);
                closesocket(cs);
                continue;
            }

            const char *json = buf;
            if (isHttp) {
                const char *sep = StrStrA(buf, "\r\n\r\n");
                json = sep ? (sep + 4) : buf;
                static const char ok[] =
                    "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
                    "Content-Length: 2\r\nConnection: close\r\n\r\n{}";
                send(cs, ok, (int)(sizeof(ok) - 1), 0);
            }

            size_t jlen = StrLenA(json);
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
 * Context Menu
 * ============================================================================ */

static bool ScaleEq(float a, float b) {
    float d = a - b;
    return (d < 0.0f ? -d : d) < 0.02f;
}

static void ShowContextMenu(void) {
    HideTooltip();
    HMENU hMenu = CreatePopupMenu();
    HMENU hScale = CreatePopupMenu();
    HMENU hPreview = CreatePopupMenu();
    if (!hMenu || !hScale || !hPreview) return;

    wchar_t summary[256];
    AcquireSRWLockShared(&g_status_lock);
    CopyStrSafeW(summary, 256, g_menu_summary);
    ReleaseSRWLockShared(&g_status_lock);

    AppendMenuW(hMenu, MF_STRING | MF_GRAYED | MF_DISABLED, IDM_STATUS_SUMMARY, summary);
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hMenu, MF_STRING, IDM_TOGGLE_VISIBLE, g_visible ? L"隐藏到托盘" : L"显示桌宠");
    AppendMenuW(hMenu, MF_STRING | (g_topmost ? MF_CHECKED : 0), IDM_TOGGLE_TOPMOST, L"始终置顶");
    AppendMenuW(hMenu, MF_STRING | (g_clickthrough ? MF_CHECKED : 0), IDM_TOGGLE_CLICKTHROUGH, L"鼠标穿透");
    AppendMenuW(hMenu, MF_STRING | (g_gravity_drop ? MF_CHECKED : 0), IDM_TOGGLE_GRAVITY, L"重力落回底边");
    AppendMenuW(hMenu, MF_STRING | (g_flip_x ? MF_CHECKED : 0), IDM_TOGGLE_FLIP, L"水平翻转");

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

    AppendMenuW(hPreview, MF_STRING, IDM_PREVIEW_AUTO, L"恢复自动");
    AppendMenuW(hPreview, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hPreview, MF_STRING, IDM_PREVIEW_IDLE, L"发呆");
    AppendMenuW(hPreview, MF_STRING, IDM_PREVIEW_THINKING, L"思考");
    AppendMenuW(hPreview, MF_STRING, IDM_PREVIEW_TYPING, L"打字");
    AppendMenuW(hPreview, MF_STRING, IDM_PREVIEW_HAPPY, L"开心");
    AppendMenuW(hPreview, MF_STRING, IDM_PREVIEW_SLEEPING, L"睡觉");
    AppendMenuW(hPreview, MF_STRING, IDM_PREVIEW_PICKED, L"拎起");
    AppendMenuW(hPreview, MF_STRING, IDM_PREVIEW_FALLING, L"下落");
    UINT prevCheck = IDM_PREVIEW_AUTO;
    if (g_preview_state >= 0 && g_preview_state < PET_STATE_COUNT) {
        prevCheck = IDM_PREVIEW_IDLE + (UINT)g_preview_state;
    }
    CheckMenuRadioItem(hPreview, IDM_PREVIEW_AUTO, IDM_PREVIEW_FALLING, prevCheck, MF_BYCOMMAND);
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
        case IDM_TOGGLE_GRAVITY:
            g_gravity_drop = !g_gravity_drop;
            SaveConfig();
            if (g_gravity_drop && g_visible && g_phys_mode == PHYS_NONE) {
                RECT rc = { g_win_x, g_win_y, g_win_x + g_buf_w, g_win_y + g_buf_h };
                HMONITOR hMon = MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST);
                MONITORINFO mi;
                mi.cbSize = sizeof(mi);
                if (GetMonitorInfoW(hMon, &mi)) {
                    int groundY = mi.rcWork.bottom - g_buf_h;
                    if (g_win_y < groundY - 4) {
                        g_phys_mode = PHYS_FALLING;
                        g_fall_x = (float)g_win_x;
                        g_fall_y = (float)g_win_y;
                        g_fall_vx = 0.0f;
                        g_fall_vy = 0.0f;
                        g_fall_ground_y = groundY;
                        g_fall_last_ms = GetTickCount64();
                        g_cur_state = PET_STATE_FALLING;
                        g_frame_idx = 0;
                        RecomputeState();
                        RenderCurrentFrame();
                        ScheduleAnimTimer();
                        SetTimer(g_hwnd, TIMER_PHYSICS, 16, NULL);
                    }
                }
            }
            break;
        case IDM_TOGGLE_FLIP:
            g_flip_x = !g_flip_x;
            SaveConfig();
            if (g_visible) RenderCurrentFrame();
            RecomputeState();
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
        case IDM_PREVIEW_PICKED:   g_preview_state = PET_STATE_PICKED; RecomputeState(); break;
        case IDM_PREVIEW_FALLING:  g_preview_state = PET_STATE_FALLING; RecomputeState(); break;
        case IDM_TOGGLE_AUTORUN:   ToggleAutorun(); break;
        case IDM_EXIT:             DestroyWindow(g_hwnd); break;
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
            g_grab_gliding = false;
            GetCursorPos(&g_drag_start_cursor);
            g_drag_start_win_x = g_win_x;
            g_drag_start_win_y = g_win_y;
            g_grab_orig_x = g_win_x;
            g_grab_orig_y = g_win_y;
            g_last_drag_dx = 0;
            g_last_drag_dy = 0;
            g_in_place_locked = !g_gravity_drop;
            g_vel_cnt = 0;
            g_vel_idx = 0;
            g_vel_hist[0].pt = g_drag_start_cursor;
            g_vel_hist[0].t_ms = GetTickCount64();
            g_vel_idx = 1 % VEL_HIST_N;
            g_vel_cnt = 1;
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
                    g_tracking_mouse = false;
                    g_bouncing = false;
                    g_landing_bounce = false;
                    KillTimer(hwnd, TIMER_BOUNCE);
                    KillTimer(hwnd, TIMER_PHYSICS);
                    g_phys_mode = PHYS_PICKED;
                    int sx = 0, sy = 0;
                    GetScruffOffsetPx(&sx, &sy);
                    g_grab_off_x = g_win_x - (pt.x - sx);
                    g_grab_off_y = g_win_y - (pt.y - sy);
                    g_grab_start_ms = GetTickCount64();
                    g_grab_gliding = true;
                    RecomputeState();
                    UpdatePickedPositionFromCursor();
                    SetTimer(hwnd, TIMER_PHYSICS, 16, NULL);
                } else if (g_dragging) {
                    UpdatePickedPositionFromCursor();
                }
            } else {
                if (!g_tracking_mouse) {
                    TRACKMOUSEEVENT tme;
                    tme.cbSize = sizeof(tme);
                    tme.dwFlags = TME_HOVER | TME_LEAVE;
                    tme.hwndTrack = hwnd;
                    tme.dwHoverTime = 250;
                    if (TrackMouseEvent(&tme)) g_tracking_mouse = true;
                }
                if (g_visible && g_phys_mode == PHYS_NONE && g_cur_state != PET_STATE_SLEEPING) {
                    int lx = (int)(short)LOWORD(lParam);
                    int ly = (int)(short)HIWORD(lParam);
                    if (ly <= (g_buf_h * 5) / 6) {
                        ULONGLONG now = GetTickCount64();
                        if (g_pet_last_ms == 0 || (now - g_pet_last_ms) > 550ULL) {
                            g_pet_reversals = 0;
                            g_pet_dir = 0;
                            g_pet_accum_dx = 0;
                            g_pet_last_x = lx;
                            g_pet_last_ms = now;
                        } else {
                            g_pet_accum_dx += (lx - g_pet_last_x);
                            g_pet_last_x = lx;
                            g_pet_last_ms = now;
                            int rubThresh = (int)(10.0f * (float)g_dpi / 96.0f + 0.5f);
                            if (rubThresh < 6) rubThresh = 6;
                            if (g_pet_accum_dx >= rubThresh || g_pet_accum_dx <= -rubThresh) {
                                int dir = (g_pet_accum_dx > 0) ? 1 : -1;
                                if (g_pet_dir != 0 && dir != g_pet_dir) g_pet_reversals++;
                                g_pet_dir = dir;
                                g_pet_accum_dx = 0;
                            }
                            if (g_pet_reversals >= 3 && now >= g_pet_cooldown_until_ms) {
                                g_pet_reversals = 0;
                                g_pet_dir = 0;
                                g_pet_accum_dx = 0;
                                g_pet_cooldown_until_ms = now + 2200ULL;
                                g_last_activity_ms = now;
                                if (g_preview_state < 0) {
                                    if (now >= g_happy_until_ms) g_happy_src[0] = '\0';
                                    if (g_happy_until_ms < now + 3000ULL) g_happy_until_ms = now + 3000ULL;
                                }
                                RecomputeState();
                                SpawnParticleBurst(PT_HEART, 3);
                                StartBounce();
                            }
                        }
                    }
                }
            }
            return 0;

        case WM_LBUTTONUP:
            if (g_mouse_down) {
                g_mouse_down = false;
                ReleaseCapture();
                if (g_dragging) {
                    g_dragging = false;
                    g_grab_gliding = false;
                    KillTimer(hwnd, TIMER_PHYSICS);
                    int targetX = g_win_x, targetY = g_win_y;
                    ComputeLandingTarget(g_win_x, g_win_y, &targetX, &targetY);
                    g_win_x = targetX;
                    float rvx = 0.0f, rvy = 0.0f;
                    ComputeReleaseVelocity(&rvx, &rvy);
                    float dpiScale = (float)g_dpi / 96.0f;

                    bool startedSlide = false;
                    if (!g_gravity_drop && !g_in_place_locked) {
                        float minFlick = 480.0f * dpiScale;
                        if (rvx * rvx + rvy * rvy > minFlick * minFlick) {
                            rvx *= 0.55f;
                            rvy *= 0.55f;
                            float maxS = 900.0f * dpiScale;
                            if (rvx > maxS) rvx = maxS; else if (rvx < -maxS) rvx = -maxS;
                            if (rvy > maxS) rvy = maxS; else if (rvy < -maxS) rvy = -maxS;
                            g_phys_mode = PHYS_SLIDING;
                            g_fall_x = (float)g_win_x;
                            g_fall_y = (float)g_win_y;
                            g_fall_vx = rvx;
                            g_fall_vy = rvy;
                            g_fall_last_ms = GetTickCount64();
                            g_cur_state = PET_STATE_FALLING;
                            g_frame_idx = 0;
                            HideDropShadow();
                            RecomputeState();
                            RenderCurrentFrame();
                            ScheduleAnimTimer();
                            SetTimer(hwnd, TIMER_PHYSICS, 16, NULL);
                            startedSlide = true;
                        }
                    }

                    if (startedSlide) {
                        /* handled above */
                    } else if (g_gravity_drop) {
                        bool tossed = (rvx > 180.0f * dpiScale || rvx < -180.0f * dpiScale || rvy < -220.0f * dpiScale);
                        float maxVx = 1200.0f * dpiScale;
                        if (rvx > maxVx) rvx = maxVx; else if (rvx < -maxVx) rvx = -maxVx;
                        if (rvy < -850.0f * dpiScale) rvy = -850.0f * dpiScale;
                        if (rvy > 700.0f * dpiScale) rvy = 700.0f * dpiScale;
                        if (g_win_y < targetY - 2 || tossed) {
                            g_phys_mode = PHYS_FALLING;
                            g_fall_x = (float)g_win_x;
                            g_fall_y = (float)g_win_y;
                            g_fall_vx = tossed ? rvx : 0.0f;
                            g_fall_vy = tossed ? rvy : 0.0f;
                            g_fall_ground_y = targetY;
                            g_fall_last_ms = GetTickCount64();
                            g_cur_state = PET_STATE_FALLING;
                            g_frame_idx = 0;
                            RecomputeState();
                            RenderCurrentFrame();
                            UpdateDropShadow();
                            ScheduleAnimTimer();
                            SetTimer(hwnd, TIMER_PHYSICS, 16, NULL);
                        } else {
                            HideDropShadow();
                            SetWindowPos(hwnd, NULL, g_win_x, g_win_y, 0, 0,
                                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                            g_phys_mode = PHYS_LANDING;
                            g_cur_state = PET_STATE_FALLING;
                            g_frame_idx = (uint16_t)PET_FALL_AIR_FRAMES;
                            if (g_frame_idx >= g_pet_frame_counts[PET_STATE_FALLING]) g_frame_idx = 0;
                            StartLandingBounce();
                            RecomputeState();
                            RenderCurrentFrame();
                            ScheduleAnimTimer();
                            SaveConfig();
                        }
                    } else if (g_win_y < targetY - 2) {
                        g_phys_mode = PHYS_FALLING;
                        g_fall_x = (float)g_win_x;
                        g_fall_y = (float)g_win_y;
                        g_fall_vx = 0.0f;
                        g_fall_vy = 0.0f;
                        g_fall_ground_y = targetY;
                        g_fall_last_ms = GetTickCount64();
                        g_cur_state = PET_STATE_FALLING;
                        g_frame_idx = 0;
                        RecomputeState();
                        RenderCurrentFrame();
                        UpdateDropShadow();
                        ScheduleAnimTimer();
                        SetTimer(hwnd, TIMER_PHYSICS, 16, NULL);
                    } else {
                        HideDropShadow();
                        SetWindowPos(hwnd, NULL, g_win_x, g_win_y, 0, 0,
                                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                        g_phys_mode = PHYS_LANDING;
                        g_cur_state = PET_STATE_FALLING;
                        g_frame_idx = (uint16_t)PET_FALL_AIR_FRAMES;
                        if (g_frame_idx >= g_pet_frame_counts[PET_STATE_FALLING]) g_frame_idx = 0;
                        StartLandingBounce();
                        RecomputeState();
                        RenderCurrentFrame();
                        ScheduleAnimTimer();
                        SaveConfig();
                    }
                } else if (g_cur_state == PET_STATE_SLEEPING && g_phys_mode == PHYS_NONE) {
                    ULONGLONG now = GetTickCount64();
                    if (g_wake_clicks_needed < WAKE_CLICKS_MIN || g_wake_clicks_needed > WAKE_CLICKS_MAX) {
                        g_wake_clicks_needed = RollWakeClicks();
                    }
                    if (g_wake_click_count > 0 && (now - g_wake_last_click_ms) > WAKE_CLICK_WINDOW_MS) {
                        g_wake_click_count = 0;
                    }
                    g_wake_last_click_ms = now;
                    g_wake_click_count++;
                    if (g_wake_click_count >= g_wake_clicks_needed) {
                        g_wake_click_count = 0;
                        g_wake_clicks_needed = 0;
                        g_last_activity_ms = now;
                        if (g_preview_state == PET_STATE_SLEEPING) {
                            g_preview_state = -1;
                        }
                        RecomputeState();
                        StartLandingBounce();
                        SpawnParticleBurst(PT_STAR, 3);
                        RenderCurrentFrame();
                    } else {
                        StartBounce();
                    }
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
                    if (g_phys_mode == PHYS_FALLING || g_phys_mode == PHYS_SLIDING) {
                        uint16_t airN = (uint16_t)PET_FALL_AIR_FRAMES;
                        if (airN > g_pet_frame_counts[PET_STATE_FALLING]) {
                            airN = g_pet_frame_counts[PET_STATE_FALLING];
                        }
                        g_frame_idx = (uint16_t)((g_frame_idx + 1) % airN);
                        RenderCurrentFrame();
                        ScheduleAnimTimer();
                    } else if (g_phys_mode == PHYS_LANDING) {
                        uint16_t next = (uint16_t)(g_frame_idx + 1);
                        if (next >= g_pet_frame_counts[PET_STATE_FALLING]) {
                            g_phys_mode = PHYS_NONE;
                            RecomputeState();
                            RenderCurrentFrame();
                            ScheduleAnimTimer();
                            SaveConfig();
                        } else {
                            g_frame_idx = next;
                            RenderCurrentFrame();
                            ScheduleAnimTimer();
                        }
                    } else {
                        g_frame_idx = (uint16_t)((g_frame_idx + 1) % g_pet_frame_counts[g_cur_state]);
                        if (g_cur_state == PET_STATE_SLEEPING && g_phys_mode == PHYS_NONE) {
                            ULONGLONG now = GetTickCount64();
                            if (now - g_last_zzz_ms >= 1500ULL) {
                                static uint8_t zzzToggle = 0;
                                ParticleKind zk = (zzzToggle++ & 1u) ? PT_ZZZ_L : PT_ZZZ_S;
                                float zx = (float)CANVAS_ANCHOR_X + (g_flip_x ? -18.0f : 18.0f);
                                float zvx = g_flip_x ? -9.0f : 9.0f;
                                SpawnParticle(zk, zx, 72.0f, zvx, -20.0f, 1650u);
                                g_last_zzz_ms = now;
                            }
                        }
                        RenderCurrentFrame();
                        ScheduleAnimTimer();
                    }
                }
            } else if (wParam == TIMER_PHYSICS) {
                if (g_visible && g_phys_mode == PHYS_PICKED && g_grab_gliding) {
                    UpdatePickedPositionFromCursor();
                } else if (g_visible && g_phys_mode == PHYS_FALLING) {
                    ULONGLONG now = GetTickCount64();
                    float dt = (float)(now - g_fall_last_ms) * 0.001f;
                    g_fall_last_ms = now;
                    if (dt < 0.004f) dt = 0.004f;
                    if (dt > 0.050f) dt = 0.050f;

                    float dpiScale = (float)g_dpi / 96.0f;
                    float xDamp = 1.0f - 0.8f * dt;
                    if (xDamp < 0.0f) xDamp = 0.0f;
                    g_fall_x += g_fall_vx * dt;
                    g_fall_vx *= xDamp;
                    g_fall_vy += 2400.0f * dpiScale * dt;
                    float maxVy = 1800.0f * dpiScale;
                    if (g_fall_vy > maxVy) g_fall_vy = maxVy;
                    g_fall_y += g_fall_vy * dt;

                    RECT rcMon = { (int)(g_fall_x + 0.5f), (int)(g_fall_y + 0.5f),
                                   (int)(g_fall_x + 0.5f) + g_buf_w, (int)(g_fall_y + 0.5f) + g_buf_h };
                    HMONITOR hMon = MonitorFromRect(&rcMon, MONITOR_DEFAULTTONEAREST);
                    MONITORINFO mi;
                    mi.cbSize = sizeof(mi);
                    if (GetMonitorInfoW(hMon, &mi)) {
                        const RECT *wa = &mi.rcWork;
                        float maxX = (float)(wa->right - g_buf_w);
                        if (g_fall_x < (float)wa->left) {
                            g_fall_x = (float)wa->left;
                            if (g_fall_vx < 0.0f) g_fall_vx = -g_fall_vx * 0.62f;
                        } else if (g_fall_x > maxX) {
                            g_fall_x = maxX;
                            if (g_fall_vx > 0.0f) g_fall_vx = -g_fall_vx * 0.62f;
                        }
                        if (g_fall_y < (float)wa->top) {
                            g_fall_y = (float)wa->top;
                            if (g_fall_vy < 0.0f) g_fall_vy = -g_fall_vy * 0.45f;
                        }
                        if (g_gravity_drop) {
                            g_fall_ground_y = wa->bottom - g_buf_h;
                        }
                    }

                    g_win_x = (int)(g_fall_x + 0.5f);
                    if (g_fall_y >= (float)g_fall_ground_y && g_fall_vy >= 0.0f) {
                        g_win_y = g_fall_ground_y;
                        KillTimer(hwnd, TIMER_PHYSICS);
                        HideDropShadow();
                        SetWindowPos(hwnd, NULL, g_win_x, g_win_y, 0, 0,
                                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                        g_phys_mode = PHYS_LANDING;
                        g_cur_state = PET_STATE_FALLING;
                        g_frame_idx = (uint16_t)PET_FALL_AIR_FRAMES;
                        if (g_frame_idx >= g_pet_frame_counts[PET_STATE_FALLING]) g_frame_idx = 0;
                        StartLandingBounce();
                        RecomputeState();
                        RenderCurrentFrame();
                        ScheduleAnimTimer();
                        SaveConfig();
                    } else {
                        g_win_y = (int)(g_fall_y + 0.5f);
                        SetWindowPos(hwnd, NULL, g_win_x, g_win_y, 0, 0,
                                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                        UpdateDropShadow();
                    }
                } else if (g_visible && g_phys_mode == PHYS_SLIDING) {
                    ULONGLONG now = GetTickCount64();
                    float dt = (float)(now - g_fall_last_ms) * 0.001f;
                    g_fall_last_ms = now;
                    if (dt < 0.004f) dt = 0.004f;
                    if (dt > 0.050f) dt = 0.050f;

                    float dpiScale = (float)g_dpi / 96.0f;
                    g_fall_x += g_fall_vx * dt;
                    g_fall_y += g_fall_vy * dt;
                    float damp = 1.0f - 6.5f * dt;
                    if (damp < 0.2f) damp = 0.2f;
                    g_fall_vx *= damp;
                    g_fall_vy *= damp;

                    RECT rcMon = { (int)(g_fall_x + 0.5f), (int)(g_fall_y + 0.5f),
                                   (int)(g_fall_x + 0.5f) + g_buf_w, (int)(g_fall_y + 0.5f) + g_buf_h };
                    HMONITOR hMon = MonitorFromRect(&rcMon, MONITOR_DEFAULTTONEAREST);
                    MONITORINFO mi;
                    mi.cbSize = sizeof(mi);
                    if (GetMonitorInfoW(hMon, &mi)) {
                        const RECT *wa = &mi.rcWork;
                        float maxX = (float)(wa->right - g_buf_w);
                        float maxY = (float)(wa->bottom - g_buf_h);
                        if (g_fall_x < (float)wa->left) {
                            g_fall_x = (float)wa->left;
                            if (g_fall_vx < 0.0f) g_fall_vx = -g_fall_vx * 0.62f;
                        } else if (g_fall_x > maxX) {
                            g_fall_x = maxX;
                            if (g_fall_vx > 0.0f) g_fall_vx = -g_fall_vx * 0.62f;
                        }
                        if (g_fall_y < (float)wa->top) {
                            g_fall_y = (float)wa->top;
                            if (g_fall_vy < 0.0f) g_fall_vy = -g_fall_vy * 0.62f;
                        } else if (g_fall_y > maxY) {
                            g_fall_y = maxY;
                            if (g_fall_vy > 0.0f) g_fall_vy = -g_fall_vy * 0.62f;
                        }
                    }

                    g_win_x = (int)(g_fall_x + 0.5f);
                    g_win_y = (int)(g_fall_y + 0.5f);
                    SetWindowPos(hwnd, NULL, g_win_x, g_win_y, 0, 0,
                                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);

                    float stopV = 65.0f * dpiScale;
                    if (g_fall_vx * g_fall_vx + g_fall_vy * g_fall_vy < stopV * stopV) {
                        KillTimer(hwnd, TIMER_PHYSICS);
                        g_phys_mode = PHYS_LANDING;
                        g_cur_state = PET_STATE_FALLING;
                        g_frame_idx = (uint16_t)PET_FALL_AIR_FRAMES;
                        if (g_frame_idx >= g_pet_frame_counts[PET_STATE_FALLING]) g_frame_idx = 0;
                        StartLandingBounce();
                        RecomputeState();
                        RenderCurrentFrame();
                        ScheduleAnimTimer();
                        SaveConfig();
                    }
                } else {
                    KillTimer(hwnd, TIMER_PHYSICS);
                }
            } else if (wParam == TIMER_PARTICLES) {
                if (!g_visible) {
                    ClearParticles();
                } else if (CountActiveParticles(GetTickCount64()) == 0) {
                    KillTimer(hwnd, TIMER_PARTICLES);
                    RenderCurrentFrame();
                } else {
                    RenderCurrentFrame();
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
            KillTimer(hwnd, TIMER_PHYSICS);
            ClearParticles();
            HideTooltip();
            HideDropShadow();
            RemoveTrayIcon();
            SaveConfig();
            PostQuitMessage(0);
            return 0;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

/* ============================================================================
 * Zero-CRT Entry Point
 * ============================================================================ */

void RawEntry(void) {
    HINSTANCE hInstance = GetModuleHandleW(NULL);
    EnablePerMonitorDpiV2();

    HANDLE hMutex = CreateMutexW(NULL, TRUE, MUTEX_NAME);
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(WND_CLASS_NAME, NULL);
        if (existing) PostMessageW(existing, WM_APP_SHOW, 0, 0);
        if (hMutex) CloseHandle(hMutex);
        ExitProcess(0);
    }

    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_WIN95_CLASSES };
    InitCommonControlsEx(&icc);

    InitPaths();
    LoadConfig();

    if (!UnpackAssetBlob()) {
        if (g_asset_blob) HeapFree(GetProcessHeap(), 0, g_asset_blob);
        if (hMutex) CloseHandle(hMutex);
        ExitProcess(1);
    }

    g_appIcon = (HICON)LoadImageW(hInstance, MAKEINTRESOURCEW(IDI_APPICON),
                                  IMAGE_ICON, 0, 0, LR_DEFAULTSIZE);
    if (!g_appIcon) g_appIcon = LoadIconW(NULL, IDI_APPLICATION);

    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInstance;
    wc.hIcon         = g_appIcon;
    wc.hCursor       = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = WND_CLASS_NAME;
    if (!RegisterClassExW(&wc)) {
        HeapFree(GetProcessHeap(), 0, g_asset_blob);
        if (hMutex) CloseHandle(hMutex);
        ExitProcess(1);
    }

    WNDCLASSEXW swc;
    memset(&swc, 0, sizeof(swc));
    swc.cbSize        = sizeof(swc);
    swc.lpfnWndProc   = DefWindowProcW;
    swc.hInstance     = hInstance;
    swc.lpszClassName = SHADOW_CLASS_NAME;
    RegisterClassExW(&swc);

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
        HeapFree(GetProcessHeap(), 0, g_asset_blob);
        if (hMutex) CloseHandle(hMutex);
        ExitProcess(1);
    }

    UINT wDpi = QueryWindowDpi(g_hwnd);
    if (wDpi != g_dpi) {
        g_dpi = wDpi;
        EnsureSurface();
        ClampToMonitor(&g_win_x, &g_win_y, g_buf_w, g_buf_h);
    }

    DWORD shEx = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
    if (g_topmost) shEx |= WS_EX_TOPMOST;
    g_shadow_hwnd = CreateWindowExW(shEx, SHADOW_CLASS_NAME, NULL, WS_POPUP,
                                    0, 0, 64, 16, NULL, NULL, hInstance, NULL);

    g_tooltip = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                                TOOLTIPS_CLASSW, NULL,
                                WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP,
                                CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                                g_hwnd, NULL, hInstance, NULL);
    if (g_tooltip) {
        TTTOOLINFOW ti;
        memset(&ti, 0, sizeof(ti));
        ti.cbSize = TTTOOLINFOW_V1_SIZE;
        ti.uFlags = TTF_TRACK | TTF_ABSOLUTE;
        ti.hwnd = g_hwnd;
        ti.uId = 1;
        ti.lpszText = L"发呆 · 待命";
        SendMessageW(g_tooltip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
        SendMessageW(g_tooltip, TTM_SETMAXTIPWIDTH, 0, 320);
    }

    g_last_activity_ms = GetTickCount64();
    g_state_entered_ms = g_last_activity_ms;
    AddOrUpdateTrayIcon(true);
    RecomputeState();

    ShowWindow(g_hwnd, SW_SHOWNOACTIVATE);
    RenderCurrentFrame();
    ScheduleAnimTimer();

    g_server_thread = CreateThread(NULL, 64 * 1024, ServerThreadProc, NULL, 0, NULL);

    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }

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

    if (g_shadow_hwnd) {
        DestroyWindow(g_shadow_hwnd);
        g_shadow_hwnd = NULL;
    }
    FreeShadowSurface();
    FreeSurface();
    if (g_x_lut) HeapFree(GetProcessHeap(), 0, g_x_lut);
    if (g_asset_blob) HeapFree(GetProcessHeap(), 0, g_asset_blob);
    if (hMutex) CloseHandle(hMutex);
    ExitProcess(0);
}
