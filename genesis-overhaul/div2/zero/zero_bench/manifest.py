"""ZERO benchmark manifest: what was run, exactly, so runs are comparable.

A result without a manifest is an anecdote. The manifest pins workload,
parameters, seed, warmup/iterations, metric, and hardware identity, hashes
canonically, and answers "can these two runs be compared?" with reasons
instead of a silent yes. It records intent/identity only; it does not run
or measure anything.
"""
from __future__ import annotations

import hashlib
import json
from dataclasses import asdict, dataclass, field
from typing import Optional

SCHEMA = "zero-bench-manifest/v1"
METRICS = {"gflops", "gbps", "ns_per_op", "seconds", "fps", "tokens_per_sec"}


@dataclass
class Manifest:
    name: str
    workload: str                    # e.g. gemm-f32, dot-f64, stream-triad
    hardware_id: str                 # e.g. ryzen-7-3800x (Catalyst HW DB id)
    params: dict = field(default_factory=dict)   # sizes, threads, tile...
    seed: int = 0
    warmup_iters: int = 1
    measure_iters: int = 5
    metric: str = "gflops"
    higher_is_better: bool = True
    version: str = "0.1.0"
    schema: str = SCHEMA

    def validate(self) -> list[str]:
        errs = []
        if self.schema != SCHEMA:
            errs.append(f"schema {self.schema!r} != {SCHEMA!r}")
        if not self.name:
            errs.append("name is empty")
        if not self.workload:
            errs.append("workload is empty")
        if not self.hardware_id:
            errs.append("hardware_id is empty (results need a machine)")
        if self.metric not in METRICS:
            errs.append(f"metric {self.metric!r} not in {sorted(METRICS)}")
        if self.warmup_iters < 0:
            errs.append("warmup_iters < 0")
        if self.measure_iters < 1:
            errs.append("measure_iters < 1")
        for k, v in self.params.items():
            if isinstance(v, (int, float)) and v <= 0 and k != "offset":
                errs.append(f"param {k}={v} must be positive")
        return errs

    def canonical(self) -> str:
        return json.dumps(asdict(self), sort_keys=True,
                          separators=(",", ":"), default=str)

    def hash(self) -> str:
        return hashlib.sha256(self.canonical().encode()).hexdigest()[:32]

    def to_json(self) -> str:
        return json.dumps(asdict(self), indent=2, sort_keys=True) + "\n"

    @classmethod
    def from_json(cls, text: str) -> "Manifest":
        return cls(**json.loads(text))


@dataclass
class Comparability:
    comparable: bool
    reasons: list[str] = field(default_factory=list)


def compare(a: Manifest, b: Manifest) -> Comparability:
    """Two runs are comparable only if workload, params, metric and
    hardware match. Seed/iteration differences are noted, not fatal:
    more samples of the same thing is still the same thing."""
    reasons: list[str] = []
    fatal: list[str] = []
    if a.workload != b.workload:
        fatal.append(f"workload {a.workload} != {b.workload}")
    if a.hardware_id != b.hardware_id:
        fatal.append(f"hardware {a.hardware_id} != {b.hardware_id} "
                     "(cross-machine numbers are not a regression signal)")
    if a.metric != b.metric:
        fatal.append(f"metric {a.metric} != {b.metric}")
    if a.higher_is_better != b.higher_is_better:
        fatal.append("higher_is_better differs")
    if a.params != b.params:
        keys = sorted(set(a.params) | set(b.params))
        diff = [k for k in keys if a.params.get(k) != b.params.get(k)]
        fatal.append(f"params differ on {diff}")
    if a.seed != b.seed:
        reasons.append(f"seed differs ({a.seed} vs {b.seed}); "
                       "inputs differ, treat small deltas with care")
    if a.measure_iters != b.measure_iters:
        reasons.append(f"measure_iters differs ({a.measure_iters} vs "
                       f"{b.measure_iters}); confidence differs")
    if a.version != b.version:
        reasons.append(f"version differs ({a.version} vs {b.version})")
    return Comparability(comparable=not fatal, reasons=fatal + reasons)
