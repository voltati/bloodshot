# The Titanic branch

This branch holds the changes to bloodshot that rendered the film at
<https://titanic.openvolt.dev>. It starts from upstream commit `51df0d8`, and `src/linux`
is the exact source of the final render. The upstream project is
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
| Many moving meshes | Reads several posed meshes per frame and uploads only what moved | Always on |
| A shader cut down to one film | Removes shader code the film never uses, and gives the box walk its own loop | `BLOODSHOT_FILM_SHADER=$PWD/tools/film_shader` |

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
once per corner. That code is not in this branch.

## Limits

- The cut-down shader fits this film. `film_guard.h` checks every frame, and a frame that
  uses a removed feature goes back to the original shader with a message on stderr. For
  another film, change the constants in `tools/film_shader/strip.py` and write the check
  again with `python3 tools/film_shader/guard.py src/linux/trace/gpu/film_guard.h`.
- The cut-down shader also turns off the index checks that wgpu adds to shaders.
- The changes were made and timed on Linux with NVIDIA. Other cards are untested.
- The card must allow storage buffers of 1 GiB. Otherwise set `BS_STORAGE_LIMIT` in
  `src/linux/compute.h` back to 128 MiB.
- `BLOODSHOT_TRIANGLE_ROWS=1` is an experiment that the film did not use.
- The film's own source is not included.

The code is under the MIT License, like bloodshot itself.
