// Finds, moves and restyles the game's windows through ordinary Windows calls.
// It never sends keys or clicks to another window, and never opens the game process.
#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <tlhelp32.h>
#include <commdlg.h>
#include <shellapi.h>
#include <stdint.h>
#include <wchar.h>

#define MAX_FOUND 8
#define MONITOR_FIELDS 9
#define WINDOW_FIELDS 9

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

typedef struct { DWORD pids[32]; int pid_count; int order[MAX_FOUND]; int64_t *out; size_t cap; int32_t count; } WindowList;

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
    int at = 0;
    while (at < l->pid_count && l->pids[at] != pid) at++;
    if (at == l->pid_count) return TRUE;
    if (l->count >= MAX_FOUND || (size_t)(l->count + 1) * WINDOW_FIELDS > l->cap) return FALSE;
    RECT r = visible_rect(h);
    WINDOWPLACEMENT wp = { .length = sizeof wp };
    if (IsIconic(h) && GetWindowPlacement(h, &wp)) r = wp.rcNormalPosition; // where it will return to
    if (r.right <= r.left || r.bottom <= r.top) return TRUE;
    int64_t *o = l->out + (size_t)l->count * WINDOW_FIELDS;
    o[0] = (int64_t)(intptr_t)h;
    o[1] = r.left; o[2] = r.top; o[3] = r.right - r.left; o[4] = r.bottom - r.top;
    o[5] = (GetWindowLongPtrW(h, GWL_STYLE) & WS_CAPTION) == WS_CAPTION;
    o[6] = IsIconic(h) != 0;
    o[7] = (GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    o[8] = IsHungAppWindow(h) != 0;
    l->order[l->count] = at;
    g_found[l->count++] = h;
    return TRUE;
}

