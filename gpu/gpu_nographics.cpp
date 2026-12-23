// gpu.h on top of NoGraphicsAPI (Vulkan 1.4 with descriptor heaps, or descriptor buffers where those are missing).
#define GPU_BUILD
#include "gpu.h"
#include <NoGraphicsAPI/NoGraphicsAPI.hpp>
#include <string.h>
#include <vector>

namespace
{

using namespace gpu;

constexpr uint32_t frames = 2;
constexpr uint32_t max_marks = 32;
constexpr uint32_t max_views = 4096;

struct Image
{
    TextureHeap heap;
    Texture* texture;
    RenderView* target;
    uint32_t read;
    std::vector<uint32_t> write;
    bool depth;
    bool fresh; // Not initialized by any commands yet.
};

struct Frame
{
    CommandPool* pool;
    uint64_t stamps[max_marks];
    uint32_t marks;
};

struct State
{
    Device* device;
    std::vector<GpuHeap> heaps;
    std::vector<Image> images;
    std::vector<PSO*> pipelines;
    TextureDescriptorHeap* views;
    SamplerDescriptorHeap* samplers;
    std::vector<uint32_t> free_views;
    uint32_t view_count;
    TimelineSemaphore* timeline;
    uint64_t submitted;
    Frame frame[frames];
    CommandBuffer* commands;
    float times[max_marks];
    uint32_t time_count;
};

State s{};
char error_text[1024];

void set_error(const char* text)
{
    // The first complaint names the cause.
    if (!error_text[0]) strncpy_s(error_text, text, _TRUNCATE);
}
void on_error(const char* message, bool) noexcept { set_error(message); }

uint64_t copy_text(const char* text, uint8_t* out, size_t room)
{
    const size_t n = strlen(text) < room ? strlen(text) : room;
    memcpy(out, text, n);
    return n;
}

const GpuHeap* heap_at(uint64_t address, uint64_t bytes)
{
    for (const GpuHeap& h : s.heaps)
    {
        const uint64_t base = uint64_t(h.range.gpu);
        if (address >= base && address - base <= h.range.size && bytes <= h.range.size - (address - base)) return &h;
    }
    return nullptr;
}

GpuRange range(uint64_t address, uint64_t bytes) { return {.gpu = reinterpret_cast<void*>(address), .size = bytes}; }
const void* pointer(uint64_t address) { return reinterpret_cast<const void*>(address); }
Image& image(uint64_t texture) { return s.images[texture - 1]; }

uint32_t take_view()
{
    if (!s.free_views.empty())
    {
        const uint32_t v = s.free_views.back();
        s.free_views.pop_back();
        return v;
    }
    if (s.view_count == max_views) { set_error("too many texture views"); return 0; }
    return s.view_count++;
}

constexpr Format formats[] = {Format::rgba8_unorm, Format::rgba8_srgb, Format::rg16_unorm, Format::rg16_float,
                              Format::rg11b10_float, Format::r32_float, Format::d32_float};

struct Scope { Stage stage; Access access; };

Scope scope(uint32_t work, bool writes)
{
    Scope o{Stage::none, Access::none};
    const auto add = [&](uint32_t bit, Stage stage, Access access)
    {
        if (work & bit) { o.stage = o.stage | stage; o.access = o.access | access; }
    };
    if (writes)
    {
        add(GPU_COPY, Stage::transfer, Access::transfer_write);
        add(GPU_COMPUTE, Stage::compute, Access::shader_write);
        add(GPU_TARGETS, Stage::color_output | Stage::depth_stencil_tests, Access::color_write | Access::depth_stencil_write);
        // Only reads happen there; naming the stage still makes later writes wait for them.
        add(GPU_ARGUMENTS, Stage::indirect, Access::none);
        add(GPU_DRAWING, Stage::vertex | Stage::fragment, Access::none);
        return o;
    }
    add(GPU_COPY, Stage::transfer, Access::transfer_read | Access::transfer_write);
    add(GPU_COMPUTE, Stage::compute, Access::shader_read | Access::shader_write);
    add(GPU_ARGUMENTS, Stage::indirect, Access::indirect_read);
    add(GPU_DRAWING, Stage::vertex | Stage::fragment | Stage::index_input, Access::shader_read | Access::index_read);
    add(GPU_TARGETS, Stage::color_output | Stage::depth_stencil_tests,
        Access::color_read | Access::color_write | Access::depth_stencil_read | Access::depth_stencil_write);
    add(GPU_CPU, Stage::host, Access::host_read);
    return o;
}

// The frame in `slot` is done: turn its marks into times.
void collect(uint32_t slot)
{
    Frame& f = s.frame[slot];
    if (f.marks < 2) return;
    read_timestamps(f.pool);
    const float ms = get_device_caps(s.device).timestamp_period_ns * 1e-6f;
    s.time_count = f.marks - 1;
    for (uint32_t i = 0; i + 1 < f.marks; ++i) s.times[i] = float(f.stamps[i + 1] - f.stamps[i]) * ms;
    f.marks = 0;
}

ShaderStage stage(const uint8_t* code, size_t bytes, const char* entry) { return {.code = {code, bytes}, .entry_point = entry}; }

uint64_t keep(PSO* pso)
{
    if (!pso) return 0;
    s.pipelines.push_back(pso);
    return s.pipelines.size();
}

} // namespace

