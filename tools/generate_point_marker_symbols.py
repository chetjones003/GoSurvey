"""Generate GoSurvey's bundled point-marker symbol library.

Writes one DXF per symbol to resources/blocks/point-markers/<Category>/<Symbol>.dxf. Each file holds
model-space line work only; GoSurvey reads a file as one block named for its file stem (the Point
Style dialog's "Use AutoCAD BLOCK symbol for marker" list).

Every symbol is original GoSurvey artwork drawn here in code. It fits a 1 x 1 unit box centred on the
insertion point (0, 0), so "Use fixed scale" at 1.0 draws it one drawing unit wide and the other size
options scale it by its extent.

Run from the repository root:
    python tools/generate_point_marker_symbols.py            # write the library
    python tools/generate_point_marker_symbols.py --check    # fail if the committed files differ
"""

from __future__ import annotations

import argparse
import math
import sys
from pathlib import Path
from typing import Callable, Dict, List, Tuple

Point = Tuple[float, float]

OUTPUT = Path("resources") / "blocks" / "point-markers"


class Symbol:
    """Line work for one symbol, collected as DXF entity records."""

    def __init__(self) -> None:
        self.records: List[List[Tuple[int, str]]] = []

    def line(self, a: Point, b: Point) -> "Symbol":
        self.records.append([(0, "LINE"), (8, "0"), (10, _n(a[0])), (20, _n(a[1])), (30, "0"),
                             (11, _n(b[0])), (21, _n(b[1])), (31, "0")])
        return self

    def circle(self, c: Point, r: float) -> "Symbol":
        self.records.append([(0, "CIRCLE"), (8, "0"), (10, _n(c[0])), (20, _n(c[1])), (30, "0"),
                             (40, _n(r))])
        return self

    def arc(self, c: Point, r: float, start_deg: float, end_deg: float) -> "Symbol":
        """Counter-clockwise arc from start_deg to end_deg."""
        self.records.append([(0, "ARC"), (8, "0"), (10, _n(c[0])), (20, _n(c[1])), (30, "0"),
                             (40, _n(r)), (50, _n(start_deg % 360)), (51, _n(end_deg % 360))])
        return self

    def poly(self, points: List[Point], closed: bool = True) -> "Symbol":
        record = [(0, "LWPOLYLINE"), (8, "0"), (90, str(len(points))), (70, "1" if closed else "0")]
        for x, y in points:
            record += [(10, _n(x)), (20, _n(y))]
        self.records.append(record)
        return self

    # Shapes built from the primitives -------------------------------------------------------
    def regular(self, sides: int, r: float, rotate_deg: float = 90.0, c: Point = (0.0, 0.0)) -> "Symbol":
        return self.poly(_regular(sides, r, rotate_deg, c))

    def rect(self, x0: float, y0: float, x1: float, y1: float) -> "Symbol":
        return self.poly([(x0, y0), (x1, y0), (x1, y1), (x0, y1)])

    def cross(self, r: float, c: Point = (0.0, 0.0)) -> "Symbol":
        return self.line((c[0] - r, c[1]), (c[0] + r, c[1])).line((c[0], c[1] - r), (c[0], c[1] + r))

    def x(self, r: float, c: Point = (0.0, 0.0)) -> "Symbol":
        return (self.line((c[0] - r, c[1] - r), (c[0] + r, c[1] + r))
                .line((c[0] - r, c[1] + r), (c[0] + r, c[1] - r)))

    def hatch_fill(self, x0: float, y0: float, x1: float, y1: float, step: float) -> "Symbol":
        """Horizontal fill lines inside an axis-aligned box (reads as solid at marker sizes)."""
        y = y0 + step / 2
        while y < y1:
            self.line((x0, y), (x1, y))
            y += step
        return self

    def scallops(self, r: float, lobes: int) -> "Symbol":
        """A closed ring of outward half-circle lobes reaching radius r: a canopy outline."""
        half_step = math.pi / lobes
        ring = r / (1.0 + math.sin(half_step))  # lobe centres; neighbouring lobes touch
        lobe = ring * math.sin(half_step)
        for i in range(lobes):
            mid_deg = 360.0 * i / lobes
            centre = (ring * math.cos(math.radians(mid_deg)), ring * math.sin(math.radians(mid_deg)))
            self.arc(centre, lobe, mid_deg - 90, mid_deg + 90)
        return self


