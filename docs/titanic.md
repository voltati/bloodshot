# The Titanic branch

This branch holds the changes to bloodshot that rendered the film at
<https://titanic.openvolt.dev>. It starts from upstream commit `51df0d8`, and commit
`1d0d94d` holds the exact source of that render. The higher scene limits, the example scene
and the ray tracing cores came later. The upstream project is
[anomalyco/bloodshot](https://github.com/anomalyco/bloodshot).

The film ran on one NVIDIA A100 without a display. Unmodified bloodshot refused it on
Linux with `sampled mesh needs a single spatial pose`, because the Linux tracer took one
moving mesh per frame.

## What changed

| Commit | Change | How to turn it on |
| --- | --- | --- |
| Taller strips and longer batches | Sends more work to a card without a display at once | `BLOODSHOT_ROWS=360 BLOODSHOT_TARGET_MS=12000` |
| Storage buffers up to 2 GiB | A table of up to 2 GiB stays in a plain buffer. The limit was 128 MiB. | Always on |
| Open Image Denoise on Linux | Cleans the frame with the colour and direction layers | `BLOODSHOT_DENOISE=oidn BLOODSHOT_OIDN_LIB=/path/to/libOpenImageDenoise.so.2` |
| Many moving meshes | Reads several posed meshes per frame and uploads only what moved | Always on |
| A shader cut down to one film | Removes shader code the film never uses, and gives the box walk its own loop | `BLOODSHOT_FILM_SHADER=$PWD/tools/film_shader` |
| Scenes up to 4 GiB | All tables together may hold 4 GiB, before it was 2 GiB. A larger table goes into a texture of up to 8192 by 16384. | Always on |
| Ray tracing cores | The card finds the hits with its ray tracing cores, see below | `BLOODSHOT_RAY_QUERY=1` and a patched wgpu-native |

## Scenes

`src/examples/flagship/titanic` holds six outdoor shots, 49.5 seconds in all.

| Starts at, s | Shot | Function in `shots.blood` |
| --- | --- | --- |
| 0.0 | The ship under way | `shot_steaming` |
| 10.0 | The iceberg passes the foredeck | `shot_ice` |
| 16.5 | The stern lifts, seen from a lifeboat | `shot_stern` |
| 23.5 | The first funnel falls | `shot_funnel` |
| 31.5 | The lights fail and the hull breaks | `shot_break` |
| 40.5 | The stern goes under | `shot_plunge` |

Build them with `./scripts/bloodshot build titanic`. The entry point is
`bloodshot.titanic.main`, and `--set spp=32` sets the paths per pixel.

This is the working version of 29 December 2026, newer than the film on the site. Only
one frame of the six-shot cut, `f420`, has been rendered from this branch so far.

The first run works out the iceberg, which takes minutes, and keeps it in
`target/titanic_berg_v1.bin`. Delete that file after a change to `berg.blood`.

The textures are in `assets/titanic`, with their sources in the README there.

## Speed

Ten frames from five shots, 1920 by 1080, 32 paths per pixel, one A100. "Before" is the
first version of this branch that could open the film. It already had the first four
changes, but uploaded the whole scene for every frame.

| Shot | Before, s per frame | After, s per frame |
| --- | --- | --- |
| Boiler Room 6 | 13.14 | 7.31 |
| Grand Staircase | 11.07 | 5.08 |
| The iceberg | 8.21 | 5.05 |
| First funnel falls | 4.21 | 2.75 |
| Hull damage | 3.68 | 1.68 |
| Mean | 8.06 | 4.37 |

The mean is 1.84 times faster. No pixel changed by more than 1 level out of 255. Part of
the gain comes from the film's own code, which works out each water drop once instead of
once per corner. That code is in `sea.blood`.

## Ray tracing cores

By default a shader walks the box trees and tests the triangles. With this option the card
builds its own trees, one for each mesh and one for each frame, and its ray tracing cores
find the hits. The shading code stays the same. Meshes that move during the shutter time,
very large meshes and draws that lie exactly on each other stay with the shader.

wgpu-native 29.0.1.1 cannot build these trees from C.
[tools/ray_queries](../tools/ray_queries/README.md) has the patches and the build steps.

| `BLOODSHOT_RAY_QUERY` | What happens |
| --- | --- |
| not set | The shader does all the work, as before |
| `1` | Uses the ray tracing cores. Falls back to the shader when they are missing or fail. |
| `2` | Uses the ray tracing cores or stops with an error. It also skips the box trees on the processor, so it starts each frame sooner. |

`BLOODSHOT_GPU_INFO=1` prints `rays=hardware` or `rays=shader` for each frame.

The card and its driver need Vulkan with `VK_KHR_ray_query` and
`VK_KHR_acceleration_structure`. NVIDIA offers both from the RTX 20 series on, AMD from the
RX 6000 series on and Intel on Arc. This was tested on one NVIDIA L4 with driver 580 only.
The A100 has no ray tracing cores.

Whole machine with one L4, 1920 by 1080, 32 paths per pixel, denoiser on, cut-down shader
on, three processes that share the card:

| Shot | Shader, s per frame | Ray tracing cores, s per frame |
| --- | --- | --- |
| Open sea | 1.97 | 0.63 |
| Boiler room | 4.72 | 1.09 |
| Stern | 2.53 | 0.61 |
| Grand Staircase | 18.97 | 2.12 |
| Film, weighted by shot length | 4.83 | 0.89 |

The staircase number without the cores rests on six frames and is rather too high.

These times are from the version before the check of near hits described below. With the
check, single frames of the same four shots took the same time within 3 %.

The pictures are almost the same, but not bit for bit, because the cores round differently.
Four frames at 1920 by 1080, levels out of 255:

| Frame | Mean level, shader | Mean level, cores | Pixels that differ at all | By more than 2 levels | Largest difference |
| --- | --- | --- | --- | --- | --- |
| Open sea | 7.558 | 7.557 | 3.5 % | 0.05 % | 74 |
| Boiler room | 21.359 | 21.359 | 7.1 % | 0.03 % | 30 |
| Stern | 9.014 | 9.014 | 3.9 % | 0.27 % | 101 |
| Grand Staircase | 37.369 | 37.349 | 22.5 % | 0.42 % | 56 |

The cores round coarsely on very large triangles. Rays that start on the sea, which is 32 km
wide, hit the sea again and made it too dark. The shader therefore tests every hit closer
than 1 cm once more with its own triangle test and goes on behind a false one.

The three processes each rendered a part of the frames with these settings:

```bash
export BLOODSHOT_TRACE=wgpu BLOODSHOT_RAY_QUERY=2 BLOODSHOT_ROWS=360 BLOODSHOT_TARGET_MS=12000
export BLOODSHOT_FILM_SHADER=$PWD/tools/film_shader
export BLOODSHOT_DENOISE=oidn BLOODSHOT_OIDN_LIB=/path/to/libOpenImageDenoise.so.2
```

Frame `f420` of the example scene at 960 by 540, with the original shader and with the cores:
mean level 12.661 and 12.659, and 0.33 % of the pixels differ by more than 2 levels. With
loading it took 16.6 s and 12.3 s.

The patches come from [SmartSpatial/bloodshot](https://github.com/SmartSpatial/bloodshot), and
`query.c` started from the code there. That code is under the MIT License, the patches are
under MIT or Apache 2.0.

## Limits

- The cut-down shader fits this film. `film_guard.h` checks every frame, and a frame that
  uses a removed feature goes back to the original shader with a message on stderr. For
  another film, change the constants in `tools/film_shader/strip.py` and write the check
  again with `python3 tools/film_shader/guard.py src/linux/trace/gpu/film_guard.h`.
- The cut-down shader also turns off the index checks that wgpu adds to shaders.
- The changes were made and timed on Linux with NVIDIA. Other cards are untested.
- The card must allow storage buffers of 2 GiB and textures of 16384 by 16384. Otherwise set
  `BS_STORAGE_LIMIT` in `src/linux/compute.h` back to 128 MiB, `MaxPages` in
  `src/linux/trace/gpu/packet.h` to 8192 and `maxTextureDimension2D` in
  `src/linux/compute.c` to 8192. A scene may then hold 2 GiB.
- `BLOODSHOT_TRIANGLE_ROWS=1` is an experiment that the film did not use.
- The branch has six of the film's sixteen shots. The indoor shots are not included.

The code is under the MIT License, like bloodshot itself.
