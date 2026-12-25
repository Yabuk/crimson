// EGL for the context, Xlib for the window. The declarations are written out, so building needs no
// development packages.
#ifdef __linux__
#define _GNU_SOURCE
#include "platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

typedef void *Handle;
typedef unsigned long Id;
typedef union {
    int32_t type;
    // Fields at their places in 64-bit Xlib.
    uint32_t words[48];
} Event;

Handle eglGetPlatformDisplay(uint32_t platform, Handle native, const intptr_t *attribs);
uint32_t eglInitialize(Handle d, int32_t *major, int32_t *minor);
uint32_t eglTerminate(Handle d);
uint32_t eglBindAPI(uint32_t api);
uint32_t eglChooseConfig(Handle d, const int32_t *attribs, Handle *configs, int32_t n, int32_t *count);
Handle eglCreateContext(Handle d, Handle config, Handle share, const int32_t *attribs);
uint32_t eglDestroyContext(Handle d, Handle context);
Handle eglCreateWindowSurface(Handle d, Handle config, Id window, const int32_t *attribs);
uint32_t eglDestroySurface(Handle d, Handle surface);
uint32_t eglMakeCurrent(Handle d, Handle draw, Handle read, Handle context);
uint32_t eglSwapBuffers(Handle d, Handle surface);
uint32_t eglSwapInterval(Handle d, int32_t n);

int XInitThreads(void);
Handle XOpenDisplay(const char *name);
int XCloseDisplay(Handle d);
int XDefaultScreen(Handle d);
Id XRootWindow(Handle d, int screen);
Id XCreateSimpleWindow(Handle d, Id parent, int x, int y, unsigned w, unsigned h, unsigned border, Id border_color, Id background);
int XDestroyWindow(Handle d, Id w);
int XStoreName(Handle d, Id w, const char *name);
int XSelectInput(Handle d, Id w, long mask);
int XMapRaised(Handle d, Id w);
Id XInternAtom(Handle d, const char *name, int only_if_exists);
int XSetWMProtocols(Handle d, Id w, Id *atoms, int n);
int XPending(Handle d);
int XNextEvent(Handle d, Event *event);
Id XLookupKeysym(Event *event, int index);
int XWarpPointer(Handle d, Id from, Id to, int sx, int sy, unsigned sw, unsigned sh, int x, int y);
int XkbSetDetectableAutoRepeat(Handle d, int detectable, int *supported);
int XFlush(Handle d);
int XDisplayWidth(Handle d, int screen);
int XDisplayHeight(Handle d, int screen);
int XResizeWindow(Handle d, Id w, unsigned width, unsigned height);
int XSendEvent(Handle d, Id w, int propagate, long mask, Event *event);
int XGrabPointer(Handle d, Id w, int owner_events, unsigned mask, int pointer_mode, int keyboard_mode, Id confine_to, Id cursor, Id time);
int XUngrabPointer(Handle d, Id time);
Id XCreateBitmapFromData(Handle d, Id w, const char *data, unsigned width, unsigned height);
Id XCreatePixmapCursor(Handle d, Id source, Id mask, void *front, void *back, unsigned x, unsigned y);

static struct {
    Handle display, context, surface, x, config, second;
    int32_t vsync;
    Id window, closing, blank;
    int32_t width, height;
    // The pointer: where it was, and whether it can be kept in the middle of the window. Where it cannot,
    // as under WSL, pushing against the edge keeps turning.
    int32_t held, known, last_x, last_y, waiting, refused, edge;
    double moved_at, polled_at;
} s;
static char error_text[256];
int32_t desk_splashing;

void desk_splash_refuse(const char *why) { snprintf(error_text, sizeof error_text, "%s", why); }

static int32_t refuse(const char *why)
{
    snprintf(error_text, sizeof error_text, "%s", why);
    desk_close();
    return 0;
}

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

