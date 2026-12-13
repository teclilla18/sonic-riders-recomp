"""Regression checks for the offline PC capture analysis tool."""

import sys
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
try:
    import compare_pc_motion as motion
except ModuleNotFoundError as exc:
    if exc.name not in ("numpy", "PIL"):
        raise
    motion = None


@unittest.skipIf(motion is None, "PC picture comparisons need NumPy and Pillow")
class TestMotion(unittest.TestCase):
    def test_translation(self):
        np = motion.np
        a = np.random.default_rng(1).normal(size=(130, 160))
        for x, y, dx, dy in [(0, 0, 13, 21), (24, 40, -23, 17),
                             (70, 42, 24, -24), (128, 98, -4, -2)]:
            with self.subTest(origin=(x, y)):
                b = np.roll(a, (dy, dx), (0, 1))
                self.assertEqual(motion.shift(a[y:y+32, x:x+32], b, x, y, 24), (dx, dy))

    def test_stationary_flat_patch(self):
        a = motion.np.ones((61, 78))
        self.assertEqual(motion.shift(a[:30, :30], a, 5, 5, 24), (0, 0))

    def test_reject_incomplete_checksums(self):
        args = SimpleNamespace(before="a", after="b", start=0, end=1, radius=4)
        good = {0: b"a", 1: b"b"}
        gap = {0: b"a", 2: b"b"}
        for logs in [(good, {0: b"a"}), (good, {**good, 1: b"c"}), (gap, gap), ({}, {})]:
            with patch.object(motion, "hashes", side_effect=logs):
                with self.assertRaisesRegex(SystemExit, "RAMHASH"):
                    motion.compare(args)


if __name__ == "__main__":
    unittest.main()