int32_t gpu_open(void)
{
    if (s.device) { set_error("a device is already open"); return 0; }
    error_text[0] = 0;
    set_error_callback(on_error);
    const DeviceInit init = create_device({.timestamp_query_count = max_marks, .allow_descriptor_buffer_fallback = true});
    s.device = init.device;
    if (!s.device)
    {
        set_error(init.error == Error::unsupported ? "no GPU with the required Vulkan extensions" : "the driver refused to open a device");
        return 0;
    }
    s.view_count = 1; // 0 means none.
    s.views = create_texture_descriptor_heap(s.device, max_views);
    s.samplers = create_sampler_descriptor_heap(s.device, 4);
    s.timeline = create_timeline_semaphore(s.device);
    bool good = s.views && s.samplers && s.timeline && get_device_caps(s.device).root_alignment <= GPU_ALIGN;
    for (Frame& f : s.frame) good = (f.pool = create_command_pool(s.device)) != nullptr && good;
    if (good) return 1;
    set_error("the device lacks memory or needs a wider alignment");
    gpu_close();
    return 0;
}

void gpu_close(void)
{
    if (!s.device) return;
    wait_idle(s.device);
    for (PSO* p : s.pipelines) destroy_pso(p);
    for (size_t i = 1; i <= s.images.size(); ++i) gpu_texture_free(i);
    for (const GpuHeap& h : s.heaps) destroy_gpu_heap(h);
    for (Frame& f : s.frame) if (f.pool) destroy_command_pool(f.pool);
    if (s.timeline) destroy_timeline_semaphore(s.timeline);
    if (s.views) destroy_texture_descriptor_heap(s.views);
    if (s.samplers) destroy_sampler_descriptor_heap(s.samplers);
    destroy_device(s.device);
    s = {};
}

uint64_t gpu_error(uint8_t* out, size_t room)
{
    const uint64_t n = copy_text(error_text, out, room);
    error_text[0] = 0;
    return n;
}

uint64_t gpu_name(uint8_t* out, size_t room) { return s.device ? copy_text(get_device_caps(s.device).device_name, out, room) : 0; }

uint64_t gpu_alloc(uint64_t bytes, uint32_t kind)
{
    if (!s.device || kind > GPU_READBACK) return 0;
    const MemoryType types[] = {MemoryType::cpu_visible, MemoryType::gpu_only, MemoryType::readback};
    // The base is only promised to be aligned for roots, so round up and let every address be a multiple of GPU_ALIGN.
    const GpuHeap heap = create_gpu_heap(s.device, (bytes + GPU_ALIGN - 1) / GPU_ALIGN * GPU_ALIGN, types[kind]);
    if (!heap.owner) { set_error("out of GPU memory"); return 0; }
    if (uint64_t(heap.range.gpu) % GPU_ALIGN != 0) { destroy_gpu_heap(heap); set_error("GPU memory is not aligned to 256 bytes"); return 0; }
    s.heaps.push_back(heap);
    return uint64_t(heap.range.gpu);
}

void gpu_free(uint64_t address)
{
    for (size_t i = 0; i < s.heaps.size(); ++i)
    {
        if (uint64_t(s.heaps[i].range.gpu) != address) continue;
        destroy_gpu_heap(s.heaps[i]);
        s.heaps.erase(s.heaps.begin() + ptrdiff_t(i));
        return;
    }
}

