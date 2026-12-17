/* Key Spammer v1.2 - Win32 GUI
 *
 *  - Modern flat dark UI (owner-drawn controls, hover states)
 *  - Spam a bound key (optionally with modifiers) to the focused window
 *  - Modifier combo picker (Ctrl / Shift / Alt / Win)
 *  - Named presets (save / load / delete) for quick profiles
 *  - Hold / Toggle activation via a globally-detected activate key
 *  - Interval in ms (digits only, >= 1, no upper limit)
 *  - Resizable window (smaller starting size)
 *  - System tray icon + minimize-to-tray (double-click to restore)
 *  - Settings in %LOCALAPPDATA%\KeySpammer\keyspammer.ini
 *  - HTTP auto-update (manifest + SHA-256 verified self-replace)
 *
 *  Build:
 *    x86_64-w64-mingw32-windres keyspammer.rc -O coff -o keyspammer.res
 *    x86_64-w64-mingw32-gcc -O2 -mwindows -static -static-libgcc \
 *        keyspammer.c keyspammer.res -o KeySpammer.exe \
 *        -luser32 -lgdi32 -lwinmm -ladvapi32 -lurlmon -lshell32 -lole32
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <shellapi.h>
#include <urlmon.h>
#include <wincrypt.h>
#include <wchar.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#define APP_VERSION      L"1.2.0.0"
#define APP_NAME         L"Key Spammer"

/* Update manifest URL. Override at runtime with the ini key "updateUrl". */
#ifndef UPDATE_MANIFEST_URL
#define UPDATE_MANIFEST_URL \
    L"https://github.com/KONGYAPFONG/KeySpammer/releases/latest/download/version.ini"
#endif

/* ---- layout ----
 * WIN_W/WIN_H are the *client* area of the default (smaller) window. The
 * window is resizable; controls are repositioned in do_layout(). */
#define WIN_W 430
#define WIN_H 448
#define MIN_W 380
#define MIN_H 430

/* control ids */
enum {
    ID_SPAM_BTN = 101, ID_ACT_BTN, ID_INTERVAL,
    ID_HOLD, ID_TOGGLE, ID_START, ID_STOP,
    ID_STATUS, ID_AUTOUPDATE, ID_CHECKUPD,
    ID_TITLE, ID_VERSION,
    ID_LBL_SPAM, ID_LBL_INT, ID_LBL_MS, ID_LBL_HINT,
    ID_LBL_MODE, ID_LBL_ACT, ID_LBL_AUTO,
    ID_MOD_CTRL, ID_MOD_SHIFT, ID_MOD_ALT, ID_MOD_WIN,
    ID_PRESET, ID_PRESET_SAVE, ID_PRESET_DEL,
    ID_LBL_MOD, ID_LBL_PRESET
};

#define TIMER_CAPTURE 1
#define TIMER_STATUS  2
#define TIMER_LAUNCH  3

/* private messages */
#define WM_APP_UPD_STATUS (WM_APP + 1)
#define WM_APP_UPD_PROMPT (WM_APP + 2)
#define WM_APP_UPD_DONE   (WM_APP + 3)
#define WM_APP_UPD_QUIT   (WM_APP + 4)
#define WM_APP_TRAY       (WM_APP + 5)

/* tray menu commands */
#define IDM_TRAY_SHOW 1001
#define IDM_TRAY_EXIT 1002

/* modifier bits */
#define KSM_CTRL  1
#define KSM_SHIFT 2
#define KSM_ALT   4
#define KSM_WIN   8

/* ---- theme ---- */
#define C_BG        RGB(0x21, 0x23, 0x2B)
#define C_CARD      RGB(0x2A, 0x2D, 0x38)
#define C_CARD_H    RGB(0x34, 0x38, 0x46)
#define C_BORDER    RGB(0x3C, 0x41, 0x50)
#define C_TEXT      RGB(0xEC, 0xEE, 0xF4)
#define C_MUTED     RGB(0x93, 0x9A, 0xAB)
#define C_ACCENT    RGB(0xFF, 0xC2, 0x4A)
#define C_ACCENT_D  RGB(0xE0, 0xA6, 0x2E)
#define C_ACCENT_T  RGB(0x24, 0x1A, 0x06)
#define C_GREEN     RGB(0x3F, 0xB9, 0x50)
#define C_GREEN_H   RGB(0x4F, 0xCF, 0x60)
#define C_RED       RGB(0xE5, 0x53, 0x3D)
#define C_RED_H     RGB(0xF2, 0x64, 0x4E)
#define C_FIELD     RGB(0x1A, 0x1C, 0x23)
#define C_ON        RGB(0xFF, 0xC2, 0x4A)
#define C_OFF       RGB(0x4A, 0x4F, 0x5E)

/* ---- control handles ---- */
static HWND g_hMain, g_hSpamBtn, g_hActBtn, g_hInterval;
static HWND g_hHold, g_hToggle, g_hStart, g_hStop, g_hStatus;
static HWND g_hAuto, g_hCheck, g_hTitle, g_hVersion;
static HWND g_hLblSpam, g_hLblInt, g_hLblMs, g_hLblHint, g_hLblMode, g_hLblAct, g_hLblAuto;
static HWND g_hModCtrl, g_hModShift, g_hModAlt, g_hModWin;
static HWND g_hPreset, g_hPresetSave, g_hPresetDel;

static RECT  g_rcIntervalField;         /* rounded background behind the edit */
static NOTIFYICONDATAW g_nid;           /* system tray icon */
static int   g_trayAdded = 0;
static HICON g_hAppIcon = NULL;
static UINT  g_wmTaskbarCreated = 0;

static HFONT  g_fTitle, g_fNorm, g_fBold, g_fSmall;
static HBRUSH g_brBg, g_brField;
static HWND   g_hoverWnd;

/* ---- app state (shared GUI <-> worker) ---- */
static volatile LONG g_spamVk = 0, g_spamMods = 0;
static volatile LONG g_actVk = 0,  g_actMods = 0;
static volatile LONG g_mode = 0;              /* 0 hold, 1 toggle */
static volatile LONG g_interval = 100;
static volatile LONG g_manual = 0, g_toggle = 0, g_holdDown = 0;
static volatile LONG g_spamming = 0, g_sendCount = 0;
static volatile LONG g_quit = 0;
static volatile LONG g_autoUpdate = 1;

static int  g_capturing = 0;
static BYTE g_startDown[256];

/* ---- update state ---- */
static wchar_t g_updUrl[1024];
static wchar_t g_updVersion[64], g_updDownload[1024], g_updSha[128];
static volatile LONG g_updBusy = 0;

/* ================= helpers ================= */

static void rrect(HDC dc, int x, int y, int w, int h, int rad, COLORREF fill, int hasBorder, COLORREF border)
{
    HBRUSH b = CreateSolidBrush(fill);
    HPEN   p = hasBorder ? CreatePen(PS_SOLID, 1, border) : (HPEN)GetStockObject(NULL_PEN);
    HBRUSH ob = SelectObject(dc, b);
    HPEN   op = SelectObject(dc, p);
    RoundRect(dc, x, y, x + w, y + h, rad, rad);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(b);
    if (hasBorder) DeleteObject(p);
}

static void ctext(HDC dc, HFONT f, COLORREF c, RECT *rc, const wchar_t *s, UINT fmt)
{
    HFONT of = SelectObject(dc, f);
    SetTextColor(dc, c);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, s, -1, rc, fmt);
    SelectObject(dc, of);
}

static int is_modifier_vk(int vk)
{
    return vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU ||
           vk == VK_LWIN || vk == VK_RWIN || vk == VK_LSHIFT || vk == VK_RSHIFT ||
           vk == VK_LCONTROL || vk == VK_RCONTROL || vk == VK_LMENU || vk == VK_RMENU;
}

static int current_mods(void)
{
    int m = 0;
    if (GetAsyncKeyState(VK_CONTROL) & 0x8000) m |= KSM_CTRL;
    if (GetAsyncKeyState(VK_SHIFT) & 0x8000)   m |= KSM_SHIFT;
    if (GetAsyncKeyState(VK_MENU) & 0x8000)    m |= KSM_ALT;
    if ((GetAsyncKeyState(VK_LWIN) & 0x8000) || (GetAsyncKeyState(VK_RWIN) & 0x8000)) m |= KSM_WIN;
    return m;
}