def _n(value: float) -> str:
    text = f"{value:.6f}".rstrip("0").rstrip(".")
    return "0" if text in ("-0", "") else text


def _regular(sides: int, r: float, rotate_deg: float, c: Point = (0.0, 0.0)) -> List[Point]:
    return [(c[0] + r * math.cos(math.radians(rotate_deg + 360.0 * i / sides)),
             c[1] + r * math.sin(math.radians(rotate_deg + 360.0 * i / sides))) for i in range(sides)]


def _star(points: int, outer: float, inner: float) -> List[Point]:
    out: List[Point] = []
    for i in range(points * 2):
        r = outer if i % 2 == 0 else inner
        a = math.radians(90 + 180.0 * i / points)
        out.append((r * math.cos(a), r * math.sin(a)))
    return out


# --- The library -----------------------------------------------------------------------------
# Each entry: category -> symbol name -> builder. Names are the block names users see.

def _survey() -> Dict[str, Callable[[], Symbol]]:
    return {
        "Control Point": lambda: Symbol().regular(3, 0.5, 90).circle((0, 0), 0.08).cross(0.08),
        "Benchmark": lambda: Symbol().circle((0, 0), 0.5).cross(0.5).rect(-0.18, -0.18, 0.18, 0.18),
        "Iron Pin Found": lambda: Symbol().circle((0, 0), 0.5).circle((0, 0), 0.18),
        "Iron Pin Set": lambda: Symbol().circle((0, 0), 0.5).x(0.35),
        "Monument": lambda: Symbol().rect(-0.5, -0.5, 0.5, 0.5).circle((0, 0), 0.3).x(0.21),
        "Section Corner": lambda: Symbol().regular(4, 0.5, 0).cross(0.5).circle((0, 0), 0.12),
        "Nail": lambda: Symbol().regular(3, 0.5, -90).line((0, -0.5), (0, 0.25)),
        "Backsight": lambda: Symbol().circle((0, 0), 0.5).circle((0, 0), 0.3).circle((0, 0), 0.1).cross(0.5),
        "Traverse Point": lambda: Symbol().regular(3, 0.5, 90).regular(3, 0.25, 90),
        "GNSS Base": lambda: (Symbol().regular(3, 0.5, 90).line((0, 0.5), (0, -0.25))
                              .arc((0, -0.25), 0.2, 200, 340)),
        "Spot Elevation": lambda: Symbol().circle((0, 0), 0.5).cross(0.25),
        "Drill Hole": lambda: Symbol().circle((0, 0), 0.5).circle((0, 0), 0.2).circle((0, 0), 0.1).circle((0, 0), 0.03),
        "Test Pit": lambda: (Symbol().rect(-0.5, -0.5, 0.5, 0.5).line((-0.5, 0), (0, 0.5)).line((-0.5, -0.5), (0.5, 0.5))
                             .line((0, -0.5), (0.5, 0))),
        "Perc Test": lambda: Symbol().circle((0, 0), 0.5).regular(3, 0.3, -90).line((0, 0.5), (0, 0.15)),
        "Well": lambda: Symbol().circle((0, 0), 0.5).circle((0, 0), 0.25).cross(0.5),
        "Station Mark": lambda: Symbol().rect(-0.5, -0.5, 0.5, 0.5).regular(3, 0.38, 90).circle((0, 0), 0.05),
    }


