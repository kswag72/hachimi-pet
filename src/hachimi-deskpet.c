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

/* Per-cat timers */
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

/* Multi-cat, particles, velocity history & IPC limits */
#define MAX_CATS                8
#define MAX_PARTICLES           10
#define VEL_HIST_N              8
#define MAX_SESSIONS            64
#define MAX_SRC_LEN             48
#define MAX_CID_LEN             96
#define MAX_EVENT_LEN           32
#define MAX_REASON_LEN          48
#define MAX_RX_BUF              4096

/* Custom menu IDs */
#define IDM_HEADER              1001
#define IDM_TOGGLE_VISIBLE      1002
#define IDM_TOGGLE_TOPMOST      1003
#define IDM_TOGGLE_CLICKTHROUGH 1004
#define IDM_TOGGLE_GRAVITY      1005
#define IDM_TOGGLE_FLIP         1006
#define IDM_TOGGLE_MULTICAT     1007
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

typedef enum ThemeMode {
    THEME_LIGHT = 0,
    THEME_DARK  = 1,
    THEME_AUTO  = 2
} ThemeMode;

/* Menu item flags */
#define MIF_SEP                 0x01u
#define MIF_HEADER              0x02u
#define MIF_CHECK               0x04u
#define MIF_RADIO               0x08u
#define MIF_SUBMENU             0x10u
#define MIF_DANGER              0x20u
#define MAX_MENU_ITEMS          16

static const wchar_t *WND_CLASS_NAME    = L"HachimiDeskpetClass";
static const wchar_t *SHADOW_CLASS_NAME = L"HachimiShadowClass";
static const wchar_t *TIP_CLASS_NAME    = L"HachimiTipClass";
static const wchar_t *MENU_CLASS_NAME   = L"HachimiMenuClass";
static const wchar_t *MUTEX_NAME        = L"Local\\HachimiDeskpetWinSingleInstance";
static const wchar_t *RUN_REG_PATH      = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t *RUN_REG_NAME      = L"HachimiDeskpet";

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
    float        x, y;
    float        vx, vy;
    ULONGLONG    born_ms;
    DWORD        life_ms;
} Particle;

typedef struct VelSample {
    POINT     pt;
    ULONGLONG t_ms;
} VelSample;

typedef struct ThemeColors {
    COLORREF bg;
    COLORREF border;
    COLORREF hover;
    COLORREF danger_bg;
    COLORREF danger_text;
    COLORREF text;
    COLORREF muted;
    COLORREF divider;
    COLORREF accent;
} ThemeColors;

typedef struct MenuItem {
    UINT           id;
    wchar_t        label[64];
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
    COLORREF header_dot;
    int      win_w;
    int      win_h;
    MenuItem items[MAX_MENU_ITEMS];
} MenuState;

typedef struct CatInstance {
    bool         used;
    bool         is_primary;
    HWND         hwnd;

    /* Geometry & DIB surface */
    int          win_x, win_y;
    UINT         dpi;
    HDC          mem_dc;
    HBITMAP      dib;
    HGDIOBJ      old_bmp;
    uint32_t    *dib_bits;
    int          buf_w, buf_h;
    int          anchor_px_x, anchor_px_y;
    bool         flip_x;

    /* Animation & bounce */
    PetAnimState cur_state;
    ULONGLONG    state_entered_ms;
    uint16_t     frame_idx;
    bool         bouncing;
    bool         landing_bounce;
    ULONGLONG    bounce_start_ms;

    /* Pick-up & throw physics */
    PhysMode     phys_mode;
    float        fall_x, fall_y, fall_vx, fall_vy;
    int          fall_ground_y;
    ULONGLONG    fall_last_ms;
    int          grab_orig_x, grab_orig_y;
    int          grab_off_x, grab_off_y;
    int          last_drag_dx, last_drag_dy;
    ULONGLONG    grab_start_ms;
    bool         grab_gliding;
    bool         in_place_locked;

    /* Mouse interaction */
    bool         mouse_down;
    bool         dragging;
    POINT        drag_start_cursor;
    bool         tracking_mouse;
    VelSample    vel_hist[VEL_HIST_N];
    int          vel_idx, vel_cnt;

    /* Wake-up clicks, particles & petting */
    int          wake_click_count;
    int          wake_clicks_needed;
    ULONGLONG    wake_last_click_ms;
    Particle     particles[MAX_PARTICLES];
    ULONGLONG    last_zzz_ms;
    uint8_t      zzz_toggle;
    int          pet_last_x, pet_accum_dx, pet_dir, pet_reversals;
    ULONGLONG    pet_last_ms, pet_cooldown_until_ms;

    /* Per-cat session binding */
    bool         bound;
    char         bound_src[MAX_SRC_LEN];
    char         bound_cid[MAX_CID_LEN];
    ULONGLONG    last_activity_ms;
    ULONGLONG    happy_until_ms;
    char         happy_src[MAX_SRC_LEN];
    ULONGLONG    busy_start_ms;
    bool         despawn_when_idle;
    wchar_t      tip_text[256];
} CatInstance;

/* Global state */
static HINSTANCE        g_hInstance = NULL;
static UINT             g_msgTaskbarCreated = 0;
static HICON            g_appIcon = NULL;
static wchar_t          g_exePath[MAX_PATH];
static wchar_t          g_iniPath[MAX_PATH];
static uint32_t         g_rng_state = 0;

/* Unpacked single asset blob: [palettes][frames][pixels] */
static uint8_t         *g_asset_blob = NULL;
static const uint32_t  *g_palettes = NULL;
static const PetFrame  *g_frames = NULL;
static const uint8_t   *g_pixel_pool = NULL;
static int             *g_x_lut = NULL;
static int              g_x_lut_cap = 0;

/* Global config */
static int              g_init_x = 0;
static int              g_init_y = 0;
static bool             g_has_saved_pos = false;
static float            g_scale = 1.0f;
static bool             g_topmost = true;
static bool             g_clickthrough = false;
static bool             g_visible = true;
static bool             g_gravity_drop = false;
static bool             g_default_flip_x = false;
static bool             g_multi_cat = false;
static int              g_theme_mode = THEME_LIGHT; /* default: cool light blue-gray */
static int              g_preview_state = -1; /* -1 = auto */
static int              g_port = 47832;
static DWORD            g_idle_to_sleep_sec = 300;
static DWORD            g_stale_session_sec = 180;
static DWORD            g_min_state_hold_ms = 650;
static DWORD            g_long_task_sec = 60;

/* Cat pool */
static CatInstance      g_cats[MAX_CATS];
static SessionEntry     g_sessions[MAX_SESSIONS];

/* Shared landing-spot shadow surface */
static HWND             g_shadow_hwnd = NULL;
static CatInstance     *g_shadow_cat = NULL;
static HDC              g_sh_dc = NULL;
static HBITMAP          g_sh_dib = NULL;
static HGDIOBJ          g_sh_old_bmp = NULL;
static uint32_t        *g_sh_bits = NULL;
static int              g_sh_w = 0, g_sh_h = 0;
static bool             g_sh_visible = false;
static bool             g_sh_dark_bg = false;
static ULONGLONG        g_sh_last_sample_ms = 0;
static int              g_sh_last_sx = -99999;
static int              g_sh_last_sy = -99999;

/* Shared custom hover pill */
static HWND             g_tip_hwnd = NULL;
static CatInstance     *g_tip_cat = NULL;
static bool             g_tip_visible = false;
static bool             g_tip_use_dwm = false;
static int              g_tip_w = 0, g_tip_h = 0;

/* Shared custom rounded context menu */
static HWND             g_menu_hwnd = NULL;
static HWND             g_submenu_hwnd = NULL;
static CatInstance     *g_menu_cat = NULL;
static bool             g_menu_open = false;
static bool             g_submenu_open = false;
static MenuState        g_menu_root;
static MenuState        g_menu_sub;

/* Status snapshot shared with TCP GET /status thread */
static SRWLOCK          g_status_lock = SRWLOCK_INIT;
static char             g_status_json[448];
static wchar_t          g_tray_tip[128];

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
    while (src[i] && i + 1 < dst_cap) { dst[i] = src[i]; ++i; }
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
    if (v == 0) tmp[len++] = '0';
    else {
        while (v > 0 && len < 16) { tmp[len++] = (char)('0' + (v % 10)); v /= 10; }
    }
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
        ++s;
        float place = 0.1f;
        while (*s >= L'0' && *s <= L'9') { v += (float)(*s - L'0') * place; place *= 0.1f; ++s; }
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

static COLORREF StateDotColor(PetAnimState st) {
    switch (st) {
        case PET_STATE_IDLE:     return RGB(174, 156, 252); /* soft lavender */
        case PET_STATE_THINKING: return RGB(255, 196, 86);  /* warm amber */
        case PET_STATE_TYPING:   return RGB(98, 224, 158);  /* fresh mint */
        case PET_STATE_HAPPY:    return RGB(255, 118, 158); /* coral pink */
        case PET_STATE_SLEEPING: return RGB(144, 156, 224); /* periwinkle */
        case PET_STATE_PICKED:
        case PET_STATE_FALLING:  return RGB(114, 198, 255); /* sky blue */
        default:                 return RGB(174, 156, 252);
    }
}

/* ============================================================================
 * Theme, DWM Rounded Corners & Font Helpers
 * ============================================================================ */

static bool QueryDarkMode(void) {
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return true;
    }
    DWORD val = 1, cb = sizeof(val), type = 0;
    LONG rc = RegQueryValueExW(hKey, L"AppsUseLightTheme", NULL, &type, (BYTE *)&val, &cb);
    RegCloseKey(hKey);
    if (rc != ERROR_SUCCESS) return true;
    return (val == 0);
}

static bool IsDarkThemeActive(void) {
    if (g_theme_mode == THEME_LIGHT) return false;
    if (g_theme_mode == THEME_DARK)  return true;
    return QueryDarkMode();
}

static void GetThemeColors(bool dark, ThemeColors *tc) {
    if (dark) {
        tc->bg          = RGB(28, 33, 44);
        tc->border      = RGB(66, 76, 98);
        tc->hover       = RGB(45, 53, 70);
        tc->danger_bg   = RGB(74, 34, 44);
        tc->danger_text = RGB(255, 134, 154);
        tc->text        = RGB(238, 242, 248);
        tc->muted       = RGB(148, 163, 184);
        tc->divider     = RGB(48, 56, 74);
        tc->accent      = RGB(118, 169, 250);
    } else {
        tc->bg          = RGB(242, 246, 252);
        tc->border      = RGB(206, 217, 232);
        tc->hover       = RGB(224, 234, 247);
        tc->danger_bg   = RGB(253, 232, 236);
        tc->danger_text = RGB(205, 52, 82);
        tc->text        = RGB(30, 41, 59);
        tc->muted       = RGB(100, 116, 139);
        tc->divider     = RGB(222, 230, 242);
        tc->accent      = RGB(79, 124, 224);
    }
}

static bool ApplyRoundedStyle(HWND hwnd, COLORREF borderColor, int fallbackW, int fallbackH, int fallbackR) {
    typedef HRESULT(WINAPI *PFN_DwmSetWindowAttribute)(HWND, DWORD, LPCVOID, DWORD);
    static PFN_DwmSetWindowAttribute pDwmSet = NULL;
    static bool resolved = false;
    if (!resolved) {
        HMODULE hDwm = LoadLibraryW(L"dwmapi.dll");
        if (hDwm) {
            pDwmSet = (PFN_DwmSetWindowAttribute)GetProcAddress(hDwm, "DwmSetWindowAttribute");
        }
        resolved = true;
    }
    if (pDwmSet) {
        DWORD pref = 2; /* DWMWCP_ROUND */
        HRESULT hr = pDwmSet(hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &pref, sizeof(pref));
        if (hr == S_OK) {
            pDwmSet(hwnd, 34 /* DWMWA_BORDER_COLOR */, &borderColor, sizeof(borderColor));
            return true;
        }
    }
    HRGN rgn = CreateRoundRectRgn(0, 0, fallbackW + 1, fallbackH + 1, fallbackR * 2, fallbackR * 2);
    if (rgn) SetWindowRgn(hwnd, rgn, TRUE);
    return false;
}

static HFONT CreateUiFont(UINT dpi, int ptSize, bool bold) {
    int h = -MulDiv(ptSize, (int)dpi, 72);
    return CreateFontW(h, 0, 0, 0, bold ? FW_SEMIBOLD : FW_NORMAL, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
}

static int DpiPx(UINT dpi, int px) {
    return (int)((float)px * (float)dpi / 96.0f + 0.5f);
}

static void DrawDot(HDC hdc, int cx, int cy, int r, COLORREF color) {
    HBRUSH br = CreateSolidBrush(color);
    HPEN pen = CreatePen(PS_SOLID, 1, color);
    HGDIOBJ ob = SelectObject(hdc, br);
    HGDIOBJ op = SelectObject(hdc, pen);
    Ellipse(hdc, cx - r, cy - r, cx + r + 1, cy + r + 1);
    SelectObject(hdc, op);
    SelectObject(hdc, ob);
    DeleteObject(pen);
    DeleteObject(br);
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
    if (slash) CopyStrSafeW(slash + 1, MAX_PATH - (int)(slash + 1 - g_iniPath), L"hachimi-deskpet.ini");
    else CopyStrSafeW(g_iniPath, MAX_PATH, L"hachimi-deskpet.ini");
}

static void LoadConfig(void) {
    wchar_t buf[64];

    if (GetPrivateProfileStringW(L"Settings", L"X", L"", buf, 64, g_iniPath) > 0) {
        g_init_x = ParseIntW(buf);
        if (GetPrivateProfileStringW(L"Settings", L"Y", L"", buf, 64, g_iniPath) > 0) {
            g_init_y = ParseIntW(buf);
            g_has_saved_pos = true;
        }
    }
    if (GetPrivateProfileStringW(L"Settings", L"Scale", L"1.0", buf, 64, g_iniPath) > 0) {
        float s = ParseScaleW(buf);
        if (s >= 0.5f && s <= 3.0f) g_scale = s;
    }

    g_topmost        = GetPrivateProfileIntW(L"Settings", L"AlwaysOnTop", 1, g_iniPath) != 0;
    g_clickthrough   = GetPrivateProfileIntW(L"Settings", L"ClickThrough", 0, g_iniPath) != 0;
    g_gravity_drop   = GetPrivateProfileIntW(L"Settings", L"GravityDrop", 0, g_iniPath) != 0;
    g_default_flip_x = GetPrivateProfileIntW(L"Settings", L"FlipX", 0, g_iniPath) != 0;
    g_multi_cat      = GetPrivateProfileIntW(L"Settings", L"MultiCat", 0, g_iniPath) != 0;

    int tm = (int)GetPrivateProfileIntW(L"Settings", L"Theme", THEME_LIGHT, g_iniPath);
    if (tm >= THEME_LIGHT && tm <= THEME_AUTO) g_theme_mode = tm;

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

    DWORD longSec = (DWORD)GetPrivateProfileIntW(L"Settings", L"LongTaskSec", 60, g_iniPath);
    if (longSec <= 3600) g_long_task_sec = longSec;
}

static void SaveConfig(void) {
    wchar_t buf[64];
    CatInstance *p = &g_cats[0];
    wsprintfW(buf, L"%d", p->win_x);
    WritePrivateProfileStringW(L"Settings", L"X", buf, g_iniPath);
    wsprintfW(buf, L"%d", p->win_y);
    WritePrivateProfileStringW(L"Settings", L"Y", buf, g_iniPath);
    FormatScaleW(buf, g_scale);
    WritePrivateProfileStringW(L"Settings", L"Scale", buf, g_iniPath);
    WritePrivateProfileStringW(L"Settings", L"AlwaysOnTop", g_topmost ? L"1" : L"0", g_iniPath);
    WritePrivateProfileStringW(L"Settings", L"ClickThrough", g_clickthrough ? L"1" : L"0", g_iniPath);
    WritePrivateProfileStringW(L"Settings", L"GravityDrop", g_gravity_drop ? L"1" : L"0", g_iniPath);
    WritePrivateProfileStringW(L"Settings", L"FlipX", p->flip_x ? L"1" : L"0", g_iniPath);
    WritePrivateProfileStringW(L"Settings", L"MultiCat", g_multi_cat ? L"1" : L"0", g_iniPath);
    wsprintfW(buf, L"%d", g_theme_mode);
    WritePrivateProfileStringW(L"Settings", L"Theme", buf, g_iniPath);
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
        DWORD cb = (DWORD)((lstrlenW(val) + 1) * sizeof(wchar_t));
        RegSetValueExW(hKey, RUN_REG_NAME, 0, REG_SZ, (const BYTE *)val, cb);
    }
    RegCloseKey(hKey);
}