static void vk_name(int vk, wchar_t *out)
{
    if (vk >= 'A' && vk <= 'Z') { wsprintfW(out, L"%c", vk); return; }
    if (vk >= '0' && vk <= '9') { wsprintfW(out, L"%c", vk); return; }
    if (vk >= VK_F1 && vk <= VK_F24) { wsprintfW(out, L"F%d", vk - VK_F1 + 1); return; }
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) { wsprintfW(out, L"Num%c", '0' + vk - VK_NUMPAD0); return; }
    switch (vk) {
        case VK_SPACE:    wcscpy(out, L"Space"); return;
        case VK_TAB:      wcscpy(out, L"Tab"); return;
        case VK_RETURN:   wcscpy(out, L"Enter"); return;
        case VK_ESCAPE:   wcscpy(out, L"Esc"); return;
        case VK_BACK:     wcscpy(out, L"Backspace"); return;
        case VK_DELETE:   wcscpy(out, L"Delete"); return;
        case VK_INSERT:   wcscpy(out, L"Insert"); return;
        case VK_HOME:     wcscpy(out, L"Home"); return;
        case VK_END:      wcscpy(out, L"End"); return;
        case VK_PRIOR:    wcscpy(out, L"PageUp"); return;
        case VK_NEXT:     wcscpy(out, L"PageDown"); return;
        case VK_LEFT:     wcscpy(out, L"Left"); return;
        case VK_RIGHT:    wcscpy(out, L"Right"); return;
        case VK_UP:       wcscpy(out, L"Up"); return;
        case VK_DOWN:     wcscpy(out, L"Down"); return;
        case VK_CAPITAL:  wcscpy(out, L"CapsLock"); return;
        case VK_SNAPSHOT: wcscpy(out, L"PrintScreen"); return;
        case VK_SCROLL:   wcscpy(out, L"ScrollLock"); return;
        case VK_PAUSE:    wcscpy(out, L"Pause"); return;
        case VK_APPS:     wcscpy(out, L"Menu"); return;
        case VK_MULTIPLY: wcscpy(out, L"Num*"); return;
        case VK_ADD:      wcscpy(out, L"Num+"); return;
        case VK_SUBTRACT: wcscpy(out, L"Num-"); return;
        case VK_DECIMAL:  wcscpy(out, L"Num."); return;
        case VK_DIVIDE:   wcscpy(out, L"Num/"); return;
        case VK_OEM_1:    wcscpy(out, L";"); return;
        case VK_OEM_PLUS: wcscpy(out, L"="); return;
        case VK_OEM_COMMA:wcscpy(out, L","); return;
        case VK_OEM_MINUS:wcscpy(out, L"-"); return;
        case VK_OEM_PERIOD:wcscpy(out, L"."); return;
        case VK_OEM_2:    wcscpy(out, L"/"); return;
        case VK_OEM_3:    wcscpy(out, L"`"); return;
        case VK_OEM_4:    wcscpy(out, L"["); return;
        case VK_OEM_5:    wcscpy(out, L"\\"); return;
        case VK_OEM_6:    wcscpy(out, L"]"); return;
        case VK_OEM_7:    wcscpy(out, L"'"); return;
    }
    wsprintfW(out, L"VK 0x%02X", vk);
}

static void binding_text(int vk, int mods, wchar_t *out)
{
    out[0] = 0;
    if (mods & KSM_CTRL)  lstrcatW(out, L"Ctrl + ");
    if (mods & KSM_SHIFT) lstrcatW(out, L"Shift + ");
    if (mods & KSM_ALT)   lstrcatW(out, L"Alt + ");
    if (mods & KSM_WIN)   lstrcatW(out, L"Win + ");
    if (vk) {
        wchar_t kn[64];
        vk_name(vk, kn);
        lstrcatW(out, kn);
    } else {
        lstrcatW(out, L"Not set - click to set");
    }
}

/* ================= settings ================= */

static void ini_file(const wchar_t *dir, wchar_t *buf, int n)
{
    lstrcpynW(buf, dir, n);
    lstrcatW(buf, L"\\keyspammer.ini");
}

static int file_exists(const wchar_t *p)
{
    return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}

/* Locate a settings file written by an older build, so we can migrate it.
 * Checks %APPDATA%\KeySpammer first, then the exe folder. */
static int find_legacy(wchar_t *out, int n)
{
    wchar_t base[MAX_PATH], dir[MAX_PATH], cand[MAX_PATH];

    out[0] = 0;

    if (GetEnvironmentVariableW(L"APPDATA", base, MAX_PATH)) {
        wsprintfW(dir, L"%s\\KeySpammer", base);
        ini_file(dir, cand, MAX_PATH);
        if (file_exists(cand)) { lstrcpynW(out, cand, n); return 1; }
    }
    {
        wchar_t exe[MAX_PATH];
        GetModuleFileNameW(NULL, exe, MAX_PATH);
        wchar_t *p = wcsrchr(exe, L'\\');
        if (p) p[1] = 0; else exe[0] = 0;
        ini_file(exe, cand, MAX_PATH);
        if (file_exists(cand)) { lstrcpynW(out, cand, n); return 1; }
    }
    return 0;
}

static void ini_default_path(wchar_t *buf, int n)
{
    wchar_t base[MAX_PATH], dir[MAX_PATH];
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH)) {
        wsprintfW(dir, L"%s\\KeySpammer", base);
        CreateDirectoryW(dir, NULL);
        ini_file(dir, buf, n);
    } else {
        GetModuleFileNameW(NULL, buf, n);
        wchar_t *p = wcsrchr(buf, L'\\');
        if (p) p[1] = 0; else buf[0] = 0;
        lstrcatW(buf, L"keyspammer.ini");
    }
}

static void save_settings(void)
{
    wchar_t path[MAX_PATH], num[32];
    ini_default_path(path, MAX_PATH);

    wsprintfW(num, L"%d", (int)g_spamVk);   WritePrivateProfileStringW(L"settings", L"spamVk", num, path);
    wsprintfW(num, L"%d", (int)g_spamMods); WritePrivateProfileStringW(L"settings", L"spamMods", num, path);
    wsprintfW(num, L"%d", (int)g_actVk);    WritePrivateProfileStringW(L"settings", L"actVk", num, path);
    wsprintfW(num, L"%d", (int)g_actMods);  WritePrivateProfileStringW(L"settings", L"actMods", num, path);
    wsprintfW(num, L"%d", (int)g_interval); WritePrivateProfileStringW(L"settings", L"interval", num, path);
    wsprintfW(num, L"%d", (int)g_mode);     WritePrivateProfileStringW(L"settings", L"mode", num, path);
    wsprintfW(num, L"%d", (int)g_autoUpdate); WritePrivateProfileStringW(L"settings", L"autoUpdate", num, path);
    WritePrivateProfileStringW(L"settings", L"updateUrl", g_updUrl, path);
}

static void load_settings(void)
{
    wchar_t target[MAX_PATH], legacy[MAX_PATH], num[32];
    const wchar_t *src;
    int targetExists, hasLegacy;

    ini_default_path(target, MAX_PATH);
    targetExists = file_exists(target);
    hasLegacy    = find_legacy(legacy, MAX_PATH);

    /* Read from the current settings file if it exists; otherwise seed from an
     * older one. Never read from a path that has no file (that silently resets
     * everything to defaults). */
    if (targetExists)        src = target;
    else if (hasLegacy)      src = legacy;
    else                     src = target;

    g_spamVk   = GetPrivateProfileIntW(L"settings", L"spamVk", 0, src);
    g_spamMods = GetPrivateProfileIntW(L"settings", L"spamMods", 0, src);
    g_actVk    = GetPrivateProfileIntW(L"settings", L"actVk", 0, src);
    g_actMods  = GetPrivateProfileIntW(L"settings", L"actMods", 0, src);
    g_interval = GetPrivateProfileIntW(L"settings", L"interval", 100, src);
    g_mode     = GetPrivateProfileIntW(L"settings", L"mode", 0, src);
    g_autoUpdate = GetPrivateProfileIntW(L"settings", L"autoUpdate", 1, src);
    if (g_interval < 1) g_interval = 100;

    GetPrivateProfileStringW(L"settings", L"updateUrl", UPDATE_MANIFEST_URL, g_updUrl, 1024, src);
    if (g_updUrl[0] == 0) lstrcpynW(g_updUrl, UPDATE_MANIFEST_URL, 1024);

    if (!targetExists && hasLegacy) {
        save_settings();               /* persist the migrated values to LOCALAPPDATA */
        DeleteFileW(legacy);           /* remove the old file */
    }

    wsprintfW(num, L"%d", (int)g_interval);
    SetWindowTextW(g_hInterval, num);
    if (g_mode == 1) CheckRadioButton(g_hMain, ID_HOLD, ID_TOGGLE, ID_TOGGLE);
    else             CheckRadioButton(g_hMain, ID_HOLD, ID_TOGGLE, ID_HOLD);
}