def _utilities() -> Dict[str, Callable[[], Symbol]]:
    return {
        "Fire Hydrant": lambda: (Symbol().circle((0, 0), 0.3).line((-0.5, 0), (-0.3, 0)).line((0.3, 0), (0.5, 0))
                                 .line((0, 0.3), (0, 0.5)).rect(-0.12, 0.42, 0.12, 0.5)),
        "Water Valve": lambda: Symbol().poly([(-0.5, -0.3), (0.5, 0.3), (0.5, -0.3), (-0.5, 0.3)]).line((0, 0), (0, 0.5)),
        "Water Meter": lambda: Symbol().rect(-0.5, -0.3, 0.5, 0.3).circle((0, 0), 0.2).line((0, 0), (0.14, 0.14)),
        "Gas Valve": lambda: Symbol().regular(4, 0.5, 0).x(0.25),
        "Gas Meter": lambda: Symbol().rect(-0.5, -0.3, 0.5, 0.3).regular(4, 0.22, 0),
        "Manhole": lambda: Symbol().circle((0, 0), 0.5).circle((0, 0), 0.36),
        "Sanitary Manhole": lambda: Symbol().circle((0, 0), 0.5).circle((0, 0), 0.36).x(0.25),
        "Storm Manhole": lambda: Symbol().circle((0, 0), 0.5).circle((0, 0), 0.36).cross(0.36),
        "Storm Inlet": lambda: (Symbol().rect(-0.5, -0.3, 0.5, 0.3).line((-0.25, -0.3), (-0.25, 0.3))
                                .line((0, -0.3), (0, 0.3)).line((0.25, -0.3), (0.25, 0.3))),
        "Catch Basin": lambda: Symbol().rect(-0.4, -0.4, 0.4, 0.4).rect(-0.25, -0.25, 0.25, 0.25).x(0.25),
        "Cleanout": lambda: Symbol().circle((0, 0), 0.3).hatch_fill(-0.18, -0.18, 0.18, 0.18, 0.06).circle((0, 0), 0.5),
        "Utility Pole": lambda: Symbol().circle((0, 0), 0.3).cross(0.5),
        "Light Pole": lambda: (Symbol().circle((0, 0), 0.2).line((0.14, 0.14), (0.35, 0.35))
                               .line((-0.14, 0.14), (-0.35, 0.35)).line((0.14, -0.14), (0.35, -0.35))
                               .line((-0.14, -0.14), (-0.35, -0.35)).circle((0, 0), 0.5)),
        "Guy Anchor": lambda: (Symbol().circle((0, 0), 0.15).line((0.1, 0.1), (0.5, 0.5))
                               .line((0.5, 0.5), (0.3, 0.5)).line((0.5, 0.5), (0.5, 0.3))),
        "Electric Box": lambda: Symbol().rect(-0.5, -0.35, 0.5, 0.35).poly([(-0.1, 0.25), (0.08, 0.02), (-0.08, -0.02),
                                                                            (0.1, -0.25)], closed=False),
        "Telephone Pedestal": lambda: Symbol().rect(-0.4, -0.4, 0.4, 0.4).regular(3, 0.28, 90),
        "Curb Inlet": lambda: (Symbol().rect(-0.5, -0.25, 0.5, 0.25).hatch_fill(-0.5, 0, 0.5, 0.25, 0.0625)
                               .line((-0.5, 0), (0.5, 0))),
        "Water Shutoff": lambda: Symbol().circle((0, -0.1), 0.25).line((0, 0.15), (0, 0.5)).line((-0.3, 0.5), (0.3, 0.5)),
        "Controller Cabinet": lambda: (Symbol().rect(-0.5, -0.4, 0.5, 0.4).rect(-0.35, -0.25, 0.35, 0.25)
                                       .line((0, -0.25), (0, 0.25))),
        "Flood Light": lambda: (Symbol().arc((0, -0.2), 0.3, 0, 180).line((-0.3, -0.2), (0.3, -0.2))
                                .line((0, 0.15), (0, 0.5)).line((0.25, 0.1), (0.45, 0.35)).line((-0.25, 0.1), (-0.45, 0.35))),
        "Traffic Signal": lambda: Symbol().rect(-0.2, -0.5, 0.2, 0.5).circle((0, 0.3), 0.12).circle((0, 0), 0.12)
        .circle((0, -0.3), 0.12),
    }


