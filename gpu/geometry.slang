// The geometry pass: culling, the depth pyramid and the G-buffer. A translation of shaders/geometry.blood, line for line where
// possible, so that the two can be compared; change both or neither. The structs mirror those of shaders/common.blood.
#include <NoGraphicsAPI/shader.slang>

struct Instance
{
    float4 row0, row1, row2;    // object to world, by rows
    float4 prev0, prev1, prev2; // last frame's
    uint mesh, material, bucket, flags;
};
static const uint INSTANCE_ALIVE = 1;
static const uint INSTANCE_BLEND = 4;

struct MeshLod { uint first, count; int base; float error; };
struct Mesh { float4 sphere; uint4 info; MeshLod lods[5]; };

struct Material
{
    float4 base;     // rgb, alpha
    float4 emissive; // rgb radiance, alpha cutoff
    float4 surface;  // metallic, roughness, normal scale, occlusion strength
    float4 extra;    // extension strength, model, uv scale x, uv scale y
    uint4 maps;      // base color, metallic-roughness, normal, emissive
    uint4 maps2;     // occlusion
};

// Blood writes matrices column by column and Slang reads them row by row, hence mul(vector, matrix) everywhere.

// ---------------------------------------------------------------------------------------------
// Culling and level of detail

struct CullRoot
{
    float4x4 view;
    float4 planes[6];
    float4 camera;  // position, near
    float4 screen;  // 1 / render size, horizontal and vertical scale of the projection
    float4 hiz_size; // width, height, levels, LOD error scale
    Instance* instances;
    Mesh* meshes;
    uint* commands;
    uint* visible;
    uint* seen;
    uint count;
    uint first_command;
    uint late;
    uint hiz;
    uint2 unused;
};
GPU_ROOT(CullRoot, cull);

// Screen-space box of a sphere (Mara and McGuire 2013); false if it crosses the near plane.
bool project_sphere(float3 c, float r, float near, out float4 box)
{
    box = 0.0;
    c.z = -c.z;
    if (c.z < r + near) return false;
    float3 cr = c * r;
    float czr2 = c.z * c.z - r * r;
    float vx = sqrt(c.x * c.x + czr2);
    float vy = sqrt(c.y * c.y + czr2);
    box = float4((vx * c.x - cr.z) / (vx * c.z + cr.x), (vy * c.y - cr.z) / (vy * c.z + cr.y),
                 (vx * c.x + cr.z) / (vx * c.z - cr.x), (vy * c.y + cr.z) / (vy * c.z - cr.y));
    box *= cull.screen.zwzw;
    box = box * 0.5 + 0.5;
    return true;
}

bool occluded(float3 center, float radius)
{
    float3 v = mul(float4(center, 1.0), cull.view).xyz;
    float4 box;
    if (cull.hiz_size.z < 0.5 || !project_sphere(v, radius, cull.camera.w, box)) return false;
    // One pixel of slack covers the TAA jitter.
    box = clamp(box + float4(-cull.screen.xy, cull.screen.xy), 0.0, 1.0);
    float2 size = (box.zw - box.xy) * cull.hiz_size.xy;
    int level = int(clamp(ceil(log2(max(max(size.x, size.y), 1.0))), 0.0, cull.hiz_size.z - 1.0));
    Texture2D<float> hiz = gpu_texture<Texture2D<float>>(cull.hiz);
    int2 dim = max(int2(cull.hiz_size.xy) >> level, 1);
    int2 lo = clamp(int2(box.xy * float2(dim)), 0, dim - 1);
    int2 hi = clamp(int2(box.zw * float2(dim)), 0, dim - 1);
    float far = min(min(hiz.Load(int3(lo, level)), hiz.Load(int3(hi, level))),
                    min(hiz.Load(int3(lo.x, hi.y, level)), hiz.Load(int3(hi.x, lo.y, level))));
    return cull.camera.w / (-v.z - radius) < far;
}

