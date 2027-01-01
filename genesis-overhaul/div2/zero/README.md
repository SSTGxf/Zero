# ZERO (Division II)

`zero_bench/manifest.py`: benchmark manifest with schema validation,
canonical hash, and comparability verdicts with reasons (workload, params,
metric, hardware must match). `zero_bench/cache.py`: cache characterization
model for the Zen 2 hierarchy (32KiB L1d / 512KiB L2 / 16MiB L3 per CCX):
residency, near-capacity warning, stride set-conflict risk, and a sweep
plan bracketing each level boundary. Model only, no measured numbers.

Tests: `python3 -m unittest discover -s tests`