def _vegetation() -> Dict[str, Callable[[], Symbol]]:
    return {
        "Deciduous Tree": lambda: Symbol().scallops(0.5, 9).cross(0.08),
        "Coniferous Tree": lambda: Symbol().poly(_star(12, 0.5, 0.3)).cross(0.08),
        "Shrub": lambda: Symbol().scallops(0.5, 6),
        "Palm": lambda: (Symbol().circle((0, 0), 0.08).line((0, 0.08), (0, 0.5)).line((0, -0.08), (0, -0.5))
                         .line((0.08, 0), (0.5, 0)).line((-0.08, 0), (-0.5, 0))
                         .line((0.06, 0.06), (0.35, 0.35)).line((-0.06, 0.06), (-0.35, 0.35))
                         .line((0.06, -0.06), (0.35, -0.35)).line((-0.06, -0.06), (-0.35, -0.35))),
        "Stump": lambda: Symbol().circle((0, 0), 0.5).circle((0, 0), 0.3).circle((0, 0), 0.12),
        "Marsh": lambda: (Symbol().line((-0.5, -0.3), (0.5, -0.3))
                          .line((-0.25, -0.3), (-0.4, 0.1)).line((-0.25, -0.3), (-0.25, 0.2)).line((-0.25, -0.3), (-0.1, 0.1))
                          .line((0.25, -0.3), (0.1, 0.3)).line((0.25, -0.3), (0.25, 0.4)).line((0.25, -0.3), (0.4, 0.3))),
        "Tree Line": lambda: (Symbol().arc((-0.25, 0), 0.25, 0, 180).arc((0.25, 0), 0.25, 0, 180)
                              .line((-0.5, 0), (0.5, 0))),
    }


def _signs() -> Dict[str, Callable[[], Symbol]]:
    return {
        "Sign": lambda: Symbol().rect(-0.5, 0.05, 0.5, 0.5).line((0, 0.05), (0, -0.5)).line((-0.15, -0.5), (0.15, -0.5)),
        "Stop Sign": lambda: Symbol().regular(8, 0.5, 22.5).regular(8, 0.4, 22.5),
        "Yield Sign": lambda: Symbol().regular(3, 0.5, -90).regular(3, 0.3, -90),
        "Mailbox": lambda: (Symbol().poly([(-0.5, 0), (0.3, 0), (0.3, 0.3), (-0.5, 0.3)], closed=False)
                            .arc((0.3, 0.15), 0.15, -90, 90).line((-0.1, 0), (-0.1, -0.5))),
        "Bollard": lambda: Symbol().circle((0, 0), 0.5).hatch_fill(-0.3, -0.3, 0.3, 0.3, 0.075),
        "Post": lambda: Symbol().rect(-0.5, -0.5, 0.5, 0.5).circle((0, 0), 0.25),
        "Dumpster": lambda: (Symbol().rect(-0.5, -0.35, 0.5, 0.35).line((-0.5, -0.35), (0, 0.35))
                             .line((0, -0.35), (0.5, 0.35)).line((-0.5, 0.35), (0.5, 0.35))),
        "Car": lambda: (Symbol().poly([(-0.5, -0.2), (0.5, -0.2), (0.5, 0.2), (-0.5, 0.2)])
                        .line((0.18, -0.2), (0.1, 0)).line((0.1, 0), (0.18, 0.2))
                        .line((-0.3, -0.2), (-0.25, 0)).line((-0.25, 0), (-0.3, 0.2))),
        "Truck": lambda: (Symbol().rect(-0.5, -0.22, 0.18, 0.22).rect(0.22, -0.2, 0.5, 0.2)
                          .line((0.18, 0), (0.22, 0))),
        "Flag": lambda: Symbol().line((0, -0.5), (0, 0.5)).poly([(0, 0.5), (0.5, 0.3), (0, 0.1)]),
    }


