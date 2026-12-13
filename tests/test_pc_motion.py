"""Regression checks for the offline PC capture analysis tool."""

import io
import sys
import tempfile
from contextlib import redirect_stdout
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
        args = SimpleNamespace(before="a", after="b", also=[], start=0, end=1, radius=4)
        good = {0: b"a", 1: b"b"}
        gap = {0: b"a", 2: b"b"}
        for logs in [(good, {0: b"a"}), (good, {**good, 1: b"c"}), (gap, gap), ({}, {})]:
            with patch.object(motion, "hashes", side_effect=logs):
                with self.assertRaisesRegex(SystemExit, "RAMHASH"):
                    motion.compare(args)

    def test_three_levels_share_one_track(self):
        with tempfile.TemporaryDirectory() as tmp:
            runs = [Path(tmp) / name for name in ("high", "mid", "off")]
            args = SimpleNamespace(before=runs[0], after=runs[1], also=runs[2:],
                                   start=0, end=1, radius=4, crop=[[4, 4, 12, 12]])
            tile = motion.np.random.default_rng(3).integers(40, 200, (12, 12), dtype="uint8")
            for run, delta in zip(runs, (5, 2, 0)):
                (run / "build").mkdir(parents=True)
                for frame in (0, 1):
                    image = motion.Image.new("L", (24, 24))
                    image.paste(motion.Image.fromarray(tile + frame * delta), (4 + frame * 2, 4))
                    image.save(run / "build" / f"shot_{frame}.png")
            good = {0: b"a", 1: b"b"}
            output = io.StringIO()
            with patch.object(motion, "hashes", return_value=good), redirect_stdout(output):
                motion.compare(args)
            self.assertIn("ends at [6, 4]", output.getvalue())
            self.assertIn("residual 5.00 -> 2.00 -> 0.00", output.getvalue())
            with patch.object(motion, "hashes", side_effect=[good, good, {0: b"a"}]):
                with self.assertRaisesRegex(SystemExit, "RAMHASH mismatch"):
                    motion.compare(args)


if __name__ == "__main__":
    unittest.main()
