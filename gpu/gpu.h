// The renderer's own view of a GPU: memory behind plain addresses, textures behind plain numbers, pipelines, passes.
// Nothing here names Vulkan or NoGraphicsAPI, so another implementation can take its place without anybody noticing.
// It holds what the geometry pass needs and grows with the passes that follow it.
//
// One device at a time, called from one thread. Numbers and addresses are never 0; 0 means it failed, and gpu_error says why.
#pragma once
#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32) && defined(GPU_BUILD)
#define GPU_API extern "C" __declspec(dllexport)
#elif defined(__cplusplus)
#define GPU_API extern "C"
#else
#define GPU_API
#endif

// Returns 1, or 0 with the reason in gpu_error.
GPU_API int32_t gpu_open(void);
GPU_API void gpu_close(void);
// Copy text into `out` and return its length. Reading the last error clears it.
GPU_API uint64_t gpu_error(uint8_t* out, size_t room);
GPU_API uint64_t gpu_name(uint8_t* out, size_t room);

// --- Memory. A shader follows the same address the CPU got. Addresses are multiples of GPU_ALIGN. ---

enum { GPU_ALIGN = 256 };
// UPLOAD: the CPU writes, the GPU reads. LOCAL: only the GPU. READBACK: the GPU writes, the CPU reads.
enum { GPU_UPLOAD = 0, GPU_LOCAL = 1, GPU_READBACK = 2 };
GPU_API uint64_t gpu_alloc(uint64_t bytes, uint32_t kind);
// The GPU must be done with it: call gpu_wait first.
GPU_API void gpu_free(uint64_t address);
GPU_API int32_t gpu_write(uint64_t address, const uint32_t* words, size_t count);
GPU_API int32_t gpu_read(uint64_t address, uint32_t* words, size_t count);

// --- Textures. Shaders reach them by the number of a view, all from one heap. ---

enum { GPU_RGBA8 = 0, GPU_RGBA8_SRGB = 1, GPU_RG16 = 2, GPU_RG16F = 3, GPU_R11G11B10F = 4, GPU_R32F = 5, GPU_DEPTH32F = 6 };
enum { GPU_SAMPLED = 1, GPU_STORAGE = 2, GPU_TARGET = 4 };
// `layers` 0 is a plain 2D texture, 1 and more an array.
GPU_API uint64_t gpu_texture(uint32_t format, uint32_t width, uint32_t height, uint32_t layers, uint32_t levels, uint32_t use);
GPU_API void gpu_texture_free(uint64_t texture);
// The number a shader reads the texture by, or writes one level of it by. It stays until the texture is freed.
GPU_API uint32_t gpu_view_read(uint64_t texture);
GPU_API uint32_t gpu_view_write(uint64_t texture, uint32_t level);
// Trilinear and repeating; with `anisotropic`, sharp at a slant as far as the implementation goes.
GPU_API uint32_t gpu_sampler(int32_t anisotropic);

// --- Pipelines. `code` is what gpu/build.sh makes of a Slang entry point. ---

GPU_API uint64_t gpu_compute(const uint8_t* code, size_t bytes, const char* entry);
// The order of `targets` is that of the pass. Depth is GPU_DEPTH32F, reversed: a pixel wins when its depth is greater.
// A triangle that is counter-clockwise with y up faces the viewer. With `both_sides` none is dropped, and SV_IsFrontFace
// is then the wrong way round (a quirk of NoGraphicsAPI the shader has to know about).
GPU_API uint64_t gpu_raster(const uint8_t* vertex, size_t vertex_bytes, const char* vertex_entry,
                            const uint8_t* fragment, size_t fragment_bytes, const char* fragment_entry,
                            const uint32_t* targets, size_t target_count, int32_t both_sides);

// --- A frame. ---

// Returns 0 or 1: which of the two frames in flight this is, so whose memory is free to overwrite. Waits for it.
GPU_API uint32_t gpu_begin(void);
GPU_API void gpu_copy(uint64_t from, uint64_t to, uint64_t bytes);
// All layers of one level, tightly packed.
GPU_API void gpu_copy_to_texture(uint64_t from, uint64_t texture, uint32_t level, uint64_t bytes);
GPU_API void gpu_copy_from_texture(uint64_t texture, uint64_t to, uint64_t bytes);

// What was written by the kinds of work in `before` is seen by the kinds in `after`.
enum { GPU_COPY = 1, GPU_COMPUTE = 2, GPU_ARGUMENTS = 4, GPU_DRAWING = 8, GPU_TARGETS = 16, GPU_CPU = 32 };
GPU_API void gpu_barrier(uint32_t before, uint32_t after);

// A shader finds all its data from `root`, an address that is a multiple of GPU_ALIGN.
GPU_API void gpu_dispatch(uint64_t pipeline, uint64_t root, uint32_t x, uint32_t y, uint32_t z);
// Row 0 of the targets is y = -1, as in OpenGL.
GPU_API void gpu_pass(const uint64_t* targets, size_t target_count, uint64_t depth, int32_t clear);
// `count` draws of 32-bit indices, each described by five words at `arguments` as in Vulkan and OpenGL.
GPU_API void gpu_draw(uint64_t pipeline, uint64_t root, uint64_t indices, uint64_t index_bytes, uint64_t arguments, uint32_t count);
GPU_API void gpu_pass_end(void);
// A point in time on the GPU, at most 32 in a frame.
GPU_API void gpu_mark(void);
GPU_API void gpu_end(void);
// Until the GPU has finished everything.
GPU_API void gpu_wait(void);
// Milliseconds between the marks of the last frame known to be finished. Returns how many there are.
GPU_API uint32_t gpu_times(float* out, size_t room);
