#!/usr/bin/env python3
"""Verify GoSurvey's unified SVG icon set contract (#1896 Step 2)."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ICONS_DIR = ROOT / "resources" / "icons"


class IconSetTests(unittest.TestCase):
    def test_no_legacy_raster_or_c3d_placeholder_icons_remain(self):
        pngs = sorted(p.name for p in ICONS_DIR.glob("*.png"))
        self.assertEqual(pngs, ["app.png"], f"Unexpected raster PNGs in resources/icons/: {pngs}")
        c3d = sorted(p.name for p in ICONS_DIR.glob("c3d_*"))
        self.assertEqual(c3d, [], f"c3d_* placeholders still present: {c3d}")

    def test_tabler_license_is_recorded(self):
        lic = ICONS_DIR / "LICENSE-tabler.txt"
        self.assertTrue(lic.is_file(), "Missing resources/icons/LICENSE-tabler.txt")
        text = lic.read_text(encoding="utf-8")
        self.assertIn("MIT License", text)
        self.assertIn("Tabler Icons", text)

    def test_every_ribbon_catalog_and_modeling_icon_resolves_to_svg(self):
        svgs = {p.stem.lower() for p in ICONS_DIR.glob("*.svg")}
        missing = []

        rc = (ROOT / "src/qt/RibbonCatalog.hpp").read_text(encoding="utf-8")
        for m in re.finditer(
            r'\{\s*"[^"]*"\s*,\s*"[^"]*"\s*,\s*"([^"]+)"\s*,\s*"[^"]*"\s*,\s*"([^"]+)"', rc
        ):
            btn_id, icon = m.group(1), m.group(2)
            self.assertFalse(icon.lower().endswith(".png"), f"RibbonCatalog {btn_id} uses PNG: {icon}")
            self.assertFalse(icon.lower().startswith("c3d_"), f"RibbonCatalog {btn_id} uses c3d_*: {icon}")
            stem = icon.lower().removesuffix(".svg")
            if stem not in svgs:
                missing.append(f"RibbonCatalog {btn_id} -> {icon}")

        mr = (ROOT / "src/ui/ModelingRibbon.hpp").read_text(encoding="utf-8")
        for m in re.finditer(r'\{\s*"(##[^"]+)"\s*,\s*"[^"]*"\s*,\s*"[^"]*"\s*,\s*"([^"]+)"', mr):
            btn_id, icon = m.group(1), m.group(2)
            stem = icon.lower().removesuffix(".svg")
            if stem not in svgs:
                missing.append(f"ModelingRibbon {btn_id} -> {icon}")

        self.assertEqual(missing, [], f"Missing SVG icons: {missing}")

    def test_command_family_svgs_exist_and_use_1_5_stroke(self):
        cmd_dir = ICONS_DIR / "commands"
        svgs = sorted(cmd_dir.glob("*.svg"))
        self.assertGreaterEqual(len(svgs), 14)
        for p in svgs:
            txt = p.read_text(encoding="utf-8")
            self.assertIn('viewBox="0 0 24 24"', txt, p.name)
            self.assertIn('stroke="currentColor"', txt, p.name)
            self.assertIn('stroke-width="1.5"', txt, p.name)


if __name__ == "__main__":
    unittest.main()
