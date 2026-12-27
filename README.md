# Crimson

A GPU-driven real-time renderer written in [Blood](https://blood-lang.org), built to sit under a
game engine. It talks to OpenGL 4.6 directly through Blood's FFI: no C code and no engine
dependencies. The only package it uses is Blood's own `image`, for PNG and JPEG.

![Temple at dusk](renders/dusk.png)

| | |
|---|---|
| ![Temple](renders/temple.png) | ![Night](renders/night.png) |
| ![Altar](renders/altar.png) | ![Materials](renders/materials.png) |
| ![Sparks](renders/sparks.png) | ![Crowd](renders/crowd.png) |

## Install

Add the package to a Blood project with:

```sh
blood pkg add github:Yabuk/crimson@v0.2.1 --caps .Fs --allow-ffi
```

Or add it directly in `package.blood`:

```blood
Dep { name: "crimson", source: .Git { url: "https://github.com/Yabuk/crimson.git", tag: "v0.2.1" }, caps: [.Fs], allow_ffi: true }
```

`blood pkg lock` pins the dependency. A program that uses the renderer provides the drivers in its
own `main`: `provide { crimson.Gl, crimson.Desk } { ... }`.

## Versions

The package is in `0.x`: a minor version may break the interface and says what changed in the
changelog. A patch release only mends.

## Try it

You need Blood 0.0.23, Clang, and Linux with EGL, X11 and an OpenGL 4.6 driver. Windows works too, see [below](#windows). From this folder:

```sh
blood run crimson.demo.main --release -- --window
```

WASD and mouse drag to fly, Q/E down and up, Shift to go faster, T/G to move the sun, F1 for GPU timings.
Without a window, the last frame goes to a PNG:

```sh
blood run crimson.demo.main --release -- --scene temple --hour 18.05 --size 1920x1080 --out dusk.png
```

`--scene yule` is the temple decorated for Christmas, `--scene gltf --model file.glb` shows your own model, `--bench` prints the time of every pass, and `--help` lists
the rest.

The reveal trailer is also made here: `--reel N` writes shot N (1 to 13) as raw RGBA frames and `--score` its music. For example:

```bash
blood run crimson.demo.main --release -- --reel 4 --size 1920x1080 | ffmpeg -f rawvideo -pix_fmt rgba -s 1920x1080 -r 30 -i - shot4.mp4
blood run crimson.demo.main --release -- --score --out score.wav
```

The film about version 0.2 is in nine gags: `--reel-02 N` writes gag N (1 to 9) as raw RGBA frames, or with `--at 1.5,4` the moments so many
seconds into it as PNGs, and `--reel-02 1 --score` writes its effects. Its music is notation, [`demo/patch-notes.alda`](demo/patch-notes.alda),
rendered by [Bandage](https://github.com/Yabuk/bandage) from a checkout of that project:

```bash
blood run crimson.demo.main --release -- --reel-02 4 --size 1920x1080 | ffmpeg -f rawvideo -pix_fmt rgba -s 1920x1080 -r 30 -i - gag4.mp4
blood run crimson.demo.main --release -- --reel-02 1 --score --out effects.wav
# the next one from Bandage's checkout
blood run bandage.main --release -- wav CRIMSON/demo/patch-notes.alda CRIMSON/music.wav --mix CRIMSON/demo/patch-notes.mix.json
ffmpeg -i film.mp4 -i music.wav -i effects.wav -filter_complex "[1:a][2:a]amix=inputs=2:normalize=0,alimiter=limit=0.89:level=disabled[a]" \
  -map 0:v -map "[a]" -c:v copy -c:a aac sound.mp4
```

`CRIMSON` is where this repository is, and `film.mp4` the nine gags joined in order.

## Speed

RTX 4060 Laptop, WSL2 (OpenGL over Direct3D 12), 1920x1080, everything on. Wall time per frame,
measured with `--bench --frames 400`:

| Scene | Drawn | Frame |
|---|---|---|
| Temple, inside | 452 of 2,860 entities, 451 k triangles, 7 lights | 7.8 ms |
| Temple, inside, `--scale 0.6` | same view, upsampled | 5.9 ms |
| Temple, outside | 671 of 2,860 entities, 573 k triangles, 7 lights | 7.1 ms |
| Sparks, `--count 1000000` | 1,000,000 particles bouncing off the scene | 7.1 ms |
| Crowd | 77,571 of 100,001 entities, 11.5 M triangles, 400 lights | 8.9 ms |

`--scene grid` is meant for comparing with other renderers: spheres of 4,096 triangles in a square grid, one sun, 8
lights, camera at (0, 14, 42) looking at (0, 0, -30). "Basic" turns off occlusion, bounced light, reflections, fog,
contact shadows and temporal antialiasing (`--off ao,bounce,ssr,taa,fog,contact`).

| Spheres | Triangles drawn | Everything on | Basic |
|---|---|---|---|
| 1,000 | 0.6 M | 3.6 ms | 3.5 ms |
| 10,000 | 1.8 M | 4.3 ms | 3.6 ms |
| 50,000 | 5.7 M | 5.9 ms | 4.5 ms |
| 200,000 | 20.4 M | 9.3 ms | 7.9 ms |

## Next to other Blood renderers

As of 23 December 2026, these are the other 3D renderers found through GitHub search and the three `awesome-blood`
lists. The table comes from reading their source; they were not run side by side. Several browser games also use
Blood, but draw with JavaScript and WebGPU or WebGL.

| | Crimson | [Bloody](https://github.com/devteapot/bloody) `bc60e63`, PBR path | [Vein](https://github.com/michaelignat/vein) `a4a0c39` | [Clot](https://github.com/TeodorVecerdi/claude-clot-engine) `fdbf07f` |
|---|---|---|---|---|
| Draws on | GPU, all Blood and GLSL | GPU, through wgpu-native; meshes and textures uploaded again every frame | CPU preview from Blood; the GPU backend, in C and Objective-C, is not called from Blood yet | CPU, spheres and boxes |
| Culling | GPU: frustum and occlusion | none | per meshlet, with occlusion (GPU backend) | n/a |
| Level of detail | per object | none | per meshlet, plus distant voxels | n/a |
| Local lights | clustered, shadowed | 8, no shadows | none | up to 4, no shadows |
| Sun shadows | 4 cascades, soft | one 1024 map over 20 m | screen-space contact only | one map |
| Material maps | color, normal, roughness, metal, emissive, occlusion | color | none, vertex data | none |
| Ambient occlusion, bounced light, reflections, fog | all four | none | height fog | contact shade, floor reflections |
| Temporal antialiasing and upsampling | yes | no | no | no |
| Particles | GPU | CPU, separate module | none | none |
| Runs on | Linux, WSL2, Windows | Vulkan, Metal, WebAssembly | Vulkan, Metal; headless only | browser |

Crimson has the most complete picture of the four. The others lead elsewhere: Vein's meshlets and voxels suit extreme
geometric density better, Bloody is a whole engine with an editor, physics and audio, and both reach more platforms.

## Using it

```blood
namespace mygame

fn game() needs { crimson.Gpu, std.sys.Fs, std.sys.Clock } fails { crimson.GpuError } {
    let device = crimson.Device.windowed("my game", 1280, 720, true, .Fastest, false)?
    let r = crimson.Renderer.new(crimson.Config { width: 1280, height: 720 })?
    r.environment.sun = crimson.vec3(0.4, 0.6, 0.3)

    let ball = r.add_mesh(crimson.sphere(0.5, 64))
    let gold = r.add_material(crimson.Material { color: crimson.vec3(1.0, 0.78, 0.34), metallic: 1.0, roughness: 0.25 })
    let hero = r.spawn(ball, gold, crimson.IDENTITY)
    let _ = r.add_light(crimson.Light { position: crimson.vec3(2.0, 2.0, 1.0), intensity: 30.0, shadows: true })

    let camera = crimson.Camera.look_at(crimson.vec3(0.0, 1.5, 5.0), crimson.ZERO3, 0.9)
    let events: Vec<crimson.InputEvent> = []
    let start = std.sys.Clock.now()
    while !events.contains(crimson.InputEvent.Close) {
        events.clear()
        device.poll(mut events)
        let t = ((std.sys.Clock.now() - start).to_f64() * 1.0e-9).to_f32()
        r.set_transform(hero, crimson.Mat4.translation(crimson.vec3(t.sin(), 0.0, 0.0)))
        r.render(camera, 1.0 / 60.0)
        r.present(1280, 720)
        device.present()
    }
    r.free()
    device.close()
}
```

`main` supplies the drivers: `provide { crimson.Gl, crimson.Desk } { game()? }`.
Blood only accepts that in the package's `entry`. For a complete `main`, see [demo/main.blood](demo/main.blood).

What an engine touches:

| Task | Calls |
|---|---|
| Start | `Device.windowed`, `Device.headless`, `Renderer.new`, `Renderer.resize` |
| Assets | `add_mesh`, `add_texture`, `add_material`, `update_material`, `remove_mesh`, `remove_texture` |
| Entities | `spawn`, `despawn`, `set_transform`, `teleport`, `set_material`, `set_casts_shadow` |
| Big scenes | `MeshData.ready` on any thread, then `add_ready_mesh`; `MeshData.ready_levels` for levels of detail of your own |
| Puppets | `add_puppet_mesh`, `spawn_puppet`, `move_puppet`, `puppet_jumped` |
| Lights | `add_light`, `set_light`, `remove_light` |
| glTF | `Asset.load`, `add_asset`, `spawn_actor`, `pose_actor`, `Clip.sample`, `Pose.blend` |
| Queries | `pick` (against bounding spheres), `bounds`, `mesh_bounds`, `stats`, `timer.passes` |
| Particles | `add_emitter`, `set_emitter`, `burst`, `remove_emitter` |
| Overlay | `Font.letters`, `overlay.write`, `overlay.text`, `rect`, `sprite`, `line`, `wire_box`, `wire_sphere`, `axes` |
| Look | the public fields of `r.settings` and `r.environment`, safe to change every frame |
| Output | `present`, `read_pixels`, `screenshot` |

Handles carry a generation, so using an entity or light after removing it does nothing. Call `cut()` when the camera
jumps, or the previous shot bleeds into the new one. Use `teleport` for the same reason on entities.

Conventions: right-handed, +Y up, meters, counter-clockwise front faces, reversed infinite depth.

## How a frame is drawn

1. Everything that changed is packed into one upload and scattered into place by a compute shader.
2. Skinning runs in compute, keeping last frame's positions for motion vectors.
3. A compute shader culls every instance against the frustum and a depth pyramid and picks its level of detail. What
   was visible last frame is drawn first; its depth then tests the rest. Each material class is one
   `glMultiDrawElementsIndirect`, so CPU cost does not grow with the number of objects.
4. The sun gets four stable shadow cascades with contact-hardening penumbrae. Local lights share a pool of shadow
   maps that are redrawn only when something near them moves, a few faces per frame.
5. Lights are sorted into 16x9x24 clusters, at most 127 lights each.
6. A physically based atmosphere fills the sky, the ambient light and the reflection map. It is recomputed only when
   the sun, the sky colors or the camera's altitude changes.
7. Screen-space passes add ambient occlusion with one bounce of diffuse light, reflections and volumetric fog.
8. Deferred shading (GGX with multiple scattering, clearcoat, foliage), then order-independent transparency
   and particles, which are born, moved, collided with the depth buffer and lit in compute.
9. Temporal antialiasing that also upsamples, optional depth of field and motion blur (`aperture`, `focus`, `shutter`), bloom, automatic exposure, tone mapping, overlay.

Meshes get up to five levels of detail when added, simplified with quadric error metrics.

## Puppets

A puppet is one mesh with up to 64 rigid bones and a palette of up to 64 materials of its own, so a thousand people of a few shapes are a
thousand entities and a few meshes. Every vertex also has a place on a thread. One number per puppet says how much of the thread has been pulled out,
and everything before it is cut off to a fraction of a stitch; a part can also appear only once its thread is gone. RTX 4060 Laptop, 1920x1080, a street in the sun:
300 puppets of about 60,000 vertices cost 3.3 ms, 1000 cost 8.7 ms. `direct.blood` does not draw them yet.

## Files

- `renderer.blood`, `passes.blood`: scene API and the frame itself
- `scene.blood`, `frame.blood`: materials, lights, camera, settings, environment
- `particles.blood`: GPU particle emitters
- `puppet.blood`: people of rigid parts that come undone along a thread
- `cloth.blood`: cages of particles around a body, moved by XPBD
- `letters.blood`: flat letters of any TrueType font for the overlay, as sharp as the screen
- `font.blood`: solid, bevelled letters from a TrueType font
- `mesh.blood`, `lod.blood`, `texture.blood`, `gltf.blood`, `actor.blood`: assets and animation
- `device.blood`, `window.blood`, `gl.blood`, `targets.blood`: context, input, bindings, render targets
- `speakers.blood`: samples to the speakers, through WASAPI; quiet on Linux. Mixing is up to the program
- `platform/`: the window, its input, the OpenGL context and the speakers in C, once for Linux and once for Windows
- `shaders/`: all GLSL
- `direct.blood`, `gpu/`: the geometry pass a second time, through a GPU interface of our own (see below)
- `demo/`: the scenes above, built from procedural textures and shapes
- `docs/`: the website

## Windows

Windows programs are built from WSL (or Linux) with the libraries of Visual Studio Build Tools. Put their folders into `LIB` and
`INCLUDE`, separated by semicolons, and add `--target x86_64-pc-windows-msvc`:

```sh
vc="$(ls -d "/mnt/c/Program Files"*"/Microsoft Visual Studio/2022/"*"/VC/Tools/MSVC/"* | tail -1)"
kits="/mnt/c/Program Files (x86)/Windows Kits/10"
sdk="$(ls "$kits/Lib" | tail -1)"
export LIB="$vc/lib/x64;$kits/Lib/$sdk/um/x64;$kits/Lib/$sdk/ucrt/x64"
export INCLUDE="$vc/include;$kits/Include/$sdk/ucrt;$kits/Include/$sdk/um;$kits/Include/$sdk/shared"
blood build crimson.demo.main --release --target x86_64-pc-windows-msvc -o crimson-demo.exe
```

- `platform/gl_names.inc` lists every function `gl.blood` declares. Add new ones to both.
- Laptops with two GPUs get the fast one. Sizes are in real pixels, whatever the scale of the screen.

## The geometry pass without OpenGL

An experiment, off unless a program asks for it: `Direct` in `direct.blood` draws the G-buffer of a scene through `gpu/gpu.h`, a small
interface of memory addresses, pipelines, barriers and indirect draws. OpenGL stays the default and the reference.

- `gpu/gpu_nographics.cpp` implements it with [NoGraphicsAPI](https://github.com/sebbbi/NoGraphicsAPI) (Vulkan 1.4, Windows). CMake
  downloads a pinned commit; nothing of it is in this repository.
- `gpu/geometry.slang` is `shaders/geometry.blood` in Slang. Change both or neither.
- `gpu/load.c` looks for `crimson_gpu.dll` at run time, so programs link and run without it. `gpu/build.sh FOLDER` builds it from WSL and
  needs the Vulkan SDK 1.4.357 or newer, CMake, Python and Visual Studio Build Tools on Windows.

RTX 4060 Laptop, 1920x1080, geometry pass only, plugged in, milliseconds, OpenGL / `gpu.h`:

| Anisotropy | Frame | Upload | Drawing | Depth pyramid |
|---|---|---|---|---|
| 8 / 4 | 1.15 / 0.91 | 0.23 / 0.005 | 0.68 / 0.66 | 0.09 / 0.11 |
| none | 0.94 / 0.79 | 0.21 / 0.005 | 0.68 / 0.75 | 0.09 / 0.075 |

Depth is equal to the last bit; without anisotropic filtering so are 99.9% of all pixels. The gain is in the upload, where OpenGL also
prepares shadow views and lights, so it does not carry over to a whole frame as it stands. Drawing itself is not faster. Both rows predate
a fix that made drawing about 4% faster. What was measured, how, and what the library lacks: `trials/geometry/README.md`.

`Direct` does not draw skinned meshes, and shares no memory with OpenGL.

## Limits

- Tested on one machine: under WSL2 with Mesa's Direct3D 12 driver and its CPU rasterizer, and on Windows with NVIDIA's own
  driver. AMD drivers and native Linux are untested.
- `libcrimson_native.so` in `link/` is a two-line linker script, needed because Blood manifests cannot name versioned
  libraries.
- Some OpenGL drivers cap a storage buffer at 128 MB, which by calculation allows roughly 450,000 entities.
- Textures are scaled up to the next of 256, 512, 1024 or 2048 pixels square (larger ones down to 2048), and are not
  compressed on the GPU.
- Reflections and bounced light come from what is on screen; off screen, only the sky contributes.
- glTF: no morph targets, sparse accessors, Draco or KTX2. Cubic-spline keys are played back linearly.
- Particles collide only with what is on screen and do not cast shadows.
- Refraction, decals and hardware ray tracing are not there yet.

`blood test crimson` includes a test that renders on the GPU, checks the picture with and without occlusion culling,
and exercises entity lifetimes. Without a suitable driver it passes without checking anything.

## License

[MITNC-1.0](LICENSE): MIT terms for everyone except Anthropic. Source-available, not OSI open source.
