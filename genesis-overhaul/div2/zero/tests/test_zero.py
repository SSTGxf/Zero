import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from zero_bench import Manifest, characterize, compare, sweep_plan, sweep_sizes

BASE = dict(name="gemm-1024", workload="gemm-f32",
            hardware_id="ryzen-7-3800x",
            params={"n": 1024, "threads": 8}, seed=7,
            warmup_iters=2, measure_iters=5, metric="gflops")


class TestManifest(unittest.TestCase):
    def test_valid_and_hash_stable(self):
        m = Manifest(**BASE)
        self.assertEqual(m.validate(), [])
        self.assertEqual(m.hash(), Manifest.from_json(m.to_json()).hash())
        other = Manifest(**{**BASE, "params": {"threads": 8, "n": 1024}})
        self.assertEqual(m.hash(), other.hash())       # key order irrelevant
        changed = Manifest(**{**BASE, "params": {"n": 2048, "threads": 8}})
        self.assertNotEqual(m.hash(), changed.hash())

    def test_validation_errors(self):
        bad = Manifest(name="", workload="", hardware_id="",
                       metric="parsecs", measure_iters=0,
                       params={"n": -1})
        errs = bad.validate()
        self.assertGreaterEqual(len(errs), 5, errs)

    def test_comparability(self):
        a = Manifest(**BASE)
        self.assertTrue(compare(a, Manifest(**BASE)).comparable)
        diff_hw = compare(a, Manifest(**{**BASE, "hardware_id": "vm-generic"}))
        self.assertFalse(diff_hw.comparable)
        self.assertTrue(any("hardware" in r for r in diff_hw.reasons))
        diff_params = compare(a, Manifest(
            **{**BASE, "params": {"n": 1024, "threads": 4}}))
        self.assertFalse(diff_params.comparable)
        self.assertTrue(any("threads" in r for r in diff_params.reasons))
        # Seed/iters differences: comparable, but noted.
        noted = compare(a, Manifest(**{**BASE, "seed": 8, "measure_iters": 9}))
        self.assertTrue(noted.comparable)
        self.assertEqual(len(noted.reasons), 2)


class TestCache(unittest.TestCase):
    def test_residency_levels(self):
        self.assertEqual(characterize(16 * 1024).resident_level, "L1d")
        self.assertEqual(characterize(256 * 1024).resident_level, "L2")
        self.assertEqual(characterize(8 * 1024 * 1024).resident_level, "L3")
        spill = characterize(64 * 1024 * 1024)
        self.assertIsNone(spill.resident_level)
        self.assertTrue(any("DRAM" in n for n in spill.notes))

    def test_near_capacity_warning(self):
        c = characterize(int(32 * 1024 * 0.95))
        self.assertEqual(c.resident_level, "L1d")
        self.assertTrue(any("fills" in n for n in c.notes))

    def test_power_of_two_stride_conflict(self):
        # 4KiB stride over a set much larger than L1: many lines, few sets.
        risky = characterize(1024 * 1024, stride_bytes=4096, streams=4)
        self.assertTrue(risky.conflict_risk, risky.notes)
        benign = characterize(1024 * 1024, stride_bytes=64)
        self.assertFalse(benign.conflict_risk)

    def test_sweep_brackets_boundaries(self):
        sizes = sweep_sizes()
        self.assertEqual(sizes, sorted(set(sizes)))
        for level_size in (32 * 1024, 512 * 1024, 16 * 1024 * 1024):
            self.assertTrue(any(s < level_size for s in sizes))
            self.assertTrue(any(s > level_size for s in sizes))
        plan = sweep_plan()
        self.assertEqual([p.working_set_bytes for p in plan], sizes)
        self.assertIsNone(plan[-1].resident_level)     # largest spills


if __name__ == "__main__":
    unittest.main(verbosity=2)