// Windows lists processes oldest first, so this puts the game that started first in front.
static void sort_by_start(WindowList *l) {
    for (int i = 1; i < l->count; i++) {
        for (int j = i; j > 0 && l->order[j] < l->order[j - 1]; j--) {
            int n = l->order[j]; l->order[j] = l->order[j - 1]; l->order[j - 1] = n;
            int64_t row[WINDOW_FIELDS], *b = l->out + (size_t)j * WINDOW_FIELDS, *a = b - WINDOW_FIELDS;
            memcpy(row, a, sizeof row); memcpy(a, b, sizeof row); memcpy(b, row, sizeof row);
        }
    }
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
    sort_by_start(&l);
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

// ---- Identify: a label shown over each game for a moment ----
// These are this tool's own windows. Clicks pass through them and they never take focus.

#define LABEL_CLASS L"DualBoxLabel"
#define LABEL_MS 3000

typedef struct { HWND win; wchar_t number[8]; wchar_t name[32]; COLORREF color; } Label;
static Label g_labels[2];

static void hide_labels(void) {
    for (int i = 0; i < 2; i++) {
        if (g_labels[i].win) DestroyWindow(g_labels[i].win);
        g_labels[i].win = NULL;
    }
}

static void draw_line(HDC dc, const wchar_t *text, RECT area, int height, int weight) {
    HFONT font = CreateFontW(-height, 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    HGDIOBJ old = SelectObject(dc, font);
    DrawTextW(dc, text, -1, &area, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, old);
    DeleteObject(font);
}

static LRESULT CALLBACK label_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    int64_t i = GetWindowLongPtrW(h, GWLP_USERDATA) - 1;
    if (msg == WM_TIMER) {
        if (i >= 0) g_labels[i].win = NULL;
        DestroyWindow(h);
        return 0;
    }
    if (msg == WM_PAINT && i >= 0) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT all;
        GetClientRect(h, &all);
        HBRUSH fill = CreateSolidBrush(g_labels[i].color);
        FillRect(dc, &all, fill);
        DeleteObject(fill);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
        RECT top = all, low = all;
        top.bottom = low.top = all.bottom * 62 / 100;
        low.bottom -= all.bottom / 12;
        draw_line(dc, g_labels[i].number, top, all.bottom / 2, FW_BOLD);
        draw_line(dc, g_labels[i].name, low, all.bottom / 5, FW_SEMIBOLD);
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// Labels the game in place `slot` (0 or 1) with its client number and the place's name.
int32_t dualbox_identify(int64_t id, int64_t slot, int64_t client, const uint8_t *name, size_t len) {
    static ATOM cls;
    HWND game = usable(id);
    if (!game || IsIconic(game) || slot < 0 || slot > 1) return 0;
    if (!cls) {
        WNDCLASSW wc = { .lpfnWndProc = label_proc, .hInstance = GetModuleHandleW(NULL), .lpszClassName = LABEL_CLASS };
        if (!(cls = RegisterClassW(&wc))) return 0;
    }
    Label *l = &g_labels[slot];
    if (l->win) DestroyWindow(l->win);
    *l = (Label){ .color = slot ? RGB(180, 105, 5) : RGB(37, 99, 235) };
    l->number[0] = (wchar_t)(L'0' + client);
    MultiByteToWideChar(CP_UTF8, 0, (const char *)name, (int)len, l->name, 31);
    RECT r = visible_rect(game);
    int dpi = (int)GetDpiForWindow(game), w = 300 * dpi / 96, h = 220 * dpi / 96;
    if (w > r.right - r.left) w = r.right - r.left;
    if (h > r.bottom - r.top) h = r.bottom - r.top;
    l->win = CreateWindowExW(WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                             LABEL_CLASS, l->name, WS_POPUP, (r.left + r.right - w) / 2, (r.top + r.bottom - h) / 2, w, h,
                             NULL, NULL, GetModuleHandleW(NULL), NULL);
    if (!l->win) return 0;
    SetWindowLongPtrW(l->win, GWLP_USERDATA, slot + 1);
    SetLayeredWindowAttributes(l->win, 0, 235, LWA_ALPHA);
    SetTimer(l->win, 1, LABEL_MS, NULL);
    ShowWindow(l->win, SW_SHOWNOACTIVATE);
    return 1;
}

int32_t dualbox_place(int64_t id, int64_t x, int64_t y, int64_t w, int64_t h) {
    HWND win = usable(id);
    if (!win) return 0;
    hide_labels(); // they would be left behind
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

int32_t dualbox_set_top(int64_t id, int32_t on) {
    HWND win = usable(id);
    return win && SetWindowPos(win, on ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                               SWP_NOMOVE | SWP_NOSIZE | SWP_NOOWNERZORDER | SWP_NOACTIVATE);
}

// ---- Sound: each program's own volume, as in the Windows volume mixer ----

static const GUID k_enumerator_class = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
static const GUID k_enumerator = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
static const GUID k_manager2 = {0x77AA99A0, 0x1BD6, 0x484F, {0x8B, 0xC7, 0x2C, 0x65, 0x4C, 0x9A, 0x9B, 0x6F}};
static const GUID k_control2 = {0xBFB7FF88, 0x7239, 0x4FC9, {0x8F, 0xA2, 0x07, 0xC9, 0x50, 0xBE, 0x9C, 0x6D}};
static const GUID k_volume = {0x87CE5498, 0x68D6, 0x44E5, {0x92, 0x15, 0x6D, 0xA4, 0x7E, 0xF8, 0x83, 0xD8}};

typedef struct { DWORD pid; bool write, again; float level; BOOL mute; int found, changed; } Sound;

static void visit_session(IAudioSessionControl *c, Sound *s) {
    IAudioSessionControl2 *c2 = NULL;
    ISimpleAudioVolume *v = NULL;
    DWORD pid = 0;
    if (SUCCEEDED(IAudioSessionControl_QueryInterface(c, &k_control2, (void **)&c2)) &&
        SUCCEEDED(IAudioSessionControl2_GetProcessId(c2, &pid)) && pid == s->pid &&
        SUCCEEDED(IAudioSessionControl_QueryInterface(c, &k_volume, (void **)&v))) {
        float level = 1.0f;
        BOOL mute = FALSE;
        ISimpleAudioVolume_GetMasterVolume(v, &level);
        ISimpleAudioVolume_GetMute(v, &mute);
        if (s->write) {
            float diff = level - s->level;
            bool level_differs = diff > 0.004f || diff < -0.004f, mute_differs = !mute != !s->mute;
            if (level_differs || s->again) ISimpleAudioVolume_SetMasterVolume(v, s->level, NULL);
            if (mute_differs) ISimpleAudioVolume_SetMute(v, s->mute, NULL);
            s->changed += level_differs || mute_differs;
        } else {
            s->level = level;
        }
        s->found++;
    }
    if (v) ISimpleAudioVolume_Release(v);
    if (c2) IAudioSessionControl2_Release(c2);
}

static void visit_device(IMMDevice *dev, Sound *s) {
    IAudioSessionManager2 *mgr = NULL;
    IAudioSessionEnumerator *list = NULL;
    int n = 0;
    if (SUCCEEDED(IMMDevice_Activate(dev, &k_manager2, CLSCTX_ALL, NULL, (void **)&mgr)) &&
        SUCCEEDED(IAudioSessionManager2_GetSessionEnumerator(mgr, &list)) &&
        SUCCEEDED(IAudioSessionEnumerator_GetCount(list, &n))) {
        for (int i = 0; i < n; i++) {
            IAudioSessionControl *c = NULL;
            if (FAILED(IAudioSessionEnumerator_GetSession(list, i, &c))) continue;
            visit_session(c, s);
            IAudioSessionControl_Release(c);
        }
    }
    if (list) IAudioSessionEnumerator_Release(list);
    if (mgr) IAudioSessionManager2_Release(mgr);
}

// Covers every playback device, since a game can be sent to one that isn't the default.
static void visit_sounds(Sound *s) {
    static bool started;
    if (!started) { (void)CoInitializeEx(NULL, COINIT_APARTMENTTHREADED); started = true; }
    IMMDeviceEnumerator *en = NULL;
    IMMDeviceCollection *devs = NULL;
    UINT n = 0;
    if (SUCCEEDED(CoCreateInstance(&k_enumerator_class, NULL, CLSCTX_ALL, &k_enumerator, (void **)&en)) &&
        SUCCEEDED(IMMDeviceEnumerator_EnumAudioEndpoints(en, eRender, DEVICE_STATE_ACTIVE, &devs)) &&
        SUCCEEDED(IMMDeviceCollection_GetCount(devs, &n))) {
        for (UINT i = 0; i < n; i++) {
            IMMDevice *dev = NULL;
            if (FAILED(IMMDeviceCollection_Item(devs, i, &dev))) continue;
            visit_device(dev, s);
            IMMDevice_Release(dev);
        }
    }
    if (devs) IMMDeviceCollection_Release(devs);
    if (en) IMMDeviceEnumerator_Release(en);
}

static DWORD pid_of(int64_t id) {
    DWORD pid = 0;
    HWND win = usable(id);
    if (win) GetWindowThreadProcessId(win, &pid);
    return pid;
}

// The game's volume from 0 to 100, or -1 if it isn't playing through Windows yet.
int64_t dualbox_volume(int64_t id) {
    Sound s = { .pid = pid_of(id) };
    if (s.pid) visit_sounds(&s);
    return s.found ? (int64_t)(s.level * 100.0f + 0.5f) : -1;
}

// Returns 1 if it changed anything. `again` sets the volume even if it is right already.
int32_t dualbox_set_volume(int64_t id, int64_t percent, int32_t mute, int32_t again) {
    Sound s = { .pid = pid_of(id), .write = true, .again = again != 0, .level = (float)percent / 100.0f, .mute = mute != 0 };
    if (s.pid && percent >= 0 && percent <= 100) visit_sounds(&s);
    return s.changed != 0;
}

// ---- Hover to focus: the Windows-wide "activate a window by hovering over it" option ----

int32_t dualbox_hover(int64_t *out, size_t cap) {
    BOOL on = FALSE, raise = FALSE;
    DWORD ms = 0;
    if (cap < 3 || !SystemParametersInfoW(SPI_GETACTIVEWINDOWTRACKING, 0, &on, 0) ||
        !SystemParametersInfoW(SPI_GETACTIVEWNDTRKZORDER, 0, &raise, 0) ||
        !SystemParametersInfoW(SPI_GETACTIVEWNDTRKTIMEOUT, 0, &ms, 0)) return 0;
    out[0] = on != 0; out[1] = raise != 0; out[2] = ms;
    return 1;
}

int32_t dualbox_set_hover(int32_t on, int32_t raise, int64_t ms) {
    // These take the value itself in the pointer argument. Without SPIF_UPDATEINIFILE Windows forgets
    // them at sign-out, so the player's own settings return even if dual-box can't restore them.
    return SystemParametersInfoW(SPI_SETACTIVEWNDTRKTIMEOUT, 0, (PVOID)(intptr_t)ms, 0) &&
           SystemParametersInfoW(SPI_SETACTIVEWNDTRKZORDER, 0, (PVOID)(intptr_t)(raise != 0), 0) &&
           SystemParametersInfoW(SPI_SETACTIVEWINDOWTRACKING, 0, (PVOID)(intptr_t)(on != 0), 0);
}

// ---- This tool's own window: right-clicks, choosing a key, and the keys that work in-game ----

#define KEYS 3 // their hotkey ids are 1 to KEYS

static HWND g_self;
static bool g_clicked, g_capturing, g_captured;
static int32_t g_pressed[16]; // hotkey ids, oldest first
static int g_pressed_count;
static POINT g_click;
static int64_t g_key[2]; // MOD_* flags, virtual key

// The icon near the clock. Clicking it opens the window; right-clicking opens its menu.

#define ICON_ID 1 // added by build.ps1
#define TRAY_ID 1
#define TRAY_MSG (WM_APP + 0x500)
#define CMD_OPEN 0x9001
#define CMD_EXIT 0x9002

static int g_bar, g_bar_buttons; // points: our title bar's height, and its buttons' width on the right
static UINT g_taskbar_created; // sent when Explorer restarts and has forgotten the icon

static HICON app_icon(HWND h, int metric) {
    int size = GetSystemMetricsForDpi(metric, GetDpiForWindow(h));
    HICON icon = (HICON)LoadImageW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(ICON_ID), IMAGE_ICON, size, size, LR_SHARED);
    return icon ? icon : LoadIconW(NULL, IDI_APPLICATION);
}

static void tray_add(HWND h) {
    NOTIFYICONDATAW n = { .cbSize = sizeof n, .hWnd = h, .uID = TRAY_ID, .uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP,
                          .uCallbackMessage = TRAY_MSG, .hIcon = app_icon(h, SM_CXSMICON), .szTip = L"dual-box" };
    Shell_NotifyIconW(NIM_ADD, &n);
}

static void tray_remove(HWND h) {
    NOTIFYICONDATAW n = { .cbSize = sizeof n, .hWnd = h, .uID = TRAY_ID };
    Shell_NotifyIconW(NIM_DELETE, &n);
}

#define CMD_ITEM 0x9100 // plus the item's line, counted from 1
#define MAX_ITEMS 200

static char g_tray[16384]; // the items between Open and Exit; see State.tray_text
static size_t g_tray_len;
static int32_t g_chosen;

void dualbox_set_tray(const uint8_t *text, size_t len) {
    if (len > sizeof g_tray) len = 0;
    if (len) memcpy(g_tray, text, len);
    g_tray_len = len;
}

// The line clicked in the tray menu, once, or 0.
int32_t dualbox_tray_chosen(void) {
    int32_t line = g_chosen;
    g_chosen = 0;
    return line;
}

static HMENU build_menu(void) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return NULL;
    AppendMenuW(menu, MF_STRING, CMD_OPEN, L"Open dual-box");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    const char *at = g_tray, *end = g_tray + g_tray_len;
    for (int line = 1; at < end && line <= MAX_ITEMS; line++) {
        const char *stop = memchr(at, '\n', (size_t)(end - at));
        if (!stop) stop = end;
        if (*at == '-') {
            AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
        } else if (stop > at) {
            wchar_t raw[128], label[256];
            int n = MultiByteToWideChar(CP_UTF8, 0, at + 1, (int)(stop - at - 1), raw, 128), m = 0;
            for (int i = 0; i < n; i++) {
                if (raw[i] == L'&') label[m++] = L'&'; // a single & would underline the next letter
                label[m++] = raw[i];
            }
            if (m > 255) m = 255;
            label[m] = 0;
            UINT flags = MF_STRING | (*at == 'x' ? MF_GRAYED : 0) | (*at == 'v' ? MF_CHECKED : 0);
            AppendMenuW(menu, flags, (UINT_PTR)(CMD_ITEM + line), n > 0 ? label : L"(layout)");
        }
        at = stop + 1;
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, CMD_EXIT, L"Exit");
    SetMenuDefaultItem(menu, CMD_OPEN, FALSE);
    return menu;
}

static void tray_menu(HWND h) {
    POINT at;
    HMENU menu = build_menu();
    if (!menu) return;
    GetCursorPos(&at);
    SetForegroundWindow(h); // without this the menu stays open when you click elsewhere
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, at.x, at.y, 0, h, NULL);
    PostMessageW(h, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

static void open_self(HWND h) {
    if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
    SetForegroundWindow(h);
}

static bool held(int vk) { return GetKeyState(vk) < 0; }

static LRESULT CALLBACK on_message(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data) {
    (void)data;
    if (msg == g_taskbar_created && msg) tray_add(h);
    switch (msg) {
        case TRAY_MSG:
            if (LOWORD(lp) == WM_LBUTTONUP) open_self(h);
            if (LOWORD(lp) == WM_RBUTTONUP) tray_menu(h);
            return 0;
        case WM_NCCALCSIZE:
            if (wp) return 0; // the whole window is ours to draw
            break;
        case WM_NCHITTEST: {
            // The empty part of our title bar moves the window, as a normal one does.
            POINT at = { (short)LOWORD(lp), (short)HIWORD(lp) };
            RECT r;
            int dpi = (int)GetDpiForWindow(h);
            ScreenToClient(h, &at);
            GetClientRect(h, &r);
            bool bar = at.y < MulDiv(g_bar, dpi, 96) && at.x < r.right - MulDiv(g_bar_buttons, dpi, 96);
            return bar ? HTCAPTION : HTCLIENT;
        }
        case WM_MOUSELEAVE:
            // The UI library misses this, so a button would stay lit. Move its mouse off everything.
            if (GetCapture() != h) DefSubclassProc(h, WM_MOUSEMOVE, 0, MAKELPARAM(-1000, -1000));
            break;
        case WM_SYSCOMMAND:
            if ((wp & 0xFFF0) == SC_MAXIMIZE || (wp & 0xFFF0) == SC_SIZE) return 0; // see fix_frame
            break;
        case WM_COMMAND:
            if (LOWORD(wp) == CMD_OPEN) { open_self(h); return 0; }
            if (LOWORD(wp) > CMD_ITEM && LOWORD(wp) <= CMD_ITEM + MAX_ITEMS) { g_chosen = LOWORD(wp) - CMD_ITEM; return 0; }
            if (LOWORD(wp) == CMD_EXIT) { PostMessageW(h, WM_CLOSE, 0, 0); return 0; }
            break;
        case WM_RBUTTONUP:
            g_click = (POINT){ (short)LOWORD(lp), (short)HIWORD(lp) };
            g_clicked = true;
            break;
        case WM_HOTKEY:
            if (wp < 1 || wp > KEYS) break;
            if (g_pressed_count < 16) g_pressed[g_pressed_count++] = (int32_t)wp;
            return 0;
        case WM_KEYDOWN: case WM_SYSKEYDOWN:
            if (!g_capturing) break;
            if (g_captured || wp == VK_SHIFT || wp == VK_CONTROL || wp == VK_MENU || wp == VK_LWIN || wp == VK_RWIN) return 0;
            g_key[0] = (held(VK_MENU) ? MOD_ALT : 0) | (held(VK_CONTROL) ? MOD_CONTROL : 0) | (held(VK_SHIFT) ? MOD_SHIFT : 0);
            g_key[1] = (int64_t)wp;
            g_captured = true;
            return 0;
        case WM_CHAR: case WM_SYSCHAR:
            if (g_capturing) return 0;
            break;
        case WM_NCDESTROY:
            tray_remove(h);
            RemoveWindowSubclass(h, on_message, id);
            break;
    }
    return DefSubclassProc(h, msg, wp, lp);
}

static BOOL CALLBACK find_self(HWND h, LPARAM lp) {
    wchar_t cls[64] = {0};
    GetClassNameW(h, cls, 64);
    if (wcscmp(cls, L"BloodUiWindowClass") != 0) return TRUE;
    *(HWND *)lp = h;
    return FALSE;
}

// Takes away Windows' title bar, the resize edges and maximising. The space inside stays the same.
static void fix_frame(HWND h) {
    RECT r;
    if (!GetClientRect(h, &r)) return;
    SetWindowLongPtrW(h, GWL_STYLE, GetWindowLongPtrW(h, GWL_STYLE) & ~(LONG_PTR)(WS_THICKFRAME | WS_MAXIMIZEBOX));
    DWORD round = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(h, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &round, sizeof round);
    SetWindowPos(h, NULL, 0, 0, r.right, r.bottom, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}
// Call these from the window's own thread, once it is open.
static HWND self(void) {
    if (!g_self) {
        EnumThreadWindows(GetCurrentThreadId(), find_self, (LPARAM)&g_self);
        if (g_self) {
            SetWindowSubclass(g_self, on_message, 1, 0);
            fix_frame(g_self);
            SendMessageW(g_self, WM_SETICON, ICON_BIG, (LPARAM)app_icon(g_self, SM_CXICON));
            SendMessageW(g_self, WM_SETICON, ICON_SMALL, (LPARAM)app_icon(g_self, SM_CXSMICON));
            g_taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
            tray_add(g_self);
        }
    }
    return g_self;
}

// Returns 1 in the first dual-box. A later one brings the first one's window forward and gets 0.
int32_t dualbox_only_one(void) {
    HANDLE mine = CreateMutexW(NULL, FALSE, L"Local\\dual-box"); // held until dual-box closes
    if (mine && GetLastError() != ERROR_ALREADY_EXISTS) return 1;
    HWND first = FindWindowW(L"BloodUiWindowClass", L"dual-box");
    if (first) {
        if (IsIconic(first)) ShowWindowAsync(first, SW_RESTORE);
        SetForegroundWindow(first);
    }
    return 0;
}

// ---- Starting the game ----
// Starts the program the way Explorer would. Logging in is always left to the player.

int32_t dualbox_launch(const uint8_t *path, size_t len) {
    wchar_t file[1024] = {0}, dir[1024];
    if (!len || !MultiByteToWideChar(CP_UTF8, 0, (const char *)path, (int)len, file, 1023)) return 0;
    if (GetFileAttributesW(file) == INVALID_FILE_ATTRIBUTES) return 0;
    wcscpy(dir, file);
    wchar_t *slash = wcsrchr(dir, L'\\');
    if (!slash) return 0;
    *slash = 0;
    return (intptr_t)ShellExecuteW(NULL, L"open", file, NULL, dir, SW_SHOWNORMAL) > 32;
}

static int32_t to_utf8(const wchar_t *text, uint8_t *out, size_t cap) {
    int n = WideCharToMultiByte(CP_UTF8, 0, text, (int)wcslen(text), (char *)out, (int)cap, NULL, NULL);
    return n > 0 ? n : 0;
}

// Where Blizzard's installer says the game is.
int32_t dualbox_find_game(uint8_t *out, size_t cap) {
    wchar_t path[1024] = {0};
    DWORD size = sizeof path - 32 * sizeof(wchar_t);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Blizzard Entertainment\\World of Warcraft", L"InstallPath",
                     RRF_RT_REG_SZ | RRF_SUBKEY_WOW6432KEY, NULL, path, &size) != ERROR_SUCCESS) return 0;
    size_t n = wcslen(path);
    if (n && path[n - 1] != L'\\') wcscat(path, L"\\");
    wcscat(path, L"Wow.exe");
    return GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES ? 0 : to_utf8(path, out, cap);
}

int32_t dualbox_choose_game(uint8_t *out, size_t cap) {
    wchar_t path[1024] = {0};
    OPENFILENAMEW o = { .lStructSize = sizeof o, .hwndOwner = self(), .lpstrFile = path, .nMaxFile = 1023,
                        .lpstrFilter = L"World of Warcraft (Wow.exe)\0Wow.exe\0", .lpstrTitle = L"Choose Wow.exe",
                        .Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY };
    return GetOpenFileNameW(&o) ? to_utf8(path, out, cap) : 0;
}

// Tells the window which part of it is our title bar. Call once, when it is open.
void dualbox_set_bar(int32_t height, int32_t buttons) {
    g_bar = height;
    g_bar_buttons = buttons;
    self();
}

void dualbox_minimize(void) { if (self()) ShowWindow(g_self, SW_MINIMIZE); }
void dualbox_close(void) { if (self()) PostMessageW(g_self, WM_CLOSE, 0, 0); }

// Writes the last right-click in hundredths of a point.
int32_t dualbox_right_click(int64_t *out, size_t cap) {
    if (!self() || !g_clicked || cap < 2) return 0;
    g_clicked = false;
    UINT dpi = GetDpiForWindow(g_self);
    if (!dpi) dpi = 96;
    out[0] = (int64_t)g_click.x * 9600 / dpi;
    out[1] = (int64_t)g_click.y * 9600 / dpi;
    return 1;
}

// Waits for the next key pressed in this window. The current keys are released meanwhile.
void dualbox_capture_key(void) {
    for (int i = 1; self() && i <= KEYS; i++) UnregisterHotKey(g_self, i);
    g_captured = false;
    g_capturing = true;
}

int32_t dualbox_captured_key(int64_t *out, size_t cap) {
    if (!g_capturing || !g_captured || cap < 2) return 0;
    out[0] = g_key[0]; out[1] = g_key[1];
    return 1;
}

// Sets key `key` (0 to KEYS - 1), or clears it when `vk` is 0. Ends any capture.
int32_t dualbox_set_hotkey(int64_t key, int64_t mods, int64_t vk) {
    g_capturing = g_captured = false;
    if (!self() || key < 0 || key >= KEYS) return 0;
    UnregisterHotKey(g_self, (int)key + 1);
    return !vk || RegisterHotKey(g_self, (int)key + 1, (UINT)mods | MOD_NOREPEAT, (UINT)vk);
}

// The oldest key press not handled yet, from 1 to KEYS, or 0.
int32_t dualbox_key_pressed(void) {
    if (!g_pressed_count) return 0;
    int32_t key = g_pressed[0];
    memmove(g_pressed, g_pressed + 1, (size_t)--g_pressed_count * sizeof *g_pressed);
    return key;
}

// Writes a key's name in the user's keyboard language, as UTF-8.
int32_t dualbox_key_name(int64_t vk, uint8_t *out, size_t cap) {
    wchar_t name[64] = {0};
    UINT scan = MapVirtualKeyW((UINT)vk, MAPVK_VK_TO_VSC_EX);
    LONG lp = (LONG)((scan & 0xFF) << 16);
    if ((scan & 0xFF00) || (vk >= VK_PRIOR && vk <= VK_DOWN) || vk == VK_INSERT || vk == VK_DELETE) lp |= 1 << 24;
    int n = GetKeyNameTextW(lp, name, 64);
    if (n <= 0) return 0;
    return WideCharToMultiByte(CP_UTF8, 0, name, n, (char *)out, (int)cap, NULL, NULL);
}
