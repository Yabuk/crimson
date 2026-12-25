// A thread of its own that draws one shader over the whole window every refresh, while the thread of the window is busy
// with something long. It has its own context (desk_second_*), so it waits for nothing the other one does.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#define _GNU_SOURCE
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#endif
#include "platform.h"
#include <stdio.h>
#include <string.h>

void glAttachShader(uint32_t, uint32_t);
void glBindVertexArray(uint32_t);
void glCompileShader(uint32_t);
uint32_t glCreateProgram(void);
uint32_t glCreateShader(uint32_t);
void glCreateVertexArrays(int32_t, uint32_t *);
void glDeleteProgram(uint32_t);
void glDeleteShader(uint32_t);
void glDeleteVertexArrays(int32_t, const uint32_t *);
void glDrawArrays(uint32_t, int32_t, int32_t);
void glGetProgramInfoLog(uint32_t, int32_t, int32_t *, char *);
void glGetProgramiv(uint32_t, uint32_t, int32_t *);
void glLinkProgram(uint32_t);
void glProgramUniform4fv(uint32_t, int32_t, int32_t, const float *);
void glShaderSource(uint32_t, int32_t, const char *const *, const int32_t *);
void glUseProgram(uint32_t);
void glViewport(int32_t, int32_t, int32_t, int32_t);

enum { TRACE = 4096, SOURCE = 65536 };
static struct {
#ifdef _WIN32
    HANDLE thread;
#else
    pthread_t thread;
#endif
    char source[SOURCE];
    // What the caller says, as the bits of floats; read by the thread.
    uint32_t reached, limit, pace, finish;
    // 0 while the thread gets ready, 1 drawing, -1 it could not.
    int32_t ready, quit;
    // What the thread saw, read after it has ended: seconds and share of each picture.
    float trace[TRACE][2];
    uint32_t frames;
    float seconds, longest, cpu;
    float running;
    char why[256];
} p;

static void put(uint32_t *at, float v)
{
    uint32_t bits;
    memcpy(&bits, &v, 4);
    __atomic_store_n(at, bits, __ATOMIC_RELEASE);
}

static float get(const uint32_t *at)
{
    const uint32_t bits = __atomic_load_n(at, __ATOMIC_ACQUIRE);
    float v;
    memcpy(&v, &bits, 4);
    return v;
}

static double now(void)
{
#ifdef _WIN32
    LARGE_INTEGER c, f;
    QueryPerformanceCounter(&c);
    QueryPerformanceFrequency(&f);
    return (double)c.QuadPart / (double)f.QuadPart;
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
#endif
}

static double spent(void)
{
#ifdef _WIN32
    FILETIME a, b, kernel, user;
    if (!GetThreadTimes(GetCurrentThread(), &a, &b, &kernel, &user)) return 0;
    return ((double)kernel.dwLowDateTime + user.dwLowDateTime + 4294967296.0 * ((double)kernel.dwHighDateTime + user.dwHighDateTime)) * 1e-7;
#else
    struct timespec t;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
#endif
}

static void nap(int ms)
{
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    usleep((useconds_t)ms * 1000);
#endif
}

static uint32_t build(void)
{
    static const char *const vertex = "#version 460 core\nout gl_PerVertex { vec4 gl_Position; };\n"
                                      "void main() { gl_Position = vec4(vec2((gl_VertexID << 1) & 2, gl_VertexID & 2) * 2.0 - 1.0, 0.0, 1.0); }\n";
    const char *const fragment = p.source;
    const uint32_t v = glCreateShader(0x8B31), f = glCreateShader(0x8B30), program = glCreateProgram();
    glShaderSource(v, 1, &vertex, NULL);
    glShaderSource(f, 1, &fragment, NULL);
    glCompileShader(v);
    glCompileShader(f);
    glAttachShader(program, v);
    glAttachShader(program, f);
    glLinkProgram(program);
    glDeleteShader(v);
    glDeleteShader(f);
    int32_t linked = 0;
    glGetProgramiv(program, 0x8B82, &linked);
    if (linked) return program;
    glGetProgramInfoLog(program, sizeof p.why - 1, NULL, p.why);
    glDeleteProgram(program);
    return 0;
}

// The share shown goes at `pace` toward what was reached and past it, slows down before `limit`, never goes back and never
// quite stands still. Once told to finish, it runs to the end.
static float chase(float shown, float dt)
{
    const float finish = get(&p.finish);
    if (finish > 0) {
        // The speed that gets there in time is taken once, and at least a brisk one.
        if (p.running == 0) p.running = (1 - shown) / finish > 0.8f ? (1 - shown) / finish : 0.8f;
        const float next = shown + p.running * dt;
        return next < 1 ? next : 1;
    }
    const float reached = get(&p.reached), limit = get(&p.limit);
    float speed = get(&p.pace);
    if (shown < reached && (reached - shown) * 3 > speed) speed = (reached - shown) * 3;
    const float room = (limit - shown) / 0.06f;
    speed *= room < 0 ? 0 : room > 1 ? 1 : room;
    if (speed < 0.004f) speed = 0.004f;
    const float next = shown + speed * dt;
    return next < 0.995f ? next : shown > 0.995f ? shown : 0.995f;
}