/* ============================================================================
 * DPI & Monitor Clamping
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
    if (pSetCtx && pSetCtx((DPI_AWARENESS_CONTEXT)-4)) return;
    SetProcessDPIAware();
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

/* ============================================================================
 * Per-Cat DIB Surface, Particles & Pixel Renderer
 * ============================================================================ */

static void FreeCatSurface(CatInstance *cat) {
    if (cat->mem_dc && cat->old_bmp) { SelectObject(cat->mem_dc, cat->old_bmp); cat->old_bmp = NULL; }
    if (cat->dib) { DeleteObject(cat->dib); cat->dib = NULL; }
    if (cat->mem_dc) { DeleteDC(cat->mem_dc); cat->mem_dc = NULL; }
    cat->dib_bits = NULL;
    cat->buf_w = 0;
    cat->buf_h = 0;
}

static bool EnsureCatSurface(CatInstance *cat) {
    float renderScale = g_scale * ((float)cat->dpi / 96.0f);
    int w = (int)(CANVAS_LOGICAL_W * renderScale + 0.5f);
    int h = (int)(CANVAS_LOGICAL_H * renderScale + 0.5f);
    if (w < 32) w = 32;
    if (h < 32) h = 32;
    if (cat->dib && cat->buf_w == w && cat->buf_h == h) return true;

    FreeCatSurface(cat);
    HDC screenDC = GetDC(NULL);
    cat->mem_dc = CreateCompatibleDC(screenDC);
    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = w;
    bmi.bmiHeader.biHeight      = -h;
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void *bits = NULL;
    cat->dib = CreateDIBSection(screenDC, &bmi, DIB_RGB_COLORS, &bits, NULL, 0);
    ReleaseDC(NULL, screenDC);
    if (!cat->dib || !cat->mem_dc || !bits) { FreeCatSurface(cat); return false; }

    cat->old_bmp = SelectObject(cat->mem_dc, cat->dib);
    cat->dib_bits = (uint32_t *)bits;
    cat->buf_w = w;
    cat->buf_h = h;
    cat->anchor_px_x = (int)(CANVAS_ANCHOR_X * renderScale + 0.5f);
    cat->anchor_px_y = (int)(CANVAS_ANCHOR_Y * renderScale + 0.5f);

    if (w > g_x_lut_cap) {
        int *nlut = g_x_lut
            ? (int *)HeapReAlloc(GetProcessHeap(), 0, g_x_lut, (SIZE_T)w * sizeof(int))
            : (int *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)w * sizeof(int));
        if (nlut) { g_x_lut = nlut; g_x_lut_cap = w; }
    }
    return true;
}

static void ClearCatParticles(CatInstance *cat) {
    memset(cat->particles, 0, sizeof(cat->particles));
    if (cat->hwnd) KillTimer(cat->hwnd, TIMER_PARTICLES);
}

static int CountCatParticles(CatInstance *cat, ULONGLONG now) {
    int cnt = 0;
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        if (cat->particles[i].kind == PT_NONE) continue;
        if (now >= cat->particles[i].born_ms + (ULONGLONG)cat->particles[i].life_ms) {
            cat->particles[i].kind = PT_NONE;
        } else {
            cnt++;
        }
    }
    return cnt;
}

static void SpawnParticle(CatInstance *cat, ParticleKind kind, float x, float y, float vx, float vy, DWORD life_ms) {
    if (!g_visible || !cat->hwnd || kind == PT_NONE) return;
    ULONGLONG now = GetTickCount64();
    int slot = -1, oldest = 0;
    ULONGLONG oldestBorn = ~0ULL;
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        if (cat->particles[i].kind == PT_NONE) { slot = i; break; }
        if (cat->particles[i].born_ms < oldestBorn) { oldestBorn = cat->particles[i].born_ms; oldest = i; }
    }
    if (slot < 0) slot = oldest;
    cat->particles[slot].kind = kind;
    cat->particles[slot].x = x;
    cat->particles[slot].y = y;
    cat->particles[slot].vx = vx;
    cat->particles[slot].vy = vy;
    cat->particles[slot].born_ms = now;
    cat->particles[slot].life_ms = life_ms;
    SetTimer(cat->hwnd, TIMER_PARTICLES, 40, NULL);
}

static void SpawnParticleBurst(CatInstance *cat, ParticleKind kind, int count) {
    for (int i = 0; i < count; ++i) {
        float x = (float)CANVAS_ANCHOR_X + (float)((int)(NextRand32() % 49u) - 24);
        float y = 44.0f + (float)(NextRand32() % 19u);
        float vx = (float)((int)(NextRand32() % 37u) - 18);
        float vy = -(28.0f + (float)(NextRand32() % 21u));
        DWORD life = 900u + (NextRand32() % 351u);
        SpawnParticle(cat, kind, x, y, vx, vy, life);
    }
}

static void BlendPixelPremul(uint32_t *dst, uint32_t r, uint32_t g, uint32_t b, uint32_t a) {
    if (a == 0) return;
    uint32_t d = *dst;
    uint32_t da = d >> 24, dr = (d >> 16) & 0xFFu, dg = (d >> 8) & 0xFFu, db = d & 0xFFu;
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

static void DrawGlyphBlock(CatInstance *cat, int x0, int y0, int blk,
                           uint32_t r, uint32_t g, uint32_t b, uint32_t a) {
    int x1 = x0 + blk, y1 = y0 + blk;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > cat->buf_w) x1 = cat->buf_w;
    if (y1 > cat->buf_h) y1 = cat->buf_h;
    for (int py = y0; py < y1; ++py) {
        uint32_t *row = cat->dib_bits + (size_t)py * (size_t)cat->buf_w;
        for (int px = x0; px < x1; ++px) BlendPixelPremul(&row[px], r, g, b, a);
    }
}

static void RenderCatParticles(CatInstance *cat) {
    ULONGLONG now = GetTickCount64();
    if (CountCatParticles(cat, now) == 0) return;

    float baseScale = g_scale * ((float)cat->dpi / 96.0f);
    int blk = (int)(baseScale * (float)PET_NATIVE_SCALE + 0.5f);
    if (blk < 1) blk = 1;

    static const uint8_t mZzzS[4]  = { 0x0F, 0x02, 0x04, 0x0F };
    static const uint8_t mZzzL[5]  = { 0x1F, 0x02, 0x04, 0x08, 0x1F };
    static const uint8_t mHeart[6] = { 0x36, 0x7F, 0x7F, 0x3E, 0x1C, 0x08 };
    static const uint8_t mStar[5]  = { 0x04, 0x0E, 0x1F, 0x0E, 0x04 };

    for (int i = 0; i < MAX_PARTICLES; ++i) {
        Particle *pt = &cat->particles[i];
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
        uint32_t fr = 255, fg = 214, fb = 72, sr = 128, sg = 86, sb = 16;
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
                    DrawGlyphBlock(cat, ox + (c + 1) * blk, oy + (r + 1) * blk, blk, sr, sg, sb, aShad);
                }
            }
        }
        for (int r = 0; r < gh; ++r) {
            uint8_t bits = mask[r];
            for (int c = 0; c < gw; ++c) {
                if (bits & (1u << (gw - 1 - c))) {
                    DrawGlyphBlock(cat, ox + c * blk, oy + r * blk, blk, fr, fg, fb, aMain);
                }
            }
        }
    }
}

static void GetBounceScale(CatInstance *cat, float *out_sx, float *out_sy) {
    *out_sx = 1.0f;
    *out_sy = 1.0f;
    if (!cat->bouncing) return;

    ULONGLONG dur = cat->landing_bounce ? LAND_BOUNCE_DURATION_MS : BOUNCE_DURATION_MS;
    ULONGLONG elapsed = GetTickCount64() - cat->bounce_start_ms;
    if (elapsed >= dur) {
        cat->bouncing = false;
        cat->landing_bounce = false;
        if (cat->hwnd) KillTimer(cat->hwnd, TIMER_BOUNCE);
        return;
    }

    static const float kt[5]  = { 0.00f, 0.20f, 0.54f, 0.80f, 1.00f };
    static const float ksx[5] = { 1.00f, 1.08f, 0.97f, 1.02f, 1.00f };
    static const float ksy[5] = { 1.00f, 0.84f, 1.04f, 0.99f, 1.00f };
    static const float lsx[5] = { 1.00f, 1.10f, 0.95f, 1.03f, 1.00f };
    static const float lsy[5] = { 1.00f, 0.82f, 1.06f, 0.97f, 1.00f };

    const float *psx = cat->landing_bounce ? lsx : ksx;
    const float *psy = cat->landing_bounce ? lsy : ksy;
    float t = (float)elapsed / (float)dur;
    int i = 0;
    while (i < 3 && t > kt[i + 1]) ++i;
    float span = kt[i + 1] - kt[i];
    float f = span > 0.0f ? (t - kt[i]) / span : 0.0f;
    *out_sx = psx[i] + (psx[i + 1] - psx[i]) * f;
    *out_sy = psy[i] + (psy[i + 1] - psy[i]) * f;
}

