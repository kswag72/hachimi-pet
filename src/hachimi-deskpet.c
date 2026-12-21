/*
 * Hachimi Deskpet (Zero-CRT Pure Win32 C)
 * Ultra-lightweight pixel cat desktop pet synchronized with Antigravity hooks
 * over 127.0.0.1:47832 (Windows local + WSL2 Ubuntu + SSH RemoteForward).
 *
 * Linked with /NODEFAULTLIB: zero CRT DLLs, only 6 Windows system DLLs
 * (USER32, GDI32, SHELL32, WS2_32, ADVAPI32, KERNEL32) + dynamic cabinet.dll / dwmapi.dll.
 */

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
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

/* Resource & Window Messages */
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
#define CANVAS_LOGICAL_W        (PET_STAGE_W + STAGE_PAD_LEFT + STAGE_PAD_RIGHT)
#define CANVAS_LOGICAL_H        (PET_STAGE_H + STAGE_PAD_TOP  + STAGE_PAD_BOTTOM)
#define CANVAS_ANCHOR_X         (PET_ANCHOR_X + STAGE_PAD_LEFT)
#define CANVAS_ANCHOR_Y         (PET_ANCHOR_Y + STAGE_PAD_TOP)

/* Animations & timings */
#define BOUNCE_DURATION_MS      260
#define LAND_BOUNCE_DURATION_MS 300
#define GRAB_GLIDE_DURATION_MS  110
#define WAKE_CLICKS_MIN         3
#define WAKE_CLICKS_MAX         7
#define WAKE_CLICK_WINDOW_MS    1500

/* Limits */
#define MAX_PARTICLES           10
#define VEL_HIST_N              8
#define MAX_SESSIONS            64
#define MAX_SRC_LEN             48
#define MAX_CID_LEN             96
#define MAX_EVENT_LEN           32
#define MAX_REASON_LEN          48
#define MAX_RX_BUF              4096

/* Menu IDs */
#define IDM_HEADER              1001
#define IDM_TOGGLE_VISIBLE      1002
#define IDM_TOGGLE_TOPMOST      1003
#define IDM_TOGGLE_CLICKTHROUGH 1004
#define IDM_TOGGLE_GRAVITY      1005
#define IDM_TOGGLE_FLIP         1006
#define IDM_SUB_PHYSICS         1007
#define IDM_SUB_APPEARANCE      1008
#define IDM_SUB_PREVIEW         1009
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
#define IDM_THEME_LIGHT         1031
#define IDM_THEME_DARK          1032
#define IDM_THEME_AUTO          1033
#define IDM_EXIT                1099

/* Menu item flags */
#define MIF_SEP                 0x01u
#define MIF_HEADER              0x02u
#define MIF_CHECK               0x04u
#define MIF_RADIO               0x08u
#define MIF_SUBMENU             0x10u
#define MIF_DANGER              0x20u
#define MAX_MENU_ITEMS          16

typedef enum ThemeMode {
    THEME_LIGHT = 0,
    THEME_DARK  = 1,
    THEME_AUTO  = 2
} ThemeMode;

typedef enum SessionKind {
    SESSION_NONE     = 0,
    SESSION_THINKING = 1,
    SESSION_TYPING   = 2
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
    PHYS_NONE    = 0,
    PHYS_PICKED  = 1,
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
    float        x, y, vx, vy;
    ULONGLONG    born_ms;
    DWORD        life_ms;
} Particle;

typedef struct VelSample {
    POINT     pt;
    ULONGLONG t_ms;
} VelSample;

typedef struct ThemeColors {
    COLORREF bg, border, hover, danger_bg, danger_text, text, muted, divider, accent;
} ThemeColors;

typedef struct MenuItem {
    UINT           id;
    const wchar_t *label;
    unsigned int   flags;
    bool           checked;
    RECT           rc;
} MenuItem;

typedef struct MenuState {
    bool     is_sub;
    int      count;
    int      hover_idx;
    UINT     open_sub_id;
    UINT     dpi;
    bool     dark;
    bool     use_dwm;
    int      win_w, win_h;
    MenuItem items[MAX_MENU_ITEMS];
} MenuState;

static const wchar_t *WND_CLASS_NAME    = L"HachimiDeskpetClass";
static const wchar_t *SHADOW_CLASS_NAME = L"HachimiShadowClass";
static const wchar_t *TIP_CLASS_NAME    = L"HachimiTipClass";
static const wchar_t *MENU_CLASS_NAME   = L"HachimiMenuClass";
static const wchar_t *MUTEX_NAME        = L"Local\\HachimiDeskpetWinSingleInstance";
static const wchar_t *RUN_REG_PATH      = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t *RUN_REG_NAME      = L"HachimiDeskpet";

/* Compact lookup tables */
static const ThemeColors g_themes[2] = {
    { /* Light blue-gray / frost white (default) */
      RGB(242,246,252), RGB(206,217,232), RGB(224,234,247),
      RGB(253,232,236), RGB(205,52,82),   RGB(30,41,59),
      RGB(100,116,139), RGB(222,230,242), RGB(79,124,224) },
    { /* Cool slate dark */
      RGB(28,33,44),    RGB(66,76,98),    RGB(45,53,70),
      RGB(74,34,44),    RGB(255,134,154), RGB(238,242,248),
      RGB(148,163,184), RGB(48,56,74),    RGB(118,169,250) }
};

static const wchar_t *g_state_zh[PET_STATE_COUNT] = {
    L"发呆", L"思考中", L"打字中", L"开心", L"睡觉中", L"被拎起", L"下落中"
};
static const char *g_state_en[PET_STATE_COUNT] = {
    "idle", "thinking", "typing", "happy", "sleeping", "picked", "falling"
};
static const COLORREF g_state_dots[PET_STATE_COUNT] = {
    RGB(174,156,252), RGB(255,196,86), RGB(98,224,158), RGB(255,118,158),
    RGB(144,156,224), RGB(114,198,255), RGB(114,198,255)
};

/* Global state */
static HWND             g_hwnd = NULL;
static HWND             g_shadow_hwnd = NULL;
static HWND             g_tip_hwnd = NULL;
static HWND             g_menu_hwnd = NULL;
static HWND             g_submenu_hwnd = NULL;
static UINT             g_msgTaskbarCreated = 0;
static HICON            g_appIcon = NULL;
static wchar_t          g_exePath[MAX_PATH];
static wchar_t          g_iniPath[MAX_PATH];

/* Unpacked single asset blob */
static uint8_t         *g_asset_blob = NULL;
static const uint32_t  *g_palettes = NULL;
static const PetFrame  *g_frames = NULL;
static const uint8_t   *g_pixel_pool = NULL;

/* Config & geometry */
static int              g_win_x = 0, g_win_y = 0;
static bool             g_has_saved_pos = false;
static float            g_scale = 1.0f;
static UINT             g_dpi = 96;
static bool             g_topmost = true;
static bool             g_clickthrough = false;
static bool             g_visible = true;
static bool             g_gravity_drop = false;
static bool             g_flip_x = false;
static int              g_theme_mode = THEME_LIGHT;
static int              g_port = 47832;
static DWORD            g_idle_to_sleep_sec = 300;
static DWORD            g_stale_session_sec = 180;
static DWORD            g_min_state_hold_ms = 650;
static DWORD            g_long_task_sec = 60;

/* Cat DIB surface */
static HDC              g_mem_dc = NULL;
static HBITMAP          g_dib = NULL;
static HGDIOBJ          g_old_bmp = NULL;
static uint32_t        *g_dib_bits = NULL;
static int              g_buf_w = 0, g_buf_h = 0;
static int              g_anchor_px_x = 0, g_anchor_px_y = 0;
static int             *g_x_lut = NULL;
static int              g_x_lut_cap = 0;

/* Shadow surface */
static HDC              g_sh_dc = NULL;
static HBITMAP          g_sh_dib = NULL;
static HGDIOBJ          g_sh_old_bmp = NULL;
static uint32_t        *g_sh_bits = NULL;
static int              g_sh_w = 0, g_sh_h = 0;
static bool             g_sh_visible = false;
static bool             g_sh_dark_bg = false;
static ULONGLONG        g_sh_last_sample_ms = 0;
static int              g_sh_last_sx = -99999, g_sh_last_sy = -99999;

/* Custom tip & menu state */
static bool             g_tip_visible = false;
static bool             g_tip_use_dwm = false;
static bool             g_menu_open = false;
static bool             g_submenu_open = false;
static MenuState        g_menu_root;
static MenuState        g_menu_sub;
static wchar_t          g_menu_hdr[96];

/* Animation, physics & interaction */
static PetAnimState     g_cur_state = PET_STATE_IDLE;
static ULONGLONG        g_state_entered_ms = 0;
static int              g_preview_state = -1;
static uint16_t         g_frame_idx = 0;
static bool             g_bouncing = false;
static bool             g_landing_bounce = false;
static ULONGLONG        g_bounce_start_ms = 0;

static PhysMode         g_phys_mode = PHYS_NONE;
static float            g_fall_x = 0.0f, g_fall_y = 0.0f;
static float            g_fall_vx = 0.0f, g_fall_vy = 0.0f;
static int              g_fall_ground_y = 0;
static ULONGLONG        g_fall_last_ms = 0;
static int              g_grab_orig_x = 0, g_grab_orig_y = 0;
static int              g_grab_off_x = 0, g_grab_off_y = 0;
static ULONGLONG        g_grab_start_ms = 0;
static bool             g_grab_gliding = false;
static bool             g_in_place_locked = false;

static bool             g_mouse_down = false;
static bool             g_dragging = false;
static POINT            g_drag_start_cursor = {0, 0};
static bool             g_tracking_mouse = false;
static VelSample        g_vel_hist[VEL_HIST_N];
static int              g_vel_idx = 0, g_vel_cnt = 0;

static uint32_t         g_rng_state = 0;
static int              g_wake_click_count = 0, g_wake_clicks_needed = 0;
static ULONGLONG        g_wake_last_click_ms = 0;
static Particle         g_particles[MAX_PARTICLES];
static ULONGLONG        g_last_zzz_ms = 0;
static uint8_t          g_zzz_toggle = 0;
static int              g_pet_last_x = 0, g_pet_accum_dx = 0, g_pet_dir = 0, g_pet_reversals = 0;
static ULONGLONG        g_pet_last_ms = 0, g_pet_cooldown_until_ms = 0;

/* State machine & IPC */
static SessionEntry     g_sessions[MAX_SESSIONS];
static ULONGLONG        g_last_activity_ms = 0;
static ULONGLONG        g_happy_until_ms = 0;
static ULONGLONG        g_busy_start_ms = 0;
static char             g_happy_src[MAX_SRC_LEN];

static SRWLOCK          g_status_lock = SRWLOCK_INIT;
static char             g_status_json[384];
static wchar_t          g_status_tip[256];

static volatile LONG    g_stop_server = 0;
static SOCKET           g_listen_sock = INVALID_SOCKET;
static HANDLE           g_server_thread = NULL;

/* ============================================================================
 * Zero-CRT Helpers
 * ============================================================================ */

static size_t StrLenA(const char *s) { size_t n = 0; while (s[n]) ++n; return n; }

static bool MemEq(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; ++i) if (a[i] != b[i]) return false;
    return true;
}

static bool StrEqA(const char *a, const char *b) {
    while (*a && *b) { if (*a != *b) return false; ++a; ++b; }
    return *a == *b;
}

static bool StrStartsWithA(const char *s, const char *p) {
    while (*p) if (*s++ != *p++) return false;
    return true;
}

static const char *MemChrA(const char *s, char ch, size_t n) {
    for (size_t i = 0; i < n; ++i) if (s[i] == ch) return s + i;
    return NULL;
}

static const char *StrStrA(const char *hay, const char *needle) {
    size_t nlen = StrLenA(needle);
    if (!nlen) return hay;
    for (; *hay; ++hay) if (*hay == *needle && MemEq(hay, needle, nlen)) return hay;
    return NULL;
}

static void CopyStrSafeA(char *dst, size_t cap, const char *src) {
    if (!cap) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t i = 0;
    while (src[i] && i + 1 < cap) { dst[i] = src[i]; ++i; }
    dst[i] = '\0';
}

static size_t AppendStrA(char *dst, size_t cap, size_t pos, const char *s) {
    while (*s && pos + 1 < cap) dst[pos++] = *s++;
    if (pos < cap) dst[pos] = '\0';
    return pos;
}

static size_t AppendUintA(char *dst, size_t cap, size_t pos, unsigned int v) {
    char tmp[16]; int len = 0;
    if (!v) tmp[len++] = '0';
    else while (v && len < 16) { tmp[len++] = (char)('0' + (v % 10)); v /= 10; }
    while (len > 0 && pos + 1 < cap) dst[pos++] = tmp[--len];
    if (pos < cap) dst[pos] = '\0';
    return pos;
}

static int ParseIntW(const wchar_t *s) {
    int sign = 1, v = 0;
    while (*s == L' ' || *s == L'\t') ++s;
    if (*s == L'-') { sign = -1; ++s; }
    else if (*s == L'+') ++s;
    while (*s >= L'0' && *s <= L'9') { v = v * 10 + (int)(*s - L'0'); ++s; }
    return sign * v;
}

static float ParseScaleW(const wchar_t *s) {
    float v = 0.0f;
    while (*s == L' ' || *s == L'\t') ++s;
    while (*s >= L'0' && *s <= L'9') { v = v * 10.0f + (float)(*s - L'0'); ++s; }
    if (*s == L'.') {
        ++s; float place = 0.1f;
        while (*s >= L'0' && *s <= L'9') { v += (float)(*s - L'0') * place; place *= 0.1f; ++s; }
    }
    return v;
}

static uint32_t NextRand32(void) {
    uint32_t x = g_rng_state;
    if (!x) {
        x = (uint32_t)(GetTickCount64() ^ __rdtsc() ^ ((uint64_t)GetCurrentProcessId() << 16));
        if (!x) x = 0x9E3779B9u;
    }
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return (g_rng_state = x);
}