/* ================= input injection ================= */

static int is_ext_vk(int vk)
{
    switch (vk) {
        case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END:
        case VK_PRIOR: case VK_NEXT:
        case VK_LEFT: case VK_UP: case VK_RIGHT: case VK_DOWN:
        case VK_NUMLOCK: case VK_DIVIDE: case VK_RCONTROL: case VK_RMENU:
        case VK_SNAPSHOT: case VK_APPS:
            return 1;
    }
    return 0;
}

static void emit(INPUT *arr, int *n, int vk, int up)
{
    INPUT in;
    ZeroMemory(&in, sizeof(in));
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = (WORD)vk;
    in.ki.wScan = (WORD)MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    in.ki.dwFlags = up ? KEYEVENTF_KEYUP : 0;
    if (is_ext_vk(vk)) in.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
    arr[(*n)++] = in;
}

static void send_spam(void)
{
    int vk = (int)g_spamVk, m = (int)g_spamMods;
    if (!vk) return;
    INPUT arr[12];
    int n = 0;
    if (m & KSM_CTRL)  emit(arr, &n, VK_CONTROL, 0);
    if (m & KSM_SHIFT) emit(arr, &n, VK_SHIFT, 0);
    if (m & KSM_ALT)   emit(arr, &n, VK_MENU, 0);
    if (m & KSM_WIN)   emit(arr, &n, VK_LWIN, 0);
    emit(arr, &n, vk, 0);
    emit(arr, &n, vk, 1);
    if (m & KSM_WIN)   emit(arr, &n, VK_LWIN, 1);
    if (m & KSM_ALT)   emit(arr, &n, VK_MENU, 1);
    if (m & KSM_SHIFT) emit(arr, &n, VK_SHIFT, 1);
    if (m & KSM_CTRL)  emit(arr, &n, VK_CONTROL, 1);
    SendInput(n, arr, sizeof(INPUT));
}

/* ================= spam worker ================= */

static int act_is_down(void)
{
    int vk = (int)g_actVk, mods = (int)g_actMods;
    if (!vk) return 0;
    if ((mods & KSM_CTRL)  && !(GetAsyncKeyState(VK_CONTROL) & 0x8000)) return 0;
    if ((mods & KSM_SHIFT) && !(GetAsyncKeyState(VK_SHIFT) & 0x8000)) return 0;
    if ((mods & KSM_ALT)   && !(GetAsyncKeyState(VK_MENU) & 0x8000)) return 0;
    if (mods & KSM_WIN) {
        if (!((GetAsyncKeyState(VK_LWIN) & 0x8000) || (GetAsyncKeyState(VK_RWIN) & 0x8000))) return 0;
    }
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

static DWORD WINAPI input_thread(LPVOID param)
{
    (void)param;
    timeBeginPeriod(1);
    LARGE_INTEGER freq, now, nextSend;
    QueryPerformanceFrequency(&freq);
    nextSend.QuadPart = 0;
    int prevAct = 0, wasSpam = 0;

    while (!g_quit) {
        int interval = (int)g_interval;
        if (interval < 1) interval = 1;

        int actDown = act_is_down();
        int mode = (int)g_mode;
        if (mode == 1) { if (actDown && !prevAct) g_toggle = !g_toggle; }
        prevAct = actDown;
        g_holdDown = (mode == 0) ? actDown : 0;

        int spam = (g_manual || g_toggle || g_holdDown) ? 1 : 0;
        if (spam) {
            QueryPerformanceCounter(&now);
            if (!wasSpam) { InterlockedExchange(&g_sendCount, 0); nextSend = now; }
            if (now.QuadPart >= nextSend.QuadPart) {
                send_spam();
                InterlockedIncrement(&g_sendCount);
                nextSend.QuadPart += (LONGLONG)((double)freq.QuadPart * interval / 1000.0);
                if (nextSend.QuadPart < now.QuadPart) nextSend = now;
            }
            g_spamming = 1;
            wasSpam = 1;
            Sleep(1);
        } else {
            g_spamming = 0;
            wasSpam = 0;
            Sleep(5);
        }
    }
    timeEndPeriod(1);
    return 0;
}

/* ================= key capture ================= */

static void finish_capture(int vk, int mods)
{
    if (g_capturing == 1) { g_spamVk = vk; g_spamMods = mods; }
    else if (g_capturing == 2) { g_actVk = vk; g_actMods = mods; }
    g_capturing = 0;
    KillTimer(g_hMain, TIMER_CAPTURE);
    InvalidateRect(g_hSpamBtn, NULL, TRUE);
    InvalidateRect(g_hActBtn, NULL, TRUE);
    InvalidateRect(g_hModCtrl, NULL, TRUE);
    InvalidateRect(g_hModShift, NULL, TRUE);
    InvalidateRect(g_hModAlt, NULL, TRUE);
    InvalidateRect(g_hModWin, NULL, TRUE);
    save_settings();
}

static void begin_capture(int which)
{
    g_capturing = which;
    for (int vk = 0; vk < 256; vk++) g_startDown[vk] = (GetAsyncKeyState(vk) & 0x8000) ? 1 : 0;
    SetFocus(g_hMain);
    InvalidateRect(g_hSpamBtn, NULL, TRUE);
    InvalidateRect(g_hActBtn, NULL, TRUE);
    SetTimer(g_hMain, TIMER_CAPTURE, 15, NULL);
}

static void capture_tick(void)
{
    int mods = current_mods();
    if (!g_startDown[VK_ESCAPE] && (GetAsyncKeyState(VK_ESCAPE) & 0x8000)) {
        g_capturing = 0;
        KillTimer(g_hMain, TIMER_CAPTURE);
        InvalidateRect(g_hSpamBtn, NULL, TRUE);
        InvalidateRect(g_hActBtn, NULL, TRUE);
        return;
    }
    for (int vk = 1; vk < 256; vk++) {
        if (vk == VK_ESCAPE) continue;
        if (vk >= VK_LBUTTON && vk <= VK_XBUTTON2) continue;
        if (is_modifier_vk(vk)) continue;
        if (g_startDown[vk]) continue;
        if (GetAsyncKeyState(vk) & 0x8000) { finish_capture(vk, mods); return; }
    }
}

/* ================= owner-draw buttons ================= */

static WNDPROC g_origBtnProc;

static LRESULT CALLBACK btn_subproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_MOUSEMOVE:
        if (g_hoverWnd != h) {
            HWND old = g_hoverWnd;
            g_hoverWnd = h;
            if (old) InvalidateRect(old, NULL, TRUE);
            InvalidateRect(h, NULL, TRUE);
            TRACKMOUSEEVENT tme;
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = h;
            tme.dwHoverTime = 0;
            TrackMouseEvent(&tme);
        }
        break;
    case WM_MOUSELEAVE:
        if (g_hoverWnd == h) { g_hoverWnd = NULL; InvalidateRect(h, NULL, TRUE); }
        break;
    }
    return CallWindowProc(g_origBtnProc, h, m, w, l);
}