// Environment variables the user already set always win.
static void choose_adapter(int32_t adapter)
{
    if (adapter == ADAPTER_SOFTWARE) {
        setenv("LIBGL_ALWAYS_SOFTWARE", "1", 0);
        setenv("GALLIUM_DRIVER", "llvmpipe", 0);
        return;
    }
    // WSL exposes the GPU as /dev/dxg; Mesa reaches it through its Direct3D 12 driver.
    if (access("/dev/dxg", F_OK) == 0) {
        setenv("GALLIUM_DRIVER", "d3d12", 0);
        if (adapter == ADAPTER_FASTEST && access("/usr/lib/wsl/lib/libcuda.so.1", F_OK) == 0) setenv("MESA_D3D12_DEFAULT_ADAPTER_NAME", "NVIDIA", 0);
    }
    if (adapter == ADAPTER_FASTEST) {
        setenv("DRI_PRIME", "1", 0);
        setenv("__NV_PRIME_RENDER_OFFLOAD", "1", 0);
        setenv("__GLX_VENDOR_LIBRARY_NAME", "nvidia", 0);
    }
}

int32_t desk_open(const char *title, uint32_t width, uint32_t height, int32_t vsync, int32_t adapter, int32_t debug)
{
    if (s.display) {
        snprintf(error_text, sizeof error_text, "a device is already open");
        return 0;
    }
    error_text[0] = 0;
    choose_adapter(adapter);
    if (title) {
        // A second thread may present on the same connection, see splash.c.
        XInitThreads();
        s.x = XOpenDisplay(NULL);
        if (!s.x) return refuse("cannot reach an X server; is DISPLAY set?");
    }
    s.display = eglGetPlatformDisplay(title ? 0x31D5 : 0x31DD, s.x, NULL);
    int32_t major, minor, count = 0;
    if (!s.display || !eglInitialize(s.display, &major, &minor)) return refuse("no usable EGL display");
    eglBindAPI(0x30A2);
    const int32_t wanted[] = {0x3040, 0x0008, 0x3033, title ? 0x0004 : 0x0001, 0x3024, 8, 0x3023, 8, 0x3022, 8, 0x3025, 0, 0x3038};
    Handle config;
    if (!eglChooseConfig(s.display, wanted, &config, 1, &count) || count == 0) return refuse("no OpenGL config with 8-bit RGB");
    const int32_t version[] = {0x3098, 4, 0x30FB, 6, 0x30FD, 1, 0x31B0, debug != 0, 0x3038};
    s.context = eglCreateContext(s.display, config, NULL, version);
    if (!s.context) return refuse("the driver has no OpenGL 4.6 core context");
    if (!title) return eglMakeCurrent(s.display, NULL, NULL, s.context) ? 1 : refuse("surfaceless contexts are not supported");

    s.window = XCreateSimpleWindow(s.x, XRootWindow(s.x, XDefaultScreen(s.x)), 0, 0, width, height, 0, 0, 0);
    if (!s.window) return refuse("cannot create a window");
    s.width = (int32_t)width;
    s.height = (int32_t)height;
    XStoreName(s.x, s.window, title);
    // Key, button and motion events plus structure notifications.
    XSelectInput(s.x, s.window, 0x2004F);
    s.closing = XInternAtom(s.x, "WM_DELETE_WINDOW", 0);
    XSetWMProtocols(s.x, s.window, &s.closing, 1);
    int supported;
    XkbSetDetectableAutoRepeat(s.x, 1, &supported);
    const char empty[8] = {0};
    const Id map = XCreateBitmapFromData(s.x, s.window, empty, 8, 8);
    Id front[2] = {0}, back[2] = {0};
    s.blank = XCreatePixmapCursor(s.x, map, map, front, back, 0, 0);
    XMapRaised(s.x, s.window);
    XFlush(s.x);
    s.surface = eglCreateWindowSurface(s.display, config, s.window, NULL);
    if (!s.surface || !eglMakeCurrent(s.display, s.surface, s.surface, s.context)) return refuse("cannot present to the window");
    s.config = config;
    s.vsync = vsync != 0;
    eglSwapInterval(s.display, s.vsync);
    s.polled_at = now();
    return 1;
}

