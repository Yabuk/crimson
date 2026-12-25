// The one place that knows the operating system: a window with its input, and an OpenGL 4.6 context
// for it. One device at a time, called from one thread.
#pragma once
#include <stddef.h>
#include <stdint.h>

// How to pick among several GPUs.
enum { ADAPTER_FASTEST = 0, ADAPTER_SYSTEM = 1, ADAPTER_SOFTWARE = 2 };

// Input, five numbers each: what happened, then x and y (or a key, or a button), then the movement.
// Keys are X keysyms everywhere.
enum { EVENT_CLOSE = 0, EVENT_KEY_DOWN, EVENT_KEY_UP, EVENT_MOUSE_MOVE, EVENT_MOUSE_DOWN, EVENT_MOUSE_UP, EVENT_RESIZE };
enum { EVENT_NUMBERS = 5 };

// Opens a context, with a window if there is a title. Returns 1, or 0 with the reason in desk_error.
int32_t desk_open(const char *title, uint32_t width, uint32_t height, int32_t vsync, int32_t adapter, int32_t debug);
void desk_close(void);
// Copies the reason into `out` and returns its length.
uint64_t desk_error(uint8_t *out, size_t room);
void desk_present(void);
// Fills `out` with events and returns how many numbers it wrote. Call again until it returns 0.
uint64_t desk_poll(int32_t *out, size_t room);
// Hide the pointer and report only how far it moves. The system can take it back, so ask.
void desk_hold_mouse(int32_t on);
int32_t desk_holds_mouse(void);
// Four numbers: the largest window that fits on the screen, not counting its frame, and the whole screen.
// Works before desk_open too.
void desk_screen(int32_t *out, size_t room);
void desk_resize(uint32_t width, uint32_t height);
// Cover the whole screen, or go back to the window there was before.
void desk_fullscreen(int32_t on);
// A second context for the same window, for a thread of its own to draw with (splash.c). `open` and `close` belong to the
// thread of desk_open, `bind`, `swap` and `release` to the other one. While it is open, only that one presents.
int32_t desk_second_open(void);
int32_t desk_second_bind(void);
void desk_second_swap(void);
void desk_second_release(void);
void desk_second_close(void);
void desk_second_size(int32_t *width, int32_t *height);
void desk_splash_refuse(const char *why);
void desk_splash_quit(void);
// Set by splash.c: desk_present does nothing and desk_close stops the thread first.
extern int32_t desk_splashing;
// 1 when plugged in, 0 on battery, -1 when the machine does not say.
int32_t desk_plugged_in(void);

// The speakers: 48000 samples a second, left and right in turn, floats from -1 to 1. For any one thread, not necessarily the window's.
// Returns 1, or 0 if there is nothing to play on now. It may turn up later, so go on asking for `speakers_wait`.
int32_t speakers_open(void);
// Waits until there is room, a tenth of a second at most, and returns for how many pairs. Follows the system to another device, and without any it keeps time.
uint64_t speakers_wait(void);
void speakers_play(const float *samples, size_t count);
void speakers_close(void);
// How often the next samples came too late and there was a gap.
uint64_t speakers_gaps(void);