static void RenderCatFrame(CatInstance *cat) {
    if (!cat->used || !cat->hwnd || !g_visible || !g_pixel_pool) return;
    if (!EnsureCatSurface(cat) || !cat->dib_bits || !g_x_lut) return;

    memset(cat->dib_bits, 0, (size_t)cat->buf_w * (size_t)cat->buf_h * sizeof(uint32_t));

    uint16_t fcount = g_pet_frame_counts[cat->cur_state];
    if (cat->frame_idx >= fcount) cat->frame_idx = 0;
    const PetFrame *fr = &g_frames[g_pet_frame_starts[cat->cur_state] + cat->frame_idx];
    const uint32_t *pal = g_palettes + ((size_t)cat->cur_state * 256u);

    if (fr->crop_w > 0 && fr->crop_h > 0) {
        float sx = 1.0f, sy = 1.0f;
        GetBounceScale(cat, &sx, &sy);

        float baseScale = g_scale * ((float)cat->dpi / 96.0f);
        float effX = baseScale * (float)PET_NATIVE_SCALE * sx;
        float effY = baseScale * (float)PET_NATIVE_SCALE * sy;
        float invX = 1.0f / effX;
        float invY = 1.0f / effY;

        const float natAnchorX = (float)(PET_ANCHOR_X / PET_NATIVE_SCALE);
        const float natAnchorY = (float)(PET_ANCHOR_Y / PET_NATIVE_SCALE);

        float fx0 = cat->flip_x ? (natAnchorX - (float)(fr->crop_x + fr->crop_w)) : ((float)fr->crop_x - natAnchorX);
        float fx1 = cat->flip_x ? (natAnchorX - (float)fr->crop_x)                : ((float)(fr->crop_x + fr->crop_w) - natAnchorX);
        float fy0 = (float)fr->crop_y - natAnchorY;
        float fy1 = (float)(fr->crop_y + fr->crop_h) - natAnchorY;

        float ax = (float)cat->anchor_px_x;
        float ay = (float)cat->anchor_px_y;

        int dx0 = (int)(ax + fx0 * effX);
        int dx1 = (int)(ax + fx1 * effX + 0.9999f);
        int dy0 = (int)(ay + fy0 * effY);
        int dy1 = (int)(ay + fy1 * effY + 0.9999f);
        if (dx0 < 0) dx0 = 0;
        if (dx1 > cat->buf_w) dx1 = cat->buf_w;
        if (dy0 < 0) dy0 = 0;
        if (dy1 > cat->buf_h) dy1 = cat->buf_h;

        int validX0 = dx1, validX1 = dx0;
        for (int dx = dx0; dx < dx1; ++dx) {
            float offX = ((float)dx + 0.5f - ax) * invX;
            float natX = cat->flip_x ? (natAnchorX - offX) : (natAnchorX + offX);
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
            int cw = (int)fr->crop_w, ch = (int)fr->crop_h;
            for (int dy = dy0; dy < dy1; ++dy) {
                float natY = ((float)dy + 0.5f - ay) * invY + natAnchorY;
                int ry = (int)(natY >= 0.0f ? natY : -1.0f) - (int)fr->crop_y;
                if (ry < 0 || ry >= ch) continue;
                const uint8_t *srcRow = srcBase + (size_t)ry * (size_t)cw;
                uint32_t *dstRow = cat->dib_bits + (size_t)dy * (size_t)cat->buf_w;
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

    RenderCatParticles(cat);

    POINT ptDst = { cat->win_x, cat->win_y };
    SIZE  szWnd = { cat->buf_w, cat->buf_h };
    POINT ptSrc = { 0, 0 };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    HDC screenDC = GetDC(NULL);
    UpdateLayeredWindow(cat->hwnd, screenDC, &ptDst, &szWnd, cat->mem_dc, &ptSrc, 0, &bf, ULW_ALPHA);
    ReleaseDC(NULL, screenDC);
}

static void ScheduleAnimTimer(CatInstance *cat) {
    if (!cat->hwnd || !g_visible) return;
    uint16_t fcount = g_pet_frame_counts[cat->cur_state];
    if (cat->frame_idx >= fcount) cat->frame_idx = 0;
    UINT delay = g_frames[g_pet_frame_starts[cat->cur_state] + cat->frame_idx].delay_ms;
    if (delay < 20) delay = 20;
    SetTimer(cat->hwnd, TIMER_ANIM, delay, NULL);
}

static void StartBounce(CatInstance *cat, bool landing) {
    if (!g_visible || !cat->hwnd) return;
    cat->bouncing = true;
    cat->landing_bounce = landing;
    cat->bounce_start_ms = GetTickCount64();
    SetTimer(cat->hwnd, TIMER_BOUNCE, 16, NULL);
    if (!landing) RenderCatFrame(cat);
}

/* ============================================================================
 * Shared Landing-Spot Shadow (Adaptive Light/Dark Contrast)
 * ============================================================================ */

static void FreeShadowSurface(void) {
    if (g_sh_dc && g_sh_old_bmp) { SelectObject(g_sh_dc, g_sh_old_bmp); g_sh_old_bmp = NULL; }
    if (g_sh_dib) { DeleteObject(g_sh_dib); g_sh_dib = NULL; }
    if (g_sh_dc) { DeleteDC(g_sh_dc); g_sh_dc = NULL; }
    g_sh_bits = NULL;
    g_sh_w = 0;
    g_sh_h = 0;
}

static bool EnsureShadowSurface(UINT dpi) {
    float renderScale = g_scale * ((float)dpi / 96.0f);
    int w = (int)(84.0f * renderScale + 0.5f);
    int h = (int)(16.0f * renderScale + 0.5f);
    if (w < 24) w = 24;
    if (h < 6) h = 6;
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
    if (!g_sh_dib || !g_sh_dc || !bits) { FreeShadowSurface(); return false; }
    g_sh_old_bmp = SelectObject(g_sh_dc, g_sh_dib);
    g_sh_bits = (uint32_t *)bits;
    g_sh_w = w;
    g_sh_h = h;
    return true;
}

static void ComputeLandingTarget(CatInstance *cat, int winX, int winY, int *outX, int *outY) {
    int tx = winX, ty = winY;
    ClampToMonitor(&tx, &ty, cat->buf_w, cat->buf_h);
    if (g_gravity_drop) {
        RECT rc = { tx, ty, tx + cat->buf_w, ty + cat->buf_h };
        HMONITOR hMon = MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi;
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(hMon, &mi)) ty = mi.rcWork.bottom - cat->buf_h;
    } else if ((cat->phys_mode == PHYS_PICKED || cat->phys_mode == PHYS_FALLING) && cat->in_place_locked) {
        tx = cat->grab_orig_x;
        ty = cat->grab_orig_y;
    }
    *outX = tx;
    *outY = ty;
}

static void HideDropShadow(CatInstance *cat) {
    if (cat && g_shadow_cat != cat) return;
    if (!g_shadow_hwnd || !g_sh_visible) return;
    ShowWindow(g_shadow_hwnd, SW_HIDE);
    g_sh_visible = false;
    g_shadow_cat = NULL;
}

static void UpdateDropShadow(CatInstance *cat) {
    if (!g_shadow_hwnd || !g_visible || !cat->hwnd) return;
    if (!EnsureShadowSurface(cat->dpi) || !g_sh_bits) return;
    g_shadow_cat = cat;

    int targetX = cat->win_x, targetY = cat->win_y;
    ComputeLandingTarget(cat, cat->win_x, cat->win_y, &targetX, &targetY);
    int sx = targetX + cat->anchor_px_x - g_sh_w / 2;
    int sy = targetY + cat->anchor_px_y - g_sh_h / 2 - 2;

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

    float dpiScale = (float)cat->dpi / 96.0f;
    float dist = (float)(targetY - cat->win_y);
    if (dist < 0.0f) dist = 0.0f;
    float frac = dist / (500.0f * dpiScale);
    if (frac > 1.0f) frac = 1.0f;
    float prox = 1.0f - 0.35f * frac;

    float cx = (float)g_sh_w * 0.5f, cy = (float)g_sh_h * 0.5f;
    float rx = (float)g_sh_w * 0.44f * (0.74f + 0.26f * prox);
    float ry = (float)g_sh_h * 0.44f * (0.74f + 0.26f * prox);
    float invRx2 = 1.0f / (rx * rx), invRy2 = 1.0f / (ry * ry);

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
                    row[x] = (a << 24) |
                             (((baseR * a + 127u) / 255u) << 16) |
                             (((baseG * a + 127u) / 255u) << 8) |
                             ((baseB * a + 127u) / 255u);
                }
            }
        }
    }

    POINT ptDst = { sx, sy }, ptSrc = { 0, 0 };
    SIZE szWnd = { g_sh_w, g_sh_h };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    HDC screenDC = GetDC(NULL);
    UpdateLayeredWindow(g_shadow_hwnd, screenDC, &ptDst, &szWnd, g_sh_dc, &ptSrc, 0, &bf, ULW_ALPHA);
    ReleaseDC(NULL, screenDC);

    g_sh_visible = true;
    SetWindowPos(g_shadow_hwnd, cat->hwnd, sx, sy, g_sh_w, g_sh_h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

/* ============================================================================
 * Custom Rounded Hover Status Pill (replaces TOOLTIPS_CLASSW)
 * ============================================================================ */

static void HideCustomTip(void) {
    if (!g_tip_hwnd || !g_tip_visible) return;
    ShowWindow(g_tip_hwnd, SW_HIDE);
    g_tip_visible = false;
    g_tip_cat = NULL;
}

static void ShowCustomTip(CatInstance *cat) {
    if (!g_tip_hwnd || !g_visible || !cat || !cat->used || !cat->tip_text[0]) return;
    g_tip_cat = cat;
    UINT dpi = cat->dpi ? cat->dpi : 96;
    bool dark = IsDarkThemeActive();
    ThemeColors tc;
    GetThemeColors(dark, &tc);

    HDC hdc = GetDC(g_tip_hwnd);
    HFONT font = CreateUiFont(dpi, 9, false);
    HGDIOBJ oldF = font ? SelectObject(hdc, font) : NULL;
    SIZE tsz = { 0, 0 };
    GetTextExtentPoint32W(hdc, cat->tip_text, lstrlenW(cat->tip_text), &tsz);
    if (oldF) SelectObject(hdc, oldF);
    if (font) DeleteObject(font);
    ReleaseDC(g_tip_hwnd, hdc);

    int padX = DpiPx(dpi, 11);
    int padY = DpiPx(dpi, 6);
    int dotD = DpiPx(dpi, 8);
    int gap  = DpiPx(dpi, 7);
    int w = padX + dotD + gap + tsz.cx + padX;
    int h = padY * 2 + tsz.cy;
    if (w < DpiPx(dpi, 64)) w = DpiPx(dpi, 64);

    int tx = cat->win_x + cat->anchor_px_x - w / 2;
    int ty = cat->win_y + DpiPx(dpi, 12) - h;

    RECT rc = { cat->win_x, cat->win_y, cat->win_x + cat->buf_w, cat->win_y + cat->buf_h };
    HMONITOR hMon = MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi;
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(hMon, &mi)) {
        if (tx + w > mi.rcWork.right - 6) tx = mi.rcWork.right - w - 6;
        if (tx < mi.rcWork.left + 6)      tx = mi.rcWork.left + 6;
        if (ty < mi.rcWork.top + 6)       ty = cat->win_y + cat->buf_h + 6;
        if (ty + h > mi.rcWork.bottom - 6) ty = mi.rcWork.bottom - h - 6;
    }

    g_tip_w = w;
    g_tip_h = h;
    g_tip_use_dwm = ApplyRoundedStyle(g_tip_hwnd, tc.border, w, h, DpiPx(dpi, 8));
    SetWindowPos(g_tip_hwnd, HWND_TOPMOST, tx, ty, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(g_tip_hwnd, NULL, TRUE);
    g_tip_visible = true;
}

static LRESULT CALLBACK TipWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        CatInstance *cat = g_tip_cat ? g_tip_cat : &g_cats[0];
        UINT dpi = cat->dpi ? cat->dpi : 96;
        ThemeColors tc;
        GetThemeColors(IsDarkThemeActive(), &tc);

        HBRUSH bgBr = CreateSolidBrush(tc.bg);
        FillRect(hdc, &rc, bgBr);
        DeleteObject(bgBr);

        if (!g_tip_use_dwm) {
            HPEN pen = CreatePen(PS_SOLID, 1, tc.border);
            HGDIOBJ op = SelectObject(hdc, pen);
            HGDIOBJ ob = SelectObject(hdc, GetStockObject(NULL_BRUSH));
            int rr = DpiPx(dpi, 16);
            RoundRect(hdc, 0, 0, rc.right, rc.bottom, rr, rr);
            SelectObject(hdc, ob);
            SelectObject(hdc, op);
            DeleteObject(pen);
        }

        int padX = DpiPx(dpi, 11);
        int dotR = DpiPx(dpi, 4);
        int gap  = DpiPx(dpi, 7);
        int cy = (rc.top + rc.bottom) / 2;
        DrawDot(hdc, padX + dotR, cy, dotR, StateDotColor(cat->cur_state));

        HFONT font = CreateUiFont(dpi, 9, false);
        HGDIOBJ oldF = font ? SelectObject(hdc, font) : NULL;
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, tc.text);
        RECT trc = { padX + dotR * 2 + gap, rc.top, rc.right - padX, rc.bottom };
        DrawTextW(hdc, cat->tip_text, -1, &trc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if (oldF) SelectObject(hdc, oldF);
        if (font) DeleteObject(font);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

/* ============================================================================
 * Tray Icon & Multi-Cat Helpers
 * ============================================================================ */

static void AddOrUpdateTrayIcon(bool add) {
    if (!g_cats[0].hwnd) return;
    NOTIFYICONDATAW nid;
    memset(&nid, 0, sizeof(nid));
    nid.cbSize = sizeof(nid);
    nid.hWnd = g_cats[0].hwnd;
    nid.uID = 1;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = WM_APP_TRAYICON;
    nid.hIcon = g_appIcon;
    AcquireSRWLockShared(&g_status_lock);
    CopyStrSafeW(nid.szTip, 128, g_tray_tip);
    ReleaseSRWLockShared(&g_status_lock);
    Shell_NotifyIconW(add ? NIM_ADD : NIM_MODIFY, &nid);
}

static void RemoveTrayIcon(void) {
    if (!g_cats[0].hwnd) return;
    NOTIFYICONDATAW nid;
    memset(&nid, 0, sizeof(nid));
    nid.cbSize = sizeof(nid);
    nid.hWnd = g_cats[0].hwnd;
    nid.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &nid);
}

static void CloseCustomMenu(void);

static void HideToTray(void) {
    if (!g_visible) return;
    g_visible = false;
    HideCustomTip();
    CloseCustomMenu();
    HideDropShadow(NULL);
    for (int i = 0; i < MAX_CATS; ++i) {
        CatInstance *c = &g_cats[i];
        if (!c->used || !c->hwnd) continue;
        c->bouncing = false;
        c->landing_bounce = false;
        c->phys_mode = PHYS_NONE;
        c->tracking_mouse = false;
        KillTimer(c->hwnd, TIMER_ANIM);
        KillTimer(c->hwnd, TIMER_BOUNCE);
        KillTimer(c->hwnd, TIMER_PHYSICS);
        ClearCatParticles(c);
        ShowWindow(c->hwnd, SW_HIDE);
    }
}