int32_t gpu_write(uint64_t address, const uint32_t* words, size_t count)
{
    const GpuHeap* h = heap_at(address, count * 4);
    if (!h || !h->range.cpu) { set_error("gpu_write outside of memory the CPU can reach"); return 0; }
    memcpy(h->range.cpu + (address - uint64_t(h->range.gpu)), words, count * 4);
    return 1;
}

int32_t gpu_read(uint64_t address, uint32_t* words, size_t count)
{
    const GpuHeap* h = heap_at(address, count * 4);
    if (!h || !h->range.cpu) { set_error("gpu_read outside of memory the CPU can reach"); return 0; }
    memcpy(words, h->range.cpu + (address - uint64_t(h->range.gpu)), count * 4);
    return 1;
}

uint64_t gpu_texture(uint32_t format, uint32_t width, uint32_t height, uint32_t layers, uint32_t levels, uint32_t use)
{
    if (!s.device || format > GPU_DEPTH32F) return 0;
    const bool depth = format == GPU_DEPTH32F;
    TextureUsage usage = TextureUsage::transfer_source | TextureUsage::transfer_destination;
    if (use & GPU_SAMPLED) usage = usage | TextureUsage::sampled;
    if (use & GPU_STORAGE) usage = usage | TextureUsage::storage;
    if (use & GPU_TARGET) usage = usage | (depth ? TextureUsage::depth_stencil_attachment : TextureUsage::color_attachment);
    const TextureDesc desc{
        .type = layers ? TextureType::two_d_array : TextureType::two_d,
        .extent = {width, height, 1},
        .mip_levels = levels,
        .layer_count = layers ? layers : 1,
        .format = formats[format],
        .usage = usage,
    };
    Image i{};
    i.depth = depth;
    i.fresh = true;
    i.heap = create_texture_heap(s.device, get_texture_size_align(s.device, desc).size);
    if (i.heap.owner) i.texture = create_texture(s.device, desc, i.heap, 0);
    if (i.texture && (use & GPU_TARGET)) i.target = create_render_view(i.texture);
    if (!i.texture || ((use & GPU_TARGET) && !i.target)) { set_error("cannot create a texture"); return 0; }
    if (use & GPU_SAMPLED)
    {
        i.read = take_view();
        write_texture_descriptor(s.views, i.read, i.texture, TextureDescriptorType::sampled);
    }
    if (use & GPU_STORAGE)
        for (uint32_t level = 0; level < levels; ++level)
        {
            const uint32_t v = take_view();
            write_texture_descriptor(s.views, v, i.texture, TextureDescriptorType::storage, {.base_mip = level, .mip_count = 1});
            i.write.push_back(v);
        }
    s.images.push_back(i);
    return s.images.size();
}

void gpu_texture_free(uint64_t texture)
{
    Image& i = image(texture);
    if (!i.texture) return;
    if (i.target) destroy_render_view(i.target);
    destroy_texture(i.texture);
    destroy_texture_heap(i.heap);
    if (i.read) s.free_views.push_back(i.read);
    s.free_views.insert(s.free_views.end(), i.write.begin(), i.write.end());
    i = {};
}

uint32_t gpu_view_read(uint64_t texture) { return image(texture).read; }
uint32_t gpu_view_write(uint64_t texture, uint32_t level) { return image(texture).write[level]; }

uint32_t gpu_sampler(int32_t anisotropic)
{
    // The library has one anisotropy, 4.
    const uint32_t v = anisotropic ? 1 : 2;
    write_sampler_descriptor(s.samplers, v, {.anisotropic = anisotropic != 0});
    return v;
}

uint64_t gpu_compute(const uint8_t* code, size_t bytes, const char* entry)
{
    return keep(create_compute_pso(s.device, stage(code, bytes, entry)));
}

uint64_t gpu_raster(const uint8_t* vertex, size_t vertex_bytes, const char* vertex_entry, const uint8_t* fragment, size_t fragment_bytes,
                    const char* fragment_entry, const uint32_t* targets, size_t target_count, int32_t both_sides)
{
    std::vector<ColorTargetDesc> colors;
    for (size_t i = 0; i < target_count; ++i) colors.push_back({.format = formats[targets[i]]});
    return keep(create_graphics_pso(s.device, {
        .vertex = stage(vertex, vertex_bytes, vertex_entry),
        .fragment = stage(fragment, fragment_bytes, fragment_entry),
        .color_targets = {colors.data(), colors.size()},
        .depth_format = Format::d32_float,
        // Vulkan measures the winding with y down, so what OpenGL calls counter-clockwise is clockwise here.
        .rasterization = {.cull = both_sides ? CullMode::none : CullMode::counter_clockwise},
    }));
}

