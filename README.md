# ZERO
Zen Execution & Runtime Optimization · v0.2.0 · ZERO Vector

A Windows x64 CPU profiler for choosing worker placement and measuring the arithmetic ceiling of a Zen 2 runtime. The first target is the Ryzen 7 3800X.

## ZERO Vector · 1024 × 1024 FP32 matrix multiplication

Run `.\gemm.ps1` after building. The native engine computes C = A × B with a 6 × 16 AVX2/FMA kernel, a 256-element reduction block and pinned workers. The standard path packs both input matrices on every call. The fixed-B experiment packs B once before timing so repeated calls can reuse it.

### Ryzen 7 3800X · sustained GFLOPS

| Workers | B packing | Run 1 | Run 2 | Run 3 | Run 4 | Run 5 | Run 6 |
| ---: | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | Every call | 73.50 | 111.20 | 109.26 | 115.14 | 108.51 | 114.21 |
| 4 | Every call | 296.75 | 343.95 | 417.81 | 443.95 | 429.44 | 432.14 |
| 8 | Every call | 300.56 | 643.40 | 493.99 | 787.78 | 611.59 | 782.78 |
| 16 | Every call | 213.00 | 699.27 | 623.24 | 730.21 | 611.82 | 727.60 |
| 8 | Once before timing | 636.40 | 451.23 | 394.29 | **850.43** | **848.60** | **842.26** |

The fixed-B path cleared the 800 GFLOPS target in three of six runs. Packing both operands every call peaked at 787.78 GFLOPS. All six runs used the same executable. Performance varied substantially, and the cause remains unresolved. The maximum absolute error was 0.000078127.

The next experiment is to interleave worker configurations and measure packing, synchronization and compute time separately.

### Method

- Each placement gets a warmup and seven timed batches of at least 150 ms each. Worker creation, input generation, reference calculation and validation are outside the timer. Worker synchronization and output writes are included.
- Sustained GFLOPS equals 2 × 1024³ × completed calls divided by total timed seconds and 10⁹. Padded work earns no extra FLOPs. JSON also includes each batch rate and the median.
- ZERO compares all 1,048,576 results against an independent FP64 accumulation after warmup and every batch. It rejects nonfinite values and absolute errors above `0.0001 + 0.00001 × abs(reference)`.
- Four smaller tests cover a single element, an exact tile, uneven dimensions and multiple reduction blocks. The kernel requires AVX2, FMA and OS YMM support. Unsupported machines report `gemm: null`.
- The benchmark uses deterministic inputs and repeated short batches. Long-running application throughput and power limits need separate measurements.

## Ryzen 7 3800X results

### v0.1.0 register benchmark

**Eight workers reached 1.078 TFLOPS** in the FP32 fused multiply-add (FMA) benchmark. One worker per physical core beat two per core in all three runs on this machine.

| Worker placement | Run 1 | Run 2 | Run 3 |
| --- | ---: | ---: | ---: |
| Single worker | 137.70 | 133.97 | 132.39 |
| 8 workers · one per physical core | **1,045.16** | **1,077.99** | **1,040.03** |
| 16 workers · one per logical CPU | 1,023.31 | 989.73 | 990.69 |

Each cell shows the median of five timed trials in GFLOPS. The loop keeps its operands in CPU registers. Sustained matrix multiplication also has to move data through the cache hierarchy.

### How much does core placement matter?

Windows reported two groups of four physical cores, each sharing 16 MiB of L3 cache. ZERO timed a round trip between every pair of physical cores.

| Median round trip | Pairs | Run 1 | Run 2 | Run 3 |
| --- | ---: | ---: | ---: | ---: |
| Same L3 group | 12 | 64.00 ns | 64.57 ns | 64.56 ns |
| Different L3 groups | 16 | 155.81 ns | 156.13 ns | 156.00 ns |

Passing a signal across L3 groups took **about 2.4× as long**. For workloads that exchange data frequently, that makes it worth testing whether keeping cooperating workers in the same group improves end-to-end time.

## Run from PowerShell

Install Visual Studio 2022 Build Tools with Desktop development with C++ and a Windows SDK. Open PowerShell in the repository root.

```powershell
.\build.cmd
.\test.ps1
```

The test script checks topology, vector correctness when supported, bad arguments (expect one usage line), and a complete benchmark. Repeat the benchmark with `.\run.ps1`. Each run prints a summary and saves a timestamped JSON report in results/. No administrator access, GPU driver or network connection is required to run it.

For direct use, run `build\zero.exe --info`, `--test`, `--gemm` or `--bench` (default). JSON goes to stdout, progress to stderr. Only consume JSON on exit code 0. Invalid arguments exit 2. Current scope is one Windows processor group. Close background workloads before comparing results.

## Reading a report

| Field | Meaning |
| --- | --- |
| core_masks | One decimal bit mask per available physical core. Bits identify Windows logical CPUs. |
| l3 | Shared L3 masks and sizes in KiB, reported by Windows. |
| pairs | Median of five atomic ping-pong round trips per physical core pair. Each trial warms up for 1,000 trips and times 20,000. IDs a and b are logical CPU indices. |
| loads | Median of three timed traversals after warmup. Each load depends on the previous result in a shuffled cycle of 64-byte nodes. Values include address calculation and TLB effects. |
| fp32_gflops | One worker, one per physical core, then one per logical CPU. Null when AVX2, FMA or OS YMM support is missing. |

The vector loop has 12 independent 256-bit FMA chains. Each iteration counts 12 × 8 lanes × 2 operations. Workers complete 4 million iterations per trial and check every lane against an exact integer result. The median of five trials includes synchronization and result checks. The AVX2 translation unit is compiled separately so detection can run on older CPUs.

This short register benchmark estimates arithmetic throughput. Matrix multiplication, rendering and sustained clock behavior require separate measurements. Pair timings include synchronization and scheduling. Test cache-local placement against the Windows default on each workload before choosing a policy.
