// Finds, moves and restyles the game's windows through ordinary Windows calls.
// It never sends keys or clicks to another window, and never opens the game process.
#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <tlhelp32.h>
#include <stdint.h>
#include <wchar.h>

#define MAX_FOUND 8
#define MONITOR_FIELDS 9
#define WINDOW_FIELDS 7

static HWND g_found[MAX_FOUND];
static int g_found_count;

// ---- Monitors ----

typedef struct { int64_t *out; size_t cap; int32_t count; } MonitorList;

static BOOL CALLBACK add_monitor(HMONITOR mon, HDC dc, LPRECT rc, LPARAM lp) {
    (void)dc; (void)rc;
    MonitorList *l = (MonitorList *)lp;
    if ((size_t)(l->count + 1) * MONITOR_FIELDS > l->cap) return FALSE;
    MONITORINFO mi = { .cbSize = sizeof mi };
    if (!GetMonitorInfoW(mon, &mi)) return TRUE;
    int64_t *o = l->out + (size_t)l->count * MONITOR_FIELDS;
    const RECT *r[2] = { &mi.rcMonitor, &mi.rcWork };
    for (int i = 0; i < 2; i++) {
        *o++ = r[i]->left; *o++ = r[i]->top;
        *o++ = r[i]->right - r[i]->left; *o++ = r[i]->bottom - r[i]->top;
    }
    *o = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
    l->count++;
    return TRUE;
}

int32_t dualbox_monitors(int64_t *out, size_t cap) {
    MonitorList l = { out, cap, 0 };
    EnumDisplayMonitors(NULL, NULL, add_monitor, (LPARAM)&l);
    return l.count;
}

// ---- Game windows ----

typedef struct { DWORD pids[32]; int pid_count; int64_t *out; size_t cap; int32_t count; } WindowList;

// The rectangle you can see, without the invisible resize border Windows adds.
static RECT visible_rect(HWND h) {
    RECT r = {0};
    if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r))) GetWindowRect(h, &r);
    return r;
}

static BOOL CALLBACK add_window(HWND h, LPARAM lp) {
    WindowList *l = (WindowList *)lp;
    if (!IsWindowVisible(h) || GetWindow(h, GW_OWNER)) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    bool ours = false;
    for (int i = 0; i < l->pid_count; i++) ours |= l->pids[i] == pid;
    if (!ours) return TRUE;
    if (l->count >= MAX_FOUND || (size_t)(l->count + 1) * WINDOW_FIELDS > l->cap) return FALSE;
    RECT r = visible_rect(h);
    if (r.right <= r.left || r.bottom <= r.top) return TRUE;
    int64_t *o = l->out + (size_t)l->count * WINDOW_FIELDS;
    o[0] = (int64_t)(intptr_t)h;
    o[1] = r.left; o[2] = r.top; o[3] = r.right - r.left; o[4] = r.bottom - r.top;
    o[5] = (GetWindowLongPtrW(h, GWL_STYLE) & WS_CAPTION) == WS_CAPTION;
    o[6] = IsIconic(h) != 0;
    g_found[l->count++] = h;
    return TRUE;
}

int32_t dualbox_windows(const uint8_t *exe, size_t exe_len, int64_t *out, size_t cap) {
    wchar_t name[MAX_PATH] = {0};
    if (!MultiByteToWideChar(CP_UTF8, 0, (const char *)exe, (int)exe_len, name, MAX_PATH - 1)) return 0;
    WindowList l = { .out = out, .cap = cap };
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe = { .dwSize = sizeof pe };
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
        if (_wcsicmp(pe.szExeFile, name) == 0 && l.pid_count < 32) l.pids[l.pid_count++] = pe.th32ProcessID;
    }
    CloseHandle(snap);
    if (l.pid_count) EnumWindows(add_window, (LPARAM)&l);
    g_found_count = l.count;
    return l.count;
}

// Only windows from the latest search can be changed, and only while they respond.
static HWND usable(int64_t id) {
    HWND h = (HWND)(intptr_t)id;
    for (int i = 0; i < g_found_count; i++) {
        if (g_found[i] == h) return IsWindow(h) && !IsHungAppWindow(h) ? h : NULL;
    }
    return NULL;
}

int32_t dualbox_place(int64_t id, int64_t x, int64_t y, int64_t w, int64_t h) {
    HWND win = usable(id);
    if (!win) return 0;
    if (IsIconic(win) || IsZoomed(win)) ShowWindow(win, SW_SHOWNOACTIVATE);
    RECT outer, seen = visible_rect(win);
    if (!GetWindowRect(win, &outer)) return 0;
    int left = seen.left - outer.left, top = seen.top - outer.top;
    int right = outer.right - seen.right, bottom = outer.bottom - seen.bottom;
    return SetWindowPos(win, NULL, (int)x - left, (int)y - top, (int)w + left + right, (int)h + top + bottom,
                        SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS) != 0;
}

int32_t dualbox_set_title(int64_t id, int32_t show) {
    HWND win = usable(id);
    if (!win) return 0;
    const LONG_PTR bits = WS_CAPTION | WS_THICKFRAME;
    LONG_PTR old = GetWindowLongPtrW(win, GWL_STYLE);
    LONG_PTR want = show ? old | bits : old & ~bits;
    if (want == old) return 1;
    SetLastError(0);
    if (!SetWindowLongPtrW(win, GWL_STYLE, want) && GetLastError()) return 0;
    return SetWindowPos(win, NULL, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER |
                        SWP_NOOWNERZORDER | SWP_NOACTIVATE) != 0;
}

// ---- Right-clicks on this tool's own window (the ui library drops them) ----

static bool g_clicked;
static POINT g_click;

static LRESULT CALLBACK on_message(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data) {
    (void)data;
    if (msg == WM_RBUTTONUP) {
        g_click = (POINT){ (short)LOWORD(lp), (short)HIWORD(lp) };
        g_clicked = true;
    }
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(h, on_message, id);
    return DefSubclassProc(h, msg, wp, lp);
}

static BOOL CALLBACK listen_on(HWND h, LPARAM lp) {
    wchar_t cls[64] = {0};
    GetClassNameW(h, cls, 64);
    if (wcscmp(cls, L"BloodUiWindowClass") != 0) return TRUE;
    *(HWND *)lp = h;
    return FALSE;
}

// Writes the last right-click in hundredths of a point. Call from the window's own thread.
int32_t dualbox_right_click(int64_t *out, size_t cap) {
    static HWND self;
    if (!self) {
        EnumThreadWindows(GetCurrentThreadId(), listen_on, (LPARAM)&self);
        if (self) SetWindowSubclass(self, on_message, 1, 0);
    }
    if (!g_clicked || cap < 2) return 0;
    g_clicked = false;
    UINT dpi = GetDpiForWindow(self);
    if (!dpi) dpi = 96;
    out[0] = (int64_t)g_click.x * 9600 / dpi;
    out[1] = (int64_t)g_click.y * 9600 / dpi;
    return 1;
}