void desk_close(void)
{
    if (desk_splashing) desk_splash_quit();
    if (s.display) {
        eglMakeCurrent(s.display, NULL, NULL, NULL);
        if (s.surface) eglDestroySurface(s.display, s.surface);
        if (s.context) eglDestroyContext(s.display, s.context);
        eglTerminate(s.display);
    }
    if (s.window) XDestroyWindow(s.x, s.window);
    if (s.x) XCloseDisplay(s.x);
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
    if (s.surface && !desk_splashing) eglSwapBuffers(s.display, s.surface);
}

// A surface can be current to one thread only, so the first context lets go of it for the while.
int32_t desk_second_open(void)
{
    // Under WSL, Mesa's Direct3D 12 driver presents hardly anything for seconds after the surface changed hands.
    if (!s.surface || access("/dev/dxg", F_OK) == 0) return 0;
    const int32_t version[] = {0x3098, 4, 0x30FB, 6, 0x30FD, 1, 0x3038};
    s.second = eglCreateContext(s.display, s.config, NULL, version);
    if (!s.second) return 0;
    if (eglMakeCurrent(s.display, NULL, NULL, s.context)) return 1;
    eglDestroyContext(s.display, s.second);
    s.second = NULL;
    return 0;
}

int32_t desk_second_bind(void)
{
    eglBindAPI(0x30A2);
    if (!eglMakeCurrent(s.display, s.surface, s.surface, s.second)) return 0;
    eglSwapInterval(s.display, 1);
    return 1;
}

void desk_second_swap(void) { eglSwapBuffers(s.display, s.surface); }
void desk_second_release(void) { eglMakeCurrent(s.display, NULL, NULL, NULL); }

void desk_second_close(void)
{
    if (s.second) eglDestroyContext(s.display, s.second);
    s.second = NULL;
    eglMakeCurrent(s.display, s.surface, s.surface, s.context);
    eglSwapInterval(s.display, s.vsync);
}

// As desk_open made it, or as the last event said.
void desk_second_size(int32_t *width, int32_t *height)
{
    *width = __atomic_load_n(&s.width, __ATOMIC_RELAXED);
    *height = __atomic_load_n(&s.height, __ATOMIC_RELAXED);
}

static void moved(int32_t x, int32_t y, int32_t *dx, int32_t *dy)
{
    const int32_t cx = s.width / 2, cy = s.height / 2;
    *dx = s.known ? x - s.last_x : 0;
    *dy = s.known ? y - s.last_y : 0;
    s.known = 1;
    s.last_x = x;
    s.last_y = y;
    s.moved_at = now();
    if (s.waiting) {
        s.waiting = 0;
        if (abs(x - cx) < 12 && abs(y - cy) < 12) {
            s.refused = 0;
            *dx = *dy = 0;
            return;
        }
        s.refused++;
    }
    s.edge = s.refused < 12 ? 0 : x < s.width / 12 ? -1 : x > s.width * 11 / 12 ? 1 : 0;
    if (s.held && s.refused < 12 && (abs(x - cx) > cx / 2 || abs(y - cy) > cy / 2)) {
        XWarpPointer(s.x, 0, s.window, 0, 0, 0, 0, cx, cy);
        XFlush(s.x);
        s.waiting = 1;
    }
}