static int RollWakeClicks(void) {
    g_rng_state ^= (uint32_t)(GetTickCount64() ^ __rdtsc());
    return WAKE_CLICKS_MIN + (int)(NextRand32() % (uint32_t)(WAKE_CLICKS_MAX - WAKE_CLICKS_MIN + 1));
}

static int DpiPx(UINT dpi, int px) {
    return (px * (int)dpi + 48) / 96;
}

static bool IsDarkThemeActive(void) {
    if (g_theme_mode != THEME_AUTO) return (g_theme_mode == THEME_DARK);
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_READ, &hKey) != ERROR_SUCCESS) return true;
    DWORD val = 1, cb = sizeof(val), type = 0;
    LONG rc = RegQueryValueExW(hKey, L"AppsUseLightTheme", NULL, &type, (BYTE *)&val, &cb);
    RegCloseKey(hKey);
    return (rc != ERROR_SUCCESS) ? true : (val == 0);
}

static bool ApplyRoundedStyle(HWND hwnd, COLORREF borderColor, int w, int h, int r) {
    typedef HRESULT(WINAPI *PFN_DwmSetWindowAttribute)(HWND, DWORD, LPCVOID, DWORD);
    static PFN_DwmSetWindowAttribute pDwmSet = NULL;
    static bool resolved = false;
    if (!resolved) {
        HMODULE hDwm = LoadLibraryW(L"dwmapi.dll");
        if (hDwm) pDwmSet = (PFN_DwmSetWindowAttribute)GetProcAddress(hDwm, "DwmSetWindowAttribute");
        resolved = true;
    }
    if (pDwmSet) {
        DWORD pref = 2; /* DWMWCP_ROUND */
        if (pDwmSet(hwnd, 33, &pref, sizeof(pref)) == S_OK) {
            pDwmSet(hwnd, 34, &borderColor, sizeof(borderColor));
            return true;
        }
    }
    HRGN rgn = CreateRoundRectRgn(0, 0, w + 1, h + 1, r * 2, r * 2);
    if (rgn) SetWindowRgn(hwnd, rgn, TRUE);
    return false;
}

static HFONT CreateUiFont(UINT dpi, bool bold) {
    return CreateFontW(-MulDiv(9, (int)dpi, 72), 0, 0, 0, bold ? FW_SEMIBOLD : FW_NORMAL,
                       FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS,
                       L"Microsoft YaHei UI");
}

static void FillSolidRectDC(HDC hdc, const RECT *rc, COLORREF color) {
    SetDCBrushColor(hdc, color);
    FillRect(hdc, rc, (HBRUSH)GetStockObject(DC_BRUSH));
}

static void DrawDot(HDC hdc, int cx, int cy, int r, COLORREF color) {
    HGDIOBJ ob = SelectObject(hdc, GetStockObject(DC_BRUSH));
    HGDIOBJ op = SelectObject(hdc, GetStockObject(DC_PEN));
    SetDCBrushColor(hdc, color);
    SetDCPenColor(hdc, color);
    Ellipse(hdc, cx - r, cy - r, cx + r + 1, cy + r + 1);
    SelectObject(hdc, op);
    SelectObject(hdc, ob);
}

static void DrawCardBorder(HDC hdc, const RECT *rc, UINT dpi, COLORREF borderColor) {
    HGDIOBJ op = SelectObject(hdc, GetStockObject(DC_PEN));
    HGDIOBJ ob = SelectObject(hdc, GetStockObject(NULL_BRUSH));
    SetDCPenColor(hdc, borderColor);
    int rr = DpiPx(dpi, 16);
    RoundRect(hdc, 0, 0, rc->right, rc->bottom, rr, rr);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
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
                outSize == PET_BLOB_RAW_SIZE) ok = true;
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
 * Config & Autorun
 * ============================================================================ */

static void InitPaths(void) {
    DWORD len = GetModuleFileNameW(NULL, g_exePath, MAX_PATH);
    if (len >= MAX_PATH) len = MAX_PATH - 1;
    g_exePath[len] = L'\0';
    lstrcpynW(g_iniPath, g_exePath, MAX_PATH);
    wchar_t *slash = NULL;
    for (wchar_t *p = g_iniPath; *p; ++p) if (*p == L'\\') slash = p;
    if (slash) lstrcpynW(slash + 1, L"hachimi-deskpet.ini", MAX_PATH - (int)(slash + 1 - g_iniPath));
    else lstrcpynW(g_iniPath, L"hachimi-deskpet.ini", MAX_PATH);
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
    g_gravity_drop = GetPrivateProfileIntW(L"Settings", L"GravityDrop", 0, g_iniPath) != 0;
    g_flip_x       = GetPrivateProfileIntW(L"Settings", L"FlipX", 0, g_iniPath) != 0;

    int tm = (int)GetPrivateProfileIntW(L"Settings", L"Theme", THEME_LIGHT, g_iniPath);
    if (tm >= THEME_LIGHT && tm <= THEME_AUTO) g_theme_mode = tm;

    int port = (int)GetPrivateProfileIntW(L"Settings", L"Port", 47832, g_iniPath);
    if (port > 0 && port <= 65535) g_port = port;
    DWORD envLen = GetEnvironmentVariableW(L"HACHIMI_PORT", buf, 64);
    if (envLen > 0 && envLen < 64) {
        int ep = ParseIntW(buf);
        if (ep > 0 && ep <= 65535) g_port = ep;
    }

    DWORD v;
    v = (DWORD)GetPrivateProfileIntW(L"Settings", L"IdleToSleepTimeout", 300, g_iniPath);
    if (v >= 5 && v <= 86400) g_idle_to_sleep_sec = v;
    v = (DWORD)GetPrivateProfileIntW(L"Settings", L"StaleSessionTimeout", 180, g_iniPath);
    if (v >= 5 && v <= 86400) g_stale_session_sec = v;
    v = (DWORD)GetPrivateProfileIntW(L"Settings", L"MinStateHoldMs", 650, g_iniPath);
    if (v <= 5000) g_min_state_hold_ms = v;
    v = (DWORD)GetPrivateProfileIntW(L"Settings", L"LongTaskSec", 60, g_iniPath);
    if (v <= 3600) g_long_task_sec = v;
}

static void SaveIniInt(const wchar_t *key, int val) {
    wchar_t buf[32];
    wsprintfW(buf, L"%d", val);
    WritePrivateProfileStringW(L"Settings", key, buf, g_iniPath);
}

static void SaveConfig(void) {
    wchar_t buf[32];
    int hundredths = (int)(g_scale * 100.0f + 0.5f);
    wsprintfW(buf, L"%d.%02d", hundredths / 100, hundredths % 100);
    SaveIniInt(L"X", g_win_x);
    SaveIniInt(L"Y", g_win_y);
    WritePrivateProfileStringW(L"Settings", L"Scale", buf, g_iniPath);
    SaveIniInt(L"AlwaysOnTop", g_topmost ? 1 : 0);
    SaveIniInt(L"ClickThrough", g_clickthrough ? 1 : 0);
    SaveIniInt(L"GravityDrop", g_gravity_drop ? 1 : 0);
    SaveIniInt(L"FlipX", g_flip_x ? 1 : 0);
    SaveIniInt(L"Theme", g_theme_mode);
}

static bool IsAutorunEnabled(void) {
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_REG_PATH, 0, KEY_READ, &hKey) != ERROR_SUCCESS) return false;
    DWORD type = 0, cb = 0;
    LONG rc = RegQueryValueExW(hKey, RUN_REG_NAME, NULL, &type, NULL, &cb);
    RegCloseKey(hKey);
    return (rc == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ) && cb > 0);
}

static void ToggleAutorun(void) {
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_REG_PATH, 0, KEY_WRITE, &hKey) != ERROR_SUCCESS) return;
    if (IsAutorunEnabled()) {
        RegDeleteValueW(hKey, RUN_REG_NAME);
    } else {
        wchar_t val[MAX_PATH + 4];
        wsprintfW(val, L"\"%s\"", g_exePath);
        RegSetValueExW(hKey, RUN_REG_NAME, 0, REG_SZ, (const BYTE *)val,
                       (DWORD)((lstrlenW(val) + 1) * sizeof(wchar_t)));
    }
    RegCloseKey(hKey);
}

/* ============================================================================
 * DPI, DIB Surface, Particles & Renderer
 * ============================================================================ */

static UINT QueryWindowDpi(HWND hwnd) {
    typedef UINT(WINAPI *PFN_GetDpiForWindow)(HWND);
    static PFN_GetDpiForWindow pGet = NULL;
    static bool resolved = false;
    if (!resolved) {
        pGet = (PFN_GetDpiForWindow)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
        resolved = true;
    }
    if (pGet && hwnd) { UINT d = pGet(hwnd); if (d >= 72 && d <= 480) return d; }
    HDC hdc = GetDC(NULL);
    UINT d = hdc ? (UINT)GetDeviceCaps(hdc, LOGPIXELSX) : 96;
    if (hdc) ReleaseDC(NULL, hdc);
    return d ? d : 96;
}

static void EnablePerMonitorDpiV2(void) {
    typedef BOOL(WINAPI *PFN_SetCtx)(DPI_AWARENESS_CONTEXT);
    PFN_SetCtx pSet = (PFN_SetCtx)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext");
    if (pSet && pSet((DPI_AWARENESS_CONTEXT)-4)) return;
    SetProcessDPIAware();
}

static void ClampToMonitor(int *px, int *py, int w, int h) {
    RECT rc = { *px, *py, *px + w, *py + h };
    HMONITOR hMon = MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = { sizeof(mi) };
    if (!GetMonitorInfoW(hMon, &mi)) return;
    const RECT *wa = &mi.rcWork;
    if (*px + w > wa->right)  *px = wa->right - w;
    if (*py + h > wa->bottom) *py = wa->bottom - h;
    if (*px < wa->left)       *px = wa->left;
    if (*py < wa->top)        *py = wa->top;
}

static void FreeDib(HDC *dc, HBITMAP *dib, HGDIOBJ *old, uint32_t **bits, int *w, int *h) {
    if (*dc && *old) { SelectObject(*dc, *old); *old = NULL; }
    if (*dib) { DeleteObject(*dib); *dib = NULL; }
    if (*dc) { DeleteDC(*dc); *dc = NULL; }
    *bits = NULL; *w = 0; *h = 0;
}

static bool AllocDib(int w, int h, HDC *dc, HBITMAP *dib, HGDIOBJ *old, uint32_t **bits, int *ow, int *oh) {
    if (*dib && *ow == w && *oh == h) return true;
    FreeDib(dc, dib, old, bits, ow, oh);
    HDC sdc = GetDC(NULL);
    *dc = CreateCompatibleDC(sdc);
    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    void *p = NULL;
    *dib = CreateDIBSection(sdc, &bmi, DIB_RGB_COLORS, &p, NULL, 0);
    ReleaseDC(NULL, sdc);
    if (!*dib || !*dc || !p) { FreeDib(dc, dib, old, bits, ow, oh); return false; }
    *old = SelectObject(*dc, *dib);
    *bits = (uint32_t *)p;
    *ow = w; *oh = h;
    return true;
}

static bool EnsureSurface(void) {
    float rs = g_scale * ((float)g_dpi / 96.0f);
    int w = (int)(CANVAS_LOGICAL_W * rs + 0.5f);
    int h = (int)(CANVAS_LOGICAL_H * rs + 0.5f);
    if (w < 32) w = 32;
    if (h < 32) h = 32;
    if (!AllocDib(w, h, &g_mem_dc, &g_dib, &g_old_bmp, &g_dib_bits, &g_buf_w, &g_buf_h)) return false;
    g_anchor_px_x = (int)(CANVAS_ANCHOR_X * rs + 0.5f);
    g_anchor_px_y = (int)(CANVAS_ANCHOR_Y * rs + 0.5f);
    if (w > g_x_lut_cap) {
        int *nl = g_x_lut
            ? (int *)HeapReAlloc(GetProcessHeap(), 0, g_x_lut, (SIZE_T)w * sizeof(int))
            : (int *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)w * sizeof(int));
        if (nl) { g_x_lut = nl; g_x_lut_cap = w; }
    }
    return true;
}

static void ClearParticles(void) {
    memset(g_particles, 0, sizeof(g_particles));
    if (g_hwnd) KillTimer(g_hwnd, TIMER_PARTICLES);
}

static int CountActiveParticles(ULONGLONG now) {
    int cnt = 0;
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        if (g_particles[i].kind == PT_NONE) continue;
        if (now >= g_particles[i].born_ms + (ULONGLONG)g_particles[i].life_ms) g_particles[i].kind = PT_NONE;
        else cnt++;
    }
    return cnt;
}

static void SpawnParticle(ParticleKind kind, float x, float y, float vx, float vy, DWORD life_ms) {
    if (!g_visible || !g_hwnd || kind == PT_NONE) return;
    ULONGLONG now = GetTickCount64(), oldestBorn = ~0ULL;
    int slot = -1, oldest = 0;
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        if (g_particles[i].kind == PT_NONE) { slot = i; break; }
        if (g_particles[i].born_ms < oldestBorn) { oldestBorn = g_particles[i].born_ms; oldest = i; }
    }
    if (slot < 0) slot = oldest;
    Particle *pt = &g_particles[slot];
    pt->kind = kind; pt->x = x; pt->y = y; pt->vx = vx; pt->vy = vy;
    pt->born_ms = now; pt->life_ms = life_ms;
    SetTimer(g_hwnd, TIMER_PARTICLES, 40, NULL);
}