def _shapes() -> Dict[str, Callable[[], Symbol]]:
    return {
        "Circle": lambda: Symbol().circle((0, 0), 0.5),
        "Square": lambda: Symbol().rect(-0.5, -0.5, 0.5, 0.5),
        "Triangle": lambda: Symbol().regular(3, 0.5, 90),
        "Diamond": lambda: Symbol().regular(4, 0.5, 0),
        "Hexagon": lambda: Symbol().regular(6, 0.5, 0),
        "Star": lambda: Symbol().poly(_star(5, 0.5, 0.2)),
        "Circle Cross": lambda: Symbol().circle((0, 0), 0.5).cross(0.5),
        "Square X": lambda: Symbol().rect(-0.5, -0.5, 0.5, 0.5).x(0.5),
        "Filled Circle": lambda: Symbol().circle((0, 0), 0.5).circle((0, 0), 0.375).circle((0, 0), 0.25)
        .circle((0, 0), 0.125),
        "Filled Square": lambda: Symbol().rect(-0.5, -0.5, 0.5, 0.5).hatch_fill(-0.5, -0.5, 0.5, 0.5, 0.0625),
    }


def _arrows() -> Dict[str, Callable[[], Symbol]]:
    return {
        "North Arrow": lambda: (Symbol().poly([(0, 0.5), (0.22, -0.4), (0, -0.2), (-0.22, -0.4)])
                                .line((0, 0.5), (0, -0.2))),
        "North Arrow Circle": lambda: (Symbol().circle((0, 0), 0.5).poly([(0, 0.45), (0.15, -0.3), (0, -0.15),
                                                                         (-0.15, -0.3)])),
        "Arrow": lambda: Symbol().line((-0.5, 0), (0.5, 0)).poly([(0.5, 0), (0.25, 0.15), (0.25, -0.15)]),
        "Double Arrow": lambda: (Symbol().line((-0.5, 0), (0.5, 0)).poly([(0.5, 0), (0.25, 0.15), (0.25, -0.15)])
                                 .poly([(-0.5, 0), (-0.25, 0.15), (-0.25, -0.15)])),
        "Flow Arrow": lambda: Symbol().poly([(-0.5, 0.15), (0.1, 0.15), (0.1, 0.35), (0.5, 0), (0.1, -0.35),
                                             (0.1, -0.15), (-0.5, -0.15)]),
        "Push Pin": lambda: (Symbol().circle((0, 0.3), 0.2).line((0, 0.1), (0, -0.5))
                             .line((-0.25, 0.1), (0.25, 0.1))),
    }


LIBRARY: Dict[str, Callable[[], Dict[str, Callable[[], Symbol]]]] = {
    "Survey": _survey,
    "Utilities": _utilities,
    "Vegetation": _vegetation,
    "Signs and Site": _signs,
    "Shapes": _shapes,
    "Arrows": _arrows,
}


def dxf_text(symbol: Symbol) -> str:
    """A minimal DXF: header with unitless $INSUNITS, then the entities."""
    pairs: List[Tuple[int, str]] = [
        (0, "SECTION"), (2, "HEADER"),
        (9, "$ACADVER"), (1, "AC1015"),
        (9, "$INSBASE"), (10, "0"), (20, "0"), (30, "0"),
        (9, "$INSUNITS"), (70, "0"),
        (0, "ENDSEC"),
        (0, "SECTION"), (2, "ENTITIES"),
    ]
    for record in symbol.records:
        pairs += record
    pairs += [(0, "ENDSEC"), (0, "EOF")]
    return "".join(f"{code:>3}\n{value}\n" for code, value in pairs)


def build(root: Path) -> Dict[Path, str]:
    files: Dict[Path, str] = {}
    for category, symbols in LIBRARY.items():
        for name, builder in symbols().items():
            files[root / OUTPUT / category / f"{name}.dxf"] = dxf_text(builder())
    return files


def main(argv: List[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", type=Path, default=Path("."))
    parser.add_argument("--check", action="store_true", help="fail if the committed files are out of date")
    args = parser.parse_args(argv)
    files = build(args.root)
    out_dir = args.root / OUTPUT
    existing = {p for p in out_dir.rglob("*.dxf")} if out_dir.exists() else set()
    if args.check:
        stale = [str(p) for p, text in files.items() if not p.exists() or p.read_text(encoding="ascii") != text]
        stale += [str(p) for p in existing - set(files)]
        for path in stale:
            print(f"out of date: {path}")
        return 1 if stale else 0
    for path in existing - set(files):
        path.unlink()
    for path, text in files.items():
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="ascii", newline="\n")
    print(f"wrote {len(files)} symbol(s) to {out_dir}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