static void owner_draw(LPDRAWITEMSTRUCT d)
{
    HDC dc = d->hDC;
    RECT r = d->rcItem;
    int x = r.left, y = r.top, w = r.right - r.left, h = r.bottom - r.top;
    int id = d->CtlID;
    int hover = (g_hoverWnd == d->hwndItem);
    int pressed = (d->itemState & ODS_SELECTED) != 0;

    FillRect(dc, &r, g_brBg);
    SetBkMode(dc, TRANSPARENT);

    switch (id) {
    case ID_SPAM_BTN:
    case ID_ACT_BTN: {
        COLORREF bg = hover ? C_CARD_H : C_CARD;
        rrect(dc, x, y, w, h, 10, bg, 1, C_BORDER);
        wchar_t t[160];
        int capturing = (id == ID_SPAM_BTN) ? (g_capturing == 1) : (g_capturing == 2);
        if (capturing) {
            wcscpy(t, L"Press any key...  (Esc to cancel)");
        } else {
            binding_text(id == ID_SPAM_BTN ? (int)g_spamVk : (int)g_actVk,
                         id == ID_SPAM_BTN ? (int)g_spamMods : (int)g_actMods, t);
        }
        RECT tr = { x + 16, y, r.right - 12, r.bottom };
        ctext(dc, g_fBold, capturing ? C_MUTED : C_TEXT, &tr, t, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        return;
    }
    case ID_HOLD:
    case ID_TOGGLE: {
        int active = (id == ID_HOLD && g_mode == 0) || (id == ID_TOGGLE && g_mode == 1);
        COLORREF bg = active ? C_ACCENT : (hover ? C_CARD_H : C_CARD);
        COLORREF fg = active ? C_ACCENT_T : C_TEXT;
        rrect(dc, x, y, w, h, 9, bg, active ? 0 : 1, C_BORDER);
        ctext(dc, g_fBold, fg, &r, id == ID_HOLD ? L"Hold" : L"Toggle", DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }
    case ID_START:
    case ID_STOP: {
        int green = (id == ID_START);
        COLORREF bg = green ? (pressed ? C_GREEN : (hover ? C_GREEN_H : C_GREEN))
                            : (pressed ? C_RED : (hover ? C_RED_H : C_RED));
        rrect(dc, x, y, w, h, 12, bg, 0, 0);
        ctext(dc, g_fBold, RGB(255, 255, 255), &r, green ? L"Start" : L"Stop",
              DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }
    case ID_CHECKUPD: {
        COLORREF bg = hover ? C_CARD_H : C_CARD;
        rrect(dc, x, y, w, h, 9, bg, 1, C_BORDER);
        ctext(dc, g_fNorm, C_ACCENT, &r, L"Check for updates", DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }
    case ID_AUTOUPDATE: {
        int on = (int)g_autoUpdate;
        COLORREF bg = on ? C_ON : C_OFF;
        rrect(dc, x, y, w, h, h / 2, bg, 0, 0);
        int kd = h - 6;
        int kx = on ? (r.right - 3 - kd) : (x + 3);
        HBRUSH kb = CreateSolidBrush(RGB(255, 255, 255));
        HBRUSH ob = SelectObject(dc, kb);
        HPEN   op = SelectObject(dc, GetStockObject(NULL_PEN));
        Ellipse(dc, kx, y + 3, kx + kd, y + 3 + kd);
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(kb);
        return;
    }
    case ID_MOD_CTRL:
    case ID_MOD_SHIFT:
    case ID_MOD_ALT:
    case ID_MOD_WIN: {
        int bit = (id == ID_MOD_CTRL)  ? KSM_CTRL  :
                  (id == ID_MOD_SHIFT) ? KSM_SHIFT :
                  (id == ID_MOD_ALT)   ? KSM_ALT   : KSM_WIN;
        int active = ((int)g_spamMods & bit) != 0;
        const wchar_t *t = (id == ID_MOD_CTRL)  ? L"Ctrl"  :
                           (id == ID_MOD_SHIFT) ? L"Shift" :
                           (id == ID_MOD_ALT)   ? L"Alt"   : L"Win";
        COLORREF bg = active ? C_ACCENT : (hover ? C_CARD_H : C_CARD);
        COLORREF fg = active ? C_ACCENT_T : C_TEXT;
        rrect(dc, x, y, w, h, 8, bg, active ? 0 : 1, C_BORDER);
        ctext(dc, g_fSmall, fg, &r, t, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }
    case ID_PRESET_SAVE:
    case ID_PRESET_DEL: {
        int save = (id == ID_PRESET_SAVE);
        COLORREF bg = hover ? C_CARD_H : C_CARD;
        rrect(dc, x, y, w, h, 8, bg, 1, C_BORDER);
        ctext(dc, g_fNorm, save ? C_ACCENT : C_MUTED, &r,
              save ? L"Save" : L"Del", DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }
    }
}

/* ================= updater ================= */

static void parse_ver(const wchar_t *s, int v[4])
{
    v[0] = v[1] = v[2] = v[3] = 0;
    swscanf(s, L"%d.%d.%d.%d", &v[0], &v[1], &v[2], &v[3]);
}

static int version_cmp(const wchar_t *a, const wchar_t *b)
{
    int x[4], y[4], i;
    parse_ver(a, x);
    parse_ver(b, y);
    for (i = 0; i < 4; i++) if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}

static int sha256_file(const wchar_t *path, char *out)
{
    HCRYPTPROV prov;
    HCRYPTHASH hh;
    HANDLE f;
    BYTE buf[8192], digest[32];
    DWORD read = 0, dl = 32;
    int i;
    out[0] = 0;
    if (!CryptAcquireContextW(&prov, NULL, NULL, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)) return 0;
    if (!CryptCreateHash(prov, CALG_SHA_256, 0, 0, &hh)) { CryptReleaseContext(prov, 0); return 0; }
    f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) { CryptDestroyHash(hh); CryptReleaseContext(prov, 0); return 0; }
    while (ReadFile(f, buf, sizeof(buf), &read, NULL) && read > 0)
        CryptHashData(hh, buf, read, 0);
    CloseHandle(f);
    CryptGetHashParam(hh, HP_HASHVAL, digest, &dl, 0);
    CryptDestroyHash(hh);
    CryptReleaseContext(prov, 0);
    for (i = 0; i < 32; i++) sprintf(out + i * 2, "%02x", digest[i]);
    out[64] = 0;
    return 1;
}

static void run_updater(const wchar_t *newpath, const wchar_t *targetpath)
{
    wchar_t tmpdir[MAX_PATH], bat[MAX_PATH];
    char an[MAX_PATH], at[MAX_PATH], content[4096];
    int elevate = 0;
    HANDLE t, f;
    DWORD wr;

    GetTempPathW(MAX_PATH, tmpdir);
    wsprintfW(bat, L"%sks_update.bat", tmpdir);

    WideCharToMultiByte(CP_ACP, 0, newpath, -1, an, sizeof(an), NULL, NULL);
    WideCharToMultiByte(CP_ACP, 0, targetpath, -1, at, sizeof(at), NULL, NULL);

    t = CreateFileW(targetpath, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                    NULL, OPEN_EXISTING, 0, NULL);
    if (t == INVALID_HANDLE_VALUE) elevate = 1;
    else CloseHandle(t);

    if (elevate)
        sprintf(content,
            "@echo off\r\n"
            ":wait\r\n"
            "timeout /t 1 /nobreak >nul\r\n"
            "copy /Y \"%s\" \"%s\" >nul\r\n"
            "if errorlevel 1 goto wait\r\n"
            "explorer.exe \"%s\"\r\n"
            "del \"%%~f0\"\r\n", an, at, at);
    else
        sprintf(content,
            "@echo off\r\n"
            ":wait\r\n"
            "timeout /t 1 /nobreak >nul\r\n"
            "copy /Y \"%s\" \"%s\" >nul\r\n"
            "if errorlevel 1 goto wait\r\n"
            "start \"\" \"%s\"\r\n"
            "del \"%%~f0\"\r\n", an, at, at);

    f = CreateFileW(bat, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    WriteFile(f, content, (DWORD)strlen(content), &wr, NULL);
    CloseHandle(f);

    if (elevate) {
        wchar_t params[3000];
        SHELLEXECUTEINFOW sei;
        ZeroMemory(&sei, sizeof(sei));
        sei.cbSize = sizeof(sei);
        sei.fMask = SEE_MASK_NOCLOSEPROCESS;
        sei.lpVerb = L"runas";
        sei.lpFile = L"cmd.exe";
        wsprintfW(params, L"/c \"%s\"", bat);
        sei.lpParameters = params;
        sei.nShow = SW_HIDE;
        ShellExecuteExW(&sei);
    } else {
        STARTUPINFOW si;
        PROCESS_INFORMATION pi;
        wchar_t cmdline[3000];
        ZeroMemory(&si, sizeof(si));
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        wsprintfW(cmdline, L"cmd.exe /c \"%s\"", bat);
        if (CreateProcessW(NULL, cmdline, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    }
}

static DWORD WINAPI update_thread(LPVOID param)
{
    int silent = (int)(INT_PTR)param;
    wchar_t tmp[MAX_PATH], ver[64] = {0}, url[1024] = {0}, sha[128] = {0};

    if (InterlockedExchange(&g_updBusy, 1) == 1) return 0;   /* already running */

    GetTempPathW(MAX_PATH, tmp);
    lstrcatW(tmp, L"ks_manifest.ini");
    DeleteFileW(tmp);

    PostMessage(g_hMain, WM_APP_UPD_STATUS, 1, 0);           /* checking */
    if (FAILED(URLDownloadToFileW(NULL, g_updUrl, tmp, 0, NULL))) {
        DeleteFileW(tmp);
        InterlockedExchange(&g_updBusy, 0);
        PostMessage(g_hMain, WM_APP_UPD_DONE, 1, silent);    /* network error */
        return 0;
    }
    GetPrivateProfileStringW(L"update", L"version", L"", ver, 64, tmp);
    GetPrivateProfileStringW(L"update", L"url", L"", url, 1024, tmp);
    GetPrivateProfileStringW(L"update", L"sha256", L"", sha, 128, tmp);
    DeleteFileW(tmp);

    if (ver[0] == 0 || url[0] == 0) {
        InterlockedExchange(&g_updBusy, 0);
        PostMessage(g_hMain, WM_APP_UPD_DONE, 2, silent);    /* bad manifest */
        return 0;
    }
    if (version_cmp(ver, APP_VERSION) <= 0) {
        InterlockedExchange(&g_updBusy, 0);
        PostMessage(g_hMain, WM_APP_UPD_DONE, 0, silent);    /* up to date */
        return 0;
    }

    lstrcpynW(g_updVersion, ver, 64);
    lstrcpynW(g_updDownload, url, 1024);
    lstrcpynW(g_updSha, sha, 128);
    PostMessage(g_hMain, WM_APP_UPD_PROMPT, 0, 0);           /* ask the user */
    return 0;
}

static DWORD WINAPI download_thread(LPVOID param)
{
    (void)param;
    wchar_t tmp[MAX_PATH], exe[MAX_PATH];
    char hex[65], sha_ansi[128];

    GetTempPathW(MAX_PATH, tmp);
    lstrcatW(tmp, L"ks_new.exe");
    DeleteFileW(tmp);

    PostMessage(g_hMain, WM_APP_UPD_STATUS, 2, 0);            /* downloading */
    if (FAILED(URLDownloadToFileW(NULL, g_updDownload, tmp, 0, NULL))) {
        InterlockedExchange(&g_updBusy, 0);
        PostMessage(g_hMain, WM_APP_UPD_DONE, 3, 0);          /* download failed */
        return 0;
    }

    if (g_updSha[0]) {
        WideCharToMultiByte(CP_ACP, 0, g_updSha, -1, sha_ansi, sizeof(sha_ansi), NULL, NULL);
        if (!sha256_file(tmp, hex) || _stricmp(hex, sha_ansi) != 0) {
            DeleteFileW(tmp);
            InterlockedExchange(&g_updBusy, 0);
            PostMessage(g_hMain, WM_APP_UPD_DONE, 4, 0);      /* hash mismatch */
            return 0;
        }
    }

    GetModuleFileNameW(NULL, exe, MAX_PATH);
    run_updater(tmp, exe);
    PostMessage(g_hMain, WM_APP_UPD_QUIT, 0, 0);              /* close so file unlocks */
    return 0;
}

/* ================= layout ================= */

static void do_layout(int W, int H)
{
    if (!g_hTitle) return;
    int m  = 20;                    /* side margin */
    int iw = W - 2 * m;
    if (iw < 120) return;

    /* title row */
    MoveWindow(g_hTitle,   m, 10, iw - 64, 24, TRUE);
    MoveWindow(g_hVersion, m + iw - 64, 16, 64, 18, TRUE);

    /* preset row: [ name combo ] [ Save ] [ Del ] */
    {
        int by = 40, bh = 28, bw = 56, gap = 8;
        int comboW = iw - 2 * bw - 2 * gap;
        if (comboW < 90) comboW = 90;
        MoveWindow(g_hPreset,     m, by, comboW, 220, TRUE);
        MoveWindow(g_hPresetSave, m + comboW + gap, by, bw, bh, TRUE);
        MoveWindow(g_hPresetDel,  m + comboW + gap + bw + gap, by, bw, bh, TRUE);
    }

    /* key-to-spam row: [ big key button ] [ C ][ S ][ A ][ W ] */
    {
        int ly = 76;
        int ky = 91, kh = 38;
        int mbw = 46, mgap = 6;
        int keyW = iw - (4 * mbw + 4 * mgap);
        MoveWindow(g_hLblSpam, m, ly, iw, 14, TRUE);
        if (keyW < 80) keyW = 80;
        MoveWindow(g_hSpamBtn, m, ky, keyW, kh, TRUE);
        int bx = m + keyW + mgap;
        MoveWindow(g_hModCtrl,  bx, ky, mbw, kh, TRUE); bx += mbw + mgap;
        MoveWindow(g_hModShift, bx, ky, mbw, kh, TRUE); bx += mbw + mgap;
        MoveWindow(g_hModAlt,   bx, ky, mbw, kh, TRUE); bx += mbw + mgap;
        MoveWindow(g_hModWin,   bx, ky, mbw, kh, TRUE);
    }

    /* interval row */
    {
        int ly = 137;
        int ey = 152, eh = 36, editW = 146;
        MoveWindow(g_hLblInt, m, ly, iw, 14, TRUE);
        MoveWindow(g_hInterval, m + 2, ey + 2, editW, eh - 4, TRUE);
        g_rcIntervalField.left   = m;
        g_rcIntervalField.top    = ey;
        g_rcIntervalField.right  = m + editW + 4;
        g_rcIntervalField.bottom = ey + eh;
        MoveWindow(g_hLblMs,   m + editW + 14, ey + 8, 40, 20, TRUE);
        MoveWindow(g_hLblHint, m + editW + 54, ey + 8, iw - editW - 54, 20, TRUE);
    }

    /* mode row */
    {
        int ly = 196;
        int ry = 211, rh = 36;
        MoveWindow(g_hLblMode, m, ly, iw, 14, TRUE);
        MoveWindow(g_hHold,   m,       ry, 112, rh, TRUE);
        MoveWindow(g_hToggle, m + 120, ry, 112, rh, TRUE);
    }

    /* activate row */
    {
        int ly = 255;
        int ry = 270, rh = 38;
        MoveWindow(g_hLblAct, m, ly, iw, 14, TRUE);
        MoveWindow(g_hActBtn, m, ry, iw, rh, TRUE);
    }

    /* bottom (anchored to the bottom edge): start/stop, status, updater */
    {
        int uh   = 26;
        int uy   = H - 12 - uh;         /* update row */
        int sy   = uy - 4 - 18;         /* status line */
        int bh   = 44;
        int ay   = sy - 6 - bh;         /* start/stop */
        int half = (iw - 12) / 2;
        MoveWindow(g_hStart,  m, ay, half, bh, TRUE);
        MoveWindow(g_hStop,   m + iw - half, ay, half, bh, TRUE);
        MoveWindow(g_hStatus, m, sy, iw, 18, TRUE);
        MoveWindow(g_hCheck,  m, uy, 168, uh, TRUE);
        MoveWindow(g_hLblAuto, m + iw - 156, uy + 3, 104, 18, TRUE);
        MoveWindow(g_hAuto,    m + iw - 52,  uy - 1, 52, 28, TRUE);
    }

    InvalidateRect(g_hMain, NULL, TRUE);
}

static void refresh_ui(void)
{
    wchar_t num[32];
    wsprintfW(num, L"%d", (int)g_interval);
    SetWindowTextW(g_hInterval, num);
    CheckRadioButton(g_hMain, ID_HOLD, ID_TOGGLE, g_mode == 1 ? ID_TOGGLE : ID_HOLD);
    InvalidateRect(g_hSpamBtn,  NULL, TRUE);
    InvalidateRect(g_hActBtn,   NULL, TRUE);
    InvalidateRect(g_hHold,     NULL, TRUE);
    InvalidateRect(g_hToggle,   NULL, TRUE);
    InvalidateRect(g_hModCtrl,  NULL, TRUE);
    InvalidateRect(g_hModShift, NULL, TRUE);
    InvalidateRect(g_hModAlt,   NULL, TRUE);
    InvalidateRect(g_hModWin,   NULL, TRUE);
}

/* ================= tray ================= */

static void tray_add(HWND h)
{
    ZeroMemory(&g_nid, sizeof(g_nid));
    g_nid.cbSize           = sizeof(g_nid);
    g_nid.hWnd             = h;
    g_nid.uID              = 1;
    g_nid.uFlags           = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_APP_TRAY;
    g_nid.hIcon            = g_hAppIcon ? g_hAppIcon : LoadIcon(NULL, IDI_APPLICATION);
    lstrcpynW(g_nid.szTip, APP_NAME L"  -  right-click for menu", 128);
    Shell_NotifyIconW(NIM_ADD, &g_nid);
    g_trayAdded = 1;
}

static void tray_remove(void)
{
    if (g_trayAdded) { Shell_NotifyIconW(NIM_DELETE, &g_nid); g_trayAdded = 0; }
}

static void show_main(HWND h)
{
    ShowWindow(h, SW_RESTORE);
    ShowWindow(h, SW_SHOW);
    SetForegroundWindow(h);
}

/* ================= presets ================= */

static void preset_sec(const wchar_t *name, wchar_t *sec, int n)
{
    lstrcpynW(sec, L"preset:", n);
    lstrcatW(sec, name);
}

static int preset_count(const wchar_t *path)
{
    return GetPrivateProfileIntW(L"presets", L"count", 0, path);
}

static void preset_name(const wchar_t *path, int i, wchar_t *out, int n)
{
    wchar_t key[32];
    wsprintfW(key, L"name%d", i);
    GetPrivateProfileStringW(L"presets", key, L"", out, n, path);
}

/* Trim leading/trailing spaces in place. */
static void preset_trim(wchar_t *s)
{
    wchar_t *p = s;
    while (*p == L' ' || *p == L'\t') p++;
    if (p != s) memmove(s, p, (wcslen(p) + 1) * sizeof(wchar_t));
    int n = (int)wcslen(s);
    while (n > 0 && (s[n - 1] == L' ' || s[n - 1] == L'\t')) s[--n] = 0;
}

static void preset_fill_combo(const wchar_t *select)
{
    wchar_t path[MAX_PATH];
    ini_default_path(path, MAX_PATH);
    SendMessageW(g_hPreset, CB_RESETCONTENT, 0, 0);
    int n = preset_count(path);
    for (int i = 0; i < n; i++) {
        wchar_t nm[128];
        preset_name(path, i, nm, 128);
        if (nm[0]) SendMessageW(g_hPreset, CB_ADDSTRING, 0, (LPARAM)nm);
    }
    if (select && select[0])
        SendMessageW(g_hPreset, CB_SELECTSTRING, (WPARAM)-1, (LPARAM)select);
}

static void preset_save(const wchar_t *name)
{
    wchar_t path[MAX_PATH], sec[160], num[32], nm[128];
    int n, idx = -1;

    ini_default_path(path, MAX_PATH);
    n = preset_count(path);
    for (int i = 0; i < n; i++) {
        preset_name(path, i, nm, 128);
        if (lstrcmpiW(nm, name) == 0) { idx = i; break; }
    }
    if (idx < 0) {
        wchar_t key[32];
        idx = n;
        wsprintfW(key, L"name%d", idx);
        WritePrivateProfileStringW(L"presets", key, name, path);
        wsprintfW(num, L"%d", idx + 1);
        WritePrivateProfileStringW(L"presets", L"count", num, path);
    }
    preset_sec(name, sec, 160);
    wsprintfW(num, L"%d", (int)g_spamVk);   WritePrivateProfileStringW(sec, L"spamVk",   num, path);
    wsprintfW(num, L"%d", (int)g_spamMods); WritePrivateProfileStringW(sec, L"spamMods", num, path);
    wsprintfW(num, L"%d", (int)g_actVk);    WritePrivateProfileStringW(sec, L"actVk",    num, path);
    wsprintfW(num, L"%d", (int)g_actMods);  WritePrivateProfileStringW(sec, L"actMods",  num, path);
    wsprintfW(num, L"%d", (int)g_interval); WritePrivateProfileStringW(sec, L"interval", num, path);
    wsprintfW(num, L"%d", (int)g_mode);     WritePrivateProfileStringW(sec, L"mode",     num, path);
}

static void preset_load(const wchar_t *name)
{
    wchar_t path[MAX_PATH], sec[160];
    ini_default_path(path, MAX_PATH);
    preset_sec(name, sec, 160);
    g_spamVk   = GetPrivateProfileIntW(sec, L"spamVk",   0,   path);
    g_spamMods = GetPrivateProfileIntW(sec, L"spamMods", 0,   path);
    g_actVk    = GetPrivateProfileIntW(sec, L"actVk",    0,   path);
    g_actMods  = GetPrivateProfileIntW(sec, L"actMods",  0,   path);
    g_interval = GetPrivateProfileIntW(sec, L"interval", 100, path);
    g_mode     = GetPrivateProfileIntW(sec, L"mode",     0,   path);
    if (g_interval < 1) g_interval = 100;
    refresh_ui();
    save_settings();
}

static void preset_delete(const wchar_t *name)
{
    wchar_t path[MAX_PATH], sec[160], cnt[32];
    int n, i, w = 0;

    ini_default_path(path, MAX_PATH);
    n = preset_count(path);
    for (i = 0; i < n; i++) {
        wchar_t one[128], key[32];
        preset_name(path, i, one, 128);
        if (one[0] && lstrcmpiW(one, name) != 0) {
            wsprintfW(key, L"name%d", w);
            WritePrivateProfileStringW(L"presets", key, one, path);
            w++;
        }
    }
    wsprintfW(cnt, L"%d", w);
    WritePrivateProfileStringW(L"presets", L"count", cnt, path);
    for (i = w; i < n; i++) {                 /* clear unused trailing slots */
        wchar_t key[32];
        wsprintfW(key, L"name%d", i);
        WritePrivateProfileStringW(L"presets", key, NULL, path);
    }
    preset_sec(name, sec, 160);               /* erase the preset's own values */
    {
        static const wchar_t *keys[] = { L"spamVk", L"spamMods", L"actVk",
                                         L"actMods", L"interval", L"mode" };
        for (i = 0; i < 6; i++) WritePrivateProfileStringW(sec, keys[i], NULL, path);
    }
}

/* ================= window ================= */

static HWND mk(const wchar_t *cls, const wchar_t *txt, DWORD style,
               int x, int y, int w, int h, int id, HINSTANCE hi)
{
    return CreateWindowW(cls, txt, WS_CHILD | WS_VISIBLE | style,
                         x, y, w, h, g_hMain, (HMENU)(INT_PTR)id, hi, NULL);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (g_wmTaskbarCreated && msg == g_wmTaskbarCreated) {
        tray_add(hwnd);              /* explorer restarted: re-add the tray icon */
        return 0;
    }

    switch (msg) {
    case WM_CREATE: {
        HINSTANCE hi = ((LPCREATESTRUCTW)lp)->hInstance;
        g_hMain = hwnd;

        g_fTitle = CreateFontW(-25, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                               DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        g_fBold  = CreateFontW(-17, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                               DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        g_fNorm  = CreateFontW(-17, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                               DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        g_fSmall = CreateFontW(-13, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                               DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

        g_hTitle   = mk(L"STATIC", APP_NAME, SS_LEFT, 24, 16, 300, 34, ID_TITLE, hi);
        g_hVersion = mk(L"STATIC", L"v" APP_VERSION, SS_RIGHT, 300, 24, 156, 22, ID_VERSION, hi);

        /* preset row (renamed later by do_layout) */
        g_hPreset = CreateWindowW(L"COMBOBOX", L"",
                                  WS_CHILD | WS_VISIBLE | WS_VSCROLL |
                                  CBS_DROPDOWN | CBS_AUTOHSCROLL,
                                  0, 0, 100, 220, hwnd, (HMENU)(INT_PTR)ID_PRESET, hi, NULL);
        g_hPresetSave = mk(L"BUTTON", L"", BS_OWNERDRAW, 0, 0, 56, 28, ID_PRESET_SAVE, hi);
        g_hPresetDel  = mk(L"BUTTON", L"", BS_OWNERDRAW, 0, 0, 56, 28, ID_PRESET_DEL, hi);

        g_hLblSpam = mk(L"STATIC", L"KEY TO SPAM", SS_LEFT, 24, 64, 432, 18, ID_LBL_SPAM, hi);
        g_hSpamBtn = mk(L"BUTTON", L"", BS_OWNERDRAW, 24, 84, 432, 42, ID_SPAM_BTN, hi);
        g_hModCtrl  = mk(L"BUTTON", L"", BS_OWNERDRAW, 0, 0, 46, 38, ID_MOD_CTRL, hi);
        g_hModShift = mk(L"BUTTON", L"", BS_OWNERDRAW, 0, 0, 46, 38, ID_MOD_SHIFT, hi);
        g_hModAlt   = mk(L"BUTTON", L"", BS_OWNERDRAW, 0, 0, 46, 38, ID_MOD_ALT, hi);
        g_hModWin   = mk(L"BUTTON", L"", BS_OWNERDRAW, 0, 0, 46, 38, ID_MOD_WIN, hi);

        g_hLblInt = mk(L"STATIC", L"INTERVAL (MS)", SS_LEFT, 24, 142, 200, 18, ID_LBL_INT, hi);
        g_hInterval = mk(L"EDIT", L"100", ES_NUMBER | ES_AUTOHSCROLL,
                         26, 163, 146, 38, ID_INTERVAL, hi);
        g_hLblMs   = mk(L"STATIC", L"ms", SS_LEFT, 184, 171, 40, 24, ID_LBL_MS, hi);
        g_hLblHint = mk(L"STATIC", L"1 or more  -  no upper limit", SS_LEFT, 232, 171, 224, 24, ID_LBL_HINT, hi);

        g_hLblMode = mk(L"STATIC", L"MODE", SS_LEFT, 24, 220, 200, 18, ID_LBL_MODE, hi);
        g_hHold   = mk(L"BUTTON", L"Hold", BS_OWNERDRAW, 24, 240, 112, 40, ID_HOLD, hi);
        g_hToggle = mk(L"BUTTON", L"Toggle", BS_OWNERDRAW, 140, 240, 112, 40, ID_TOGGLE, hi);

        g_hLblAct = mk(L"STATIC", L"ACTIVATE KEY", SS_LEFT, 24, 300, 432, 18, ID_LBL_ACT, hi);
        g_hActBtn = mk(L"BUTTON", L"", BS_OWNERDRAW, 24, 320, 432, 42, ID_ACT_BTN, hi);

        g_hStart = mk(L"BUTTON", L"Start", BS_OWNERDRAW, 24, 378, 210, 48, ID_START, hi);
        g_hStop  = mk(L"BUTTON", L"Stop",  BS_OWNERDRAW, 246, 378, 210, 48, ID_STOP, hi);

        g_hStatus = mk(L"STATIC", L"", SS_LEFT, 24, 436, 432, 22, ID_STATUS, hi);

        g_hCheck = mk(L"BUTTON", L"", BS_OWNERDRAW, 24, 466, 168, 30, ID_CHECKUPD, hi);
        g_hLblAuto = mk(L"STATIC", L"Auto-update", SS_RIGHT, 296, 472, 104, 20, ID_LBL_AUTO, hi);
        g_hAuto    = mk(L"BUTTON", L"", BS_OWNERDRAW, 404, 468, 52, 26, ID_AUTOUPDATE, hi);

        /* app icon for the window + tray */
        g_hAppIcon = LoadIconW(hi, MAKEINTRESOURCEW(1));
        if (!g_hAppIcon) g_hAppIcon = LoadIcon(NULL, IDI_APPLICATION);

        /* fonts on statics + edit + combo */
        SendMessageW(g_hTitle, WM_SETFONT, (WPARAM)g_fTitle, TRUE);
        SendMessageW(g_hVersion, WM_SETFONT, (WPARAM)g_fSmall, TRUE);
        SendMessageW(g_hLblSpam, WM_SETFONT, (WPARAM)g_fSmall, TRUE);
        SendMessageW(g_hLblInt, WM_SETFONT, (WPARAM)g_fSmall, TRUE);
        SendMessageW(g_hLblMode, WM_SETFONT, (WPARAM)g_fSmall, TRUE);
        SendMessageW(g_hLblAct, WM_SETFONT, (WPARAM)g_fSmall, TRUE);
        SendMessageW(g_hLblMs, WM_SETFONT, (WPARAM)g_fNorm, TRUE);
        SendMessageW(g_hLblHint, WM_SETFONT, (WPARAM)g_fNorm, TRUE);
        SendMessageW(g_hLblAuto, WM_SETFONT, (WPARAM)g_fNorm, TRUE);
        SendMessageW(g_hInterval, WM_SETFONT, (WPARAM)g_fNorm, TRUE);
        SendMessageW(g_hStatus, WM_SETFONT, (WPARAM)g_fNorm, TRUE);
        SendMessageW(g_hPreset, WM_SETFONT, (WPARAM)g_fNorm, TRUE);
        SendMessageW(g_hInterval, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELONG(10, 10));

        /* subclass owner-draw buttons for hover tracking */
        {
            HWND btns[] = { g_hSpamBtn, g_hActBtn, g_hHold, g_hToggle,
                            g_hStart, g_hStop, g_hCheck, g_hAuto,
                            g_hModCtrl, g_hModShift, g_hModAlt, g_hModWin,
                            g_hPresetSave, g_hPresetDel };
            for (int i = 0; i < (int)(sizeof(btns) / sizeof(btns[0])); i++) {
                WNDPROC old = (WNDPROC)SetWindowLongPtrW(btns[i], GWLP_WNDPROC, (LONG_PTR)btn_subproc);
                if (!g_origBtnProc) g_origBtnProc = old;
            }
        }

        load_settings();
        preset_fill_combo(NULL);
        tray_add(hwnd);
        {
            RECT cr;
            GetClientRect(hwnd, &cr);
            do_layout(cr.right, cr.bottom);
        }
        SetTimer(hwnd, TIMER_STATUS, 120, NULL);
        if (g_autoUpdate) SetTimer(hwnd, TIMER_LAUNCH, 400, NULL);   /* one-shot auto check */
        return 0;
    }

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        FillRect(dc, &rc, g_brBg);
        /* dark field behind the interval edit */
        rrect(dc, g_rcIntervalField.left, g_rcIntervalField.top,
              g_rcIntervalField.right - g_rcIntervalField.left,
              g_rcIntervalField.bottom - g_rcIntervalField.top,
              10, C_FIELD, 1, C_BORDER);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_SIZE:
        if (wp != SIZE_MINIMIZED)
            do_layout(LOWORD(lp), HIWORD(lp));
        return 0;

    case WM_GETMINMAXINFO: {
        MINMAXINFO *mmi = (MINMAXINFO *)lp;
        RECT r = { 0, 0, MIN_W, MIN_H };
        AdjustWindowRectEx(&r, GetWindowLongW(hwnd, GWL_STYLE), FALSE,
                           GetWindowLongW(hwnd, GWL_EXSTYLE));
        mmi->ptMinTrackSize.x = r.right - r.left;
        mmi->ptMinTrackSize.y = r.bottom - r.top;
        return 0;
    }

    case WM_SYSCOMMAND:
        if ((wp & 0xFFF0) == SC_MINIMIZE) {      /* minimize -> hide to tray */
            ShowWindow(hwnd, SW_HIDE);
            return 0;
        }
        break;

    case WM_APP_TRAY:
        if (lp == WM_LBUTTONDBLCLK) {
            show_main(hwnd);
        } else if (lp == WM_RBUTTONUP) {
            POINT pt;
            HMENU menu;
            int cmd;
            GetCursorPos(&pt);
            SetForegroundWindow(hwnd);
            menu = CreatePopupMenu();
            AppendMenuW(menu, MF_STRING, IDM_TRAY_SHOW, L"Show Key Spammer");
            AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
            AppendMenuW(menu, MF_STRING, IDM_TRAY_EXIT, L"Exit");
            cmd = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY,
                                 pt.x, pt.y, 0, hwnd, NULL);
            DestroyMenu(menu);
            if (cmd == IDM_TRAY_SHOW)      show_main(hwnd);
            else if (cmd == IDM_TRAY_EXIT) DestroyWindow(hwnd);
        }
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_DRAWITEM:
        if (((LPDRAWITEMSTRUCT)lp)->CtlType == ODT_BUTTON) {
            owner_draw((LPDRAWITEMSTRUCT)lp);
            return TRUE;
        }
        break;

    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)wp;
        HWND ctl = (HWND)lp;
        SetBkMode(dc, TRANSPARENT);
        if (ctl == g_hTitle)        SetTextColor(dc, C_TEXT);
        else if (ctl == g_hStatus) {
            if (g_capturing)     SetTextColor(dc, C_ACCENT);
            else if (g_spamming) SetTextColor(dc, C_GREEN_H);
            else                 SetTextColor(dc, C_MUTED);
        }
        else if (ctl == g_hLblSpam || ctl == g_hLblInt || ctl == g_hLblMode ||
                 ctl == g_hLblAct || ctl == g_hLblHint || ctl == g_hVersion) SetTextColor(dc, C_MUTED);
        else SetTextColor(dc, C_TEXT);
        return (LRESULT)g_brBg;
    }

    case WM_CTLCOLOREDIT: {
        HDC dc = (HDC)wp;
        SetTextColor(dc, C_TEXT);
        SetBkColor(dc, C_FIELD);
        return (LRESULT)g_brField;
    }

    case WM_TIMER:
        if (wp == TIMER_CAPTURE) {
            capture_tick();
        } else if (wp == TIMER_LAUNCH) {
            KillTimer(hwnd, TIMER_LAUNCH);
            if (g_autoUpdate) CreateThread(NULL, 0, update_thread, (LPVOID)(INT_PTR)1, 0, NULL);
        } else if (wp == TIMER_STATUS) {
            wchar_t s[128];
            if (g_capturing)
                wcscpy(s, L"Waiting for a key press...");
            else if (g_spamming)
                wsprintfW(s, L"SPAMMING   -   %d keys sent", (int)g_sendCount);
            else if (!g_spamVk)
                wcscpy(s, L"Set a key to spam first");
            else if (!g_actVk)
                wcscpy(s, L"Idle  -  or click Start / set an Activate key");
            else
                wcscpy(s, L"Idle  -  press the Activate key or click Start");
            SetWindowTextW(g_hStatus, s);
        }
        return 0;

    case WM_APP_UPD_STATUS:
        if (wp == 1) SetWindowTextW(g_hStatus, L"Checking for updates...");
        else if (wp == 2) SetWindowTextW(g_hStatus, L"Downloading update...");
        return 0;

    case WM_APP_UPD_PROMPT: {
        wchar_t m[512];
        wsprintfW(m, L"A new version (%s) is available.\n\nDownload and install it now?\n"
                     L"The app will close, update, and restart.",
                  g_updVersion);
        if (MessageBoxW(hwnd, m, APP_NAME, MB_ICONQUESTION | MB_YESNO) == IDYES) {
            CreateThread(NULL, 0, download_thread, NULL, 0, NULL);
        } else {
            InterlockedExchange(&g_updBusy, 0);
        }
        return 0;
    }

    case WM_APP_UPD_DONE: {
        int res = (int)wp;
        int silent = (int)lp;
        if (!silent) {
            if (res == 0)      MessageBoxW(hwnd, L"You are running the latest version.", APP_NAME, MB_ICONINFORMATION);
            else if (res == 1) MessageBoxW(hwnd, L"Could not check for updates (network error).", APP_NAME, MB_ICONWARNING);
            else if (res == 2) MessageBoxW(hwnd, L"Update manifest is missing or invalid.", APP_NAME, MB_ICONWARNING);
            else if (res == 3) MessageBoxW(hwnd, L"Update download failed.", APP_NAME, MB_ICONWARNING);
            else if (res == 4) MessageBoxW(hwnd, L"Update failed: checksum mismatch (file may be corrupt).", APP_NAME, MB_ICONERROR);
        }
        InterlockedExchange(&g_updBusy, 0);
        return 0;
    }

    case WM_APP_UPD_QUIT:
        DestroyWindow(hwnd);
        return 0;

    case WM_COMMAND: {
        int id = LOWORD(wp), code = HIWORD(wp);
        if (id == ID_SPAM_BTN && code == BN_CLICKED) { begin_capture(1); return 0; }
        if (id == ID_ACT_BTN && code == BN_CLICKED) { begin_capture(2); return 0; }
        if (id == ID_START) { g_manual = 1; return 0; }
        if (id == ID_STOP)  { g_manual = 0; g_toggle = 0; return 0; }
        if (id == ID_HOLD)   { g_mode = 0; CheckRadioButton(hwnd, ID_HOLD, ID_TOGGLE, ID_HOLD);
                               InvalidateRect(g_hHold, NULL, TRUE); InvalidateRect(g_hToggle, NULL, TRUE); save_settings(); return 0; }
        if (id == ID_TOGGLE) { g_mode = 1; CheckRadioButton(hwnd, ID_HOLD, ID_TOGGLE, ID_TOGGLE);
                               InvalidateRect(g_hHold, NULL, TRUE); InvalidateRect(g_hToggle, NULL, TRUE); save_settings(); return 0; }
        if (id == ID_AUTOUPDATE && code == BN_CLICKED) {
            g_autoUpdate = !g_autoUpdate;
            InvalidateRect(g_hAuto, NULL, TRUE);
            save_settings();
            return 0;
        }
        if (id == ID_CHECKUPD && code == BN_CLICKED) {
            if (g_updBusy) { SetWindowTextW(g_hStatus, L"Update check already running..."); return 0; }
            CreateThread(NULL, 0, update_thread, (LPVOID)(INT_PTR)0, 0, NULL);
            return 0;
        }
        if (id == ID_INTERVAL && code == EN_CHANGE) {
            wchar_t t[32];
            GetWindowTextW(g_hInterval, t, 32);
            long v = wcstol(t, NULL, 10);
            if (t[0] == 0 || v < 1) v = 1;
            g_interval = (LONG)v;
            save_settings();
            return 0;
        }
        /* modifier combo picker */
        if (id == ID_MOD_CTRL || id == ID_MOD_SHIFT || id == ID_MOD_ALT || id == ID_MOD_WIN) {
            int bit = (id == ID_MOD_CTRL)  ? KSM_CTRL  :
                      (id == ID_MOD_SHIFT) ? KSM_SHIFT :
                      (id == ID_MOD_ALT)   ? KSM_ALT   : KSM_WIN;
            g_spamMods = (int)g_spamMods ^ bit;
            InvalidateRect(g_hModCtrl, NULL, TRUE);
            InvalidateRect(g_hModShift, NULL, TRUE);
            InvalidateRect(g_hModAlt, NULL, TRUE);
            InvalidateRect(g_hModWin, NULL, TRUE);
            InvalidateRect(g_hSpamBtn, NULL, TRUE);
            save_settings();
            return 0;
        }
        /* presets */
        if (id == ID_PRESET_SAVE && code == BN_CLICKED) {
            wchar_t nm[128];
            GetWindowTextW(g_hPreset, nm, 128);
            preset_trim(nm);
            if (nm[0] == 0) { SetWindowTextW(g_hStatus, L"Type a name in the box, then Save"); return 0; }
            preset_save(nm);
            preset_fill_combo(nm);
            SetWindowTextW(g_hStatus, L"Preset saved");
            return 0;
        }
        if (id == ID_PRESET_DEL && code == BN_CLICKED) {
            wchar_t nm[128];
            int sel = (int)SendMessageW(g_hPreset, CB_GETCURSEL, 0, 0);
            if (sel >= 0) SendMessageW(g_hPreset, CB_GETLBTEXT, sel, (LPARAM)nm);
            else { GetWindowTextW(g_hPreset, nm, 128); preset_trim(nm); }
            if (nm[0] == 0) return 0;
            preset_delete(nm);
            preset_fill_combo(NULL);
            SetWindowTextW(g_hStatus, L"Preset deleted");
            return 0;
        }
        if (id == ID_PRESET && code == CBN_SELCHANGE) {
            wchar_t nm[128];
            int sel = (int)SendMessageW(g_hPreset, CB_GETCURSEL, 0, 0);
            if (sel >= 0) {
                SendMessageW(g_hPreset, CB_GETLBTEXT, sel, (LPARAM)nm);
                preset_load(nm);
                SetWindowTextW(g_hStatus, L"Preset loaded");
            }
            return 0;
        }
        return 0;
    }

    case WM_DESTROY:
        save_settings();
        tray_remove();
        g_quit = 1;
        KillTimer(hwnd, TIMER_STATUS);
        KillTimer(hwnd, TIMER_CAPTURE);
        KillTimer(hwnd, TIMER_LAUNCH);
        if (g_fTitle) DeleteObject(g_fTitle);
        if (g_fNorm)  DeleteObject(g_fNorm);
        if (g_fBold)  DeleteObject(g_fBold);
        if (g_fSmall) DeleteObject(g_fSmall);
        if (g_brField) DeleteObject(g_brField);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR cmd, int show)
{
    (void)hPrev; (void)cmd;

    g_brBg = CreateSolidBrush(C_BG);
    g_brField = CreateSolidBrush(C_FIELD);

    const wchar_t *cls = L"KeySpammerWnd";
    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = g_brBg;
    wc.lpszClassName = cls;
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(1));
    if (!wc.hIcon) wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    wc.hIconSm = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                   GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    if (!wc.hIconSm) wc.hIconSm = LoadIcon(NULL, IDI_APPLICATION);
    if (!RegisterClassExW(&wc)) return 1;

    g_wmTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU |
                  WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_THICKFRAME;
    RECT rc = { 0, 0, WIN_W, WIN_H };
    AdjustWindowRect(&rc, style, FALSE);
    int ww = rc.right - rc.left, wh = rc.bottom - rc.top;
    int x = (GetSystemMetrics(SM_CXSCREEN) - ww) / 2;
    int y = (GetSystemMetrics(SM_CYSCREEN) - wh) / 2;
    if (x < 0) x = 0;
    if (y < 0) y = 0;

    HWND hwnd = CreateWindowExW(0, cls, APP_NAME, style, x, y, ww, wh, NULL, NULL, hInst, NULL);
    if (!hwnd) return 1;
    g_hMain = hwnd;

    HANDLE th = CreateThread(NULL, 0, input_thread, NULL, 0, NULL);
    if (th) CloseHandle(th);

    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return (int)msg.wParam;
}