static void ShowFromTray(void) {
    g_visible = true;
    for (int i = 0; i < MAX_CATS; ++i) {
        CatInstance *c = &g_cats[i];
        if (!c->used || !c->hwnd) continue;
        EnsureCatSurface(c);
        ClampToMonitor(&c->win_x, &c->win_y, c->buf_w, c->buf_h);
        ShowWindow(c->hwnd, SW_SHOWNOACTIVATE);
        SetWindowPos(c->hwnd, g_topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
                     c->win_x, c->win_y, c->buf_w, c->buf_h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        RenderCatFrame(c);
        ScheduleAnimTimer(c);
    }
}

static void SetScaleAnchored(float newScale) {
    g_scale = newScale;
    for (int i = 0; i < MAX_CATS; ++i) {
        CatInstance *c = &g_cats[i];
        if (!c->used || !c->hwnd) continue;
        int oldFootX = c->win_x + c->anchor_px_x;
        int oldFootY = c->win_y + c->anchor_px_y;
        EnsureCatSurface(c);
        c->win_x = oldFootX - c->anchor_px_x;
        c->win_y = oldFootY - c->anchor_px_y;
        ClampToMonitor(&c->win_x, &c->win_y, c->buf_w, c->buf_h);
        if (g_visible) RenderCatFrame(c);
        else SetWindowPos(c->hwnd, NULL, c->win_x, c->win_y, c->buf_w, c->buf_h,
                          SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSENDCHANGING);
    }
    SaveConfig();
}

static void ApplyWindowExStyles(void) {
    LONG_PTR ex = WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
    if (g_topmost) ex |= WS_EX_TOPMOST;
    if (g_clickthrough) ex |= WS_EX_TRANSPARENT;
    for (int i = 0; i < MAX_CATS; ++i) {
        CatInstance *c = &g_cats[i];
        if (!c->used || !c->hwnd) continue;
        SetWindowLongPtrW(c->hwnd, GWL_EXSTYLE, ex);
        SetWindowPos(c->hwnd, g_topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
                     0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    if (g_shadow_hwnd) {
        LONG_PTR sex = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
        if (g_topmost) sex |= WS_EX_TOPMOST;
        SetWindowLongPtrW(g_shadow_hwnd, GWL_EXSTYLE, sex);
        if (g_shadow_cat && g_shadow_cat->hwnd) {
            SetWindowPos(g_shadow_hwnd, g_shadow_cat->hwnd, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        }
    }
}

static void DestroyCloneCat(CatInstance *cat) {
    if (!cat || !cat->used || cat->is_primary) return;
    if (g_shadow_cat == cat) HideDropShadow(cat);
    if (g_tip_cat == cat) HideCustomTip();
    if (g_menu_cat == cat) CloseCustomMenu();
    if (cat->hwnd) {
        KillTimer(cat->hwnd, TIMER_ANIM);
        KillTimer(cat->hwnd, TIMER_BOUNCE);
        KillTimer(cat->hwnd, TIMER_PHYSICS);
        KillTimer(cat->hwnd, TIMER_PARTICLES);
        SetWindowLongPtrW(cat->hwnd, GWLP_USERDATA, 0);
        DestroyWindow(cat->hwnd);
        cat->hwnd = NULL;
    }
    FreeCatSurface(cat);
    memset(cat, 0, sizeof(*cat));
}

static CatInstance *FindCatBySession(const char *src, const char *cid) {
    for (int i = 0; i < MAX_CATS; ++i) {
        if (g_cats[i].used && g_cats[i].bound &&
            StrEqA(g_cats[i].bound_src, src) && StrEqA(g_cats[i].bound_cid, cid)) {
            return &g_cats[i];
        }
    }
    return NULL;
}

static CatInstance *SpawnCloneCat(const char *src, const char *cid) {
    int slot = -1;
    for (int i = 1; i < MAX_CATS; ++i) {
        if (!g_cats[i].used) { slot = i; break; }
    }
    if (slot < 0) return NULL;

    CatInstance *p = &g_cats[0];
    CatInstance *c = &g_cats[slot];
    memset(c, 0, sizeof(*c));
    c->used = true;
    c->is_primary = false;
    c->dpi = p->dpi ? p->dpi : QueryWindowDpi(NULL);
    c->flip_x = (slot & 1) ? !p->flip_x : p->flip_x;
    EnsureCatSurface(c);

    int step = (slot + 1) / 2;
    int dir = (slot & 1) ? 1 : -1;
    int dx = dir * step * (int)(96.0f * g_scale * (float)c->dpi / 96.0f + 0.5f);
    c->win_x = p->win_x + dx;
    c->win_y = p->win_y;
    ClampToMonitor(&c->win_x, &c->win_y, c->buf_w, c->buf_h);

    DWORD exStyle = WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
    if (g_topmost) exStyle |= WS_EX_TOPMOST;
    if (g_clickthrough) exStyle |= WS_EX_TRANSPARENT;

    c->hwnd = CreateWindowExW(exStyle, WND_CLASS_NAME, L"待命",
                              WS_POPUP, c->win_x, c->win_y, c->buf_w, c->buf_h,
                              NULL, NULL, g_hInstance, c);
    if (!c->hwnd) { FreeCatSurface(c); memset(c, 0, sizeof(*c)); return NULL; }

    ULONGLONG now = GetTickCount64();
    c->bound = true;
    CopyStrSafeA(c->bound_src, MAX_SRC_LEN, src);
    CopyStrSafeA(c->bound_cid, MAX_CID_LEN, cid);
    c->last_activity_ms = now;
    c->state_entered_ms = now;
    c->busy_start_ms = now;
    c->cur_state = PET_STATE_IDLE;
    CopyStrSafeW(c->tip_text, 256, L"发呆 · 待命");

    if (g_visible) {
        ShowWindow(c->hwnd, SW_SHOWNOACTIVATE);
        StartBounce(c, true);
        SpawnParticleBurst(c, PT_STAR, 3);
        RenderCatFrame(c);
        ScheduleAnimTimer(c);
    }
    return c;
}

static int CountActiveCats(void) {
    int n = 0;
    for (int i = 0; i < MAX_CATS; ++i) {
        if (g_cats[i].used && g_cats[i].hwnd) n++;
    }
    return n;
}

/* ============================================================================
 * State Machine (Single-Cat Aggregation + Multi-Cat Per-Session Routing)
 * ============================================================================ */

static void AppendUniqueSource(char sources[][MAX_SRC_LEN], int *count, int maxCount, const char *src) {
    if (!src || !src[0]) return;
    for (int i = 0; i < *count; ++i) {
        if (StrEqA(sources[i], src)) return;
    }
    if (*count < maxCount) { CopyStrSafeA(sources[*count], MAX_SRC_LEN, src); (*count)++; }
}

static void ApplyCatState(CatInstance *cat, PetAnimState autoState, const wchar_t *tipText,
                          ULONGLONG now, ULONGLONG *nextDeadline) {
    PetAnimState target;
    bool isPhys = false, isPreview = false;
    if (cat->phys_mode == PHYS_PICKED) {
        target = PET_STATE_PICKED; isPhys = true;
    } else if (cat->phys_mode == PHYS_FALLING || cat->phys_mode == PHYS_LANDING || cat->phys_mode == PHYS_SLIDING) {
        target = PET_STATE_FALLING; isPhys = true;
    } else if (g_preview_state >= 0 && g_preview_state < PET_STATE_COUNT) {
        target = (PetAnimState)g_preview_state; isPreview = true;
    } else {
        target = autoState;
    }

    if (!isPhys && !isPreview && target != cat->cur_state && g_min_state_hold_ms > 0) {
        bool wakingUp = ((cat->cur_state == PET_STATE_IDLE || cat->cur_state == PET_STATE_SLEEPING) &&
                         (target == PET_STATE_THINKING || target == PET_STATE_TYPING || target == PET_STATE_HAPPY)) ||
                        (cat->cur_state == PET_STATE_SLEEPING && target == PET_STATE_IDLE);
        bool leavingPhys = (cat->cur_state == PET_STATE_PICKED || cat->cur_state == PET_STATE_FALLING);
        if (!wakingUp && !leavingPhys) {
            ULONGLONG holdUntil = cat->state_entered_ms + (ULONGLONG)g_min_state_hold_ms;
            if (now < holdUntil) {
                target = cat->cur_state;
                if (*nextDeadline == 0 || holdUntil < *nextDeadline) *nextDeadline = holdUntil;
            }
        }
    }

    CopyStrSafeW(cat->tip_text, 256, tipText);
    if (cat->hwnd) SetWindowTextW(cat->hwnd, tipText);
    if (g_tip_visible && g_tip_cat == cat) ShowCustomTip(cat);

    if (target != cat->cur_state) {
        cat->cur_state = target;
        cat->state_entered_ms = now;
        cat->frame_idx = 0;
        if (target == PET_STATE_SLEEPING) {
            cat->wake_click_count = 0;
            cat->wake_clicks_needed = RollWakeClicks();
            cat->last_zzz_ms = now;
            cat->pet_reversals = 0;
            cat->pet_dir = 0;
            cat->pet_accum_dx = 0;
        } else {
            cat->wake_click_count = 0;
            cat->wake_clicks_needed = 0;
            if (target == PET_STATE_HAPPY && g_visible && cat->phys_mode == PHYS_NONE) {
                SpawnParticleBurst(cat, PT_HEART, 3);
            }
        }
        if (g_visible) {
            RenderCatFrame(cat);
            ScheduleAnimTimer(cat);
        }
    }
}

static void RecomputeState(void) {
    ULONGLONG now = GetTickCount64();
    ULONGLONG staleMs = (ULONGLONG)g_stale_session_sec * 1000ULL;
    ULONGLONG sleepMs = (ULONGLONG)g_idle_to_sleep_sec * 1000ULL;

    int activeCount = 0;
    bool hasTyping = false, hasThinking = false;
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

    if (!g_multi_cat) {
        for (int i = 1; i < MAX_CATS; ++i) {
            if (g_cats[i].used) DestroyCloneCat(&g_cats[i]);
        }
        CatInstance *p = &g_cats[0];
        p->bound = false;
        if (activeCount == 0) p->busy_start_ms = 0;

        PetAnimState autoState = PET_STATE_IDLE;
        if (hasTyping) autoState = PET_STATE_TYPING;
        else if (hasThinking) autoState = PET_STATE_THINKING;
        else if (now < p->happy_until_ms) {
            autoState = PET_STATE_HAPPY;
            if (nextDeadline == 0 || p->happy_until_ms < nextDeadline) nextDeadline = p->happy_until_ms;
            AppendUniqueSource(sources, &srcCount, 16, p->happy_src);
        } else if (now >= p->last_activity_ms + sleepMs) {
            autoState = PET_STATE_SLEEPING;
        } else {
            ULONGLONG sleepAt = p->last_activity_ms + sleepMs;
            if (nextDeadline == 0 || sleepAt < nextDeadline) nextDeadline = sleepAt;
        }

        char joinedUtf8[256];
        joinedUtf8[0] = '\0';
        size_t jpos = 0;
        for (int i = 0; i < srcCount; ++i) {
            if (i > 0) jpos = AppendStrA(joinedUtf8, sizeof(joinedUtf8), jpos, ", ");
            jpos = AppendStrA(joinedUtf8, sizeof(joinedUtf8), jpos, sources[i]);
        }
        wchar_t joinedW[256];
        Utf8ToWide(joinedUtf8, joinedW, 256);

        PetAnimState disp = (p->phys_mode == PHYS_PICKED) ? PET_STATE_PICKED :
                            (p->phys_mode == PHYS_FALLING || p->phys_mode == PHYS_LANDING || p->phys_mode == PHYS_SLIDING) ? PET_STATE_FALLING :
                            (g_preview_state >= 0 && g_preview_state < PET_STATE_COUNT) ? (PetAnimState)g_preview_state : autoState;
        wchar_t tip[256];
        if (g_preview_state >= 0) wsprintfW(tip, L"%s · 预览", StateLabelZh(disp));
        else if (srcCount > 0) wsprintfW(tip, L"%s · %s", StateLabelZh(disp), joinedW);
        else wsprintfW(tip, L"%s · 待命", StateLabelZh(disp));

        ApplyCatState(p, autoState, tip, now, &nextDeadline);
    } else {
        /* Unbind cats whose session expired */
        for (int i = 0; i < MAX_CATS; ++i) {
            CatInstance *c = &g_cats[i];
            if (!c->used || !c->bound) continue;
            bool found = false;
            for (int s = 0; s < MAX_SESSIONS; ++s) {
                if (g_sessions[s].active &&
                    StrEqA(g_sessions[s].src, c->bound_src) &&
                    StrEqA(g_sessions[s].cid, c->bound_cid)) {
                    found = true; break;
                }
            }
            if (!found) {
                c->bound = false;
                c->busy_start_ms = 0;
                if (!c->is_primary) c->despawn_when_idle = true;
            }
        }

        /* Bind unbound active sessions to primary (if free) or clone cats */
        for (int s = 0; s < MAX_SESSIONS; ++s) {
            if (!g_sessions[s].active) continue;
            if (FindCatBySession(g_sessions[s].src, g_sessions[s].cid)) continue;
            CatInstance *p = &g_cats[0];
            if (!p->bound) {
                p->bound = true;
                CopyStrSafeA(p->bound_src, MAX_SRC_LEN, g_sessions[s].src);
                CopyStrSafeA(p->bound_cid, MAX_CID_LEN, g_sessions[s].cid);
                p->last_activity_ms = g_sessions[s].last_seen_ms;
                if (p->busy_start_ms == 0) p->busy_start_ms = g_sessions[s].last_seen_ms;
            } else {
                SpawnCloneCat(g_sessions[s].src, g_sessions[s].cid);
            }
        }

        /* Update each cat independently & despawn idle finished clones */
        for (int i = 0; i < MAX_CATS; ++i) {
            CatInstance *c = &g_cats[i];
            if (!c->used) continue;
            if (!c->is_primary && c->despawn_when_idle && !c->bound &&
                now >= c->happy_until_ms && c->phys_mode == PHYS_NONE && !c->dragging) {
                DestroyCloneCat(c);
                continue;
            }

            PetAnimState autoState = PET_STATE_IDLE;
            const char *srcLabel = NULL;
            if (c->bound) {
                for (int s = 0; s < MAX_SESSIONS; ++s) {
                    if (g_sessions[s].active &&
                        StrEqA(g_sessions[s].src, c->bound_src) &&
                        StrEqA(g_sessions[s].cid, c->bound_cid)) {
                        autoState = (g_sessions[s].kind == SESSION_TYPING) ? PET_STATE_TYPING :
                                    (g_sessions[s].kind == SESSION_THINKING) ? PET_STATE_THINKING : PET_STATE_IDLE;
                        srcLabel = g_sessions[s].src;
                        break;
                    }
                }
            } else if (now < c->happy_until_ms) {
                autoState = PET_STATE_HAPPY;
                srcLabel = c->happy_src[0] ? c->happy_src : NULL;
                if (nextDeadline == 0 || c->happy_until_ms < nextDeadline) nextDeadline = c->happy_until_ms;
            } else if (now >= c->last_activity_ms + sleepMs) {
                autoState = PET_STATE_SLEEPING;
            } else {
                ULONGLONG sleepAt = c->last_activity_ms + sleepMs;
                if (nextDeadline == 0 || sleepAt < nextDeadline) nextDeadline = sleepAt;
            }

            PetAnimState disp = (c->phys_mode == PHYS_PICKED) ? PET_STATE_PICKED :
                                (c->phys_mode == PHYS_FALLING || c->phys_mode == PHYS_LANDING || c->phys_mode == PHYS_SLIDING) ? PET_STATE_FALLING :
                                (g_preview_state >= 0 && g_preview_state < PET_STATE_COUNT) ? (PetAnimState)g_preview_state : autoState;
            wchar_t tip[256];
            if (g_preview_state >= 0) {
                wsprintfW(tip, L"%s · 预览", StateLabelZh(disp));
            } else if (srcLabel) {
                wchar_t srcW[MAX_SRC_LEN];
                Utf8ToWide(srcLabel, srcW, MAX_SRC_LEN);
                wsprintfW(tip, L"%s · %s", StateLabelZh(disp), srcW);
            } else {
                wsprintfW(tip, L"%s · 待命", StateLabelZh(disp));
            }
            ApplyCatState(c, autoState, tip, now, &nextDeadline);
        }
    }

    if (nextDeadline > now && g_cats[0].hwnd) {
        ULONGLONG wait = nextDeadline - now;
        if (wait > 0x7FFFFFF0ULL) wait = 0x7FFFFFF0ULL;
        SetTimer(g_cats[0].hwnd, TIMER_STATE_CHECK, (UINT)wait + 20, NULL);
    } else if (g_cats[0].hwnd) {
        KillTimer(g_cats[0].hwnd, TIMER_STATE_CHECK);
    }

    /* Update /status snapshot and tray tooltip */
    char jsonSources[256];
    jsonSources[0] = '\0';
    size_t spos = 0;
    for (int i = 0; i < srcCount; ++i) {
        if (i > 0) spos = AppendStrA(jsonSources, sizeof(jsonSources), spos, ",");
        spos = AppendStrA(jsonSources, sizeof(jsonSources), spos, "\"");
        spos = AppendStrA(jsonSources, sizeof(jsonSources), spos, sources[i]);
        spos = AppendStrA(jsonSources, sizeof(jsonSources), spos, "\"");
    }

    int catCount = CountActiveCats();
    int totalParticles = 0;
    for (int i = 0; i < MAX_CATS; ++i) {
        if (g_cats[i].used) totalParticles += CountCatParticles(&g_cats[i], now);
    }

    PetAnimState primarySt = g_cats[0].cur_state;
    char newJson[448];
    size_t jp = 0;
    jp = AppendStrA(newJson, sizeof(newJson), jp, "{\"state\":\"");
    jp = AppendStrA(newJson, sizeof(newJson), jp, StateNameEn(primarySt));
    jp = AppendStrA(newJson, sizeof(newJson), jp, "\",\"sessions\":");
    jp = AppendUintA(newJson, sizeof(newJson), jp, (unsigned int)activeCount);
    jp = AppendStrA(newJson, sizeof(newJson), jp, ",\"sources\":[");
    jp = AppendStrA(newJson, sizeof(newJson), jp, jsonSources);
    jp = AppendStrA(newJson, sizeof(newJson), jp, "],\"visible\":");
    jp = AppendStrA(newJson, sizeof(newJson), jp, g_visible ? "true" : "false");
    jp = AppendStrA(newJson, sizeof(newJson), jp, ",\"flip\":");
    jp = AppendStrA(newJson, sizeof(newJson), jp, g_cats[0].flip_x ? "true" : "false");
    jp = AppendStrA(newJson, sizeof(newJson), jp, ",\"particles\":");
    jp = AppendUintA(newJson, sizeof(newJson), jp, (unsigned int)totalParticles);
    jp = AppendStrA(newJson, sizeof(newJson), jp, ",\"multiCat\":");
    jp = AppendStrA(newJson, sizeof(newJson), jp, g_multi_cat ? "true" : "false");
    jp = AppendStrA(newJson, sizeof(newJson), jp, ",\"cats\":");
    jp = AppendUintA(newJson, sizeof(newJson), jp, (unsigned int)catCount);
    jp = AppendStrA(newJson, sizeof(newJson), jp, ",\"dark\":");
    jp = AppendStrA(newJson, sizeof(newJson), jp, IsDarkThemeActive() ? "true" : "false");
    AppendStrA(newJson, sizeof(newJson), jp, "}");

    wchar_t newTray[128];
    if (catCount > 1) wsprintfW(newTray, L"%s · %d只猫", StateLabelZh(primarySt), catCount);
    else CopyStrSafeW(newTray, 128, g_cats[0].tip_text);

    AcquireSRWLockExclusive(&g_status_lock);
    CopyStrSafeA(g_status_json, sizeof(g_status_json), newJson);
    CopyStrSafeW(g_tray_tip, 128, newTray);
    ReleaseSRWLockExclusive(&g_status_lock);

    AddOrUpdateTrayIcon(false);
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

    CatInstance *celebrateCat = NULL;
    if (StrEqA(msg->event, "SessionStart")) {
        int idx = FindOrAllocSession(src, cid, false);
        if (idx >= 0) g_sessions[idx].last_seen_ms = now;
        g_cats[0].last_activity_ms = now;
    } else if (StrEqA(msg->event, "PreInvocation") || StrEqA(msg->event, "PreToolUse")) {
        bool isTyping = StrEqA(msg->event, "PreToolUse");
        int idx = FindOrAllocSession(src, cid, true);
        if (idx >= 0) {
            g_sessions[idx].kind = isTyping ? SESSION_TYPING : SESSION_THINKING;
            g_sessions[idx].last_seen_ms = now;
        }
        CatInstance *target = g_multi_cat ? FindCatBySession(src, cid) : &g_cats[0];
        if (!target && g_multi_cat) {
            if (!g_cats[0].bound) {
                target = &g_cats[0];
                target->bound = true;
                CopyStrSafeA(target->bound_src, MAX_SRC_LEN, src);
                CopyStrSafeA(target->bound_cid, MAX_CID_LEN, cid);
            } else {
                target = SpawnCloneCat(src, cid);
            }
        }
        if (target) {
            target->last_activity_ms = now;
            target->despawn_when_idle = false;
            if (target->busy_start_ms == 0) target->busy_start_ms = now;
        }
    } else if (StrEqA(msg->event, "Stop")) {
        int idx = FindOrAllocSession(src, cid, false);
        if (idx >= 0) g_sessions[idx].active = false;
        bool isHappy = StrEqA(msg->reason, "NO_TOOL_CALL");

        if (g_multi_cat) {
            CatInstance *c = FindCatBySession(src, cid);
            if (c) {
                c->bound = false;
                c->last_activity_ms = now;
                bool longDone = false;
                if (c->busy_start_ms > 0) {
                    if (g_long_task_sec > 0 && (now - c->busy_start_ms) >= (ULONGLONG)g_long_task_sec * 1000ULL) {
                        longDone = true;
                    }
                    c->busy_start_ms = 0;
                }
                if (isHappy) {
                    c->happy_until_ms = now + 6000ULL;
                    CopyStrSafeA(c->happy_src, MAX_SRC_LEN, src);
                } else if (!c->is_primary && longDone) {
                    c->happy_until_ms = now + 1200ULL;
                }
                if (!c->is_primary) c->despawn_when_idle = true;
                if (longDone) celebrateCat = c;
            }
        } else {
            CatInstance *p = &g_cats[0];
            p->last_activity_ms = now;
            bool anyActive = false;
            for (int i = 0; i < MAX_SESSIONS; ++i) {
                if (g_sessions[i].active) { anyActive = true; break; }
            }
            if (!anyActive && p->busy_start_ms > 0) {
                if (g_long_task_sec > 0 && (now - p->busy_start_ms) >= (ULONGLONG)g_long_task_sec * 1000ULL) {
                    celebrateCat = p;
                }
                p->busy_start_ms = 0;
            }
            if (isHappy) {
                p->happy_until_ms = now + 6000ULL;
                CopyStrSafeA(p->happy_src, MAX_SRC_LEN, src);
            }
        }
    }

    RecomputeState();
    if (celebrateCat && celebrateCat->used && g_visible && celebrateCat->phys_mode == PHYS_NONE) {
        StartBounce(celebrateCat, true);
        SpawnParticleBurst(celebrateCat, PT_STAR, 4);
        RenderCatFrame(celebrateCat);
    }
}

/* ============================================================================
 * Minimal Top-Level JSON String Parser & Winsock2 Server Thread
 * ============================================================================ */

static bool ExtractJsonString(const char *json, size_t len, const char *key, char *out, size_t out_cap) {
    size_t klen = StrLenA(key);
    size_t i = 0;
    int depth = 0;
    bool inStr = false, esc = false;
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
                            if (o + 1 < out_cap) out[o++] = (vc == 'n' || vc == 'r' || vc == 't') ? ' ' : vc;
                        } else if (vc == '\\') ves = true;
                        else if (vc == '"') break;
                        else if (o + 1 < out_cap) out[o++] = vc;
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
    if (ls == INVALID_SOCKET) { WSACleanup(); return 1; }

    int yes = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, (const char *)&yes, sizeof(yes));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons((u_short)g_port);

    if (bind(ls, (struct sockaddr *)&addr, sizeof(addr)) == SOCKET_ERROR ||
        listen(ls, 16) == SOCKET_ERROR) {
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
                } else break;
            }
        }

        if (total > 0) {
            buf[total] = '\0';
            if (StrStartsWithA(buf, "GET /status")) {
                char jcopy[448];
                AcquireSRWLockShared(&g_status_lock);
                CopyStrSafeA(jcopy, sizeof(jcopy), g_status_json);
                ReleaseSRWLockShared(&g_status_lock);
                char resp[640];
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

            bool isHttp = StrStartsWithA(buf, "POST ") || StrStartsWithA(buf, "GET ");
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
                if (!ExtractJsonString(json, jlen, "event", msg->event, MAX_EVENT_LEN))
                    ExtractJsonString(json, jlen, "hookEventName", msg->event, MAX_EVENT_LEN);
                if (!ExtractJsonString(json, jlen, "cid", msg->cid, MAX_CID_LEN))
                    ExtractJsonString(json, jlen, "conversationId", msg->cid, MAX_CID_LEN);
                if (!ExtractJsonString(json, jlen, "reason", msg->reason, MAX_REASON_LEN))
                    ExtractJsonString(json, jlen, "terminationReason", msg->reason, MAX_REASON_LEN);
                ExtractJsonString(json, jlen, "src", msg->src, MAX_SRC_LEN);

                if (msg->event[0] && g_cats[0].hwnd) {
                    if (!PostMessageW(g_cats[0].hwnd, WM_APP_HOOK_EVENT, 0, (LPARAM)msg)) {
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
 * Custom Rounded Context Menu (Root + Clean 2-Level Submenus)
 * ============================================================================ */

static bool ScaleEq(float a, float b) {
    float d = a - b;
    return (d < 0.0f ? -d : d) < 0.02f;
}

static void AddMenuItem(MenuState *ms, UINT id, const wchar_t *label, unsigned int flags, bool checked) {
    if (ms->count >= MAX_MENU_ITEMS) return;
    MenuItem *it = &ms->items[ms->count++];
    it->id = id;
    CopyStrSafeW(it->label, 64, label ? label : L"");
    it->flags = flags;
    it->checked = checked;
    memset(&it->rc, 0, sizeof(it->rc));
}

static void LayoutMenu(MenuState *ms, HWND hwnd) {
    UINT dpi = ms->dpi ? ms->dpi : 96;
    int pad = DpiPx(dpi, 6);
    int rowH = DpiPx(dpi, 30);
    int hdrH = DpiPx(dpi, 32);
    int sepH = DpiPx(dpi, 9);
    int minW = DpiPx(dpi, ms->is_sub ? 148 : 204);

    HDC hdc = GetDC(hwnd);
    HFONT fNorm = CreateUiFont(dpi, 9, false);
    HFONT fBold = CreateUiFont(dpi, 9, true);
    int maxTextW = 0;
    for (int i = 0; i < ms->count; ++i) {
        MenuItem *it = &ms->items[i];
        if (it->flags & MIF_SEP) continue;
        HGDIOBJ oldF = SelectObject(hdc, (it->flags & MIF_HEADER) ? fBold : fNorm);
        SIZE sz = { 0, 0 };
        GetTextExtentPoint32W(hdc, it->label, lstrlenW(it->label), &sz);
        SelectObject(hdc, oldF);
        if (sz.cx > maxTextW) maxTextW = sz.cx;
    }
    if (fNorm) DeleteObject(fNorm);
    if (fBold) DeleteObject(fBold);
    ReleaseDC(hwnd, hdc);

    int w = maxTextW + DpiPx(dpi, 56);
    if (w < minW) w = minW;

    int y = pad;
    for (int i = 0; i < ms->count; ++i) {
        MenuItem *it = &ms->items[i];
        int h = (it->flags & MIF_SEP) ? sepH : ((it->flags & MIF_HEADER) ? hdrH : rowH);
        it->rc.left = pad;
        it->rc.top = y;
        it->rc.right = w - pad;
        it->rc.bottom = y + h;
        y += h;
    }
    ms->win_w = w;
    ms->win_h = y + pad;
}

static void CloseCustomMenu(void) {
    if (g_submenu_hwnd && g_submenu_open) {
        ShowWindow(g_submenu_hwnd, SW_HIDE);
        g_submenu_open = false;
    }
    if (g_menu_hwnd && g_menu_open) {
        ShowWindow(g_menu_hwnd, SW_HIDE);
        g_menu_open = false;
    }
    g_menu_root.open_sub_id = 0;
    g_menu_root.hover_idx = -1;
    g_menu_sub.hover_idx = -1;
    g_menu_cat = NULL;
}

static void OpenSubmenu(int parentIdx) {
    if (!g_submenu_hwnd || parentIdx < 0 || parentIdx >= g_menu_root.count) return;
    MenuItem *pit = &g_menu_root.items[parentIdx];
    UINT subId = pit->id;
    if (g_submenu_open && g_menu_root.open_sub_id == subId) return;

    CatInstance *cat = g_menu_cat ? g_menu_cat : &g_cats[0];
    memset(&g_menu_sub, 0, sizeof(g_menu_sub));
    g_menu_sub.is_sub = true;
    g_menu_sub.hover_idx = -1;
    g_menu_sub.dpi = g_menu_root.dpi;
    g_menu_sub.dark = g_menu_root.dark;

    if (subId == IDM_SUB_APPEARANCE) {
        AddMenuItem(&g_menu_sub, IDM_TOGGLE_TOPMOST,      L"始终置顶",     MIF_CHECK, g_topmost);
        AddMenuItem(&g_menu_sub, IDM_TOGGLE_CLICKTHROUGH, L"鼠标穿透",     MIF_CHECK, g_clickthrough);
        AddMenuItem(&g_menu_sub, IDM_TOGGLE_GRAVITY,      L"重力落回底边", MIF_CHECK, g_gravity_drop);
        AddMenuItem(&g_menu_sub, IDM_TOGGLE_FLIP,         L"水平翻转",     MIF_CHECK, cat->flip_x);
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
    } else {
        return;
    }

    LayoutMenu(&g_menu_sub, g_submenu_hwnd);
    RECT prc;
    GetWindowRect(g_menu_hwnd, &prc);
    int gap = DpiPx(g_menu_sub.dpi, 4);
    int sx = prc.right + gap;
    int sy = prc.top + pit->rc.top - DpiPx(g_menu_sub.dpi, 6);

    HMONITOR hMon = MonitorFromRect(&prc, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi;
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(hMon, &mi)) {
        if (sx + g_menu_sub.win_w > mi.rcWork.right - 4) sx = prc.left - g_menu_sub.win_w - gap;
        if (sx < mi.rcWork.left + 4) sx = mi.rcWork.left + 4;
        if (sy + g_menu_sub.win_h > mi.rcWork.bottom - 4) sy = mi.rcWork.bottom - g_menu_sub.win_h - 4;
        if (sy < mi.rcWork.top + 4) sy = mi.rcWork.top + 4;
    }

    ThemeColors tc;
    GetThemeColors(g_menu_sub.dark, &tc);
    g_menu_sub.use_dwm = ApplyRoundedStyle(g_submenu_hwnd, tc.border,
                                           g_menu_sub.win_w, g_menu_sub.win_h, DpiPx(g_menu_sub.dpi, 10));
    SetWindowPos(g_submenu_hwnd, HWND_TOPMOST, sx, sy, g_menu_sub.win_w, g_menu_sub.win_h,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    ShowWindow(g_submenu_hwnd, SW_SHOWNOACTIVATE);
    InvalidateRect(g_submenu_hwnd, NULL, TRUE);
    UpdateWindow(g_submenu_hwnd);
    g_menu_root.open_sub_id = subId;
    g_submenu_open = true;
}

static void ExecuteMenuCommand(UINT cmd, CatInstance *targetCat) {
    CatInstance *cat = (targetCat && targetCat->used) ? targetCat : &g_cats[0];
    switch (cmd) {
        case IDM_TOGGLE_VISIBLE:
            if (g_visible) HideToTray();
            else ShowFromTray();
            RecomputeState();
            break;
        case IDM_TOGGLE_MULTICAT:
            g_multi_cat = !g_multi_cat;
            SaveConfig();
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
            if (g_gravity_drop && g_visible) {
                for (int i = 0; i < MAX_CATS; ++i) {
                    CatInstance *c = &g_cats[i];
                    if (!c->used || !c->hwnd || c->phys_mode != PHYS_NONE) continue;
                    RECT rc = { c->win_x, c->win_y, c->win_x + c->buf_w, c->win_y + c->buf_h };
                    HMONITOR hMon = MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST);
                    MONITORINFO mi;
                    mi.cbSize = sizeof(mi);
                    if (GetMonitorInfoW(hMon, &mi)) {
                        int groundY = mi.rcWork.bottom - c->buf_h;
                        if (c->win_y < groundY - 4) {
                            c->phys_mode = PHYS_FALLING;
                            c->fall_x = (float)c->win_x;
                            c->fall_y = (float)c->win_y;
                            c->fall_vx = 0.0f;
                            c->fall_vy = 0.0f;
                            c->fall_ground_y = groundY;
                            c->fall_last_ms = GetTickCount64();
                            c->cur_state = PET_STATE_FALLING;
                            c->frame_idx = 0;
                            RecomputeState();
                            RenderCatFrame(c);
                            ScheduleAnimTimer(c);
                            SetTimer(c->hwnd, TIMER_PHYSICS, 16, NULL);
                        }
                    }
                }
            }
            break;
        case IDM_TOGGLE_FLIP:
            cat->flip_x = !cat->flip_x;
            if (cat->is_primary) SaveConfig();
            if (g_visible) RenderCatFrame(cat);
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
        case IDM_THEME_LIGHT:      g_theme_mode = THEME_LIGHT; SaveConfig(); RecomputeState(); break;
        case IDM_THEME_DARK:       g_theme_mode = THEME_DARK;  SaveConfig(); RecomputeState(); break;
        case IDM_THEME_AUTO:       g_theme_mode = THEME_AUTO;  SaveConfig(); RecomputeState(); break;
        case IDM_EXIT:             if (g_cats[0].hwnd) DestroyWindow(g_cats[0].hwnd); break;
    }
}

static void ShowCustomMenu(CatInstance *cat) {
    HideCustomTip();
    CloseCustomMenu();
    if (!g_menu_hwnd) return;
    CatInstance *c = (cat && cat->used) ? cat : &g_cats[0];
    g_menu_cat = c;

    memset(&g_menu_root, 0, sizeof(g_menu_root));
    g_menu_root.is_sub = false;
    g_menu_root.hover_idx = -1;
    g_menu_root.dpi = c->dpi ? c->dpi : 96;
    g_menu_root.dark = IsDarkThemeActive();
    g_menu_root.header_dot = StateDotColor(c->cur_state);

    wchar_t hdr[80];
    int catCnt = CountActiveCats();
    if (catCnt > 1 && c->is_primary) wsprintfW(hdr, L"%s · %d只猫", StateLabelZh(c->cur_state), catCnt);
    else CopyStrSafeW(hdr, 80, c->tip_text);

    AddMenuItem(&g_menu_root, IDM_HEADER,          hdr,                                   MIF_HEADER,  false);
    AddMenuItem(&g_menu_root, 0,                   NULL,                                  MIF_SEP,     false);
    AddMenuItem(&g_menu_root, IDM_TOGGLE_VISIBLE,  g_visible ? L"隐藏到托盘" : L"显示桌宠", 0,           false);
    AddMenuItem(&g_menu_root, IDM_TOGGLE_MULTICAT, L"多猫模式（按会话分身）",              MIF_CHECK,   g_multi_cat);
    AddMenuItem(&g_menu_root, 0,                   NULL,                                  MIF_SEP,     false);
    AddMenuItem(&g_menu_root, IDM_SUB_APPEARANCE,  L"外观与物理",                          MIF_SUBMENU, false);
    AddMenuItem(&g_menu_root, IDM_SUB_PREVIEW,     L"状态预览",                            MIF_SUBMENU, false);
    AddMenuItem(&g_menu_root, 0,                   NULL,                                  MIF_SEP,     false);
    AddMenuItem(&g_menu_root, IDM_TOGGLE_AUTORUN,  L"开机自启",                            MIF_CHECK,   IsAutorunEnabled());
    AddMenuItem(&g_menu_root, IDM_EXIT,            L"退出",                                MIF_DANGER,  false);

    LayoutMenu(&g_menu_root, g_menu_hwnd);

    POINT pt;
    GetCursorPos(&pt);
    int mx = pt.x, my = pt.y;
    RECT ptRc = { pt.x, pt.y, pt.x + 1, pt.y + 1 };
    HMONITOR hMon = MonitorFromRect(&ptRc, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi;
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(hMon, &mi)) {
        if (mx + g_menu_root.win_w > mi.rcWork.right - 4) mx = pt.x - g_menu_root.win_w;
        if (my + g_menu_root.win_h > mi.rcWork.bottom - 4) my = pt.y - g_menu_root.win_h;
        if (mx < mi.rcWork.left + 4) mx = mi.rcWork.left + 4;
        if (my < mi.rcWork.top + 4) my = mi.rcWork.top + 4;
    }

    ThemeColors tc;
    GetThemeColors(g_menu_root.dark, &tc);
    g_menu_root.use_dwm = ApplyRoundedStyle(g_menu_hwnd, tc.border,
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
            RECT rc;
            GetClientRect(hwnd, &rc);
            UINT dpi = ms->dpi ? ms->dpi : 96;
            ThemeColors tc;
            GetThemeColors(ms->dark, &tc);

            HBRUSH bgBr = CreateSolidBrush(tc.bg);
            FillRect(hdc, &rc, bgBr);
            DeleteObject(bgBr);

            if (!ms->use_dwm) {
                HPEN bpen = CreatePen(PS_SOLID, 1, tc.border);
                HGDIOBJ op = SelectObject(hdc, bpen);
                HGDIOBJ ob = SelectObject(hdc, GetStockObject(NULL_BRUSH));
                int rr = DpiPx(dpi, 16);
                RoundRect(hdc, 0, 0, rc.right, rc.bottom, rr, rr);
                SelectObject(hdc, ob);
                SelectObject(hdc, op);
                DeleteObject(bpen);
            }

            HFONT fNorm = CreateUiFont(dpi, 9, false);
            HFONT fBold = CreateUiFont(dpi, 9, true);
            SetBkMode(hdc, TRANSPARENT);
            int hlR = DpiPx(dpi, 10);

            for (int i = 0; i < ms->count; ++i) {
                MenuItem *it = &ms->items[i];
                if (it->flags & MIF_SEP) {
                    int sy = (it->rc.top + it->rc.bottom) / 2;
                    HPEN dp = CreatePen(PS_SOLID, 1, tc.divider);
                    HGDIOBJ op = SelectObject(hdc, dp);
                    MoveToEx(hdc, it->rc.left + DpiPx(dpi, 8), sy, NULL);
                    LineTo(hdc, it->rc.right - DpiPx(dpi, 8), sy);
                    SelectObject(hdc, op);
                    DeleteObject(dp);
                    continue;
                }

                bool hot = (i == ms->hover_idx) || (!isSub && (it->flags & MIF_SUBMENU) && it->id == ms->open_sub_id && g_submenu_open);
                if (hot && !(it->flags & MIF_HEADER)) {
                    COLORREF hc = (it->flags & MIF_DANGER) ? tc.danger_bg : tc.hover;
                    HBRUSH hb = CreateSolidBrush(hc);
                    HPEN hp = CreatePen(PS_SOLID, 1, hc);
                    HGDIOBJ ob = SelectObject(hdc, hb);
                    HGDIOBJ op = SelectObject(hdc, hp);
                    RoundRect(hdc, it->rc.left, it->rc.top + 1, it->rc.right, it->rc.bottom - 1, hlR, hlR);
                    SelectObject(hdc, op);
                    SelectObject(hdc, ob);
                    DeleteObject(hp);
                    DeleteObject(hb);
                }

                int cy = (it->rc.top + it->rc.bottom) / 2;
                int txL = it->rc.left + DpiPx(dpi, 12);
                if (it->flags & MIF_HEADER) {
                    DrawDot(hdc, txL + DpiPx(dpi, 4), cy, DpiPx(dpi, 4), ms->header_dot);
                    txL += DpiPx(dpi, 16);
                    HGDIOBJ of = SelectObject(hdc, fBold);
                    SetTextColor(hdc, tc.muted);
                    RECT tr = { txL, it->rc.top, it->rc.right - DpiPx(dpi, 10), it->rc.bottom };
                    DrawTextW(hdc, it->label, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
                    SelectObject(hdc, of);
                    continue;
                }

                HGDIOBJ of = SelectObject(hdc, fNorm);
                COLORREF fg = (hot && (it->flags & MIF_DANGER)) ? tc.danger_text : tc.text;
                SetTextColor(hdc, fg);
                RECT tr = { txL, it->rc.top, it->rc.right - DpiPx(dpi, 26), it->rc.bottom };
                DrawTextW(hdc, it->label, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

                if (it->flags & MIF_SUBMENU) {
                    SetTextColor(hdc, tc.muted);
                    RECT ar = { it->rc.right - DpiPx(dpi, 20), it->rc.top, it->rc.right - DpiPx(dpi, 8), it->rc.bottom };
                    DrawTextW(hdc, L"›", -1, &ar, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                } else if ((it->flags & MIF_CHECK) && it->checked) {
                    SetTextColor(hdc, tc.accent);
                    RECT cr = { it->rc.right - DpiPx(dpi, 22), it->rc.top, it->rc.right - DpiPx(dpi, 8), it->rc.bottom };
                    DrawTextW(hdc, L"✓", -1, &cr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                } else if ((it->flags & MIF_RADIO) && it->checked) {
                    DrawDot(hdc, it->rc.right - DpiPx(dpi, 15), cy, DpiPx(dpi, 3), tc.accent);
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
                if ((it->flags & (MIF_SEP | MIF_HEADER)) == 0 && PtInRect(&it->rc, pt)) { hit = i; break; }
            }
            if (hit != ms->hover_idx) {
                ms->hover_idx = hit;
                InvalidateRect(hwnd, NULL, FALSE);
                if (!isSub) {
                    if (hit >= 0 && (ms->items[hit].flags & MIF_SUBMENU)) {
                        OpenSubmenu(hit);
                    } else if (hit >= 0 && g_submenu_open) {
                        ShowWindow(g_submenu_hwnd, SW_HIDE);
                        g_submenu_open = false;
                        g_menu_root.open_sub_id = 0;
                    }
                }
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            POINT pt = { (int)(short)LOWORD(lParam), (int)(short)HIWORD(lParam) };
            for (int i = 0; i < ms->count; ++i) {
                MenuItem *it = &ms->items[i];
                if ((it->flags & (MIF_SEP | MIF_HEADER | MIF_SUBMENU)) == 0 && PtInRect(&it->rc, pt)) {
                    UINT cmd = it->id;
                    CatInstance *cat = g_menu_cat;
                    CloseCustomMenu();
                    ExecuteMenuCommand(cmd, cat);
                    return 0;
                }
            }
            return 0;
        }

        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) { CloseCustomMenu(); return 0; }
            break;

        case WM_ACTIVATE:
            if (!isSub && LOWORD(wParam) == WA_INACTIVE && (HWND)lParam != g_submenu_hwnd) {
                CloseCustomMenu();
            }
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

/* ============================================================================
 * Per-Cat Physics & Window Procedure
 * ============================================================================ */

static void GetScruffOffsetPx(CatInstance *cat, int *ox, int *oy) {
    float renderScale = g_scale * ((float)cat->dpi / 96.0f);
    *ox = (int)((PET_SCRUFF_STAGE_X + STAGE_PAD_LEFT) * renderScale + 0.5f);
    *oy = (int)((PET_SCRUFF_STAGE_Y + STAGE_PAD_TOP) * renderScale + 0.5f);
}

static void UpdatePickedPositionFromCursor(CatInstance *cat) {
    POINT pt;
    GetCursorPos(&pt);
    ULONGLONG now = GetTickCount64();
    int slot = cat->vel_idx;
    if (cat->vel_cnt > 0) {
        int lastIdx = (cat->vel_idx + VEL_HIST_N - 1) % VEL_HIST_N;
        if (now - cat->vel_hist[lastIdx].t_ms < 8ULL) slot = lastIdx;
    }
    cat->vel_hist[slot].pt = pt;
    cat->vel_hist[slot].t_ms = now;
    if (slot == cat->vel_idx) {
        cat->vel_idx = (cat->vel_idx + 1) % VEL_HIST_N;
        if (cat->vel_cnt < VEL_HIST_N) cat->vel_cnt++;
    }

    int dxC = pt.x - cat->drag_start_cursor.x;
    int dyC = pt.y - cat->drag_start_cursor.y;
    cat->last_drag_dx = dxC;
    cat->last_drag_dy = dyC;

    int sx = 0, sy = 0;
    GetScruffOffsetPx(cat, &sx, &sy);
    int targetX = pt.x - sx;
    int targetY = pt.y - sy;

    int snapX = (int)(30.0f * (float)cat->dpi / 96.0f + 0.5f);
    int downDeadzone = (int)(24.0f * (float)cat->dpi / 96.0f + 0.5f);
    int adx = dxC < 0 ? -dxC : dxC;
    if (cat->in_place_locked && (adx > snapX || dyC > downDeadzone)) cat->in_place_locked = false;
    bool keepFloor = cat->in_place_locked;
    if (keepFloor && targetY > cat->grab_orig_y) targetY = cat->grab_orig_y;

    float remain = 0.0f;
    if (cat->grab_gliding) {
        ULONGLONG elapsed = now - cat->grab_start_ms;
        if (elapsed >= GRAB_GLIDE_DURATION_MS) {
            cat->grab_gliding = false;
            if (cat->hwnd) KillTimer(cat->hwnd, TIMER_PHYSICS);
        } else {
            float t = (float)elapsed / (float)GRAB_GLIDE_DURATION_MS;
            float inv = 1.0f - t;
            remain = inv * inv * inv;
        }
    }

    cat->win_x = targetX + (int)((float)cat->grab_off_x * remain);
    cat->win_y = targetY + (int)((float)cat->grab_off_y * remain);
    if (keepFloor && cat->win_y > cat->grab_orig_y) cat->win_y = cat->grab_orig_y;
    ClampToMonitor(&cat->win_x, &cat->win_y, cat->buf_w, cat->buf_h);

    SetWindowPos(cat->hwnd, NULL, cat->win_x, cat->win_y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    UpdateDropShadow(cat);
}

static void ComputeReleaseVelocity(CatInstance *cat, float *outVx, float *outVy) {
    *outVx = 0.0f;
    *outVy = 0.0f;
    if (cat->vel_cnt < 2) return;
    int newestIdx = (cat->vel_idx + VEL_HIST_N - 1) % VEL_HIST_N;
    VelSample newest = cat->vel_hist[newestIdx];
    if (GetTickCount64() - newest.t_ms > 120ULL) return;

    VelSample older = newest;
    bool found = false;
    for (int i = 1; i < cat->vel_cnt; ++i) {
        int idx = (newestIdx + VEL_HIST_N - i) % VEL_HIST_N;
        VelSample s = cat->vel_hist[idx];
        ULONGLONG dtMs = newest.t_ms - s.t_ms;
        if (dtMs <= 140ULL && dtMs >= 8ULL) { older = s; found = true; }
    }
    if (!found) return;
    float dt = (float)(newest.t_ms - older.t_ms) * 0.001f;
    *outVx = (float)(newest.pt.x - older.pt.x) / dt;
    *outVy = (float)(newest.pt.y - older.pt.y) / dt;
}

static void EnterLandingState(CatInstance *cat) {
    HideDropShadow(cat);
    SetWindowPos(cat->hwnd, NULL, cat->win_x, cat->win_y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    cat->phys_mode = PHYS_LANDING;
    cat->cur_state = PET_STATE_FALLING;
    cat->frame_idx = (uint16_t)PET_FALL_AIR_FRAMES;
    if (cat->frame_idx >= g_pet_frame_counts[PET_STATE_FALLING]) cat->frame_idx = 0;
    StartBounce(cat, true);
    RecomputeState();
    RenderCatFrame(cat);
    ScheduleAnimTimer(cat);
    if (cat->is_primary) SaveConfig();
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        CREATESTRUCTW *cs = (CREATESTRUCTW *)lParam;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
        return TRUE;
    }
    if (msg == g_msgTaskbarCreated && g_msgTaskbarCreated != 0) {
        AddOrUpdateTrayIcon(true);
        return 0;
    }

    CatInstance *cat = (CatInstance *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if (!cat) return DefWindowProcW(hwnd, msg, wParam, lParam);

    switch (msg) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;

        case WM_LBUTTONDOWN:
            HideCustomTip();
            CloseCustomMenu();
            cat->mouse_down = true;
            cat->dragging = false;
            cat->grab_gliding = false;
            GetCursorPos(&cat->drag_start_cursor);
            cat->grab_orig_x = cat->win_x;
            cat->grab_orig_y = cat->win_y;
            cat->last_drag_dx = 0;
            cat->last_drag_dy = 0;
            cat->in_place_locked = !g_gravity_drop;
            cat->vel_hist[0].pt = cat->drag_start_cursor;
            cat->vel_hist[0].t_ms = GetTickCount64();
            cat->vel_idx = 1;
            cat->vel_cnt = 1;
            SetCapture(hwnd);
            return 0;

        case WM_MOUSEMOVE:
            if (cat->mouse_down) {
                POINT pt;
                GetCursorPos(&pt);
                int dx = pt.x - cat->drag_start_cursor.x;
                int dy = pt.y - cat->drag_start_cursor.y;
                if (!cat->dragging && (dx * dx + dy * dy >= 25)) {
                    cat->dragging = true;
                    cat->tracking_mouse = false;
                    cat->bouncing = false;
                    cat->landing_bounce = false;
                    KillTimer(hwnd, TIMER_BOUNCE);
                    KillTimer(hwnd, TIMER_PHYSICS);
                    cat->phys_mode = PHYS_PICKED;
                    int sx = 0, sy = 0;
                    GetScruffOffsetPx(cat, &sx, &sy);
                    cat->grab_off_x = cat->win_x - (pt.x - sx);
                    cat->grab_off_y = cat->win_y - (pt.y - sy);
                    cat->grab_start_ms = GetTickCount64();
                    cat->grab_gliding = true;
                    RecomputeState();
                    UpdatePickedPositionFromCursor(cat);
                    SetTimer(hwnd, TIMER_PHYSICS, 16, NULL);
                } else if (cat->dragging) {
                    UpdatePickedPositionFromCursor(cat);
                }
            } else {
                if (!cat->tracking_mouse) {
                    TRACKMOUSEEVENT tme = { sizeof(tme), TME_HOVER | TME_LEAVE, hwnd, 250 };
                    if (TrackMouseEvent(&tme)) cat->tracking_mouse = true;
                }
                if (g_visible && cat->phys_mode == PHYS_NONE && cat->cur_state != PET_STATE_SLEEPING) {
                    int lx = (int)(short)LOWORD(lParam);
                    int ly = (int)(short)HIWORD(lParam);
                    if (ly <= (cat->buf_h * 5) / 6) {
                        ULONGLONG now = GetTickCount64();
                        if (cat->pet_last_ms == 0 || (now - cat->pet_last_ms) > 550ULL) {
                            cat->pet_reversals = 0; cat->pet_dir = 0; cat->pet_accum_dx = 0;
                            cat->pet_last_x = lx; cat->pet_last_ms = now;
                        } else {
                            cat->pet_accum_dx += (lx - cat->pet_last_x);
                            cat->pet_last_x = lx; cat->pet_last_ms = now;
                            int rubThresh = DpiPx(cat->dpi, 10);
                            if (rubThresh < 6) rubThresh = 6;
                            if (cat->pet_accum_dx >= rubThresh || cat->pet_accum_dx <= -rubThresh) {
                                int dir = (cat->pet_accum_dx > 0) ? 1 : -1;
                                if (cat->pet_dir != 0 && dir != cat->pet_dir) cat->pet_reversals++;
                                cat->pet_dir = dir; cat->pet_accum_dx = 0;
                            }
                            if (cat->pet_reversals >= 3 && now >= cat->pet_cooldown_until_ms) {
                                cat->pet_reversals = 0; cat->pet_dir = 0; cat->pet_accum_dx = 0;
                                cat->pet_cooldown_until_ms = now + 2200ULL;
                                cat->last_activity_ms = now;
                                if (g_preview_state < 0) {
                                    if (now >= cat->happy_until_ms) cat->happy_src[0] = '\0';
                                    if (cat->happy_until_ms < now + 3000ULL) cat->happy_until_ms = now + 3000ULL;
                                }
                                RecomputeState();
                                SpawnParticleBurst(cat, PT_HEART, 3);
                                StartBounce(cat, false);
                            }
                        }
                    }
                }
            }
            return 0;

        case WM_LBUTTONUP:
            if (cat->mouse_down) {
                cat->mouse_down = false;
                ReleaseCapture();
                if (cat->dragging) {
                    cat->dragging = false;
                    cat->grab_gliding = false;
                    KillTimer(hwnd, TIMER_PHYSICS);
                    int targetX = cat->win_x, targetY = cat->win_y;
                    ComputeLandingTarget(cat, cat->win_x, cat->win_y, &targetX, &targetY);
                    cat->win_x = targetX;
                    float rvx = 0.0f, rvy = 0.0f;
                    ComputeReleaseVelocity(cat, &rvx, &rvy);
                    float dpiScale = (float)cat->dpi / 96.0f;

                    bool startedSlide = false;
                    if (!g_gravity_drop && !cat->in_place_locked) {
                        float minFlick = 220.0f * dpiScale;
                        if (rvx * rvx + rvy * rvy > minFlick * minFlick) {
                            rvx *= 0.90f; rvy *= 0.90f;
                            float maxS = 1500.0f * dpiScale;
                            if (rvx > maxS) rvx = maxS; else if (rvx < -maxS) rvx = -maxS;
                            if (rvy > maxS) rvy = maxS; else if (rvy < -maxS) rvy = -maxS;
                            cat->phys_mode = PHYS_SLIDING;
                            cat->fall_x = (float)cat->win_x; cat->fall_y = (float)cat->win_y;
                            cat->fall_vx = rvx; cat->fall_vy = rvy;
                            cat->fall_last_ms = GetTickCount64();
                            cat->cur_state = PET_STATE_FALLING; cat->frame_idx = 0;
                            HideDropShadow(cat);
                            RecomputeState(); RenderCatFrame(cat); ScheduleAnimTimer(cat);
                            SetTimer(hwnd, TIMER_PHYSICS, 16, NULL);
                            startedSlide = true;
                        }
                    }
                    if (!startedSlide) {
                        if (g_gravity_drop) {
                            bool tossed = (rvx > 120.0f * dpiScale || rvx < -120.0f * dpiScale || rvy < -150.0f * dpiScale);
                            float maxVx = 1700.0f * dpiScale;
                            if (rvx > maxVx) rvx = maxVx; else if (rvx < -maxVx) rvx = -maxVx;
                            if (rvy < -1250.0f * dpiScale) rvy = -1250.0f * dpiScale;
                            if (rvy > 700.0f * dpiScale) rvy = 700.0f * dpiScale;
                            if (cat->win_y < targetY - 2 || tossed) {
                                cat->phys_mode = PHYS_FALLING;
                                cat->fall_x = (float)cat->win_x; cat->fall_y = (float)cat->win_y;
                                cat->fall_vx = tossed ? rvx : 0.0f; cat->fall_vy = tossed ? rvy : 0.0f;
                                cat->fall_ground_y = targetY; cat->fall_last_ms = GetTickCount64();
                                cat->cur_state = PET_STATE_FALLING; cat->frame_idx = 0;
                                RecomputeState(); RenderCatFrame(cat); UpdateDropShadow(cat); ScheduleAnimTimer(cat);
                                SetTimer(hwnd, TIMER_PHYSICS, 16, NULL);
                            } else EnterLandingState(cat);
                        } else if (cat->win_y < targetY - 2) {
                            cat->phys_mode = PHYS_FALLING;
                            cat->fall_x = (float)cat->win_x; cat->fall_y = (float)cat->win_y;
                            cat->fall_vx = 0.0f; cat->fall_vy = 0.0f;
                            cat->fall_ground_y = targetY; cat->fall_last_ms = GetTickCount64();
                            cat->cur_state = PET_STATE_FALLING; cat->frame_idx = 0;
                            RecomputeState(); RenderCatFrame(cat); UpdateDropShadow(cat); ScheduleAnimTimer(cat);
                            SetTimer(hwnd, TIMER_PHYSICS, 16, NULL);
                        } else EnterLandingState(cat);
                    }
                } else if (cat->cur_state == PET_STATE_SLEEPING && cat->phys_mode == PHYS_NONE) {
                    ULONGLONG now = GetTickCount64();
                    if (cat->wake_clicks_needed < WAKE_CLICKS_MIN || cat->wake_clicks_needed > WAKE_CLICKS_MAX) {
                        cat->wake_clicks_needed = RollWakeClicks();
                    }
                    if (cat->wake_click_count > 0 && (now - cat->wake_last_click_ms) > WAKE_CLICK_WINDOW_MS) {
                        cat->wake_click_count = 0;
                    }
                    cat->wake_last_click_ms = now;
                    cat->wake_click_count++;
                    if (cat->wake_click_count >= cat->wake_clicks_needed) {
                        cat->wake_click_count = 0; cat->wake_clicks_needed = 0;
                        cat->last_activity_ms = now;
                        if (g_preview_state == PET_STATE_SLEEPING) g_preview_state = -1;
                        RecomputeState();
                        StartBounce(cat, true);
                        SpawnParticleBurst(cat, PT_STAR, 3);
                        RenderCatFrame(cat);
                    } else StartBounce(cat, false);
                } else StartBounce(cat, false);
            }
            return 0;

        case WM_RBUTTONUP:
            ShowCustomMenu(cat);
            return 0;

        case WM_MOUSEHOVER:
            if (!cat->dragging && !g_menu_open) ShowCustomTip(cat);
            return 0;

        case WM_MOUSELEAVE:
            cat->tracking_mouse = false;
            if (g_tip_cat == cat) HideCustomTip();
            return 0;

        case WM_TIMER:
            if (wParam == TIMER_ANIM) {
                KillTimer(hwnd, TIMER_ANIM);
                if (g_visible) {
                    if (cat->phys_mode == PHYS_FALLING || cat->phys_mode == PHYS_SLIDING) {
                        uint16_t airN = (uint16_t)PET_FALL_AIR_FRAMES;
                        if (airN > g_pet_frame_counts[PET_STATE_FALLING]) airN = g_pet_frame_counts[PET_STATE_FALLING];
                        cat->frame_idx = (uint16_t)((cat->frame_idx + 1) % airN);
                        RenderCatFrame(cat); ScheduleAnimTimer(cat);
                    } else if (cat->phys_mode == PHYS_LANDING) {
                        uint16_t next = (uint16_t)(cat->frame_idx + 1);
                        if (next >= g_pet_frame_counts[PET_STATE_FALLING]) {
                            cat->phys_mode = PHYS_NONE;
                            RecomputeState(); RenderCatFrame(cat); ScheduleAnimTimer(cat);
                            if (cat->is_primary) SaveConfig();
                        } else {
                            cat->frame_idx = next;
                            RenderCatFrame(cat); ScheduleAnimTimer(cat);
                        }
                    } else {
                        cat->frame_idx = (uint16_t)((cat->frame_idx + 1) % g_pet_frame_counts[cat->cur_state]);
                        if (cat->cur_state == PET_STATE_SLEEPING && cat->phys_mode == PHYS_NONE) {
                            ULONGLONG now = GetTickCount64();
                            if (now - cat->last_zzz_ms >= 1500ULL) {
                                ParticleKind zk = (cat->zzz_toggle++ & 1u) ? PT_ZZZ_L : PT_ZZZ_S;
                                float zx = (float)CANVAS_ANCHOR_X + (cat->flip_x ? -18.0f : 18.0f);
                                float zvx = cat->flip_x ? -9.0f : 9.0f;
                                SpawnParticle(cat, zk, zx, 72.0f, zvx, -20.0f, 1650u);
                                cat->last_zzz_ms = now;
                            }
                        }
                        RenderCatFrame(cat); ScheduleAnimTimer(cat);
                    }
                }
            } else if (wParam == TIMER_PHYSICS) {
                if (g_visible && cat->phys_mode == PHYS_PICKED && cat->grab_gliding) {
                    UpdatePickedPositionFromCursor(cat);
                } else if (g_visible && (cat->phys_mode == PHYS_FALLING || cat->phys_mode == PHYS_SLIDING)) {
                    ULONGLONG now = GetTickCount64();
                    float dt = (float)(now - cat->fall_last_ms) * 0.001f;
                    cat->fall_last_ms = now;
                    if (dt < 0.004f) dt = 0.004f;
                    if (dt > 0.050f) dt = 0.050f;
                    float dpiScale = (float)cat->dpi / 96.0f;

                    bool isFall = (cat->phys_mode == PHYS_FALLING);
                    float damp = 1.0f - (isFall ? 0.35f : 2.6f) * dt;
                    if (damp < (isFall ? 0.0f : 0.2f)) damp = (isFall ? 0.0f : 0.2f);
                    float rest = isFall ? 0.76f : 0.74f;

                    cat->fall_x += cat->fall_vx * dt;
                    cat->fall_vx *= damp;
                    if (isFall) {
                        cat->fall_vy += 2400.0f * dpiScale * dt;
                        float maxVy = 1800.0f * dpiScale;
                        if (cat->fall_vy > maxVy) cat->fall_vy = maxVy;
                    } else {
                        cat->fall_vy *= damp;
                    }
                    cat->fall_y += cat->fall_vy * dt;

                    RECT rcMon = { (int)(cat->fall_x + 0.5f), (int)(cat->fall_y + 0.5f),
                                   (int)(cat->fall_x + 0.5f) + cat->buf_w, (int)(cat->fall_y + 0.5f) + cat->buf_h };
                    HMONITOR hMon = MonitorFromRect(&rcMon, MONITOR_DEFAULTTONEAREST);
                    MONITORINFO mi;
                    mi.cbSize = sizeof(mi);
                    if (GetMonitorInfoW(hMon, &mi)) {
                        const RECT *wa = &mi.rcWork;
                        float maxX = (float)(wa->right - cat->buf_w);
                        float maxY = (float)(wa->bottom - cat->buf_h);
                        if (cat->fall_x < (float)wa->left) {
                            cat->fall_x = (float)wa->left;
                            if (cat->fall_vx < 0.0f) cat->fall_vx = -cat->fall_vx * rest;
                        } else if (cat->fall_x > maxX) {
                            cat->fall_x = maxX;
                            if (cat->fall_vx > 0.0f) cat->fall_vx = -cat->fall_vx * rest;
                        }
                        if (cat->fall_y < (float)wa->top) {
                            cat->fall_y = (float)wa->top;
                            if (cat->fall_vy < 0.0f) cat->fall_vy = -cat->fall_vy * (isFall ? 0.45f : rest);
                        } else if (!isFall && cat->fall_y > maxY) {
                            cat->fall_y = maxY;
                            if (cat->fall_vy > 0.0f) cat->fall_vy = -cat->fall_vy * rest;
                        }
                        if (isFall && g_gravity_drop) cat->fall_ground_y = wa->bottom - cat->buf_h;
                    }

                    cat->win_x = (int)(cat->fall_x + 0.5f);
                    if (isFall) {
                        if (cat->fall_y >= (float)cat->fall_ground_y && cat->fall_vy >= 0.0f) {
                            cat->win_y = cat->fall_ground_y;
                            KillTimer(hwnd, TIMER_PHYSICS);
                            EnterLandingState(cat);
                        } else {
                            cat->win_y = (int)(cat->fall_y + 0.5f);
                            SetWindowPos(hwnd, NULL, cat->win_x, cat->win_y, 0, 0,
                                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                            UpdateDropShadow(cat);
                        }
                    } else {
                        cat->win_y = (int)(cat->fall_y + 0.5f);
                        SetWindowPos(hwnd, NULL, cat->win_x, cat->win_y, 0, 0,
                                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                        float stopV = 45.0f * dpiScale;
                        if (cat->fall_vx * cat->fall_vx + cat->fall_vy * cat->fall_vy < stopV * stopV) {
                            KillTimer(hwnd, TIMER_PHYSICS);
                            EnterLandingState(cat);
                        }
                    }
                } else KillTimer(hwnd, TIMER_PHYSICS);
            } else if (wParam == TIMER_PARTICLES) {
                if (!g_visible) ClearCatParticles(cat);
                else if (CountCatParticles(cat, GetTickCount64()) == 0) {
                    KillTimer(hwnd, TIMER_PARTICLES);
                    RenderCatFrame(cat);
                } else RenderCatFrame(cat);
            } else if (wParam == TIMER_BOUNCE) {
                if (g_visible) RenderCatFrame(cat);
                else KillTimer(hwnd, TIMER_BOUNCE);
            } else if (wParam == TIMER_STATE_CHECK && cat->is_primary) {
                RecomputeState();
            }
            return 0;

        case WM_APP_TRAYICON:
            if (cat->is_primary) {
                if (lParam == WM_LBUTTONUP) {
                    if (g_visible) HideToTray();
                    else ShowFromTray();
                    RecomputeState();
                } else if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU) {
                    ShowCustomMenu(&g_cats[0]);
                }
            }
            return 0;

        case WM_APP_SHOW:
            if (cat->is_primary) { ShowFromTray(); RecomputeState(); }
            return 0;

        case WM_APP_HOOK_EVENT:
            if (cat->is_primary) {
                HookEventMsg *hm = (HookEventMsg *)lParam;
                if (hm) { HandleHookEvent(hm); HeapFree(GetProcessHeap(), 0, hm); }
            }
            return 0;

        case WM_DPICHANGED: {
            UINT newDpi = HIWORD(wParam);
            if (newDpi >= 72 && newDpi <= 480) {
                int oldFootX = cat->win_x + cat->anchor_px_x;
                int oldFootY = cat->win_y + cat->anchor_px_y;
                cat->dpi = newDpi;
                EnsureCatSurface(cat);
                cat->win_x = oldFootX - cat->anchor_px_x;
                cat->win_y = oldFootY - cat->anchor_px_y;
                ClampToMonitor(&cat->win_x, &cat->win_y, cat->buf_w, cat->buf_h);
                if (g_visible) RenderCatFrame(cat);
            }
            return 0;
        }

        case WM_DISPLAYCHANGE:
            if (cat->is_primary) {
                for (int i = 0; i < MAX_CATS; ++i) {
                    if (!g_cats[i].used || !g_cats[i].hwnd) continue;
                    ClampToMonitor(&g_cats[i].win_x, &g_cats[i].win_y, g_cats[i].buf_w, g_cats[i].buf_h);
                    if (g_visible) RenderCatFrame(&g_cats[i]);
                }
            }
            return 0;

        case WM_DESTROY:
            if (cat->is_primary) {
                for (int i = 1; i < MAX_CATS; ++i) {
                    if (g_cats[i].used) DestroyCloneCat(&g_cats[i]);
                }
                KillTimer(hwnd, TIMER_ANIM);
                KillTimer(hwnd, TIMER_BOUNCE);
                KillTimer(hwnd, TIMER_STATE_CHECK);
                KillTimer(hwnd, TIMER_PHYSICS);
                ClearCatParticles(cat);
                HideCustomTip();
                CloseCustomMenu();
                HideDropShadow(NULL);
                RemoveTrayIcon();
                SaveConfig();
                PostQuitMessage(0);
            }
            return 0;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

/* ============================================================================
 * Zero-CRT Entry Point
 * ============================================================================ */

void RawEntry(void) {
    g_hInstance = GetModuleHandleW(NULL);
    EnablePerMonitorDpiV2();

    HANDLE hMutex = CreateMutexW(NULL, TRUE, MUTEX_NAME);
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(WND_CLASS_NAME, NULL);
        if (existing) PostMessageW(existing, WM_APP_SHOW, 0, 0);
        if (hMutex) CloseHandle(hMutex);
        ExitProcess(0);
    }

    InitPaths();
    LoadConfig();

    if (!UnpackAssetBlob()) {
        if (g_asset_blob) HeapFree(GetProcessHeap(), 0, g_asset_blob);
        if (hMutex) CloseHandle(hMutex);
        ExitProcess(1);
    }

    g_appIcon = (HICON)LoadImageW(g_hInstance, MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE);
    if (!g_appIcon) g_appIcon = LoadIconW(NULL, IDI_APPLICATION);
    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc); wc.lpfnWndProc = WndProc; wc.hInstance = g_hInstance;
    wc.hIcon = g_appIcon; wc.hCursor = LoadCursorW(NULL, IDC_ARROW); wc.lpszClassName = WND_CLASS_NAME;
    if (!RegisterClassExW(&wc)) {
        HeapFree(GetProcessHeap(), 0, g_asset_blob);
        if (hMutex) CloseHandle(hMutex);
        ExitProcess(1);
    }

    WNDCLASSEXW swc;
    memset(&swc, 0, sizeof(swc));
    swc.cbSize = sizeof(swc); swc.lpfnWndProc = DefWindowProcW;
    swc.hInstance = g_hInstance; swc.lpszClassName = SHADOW_CLASS_NAME;
    RegisterClassExW(&swc);

    WNDCLASSEXW twc;
    memset(&twc, 0, sizeof(twc));
    twc.cbSize = sizeof(twc); twc.style = CS_DROPSHADOW; twc.lpfnWndProc = TipWndProc;
    twc.hInstance = g_hInstance; twc.lpszClassName = TIP_CLASS_NAME;
    RegisterClassExW(&twc);

    WNDCLASSEXW mwc;
    memset(&mwc, 0, sizeof(mwc));
    mwc.cbSize = sizeof(mwc); mwc.style = CS_DROPSHADOW; mwc.lpfnWndProc = MenuWndProc;
    mwc.hInstance = g_hInstance; mwc.hCursor = LoadCursorW(NULL, IDC_ARROW); mwc.lpszClassName = MENU_CLASS_NAME;
    RegisterClassExW(&mwc);

    CatInstance *p = &g_cats[0];
    memset(p, 0, sizeof(*p));
    p->used = true;
    p->is_primary = true;
    p->dpi = QueryWindowDpi(NULL);
    p->flip_x = g_default_flip_x;
    EnsureCatSurface(p);

    if (g_has_saved_pos) { p->win_x = g_init_x; p->win_y = g_init_y; }
    else {
        RECT wa; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
        p->win_x = wa.right - p->buf_w - 24;
        p->win_y = wa.bottom - p->buf_h - 24;
    }
    ClampToMonitor(&p->win_x, &p->win_y, p->buf_w, p->buf_h);

    DWORD exStyle = WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
    if (g_topmost) exStyle |= WS_EX_TOPMOST;
    if (g_clickthrough) exStyle |= WS_EX_TRANSPARENT;

    p->hwnd = CreateWindowExW(exStyle, WND_CLASS_NAME, L"发呆 · 待命",
                              WS_POPUP, p->win_x, p->win_y, p->buf_w, p->buf_h,
                              NULL, NULL, g_hInstance, p);
    if (!p->hwnd) {
        FreeCatSurface(p);
        HeapFree(GetProcessHeap(), 0, g_asset_blob);
        if (hMutex) CloseHandle(hMutex);
        ExitProcess(1);
    }

    UINT wDpi = QueryWindowDpi(p->hwnd);
    if (wDpi != p->dpi) {
        p->dpi = wDpi;
        EnsureCatSurface(p);
        ClampToMonitor(&p->win_x, &p->win_y, p->buf_w, p->buf_h);
    }

    DWORD shEx = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
    if (g_topmost) shEx |= WS_EX_TOPMOST;
    g_shadow_hwnd = CreateWindowExW(shEx, SHADOW_CLASS_NAME, NULL, WS_POPUP, 0, 0, 64, 16, NULL, NULL, g_hInstance, NULL);
    g_tip_hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT,
                                 TIP_CLASS_NAME, NULL, WS_POPUP, 0, 0, 64, 24, NULL, NULL, g_hInstance, NULL);
    g_menu_hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
                                  MENU_CLASS_NAME, NULL, WS_POPUP, 0, 0, 120, 120, NULL, NULL, g_hInstance, NULL);
    g_submenu_hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                     MENU_CLASS_NAME, NULL, WS_POPUP, 0, 0, 120, 120, NULL, NULL, g_hInstance, NULL);

    p->last_activity_ms = GetTickCount64();
    p->state_entered_ms = p->last_activity_ms;
    CopyStrSafeW(p->tip_text, 256, L"发呆 · 待命");
    CopyStrSafeW(g_tray_tip, 128, L"发呆 · 待命");

    AddOrUpdateTrayIcon(true);
    RecomputeState();
    ShowWindow(p->hwnd, SW_SHOWNOACTIVATE);
    RenderCatFrame(p);
    ScheduleAnimTimer(p);

    g_server_thread = CreateThread(NULL, 64 * 1024, ServerThreadProc, NULL, 0, NULL);

    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }

    InterlockedExchange(&g_stop_server, 1);
    if (g_listen_sock != INVALID_SOCKET) { closesocket(g_listen_sock); g_listen_sock = INVALID_SOCKET; }
    if (g_server_thread) { WaitForSingleObject(g_server_thread, 500); CloseHandle(g_server_thread); g_server_thread = NULL; }

    if (g_submenu_hwnd) { DestroyWindow(g_submenu_hwnd); g_submenu_hwnd = NULL; }
    if (g_menu_hwnd)    { DestroyWindow(g_menu_hwnd); g_menu_hwnd = NULL; }
    if (g_tip_hwnd)     { DestroyWindow(g_tip_hwnd); g_tip_hwnd = NULL; }
    if (g_shadow_hwnd)  { DestroyWindow(g_shadow_hwnd); g_shadow_hwnd = NULL; }
    FreeShadowSurface();
    FreeCatSurface(p);
    if (g_x_lut) HeapFree(GetProcessHeap(), 0, g_x_lut);
    if (g_asset_blob) HeapFree(GetProcessHeap(), 0, g_asset_blob);
    if (hMutex) CloseHandle(hMutex);
    ExitProcess(0);
}