uint64_t desk_poll(int32_t *out, size_t room)
{
    size_t n = 0;
    if (!s.window) return 0;
    const double t = now(), dt = t - s.polled_at;
    if (s.held && s.edge && t - s.moved_at < 3.0 && dt > 0.002 && room >= EVENT_NUMBERS) {
        const int32_t push[] = {EVENT_MOUSE_MOVE, s.last_x, s.last_y, (int32_t)(s.edge * (dt < 0.1 ? dt : 0.1) * 570.0), 0};
        memcpy(out, push, sizeof push);
        n = EVENT_NUMBERS;
    }
    s.polled_at = t;
    while (n + EVENT_NUMBERS <= room && XPending(s.x) > 0) {
        Event e;
        XNextEvent(s.x, &e);
        int32_t *o = out + n;
        memset(o, 0, EVENT_NUMBERS * sizeof *o);
        switch (e.type) {
        case 2: o[0] = EVENT_KEY_DOWN; o[1] = (int32_t)XLookupKeysym(&e, 0); break;
        case 3: o[0] = EVENT_KEY_UP; o[1] = (int32_t)XLookupKeysym(&e, 0); break;
        case 4: o[0] = EVENT_MOUSE_DOWN; o[1] = (int32_t)e.words[21]; break;
        case 5: o[0] = EVENT_MOUSE_UP; o[1] = (int32_t)e.words[21]; break;
        case 6:
            o[0] = EVENT_MOUSE_MOVE;
            o[1] = (int32_t)e.words[16];
            o[2] = (int32_t)e.words[17];
            moved(o[1], o[2], &o[3], &o[4]);
            break;
        case 22:
            if (((int32_t)e.words[14] == s.width && (int32_t)e.words[15] == s.height) || !e.words[14] || !e.words[15]) continue;
            o[0] = EVENT_RESIZE;
            o[1] = s.width = (int32_t)e.words[14];
            o[2] = s.height = (int32_t)e.words[15];
            break;
        case 33:
            if (e.words[14] != (uint32_t)s.closing) continue;
            o[0] = EVENT_CLOSE;
            break;
        default: continue;
        }
        n += EVENT_NUMBERS;
    }
    return n;
}

void desk_hold_mouse(int32_t on)
{
    if (!s.window || s.held == (on != 0)) return;
    s.known = 0;
    // Owner events, so that they keep coming to the window; 0x4C is buttons and movement.
    if (on) s.held = XGrabPointer(s.x, s.window, 1, 0x4C, 1, 1, s.window, s.blank, 0) == 0;
    else {
        XUngrabPointer(s.x, 0);
        s.held = 0;
    }
    XFlush(s.x);
}

int32_t desk_holds_mouse(void) { return s.held; }

void desk_screen(int32_t *out, size_t room)
{
    if (room < 4) return;
    memset(out, 0, 4 * sizeof *out);
    const Handle x = s.x ? s.x : XOpenDisplay(NULL);
    if (!x) return;
    out[2] = XDisplayWidth(x, XDefaultScreen(x));
    out[3] = XDisplayHeight(x, XDefaultScreen(x));
    // Xlib does not know how thick frames and panels are; this is a guess that leaves room for both.
    out[0] = out[2] - 16;
    out[1] = out[3] - 96;
    if (x != s.x) XCloseDisplay(x);
}

void desk_resize(uint32_t width, uint32_t height)
{
    if (!s.window) return;
    XResizeWindow(s.x, s.window, width, height);
    XFlush(s.x);
}

void desk_fullscreen(int32_t on)
{
    if (!s.window) return;
    // Asking the window manager: a ClientMessage with the fields at their places in 64-bit Xlib.
    Event e;
    memset(&e, 0, sizeof e);
    const Id kind = XInternAtom(s.x, "_NET_WM_STATE", 0), full = XInternAtom(s.x, "_NET_WM_STATE_FULLSCREEN", 0);
    Id *longs = (Id *)&e;
    e.type = 33;
    longs[4] = s.window;
    longs[5] = kind;
    e.words[12] = 32;
    longs[7] = on != 0;
    longs[8] = full;
    XSendEvent(s.x, XRootWindow(s.x, XDefaultScreen(s.x)), 0, 0x180000, &e);
    XFlush(s.x);
}

int32_t desk_plugged_in(void)
{
    static const char *const names[] = {"AC", "AC0", "AC1", "ACAD", "ADP0", "ADP1"};
    for (size_t i = 0; i < sizeof names / sizeof *names; ++i) {
        char path[64];
        snprintf(path, sizeof path, "/sys/class/power_supply/%s/online", names[i]);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        const int c = fgetc(f);
        fclose(f);
        if (c == '0' || c == '1') return c - '0';
    }
    return -1;
}
#endif
