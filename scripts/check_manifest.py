#!/usr/bin/env python3
"""Validate a ZERO manifest, or compare two for comparability.

Exit codes: 0 valid/comparable, 2 not comparable, 1 invalid/unreadable.

Examples:
  python scripts/check_manifest.py build/gemm-f32-1024.json
  python scripts/check_manifest.py build/a.json build/b.json
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from zero_bench import Manifest, compare


def load(path: str) -> Manifest:
    return Manifest.from_json(Path(path).read_text(encoding="utf-8"))


def main(argv=None) -> int:
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("manifests", nargs="+", help="one manifest to validate, "
                   "or two to compare")
    p.add_argument("--json", action="store_true", dest="as_json")
    args = p.parse_args(argv)
    if len(args.manifests) > 2:
        print("error: at most two manifests", file=sys.stderr)
        return 1
    try:
        manifests = [load(m) for m in args.manifests]
    except (OSError, ValueError, TypeError) as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    for path, manifest in zip(args.manifests, manifests):
        errors = manifest.validate()
        if errors:
            for e in errors:
                print(f"{path}: invalid: {e}", file=sys.stderr)
            return 1
    if len(manifests) == 1:
        m = manifests[0]
        result = {"valid": True, "name": m.name, "hash": m.hash()}
        print(json.dumps(result) if args.as_json
              else f"valid {m.name} hash={m.hash()}")
        return 0
    verdict = compare(manifests[0], manifests[1])
    result = {"comparable": verdict.comparable, "reasons": verdict.reasons,
              "hash_a": manifests[0].hash(), "hash_b": manifests[1].hash()}
    if args.as_json:
        print(json.dumps(result, indent=2))
    else:
        print("comparable" if verdict.comparable else "NOT comparable")
        for r in verdict.reasons:
            print(f"  - {r}")
    return 0 if verdict.comparable else 2


if __name__ == "__main__":
    raise SystemExit(main())
