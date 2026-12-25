// gpu.h without linking to any implementation: the first one that is asked for is loaded from crimson_gpu.dll, next to the
// program. A program that never opens it neither needs the file nor notices that it is missing.
#include "gpu.h"
#include <string.h>

#define FUNCTIONS(F) \
    F(int32_t, gpu_open, (void), ()) \
    F(uint64_t, gpu_name, (uint8_t* out, size_t room), (out, room)) \
    F(uint64_t, gpu_alloc, (uint64_t bytes, uint32_t kind), (bytes, kind)) \
    F(int32_t, gpu_write, (uint64_t address, const uint32_t* words, size_t count), (address, words, count)) \
    F(int32_t, gpu_read, (uint64_t address, uint32_t* words, size_t count), (address, words, count)) \
    F(uint64_t, gpu_texture, (uint32_t format, uint32_t width, uint32_t height, uint32_t layers, uint32_t levels, uint32_t use), (format, width, height, layers, levels, use)) \
    F(uint32_t, gpu_view_read, (uint64_t texture), (texture)) \
    F(uint32_t, gpu_view_write, (uint64_t texture, uint32_t level), (texture, level)) \
    F(uint32_t, gpu_sampler, (int32_t anisotropic), (anisotropic)) \
    F(uint64_t, gpu_compute, (const uint8_t* code, size_t bytes, const char* entry), (code, bytes, entry)) \
    F(uint64_t, gpu_raster, (const uint8_t* vertex, size_t vertex_bytes, const char* vertex_entry, const uint8_t* fragment, size_t fragment_bytes, const char* fragment_entry, const uint32_t* targets, size_t target_count, int32_t both_sides), (vertex, vertex_bytes, vertex_entry, fragment, fragment_bytes, fragment_entry, targets, target_count, both_sides)) \
    F(uint32_t, gpu_begin, (void), ()) \
    F(uint32_t, gpu_times, (float* out, size_t room), (out, room))

#define COMMANDS(F) \
    F(gpu_close, (void), ()) \
    F(gpu_free, (uint64_t address), (address)) \
    F(gpu_texture_free, (uint64_t texture), (texture)) \
    F(gpu_copy, (uint64_t from, uint64_t to, uint64_t bytes), (from, to, bytes)) \
    F(gpu_copy_to_texture, (uint64_t from, uint64_t texture, uint32_t level, uint64_t bytes), (from, texture, level, bytes)) \
    F(gpu_copy_from_texture, (uint64_t texture, uint64_t to, uint64_t bytes), (texture, to, bytes)) \
    F(gpu_barrier, (uint32_t before, uint32_t after), (before, after)) \
    F(gpu_dispatch, (uint64_t pipeline, uint64_t root, uint32_t x, uint32_t y, uint32_t z), (pipeline, root, x, y, z)) \
    F(gpu_pass, (const uint64_t* targets, size_t target_count, uint64_t depth, int32_t clear), (targets, target_count, depth, clear)) \
    F(gpu_draw, (uint64_t pipeline, uint64_t root, uint64_t indices, uint64_t index_bytes, uint64_t arguments, uint32_t count), (pipeline, root, indices, index_bytes, arguments, count)) \
    F(gpu_pass_end, (void), ()) \
    F(gpu_mark, (void), ()) \
    F(gpu_end, (void), ()) \
    F(gpu_wait, (void), ())

static const char* problem = "";

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FUNCTION_POINTER(R, name, parameters, arguments) static R (*p_##name) parameters;
#define COMMAND_POINTER(name, parameters, arguments) static void (*p_##name) parameters;
FUNCTIONS(FUNCTION_POINTER)
COMMANDS(COMMAND_POINTER)
static uint64_t (*p_gpu_error)(uint8_t* out, size_t room);

static int load(void) {
    if (p_gpu_error) return 1;
    HMODULE lib = LoadLibraryA("crimson_gpu.dll");
    if (!lib) { problem = "crimson_gpu.dll is not next to the program; crimson/gpu/build.sh makes it"; return 0; }
    int missing = 0;
#define FIND(name) missing |= !(*(FARPROC*)&p_##name = GetProcAddress(lib, #name));
#define FIND_FUNCTION(R, name, parameters, arguments) FIND(name)
#define FIND_COMMAND(name, parameters, arguments) FIND(name)
    FUNCTIONS(FIND_FUNCTION)
    COMMANDS(FIND_COMMAND)
    FIND(gpu_error)
    if (missing) { p_gpu_error = 0; problem = "crimson_gpu.dll is from another version; build it again"; return 0; }
    return 1;
}

#define FUNCTION(R, name, parameters, arguments) R name parameters { return load() ? p_##name arguments : 0; }
#define COMMAND(name, parameters, arguments) void name parameters { if (load()) p_##name arguments; }
#else
static uint64_t (*const p_gpu_error)(uint8_t* out, size_t room) = 0;
static int load(void) { problem = "gpu.h has no implementation on this system yet"; return 0; }
#define FUNCTION(R, name, parameters, arguments) R name parameters { load(); return 0; }
#define COMMAND(name, parameters, arguments) void name parameters { load(); }
#endif

FUNCTIONS(FUNCTION)
COMMANDS(COMMAND)

uint64_t gpu_error(uint8_t* out, size_t room) {
    if (p_gpu_error) return p_gpu_error(out, room);
    size_t n = strlen(problem);
    if (n > room) n = room;
    memcpy(out, problem, n);
    return n;
}
