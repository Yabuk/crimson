// Win32 for the window, WGL for the context.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "platform.h"
#include <windows.h>
#include <windowsx.h>
#include <stdio.h>
#include <string.h>

// Laptops with two GPUs read these from the program itself: use the fast one.
__declspec(dllexport) DWORD NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;

// The driver hands out OpenGL functions only at run time. Each name here is a jump to what it gave.
#define GL(name) \
    __attribute__((used)) void *at_##name; \
    __asm__(".text\n.globl " #name "\n" #name ":\n jmpq *at_" #name "(%rip)\n");
#include "gl_names.inc"
#undef GL

typedef HGLRC(WINAPI *CreateContext)(HDC, HGLRC, const int *);
typedef BOOL(WINAPI *SwapInterval)(int);
typedef HRESULT(WINAPI *Flush)(void);

enum { QUEUE = 1024 };
static struct {
    HWND window, aside;
    HDC dc, aside_dc;
    HGLRC context, second;
    int32_t vsync;
    Flush composed;
    int visible, held, known, last_x, last_y;
    int32_t width, height;
    int32_t queue[QUEUE][EVENT_NUMBERS];
    uint32_t head, tail;
    uint8_t down[256];
    int full;
    WINDOWPLACEMENT before;
} s;
static char error_text[256];
int32_t desk_splashing;

void desk_splash_refuse(const char *why) { snprintf(error_text, sizeof error_text, "%s", why); }

static int32_t refuse(const char *why)
{
    snprintf(error_text, sizeof error_text, "%s (Windows error %lu)", why, GetLastError());
    desk_close();
    return 0;
}

static void push(int32_t kind, int32_t a, int32_t b, int32_t c, int32_t d)
{
    if (s.tail - s.head == QUEUE) return;
    const int32_t e[] = {kind, a, b, c, d};
    memcpy(s.queue[s.tail++ % QUEUE], e, sizeof e);
}

// Virtual keys to X keysyms.
static int32_t keysym(WPARAM key)
{
    if (key >= 'A' && key <= 'Z') return (int32_t)key + 32;
    if (key >= '0' && key <= '9') return (int32_t)key;
    if (key >= VK_F1 && key <= VK_F12) return 0xFFBE + (int32_t)(key - VK_F1);
    switch (key) {
    case VK_ESCAPE: return 0xFF1B;
    case VK_SPACE: return 0x20;
    case VK_TAB: return 0xFF09;
    case VK_RETURN: return 0xFF0D;
    case VK_BACK: return 0xFF08;
    case VK_DELETE: return 0xFFFF;
    case VK_LEFT: return 0xFF51;
    case VK_UP: return 0xFF52;
    case VK_RIGHT: return 0xFF53;
    case VK_DOWN: return 0xFF54;
    case VK_SHIFT: return 0xFFE1;
    case VK_CONTROL: return 0xFFE3;
    case VK_OEM_COMMA: return ',';
    case VK_OEM_PERIOD: return '.';
    case VK_OEM_MINUS: return '-';
    case VK_OEM_PLUS: return '=';
    }
    return 0;
}

static void key(WPARAM code, int down)
{
    if (code > 255 || s.down[code] == down) return;
    s.down[code] = (uint8_t)down;
    const int32_t k = keysym(code);
    if (k) push(down ? EVENT_KEY_DOWN : EVENT_KEY_UP, k, 0, 0, 0);
}

static void confine(void)
{
    RECT r;
    GetClientRect(s.window, &r);
    MapWindowPoints(s.window, NULL, (POINT *)&r, 2);
    ClipCursor(&r);
}

static LRESULT CALLBACK on_message(HWND hwnd, UINT message, WPARAM w, LPARAM l)
{
    static const UINT buttons[] = {WM_LBUTTONDOWN, WM_MBUTTONDOWN, WM_RBUTTONDOWN};
    switch (message) {
    case WM_CLOSE: push(EVENT_CLOSE, 0, 0, 0, 0); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_SIZE:
        if (LOWORD(l) && HIWORD(l) && (LOWORD(l) != s.width || HIWORD(l) != s.height)) {
            s.width = LOWORD(l);
            s.height = HIWORD(l);
            push(EVENT_RESIZE, s.width, s.height, 0, 0);
        }
        if (s.held) confine();
        return 0;
    // Alt+F4 and the like stay with the system; the rest of the keys held with Alt are the game's.
    case WM_SYSKEYDOWN: if (w == VK_F4) break; key(w, 1); return 0;
    case WM_SYSKEYUP: key(w, 0); return 0;
    case WM_KEYDOWN: key(w, 1); return 0;
    case WM_KEYUP: key(w, 0); return 0;
    case WM_KILLFOCUS:
        // Whatever is let go elsewhere would stay pressed here.
        for (int i = 0; i < 256; ++i) if (s.down[i]) key((WPARAM)i, 0);
        for (int i = 1; i <= 3; ++i) push(EVENT_MOUSE_UP, i, 0, 0, 0);
        desk_hold_mouse(0);
        return 0;
    case WM_LBUTTONDOWN: case WM_MBUTTONDOWN: case WM_RBUTTONDOWN:
        SetCapture(hwnd);
        for (int i = 0; i < 3; ++i) if (buttons[i] == message) push(EVENT_MOUSE_DOWN, i + 1, 0, 0, 0);
        return 0;
    case WM_LBUTTONUP: case WM_MBUTTONUP: case WM_RBUTTONUP:
        if (!s.held) ReleaseCapture();
        for (int i = 0; i < 3; ++i) if (buttons[i] + 1 == message) push(EVENT_MOUSE_UP, i + 1, 0, 0, 0);
        return 0;
    case WM_MOUSEMOVE: {
        const int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
        if (!s.held) push(EVENT_MOUSE_MOVE, x, y, s.known ? x - s.last_x : 0, s.known ? y - s.last_y : 0);
        s.known = 1;
        s.last_x = x;
        s.last_y = y;
        return 0;
    }
    case WM_INPUT: {
        RAWINPUT in;
        UINT size = sizeof in;
        if (s.held && GetRawInputData((HRAWINPUT)l, RID_INPUT, &in, &size, sizeof in.header) != (UINT)-1 && in.header.dwType == RIM_TYPEMOUSE
            && !(in.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE) && (in.data.mouse.lLastX || in.data.mouse.lLastY)) {
            push(EVENT_MOUSE_MOVE, s.last_x, s.last_y, in.data.mouse.lLastX, in.data.mouse.lLastY);
        }
        break;
    }
    case WM_SETCURSOR:
        if (s.held && LOWORD(l) == HTCLIENT) {
            SetCursor(NULL);
            return 1;
        }
        break;
    }
    return DefWindowProcW(hwnd, message, w, l);
}

int32_t desk_open(const char *title, uint32_t width, uint32_t height, int32_t vsync, int32_t adapter, int32_t debug)
{
    if (s.window) {
        snprintf(error_text, sizeof error_text, "a device is already open");
        return 0;
    }
    error_text[0] = 0;
    // The size is in real pixels, whatever the scale of the screen.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (adapter == ADAPTER_SOFTWARE) return refuse("there is no software renderer on Windows");
    WNDCLASSEXW c = {.cbSize = sizeof c, .style = CS_OWNDC, .lpfnWndProc = on_message, .hInstance = GetModuleHandleW(NULL),
                     .hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW), .lpszClassName = L"crimson"};
    RegisterClassExW(&c);
    wchar_t name[256] = L"crimson";
    if (title) MultiByteToWideChar(CP_UTF8, 0, title, -1, name, 256);
    RECT r = {0, 0, (LONG)width, (LONG)height};
    AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, 0, GetDpiForSystem());
    // Without a title it stays hidden and only lends the context somewhere to live.
    s.window = CreateWindowExW(0, c.lpszClassName, name, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, NULL, NULL, c.hInstance, NULL);
    if (!s.window) return refuse("cannot create a window");
    s.dc = GetDC(s.window);
    const PIXELFORMATDESCRIPTOR p = {.nSize = sizeof p, .nVersion = 1, .dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, .iPixelType = PFD_TYPE_RGBA, .cColorBits = 24};
    if (!SetPixelFormat(s.dc, ChoosePixelFormat(s.dc, &p), &p)) return refuse("no pixel format for OpenGL");
    // A plain context first: only with one can the driver be asked for a modern one.
    const HGLRC plain = wglCreateContext(s.dc);
    if (!plain || !wglMakeCurrent(s.dc, plain)) return refuse("no OpenGL driver");
    const CreateContext create = (CreateContext)(void *)wglGetProcAddress("wglCreateContextAttribsARB");
    const int wanted[] = {0x2091, 4, 0x2092, 6, 0x9126, 1, 0x2094, debug ? 1 : 0, 0};
    if (create) s.context = create(s.dc, NULL, wanted);
    wglMakeCurrent(NULL, NULL);
    wglDeleteContext(plain);
    if (!s.context || !wglMakeCurrent(s.dc, s.context)) return refuse("the driver has no OpenGL 4.6 core context");
    const HMODULE old = GetModuleHandleA("opengl32.dll");
    const char *missing = NULL;
