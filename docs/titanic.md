# The Titanic branch

This branch holds the changes to bloodshot that rendered the film at
<https://titanic.openvolt.dev>. It starts from upstream commit `51df0d8`, and `src/linux`
is the source of the final render plus the higher scene limits listed below. The upstream project is
[anomalyco/bloodshot](https://github.com/anomalyco/bloodshot).

The film ran on one NVIDIA A100 without a display. Unmodified bloodshot refused it on
Linux with `sampled mesh needs a single spatial pose`, because the Linux tracer took one
moving mesh per frame.

## What changed

| Commit | Change | How to turn it on |
| --- | --- | --- |
| Taller strips and longer batches | Sends more work to a card without a display at once | `BLOODSHOT_ROWS=360 BLOODSHOT_TARGET_MS=12000` |
| Storage buffers up to 1 GiB | Large scenes stay in plain buffers. The limit was 128 MiB. | Always on |
| Open Image Denoise on Linux | Cleans the frame with the colour and direction layers | `BLOODSHOT_DENOISE=oidn BLOODSHOT_OIDN_LIB=/path/to/libOpenImageDenoise.so.2` |
| Scenes up to 4 GiB | Raises the scene budget from 2 GiB and the texture height from 8192 to 16384 | Always on |
| Many moving meshes | Reads several posed meshes per frame and uploads only what moved | Always on |
| A shader cut down to one film | Removes shader code the film never uses, and gives the box walk its own loop | `BLOODSHOT_FILM_SHADER=$PWD/tools/film_shader` |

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

This is the working version of 29 December 2026, newer than the film on the site. The
six-shot cut passes the Blood type check, but has not been rendered on its own.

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

## Limits

- The cut-down shader fits this film. `film_guard.h` checks every frame, and a frame that
  uses a removed feature goes back to the original shader with a message on stderr. For
  another film, change the constants in `tools/film_shader/strip.py` and write the check
  again with `python3 tools/film_shader/guard.py src/linux/trace/gpu/film_guard.h`.
- The cut-down shader also turns off the index checks that wgpu adds to shaders.
- The changes were made and timed on Linux with NVIDIA. Other cards are untested.
- The card must allow textures 16384 texels high and storage buffers of 1 GiB. Otherwise set `BS_STORAGE_LIMIT` in
  `src/linux/compute.h` back to 128 MiB.
- `BLOODSHOT_TRIANGLE_ROWS=1` is an experiment that the film did not use.
- The branch has six of the film's sixteen shots. The indoor shots are not included.

The code is under the MIT License, like bloodshot itself.
