"""Cache characterization model for ZERO.

This is a *model*, not a measurement: given a cache hierarchy and a working
set it classifies where the set should live, flags stride patterns that
risk set-associativity conflicts, and proposes a sweep of sizes bracketing
each level boundary so a later physical run can confirm or refute it.
No bandwidth/latency number is produced here; those must be measured on
the target machine (3800X) under the one-test-at-a-time rule.
"""
from __future__ import annotations

from dataclasses import dataclass, field
from typing import Optional


@dataclass
class CacheLevel:
    name: str
    size_bytes: int
    associativity: int = 8
    line_bytes: int = 64
    scope: str = "core"              # core | ccx | package

    @property
    def sets(self) -> int:
        return max(1, self.size_bytes // (self.line_bytes * self.associativity))


# Zen 2 / 3800X shape: 32KiB L1d, 512KiB L2 per core, 16MiB L3 per CCX.
ZEN2_3800X = [
    CacheLevel("L1d", 32 * 1024, associativity=8, scope="core"),
    CacheLevel("L2", 512 * 1024, associativity=8, scope="core"),
    CacheLevel("L3", 16 * 1024 * 1024, associativity=16, scope="ccx"),
]


@dataclass
class Characterization:
    working_set_bytes: int
    resident_level: Optional[str]    # None => spills to DRAM
    utilization: float               # working set / that level's size
    conflict_risk: bool
    notes: list[str] = field(default_factory=list)


def characterize(working_set_bytes: int, levels: list[CacheLevel] = ZEN2_3800X,
                 *, stride_bytes: Optional[int] = None,
                 streams: int = 1) -> Characterization:
    if working_set_bytes <= 0:
        raise ValueError("working_set_bytes must be positive")
    resident, util = None, 0.0
    for lvl in levels:
        if working_set_bytes <= lvl.size_bytes:
            resident, util = lvl.name, working_set_bytes / lvl.size_bytes
            break
    notes: list[str] = []
    if resident is None:
        notes.append("working set exceeds every cache level: DRAM-bound "
                     "unless access pattern reuses a smaller subset")
        util = working_set_bytes / levels[-1].size_bytes
    elif util > 0.85:
        notes.append(f"working set fills {util:.0%} of {resident}: "
                     "associativity/replacement will spill before the "
                     "nominal capacity does")

    # Conflict risk: set index advances by stride/line each access; if that
    # step shares a large gcd with the set count, accesses pile onto few
    # sets (sequential stride=line steps by 1 and uses every set: benign).
    import math
    conflict = False
    if stride_bytes:
        for lvl in levels:
            if stride_bytes < lvl.line_bytes:
                continue
            step = stride_bytes // lvl.line_bytes
            sets_used = lvl.sets // math.gcd(step, lvl.sets)
            lines = max(1, working_set_bytes // stride_bytes) * streams
            if sets_used <= max(1, lvl.sets // 4) and \
                    lines // max(1, sets_used) > lvl.associativity:
                conflict = True
                notes.append(
                    f"stride {stride_bytes}B maps onto only {sets_used} of "
                    f"{lvl.sets} {lvl.name} sets: conflict-miss risk "
                    f"({lvl.associativity}-way)")
                break
    return Characterization(working_set_bytes, resident, util, conflict, notes)


def sweep_sizes(levels: list[CacheLevel] = ZEN2_3800X) -> list[int]:
    """Sizes bracketing each boundary (0.5x, 0.9x, 1.1x, 2x of each level),
    deduplicated and sorted: the points where behaviour should change."""
    sizes = set()
    for lvl in levels:
        for f in (0.5, 0.9, 1.1, 2.0):
            sizes.add(max(64, int(lvl.size_bytes * f)))
    return sorted(sizes)


def sweep_plan(levels: list[CacheLevel] = ZEN2_3800X) -> list[Characterization]:
    return [characterize(s, levels) for s in sweep_sizes(levels)]
