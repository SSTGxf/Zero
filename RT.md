# ZERO RT 0.1.0 · Courtyard

![CPU-rendered courtyard with a mirrored sphere, water and terracotta arches](courtyard.png)

ZERO RT is a standalone Windows x64 software ray tracer. The CPU builds and traverses the geometry, tests visibility, shades materials and writes pixels. Windows GDI presents the image. The scene is procedural and static. There is no game hook, GPU ray-tracing API or external asset dependency.

## GeForce GTX 570 · DirectCompute

Select Fermi explicitly on a multi-GPU system. The build uses Direct3D 11 feature level 11.0 and the Windows SDK shader compiler. It needs no CUDA toolkit. The Fermi path accepts the hardware GTX 570 (PCI 10DE:1081) and fails if unavailable. It never silently switches to the Radeon or a software adapter.

```powershell
.\rt_gpu_build.cmd
.\rt_gpu_test.ps1 -Fermi -CheckOnly
.\rt_gpu_test.ps1 -Fermi
.\rt_gpu_test.ps1 -Fermi -Fast
.\rt_fermi_compare.ps1
```

The first benchmark uses the same original shader as the Radeon test below. The optional grouped shader uses 8 × 16 threads instead of 8 × 8. Lanes advance through internal nodes to a leaf or the end of traversal before entering the triangle loop. The change targets divergent work within a warp. It changes no geometry, ray counts or shading settings.

### Ryzen 7 3800X vs GTX 570

| Shaded scene | CPU (original run) | GTX 570 original | CPU (grouped run) | GTX 570 grouped |
| --- | ---: | ---: | ---: | ---: |
| 7,550 triangles, 360p | 184.63 | 331.54 | 188.44 | 378.71 |
| 7,550 triangles, 720p | 48.71 | 82.53 | 48.62 | 81.06 |
| 1 million triangles, 360p | 133.34 | 86.74 | 132.32 | 84.91 |
| 1 million triangles, 720p | 38.32 | 39.84 | 38.48 | 60.43 |

Each run alternates the CPU and GPU over three trials of at least 1.25 seconds and ten frames. Rates are medians. The original and grouped tests are separate invocations. Use the paired test to isolate shader changes. The results directory contains JSON and the latest million-triangle renders in `gtx570-million.bmp` and `3800x-million.bmp`.

### Original vs grouped shader

The paired test uses the same uploaded buffers for both shaders. Each pair reverses the preceding order. Each sample runs at least 0.5 seconds and ten frames after warming up. ZERO checks the raw GPU output hash including packed ray counts after every sample. All 12 configurations passed. At 720p with one million triangles, 36 shaded pixels differed from the CPU by more than three levels on any channel, and every shadow decision matched.

| Triangles | Width | Pass | Original FPS | Grouped FPS | Median paired change | Wins |
| ---: | ---: | --- | ---: | ---: | ---: | ---: |
| 7,550 | 640 | primary | 667.40 | 707.70 | +6.01% | 5/5 |
| 7,550 | 640 | shadow | 718.70 | 780.92 | +8.73% | 5/5 |
| 7,550 | 640 | shaded | 331.29 | 378.90 | +14.30% | 5/5 |
| 7,550 | 1280 | primary | 106.49 | 99.88 | +14.13% | 3/5 |
| 7,550 | 1280 | shadow | 133.93 | 89.93 | -14.53% | 1/5 |
| 7,550 | 1280 | shaded | 85.98 | 82.58 | -12.61% | 1/5 |
| 1,000,000 | 640 | primary | 92.52 | 368.61 | +299.69% | 5/5 |
| 1,000,000 | 640 | shadow | 392.64 | 599.28 | +52.63% | 5/5 |
| 1,000,000 | 640 | shaded | 83.64 | 87.97 | +12.70% | 4/5 |
| 1,000,000 | 1280 | primary | 64.99 | 77.36 | +17.60% | 4/5 |
| 1,000,000 | 1280 | shadow | 79.93 | 82.92 | +4.52% | 4/5 |
| 1,000,000 | 1280 | shaded | 41.56 | 61.54 | +48.43% | 5/5 |