static void SpawnParticleBurst(ParticleKind kind, int count) {
    for (int i = 0; i < count; ++i) {
        SpawnParticle(kind,
                      (float)CANVAS_ANCHOR_X + (float)((int)(NextRand32() % 49u) - 24),
                      44.0f + (float)(NextRand32() % 19u),
                      (float)((int)(NextRand32() % 37u) - 18),
                      -(28.0f + (float)(NextRand32() % 21u)),
                      900u + (NextRand32() % 351u));
    }
}

static void DrawGlyphBlock(int x0, int y0, int blk, uint32_t r, uint32_t g, uint32_t b, uint32_t a) {
    int x1 = x0 + blk, y1 = y0 + blk;
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0;
    if (x1 > g_buf_w) x1 = g_buf_w; if (y1 > g_buf_h) y1 = g_buf_h;
    uint32_t inv = 255u - a;
    uint32_t pr = (r * a + 127u) / 255u, pg = (g * a + 127u) / 255u, pb = (b * a + 127u) / 255u;
    for (int py = y0; py < y1; ++py) {
        uint32_t *row = g_dib_bits + (size_t)py * (size_t)g_buf_w;
        for (int px = x0; px < x1; ++px) {
            uint32_t d = row[px];
            uint32_t oa = a + ((d >> 24) * inv + 127u) / 255u;
            uint32_t or_ = pr + (((d >> 16) & 0xFFu) * inv + 127u) / 255u;
            uint32_t og = pg + (((d >> 8) & 0xFFu) * inv + 127u) / 255u;
            uint32_t ob = pb + ((d & 0xFFu) * inv + 127u) / 255u;
            if (oa > 255u) oa = 255u;
            if (or_ > oa) or_ = oa; if (og > oa) og = oa; if (ob > oa) ob = oa;
            row[px] = (oa << 24) | (or_ << 16) | (og << 8) | ob;
        }
    }
}

static void RenderParticles(void) {
    ULONGLONG now = GetTickCount64();
    if (!CountActiveParticles(now)) return;
    float baseScale = g_scale * ((float)g_dpi / 96.0f);
    int blk = (int)(baseScale * (float)PET_NATIVE_SCALE + 0.5f);
    if (blk < 1) blk = 1;

    static const uint8_t mZzzS[4]  = { 0x0F, 0x02, 0x04, 0x0F };
    static const uint8_t mZzzL[5]  = { 0x1F, 0x02, 0x04, 0x08, 0x1F };
    static const uint8_t mHeart[6] = { 0x36, 0x7F, 0x7F, 0x3E, 0x1C, 0x08 };
    static const uint8_t mStar[5]  = { 0x04, 0x0E, 0x1F, 0x0E, 0x04 };

    for (int i = 0; i < MAX_PARTICLES; ++i) {
        Particle *pt = &g_particles[i];
        if (pt->kind == PT_NONE) continue;
        float sec = (float)(now - pt->born_ms) * 0.001f;
        float t = (float)(now - pt->born_ms) / (float)pt->life_ms;
        float af = (t < 0.15f) ? (t / 0.15f) : (t > 0.65f ? (1.0f - t) / 0.35f : 1.0f);
        if (af < 0.0f) af = 0.0f; else if (af > 1.0f) af = 1.0f;
        uint32_t aMain = (uint32_t)(af * 245.0f + 0.5f);
        if (!aMain) continue;

        const uint8_t *mask = mStar;
        int gw = 5, gh = 5;
        uint32_t fr = 255, fg = 214, fb = 72, sr = 128, sg = 86, sb = 16;
        if (pt->kind == PT_ZZZ_S || pt->kind == PT_ZZZ_L) {
            bool big = (pt->kind == PT_ZZZ_L);
            mask = big ? mZzzL : mZzzS; gw = gh = big ? 5 : 4;
            fr = 172; fg = 156; fb = 250; sr = 58; sg = 46; sb = 112;
        } else if (pt->kind == PT_HEART) {
            mask = mHeart; gw = 7; gh = 6;
            fr = 255; fg = 110; fb = 148; sr = 112; sg = 30; sb = 56;
        }
        int ox = (int)((pt->x + pt->vx * sec) * baseScale + 0.5f) - (gw * blk) / 2;
        int oy = (int)((pt->y + pt->vy * sec) * baseScale + 0.5f) - (gh * blk) / 2;
        for (int pass = 0; pass < 2; ++pass) {
            uint32_t r = pass ? fr : sr, g = pass ? fg : sg, b = pass ? fb : sb;
            uint32_t a = pass ? aMain : (aMain >> 1);
            int off = pass ? 0 : blk;
            for (int row = 0; row < gh; ++row) {
                uint8_t bits = mask[row];
                for (int col = 0; col < gw; ++col) {
                    if (bits & (1u << (gw - 1 - col)))
                        DrawGlyphBlock(ox + col * blk + off, oy + row * blk + off, blk, r, g, b, a);
                }
            }
        }
    }
}

static void GetBounceScale(float *out_sx, float *out_sy) {
    *out_sx = 1.0f; *out_sy = 1.0f;
    if (!g_bouncing) return;
    ULONGLONG dur = g_landing_bounce ? LAND_BOUNCE_DURATION_MS : BOUNCE_DURATION_MS;
    ULONGLONG elapsed = GetTickCount64() - g_bounce_start_ms;
    if (elapsed >= dur) {
        g_bouncing = false; g_landing_bounce = false;
        if (g_hwnd) KillTimer(g_hwnd, TIMER_BOUNCE);
        return;
    }
    static const float kt[5]  = { 0.00f, 0.20f, 0.54f, 0.80f, 1.00f };
    static const float ksx[5] = { 1.00f, 1.08f, 0.97f, 1.02f, 1.00f };
    static const float ksy[5] = { 1.00f, 0.84f, 1.04f, 0.99f, 1.00f };
    static const float lsx[5] = { 1.00f, 1.10f, 0.95f, 1.03f, 1.00f };
    static const float lsy[5] = { 1.00f, 0.82f, 1.06f, 0.97f, 1.00f };
    const float *psx = g_landing_bounce ? lsx : ksx, *psy = g_landing_bounce ? lsy : ksy;
    float t = (float)elapsed / (float)dur;
    int i = 0; while (i < 3 && t > kt[i + 1]) ++i;
    float f = (t - kt[i]) / (kt[i + 1] - kt[i]);
    *out_sx = psx[i] + (psx[i + 1] - psx[i]) * f;
    *out_sy = psy[i] + (psy[i + 1] - psy[i]) * f;
}

static void RenderCurrentFrame(void) {
    if (!g_hwnd || !g_visible || !g_pixel_pool || !EnsureSurface() || !g_dib_bits || !g_x_lut) return;
    memset(g_dib_bits, 0, (size_t)g_buf_w * (size_t)g_buf_h * sizeof(uint32_t));

    if (g_frame_idx >= g_pet_frame_counts[g_cur_state]) g_frame_idx = 0;
    const PetFrame *fr = &g_frames[g_pet_frame_starts[g_cur_state] + g_frame_idx];
    const uint32_t *pal = g_palettes + ((size_t)g_cur_state * 256u);

    if (fr->crop_w > 0 && fr->crop_h > 0) {
        float sx = 1.0f, sy = 1.0f;
        GetBounceScale(&sx, &sy);
        float baseScale = g_scale * ((float)g_dpi / 96.0f);
        float effX = baseScale * (float)PET_NATIVE_SCALE * sx;
        float effY = baseScale * (float)PET_NATIVE_SCALE * sy;
        float invX = 1.0f / effX, invY = 1.0f / effY;
        const float nax = (float)(PET_ANCHOR_X / PET_NATIVE_SCALE);
        const float nay = (float)(PET_ANCHOR_Y / PET_NATIVE_SCALE);

        float fx0 = g_flip_x ? (nax - (float)(fr->crop_x + fr->crop_w)) : ((float)fr->crop_x - nax);
        float fx1 = g_flip_x ? (nax - (float)fr->crop_x)                : ((float)(fr->crop_x + fr->crop_w) - nax);
        float ax = (float)g_anchor_px_x, ay = (float)g_anchor_px_y;

        int dx0 = (int)(ax + fx0 * effX), dx1 = (int)(ax + fx1 * effX + 0.9999f);
        int dy0 = (int)(ay + ((float)fr->crop_y - nay) * effY);
        int dy1 = (int)(ay + ((float)(fr->crop_y + fr->crop_h) - nay) * effY + 0.9999f);
        if (dx0 < 0) dx0 = 0; if (dx1 > g_buf_w) dx1 = g_buf_w;
        if (dy0 < 0) dy0 = 0; if (dy1 > g_buf_h) dy1 = g_buf_h;

        int vx0 = dx1, vx1 = dx0;
        for (int dx = dx0; dx < dx1; ++dx) {
            float ox = ((float)dx + 0.5f - ax) * invX;
            float nx = g_flip_x ? (nax - ox) : (nax + ox);
            int rx = (int)(nx >= 0.0f ? nx : -1.0f) - (int)fr->crop_x;
            if (rx >= 0 && rx < (int)fr->crop_w) {
                g_x_lut[dx] = rx;
                if (dx < vx0) vx0 = dx;
                if (dx + 1 > vx1) vx1 = dx + 1;
            } else g_x_lut[dx] = -1;
        }
        if (vx0 < vx1) {
            const uint8_t *srcBase = g_pixel_pool + fr->pixel_offset;
            int cw = (int)fr->crop_w, ch = (int)fr->crop_h;
            for (int dy = dy0; dy < dy1; ++dy) {
                float ny = ((float)dy + 0.5f - ay) * invY + nay;
                int ry = (int)(ny >= 0.0f ? ny : -1.0f) - (int)fr->crop_y;
                if (ry < 0 || ry >= ch) continue;
                const uint8_t *sr = srcBase + (size_t)ry * (size_t)cw;
                uint32_t *dr = g_dib_bits + (size_t)dy * (size_t)g_buf_w;
                for (int dx = vx0; dx < vx1; ++dx) {
                    int rx = g_x_lut[dx];
                    if (rx >= 0 && sr[rx]) dr[dx] = pal[sr[rx]];
                }
            }
        }
    }

    RenderParticles();

    POINT ptDst = { g_win_x, g_win_y }, ptSrc = { 0, 0 };
    SIZE szWnd = { g_buf_w, g_buf_h };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    HDC sdc = GetDC(NULL);
    UpdateLayeredWindow(g_hwnd, sdc, &ptDst, &szWnd, g_mem_dc, &ptSrc, 0, &bf, ULW_ALPHA);
    ReleaseDC(NULL, sdc);
}

static void ScheduleAnimTimer(void) {
    if (!g_hwnd || !g_visible) return;
    if (g_frame_idx >= g_pet_frame_counts[g_cur_state]) g_frame_idx = 0;
    UINT delay = g_frames[g_pet_frame_starts[g_cur_state] + g_frame_idx].delay_ms;
    SetTimer(g_hwnd, TIMER_ANIM, delay < 20 ? 20 : delay, NULL);
}

static void StartBounce(bool landing) {
    if (!g_visible || !g_hwnd) return;
    g_bouncing = true; g_landing_bounce = landing;
    g_bounce_start_ms = GetTickCount64();
    SetTimer(g_hwnd, TIMER_BOUNCE, 16, NULL);
    if (!landing) RenderCurrentFrame();
}

/* ============================================================================
 * Adaptive Light/Dark Landing-Spot Shadow
 * ============================================================================ */

static void ComputeLandingTarget(int winX, int winY, int *outX, int *outY) {
    int tx = winX, ty = winY;
    ClampToMonitor(&tx, &ty, g_buf_w, g_buf_h);
    if (g_gravity_drop) {
        RECT rc = { tx, ty, tx + g_buf_w, ty + g_buf_h };
        MONITORINFO mi = { sizeof(mi) };
        if (GetMonitorInfoW(MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST), &mi))
            ty = mi.rcWork.bottom - g_buf_h;
    } else if ((g_phys_mode == PHYS_PICKED || g_phys_mode == PHYS_FALLING) && g_in_place_locked) {
        tx = g_grab_orig_x; ty = g_grab_orig_y;
    }
    *outX = tx; *outY = ty;
}

static void HideDropShadow(void) {
    if (!g_shadow_hwnd || !g_sh_visible) return;
    ShowWindow(g_shadow_hwnd, SW_HIDE);
    g_sh_visible = false;
}

