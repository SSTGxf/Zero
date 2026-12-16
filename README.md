# ZERO
Zen Execution & Runtime Optimization · v0.1.0 · Silicon Characterization

A Windows x64 CPU profiler for choosing worker placement and measuring the arithmetic ceiling of a Zen 2 runtime. First target: Ryzen 7 3800X.

## Run from PowerShell

Install Visual Studio 2022 Build Tools with Desktop development with C++ and a Windows SDK. Open PowerShell in the repository root.

```powershell
.\build.cmd
.\test.ps1
```

The test script checks topology, vector correctness when supported, bad arguments (expect one usage line), and a complete benchmark. Repeat the benchmark with `.\run.ps1`. Each run prints a summary and saves a timestamped JSON report in results/. No administrator access, GPU driver or network connection is required to run it.

For direct use, run `build\zero.exe --info`, `--test` or `--bench` (default). JSON goes to stdout, progress to stderr. Only consume JSON on exit code 0. Invalid arguments exit 2. Current scope is one Windows processor group. Close background workloads before comparing results.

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

## Next experiment

Compare a reference matrix multiply against a blocked AVX2 kernel, checking numerical error and wall time across worker counts. The virtual ISA and software renderer remain future work.