Rates are offscreen medians. The percentage is the median of the five individual changes. Some samples varied sharply. The grouped shader remains opt-in because the smaller 720p scene regressed in both shadows and shaded rendering. Neither shader benchmark includes presentation, scene upload or pixel readback. The million-triangle scene subdivides the same static surfaces and does not model a dynamic game.

## RX 5700 XT · DirectCompute comparison

The optional Windows build runs the same courtyard on the Ryzen CPU and a physical AMD Radeon RX 5700 XT. It requires the Windows SDK shader compiler (fxc) and the same CPU requirements as ZERO RT. The default Radeon mode refuses software adapters and other GPUs. No graphics driver settings change.

```powershell
.\rt_gpu_build.cmd
.\rt_gpu_test.ps1 -CheckOnly
.\rt_gpu_test.ps1
```

The last command runs both scenes at 640 × 360 and 1280 × 720. It saves a timestamped JSON report plus full-resolution CPU and GPU comparison BMPs under results/. The native equivalents are `build\zero-gpu.exe --gpu-check` and `build\zero-gpu.exe --gpu`. Use `build\zero-rt.exe --million` for the CPU-only scaling test.

### Ryzen 7 3800X (16 threads) vs RX 5700 XT

Each value below is the median of three trials of at least 1.25 seconds and 10 completed frames each. The CPU and GPU take turns, reversing order in the middle trial. All numbers are offscreen. A primary or shadow pass is an isolated ray test, not a fully rendered frame.

| Triangles | Resolution | Pass | CPU FPS | GPU FPS | GPU / CPU |
| ---: | ---: | --- | ---: | ---: | ---: |
| 7,550 | 640 × 360 | primary | 293.45 | 3203.39 | 10.92× |
| 7,550 | 640 × 360 | shadow | 327.40 | 4281.83 | 13.08× |
| 7,550 | 640 × 360 | shaded | 168.77 | 1778.99 | 10.54× |
| 7,550 | 1280 × 720 | primary | 92.35 | 1772.59 | 19.19× |
| 7,550 | 1280 × 720 | shadow | 89.01 | 1971.38 | 22.15× |
| 7,550 | 1280 × 720 | shaded | 43.91 | 923.11 | 21.02× |
| 1,000,000 | 640 × 360 | primary | 226.12 | 1459.57 | 6.45× |
| 1,000,000 | 640 × 360 | shadow | 294.79 | 2176.64 | 7.38× |
| 1,000,000 | 640 × 360 | shaded | 95.04 | 859.14 | 9.04× |
| 1,000,000 | 1280 × 720 | primary | 72.67 | 578.95 | 7.97× |
| 1,000,000 | 1280 × 720 | shadow | 88.79 | 1111.10 | 12.51× |
| 1,000,000 | 1280 × 720 | shaded | 36.65 | 379.84 | 10.36× |

The million-triangle case splits the original surfaces into equal-area pieces within each face. This increases geometry density while leaving scene complexity and materials largely unchanged. It does not simulate a dynamic million-triangle game.

The two devices share the camera, triangle data, surface-area BVH build, lighting, shadows, water and one reflection bounce. The CPU traverses the eight-wide BVH. The Direct3D 11 compute shader traverses the binary tree using subtree skip indices. No DXR, rasterization or upscaling is used. Timings include dispatch and completion on each frame (D3D11 event query and flush on GPU). They exclude initialization, BVH construction, scene conversion and upload, readback, validation, and presentation. The GPU output stays in VRAM while timed. A CPU/GPU split would need a separate test including transfers.

### Validation

Before timing, every pixel is checked. Primary depth tolerance is 0.0005 × max(1, reference depth). Shadow tests compare exact visibility. Shaded outliers exceed three 8-bit levels on any channel. At most 0.1% outliers, 0.15 average absolute channel error and 0.1% ray-count deviation are allowed. The result hash for each device must remain stable across rounds.

In the million-triangle 720p test there were nine depth outliers, zero differing shadow decisions and 32 shaded outliers among 921,600 pixels. Mean absolute channel error was 0.001528 levels. CPU and GPU traced 1,491,629 and 1,491,630 rays per shaded frame respectively. Different floating-point decisions near triangle boundaries can affect secondary rays.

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