static void UpdateDropShadow(void) {
    if (!g_shadow_hwnd || !g_visible) return;
    float rs = g_scale * ((float)g_dpi / 96.0f);
    int w = (int)(84.0f * rs + 0.5f), h = (int)(16.0f * rs + 0.5f);
    if (w < 24) w = 24; if (h < 6) h = 6;
    if (!AllocDib(w, h, &g_sh_dc, &g_sh_dib, &g_sh_old_bmp, &g_sh_bits, &g_sh_w, &g_sh_h)) return;

    int tx = g_win_x, ty = g_win_y;
    ComputeLandingTarget(g_win_x, g_win_y, &tx, &ty);
    int sx = tx + g_anchor_px_x - g_sh_w / 2;
    int sy = ty + g_anchor_px_y - g_sh_h / 2 - 2;

    ULONGLONG now = GetTickCount64();
    int dsx = sx - g_sh_last_sx; if (dsx < 0) dsx = -dsx;
    int dsy = sy - g_sh_last_sy; if (dsy < 0) dsy = -dsy;
    if (!g_sh_visible || (now - g_sh_last_sample_ms >= 80) || dsx >= 8 || dsy >= 8) {
        g_sh_last_sample_ms = now; g_sh_last_sx = sx; g_sh_last_sy = sy;
        HDC sdc = GetDC(NULL);
        if (sdc) {
            int sampleY = sy + g_sh_h / 2, sum = 0, cnt = 0;
            int xs[2] = { sx - 6, sx + g_sh_w + 6 };
            for (int i = 0; i < 2; ++i) {
                COLORREF c = GetPixel(sdc, xs[i], sampleY);
                if (c != CLR_INVALID) {
                    sum += ((int)GetRValue(c) * 77 + (int)GetGValue(c) * 150 + (int)GetBValue(c) * 29) >> 8;
                    cnt++;
                }
            }
            ReleaseDC(NULL, sdc);
            if (cnt > 0) {
                int avg = sum / cnt;
                if (avg < 105) g_sh_dark_bg = true;
                else if (avg > 130) g_sh_dark_bg = false;
            }
        }
    }

    float dist = (float)(ty - g_win_y); if (dist < 0.0f) dist = 0.0f;
    float frac = dist / (500.0f * (float)g_dpi / 96.0f); if (frac > 1.0f) frac = 1.0f;
    float prox = 1.0f - 0.35f * frac;
    float cx = (float)g_sh_w * 0.5f, cy = (float)g_sh_h * 0.5f;
    float rx = (float)g_sh_w * 0.44f * (0.74f + 0.26f * prox);
    float ry = (float)g_sh_h * 0.44f * (0.74f + 0.26f * prox);
    float invRx2 = 1.0f / (rx * rx), invRy2 = 1.0f / (ry * ry);
    uint32_t bR = g_sh_dark_bg ? 212u : 42u, bG = g_sh_dark_bg ? 198u : 32u, bB = g_sh_dark_bg ? 255u : 74u;
    float peakA = (g_sh_dark_bg ? 76.0f : 68.0f) * prox;

    memset(g_sh_bits, 0, (size_t)g_sh_w * (size_t)g_sh_h * sizeof(uint32_t));
    for (int y = 0; y < g_sh_h; ++y) {
        float dy = (float)y + 0.5f - cy, dy2 = dy * dy * invRy2;
        if (dy2 >= 1.0f) continue;
        uint32_t *row = g_sh_bits + (size_t)y * (size_t)g_sh_w;
        for (int x = 0; x < g_sh_w; ++x) {
            float dx = (float)x + 0.5f - cx, d2 = dx * dx * invRx2 + dy2;
            if (d2 < 1.0f) {
                float f = 1.0f - d2;
                uint32_t a = (uint32_t)(f * f * peakA);
                if (a) row[x] = (a << 24) | (((bR * a + 127u) / 255u) << 16) |
                                (((bG * a + 127u) / 255u) << 8) | ((bB * a + 127u) / 255u);
            }
        }
    }

    POINT ptDst = { sx, sy }, ptSrc = { 0, 0 };
    SIZE szWnd = { g_sh_w, g_sh_h };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    HDC sdc = GetDC(NULL);
    UpdateLayeredWindow(g_shadow_hwnd, sdc, &ptDst, &szWnd, g_sh_dc, &ptSrc, 0, &bf, ULW_ALPHA);
    ReleaseDC(NULL, sdc);
    g_sh_visible = true;
    SetWindowPos(g_shadow_hwnd, g_hwnd, sx, sy, g_sh_w, g_sh_h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

/* ============================================================================
 * Custom Rounded Hover Status Pill
 * ============================================================================ */

static void HideCustomTip(void) {
    if (!g_tip_hwnd || !g_tip_visible) return;
    ShowWindow(g_tip_hwnd, SW_HIDE);
    g_tip_visible = false;
}

static void ShowCustomTip(void) {
    if (!g_tip_hwnd || !g_visible) return;
    wchar_t tip[256];
    AcquireSRWLockShared(&g_status_lock);
    lstrcpynW(tip, g_status_tip, 256);
    ReleaseSRWLockShared(&g_status_lock);
    if (!tip[0]) return;

    const ThemeColors *tc = &g_themes[IsDarkThemeActive() ? 1 : 0];
    HDC hdc = GetDC(g_tip_hwnd);
    HFONT font = CreateUiFont(g_dpi, false);
    HGDIOBJ of = font ? SelectObject(hdc, font) : NULL;
    SIZE tsz = { 0, 0 };
    GetTextExtentPoint32W(hdc, tip, lstrlenW(tip), &tsz);
    if (of) SelectObject(hdc, of);
    if (font) DeleteObject(font);
    ReleaseDC(g_tip_hwnd, hdc);

    int padX = DpiPx(g_dpi, 11), padY = DpiPx(g_dpi, 6);
    int w = padX + DpiPx(g_dpi, 15) + tsz.cx + padX;
    int h = padY * 2 + tsz.cy;
    if (w < DpiPx(g_dpi, 64)) w = DpiPx(g_dpi, 64);

    int tx = g_win_x + g_anchor_px_x - w / 2;
    int ty = g_win_y + DpiPx(g_dpi, 12) - h;
    RECT rc = { g_win_x, g_win_y, g_win_x + g_buf_w, g_win_y + g_buf_h };
    MONITORINFO mi = { sizeof(mi) };
    if (GetMonitorInfoW(MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST), &mi)) {
        if (tx + w > mi.rcWork.right - 6)  tx = mi.rcWork.right - w - 6;
        if (tx < mi.rcWork.left + 6)       tx = mi.rcWork.left + 6;
        if (ty < mi.rcWork.top + 6)        ty = g_win_y + g_buf_h + 6;
        if (ty + h > mi.rcWork.bottom - 6) ty = mi.rcWork.bottom - h - 6;
    }

    g_tip_use_dwm = ApplyRoundedStyle(g_tip_hwnd, tc->border, w, h, DpiPx(g_dpi, 8));
    SetWindowPos(g_tip_hwnd, HWND_TOPMOST, tx, ty, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(g_tip_hwnd, NULL, TRUE);
    g_tip_visible = true;
}

static LRESULT CALLBACK TipWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc; GetClientRect(hwnd, &rc);
        const ThemeColors *tc = &g_themes[IsDarkThemeActive() ? 1 : 0];
        FillSolidRectDC(hdc, &rc, tc->bg);
        if (!g_tip_use_dwm) DrawCardBorder(hdc, &rc, g_dpi, tc->border);

        int padX = DpiPx(g_dpi, 11), dotR = DpiPx(g_dpi, 4);
        DrawDot(hdc, padX + dotR, (rc.top + rc.bottom) / 2, dotR, g_state_dots[g_cur_state]);

        wchar_t tip[256];
        AcquireSRWLockShared(&g_status_lock);
        lstrcpynW(tip, g_status_tip, 256);
        ReleaseSRWLockShared(&g_status_lock);

        HFONT font = CreateUiFont(g_dpi, false);
        HGDIOBJ of = font ? SelectObject(hdc, font) : NULL;
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, tc->text);
        RECT trc = { padX + dotR * 2 + DpiPx(g_dpi, 7), rc.top, rc.right - padX, rc.bottom };
        DrawTextW(hdc, tip, -1, &trc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if (of) SelectObject(hdc, of);
        if (font) DeleteObject(font);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

/* ============================================================================
 * Tray Icon & Show/Hide
 * ============================================================================ */

static void AddOrUpdateTrayIcon(bool add) {
    NOTIFYICONDATAW nid;
    memset(&nid, 0, sizeof(nid));
    nid.cbSize = sizeof(nid); nid.hWnd = g_hwnd; nid.uID = 1;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = WM_APP_TRAYICON; nid.hIcon = g_appIcon;
    AcquireSRWLockShared(&g_status_lock);
    lstrcpynW(nid.szTip, g_status_tip, 128);
    ReleaseSRWLockShared(&g_status_lock);
    Shell_NotifyIconW(add ? NIM_ADD : NIM_MODIFY, &nid);
}

static void CloseCustomMenu(void);

static void HideToTray(void) {
    if (!g_visible) return;
    g_visible = false;
    HideCustomTip(); CloseCustomMenu(); HideDropShadow();
    g_bouncing = false; g_landing_bounce = false;
    g_phys_mode = PHYS_NONE; g_tracking_mouse = false;
    KillTimer(g_hwnd, TIMER_ANIM); KillTimer(g_hwnd, TIMER_BOUNCE); KillTimer(g_hwnd, TIMER_PHYSICS);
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

static void SetScaleAnchored(float newScale) {
    int fx = g_win_x + g_anchor_px_x, fy = g_win_y + g_anchor_px_y;
    g_scale = newScale;
    EnsureSurface();
    g_win_x = fx - g_anchor_px_x; g_win_y = fy - g_anchor_px_y;
    ClampToMonitor(&g_win_x, &g_win_y, g_buf_w, g_buf_h);
    if (g_visible) RenderCurrentFrame();
    else SetWindowPos(g_hwnd, NULL, g_win_x, g_win_y, g_buf_w, g_buf_h,
                      SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSENDCHANGING);
    SaveConfig();
}

static void ApplyWindowExStyles(void) {
    LONG_PTR ex = WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW |
                  (g_topmost ? WS_EX_TOPMOST : 0) | (g_clickthrough ? WS_EX_TRANSPARENT : 0);
    SetWindowLongPtrW(g_hwnd, GWL_EXSTYLE, ex);
    SetWindowPos(g_hwnd, g_topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
                 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    if (g_shadow_hwnd) {
        SetWindowLongPtrW(g_shadow_hwnd, GWL_EXSTYLE,
                          WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW |
                          (g_topmost ? WS_EX_TOPMOST : 0));
        SetWindowPos(g_shadow_hwnd, g_hwnd, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
}

/* ============================================================================
 * State Machine (Single-Cat Multi-Session Aggregation)
 * ============================================================================ */

static void AppendUniqueSource(char sources[][MAX_SRC_LEN], int *count, const char *src) {
    if (!src || !src[0]) return;
    for (int i = 0; i < *count; ++i) if (StrEqA(sources[i], src)) return;
    if (*count < 16) CopyStrSafeA(sources[(*count)++], MAX_SRC_LEN, src);
}

static void RecomputeState(void) {
    ULONGLONG now = GetTickCount64();
    ULONGLONG staleMs = (ULONGLONG)g_stale_session_sec * 1000ULL;
    ULONGLONG sleepMs = (ULONGLONG)g_idle_to_sleep_sec * 1000ULL;

    int activeCount = 0, srcCount = 0;
    bool hasTyping = false, hasThinking = false;
    char sources[16][MAX_SRC_LEN];
    ULONGLONG nextDeadline = 0;

    for (int i = 0; i < MAX_SESSIONS; ++i) {
        if (!g_sessions[i].active) continue;
        ULONGLONG exp = g_sessions[i].last_seen_ms + staleMs;
        if (now >= exp) { g_sessions[i].active = false; continue; }
        if (!nextDeadline || exp < nextDeadline) nextDeadline = exp;
        activeCount++;
        if (g_sessions[i].kind == SESSION_TYPING) hasTyping = true;
        else if (g_sessions[i].kind == SESSION_THINKING) hasThinking = true;
        AppendUniqueSource(sources, &srcCount, g_sessions[i].src);
    }
    if (!activeCount) g_busy_start_ms = 0;

    PetAnimState autoState = PET_STATE_IDLE;
    if (hasTyping) autoState = PET_STATE_TYPING;
    else if (hasThinking) autoState = PET_STATE_THINKING;
    else if (now < g_happy_until_ms) {
        autoState = PET_STATE_HAPPY;
        if (!nextDeadline || g_happy_until_ms < nextDeadline) nextDeadline = g_happy_until_ms;
        AppendUniqueSource(sources, &srcCount, g_happy_src);
    } else if (now >= g_last_activity_ms + sleepMs) {
        autoState = PET_STATE_SLEEPING;
    } else {
        ULONGLONG sleepAt = g_last_activity_ms + sleepMs;
        if (!nextDeadline || sleepAt < nextDeadline) nextDeadline = sleepAt;
    }

    PetAnimState target = autoState;
    bool isPhys = false, isPreview = false;
    if (g_phys_mode == PHYS_PICKED) { target = PET_STATE_PICKED; isPhys = true; }
    else if (g_phys_mode == PHYS_FALLING || g_phys_mode == PHYS_LANDING || g_phys_mode == PHYS_SLIDING) {
        target = PET_STATE_FALLING; isPhys = true;
    } else if (g_preview_state >= 0 && g_preview_state < PET_STATE_COUNT) {
        target = (PetAnimState)g_preview_state; isPreview = true;
    }

    if (!isPhys && !isPreview && target != g_cur_state && g_min_state_hold_ms > 0) {
        bool waking = ((g_cur_state == PET_STATE_IDLE || g_cur_state == PET_STATE_SLEEPING) &&
                       (target == PET_STATE_THINKING || target == PET_STATE_TYPING || target == PET_STATE_HAPPY)) ||
                      (g_cur_state == PET_STATE_SLEEPING && target == PET_STATE_IDLE);
        bool leavingPhys = (g_cur_state == PET_STATE_PICKED || g_cur_state == PET_STATE_FALLING);
        if (!waking && !leavingPhys) {
            ULONGLONG holdUntil = g_state_entered_ms + (ULONGLONG)g_min_state_hold_ms;
            if (now < holdUntil) {
                target = g_cur_state;
                if (!nextDeadline || holdUntil < nextDeadline) nextDeadline = holdUntil;
            }
        }
    }

    if (nextDeadline > now) {
        ULONGLONG wait = nextDeadline - now;
        if (wait > 0x7FFFFFF0ULL) wait = 0x7FFFFFF0ULL;
        SetTimer(g_hwnd, TIMER_STATE_CHECK, (UINT)wait + 20, NULL);
    } else KillTimer(g_hwnd, TIMER_STATE_CHECK);

    if (target != g_cur_state) {
        g_cur_state = target;
        g_state_entered_ms = now;
        g_frame_idx = 0;
        if (target == PET_STATE_SLEEPING) {
            g_wake_click_count = 0; g_wake_clicks_needed = RollWakeClicks();
            g_last_zzz_ms = now;
            g_pet_reversals = 0; g_pet_dir = 0; g_pet_accum_dx = 0;
        } else {
            g_wake_click_count = 0; g_wake_clicks_needed = 0;
            if (target == PET_STATE_HAPPY && g_visible && g_phys_mode == PHYS_NONE)
                SpawnParticleBurst(PT_HEART, 3);
        }
        if (g_visible) { RenderCurrentFrame(); ScheduleAnimTimer(); }
    }

    char joinedUtf8[256], jsonSources[256];
    joinedUtf8[0] = '\0'; jsonSources[0] = '\0';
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
    wchar_t joinedW[256]; joinedW[0] = L'\0';
    if (joinedUtf8[0]) {
        int n = MultiByteToWideChar(CP_UTF8, 0, joinedUtf8, -1, joinedW, 256);
        if (n <= 0) joinedW[0] = L'\0';
    }

    wchar_t newTip[256];
    if (g_preview_state >= 0) wsprintfW(newTip, L"%s · 预览", g_state_zh[target]);
    else if (srcCount > 0) wsprintfW(newTip, L"%s · %s", g_state_zh[target], joinedW);
    else wsprintfW(newTip, L"%s · 待命", g_state_zh[target]);

    char newJson[384]; size_t p = 0;
    p = AppendStrA(newJson, sizeof(newJson), p, "{\"state\":\"");
    p = AppendStrA(newJson, sizeof(newJson), p, g_state_en[target]);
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
    p = AppendStrA(newJson, sizeof(newJson), p, ",\"dark\":");
    p = AppendStrA(newJson, sizeof(newJson), p, IsDarkThemeActive() ? "true" : "false");
    AppendStrA(newJson, sizeof(newJson), p, "}");

    AcquireSRWLockExclusive(&g_status_lock);
    lstrcpynW(g_status_tip, newTip, 256);
    CopyStrSafeA(g_status_json, sizeof(g_status_json), newJson);
    ReleaseSRWLockExclusive(&g_status_lock);

    SetWindowTextW(g_hwnd, newTip);
    AddOrUpdateTrayIcon(false);
    if (g_tip_visible) ShowCustomTip();
}

static int FindOrAllocSession(const char *src, const char *cid, bool create) {
    int freeIdx = -1;
    for (int i = 0; i < MAX_SESSIONS; ++i) {
        if (g_sessions[i].active) {
            if (StrEqA(g_sessions[i].src, src) && StrEqA(g_sessions[i].cid, cid)) return i;
        } else if (freeIdx < 0) freeIdx = i;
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
    } else if (StrEqA(msg->event, "PreInvocation") || StrEqA(msg->event, "PreToolUse")) {
        if (!g_busy_start_ms) g_busy_start_ms = now;
        int idx = FindOrAllocSession(src, cid, true);
        if (idx >= 0) {
            g_sessions[idx].kind = StrEqA(msg->event, "PreToolUse") ? SESSION_TYPING : SESSION_THINKING;
            g_sessions[idx].last_seen_ms = now;
        }
    } else if (StrEqA(msg->event, "Stop")) {
        int idx = FindOrAllocSession(src, cid, false);
        if (idx >= 0) g_sessions[idx].active = false;
        bool any = false;
        for (int i = 0; i < MAX_SESSIONS; ++i) if (g_sessions[i].active) { any = true; break; }
        if (!any && g_busy_start_ms > 0) {
            if (g_long_task_sec > 0 && (now - g_busy_start_ms) >= (ULONGLONG)g_long_task_sec * 1000ULL)
                longTaskDone = true;
            g_busy_start_ms = 0;
        }
        if (StrEqA(msg->reason, "NO_TOOL_CALL")) {
            g_happy_until_ms = now + 6000ULL;
            CopyStrSafeA(g_happy_src, MAX_SRC_LEN, src);
        }
    }

    RecomputeState();
    if (longTaskDone && g_visible && g_phys_mode == PHYS_NONE) {
        StartBounce(true);
        SpawnParticleBurst(PT_STAR, 4);
        RenderCurrentFrame();
    }
}

/* ============================================================================
 * Minimal Top-Level JSON Parser & Winsock2 Server Thread
 * ============================================================================ */

static bool ExtractJsonString(const char *json, size_t len, const char *key, char *out, size_t cap) {
    size_t klen = StrLenA(key), i = 0;
    int depth = 0; bool inStr = false, esc = false;
    while (i < len) {
        char c = json[i];
        if (inStr) {
            if (esc) esc = false;
            else if (c == '\\') esc = true;
            else if (c == '"') inStr = false;
            ++i; continue;
        }
        if (c == '{' || c == '[') { depth++; ++i; continue; }
        if (c == '}' || c == ']') { depth--; ++i; continue; }
        if (c == '"' && depth == 1) {
            size_t kstart = ++i;
            while (i < len) {
                char kc = json[i];
                if (esc) esc = false;
                else if (kc == '\\') esc = true;
                else if (kc == '"') break;
                ++i;
            }
            size_t kend = i; if (i < len) ++i;
            while (i < len && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n')) ++i;
            if (i < len && json[i] == ':') {
                ++i;
                while (i < len && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n')) ++i;
                if ((kend - kstart == klen) && MemEq(json + kstart, key, klen) && i < len && json[i] == '"') {
                    ++i; size_t o = 0; bool ves = false;
                    while (i < len) {
                        char vc = json[i++];
                        if (ves) { ves = false; if (o + 1 < cap) out[o++] = (vc == 'n' || vc == 'r' || vc == 't') ? ' ' : vc; }
                        else if (vc == '\\') ves = true;
                        else if (vc == '"') break;
                        else if (o + 1 < cap) out[o++] = vc;
                    }
                    if (cap) out[o] = '\0';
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
    if (ls == INVALID_SOCKET) { WSACleanup(); return 1; }
    int yes = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, (const char *)&yes, sizeof(yes));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons((u_short)g_port);
    if (bind(ls, (struct sockaddr *)&addr, sizeof(addr)) == SOCKET_ERROR || listen(ls, 16) == SOCKET_ERROR) {
        closesocket(ls); WSACleanup(); return 1;
    }
    g_listen_sock = ls;

    char buf[MAX_RX_BUF + 1];
    while (!InterlockedCompareExchange(&g_stop_server, 0, 0)) {
        SOCKET cs = accept(ls, NULL, NULL);
        if (cs == INVALID_SOCKET) {
            if (InterlockedCompareExchange(&g_stop_server, 0, 0)) break;
            Sleep(10); continue;
        }
        DWORD to = 200;
        setsockopt(cs, SOL_SOCKET, SO_RCVTIMEO, (const char *)&to, sizeof(to));
        setsockopt(cs, SOL_SOCKET, SO_SNDTIMEO, (const char *)&to, sizeof(to));
        int total = 0;
        while (total < MAX_RX_BUF) {
            int n = recv(cs, buf + total, MAX_RX_BUF - total, 0);
            if (n <= 0) break;
            total += n; buf[total] = '\0';
            if (MemChrA(buf, '\n', (size_t)total)) {
                if (StrStartsWithA(buf, "POST ")) {
                    const char *sep = StrStrA(buf, "\r\n\r\n");
                    if (sep && MemChrA(sep + 4, '}', StrLenA(sep + 4))) break;
                } else break;
            }
        }
        if (total > 0) {
            buf[total] = '\0';
            if (StrStartsWithA(buf, "GET /status")) {
                char jc[384], resp[576];
                AcquireSRWLockShared(&g_status_lock);
                CopyStrSafeA(jc, sizeof(jc), g_status_json);
                ReleaseSRWLockShared(&g_status_lock);
                size_t p = 0;
                p = AppendStrA(resp, sizeof(resp), p, "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: ");
                p = AppendUintA(resp, sizeof(resp), p, (unsigned int)StrLenA(jc));
                p = AppendStrA(resp, sizeof(resp), p, "\r\nConnection: close\r\n\r\n");
                p = AppendStrA(resp, sizeof(resp), p, jc);
                send(cs, resp, (int)p, 0);
                closesocket(cs);
                continue;
            }
            const char *json = buf;
            if (StrStartsWithA(buf, "POST ") || StrStartsWithA(buf, "GET ")) {
                const char *sep = StrStrA(buf, "\r\n\r\n");
                json = sep ? (sep + 4) : buf;
                static const char ok[] = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 2\r\nConnection: close\r\n\r\n{}";
                send(cs, ok, (int)(sizeof(ok) - 1), 0);
            }
            size_t jlen = StrLenA(json);
            HookEventMsg *msg = (HookEventMsg *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(HookEventMsg));
            if (msg) {
                if (!ExtractJsonString(json, jlen, "event", msg->event, MAX_EVENT_LEN))
                    ExtractJsonString(json, jlen, "hookEventName", msg->event, MAX_EVENT_LEN);
                if (!ExtractJsonString(json, jlen, "cid", msg->cid, MAX_CID_LEN))
                    ExtractJsonString(json, jlen, "conversationId", msg->cid, MAX_CID_LEN);
                if (!ExtractJsonString(json, jlen, "reason", msg->reason, MAX_REASON_LEN))
                    ExtractJsonString(json, jlen, "terminationReason", msg->reason, MAX_REASON_LEN);
                ExtractJsonString(json, jlen, "src", msg->src, MAX_SRC_LEN);
                if (!msg->event[0] || !PostMessageW(g_hwnd, WM_APP_HOOK_EVENT, 0, (LPARAM)msg))
                    HeapFree(GetProcessHeap(), 0, msg);
            }
        }
        closesocket(cs);
    }
    closesocket(ls); g_listen_sock = INVALID_SOCKET; WSACleanup();
    return 0;
}

/* ============================================================================
 * Custom Rounded 2-Level Context Menu
 * ============================================================================ */

static bool ScaleEq(float a, float b) { float d = a - b; return (d < 0.0f ? -d : d) < 0.02f; }

static void AddMenuItem(MenuState *ms, UINT id, const wchar_t *label, unsigned int flags, bool checked) {
    if (ms->count >= MAX_MENU_ITEMS) return;
    MenuItem *it = &ms->items[ms->count++];
    it->id = id; it->label = label; it->flags = flags; it->checked = checked;
}

static void LayoutMenu(MenuState *ms, HWND hwnd) {
    UINT dpi = ms->dpi;
    int pad = DpiPx(dpi, 6), rowH = DpiPx(dpi, 30), hdrH = DpiPx(dpi, 32), sepH = DpiPx(dpi, 9);
    int minW = DpiPx(dpi, ms->is_sub ? 148 : 196);
    HDC hdc = GetDC(hwnd);
    HFONT fNorm = CreateUiFont(dpi, false), fBold = CreateUiFont(dpi, true);
    int maxW = 0;
    for (int i = 0; i < ms->count; ++i) {
        MenuItem *it = &ms->items[i];
        if (!it->label) continue;
        HGDIOBJ of = SelectObject(hdc, (it->flags & MIF_HEADER) ? fBold : fNorm);
        SIZE sz = { 0, 0 };
        GetTextExtentPoint32W(hdc, it->label, lstrlenW(it->label), &sz);
        SelectObject(hdc, of);
        if (sz.cx > maxW) maxW = sz.cx;
    }
    if (fNorm) DeleteObject(fNorm);
    if (fBold) DeleteObject(fBold);
    ReleaseDC(hwnd, hdc);

    int w = maxW + DpiPx(dpi, 56); if (w < minW) w = minW;
    int y = pad;
    for (int i = 0; i < ms->count; ++i) {
        MenuItem *it = &ms->items[i];
        int h = (it->flags & MIF_SEP) ? sepH : ((it->flags & MIF_HEADER) ? hdrH : rowH);
        it->rc.left = pad; it->rc.top = y; it->rc.right = w - pad; it->rc.bottom = y + h;
        y += h;
    }
    ms->win_w = w; ms->win_h = y + pad;
}

static void CloseCustomMenu(void) {
    if (g_submenu_hwnd && g_submenu_open) { ShowWindow(g_submenu_hwnd, SW_HIDE); g_submenu_open = false; }
    if (g_menu_hwnd && g_menu_open) { ShowWindow(g_menu_hwnd, SW_HIDE); g_menu_open = false; }
    g_menu_root.open_sub_id = 0; g_menu_root.hover_idx = -1; g_menu_sub.hover_idx = -1;
}

static void OpenSubmenu(int parentIdx) {
    if (!g_submenu_hwnd || parentIdx < 0 || parentIdx >= g_menu_root.count) return;
    MenuItem *pit = &g_menu_root.items[parentIdx];
    UINT subId = pit->id;
    if (g_submenu_open && g_menu_root.open_sub_id == subId) return;

    memset(&g_menu_sub, 0, sizeof(g_menu_sub));
    g_menu_sub.is_sub = true; g_menu_sub.hover_idx = -1;
    g_menu_sub.dpi = g_menu_root.dpi; g_menu_sub.dark = g_menu_root.dark;

    if (subId == IDM_SUB_APPEARANCE) {
        AddMenuItem(&g_menu_sub, IDM_TOGGLE_FLIP,         L"水平翻转",     MIF_CHECK, g_flip_x);
        AddMenuItem(&g_menu_sub, 0,                       NULL,            MIF_SEP,   false);
        AddMenuItem(&g_menu_sub, IDM_SCALE_075,           L"缩放 0.75×",   MIF_RADIO, ScaleEq(g_scale, 0.75f));
        AddMenuItem(&g_menu_sub, IDM_SCALE_100,           L"缩放 1.0×",    MIF_RADIO, ScaleEq(g_scale, 1.00f));
        AddMenuItem(&g_menu_sub, IDM_SCALE_125,           L"缩放 1.25×",   MIF_RADIO, ScaleEq(g_scale, 1.25f));
        AddMenuItem(&g_menu_sub, IDM_SCALE_150,           L"缩放 1.5×",    MIF_RADIO, ScaleEq(g_scale, 1.50f));
        AddMenuItem(&g_menu_sub, IDM_SCALE_200,           L"缩放 2.0×",    MIF_RADIO, ScaleEq(g_scale, 2.00f));
        AddMenuItem(&g_menu_sub, 0,                       NULL,            MIF_SEP,   false);
        AddMenuItem(&g_menu_sub, IDM_THEME_LIGHT,         L"浅色主题",     MIF_RADIO, g_theme_mode == THEME_LIGHT);
        AddMenuItem(&g_menu_sub, IDM_THEME_DARK,          L"深色主题",     MIF_RADIO, g_theme_mode == THEME_DARK);
        AddMenuItem(&g_menu_sub, IDM_THEME_AUTO,          L"跟随系统",     MIF_RADIO, g_theme_mode == THEME_AUTO);
    } else if (subId == IDM_SUB_PHYSICS) {
        AddMenuItem(&g_menu_sub, IDM_TOGGLE_TOPMOST,      L"始终置顶",     MIF_CHECK, g_topmost);
        AddMenuItem(&g_menu_sub, IDM_TOGGLE_CLICKTHROUGH, L"鼠标穿透",     MIF_CHECK, g_clickthrough);
        AddMenuItem(&g_menu_sub, IDM_TOGGLE_GRAVITY,      L"重力落回底边", MIF_CHECK, g_gravity_drop);
    } else if (subId == IDM_SUB_PREVIEW) {
        AddMenuItem(&g_menu_sub, IDM_PREVIEW_AUTO,     L"恢复自动", MIF_RADIO, g_preview_state < 0);
        AddMenuItem(&g_menu_sub, 0,                    NULL,        MIF_SEP,   false);
        AddMenuItem(&g_menu_sub, IDM_PREVIEW_IDLE,     L"发呆",     MIF_RADIO, g_preview_state == PET_STATE_IDLE);
        AddMenuItem(&g_menu_sub, IDM_PREVIEW_THINKING, L"思考",     MIF_RADIO, g_preview_state == PET_STATE_THINKING);
        AddMenuItem(&g_menu_sub, IDM_PREVIEW_TYPING,   L"打字",     MIF_RADIO, g_preview_state == PET_STATE_TYPING);
        AddMenuItem(&g_menu_sub, IDM_PREVIEW_HAPPY,    L"开心",     MIF_RADIO, g_preview_state == PET_STATE_HAPPY);
        AddMenuItem(&g_menu_sub, IDM_PREVIEW_SLEEPING, L"睡觉",     MIF_RADIO, g_preview_state == PET_STATE_SLEEPING);
        AddMenuItem(&g_menu_sub, IDM_PREVIEW_PICKED,   L"拎起",     MIF_RADIO, g_preview_state == PET_STATE_PICKED);
        AddMenuItem(&g_menu_sub, IDM_PREVIEW_FALLING,  L"下落",     MIF_RADIO, g_preview_state == PET_STATE_FALLING);
    } else return;

    LayoutMenu(&g_menu_sub, g_submenu_hwnd);
    RECT prc; GetWindowRect(g_menu_hwnd, &prc);
    int gap = DpiPx(g_menu_sub.dpi, 4);
    int sx = prc.right + gap, sy = prc.top + pit->rc.top - DpiPx(g_menu_sub.dpi, 6);
    MONITORINFO mi = { sizeof(mi) };
    if (GetMonitorInfoW(MonitorFromRect(&prc, MONITOR_DEFAULTTONEAREST), &mi)) {
        if (sx + g_menu_sub.win_w > mi.rcWork.right - 4)  sx = prc.left - g_menu_sub.win_w - gap;
        if (sx < mi.rcWork.left + 4)                      sx = mi.rcWork.left + 4;
        if (sy + g_menu_sub.win_h > mi.rcWork.bottom - 4) sy = mi.rcWork.bottom - g_menu_sub.win_h - 4;
        if (sy < mi.rcWork.top + 4)                       sy = mi.rcWork.top + 4;
    }

    const ThemeColors *tc = &g_themes[g_menu_sub.dark ? 1 : 0];
    g_menu_sub.use_dwm = ApplyRoundedStyle(g_submenu_hwnd, tc->border,
                                           g_menu_sub.win_w, g_menu_sub.win_h, DpiPx(g_menu_sub.dpi, 10));
    SetWindowPos(g_submenu_hwnd, HWND_TOPMOST, sx, sy, g_menu_sub.win_w, g_menu_sub.win_h,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    ShowWindow(g_submenu_hwnd, SW_SHOWNOACTIVATE);
    InvalidateRect(g_submenu_hwnd, NULL, TRUE);
    UpdateWindow(g_submenu_hwnd);
    g_menu_root.open_sub_id = subId;
    g_submenu_open = true;
}

static void ExecuteMenuCommand(UINT cmd) {
    switch (cmd) {
        case IDM_TOGGLE_VISIBLE:      if (g_visible) HideToTray(); else ShowFromTray(); RecomputeState(); break;
        case IDM_TOGGLE_TOPMOST:      g_topmost = !g_topmost; ApplyWindowExStyles(); SaveConfig(); break;
        case IDM_TOGGLE_CLICKTHROUGH: g_clickthrough = !g_clickthrough; ApplyWindowExStyles(); SaveConfig(); break;
        case IDM_TOGGLE_FLIP:         g_flip_x = !g_flip_x; SaveConfig(); if (g_visible) RenderCurrentFrame(); RecomputeState(); break;
        case IDM_TOGGLE_GRAVITY:
            g_gravity_drop = !g_gravity_drop; SaveConfig();
            if (g_gravity_drop && g_visible && g_phys_mode == PHYS_NONE) {
                RECT rc = { g_win_x, g_win_y, g_win_x + g_buf_w, g_win_y + g_buf_h };
                MONITORINFO mi = { sizeof(mi) };
                if (GetMonitorInfoW(MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST), &mi)) {
                    int gy = mi.rcWork.bottom - g_buf_h;
                    if (g_win_y < gy - 4) {
                        g_phys_mode = PHYS_FALLING; g_fall_x = (float)g_win_x; g_fall_y = (float)g_win_y;
                        g_fall_vx = 0.0f; g_fall_vy = 0.0f; g_fall_ground_y = gy;
                        g_fall_last_ms = GetTickCount64(); g_cur_state = PET_STATE_FALLING; g_frame_idx = 0;
                        RecomputeState(); RenderCurrentFrame(); ScheduleAnimTimer();
                        SetTimer(g_hwnd, TIMER_PHYSICS, 16, NULL);
                    }
                }
            }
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
        case IDM_THEME_LIGHT:      g_theme_mode = THEME_LIGHT; SaveConfig(); RecomputeState(); break;
        case IDM_THEME_DARK:       g_theme_mode = THEME_DARK;  SaveConfig(); RecomputeState(); break;
        case IDM_THEME_AUTO:       g_theme_mode = THEME_AUTO;  SaveConfig(); RecomputeState(); break;
        case IDM_EXIT:             DestroyWindow(g_hwnd); break;
    }
}

static void ShowCustomMenu(void) {
    HideCustomTip(); CloseCustomMenu();
    if (!g_menu_hwnd) return;
    AcquireSRWLockShared(&g_status_lock);
    lstrcpynW(g_menu_hdr, g_status_tip, 96);
    ReleaseSRWLockShared(&g_status_lock);

    memset(&g_menu_root, 0, sizeof(g_menu_root));
    g_menu_root.hover_idx = -1; g_menu_root.dpi = g_dpi; g_menu_root.dark = IsDarkThemeActive();

    AddMenuItem(&g_menu_root, IDM_HEADER,         g_menu_hdr,                             MIF_HEADER,  false);
    AddMenuItem(&g_menu_root, 0,                  NULL,                                   MIF_SEP,     false);
    AddMenuItem(&g_menu_root, IDM_TOGGLE_VISIBLE, g_visible ? L"隐藏到托盘" : L"显示桌宠", 0,           false);
    AddMenuItem(&g_menu_root, 0,                  NULL,                                   MIF_SEP,     false);
    AddMenuItem(&g_menu_root, IDM_SUB_APPEARANCE, L"外观",                                 MIF_SUBMENU, false);
    AddMenuItem(&g_menu_root, IDM_SUB_PHYSICS,    L"物理与窗口",                           MIF_SUBMENU, false);
    AddMenuItem(&g_menu_root, IDM_SUB_PREVIEW,    L"状态预览",                             MIF_SUBMENU, false);
    AddMenuItem(&g_menu_root, 0,                  NULL,                                   MIF_SEP,     false);
    AddMenuItem(&g_menu_root, IDM_TOGGLE_AUTORUN, L"开机自启",                             MIF_CHECK,   IsAutorunEnabled());
    AddMenuItem(&g_menu_root, IDM_EXIT,           L"退出",                                 MIF_DANGER,  false);

    LayoutMenu(&g_menu_root, g_menu_hwnd);
    POINT pt; GetCursorPos(&pt);
    int mx = pt.x, my = pt.y;
    RECT pr = { pt.x, pt.y, pt.x + 1, pt.y + 1 };
    MONITORINFO mi = { sizeof(mi) };
    if (GetMonitorInfoW(MonitorFromRect(&pr, MONITOR_DEFAULTTONEAREST), &mi)) {
        if (mx + g_menu_root.win_w > mi.rcWork.right - 4)  mx = pt.x - g_menu_root.win_w;
        if (my + g_menu_root.win_h > mi.rcWork.bottom - 4) my = pt.y - g_menu_root.win_h;
        if (mx < mi.rcWork.left + 4)                       mx = mi.rcWork.left + 4;
        if (my < mi.rcWork.top + 4)                        my = mi.rcWork.top + 4;
    }

    const ThemeColors *tc = &g_themes[g_menu_root.dark ? 1 : 0];
    g_menu_root.use_dwm = ApplyRoundedStyle(g_menu_hwnd, tc->border,
                                            g_menu_root.win_w, g_menu_root.win_h, DpiPx(g_menu_root.dpi, 10));
    SetWindowPos(g_menu_hwnd, HWND_TOPMOST, mx, my, g_menu_root.win_w, g_menu_root.win_h, SWP_SHOWWINDOW);
    SetForegroundWindow(g_menu_hwnd);
    InvalidateRect(g_menu_hwnd, NULL, TRUE);
    g_menu_open = true;
}

static LRESULT CALLBACK MenuWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    bool isSub = (hwnd == g_submenu_hwnd);
    MenuState *ms = isSub ? &g_menu_sub : &g_menu_root;

    switch (msg) {
        case WM_MOUSEACTIVATE:
            return isSub ? MA_NOACTIVATE : MA_ACTIVATE;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc; GetClientRect(hwnd, &rc);
            UINT dpi = ms->dpi;
            const ThemeColors *tc = &g_themes[ms->dark ? 1 : 0];
            FillSolidRectDC(hdc, &rc, tc->bg);
            if (!ms->use_dwm) DrawCardBorder(hdc, &rc, dpi, tc->border);

            HFONT fNorm = CreateUiFont(dpi, false), fBold = CreateUiFont(dpi, true);
            SetBkMode(hdc, TRANSPARENT);
            int hlR = DpiPx(dpi, 10);

            for (int i = 0; i < ms->count; ++i) {
                MenuItem *it = &ms->items[i];
                if (it->flags & MIF_SEP) {
                    int sy = (it->rc.top + it->rc.bottom) / 2;
                    HGDIOBJ op = SelectObject(hdc, GetStockObject(DC_PEN));
                    SetDCPenColor(hdc, tc->divider);
                    MoveToEx(hdc, it->rc.left + DpiPx(dpi, 8), sy, NULL);
                    LineTo(hdc, it->rc.right - DpiPx(dpi, 8), sy);
                    SelectObject(hdc, op);
                    continue;
                }
                bool hot = (i == ms->hover_idx) || (!isSub && (it->flags & MIF_SUBMENU) && it->id == ms->open_sub_id && g_submenu_open);
                if (hot && !(it->flags & MIF_HEADER)) {
                    COLORREF hc = (it->flags & MIF_DANGER) ? tc->danger_bg : tc->hover;
                    HGDIOBJ ob = SelectObject(hdc, GetStockObject(DC_BRUSH));
                    HGDIOBJ op = SelectObject(hdc, GetStockObject(DC_PEN));
                    SetDCBrushColor(hdc, hc); SetDCPenColor(hdc, hc);
                    RoundRect(hdc, it->rc.left, it->rc.top + 1, it->rc.right, it->rc.bottom - 1, hlR, hlR);
                    SelectObject(hdc, op); SelectObject(hdc, ob);
                }

                int cy = (it->rc.top + it->rc.bottom) / 2;
                int txL = it->rc.left + DpiPx(dpi, 12);
                if (it->flags & MIF_HEADER) {
                    DrawDot(hdc, txL + DpiPx(dpi, 4), cy, DpiPx(dpi, 4), g_state_dots[g_cur_state]);
                    txL += DpiPx(dpi, 16);
                    HGDIOBJ of = SelectObject(hdc, fBold);
                    SetTextColor(hdc, tc->muted);
                    RECT tr = { txL, it->rc.top, it->rc.right - DpiPx(dpi, 10), it->rc.bottom };
                    DrawTextW(hdc, it->label, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
                    SelectObject(hdc, of);
                    continue;
                }

                HGDIOBJ of = SelectObject(hdc, fNorm);
                SetTextColor(hdc, (hot && (it->flags & MIF_DANGER)) ? tc->danger_text : tc->text);
                RECT tr = { txL, it->rc.top, it->rc.right - DpiPx(dpi, 26), it->rc.bottom };
                DrawTextW(hdc, it->label, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

                if (it->flags & MIF_SUBMENU) {
                    SetTextColor(hdc, tc->muted);
                    RECT ar = { it->rc.right - DpiPx(dpi, 20), it->rc.top, it->rc.right - DpiPx(dpi, 8), it->rc.bottom };
                    DrawTextW(hdc, L"›", -1, &ar, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                } else if ((it->flags & MIF_CHECK) && it->checked) {
                    SetTextColor(hdc, tc->accent);
                    RECT cr = { it->rc.right - DpiPx(dpi, 22), it->rc.top, it->rc.right - DpiPx(dpi, 8), it->rc.bottom };
                    DrawTextW(hdc, L"✓", -1, &cr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                } else if ((it->flags & MIF_RADIO) && it->checked) {
                    DrawDot(hdc, it->rc.right - DpiPx(dpi, 15), cy, DpiPx(dpi, 3), tc->accent);
                }
                SelectObject(hdc, of);
            }
            if (fNorm) DeleteObject(fNorm);
            if (fBold) DeleteObject(fBold);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_MOUSEMOVE: {
            POINT pt = { (int)(short)LOWORD(lParam), (int)(short)HIWORD(lParam) };
            int hit = -1;
            for (int i = 0; i < ms->count; ++i) {
                MenuItem *it = &ms->items[i];
                if (!(it->flags & (MIF_SEP | MIF_HEADER)) && PtInRect(&it->rc, pt)) { hit = i; break; }
            }
            if (hit != ms->hover_idx) {
                ms->hover_idx = hit;
                InvalidateRect(hwnd, NULL, FALSE);
                if (!isSub) {
                    if (hit >= 0 && (ms->items[hit].flags & MIF_SUBMENU)) OpenSubmenu(hit);
                    else if (hit >= 0 && g_submenu_open) {
                        ShowWindow(g_submenu_hwnd, SW_HIDE); g_submenu_open = false; g_menu_root.open_sub_id = 0;
                    }
                }
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            POINT pt = { (int)(short)LOWORD(lParam), (int)(short)HIWORD(lParam) };
            for (int i = 0; i < ms->count; ++i) {
                MenuItem *it = &ms->items[i];
                if (!(it->flags & (MIF_SEP | MIF_HEADER | MIF_SUBMENU)) && PtInRect(&it->rc, pt)) {
                    UINT cmd = it->id; CloseCustomMenu(); ExecuteMenuCommand(cmd); return 0;
                }
            }
            return 0;
        }

        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) { CloseCustomMenu(); return 0; }
            break;

        case WM_ACTIVATE:
            if (!isSub && LOWORD(wParam) == WA_INACTIVE && (HWND)lParam != g_submenu_hwnd) CloseCustomMenu();
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

/* ============================================================================
 * Physics & Main Window Procedure
 * ============================================================================ */

static void GetScruffOffsetPx(int *ox, int *oy) {
    float rs = g_scale * ((float)g_dpi / 96.0f);
    *ox = (int)((PET_SCRUFF_STAGE_X + STAGE_PAD_LEFT) * rs + 0.5f);
    *oy = (int)((PET_SCRUFF_STAGE_Y + STAGE_PAD_TOP) * rs + 0.5f);
}

static void UpdatePickedPositionFromCursor(void) {
    POINT pt; GetCursorPos(&pt);
    ULONGLONG now = GetTickCount64();
    int slot = g_vel_idx;
    if (g_vel_cnt > 0) {
        int last = (g_vel_idx + VEL_HIST_N - 1) % VEL_HIST_N;
        if (now - g_vel_hist[last].t_ms < 8ULL) slot = last;
    }
    g_vel_hist[slot].pt = pt; g_vel_hist[slot].t_ms = now;
    if (slot == g_vel_idx) {
        g_vel_idx = (g_vel_idx + 1) % VEL_HIST_N;
        if (g_vel_cnt < VEL_HIST_N) g_vel_cnt++;
    }

    int dxC = pt.x - g_drag_start_cursor.x, dyC = pt.y - g_drag_start_cursor.y;
    int sx = 0, sy = 0; GetScruffOffsetPx(&sx, &sy);
    int tx = pt.x - sx, ty = pt.y - sy;

    int adx = dxC < 0 ? -dxC : dxC;
    if (g_in_place_locked && (adx > DpiPx(g_dpi, 30) || dyC > DpiPx(g_dpi, 24))) g_in_place_locked = false;
    if (g_in_place_locked && ty > g_grab_orig_y) ty = g_grab_orig_y;

    float remain = 0.0f;
    if (g_grab_gliding) {
        ULONGLONG el = now - g_grab_start_ms;
        if (el >= GRAB_GLIDE_DURATION_MS) { g_grab_gliding = false; KillTimer(g_hwnd, TIMER_PHYSICS); }
        else { float inv = 1.0f - (float)el / (float)GRAB_GLIDE_DURATION_MS; remain = inv * inv * inv; }
    }

    g_win_x = tx + (int)((float)g_grab_off_x * remain);
    g_win_y = ty + (int)((float)g_grab_off_y * remain);
    if (g_in_place_locked && g_win_y > g_grab_orig_y) g_win_y = g_grab_orig_y;
    ClampToMonitor(&g_win_x, &g_win_y, g_buf_w, g_buf_h);
    SetWindowPos(g_hwnd, NULL, g_win_x, g_win_y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    UpdateDropShadow();
}

static void ComputeReleaseVelocity(float *outVx, float *outVy) {
    *outVx = 0.0f; *outVy = 0.0f;
    if (g_vel_cnt < 2) return;
    int ni = (g_vel_idx + VEL_HIST_N - 1) % VEL_HIST_N;
    VelSample newest = g_vel_hist[ni], older = newest;
    if (GetTickCount64() - newest.t_ms > 120ULL) return;
    bool found = false;
    for (int i = 1; i < g_vel_cnt; ++i) {
        VelSample s = g_vel_hist[(ni + VEL_HIST_N - i) % VEL_HIST_N];
        ULONGLONG dtMs = newest.t_ms - s.t_ms;
        if (dtMs <= 140ULL && dtMs >= 8ULL) { older = s; found = true; }
    }
    if (!found) return;
    float dt = (float)(newest.t_ms - older.t_ms) * 0.001f;
    *outVx = (float)(newest.pt.x - older.pt.x) / dt;
    *outVy = (float)(newest.pt.y - older.pt.y) / dt;
}

static void EnterLandingState(void) {
    HideDropShadow();
    SetWindowPos(g_hwnd, NULL, g_win_x, g_win_y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    g_phys_mode = PHYS_LANDING; g_cur_state = PET_STATE_FALLING;
    g_frame_idx = (uint16_t)PET_FALL_AIR_FRAMES;
    if (g_frame_idx >= g_pet_frame_counts[PET_STATE_FALLING]) g_frame_idx = 0;
    StartBounce(true); RecomputeState(); RenderCurrentFrame(); ScheduleAnimTimer(); SaveConfig();
}

static void StartFallOrSlide(PhysMode mode, float vx, float vy, int groundY) {
    g_phys_mode = mode; g_fall_x = (float)g_win_x; g_fall_y = (float)g_win_y;
    g_fall_vx = vx; g_fall_vy = vy; g_fall_ground_y = groundY;
    g_fall_last_ms = GetTickCount64(); g_cur_state = PET_STATE_FALLING; g_frame_idx = 0;
    if (mode == PHYS_SLIDING) HideDropShadow();
    RecomputeState(); RenderCurrentFrame();
    if (mode == PHYS_FALLING) UpdateDropShadow();
    ScheduleAnimTimer(); SetTimer(g_hwnd, TIMER_PHYSICS, 16, NULL);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == g_msgTaskbarCreated && g_msgTaskbarCreated) { AddOrUpdateTrayIcon(true); return 0; }

    switch (msg) {
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;

        case WM_LBUTTONDOWN:
            HideCustomTip(); CloseCustomMenu();
            g_mouse_down = true; g_dragging = false; g_grab_gliding = false;
            GetCursorPos(&g_drag_start_cursor);
            g_grab_orig_x = g_win_x; g_grab_orig_y = g_win_y;
            g_in_place_locked = !g_gravity_drop;
            g_vel_hist[0].pt = g_drag_start_cursor;
            g_vel_hist[0].t_ms = GetTickCount64();
            g_vel_idx = 1; g_vel_cnt = 1;
            SetCapture(hwnd);
            return 0;

        case WM_MOUSEMOVE:
            if (g_mouse_down) {
                POINT pt; GetCursorPos(&pt);
                int dx = pt.x - g_drag_start_cursor.x, dy = pt.y - g_drag_start_cursor.y;
                if (!g_dragging && dx * dx + dy * dy >= 25) {
                    g_dragging = true; g_tracking_mouse = false;
                    g_bouncing = false; g_landing_bounce = false;
                    KillTimer(hwnd, TIMER_BOUNCE); KillTimer(hwnd, TIMER_PHYSICS);
                    g_phys_mode = PHYS_PICKED;
                    int sx = 0, sy = 0; GetScruffOffsetPx(&sx, &sy);
                    g_grab_off_x = g_win_x - (pt.x - sx); g_grab_off_y = g_win_y - (pt.y - sy);
                    g_grab_start_ms = GetTickCount64(); g_grab_gliding = true;
                    RecomputeState(); UpdatePickedPositionFromCursor();
                    SetTimer(hwnd, TIMER_PHYSICS, 16, NULL);
                } else if (g_dragging) UpdatePickedPositionFromCursor();
            } else {
                if (!g_tracking_mouse) {
                    TRACKMOUSEEVENT tme = { sizeof(tme), TME_HOVER | TME_LEAVE, hwnd, 250 };
                    if (TrackMouseEvent(&tme)) g_tracking_mouse = true;
                }
                if (g_visible && g_phys_mode == PHYS_NONE && g_cur_state != PET_STATE_SLEEPING) {
                    int lx = (int)(short)LOWORD(lParam), ly = (int)(short)HIWORD(lParam);
                    if (ly <= (g_buf_h * 5) / 6) {
                        ULONGLONG now = GetTickCount64();
                        if (!g_pet_last_ms || now - g_pet_last_ms > 550ULL) {
                            g_pet_reversals = 0; g_pet_dir = 0; g_pet_accum_dx = 0;
                            g_pet_last_x = lx; g_pet_last_ms = now;
                        } else {
                            g_pet_accum_dx += (lx - g_pet_last_x);
                            g_pet_last_x = lx; g_pet_last_ms = now;
                            int th = DpiPx(g_dpi, 10); if (th < 6) th = 6;
                            if (g_pet_accum_dx >= th || g_pet_accum_dx <= -th) {
                                int dir = g_pet_accum_dx > 0 ? 1 : -1;
                                if (g_pet_dir && dir != g_pet_dir) g_pet_reversals++;
                                g_pet_dir = dir; g_pet_accum_dx = 0;
                            }
                            if (g_pet_reversals >= 3 && now >= g_pet_cooldown_until_ms) {
                                g_pet_reversals = 0; g_pet_dir = 0; g_pet_accum_dx = 0;
                                g_pet_cooldown_until_ms = now + 2200ULL;
                                g_last_activity_ms = now;
                                if (g_preview_state < 0) {
                                    if (now >= g_happy_until_ms) g_happy_src[0] = '\0';
                                    if (g_happy_until_ms < now + 3000ULL) g_happy_until_ms = now + 3000ULL;
                                }
                                RecomputeState(); SpawnParticleBurst(PT_HEART, 3); StartBounce(false);
                            }
                        }
                    }
                }
            }
            return 0;

        case WM_LBUTTONUP:
            if (g_mouse_down) {
                g_mouse_down = false; ReleaseCapture();
                if (g_dragging) {
                    g_dragging = false; g_grab_gliding = false;
                    KillTimer(hwnd, TIMER_PHYSICS);
                    int tx = g_win_x, ty = g_win_y;
                    ComputeLandingTarget(g_win_x, g_win_y, &tx, &ty);
                    g_win_x = tx;
                    float rvx = 0.0f, rvy = 0.0f, ds = (float)g_dpi / 96.0f;
                    ComputeReleaseVelocity(&rvx, &rvy);

                    if (!g_gravity_drop && !g_in_place_locked && rvx * rvx + rvy * rvy > (220.0f * ds) * (220.0f * ds)) {
                        rvx *= 0.90f; rvy *= 0.90f;
                        float ms = 1500.0f * ds;
                        if (rvx > ms) rvx = ms; else if (rvx < -ms) rvx = -ms;
                        if (rvy > ms) rvy = ms; else if (rvy < -ms) rvy = -ms;
                        StartFallOrSlide(PHYS_SLIDING, rvx, rvy, ty);
                    } else if (g_gravity_drop) {
                        bool tossed = (rvx > 120.0f * ds || rvx < -120.0f * ds || rvy < -150.0f * ds);
                        float mvx = 1700.0f * ds;
                        if (rvx > mvx) rvx = mvx; else if (rvx < -mvx) rvx = -mvx;
                        if (rvy < -1250.0f * ds) rvy = -1250.0f * ds;
                        if (rvy > 700.0f * ds) rvy = 700.0f * ds;
                        if (g_win_y < ty - 2 || tossed) StartFallOrSlide(PHYS_FALLING, tossed ? rvx : 0.0f, tossed ? rvy : 0.0f, ty);
                        else EnterLandingState();
                    } else if (g_win_y < ty - 2) {
                        StartFallOrSlide(PHYS_FALLING, 0.0f, 0.0f, ty);
                    } else EnterLandingState();
                } else if (g_cur_state == PET_STATE_SLEEPING && g_phys_mode == PHYS_NONE) {
                    ULONGLONG now = GetTickCount64();
                    if (g_wake_clicks_needed < WAKE_CLICKS_MIN || g_wake_clicks_needed > WAKE_CLICKS_MAX)
                        g_wake_clicks_needed = RollWakeClicks();
                    if (g_wake_click_count > 0 && now - g_wake_last_click_ms > WAKE_CLICK_WINDOW_MS)
                        g_wake_click_count = 0;
                    g_wake_last_click_ms = now;
                    if (++g_wake_click_count >= g_wake_clicks_needed) {
                        g_wake_click_count = 0; g_wake_clicks_needed = 0;
                        g_last_activity_ms = now;
                        if (g_preview_state == PET_STATE_SLEEPING) g_preview_state = -1;
                        RecomputeState(); StartBounce(true); SpawnParticleBurst(PT_STAR, 3); RenderCurrentFrame();
                    } else StartBounce(false);
                } else StartBounce(false);
            }
            return 0;

        case WM_RBUTTONUP: ShowCustomMenu(); return 0;

        case WM_MOUSEHOVER: if (!g_dragging && !g_menu_open) ShowCustomTip(); return 0;

        case WM_MOUSELEAVE: g_tracking_mouse = false; HideCustomTip(); return 0;

        case WM_TIMER:
            if (wParam == TIMER_ANIM) {
                KillTimer(hwnd, TIMER_ANIM);
                if (!g_visible) return 0;
                if (g_phys_mode == PHYS_FALLING || g_phys_mode == PHYS_SLIDING) {
                    uint16_t airN = (uint16_t)PET_FALL_AIR_FRAMES;
                    if (airN > g_pet_frame_counts[PET_STATE_FALLING]) airN = g_pet_frame_counts[PET_STATE_FALLING];
                    g_frame_idx = (uint16_t)((g_frame_idx + 1) % airN);
                } else if (g_phys_mode == PHYS_LANDING) {
                    if (++g_frame_idx >= g_pet_frame_counts[PET_STATE_FALLING]) {
                        g_phys_mode = PHYS_NONE; RecomputeState();
                    }
                } else {
                    g_frame_idx = (uint16_t)((g_frame_idx + 1) % g_pet_frame_counts[g_cur_state]);
                    if (g_cur_state == PET_STATE_SLEEPING && g_phys_mode == PHYS_NONE) {
                        ULONGLONG now = GetTickCount64();
                        if (now - g_last_zzz_ms >= 1500ULL) {
                            SpawnParticle((g_zzz_toggle++ & 1u) ? PT_ZZZ_L : PT_ZZZ_S,
                                          (float)CANVAS_ANCHOR_X + (g_flip_x ? -18.0f : 18.0f),
                                          72.0f, g_flip_x ? -9.0f : 9.0f, -20.0f, 1650u);
                            g_last_zzz_ms = now;
                        }
                    }
                }
                RenderCurrentFrame(); ScheduleAnimTimer();
            } else if (wParam == TIMER_PHYSICS) {
                if (g_visible && g_phys_mode == PHYS_PICKED && g_grab_gliding) {
                    UpdatePickedPositionFromCursor();
                } else if (g_visible && (g_phys_mode == PHYS_FALLING || g_phys_mode == PHYS_SLIDING)) {
                    ULONGLONG now = GetTickCount64();
                    float dt = (float)(now - g_fall_last_ms) * 0.001f;
                    g_fall_last_ms = now;
                    if (dt < 0.004f) dt = 0.004f; else if (dt > 0.050f) dt = 0.050f;
                    float ds = (float)g_dpi / 96.0f;
                    bool isFall = (g_phys_mode == PHYS_FALLING);
                    float damp = 1.0f - (isFall ? 0.35f : 2.6f) * dt;
                    if (damp < (isFall ? 0.0f : 0.2f)) damp = (isFall ? 0.0f : 0.2f);
                    float rest = isFall ? 0.76f : 0.74f;

                    g_fall_x += g_fall_vx * dt; g_fall_vx *= damp;
                    if (isFall) {
                        g_fall_vy += 2400.0f * ds * dt;
                        if (g_fall_vy > 1800.0f * ds) g_fall_vy = 1800.0f * ds;
                    } else g_fall_vy *= damp;
                    g_fall_y += g_fall_vy * dt;

                    RECT rcMon = { (int)(g_fall_x + 0.5f), (int)(g_fall_y + 0.5f),
                                   (int)(g_fall_x + 0.5f) + g_buf_w, (int)(g_fall_y + 0.5f) + g_buf_h };
                    MONITORINFO mi = { sizeof(mi) };
                    if (GetMonitorInfoW(MonitorFromRect(&rcMon, MONITOR_DEFAULTTONEAREST), &mi)) {
                        const RECT *wa = &mi.rcWork;
                        float maxX = (float)(wa->right - g_buf_w), maxY = (float)(wa->bottom - g_buf_h);
                        if (g_fall_x < (float)wa->left) { g_fall_x = (float)wa->left; if (g_fall_vx < 0) g_fall_vx = -g_fall_vx * rest; }
                        else if (g_fall_x > maxX) { g_fall_x = maxX; if (g_fall_vx > 0) g_fall_vx = -g_fall_vx * rest; }
                        if (g_fall_y < (float)wa->top) { g_fall_y = (float)wa->top; if (g_fall_vy < 0) g_fall_vy = -g_fall_vy * (isFall ? 0.45f : rest); }
                        else if (!isFall && g_fall_y > maxY) { g_fall_y = maxY; if (g_fall_vy > 0) g_fall_vy = -g_fall_vy * rest; }
                        if (isFall && g_gravity_drop) g_fall_ground_y = wa->bottom - g_buf_h;
                    }
                    g_win_x = (int)(g_fall_x + 0.5f);
                    if (isFall) {
                        if (g_fall_y >= (float)g_fall_ground_y && g_fall_vy >= 0.0f) {
                            g_win_y = g_fall_ground_y; KillTimer(hwnd, TIMER_PHYSICS); EnterLandingState();
                        } else {
                            g_win_y = (int)(g_fall_y + 0.5f);
                            SetWindowPos(hwnd, NULL, g_win_x, g_win_y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                            UpdateDropShadow();
                        }
                    } else {
                        g_win_y = (int)(g_fall_y + 0.5f);
                        SetWindowPos(hwnd, NULL, g_win_x, g_win_y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                        float sv = 45.0f * ds;
                        if (g_fall_vx * g_fall_vx + g_fall_vy * g_fall_vy < sv * sv) {
                            KillTimer(hwnd, TIMER_PHYSICS); EnterLandingState();
                        }
                    }
                } else KillTimer(hwnd, TIMER_PHYSICS);
            } else if (wParam == TIMER_PARTICLES) {
                if (!g_visible) ClearParticles();
                else if (!CountActiveParticles(GetTickCount64())) { KillTimer(hwnd, TIMER_PARTICLES); RenderCurrentFrame(); }
                else RenderCurrentFrame();
            } else if (wParam == TIMER_BOUNCE) {
                if (g_visible) RenderCurrentFrame();
                else KillTimer(hwnd, TIMER_BOUNCE);
            } else if (wParam == TIMER_STATE_CHECK) RecomputeState();
            return 0;

        case WM_APP_TRAYICON:
            if (lParam == WM_LBUTTONUP) { if (g_visible) HideToTray(); else ShowFromTray(); RecomputeState(); }
            else if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU) ShowCustomMenu();
            return 0;

        case WM_APP_SHOW: ShowFromTray(); RecomputeState(); return 0;

        case WM_APP_HOOK_EVENT:
            if (lParam) { HandleHookEvent((HookEventMsg *)lParam); HeapFree(GetProcessHeap(), 0, (LPVOID)lParam); }
            return 0;

        case WM_DPICHANGED: {
            UINT nd = HIWORD(wParam);
            if (nd >= 72 && nd <= 480) {
                int fx = g_win_x + g_anchor_px_x, fy = g_win_y + g_anchor_px_y;
                g_dpi = nd; EnsureSurface();
                g_win_x = fx - g_anchor_px_x; g_win_y = fy - g_anchor_px_y;
                ClampToMonitor(&g_win_x, &g_win_y, g_buf_w, g_buf_h);
                if (g_visible) RenderCurrentFrame();
            }
            return 0;
        }

        case WM_DISPLAYCHANGE:
            ClampToMonitor(&g_win_x, &g_win_y, g_buf_w, g_buf_h);
            if (g_visible) RenderCurrentFrame();
            return 0;

        case WM_DESTROY: {
            KillTimer(hwnd, TIMER_ANIM); KillTimer(hwnd, TIMER_BOUNCE);
            KillTimer(hwnd, TIMER_STATE_CHECK); KillTimer(hwnd, TIMER_PHYSICS);
            ClearParticles(); HideCustomTip(); CloseCustomMenu(); HideDropShadow();
            NOTIFYICONDATAW nid; memset(&nid, 0, sizeof(nid));
            nid.cbSize = sizeof(nid); nid.hWnd = g_hwnd; nid.uID = 1;
            Shell_NotifyIconW(NIM_DELETE, &nid);
            SaveConfig();
            PostQuitMessage(0);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

/* ============================================================================
 * Zero-CRT Entry Point
 * ============================================================================ */

void RawEntry(void) {
    HINSTANCE hInst = GetModuleHandleW(NULL);
    EnablePerMonitorDpiV2();
    HANDLE hMutex = CreateMutexW(NULL, TRUE, MUTEX_NAME);
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND ex = FindWindowW(WND_CLASS_NAME, NULL);
        if (ex) PostMessageW(ex, WM_APP_SHOW, 0, 0);
        if (hMutex) CloseHandle(hMutex);
        ExitProcess(0);
    }

    InitPaths(); LoadConfig();
    if (!UnpackAssetBlob()) {
        if (g_asset_blob) HeapFree(GetProcessHeap(), 0, g_asset_blob);
        if (hMutex) CloseHandle(hMutex);
        ExitProcess(1);
    }

    g_appIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE);
    if (!g_appIcon) g_appIcon = LoadIconW(NULL, IDI_APPLICATION);
    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc); wc.hInstance = hInst;
    wc.lpfnWndProc = WndProc; wc.hIcon = g_appIcon; wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = WND_CLASS_NAME;
    if (!RegisterClassExW(&wc)) { HeapFree(GetProcessHeap(), 0, g_asset_blob); if (hMutex) CloseHandle(hMutex); ExitProcess(1); }

    wc.hIcon = NULL; wc.hCursor = NULL; wc.lpfnWndProc = DefWindowProcW; wc.lpszClassName = SHADOW_CLASS_NAME;
    RegisterClassExW(&wc);
    wc.style = CS_DROPSHADOW; wc.lpfnWndProc = TipWndProc; wc.lpszClassName = TIP_CLASS_NAME;
    RegisterClassExW(&wc);
    wc.lpfnWndProc = MenuWndProc; wc.hCursor = LoadCursorW(NULL, IDC_ARROW); wc.lpszClassName = MENU_CLASS_NAME;
    RegisterClassExW(&wc);

    g_dpi = QueryWindowDpi(NULL); EnsureSurface();
    if (!g_has_saved_pos) {
        RECT wa; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
        g_win_x = wa.right - g_buf_w - 24; g_win_y = wa.bottom - g_buf_h - 24;
    }
    ClampToMonitor(&g_win_x, &g_win_y, g_buf_w, g_buf_h);

    DWORD exStyle = WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW |
                    (g_topmost ? WS_EX_TOPMOST : 0) | (g_clickthrough ? WS_EX_TRANSPARENT : 0);
    g_hwnd = CreateWindowExW(exStyle, WND_CLASS_NAME, L"发呆 · 待命", WS_POPUP,
                             g_win_x, g_win_y, g_buf_w, g_buf_h, NULL, NULL, hInst, NULL);
    if (!g_hwnd) {
        FreeDib(&g_mem_dc, &g_dib, &g_old_bmp, &g_dib_bits, &g_buf_w, &g_buf_h);
        HeapFree(GetProcessHeap(), 0, g_asset_blob); if (hMutex) CloseHandle(hMutex); ExitProcess(1);
    }
    UINT wDpi = QueryWindowDpi(g_hwnd);
    if (wDpi != g_dpi) { g_dpi = wDpi; EnsureSurface(); ClampToMonitor(&g_win_x, &g_win_y, g_buf_w, g_buf_h); }

    g_shadow_hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW |
                                    (g_topmost ? WS_EX_TOPMOST : 0),
                                    SHADOW_CLASS_NAME, NULL, WS_POPUP, 0, 0, 64, 16, NULL, NULL, hInst, NULL);
    g_tip_hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT,
                                 TIP_CLASS_NAME, NULL, WS_POPUP, 0, 0, 64, 24, NULL, NULL, hInst, NULL);
    g_menu_hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
                                  MENU_CLASS_NAME, NULL, WS_POPUP, 0, 0, 120, 120, NULL, NULL, hInst, NULL);
    g_submenu_hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                     MENU_CLASS_NAME, NULL, WS_POPUP, 0, 0, 120, 120, NULL, NULL, hInst, NULL);

    g_last_activity_ms = GetTickCount64(); g_state_entered_ms = g_last_activity_ms;
    lstrcpynW(g_status_tip, L"发呆 · 待命", 256);
    AddOrUpdateTrayIcon(true); RecomputeState();
    ShowWindow(g_hwnd, SW_SHOWNOACTIVATE); RenderCurrentFrame(); ScheduleAnimTimer();

    g_server_thread = CreateThread(NULL, 64 * 1024, ServerThreadProc, NULL, 0, NULL);
    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }

    InterlockedExchange(&g_stop_server, 1);
    if (g_listen_sock != INVALID_SOCKET) { closesocket(g_listen_sock); g_listen_sock = INVALID_SOCKET; }
    if (g_server_thread) { WaitForSingleObject(g_server_thread, 500); CloseHandle(g_server_thread); }

    if (g_submenu_hwnd) DestroyWindow(g_submenu_hwnd);
    if (g_menu_hwnd)    DestroyWindow(g_menu_hwnd);
    if (g_tip_hwnd)     DestroyWindow(g_tip_hwnd);
    if (g_shadow_hwnd)  DestroyWindow(g_shadow_hwnd);
    FreeDib(&g_sh_dc, &g_sh_dib, &g_sh_old_bmp, &g_sh_bits, &g_sh_w, &g_sh_h);
    FreeDib(&g_mem_dc, &g_dib, &g_old_bmp, &g_dib_bits, &g_buf_w, &g_buf_h);
    if (g_x_lut) HeapFree(GetProcessHeap(), 0, g_x_lut);
    if (g_asset_blob) HeapFree(GetProcessHeap(), 0, g_asset_blob);
    if (hMutex) CloseHandle(hMutex);
    ExitProcess(0);
}
