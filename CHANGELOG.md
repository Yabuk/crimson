# Changelog

All notable changes to this project are documented in this file. The format is based on
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and this project uses
[0.x versions](README.md#versions).

## [Unreleased]

### Fixed

- Shadows from point lights moved in jumps, and some froze while anything near the lamp kept moving: with few `shadow_faces_per_frame` the
  same first faces were drawn over and over. Now only the faces that see what moved are out of date, those near the camera come first, and
  none waits for ever.

## [0.2.1] - 2026-12-27

### Fixed

- A surface that lay just where a `Room` ends flickered, each pixel picking the light of the room or that of the sky by rounding.
  A room now fades out over the 4 cm behind its end.

### Changed

- Materials with pictures cost less: roughness is read with one round sample at a slant, and shade that is the red of the same picture
  (`occlusion_map` equal to `surface_map`, as in glTF) is not read again. In a street of such walls that is 0.7 of 4.9 ms of the
  geometry pass at 2880x1800, and no difference to the eye.

## [0.2.0] - 2026-12-27

### Added

- `Splash`: a full-screen fragment shader drawn every refresh by a thread of its own while the program loads.
  It needs no `Renderer`. Works on Windows; native Linux is untested, and under WSL it declines to start.
- `MeshData.ready_levels`: a mesh with levels of detail of your own, of which the last may be empty, so that
  what is too small to matter far away is not drawn at all.
- `Material.detail_map`: a second picture laid over a surface in meters of the world along the axis it faces most
  (two samples at most), that fades out with distance. For grain on the ground and on slopes and walls; a material
  without it costs what it did.
- `Model.Cloth`: the sheen of wool, felt and velvet, whose fibers catch the light where a surface turns away.
- `Material.fibers`: strands that stand off a surface. A mesh drawn once more with such a material gets the fuzz of a
  sweater along its outline; a dozen of growing layers are fur. `--scene wool` of the demo shows all of it.
- `Renderer.rooms`: boxes that the open sky does not reach. Until now the inside of a house was lit like the street before it, and
  its ceiling had the color of the ground outside. In a `Room` only the share you give comes in, from all sides nearly alike.
  `--scene room` of the demo shows it, `--off rooms` what it was like before.

### Changed

- Built and tested with Blood 0.0.23.

### Fixed

- A broad lamp close to a wall or a ceiling no longer shades it a little: around such a lamp there was a bright square with
  sharp edges, a face of its shadow cube. Every sample of a soft shadow is now compared with the depth of the surface there.
- Depth of field no longer gets slower with the size of the blur. At 2880x1800 with a wide aperture it
  took 175 ms on an RTX 4060 Laptop; it takes 5.4 ms now, gathered at half the size and joined with the
  sharp picture at full size.
- `build_lods` and `simplify` take about a third of the time, with the same result to the last bit: 457 meshes
  with 1.1 million triangles went from 5.8 s to 1.65 s on one core.
- `make_room` no longer clears the pools it makes, which took over a second for large ones.

## [0.1.0] - 2026-12-25

### Added

- A GPU-driven real-time renderer written in Blood that calls OpenGL 4.6 directly through
  Blood's FFI, with no C++ or engine dependencies. It supports Linux (EGL and X11) and Windows
  (WGL), and uses only Blood's own `image` package for PNG and JPEG.
- Windowed and headless devices, configurable render scale, screenshots and pixel readback,
  per-pass GPU timers, and keyboard, mouse, pointer and window events.
- A scene API for meshes, textures and physically based materials (color, normal, roughness,
  metal, emissive and occlusion maps), entities with generation-checked handles, lights,
  cameras, settings and environment controls.
- One packed upload for changed data, compute skinning, GPU frustum and occlusion culling with
  a depth pyramid, per-object level of detail with up to five levels built by quadric error
  metrics, and indirect multi-draws by material class.
- Four stable sun shadow cascades with contact-hardening penumbrae, clustered local lights with
  a pooled shadow cache, a physically based atmosphere, ambient occlusion with one diffuse
  bounce, screen-space reflections, volumetric fog, order-independent transparency, GPU
  particles, temporal antialiasing with upsampling, optional depth of field and motion blur,
  bloom, automatic exposure and filmic tone mapping.
- glTF loading with assets, actors, clips and poses; ready meshes prepared on any thread;
  puppets with up to 64 rigid bones and a palette of up to 64 materials, including thread-cut
  and soft-vertex modes; and cloth moved with XPBD around collider
  capsules: garments, and open sheets that hang from a cord, move in the wind and let somebody
  walk through them.
- TrueType font support for extruded letters and a screen-resolution overlay with text, flat
  letters, rectangles, sprites, lines, wire boxes and spheres, axes, rounded corners, rings,
  strands and soft shadows.
- A demo program with procedural scenes, a benchmark mode, a trailer and synthesized score,
  a cloth demo, a glTF scene, and an experimental Direct geometry pass through a separate GPU
  interface.