#define GL(name) \
    at_##name = (void *)wglGetProcAddress(#name); \
    if (!at_##name) at_##name = (void *)GetProcAddress(old, #name); \
    if (!at_##name) missing = #name;
#include "gl_names.inc"
#undef GL
    if (missing) {
        char why[128];
        snprintf(why, sizeof why, "the driver has no %s", missing);
        return refuse(why);
    }
    const SwapInterval interval = (SwapInterval)(void *)wglGetProcAddress("wglSwapIntervalEXT");
    s.vsync = vsync && title ? 1 : 0;
    if (interval) interval(s.vsync);
    if (title) {
        s.visible = 1;
        desk_resize(width, height);
        const RAWINPUTDEVICE mouse = {.usUsagePage = 1, .usUsage = 2, .hwndTarget = s.window};
        RegisterRawInputDevices(&mouse, 1, sizeof mouse);
        ShowWindow(s.window, SW_SHOWNORMAL);
    }
    return 1;
}

void desk_close(void)
{
    if (desk_splashing) desk_splash_quit();
    if (s.held) desk_hold_mouse(0);
    if (s.context) {
        wglMakeCurrent(NULL, NULL);
        wglDeleteContext(s.context);
    }
    if (s.dc) ReleaseDC(s.window, s.dc);
    if (s.window) DestroyWindow(s.window);
    memset(&s, 0, sizeof s);
}

uint64_t desk_error(uint8_t *out, size_t room)
{
    const size_t n = strnlen(error_text, room);
    memcpy(out, error_text, n);
    return n;
}

void desk_present(void)
{
    if (s.visible && !desk_splashing) SwapBuffers(s.dc);
}

// The first context goes to a hidden window of its own meanwhile: left on the one that is presented to, its calls wait
// for the other thread's refresh.
int32_t desk_second_open(void)
{
    if (!s.visible) return 0;
    const CreateContext create = (CreateContext)(void *)wglGetProcAddress("wglCreateContextAttribsARB");
    const int wanted[] = {0x2091, 4, 0x2092, 6, 0x9126, 1, 0};
    if (create) s.second = create(s.dc, NULL, wanted);
    if (!s.second) return 0;
    const WNDCLASSEXW c = {.cbSize = sizeof c, .style = CS_OWNDC, .lpfnWndProc = DefWindowProcW, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"crimson aside"};
    RegisterClassExW(&c);
    s.aside = CreateWindowExW(0, c.lpszClassName, L"", WS_OVERLAPPEDWINDOW, 0, 0, 16, 16, NULL, NULL, c.hInstance, NULL);
    PIXELFORMATDESCRIPTOR p;
    const int format = GetPixelFormat(s.dc);
    DescribePixelFormat(s.dc, format, sizeof p, &p);
    if (s.aside) s.aside_dc = GetDC(s.aside);
    if (s.aside_dc && SetPixelFormat(s.aside_dc, format, &p) && wglMakeCurrent(s.aside_dc, s.context)) return 1;
    desk_second_close();
    return 0;
}

int32_t desk_second_bind(void)
{
    if (!wglMakeCurrent(s.dc, s.second)) return 0;
    const SwapInterval interval = (SwapInterval)(void *)wglGetProcAddress("wglSwapIntervalEXT");
    // Presenting does not wait in the driver, which would hold up the other context's calls; the compositor is waited for.
    if (interval) interval(0);
    const HMODULE dwm = LoadLibraryA("dwmapi.dll");
    s.composed = dwm ? (Flush)(void *)GetProcAddress(dwm, "DwmFlush") : NULL;
    return 1;
}

void desk_second_swap(void)
{
    SwapBuffers(s.dc);
    if (s.composed) s.composed();
}
void desk_second_release(void) { wglMakeCurrent(NULL, NULL); }

void desk_second_close(void)
{
    wglMakeCurrent(s.dc, s.context);
    if (s.second) wglDeleteContext(s.second);
    s.second = NULL;
    if (s.aside_dc) ReleaseDC(s.aside, s.aside_dc);
    if (s.aside) DestroyWindow(s.aside);
    s.aside_dc = NULL;
    s.aside = NULL;
    // Some drivers keep the interval with the window, not with the context.
    const SwapInterval interval = (SwapInterval)(void *)wglGetProcAddress("wglSwapIntervalEXT");
    if (interval) interval(s.vsync);
}

void desk_second_size(int32_t *width, int32_t *height)
{
    RECT r = {0};
    GetClientRect(s.window, &r);
    *width = r.right;
    *height = r.bottom;
}

uint64_t desk_poll(int32_t *out, size_t room)
{
    if (!s.visible) return 0;
    MSG m;
    while (s.tail - s.head < QUEUE / 2 && PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    size_t n = 0;
    for (; s.head != s.tail && n + EVENT_NUMBERS <= room; n += EVENT_NUMBERS) memcpy(out + n, s.queue[s.head++ % QUEUE], sizeof s.queue[0]);
    return n;
}

void desk_hold_mouse(int32_t on)
{
    if (!s.visible || s.held == (on != 0)) return;
    if (on && GetForegroundWindow() != s.window) return;
    s.held = on != 0;
    s.known = 0;
    if (s.held) confine();
    else {
        ClipCursor(NULL);
        ReleaseCapture();
    }
    SetCursor(s.held ? NULL : LoadCursorW(NULL, (LPCWSTR)IDC_ARROW));
}

int32_t desk_holds_mouse(void) { return s.held; }

// The screen the window is on, and how much a frame adds to a window there.
static MONITORINFO screen(RECT *frame)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    MONITORINFO m = {.cbSize = sizeof m};
    GetMonitorInfoW(MonitorFromWindow(s.window, MONITOR_DEFAULTTOPRIMARY), &m);
    *frame = (RECT){0};
    AdjustWindowRectExForDpi(frame, WS_OVERLAPPEDWINDOW, FALSE, 0, s.window ? GetDpiForWindow(s.window) : GetDpiForSystem());
    return m;
}

void desk_screen(int32_t *out, size_t room)
{
    if (room < 4) return;
    RECT f;
    const MONITORINFO m = screen(&f);
    out[0] = m.rcWork.right - m.rcWork.left - (f.right - f.left);
    out[1] = m.rcWork.bottom - m.rcWork.top - (f.bottom - f.top);
    out[2] = m.rcMonitor.right - m.rcMonitor.left;
    out[3] = m.rcMonitor.bottom - m.rcMonitor.top;
}

void desk_resize(uint32_t width, uint32_t height)
{
    if (!s.visible || s.full) return;
    if (IsZoomed(s.window)) ShowWindow(s.window, SW_RESTORE);
    RECT f;
    const MONITORINFO m = screen(&f);
    const LONG w = (LONG)width + f.right - f.left, h = (LONG)height + f.bottom - f.top;
    // In the middle, but with the title bar on the screen.
    const LONG x = (m.rcWork.left + m.rcWork.right - w) / 2, y = (m.rcWork.top + m.rcWork.bottom - h) / 2;
    SetWindowPos(s.window, NULL, x, y < m.rcWork.top ? m.rcWork.top : y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

void desk_fullscreen(int32_t on)
{
    if (!s.visible || s.full == (on != 0)) return;
    s.full = on != 0;
    if (on) {
        RECT f;
        const RECT r = screen(&f).rcMonitor;
        s.before = (WINDOWPLACEMENT){.length = sizeof s.before};
        GetWindowPlacement(s.window, &s.before);
        SetWindowLongPtrW(s.window, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(s.window, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED);
    } else {
        SetWindowLongPtrW(s.window, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
        SetWindowPlacement(s.window, &s.before);
        SetWindowPos(s.window, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    }
    if (s.held) confine();
}

int32_t desk_plugged_in(void)
{
    SYSTEM_POWER_STATUS p;
    return GetSystemPowerStatus(&p) && p.ACLineStatus <= 1 ? p.ACLineStatus : -1;
}
#endif