[shader("compute")]
[numthreads(64, 1, 1)]
void cullMain(uint3 at : SV_DispatchThreadID)
{
    uint id = at.x;
    if (id >= cull.count) return;
    bool late = cull.late != 0;
    Instance it = cull.instances[id];
    if ((it.flags & INSTANCE_ALIVE) == 0) { if (late) cull.seen[id] = 0; return; }
    bool blend = (it.flags & INSTANCE_BLEND) != 0;
    if (!late && (blend || cull.seen[id] == 0)) return;

    Mesh* m = cull.meshes + it.mesh;
    float4 sphere = m->sphere;
    float4 s = float4(sphere.xyz, 1.0);
    float3 center = float3(dot(it.row0, s), dot(it.row1, s), dot(it.row2, s));
    float3 cx = float3(it.row0.x, it.row1.x, it.row2.x), cy = float3(it.row0.y, it.row1.y, it.row2.y), cz = float3(it.row0.z, it.row1.z, it.row2.z);
    float scale = sqrt(max(max(dot(cx, cx), dot(cy, cy)), dot(cz, cz)));
    float radius = sphere.w * scale;
    bool inside = true;
    for (int i = 0; i < 6; i++) inside = inside && dot(cull.planes[i].xyz, center) + cull.planes[i].w >= -radius;
    if (inside && late) inside = !occluded(center, radius);
    if (late)
    {
        bool was = cull.seen[id] != 0;
        cull.seen[id] = inside ? 1 : 0;
        // Drawn already in the early pass, unless it is blended (which only draws late).
        if (was && !blend) return;
    }
    if (!inside) return;

    // The coarsest level whose deviation projects below the threshold.
    float per_unit = cull.hiz_size.w / max(length(center - cull.camera.xyz) - radius, cull.camera.w);
    uint lod = 0;
    uint levels = m->info.x;
    for (uint i = 1; i < levels; i++) if (m->lods[i].error * scale * per_unit < 1.0) lod = i;
    uint slot = (cull.first_command + it.bucket + lod) * 5;
    uint n;
    InterlockedAdd(cull.commands[slot + 1], 1, n);
    cull.visible[cull.commands[slot + 4] + n] = id;
}

// ---------------------------------------------------------------------------------------------
// Depth pyramid: each texel keeps the farthest (smallest reversed) depth below it

struct PyramidRoot { int2 from; int2 to; uint source; int level; uint target; uint unused; };
GPU_ROOT(PyramidRoot, pyramid);

[shader("compute")]
[numthreads(8, 8, 1)]
void pyramidMain(uint3 id : SV_DispatchThreadID)
{
    int2 at = int2(id.xy);
    if (any(at >= pyramid.to)) return;
    Texture2D<float> source = gpu_texture<Texture2D<float>>(pyramid.source);
    int2 lo = at * pyramid.from / pyramid.to;
    int2 hi = min(((at + 1) * pyramid.from + pyramid.to - 1) / pyramid.to, pyramid.from) - 1;
    float d = 1.0;
    for (int y = lo.y; y <= hi.y; y++)
        for (int x = lo.x; x <= hi.x; x++) d = min(d, source.Load(int3(x, y, pyramid.level)));
    gpu_texture<RWTexture2D<float>>(pyramid.target)[at] = d;
}

// ---------------------------------------------------------------------------------------------
// G-buffer

struct Shading { uint normal, tangent; float2 uv; };

struct DrawRoot
{
    float4x4 view_proj;        // jittered
    float4x4 view_proj_nj;     // this frame, unjittered
    float4x4 prev_view_proj;   // previous frame, unjittered
    float3* positions;
    Shading* shading;
    Instance* instances;
    Material* materials;
    uint* visible;
    float mip_bias;
    uint sampler;
    uint4 color_maps;          // texture arrays of 256, 512, 1024 and 2048 texels
    uint4 data_maps;
};
GPU_ROOT(DrawRoot, draw);

struct Varying
{
    float4 position : SV_Position;
    float3 normal : NORMAL;
    float4 tangent : TANGENT;
    float2 uv : TEXCOORD0;
    float4 now : TEXCOORD1;
    float4 before : TEXCOORD2;
    nointerpolation uint material : MATERIAL;
};

// GL_INT_2_10_10_10_REV, normalized.
float4 unpack_direction(uint p)
{
    int4 v = int4(int(p << 22) >> 22, int(p << 12) >> 22, int(p << 2) >> 22, int(p) >> 30);
    return max(float4(v) / float4(511.0, 511.0, 511.0, 1.0), -1.0);
}

[shader("vertex")]
Varying vertexMain(uint vertex : SV_VulkanVertexID, uint slot : SV_VulkanInstanceID)
{
    Instance it = draw.instances[draw.visible[slot]];
    Shading a = draw.shading[vertex];
    float4 p = float4(draw.positions[vertex], 1.0);
    float4 n = unpack_direction(a.normal), t = unpack_direction(a.tangent);
    float4 world = float4(dot(it.row0, p), dot(it.row1, p), dot(it.row2, p), 1.0);
    float4 before = float4(dot(it.prev0, p), dot(it.prev1, p), dot(it.prev2, p), 1.0);
    // Cofactor matrix: correct normals under non-uniform scale without an inverse.
    float3 r0 = it.row0.xyz, r1 = it.row1.xyz, r2 = it.row2.xyz;
    float handed = sign(dot(r0, cross(r1, r2)));
    Varying v;
    v.uv = a.uv;
    v.normal = float3(dot(cross(r1, r2), n.xyz), dot(cross(r2, r0), n.xyz), dot(cross(r0, r1), n.xyz)) * handed;
    v.tangent = float4(dot(r0, t.xyz), dot(r1, t.xyz), dot(r2, t.xyz), t.w * handed);
    // Mirrored transforms flip the winding; the fragment stage undoes that.
    v.material = it.material | (handed < 0.0 ? 0x80000000u : 0u);
    v.now = mul(world, draw.view_proj_nj);
    v.before = mul(before, draw.prev_view_proj);
    v.position = mul(world, draw.view_proj);
    return v;
}