static void draw(void)
{
    if (!desk_second_bind()) {
        snprintf(p.why, sizeof p.why, "the second context cannot be made current");
        __atomic_store_n(&p.ready, -1, __ATOMIC_RELEASE);
        return;
    }
    const uint32_t program = build();
    if (!program) {
        desk_second_release();
        __atomic_store_n(&p.ready, -1, __ATOMIC_RELEASE);
        return;
    }
    uint32_t vao = 0;
    glCreateVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glUseProgram(program);
    __atomic_store_n(&p.ready, 1, __ATOMIC_RELEASE);
    const double start = now();
    double before = start, shown_at = 0;
    float share = 0;
    for (;;) {
        const int quit = __atomic_load_n(&p.quit, __ATOMIC_ACQUIRE);
        const double t = now();
        // A long gap is no leap.
        const float dt = (float)(t - before);
        before = t;
        share = chase(share, dt < 0.05f ? dt : 0.05f);
        int32_t width = 0, height = 0;
        desk_second_size(&width, &height);
        glViewport(0, 0, width, height);
        const float at[4] = {(float)width, (float)height, (float)(t - start), share};
        glProgramUniform4fv(program, 0, 1, at);
        glDrawArrays(0x0004, 0, 3);
        desk_second_swap();
        const double done = now();
        if (shown_at > 0 && (float)(done - shown_at) > p.longest) p.longest = (float)(done - shown_at);
        shown_at = done;
        if (p.frames < TRACE) {
            p.trace[p.frames][0] = at[2];
            p.trace[p.frames][1] = share;
            p.frames++;
        }
        p.seconds = at[2];
        if (quit && share >= 1) break;
        // Where the refresh is not waited for, do not burn a core.
        if (done - t < 0.004) nap(8);
    }
    p.cpu = (float)spent();
    glDeleteProgram(program);
    glDeleteVertexArrays(1, &vao);
    desk_second_release();
}

#ifdef _WIN32
static DWORD WINAPI run(LPVOID unused)
{
    (void)unused;
    // It sleeps nearly all the time, and whoever loads takes every core.
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    draw();
    return 0;
}
#else
static void *run(void *unused)
{
    (void)unused;
    draw();
    return NULL;
}
#endif

static void join(void)
{
#ifdef _WIN32
    // Presenting may send the window a message and wait for this thread to take it.
    while (MsgWaitForMultipleObjects(1, &p.thread, FALSE, INFINITE, QS_SENDMESSAGE) == WAIT_OBJECT_0 + 1) {
        MSG m;
        PeekMessageW(&m, NULL, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
    }
    CloseHandle(p.thread);
#else
    pthread_join(p.thread, NULL);
#endif
}

int32_t desk_splash_start(const uint8_t *source, size_t length)
{
    if (desk_splashing || length >= SOURCE) {
        desk_splash_refuse(desk_splashing ? "a splash is running" : "the shader is too long");
        return 0;
    }
    memset(&p, 0, sizeof p);
    memcpy(p.source, source, length);
    put(&p.limit, 1);
    if (!desk_second_open()) {
        desk_splash_refuse("there is no window, or the driver gives no second context");
        return 0;
    }
    desk_splashing = 1;
#ifdef _WIN32
    p.thread = CreateThread(NULL, 0, run, NULL, 0, NULL);
    const int started = p.thread != NULL;
#else
    const int started = pthread_create(&p.thread, NULL, run, NULL) == 0;
#endif
    while (started && !__atomic_load_n(&p.ready, __ATOMIC_ACQUIRE)) {
#ifdef _WIN32
        MSG m;
        PeekMessageW(&m, NULL, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
#endif
        nap(1);
    }
    if (started && p.ready == 1) return 1;
    if (started) join();
    desk_splashing = 0;
    desk_second_close();
    desk_splash_refuse(p.why[0] ? p.why : "the thread cannot be started");
    return 0;
}

void desk_splash_aim(float reached, float limit, float pace)
{
    put(&p.reached, reached);
    put(&p.limit, limit);
    put(&p.pace, pace);
}

static void stop(float finish)
{
    if (!desk_splashing) return;
    put(&p.finish, finish > 0.001f ? finish : 0.001f);
    __atomic_store_n(&p.quit, 1, __ATOMIC_RELEASE);
    join();
    desk_splashing = 0;
    desk_second_close();
}

void desk_splash_quit(void) { stop(0); }

// Fills `out` with: pictures shown, seconds since the start, longest time between two pictures, the thread's processor
// time, then seconds and share of each picture. Returns how many numbers it wrote.
uint64_t desk_splash_stop(float finish, float *out, size_t room)
{
    stop(finish);
    if (room < 4) return 0;
    out[0] = (float)p.frames;
    out[1] = p.seconds;
    out[2] = p.longest;
    out[3] = p.cpu;
    size_t n = 4;
    for (uint32_t i = 0; i < p.frames && n + 2 <= room; ++i, n += 2) memcpy(out + n, p.trace[i], sizeof p.trace[i]);
    return n;
}
