// WASAPI in shared mode, driven by its event. Elsewhere it stays quiet but keeps time, so that a program runs the same.
#include "platform.h"

enum { SPEAKERS_RATE = 48000 };

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <string.h>

static struct {
    IMMDeviceEnumerator *all;
    IAudioClient *client;
    IAudioRenderClient *render;
    HANDLE ready;
    WCHAR *name;
    UINT32 size;
    ULONGLONG looked;
    int32_t playing;
} a;

static uint64_t gaps;
// One call at a time, whoever calls.
static SRWLOCK lock = SRWLOCK_INIT;

// Names spelled out here, so that no library of GUIDs is needed.
static const CLSID ENUMERATOR = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
static const IID I_ENUMERATOR = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
static const IID I_CLIENT = {0x1CB9AD4C, 0xDBFA, 0x4C32, {0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2}};
static const IID I_RENDER = {0xF294ACFC, 0x3146, 0x4483, {0xA7, 0xBF, 0xAD, 0xDC, 0xA7, 0xC2, 0x60, 0xE2}};

static void let_go(void)
{
    if (a.client) IAudioClient_Stop(a.client);
    if (a.render) IAudioRenderClient_Release(a.render);
    if (a.client) IAudioClient_Release(a.client);
    if (a.name) CoTaskMemFree(a.name);
    a.render = NULL;
    a.client = NULL;
    a.name = NULL;
    a.playing = 0;
}

static int take(void)
{
    IMMDevice *device = NULL;
    a.looked = GetTickCount64();
    if (!a.all || FAILED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(a.all, eRender, eConsole, &device))) return 0;
    WAVEFORMATEX f = {0};
    f.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    f.nChannels = 2;
    f.nSamplesPerSec = SPEAKERS_RATE;
    f.wBitsPerSample = 32;
    f.nBlockAlign = 8;
    f.nAvgBytesPerSec = SPEAKERS_RATE * 8;
    const DWORD how = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    // Thirty milliseconds: short enough to belong to what is on screen, long enough for a busy machine.
    const int ok = SUCCEEDED(IMMDevice_GetId(device, &a.name)) && SUCCEEDED(IMMDevice_Activate(device, &I_CLIENT, CLSCTX_ALL, NULL, (void **)&a.client)) &&
                   SUCCEEDED(IAudioClient_Initialize(a.client, AUDCLNT_SHAREMODE_SHARED, how, 300000, 0, &f, NULL)) &&
                   SUCCEEDED(IAudioClient_SetEventHandle(a.client, a.ready)) && SUCCEEDED(IAudioClient_GetBufferSize(a.client, &a.size)) &&
                   SUCCEEDED(IAudioClient_GetService(a.client, &I_RENDER, (void **)&a.render)) && SUCCEEDED(IAudioClient_Start(a.client));
    IMMDevice_Release(device);
    if (!ok) let_go();
    return ok;
}

// Somebody put headphones on: the old device still works, but nobody listens to it.
static int moved(void)
{
    IMMDevice *device = NULL;
    WCHAR *name = NULL;
    a.looked = GetTickCount64();
    if (FAILED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(a.all, eRender, eConsole, &device))) return 0;
    const int other = SUCCEEDED(IMMDevice_GetId(device, &name)) && a.name && wcscmp(name, a.name) != 0;
    if (name) CoTaskMemFree(name);
    IMMDevice_Release(device);
    return other;
}

static int32_t open_now(void)
{
    // It is fine if this thread has been set up already, one way or the other.
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (!a.ready) a.ready = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!a.all) CoCreateInstance(&ENUMERATOR, NULL, CLSCTX_ALL, &I_ENUMERATOR, (void **)&a.all);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    return take();
}

static uint64_t wait_now(void)
{
    if (a.client && GetTickCount64() - a.looked > 2000 && moved()) let_go();
    if (!a.client) {
        // Nobody can hear it, but it goes on all the same, and later everything is where it should be.
        if (GetTickCount64() - a.looked < 1000 || !take()) { Sleep(20); return SPEAKERS_RATE / 50; }
    }
    WaitForSingleObject(a.ready, 100);
    UINT32 queued = 0;
    if (FAILED(IAudioClient_GetCurrentPadding(a.client, &queued))) { let_go(); return 0; }
    if (a.playing && queued == 0) gaps++;
    return a.size - queued;
}

static void play_now(const float *samples, size_t count)
{
    const UINT32 pairs = (UINT32)(count / 2);
    BYTE *to = NULL;
    if (!a.render || !pairs) return;
    if (FAILED(IAudioRenderClient_GetBuffer(a.render, pairs, &to))) { let_go(); return; }
    memcpy(to, samples, pairs * 2 * sizeof *samples);
    IAudioRenderClient_ReleaseBuffer(a.render, pairs, 0);
    a.playing = 1;
}

static void close_now(void)
{
    // What is queued may still be heard.
    if (a.client) Sleep(40);
    let_go();
    if (a.all) IMMDeviceEnumerator_Release(a.all);
    if (a.ready) CloseHandle(a.ready);
    a.all = NULL;
    a.ready = NULL;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
}

int32_t speakers_open(void)
{
    AcquireSRWLockExclusive(&lock);
    const int32_t ok = open_now();
    ReleaseSRWLockExclusive(&lock);
    return ok;
}

uint64_t speakers_wait(void)
{
    AcquireSRWLockExclusive(&lock);
    const uint64_t pairs = wait_now();
    ReleaseSRWLockExclusive(&lock);
    return pairs;
}

void speakers_play(const float *samples, size_t count)
{
    AcquireSRWLockExclusive(&lock);
    play_now(samples, count);
    ReleaseSRWLockExclusive(&lock);
}

void speakers_close(void)
{
    AcquireSRWLockExclusive(&lock);
    close_now();
    ReleaseSRWLockExclusive(&lock);
}

uint64_t speakers_gaps(void)
{
    AcquireSRWLockShared(&lock);
    const uint64_t n = gaps;
    ReleaseSRWLockShared(&lock);
    return n;
}
#else
#include <time.h>

int32_t speakers_open(void) { return 0; }

uint64_t speakers_wait(void)
{
    const struct timespec t = {0, 10000000};
    nanosleep(&t, NULL);
    return SPEAKERS_RATE / 100;
}

void speakers_play(const float *samples, size_t count) { (void)samples; (void)count; }
void speakers_close(void) {}
uint64_t speakers_gaps(void) { return 0; }
#endif
