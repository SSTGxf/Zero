# ZERO (Division II)

`zero_bench/manifest.py`: benchmark manifest with schema validation,
canonical hash, and comparability verdicts with reasons (workload, params,
metric, hardware must match). `zero_bench/cache.py`: cache characterization
model for the Zen 2 hierarchy (32KiB L1d / 512KiB L2 / 16MiB L3 per CCX):
residency, near-capacity warning, stride set-conflict risk, and a sweep
plan bracketing each level boundary. Model only, no measured numbers.

Tests: `python3 -m unittest discover -s tests`

## Phase II: manifest into scripts

`scripts/make_manifest.py` creates and validates a manifest,
`scripts/check_manifest.py` validates one or compares two
(exit 0 comparable, 2 not comparable, 1 invalid), and
`scripts/run_synthetic.py` is manifest-gated: it refuses an invalid
manifest or hardware mismatch and embeds the manifest and its hash in
the result. The synthetic run is a deterministic checksum; the metric
value is null and no physical benchmark is run.
`scripts/zero-manifest.ps1` wraps the three on Windows.
