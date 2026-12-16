"""Tests for the bundled point-marker symbol generator."""

import math
import tempfile
import unittest
from pathlib import Path

from tools import generate_point_marker_symbols as gen

REPO = Path(__file__).resolve().parent.parent


def _extent(symbol: gen.Symbol) -> float:
    """Largest |x| or |y| any entity reaches."""
    reach = 0.0
    for record in symbol.records:
        values = dict()
        xs, ys = [], []
        for code, value in record:
            if code in (10, 11):
                xs.append(float(value))
            elif code in (20, 21):
                ys.append(float(value))
            values[code] = value
        kind = record[0][1]
        radius = float(values.get(40, 0.0)) if kind in ("CIRCLE", "ARC") else 0.0
        for x in xs:
            reach = max(reach, abs(x) + radius)
        for y in ys:
            reach = max(reach, abs(y) + radius)
    return reach


class GeneratorTests(unittest.TestCase):
    def test_committed_library_is_current(self):
        self.assertEqual(gen.main(["--root", str(REPO), "--check"]), 0,
                         "run: python tools/generate_point_marker_symbols.py")

    def test_symbol_names_are_unique_across_categories(self):
        names = [name.lower() for symbols in gen.LIBRARY.values() for name in symbols()]
        self.assertEqual(len(names), len(set(names)))

    def test_every_symbol_fits_the_unit_box_and_draws_something(self):
        for category, symbols in gen.LIBRARY.items():
            for name, builder in symbols().items():
                with self.subTest(symbol=f"{category}/{name}"):
                    symbol = builder()
                    self.assertTrue(symbol.records)
                    self.assertLessEqual(_extent(symbol), 0.5 + 1e-6)

    def test_check_reports_missing_and_extra_files(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            self.assertEqual(gen.main(["--root", tmp, "--check"]), 1)
            self.assertEqual(gen.main(["--root", tmp]), 0)
            self.assertEqual(gen.main(["--root", tmp, "--check"]), 0)
            extra = root / gen.OUTPUT / "Shapes" / "Stray.dxf"
            extra.write_text("0\nEOF\n", encoding="ascii")
            self.assertEqual(gen.main(["--root", tmp, "--check"]), 1)
            self.assertEqual(gen.main(["--root", tmp]), 0)
            self.assertFalse(extra.exists())

    def test_numbers_are_written_without_negative_zero(self):
        self.assertEqual(gen._n(-0.0000001), "0")
        self.assertEqual(gen._n(0.25), "0.25")
        self.assertEqual(gen._n(math.cos(math.pi / 2)), "0")


if __name__ == "__main__":
    unittest.main()