uint32_t gpu_begin(void)
{
    const uint32_t slot = uint32_t(s.submitted % frames);
    if (s.submitted >= frames) wait_timeline({.semaphore = s.timeline, .value = s.submitted - frames + 1});
    collect(slot);
    reset_command_pool(s.frame[slot].pool);
    s.commands = begin_commands(s.frame[slot].pool);
    set_texture_descriptor_heap(s.commands, s.views);
    set_sampler_descriptor_heap(s.commands, s.samplers);
    for (Image& i : s.images)
    {
        if (i.texture && i.fresh) initialize_texture(s.commands, i.texture);
        i.fresh = false;
    }
    return slot;
}

void gpu_copy(uint64_t from, uint64_t to, uint64_t bytes) { copy_memory(s.commands, range(from, bytes), range(to, bytes)); }

void gpu_copy_to_texture(uint64_t from, uint64_t texture, uint32_t level, uint64_t bytes)
{
    copy_memory_to_texture(s.commands, range(from, bytes), image(texture).texture, {.mip_level = level});
}

void gpu_copy_from_texture(uint64_t texture, uint64_t to, uint64_t bytes)
{
    copy_texture_to_memory(s.commands, image(texture).texture, range(to, bytes));
}

void gpu_barrier(uint32_t before, uint32_t after)
{
    const Scope a = scope(before, true), b = scope(after, false);
    barrier(s.commands, a.stage, a.access, b.stage, b.access);
}

void gpu_dispatch(uint64_t pipeline, uint64_t root, uint32_t x, uint32_t y, uint32_t z)
{
    bind_pso(s.commands, s.pipelines[pipeline - 1]);
    dispatch(s.commands, pointer(root), {.x = x, .y = y, .z = z});
}

void gpu_pass(const uint64_t* targets, size_t target_count, uint64_t depth, int32_t clear)
{
    const LoadOp load = clear ? LoadOp::clear : LoadOp::load;
    ColorAttachment colors[8];
    for (size_t i = 0; i < target_count && i < 8; ++i) colors[i] = {.render_view = image(targets[i]).target, .load = load, .clear = {0, 0, 0, 0}};
    begin_render_pass(s.commands, {
        .colors = {colors, target_count},
        .depth = {.render_view = image(depth).target, .load = load, .clear = 0.0f},
    });
    set_depth_stencil(s.commands, {.depth_test = true, .depth_write = true, .depth_compare = CompareOp::greater});
}

void gpu_draw(uint64_t pipeline, uint64_t root, uint64_t indices, uint64_t index_bytes, uint64_t arguments, uint32_t count)
{
    bind_pso(s.commands, s.pipelines[pipeline - 1]);
    draw_indexed_indirect(s.commands, pointer(root), range(indices, index_bytes), IndexType::uint32, range(arguments, uint64_t(count) * 20), count, 20);
}

void gpu_pass_end(void) { end_render_pass(s.commands); }

void gpu_mark(void)
{
    Frame& f = s.frame[s.submitted % frames];
    if (f.marks < max_marks) write_timestamp(s.commands, &f.stamps[f.marks++]);
}

void gpu_end(void)
{
    end_commands(s.commands);
    CommandBuffer* const list[] = {s.commands};
    submit(s.device, {.commands = {list, 1}, .completion = {.semaphore = s.timeline, .value = ++s.submitted}});
}

void gpu_wait(void)
{
    if (!s.submitted) return;
    wait_timeline({.semaphore = s.timeline, .value = s.submitted});
    // The older of the two first, so that the times end up being those of the last frame.
    collect(uint32_t(s.submitted % frames));
    collect(uint32_t((s.submitted - 1) % frames));
}

uint32_t gpu_times(float* out, size_t room)
{
    const uint32_t n = s.time_count < room ? s.time_count : uint32_t(room);
    memcpy(out, s.times, n * sizeof(float));
    return n;
}