float4 fetch(uint4 maps, uint map, float2 uv, float2 dx, float2 dy, float4 none)
{
    if (map == 0) return none;
    uint array = gpu_nonuniform_index(maps[(map >> 16) - 1]);
    return gpu_texture<Texture2DArray<float4>>(array).SampleGrad(gpu_sampler(draw.sampler), float3(uv, float(map & 0xFFFF)), dx, dy);
}

float2 oct_wrap(float2 v) { return (1.0 - abs(v.yx)) * select(v >= 0.0, float2(1.0), float2(-1.0)); }
float2 oct_encode(float3 n)
{
    n /= abs(n.x) + abs(n.y) + abs(n.z);
    float2 p = n.z >= 0.0 ? n.xy : oct_wrap(n.xy);
    return p * 0.5 + 0.5;
}

struct GBuffer
{
    float4 albedo : SV_Target0;
    float2 normal : SV_Target1;
    float4 material : SV_Target2;
    float3 emissive : SV_Target3;
    float2 velocity : SV_Target4;
};

// Derivatives are the fine ones, which is what dFdx turns out to be in NVIDIA's OpenGL.
GBuffer surface(Varying v, bool front, bool masked)
{
    // Saying how it is aligned makes the whole pass about 4% faster on NVIDIA; a plain pointer promises only 4 bytes.
    Material m = loadAligned<16>(draw.materials + (v.material & 0x7FFFFFFF));
    float2 uv = v.uv * m.extra.zw;
    float2 dx = ddx_fine(uv) * draw.mip_bias, dy = ddy_fine(uv) * draw.mip_bias; // TAA-aware mip bias
    float4 base = fetch(draw.color_maps, m.maps.x, uv, dx, dy, 1.0) * m.base;
    float4 mr = fetch(draw.data_maps, m.maps.y, uv, dx, dy, 1.0);
    float3 tn = fetch(draw.data_maps, m.maps.z, uv, dx, dy, float4(0.5, 0.5, 1.0, 1.0)).xyz * 2.0 - 1.0;
    float rough = clamp(mr.g * m.surface.y, 0.03, 1.0);
    if (v.material >= 0x80000000u) front = !front;
    float3 n = normalize(v.normal) * (front ? 1.0 : -1.0);
    if (m.maps.z != 0)
    {
        float3 t = normalize(v.tangent.xyz - n * dot(n, v.tangent.xyz));
        float3 b = cross(n, t) * v.tangent.w;
        tn.xy *= m.surface.z;
        tn.z = sqrt(max(1e-3, 1.0 - dot(tn.xy, tn.xy)));
        n = normalize(t * tn.x + b * tn.y + n * tn.z);
    }
    // Geometric specular antialiasing (Tokuyoshi and Kaplanyan).
    float3 nx = ddx_fine(n), ny = ddy_fine(n);
    float variance = 0.25 * (dot(nx, nx) + dot(ny, ny));
    float a2 = rough * rough;
    float occlusion = fetch(draw.data_maps, m.maps2.x, uv, dx, dy, 1.0).r;
    float3 glow = fetch(draw.color_maps, m.maps.w, uv, dx, dy, 1.0).rgb;
    if (masked && base.a < m.emissive.a) discard;
    GBuffer o;
    o.albedo = float4(base.rgb, lerp(1.0, occlusion, m.surface.w));
    o.normal = oct_encode(n);
    o.material = float4(sqrt(sqrt(saturate(a2 * a2 + min(2.0 * variance, 0.18)))), saturate(mr.b * m.surface.x), m.extra.x, m.extra.y / 4.0);
    o.emissive = m.emissive.rgb * glow;
    o.velocity = (v.now.xy / v.now.w - v.before.xy / v.before.w) * 0.5;
    return o;
}

[shader("fragment")]
GBuffer solidMain(Varying v, bool front : SV_IsFrontFace) { return surface(v, front, false); }

// Drawn from both sides, where gpu_raster turns SV_IsFrontFace around.
[shader("fragment")]
GBuffer maskedMain(Varying v, bool front : SV_IsFrontFace) { return surface(v, !front, true); }
