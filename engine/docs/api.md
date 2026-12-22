# Engine API

One library, `libengine.a`, for C (`include/engine.h`) and NASM (`include/engine.inc`). Same symbols, System V calling convention. Link with `-lvulkan -lwayland-client -lc`. `demo/demo.c` and `demo/demo.asm` are complete, equivalent programs.

## Running
Fill an `eng_desc` and call `eng_run` once per process.

| Callback | Use |
|---|---|
| `init` | load the scene, place instances, set the camera |
| `update` | every frame, before rendering |
| `shutdown` | before the engine tears down |

| Flag | Effect |
|---|---|
| `ENG_VALIDATION` | Vulkan validation layer, `eng_run` returns 3 if it reported errors |
| `ENG_VSYNC` | wait for the display |
| `ENG_FULLSCREEN` | ask the compositor to start fullscreen |
| `ENG_HEADLESS` | no window or input, renders at `width` x `height` |

Setup errors the engine cannot recover from print a line and exit with 1.

## Scene
- `eng_scene_load(path, extra)` maps a `.pak` from the cooker. `extra` reserves room for your own instances. Call it once, from `init`.
  Textures pass through a staging buffer of about 64 MiB, so loading needs little memory beyond what stays on the GPU. The time is logged.
- `eng_texture_detail(skip, whole)` leaves out the largest `skip` mips (0 to 2) of every texture above 512, none gets smaller
  than 512. `whole` may mark textures that stay as they are: fonts, icons, data. Before the load it sets what the load does,
  after it the textures are loaded again in place, which takes about as long as the load did. A device whose memory budget
  cannot hold the textures gets smaller ones, and a log line.
- `eng_gpu_memory_get(&m)` tells how many bytes textures, meshes, targets, shadows and buffers hold on the device, and with
  `VK_EXT_memory_budget` what the driver grants the program. When memory runs out the engine ends with that list and the
  advice to lower the detail. `eng_gpu_memory_limit(bytes)` makes that happen early, for tests.
- `eng_scene_get()` returns writable arrays, one float array per component. Raise `count` to add instances, up to `capacity`.
- After writing, call `eng_scene_moved()` if only transforms changed, otherwise `eng_scene_changed()`.
- `mesh` indexes the pak's meshes. `scale` is uniform and positive. Quaternions must be unit length.

## View and light
- `eng_camera_set`: yaw 0 looks down -z, angles are radians, y is up.
- `eng_lights_set`: up to 256 point lights, copied.
- `eng_sun_set`: unit vector towards the sun. It casts shadows up to 120 units away.
- `eng_overlay(1)`: CPU and GPU times in milliseconds. Averages are also printed at exit.

## Jobs
`eng_parallel_for(fn, ctx, count, grain)` splits `[0, count)` into chunks and returns when all are done. Call it from the main thread. Nested calls run inline.

## Tests
| Command | Checks | Window |
|---|---|---|
| `make test` | kernels against C references, ABI, jobs | no |
| `make test-render` | culling never changes the image | no |
| `make test-demos` | C and assembly demos draw identical frames | no |
| `make test-pak` | damaged scene files are refused, textures beyond 4 GiB arrive whole, texture detail, a full device | no |
| `make test-validate` | no Vulkan validation errors | no |
| `make test-window` | window, fullscreen, mouse capture | yes |
| `make bench` | kernels against `gcc -O3 -march=x86-64-v3` | no |

Frame benchmark: `build/bin/demo --headless --size 2560 1440 --path --frames 1200`
