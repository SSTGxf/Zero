# ZERO RT 0.1.0 · Courtyard

![CPU-rendered courtyard with a mirrored sphere, water and terracotta arches](courtyard.png)

ZERO RT is a standalone Windows x64 software ray tracer. The CPU builds and traverses the geometry, tests visibility, shades materials and writes pixels. Windows GDI presents the image. The scene is procedural and static. There is no game hook, GPU ray-tracing API or external asset dependency.

## Build and run

Use Visual Studio 2022 C++ x64 Build Tools with the Windows SDK. The executable checks AVX2, FMA and OS support for YMM registers before entering the vector code. One Windows processor group is supported.

```powershell
.\rt_build.cmd
.\build\zero-rt.exe --view
```

| Command or key | Effect |
| --- | --- |
| No arguments or `--view` | 640 × 360, one worker per available physical core |
| `--hd` | Native 1280 × 720, physical cores |
| `--hd-smt` | Native 1280 × 720, all available hardware threads |
| A / D and W / S | Orbit and zoom |
| Up / Down and Q / E | Tilt the camera and turn the sun |
| H / R / O | Toggle hard shadows, one-bounce reflections and ambient occlusion |
| Space / Escape | Reset view or exit |
| `--render` | Write results/courtyard.bmp at 1280 × 720 with 16 samples per pixel and ambient occlusion |
| `--smoke` | Present one frame to a hidden window and exit |

The still above was rendered with `--render` and saved as PNG. Interactive mode uses one camera ray per pixel. Ambient occlusion starts off and uses one randomized visibility ray per sample when enabled. Expect grain in that mode. The sky, distant ridges and ocean are a procedural background. The pool uses a perturbed normal for ripples.

## How the renderer works

The builder partitions 7,550 triangles using a 12-bin surface area heuristic. It flattens the binary tree into 315 eight-way internal nodes. Each AVX2 operation group tests one ray against eight child bounds or up to eight triangles. Nearest-hit traversal visits closer children first. Any-hit traversal stops at the first blocker. Pinned workers dynamically claim 32 × 8 pixel tiles.

## Verify and benchmark

```powershell
.\build\zero-rt.exe --test
.\rt_test.ps1
.\rt_test.ps1 -HD
```

The correctness suite checks nearest and finite-distance any-hit results on 4,096 deterministic rays against a scalar triangle scan. It also covers parallel rays, self-hits, empty lanes, changed effects and identical single-worker and multicore pixel hashes. The benchmark compares output hashes across worker counts. The scripts validate ray accounting and save timestamped JSON in results/.

### Ryzen 7 3800X · CPU rendering rates

| Workers | 360p shaded FPS | 720p shaded FPS | 720p shaded p95 ms | 720p primary Mray/s | 720p shadow Mray/s |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 15.00 | 3.82 | 264.32 | 7.92 | 7.47 |
| 4 | 60.63 | 15.45 | 65.11 | 32.19 | 29.96 |
| 6 | 88.17 | 22.44 | 44.93 | 45.40 | 42.20 |
| 8 | 114.22 | 29.25 | 34.69 | 58.94 | 54.94 |
| 16 | 167.38 | 44.46 | 24.24 | 86.47 | 81.57 |

At 720p the 16-worker shaded pass processed 66.31 million rays per second, including camera, reflection and shadow rays. SMT improved average throughput here. At 360p the 16-worker p95 frame time was slightly higher than with eight workers (9.44 versus 9.09 ms).

Each measurement follows a warmup and covers at least five frames and one second. Timing includes dispatch, tracing and CPU pixel writes. Scene construction, final hash checks and display presentation are outside the timer. Numbers are specific to the default view and machine. The shaded pass includes hard sunlight shadows and one reflection bounce on reflective surfaces. The shadow probe instead casts one sun visibility ray per pixel from a grid above the floor. Its throughput cannot predict frame rate in a game.
