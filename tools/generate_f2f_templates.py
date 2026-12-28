#!/usr/bin/env python3
"""Generate shipped Excel (.xlsx) and Google Sheets (.xlsx + .csv) Field-to-Finish template files.

Run from the repository root:
    python tools/generate_f2f_templates.py
"""

from __future__ import annotations

import csv
from pathlib import Path
from openpyxl import Workbook
from openpyxl.styles import Alignment, Border, Font, PatternFill, Side
from openpyxl.utils import get_column_letter
from openpyxl.worksheet.datavalidation import DataValidation

REPO_ROOT = Path(__file__).resolve().parent.parent
OUT_DIR = REPO_ROOT / "resources" / "field-code-templates"

HEADERS = [
    "Code",
    "Kind",
    "Layer",
    "Color",
    "Linetype",
    "Full Description",
    "Breakline",
    "3D",
    "Point Style",
    "Block Symbol",
    "Block Scale",
    "Auto Arc",
    "Square Corners",
    "Utility Structure",
    "Tree",
]

# Road edges are drawn as arcs where their shots lie on a circle; every other code stays Off.
AUTO_ARC = {code: "Hard" for code in ("EP", "TBC", "BC", "TC", "FL", "GUT", "CL", "DWY", "SW", "CROWN", "LIP")}
AUTO_ARC["SHLD"] = "Soft"
SQUARE_CORNERS = {"BLDG"}
UTILITY_STRUCTURES = {"MH", "CB", "SSMH", "STMH"}
TREE_CODES = {"TREE"}


def with_auto_arc(row: tuple, code_column: int = 0) -> list:
    code = row[code_column]
    return [
        *row,
        AUTO_ARC.get(code, "Off"),
        "Yes" if code in SQUARE_CORNERS else "No",
        "Yes" if code in UTILITY_STRUCTURES else "No",
        "Yes" if code in TREE_CODES else "No",
    ]


# Matches GoSurvey::Survey::f2f::DefaultFieldCodeLibrary() with APWA / NCS survey colors
STARTER_CODES = [
    # Road, paving, grading & topo breaklines
    ("EP", "Line", "V-ROAD-EDGE", "#CBD5E1", "ByLayer", "Edge of Pavement", "Yes", "Yes", "", "", 1.0),
    ("TBC", "Line", "V-ROAD-CURB", "Yellow", "ByLayer", "Top Back of Curb", "Yes", "Yes", "", "", 1.0),
    ("BC", "Line", "V-ROAD-CURB", "Yellow", "ByLayer", "Back of Curb", "Yes", "Yes", "", "", 1.0),
    ("TC", "Line", "V-ROAD-CURB", "Yellow", "ByLayer", "Top of Curb", "Yes", "Yes", "", "", 1.0),
    ("FL", "Line", "V-ROAD-GUTR", "Cyan", "ByLayer", "Flow Line", "Yes", "Yes", "", "", 1.0),
    ("GUT", "Line", "V-ROAD-GUTR", "Cyan", "ByLayer", "Gutter", "Yes", "Yes", "", "", 1.0),
    ("CL", "Line", "V-ROAD-CNTR", "Red", "CENTER", "Centerline", "Yes", "Yes", "", "", 1.0),
    ("SHLD", "Line", "V-ROAD-SHLD", "#94A3B8", "ByLayer", "Shoulder", "Yes", "Yes", "", "", 1.0),
    ("DWY", "Line", "V-ROAD-DRWY", "#CBD5E1", "ByLayer", "Driveway", "Yes", "Yes", "", "", 1.0),
    ("SW", "Line", "V-ROAD-SWLK", "#E2D9C8", "ByLayer", "Sidewalk", "Yes", "Yes", "", "", 1.0),
    ("TOE", "Line", "V-TOPO-BRKL", "#C68B59", "ByLayer", "Toe of Slope", "Yes", "Yes", "", "", 1.0),
    ("TOP", "Line", "V-TOPO-BRKL", "#C68B59", "ByLayer", "Top of Bank", "Yes", "Yes", "", "", 1.0),
    ("DITCH", "Line", "V-TOPO-DTCH", "#38BDF8", "ByLayer", "Ditch Flow Line", "Yes", "Yes", "", "", 1.0),
    ("WALL", "Line", "V-SITE-WALL", "Orange", "ByLayer", "Retaining Wall", "Yes", "Yes", "", "", 1.0),
    # Planimetric / non-breakline linear features
    ("BLDG", "Line", "V-BLDG", "#F59E0B", "ByLayer", "Building", "No", "Yes", "", "", 1.0),
    ("FNC", "Line", "V-SITE-FENC", "Magenta", "DASHED", "Fence", "No", "Yes", "", "", 1.0),
    ("OHW", "Line", "V-POWR-OHLN", "Red", "DASHED", "Overhead Wire", "No", "No", "", "", 1.0),
    ("UG", "Line", "V-UTIL-UGLN", "#FACC15", "DASHED", "Underground Utility", "No", "No", "", "", 1.0),
    ("STM", "Line", "V-STRM-PIPE", "Green", "ByLayer", "Storm Drain Pipe", "No", "Yes", "", "", 1.0),
    ("SAN", "Line", "V-SSWR-PIPE", "#22C55E", "ByLayer", "Sanitary Sewer Pipe", "No", "Yes", "", "", 1.0),
    # Topo ground shots & point features
    ("EG", "Point", "V-NODE-TOPO", "Gray", "ByLayer", "Existing Ground", "No", "Yes", "", "", 1.0),
    ("GS", "Point", "V-NODE-TOPO", "Gray", "ByLayer", "Ground Shot", "No", "Yes", "", "", 1.0),
    ("SPOT", "Point", "V-NODE-SPOT", "#94A3B8", "ByLayer", "Spot Elevation", "No", "Yes", "", "", 1.0),
    ("MH", "Point", "V-STRM-STRC", "Green", "ByLayer", "Manhole", "No", "Yes", "", "", 1.0),
    ("CB", "Point", "V-STRM-STRC", "Green", "ByLayer", "Catch Basin", "No", "Yes", "", "", 1.0),
    ("HYD", "Point", "V-DOMW-HYDR", "#3B82F6", "ByLayer", "Fire Hydrant", "No", "Yes", "", "", 1.0),
    ("WV", "Point", "V-DOMW-VALV", "#3B82F6", "ByLayer", "Water Valve", "No", "Yes", "", "", 1.0),
    ("PP", "Point", "V-POWR-POLE", "Red", "ByLayer", "Power Pole", "No", "Yes", "", "", 1.0),
    ("LP", "Point", "V-LITE-POLE", "#FDE047", "ByLayer", "Light Pole", "No", "Yes", "", "", 1.0),
    ("TREE", "Point", "V-SITE-TREE", "#22C55E", "ByLayer", "Tree", "No", "Yes", "", "", 1.0),
    ("SIGN", "Point", "V-SITE-SIGN", "Orange", "ByLayer", "Sign", "No", "Yes", "", "", 1.0),
    ("MON", "Point", "V-PROP-MONU", "Magenta", "ByLayer", "Monument", "No", "Yes", "", "", 1.0),
    ("IP", "Point", "V-PROP-MONU", "Magenta", "ByLayer", "Iron Pin", "No", "Yes", "", "", 1.0),
    ("BM", "Point", "V-CTRL-BNCH", "Cyan", "ByLayer", "Benchmark", "No", "Yes", "", "", 1.0),
]

CONTROL_REFERENCE = [
    ("BEG or B", "Begin a fresh line string (works as prefix or suffix: 'EP1 BEG' or 'B EP1')"),
    ("END or E", "Finish the active line string after this shot ('EP1 END' or 'E EP1')"),
    ("CLO, CLS, or C", "Close the active line string back to its first shot and finish ('BLDG1 CLO')"),
    ("PC", "Begin circular arc; GoSurvey fits a true arc keeping every surveyed shot & Z"),
    ("PT", "End circular arc at this shot ('EP1 PT')"),
    ("RECT [L|R] [width]", "Build a closed rectangle from 2 shots + width ('BLDG1 RECT 40', 'RECT -40', 'RECT L 40') or 3 shots ('BLDG1 RECT')"),
    ("INV / DIP / RIM / TO", "Utility structure attributes (no '=' needed): 'MH INV N 804.2 18RCP INV S 804.0 TO 102' or 'MH DIP N 8.2'"),
    ("Tree attributes", "Order-independent DBH, species, canopy & condition: 'TREE 18 OAK', 'TREE 12+10 LO D22 GOOD', 'TREE 45CM PINE DEAD'"),
    ("String numbers", "Append digits to run parallel strings: EP1, EP2, EP01, EP-1, EP_2"),
    ("Multi-code shots", "Separate multiple features on one shot with '/' or spaces: 'EP1 END / TBC1 BEG'"),
    ("Trailing notes", "Extra text after a code stays attached to its expanded description: 'TREE 18 OAK'"),
]

EXTRA_DISCIPLINE_IDEAS = [
    ("Roadway & Curb", "CROWN", "Line", "V-ROAD-CRWN", "ByLayer", "ByLayer", "Road Crown", "Yes", "Yes", "", "", 1.0),
    ("Roadway & Curb", "LIP", "Line", "V-ROAD-CURB", "ByLayer", "ByLayer", "Lip of Gutter", "Yes", "Yes", "", "", 1.0),
    ("Roadway & Curb", "GUARD", "Line", "V-ROAD-GRDR", "ByLayer", "ByLayer", "Guardrail", "No", "Yes", "", "", 1.0),
    ("Roadway & Curb", "STRIPE", "Line", "V-ROAD-MRKG", "ByLayer", "DASHED", "Pavement Marking", "No", "No", "", "", 1.0),
    ("Utilities", "SSMH", "Point", "V-SSWR-STRC", "ByLayer", "ByLayer", "Sanitary Sewer Manhole", "No", "Yes", "", "", 1.0),
    ("Utilities", "STMH", "Point", "V-STRM-STRC", "ByLayer", "ByLayer", "Storm Manhole", "No", "Yes", "", "", 1.0),
    ("Utilities", "GAS", "Line", "V-NGAS-PIPE", "ByLayer", "DASHED", "Gas Line Mark", "No", "No", "", "", 1.0),
    ("Utilities", "ELEC", "Line", "V-POWR-UGLN", "ByLayer", "DASHED", "Underground Electric", "No", "No", "", "", 1.0),
    ("Utilities", "TEL", "Line", "V-COMM-UGLN", "ByLayer", "DASHED", "Telecom / Fiber Mark", "No", "No", "", "", 1.0),
    ("Utilities", "WM", "Point", "V-DOMW-METR", "ByLayer", "ByLayer", "Water Meter", "No", "Yes", "", "", 1.0),
    ("Boundary", "IRF", "Point", "V-PROP-MONU", "ByLayer", "ByLayer", "Iron Rod Found", "No", "Yes", "", "", 1.0),
    ("Boundary", "IRS", "Point", "V-PROP-MONU", "ByLayer", "ByLayer", "Iron Rod Set", "No", "Yes", "", "", 1.0),
    ("Boundary", "PKN", "Point", "V-PROP-MONU", "ByLayer", "ByLayer", "PK Nail", "No", "Yes", "", "", 1.0),
    ("Boundary", "MAG", "Point", "V-PROP-MONU", "ByLayer", "ByLayer", "Mag Nail", "No", "Yes", "", "", 1.0),
    ("Topo & Drainage", "SWALE", "Line", "V-TOPO-DTCH", "ByLayer", "ByLayer", "Swale Flow Line", "Yes", "Yes", "", "", 1.0),
    ("Topo & Drainage", "CULV", "Line", "V-STRM-CULV", "ByLayer", "ByLayer", "Culvert Invert", "Yes", "Yes", "", "", 1.0),
    ("Topo & Drainage", "WE", "Line", "V-TOPO-WATR", "ByLayer", "ByLayer", "Water Edge", "Yes", "Yes", "", "", 1.0),
    ("Site", "SHRUB", "Point", "V-SITE-VEGE", "ByLayer", "ByLayer", "Shrub / Bush", "No", "Yes", "", "", 1.0),
    ("Site", "BOLL", "Point", "V-SITE-BOLL", "ByLayer", "ByLayer", "Bollard", "No", "Yes", "", "", 1.0),
    ("Site", "GATE", "Line", "V-SITE-FENC", "ByLayer", "ByLayer", "Gate", "No", "Yes", "", "", 1.0),
]


def build_workbook(out_path: Path, google_sheets_mode: bool) -> None:
    wb = Workbook()

    # Shared palette
    navy_fill = PatternFill("solid", fgColor="1E293B")
    slate_fill = PatternFill("solid", fgColor="334155")
    stripe_fill = PatternFill("solid", fgColor="F8FAFC")
    accent_fill = PatternFill("solid", fgColor="EFF6FF")
    thin_side = Side(style="thin", color="CBD5E1")
    grid_border = Border(left=thin_side, right=thin_side, top=thin_side, bottom=thin_side)

    title_font = Font(name="Calibri", size=16, bold=True, color="FFFFFF")
    section_font = Font(name="Calibri", size=11, bold=True, color="0F172A")
    header_font = Font(name="Calibri", size=11, bold=True, color="FFFFFF")
    body_font = Font(name="Calibri", size=10, color="0F172A")
    bold_body = Font(name="Calibri", size=10, bold=True, color="0F172A")
    muted_font = Font(name="Calibri", size=10, italic=True, color="475569")

    # ------------------------------------------------------------------
    # Sheet 1: Field Codes (put first so CSV export / quick open lands right on the table!)
    # ------------------------------------------------------------------
    ws_codes = wb.active
    ws_codes.title = "Field Codes"
    ws_codes.views.sheetView[0].showGridLines = True

    ws_codes.append(HEADERS)
    for col_idx in range(1, len(HEADERS) + 1):
        cell = ws_codes.cell(row=1, column=col_idx)
        cell.font = header_font
        cell.fill = navy_fill
        cell.alignment = Alignment(horizontal="left", vertical="center")
        cell.border = grid_border
    ws_codes.row_dimensions[1].height = 24

    for row_idx, row in enumerate(STARTER_CODES, start=2):
        ws_codes.append(with_auto_arc(row))
        fill = stripe_fill if row_idx % 2 == 0 else None
        for col_idx in range(1, len(HEADERS) + 1):
            cell = ws_codes.cell(row=row_idx, column=col_idx)
            cell.font = bold_body if col_idx == 1 else body_font
            cell.border = grid_border
            if fill is not None:
                cell.fill = fill
            if col_idx in (2, 7, 8, 12, 13, 14, 15):
                cell.alignment = Alignment(horizontal="center", vertical="center")
            elif col_idx == 11:
                cell.alignment = Alignment(horizontal="right", vertical="center")
                cell.number_format = "0.##"
            else:
                cell.alignment = Alignment(horizontal="left", vertical="center")

    # Pre-format blank entry rows up to row 250 with dropdown data validation
    dv_kind = DataValidation(type="list", formula1='"Line,Point"', allow_blank=True)
    dv_yesno = DataValidation(type="list", formula1='"Yes,No"', allow_blank=True)
    ws_codes.add_data_validation(dv_kind)
    ws_codes.add_data_validation(dv_yesno)
    dv_kind.add("B2:B250")
    dv_yesno.add("G2:H250")
    dv_yesno.add("M2:O250")
    dv_arc = DataValidation(type="list", formula1='"Off,Hard,Soft"', allow_blank=True)
    ws_codes.add_data_validation(dv_arc)
    dv_arc.add("L2:L250")

    ws_codes.freeze_panes = "A2"
    ws_codes.auto_filter.ref = f"A1:O{len(STARTER_CODES) + 1}"

    col_widths = [12, 10, 18, 12, 14, 26, 12, 8, 16, 18, 13, 11, 15, 16, 10]
    for idx, width in enumerate(col_widths, start=1):
        ws_codes.column_dimensions[get_column_letter(idx)].width = width

    # ------------------------------------------------------------------
    # Sheet 2: Instructions (tailored for Excel vs Google Sheets)
    # ------------------------------------------------------------------
    ws_info = wb.create_sheet("Google Sheets Guide" if google_sheets_mode else "Instructions")
    ws_info.merge_cells("A1:D1")
    ws_info["A1"] = (
        "GoSurvey Field-to-Finish Code Library Template — Google Sheets Edition"
        if google_sheets_mode
        else "GoSurvey Field-to-Finish Code Library Template — Microsoft Excel Edition"
    )
    ws_info["A1"].font = title_font
    ws_info["A1"].fill = navy_fill
    ws_info["A1"].alignment = Alignment(horizontal="left", vertical="center", indent=1)
    ws_info.row_dimensions[1].height = 34

    if google_sheets_mode:
        steps = [
            ("How to use this template in Google Sheets", ""),
            ("1. Upload to Google Sheets", "Open Google Sheets -> File -> Import -> Upload -> select this .xlsx file (or the companion .csv file). Choose 'Create new spreadsheet'."),
            ("2. Customize your firm's codes", "Edit the 'Field Codes' tab. Dropdowns for Kind (Line/Point), Breakline (Yes/No), and 3D (Yes/No) work directly in Google Sheets."),
            ("3. Share with crews & office staff", "Use Google Sheets Share so field crews and CAD techs always work from the same code table."),
            ("4. Download for GoSurvey", "Click File -> Download -> Microsoft Excel (.xlsx)  OR  File -> Download -> Comma Separated Values (.csv) while viewing the 'Field Codes' tab."),
            ("5. Import into GoSurvey", "In GoSurvey, run F2FLIBRARY or F2FTEMPLATE -> click Import... -> pick the downloaded .xlsx or .csv file -> choose Merge or Replace."),
            ("6. Save as User or Project default", "Click 'Save as user default' (all new drawings) or 'Save to project' (shared inside your .gsproj)."),
        ]
    else:
        steps = [
            ("How to use this template in Microsoft Excel", ""),
            ("1. Save a working copy", "Save this workbook under your firm or project name (e.g. Acme-Topo-Codes.xlsx) so you keep the original template intact."),
            ("2. Edit the 'Field Codes' tab", "Add, modify, or remove rows on the 'Field Codes' sheet. Keep row 1 headers unchanged. Dropdowns validate Kind, Breakline, and 3D up to row 250."),
            ("3. Import directly into GoSurvey", "In GoSurvey, run F2FLIBRARY or F2FTEMPLATE -> click Import... -> select your .xlsx workbook directly (no CSV conversion required)."),
            ("4. Merge or Replace", "Choose Merge to update matching codes and keep existing ones, or Replace to swap the drawing's entire library."),
            ("5. Reuse across projects", "Click 'Save as user default' for all new drawings, or 'Save to project' to store the library inside your .gsproj."),
            ("6. Prefer editing inside GoSurvey?", "Run F2FTEMPLATE in GoSurvey to open the built-in Template Creator window with a live code tester and one-click Excel/CSV/JSON export."),
        ]

    r = 3
    for idx, (label, desc) in enumerate(steps):
        if idx == 0:
            ws_info.merge_cells(start_row=r, start_column=1, end_row=r, end_column=4)
            ws_info.cell(row=r, column=1, value=label).font = section_font
            ws_info.cell(row=r, column=1).fill = accent_fill
            ws_info.row_dimensions[r].height = 22
        else:
            ws_info.cell(row=r, column=1, value=label).font = bold_body
            ws_info.merge_cells(start_row=r, start_column=2, end_row=r, end_column=4)
            ws_info.cell(row=r, column=2, value=desc).font = body_font
            ws_info.cell(row=r, column=2).alignment = Alignment(wrap_text=True, vertical="top")
            ws_info.row_dimensions[r].height = 28
        r += 1

    r += 1
    ws_info.merge_cells(start_row=r, start_column=1, end_row=r, end_column=4)
    ws_info.cell(row=r, column=1, value="Column Reference ('Field Codes' tab)").font = section_font
    ws_info.cell(row=r, column=1).fill = accent_fill
    ws_info.row_dimensions[r].height = 22
    r += 1

    col_docs = [
        ("Code", "Required. Field code typed in the data collector (e.g. EP, TBC, MH). Case-insensitive."),
        ("Kind", "'Line' connects shots in ascending point-number order; 'Point' keeps points/symbols unconnected."),
        ("Layer", "Target CAD layer created automatically if missing (e.g. V-ROAD-EDGE). Blank defaults to '0'."),
        ("Color", "'ByLayer', AutoCAD Color Index (1-255), or hex color like '#FF8800'."),
        ("Linetype", "'ByLayer', 'Continuous', 'DASHED', 'CENTER', etc."),
        ("Full Description", "Optional expansion for the point's Description column (e.g. 'Edge of Pavement')."),
        ("Breakline", "'Yes' marks linework as a live 3D breakline for Field-to-Finish TIN surfaces (F2FSURFACE)."),
        ("3D", "'Yes' keeps surveyed point elevations; 'No' flattens linework/symbols to Z = 0 (e.g. overhead wires)."),
        ("Point Style", "Optional GoSurvey point style name (leave blank to keep current style)."),
        ("Block Symbol", "Optional CAD block definition name to insert automatically on each matching shot."),
        ("Block Scale", "Uniform scale factor for the inserted block symbol (positive number; default 1.0)."),
        ("Auto Arc", "Draw shots that lie on a circle as arcs without PC/PT: 'Hard' (curb, pavement), 'Soft' (shoulder, gravel) or 'Off'."),
        ("Square Corners", "'Yes' squares near-90° corners by least squares (e.g. BLDG); out-of-tolerance corners are flagged in Field Review."),
        ("Utility Structure", "'Yes' treats shots as utility structures (e.g. MH, CB) with rim/invert parsing, pipes, flow arrows, and F2FSTRUCTTABLE."),
        ("Tree", "'Yes' scales tree symbols from trunk DBH, draws optional canopy circles & labels, and feeds F2FTREETABLE (e.g. TREE 18 OAK)."),
    ]
    for name, explanation in col_docs:
        ws_info.cell(row=r, column=1, value=name).font = bold_body
        ws_info.merge_cells(start_row=r, start_column=2, end_row=r, end_column=4)
        ws_info.cell(row=r, column=2, value=explanation).font = body_font
        ws_info.cell(row=r, column=2).alignment = Alignment(wrap_text=True, vertical="top")
        r += 1

    r += 1
    ws_info.merge_cells(start_row=r, start_column=1, end_row=r, end_column=4)
    ws_info.cell(row=r, column=1, value="Field Control Code Quick Reference").font = section_font
    ws_info.cell(row=r, column=1).fill = accent_fill
    ws_info.row_dimensions[r].height = 22
    r += 1

    for token, meaning in CONTROL_REFERENCE:
        ws_info.cell(row=r, column=1, value=token).font = bold_body
        ws_info.merge_cells(start_row=r, start_column=2, end_row=r, end_column=4)
        ws_info.cell(row=r, column=2, value=meaning).font = body_font
        ws_info.cell(row=r, column=2).alignment = Alignment(wrap_text=True, vertical="top")
        r += 1

    ws_info.column_dimensions["A"].width = 30
    ws_info.column_dimensions["B"].width = 38
    ws_info.column_dimensions["C"].width = 28
    ws_info.column_dimensions["D"].width = 28

    # ------------------------------------------------------------------
    # Sheet 3: Discipline Ideas (optional extra codes to copy into Field Codes)
    # ------------------------------------------------------------------
    ws_ideas = wb.create_sheet("More Code Ideas")
    idea_headers = ["Discipline"] + HEADERS
    ws_ideas.append(idea_headers)
    for col_idx in range(1, len(idea_headers) + 1):
        cell = ws_ideas.cell(row=1, column=col_idx)
        cell.font = header_font
        cell.fill = slate_fill
        cell.border = grid_border
    ws_ideas.row_dimensions[1].height = 24
    for row_idx, row in enumerate(EXTRA_DISCIPLINE_IDEAS, start=2):
        ws_ideas.append(with_auto_arc(row, code_column=1))
        for col_idx in range(1, len(idea_headers) + 1):
            cell = ws_ideas.cell(row=row_idx, column=col_idx)
            cell.font = bold_body if col_idx == 2 else (muted_font if col_idx == 1 else body_font)
            cell.border = grid_border
    ws_ideas.freeze_panes = "A2"
    for idx, width in enumerate([18] + col_widths, start=1):
        ws_ideas.column_dimensions[get_column_letter(idx)].width = width

    wb.save(out_path)


def build_csv(out_path: Path) -> None:
    with out_path.open("w", encoding="utf-8", newline="") as f:
        writer = csv.writer(f)
        writer.writerow(HEADERS)
        for row in STARTER_CODES:
            writer.writerow(with_auto_arc(row))


def main() -> None:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    build_workbook(OUT_DIR / "GoSurvey-Field-Code-Template.xlsx", google_sheets_mode=False)
    build_workbook(OUT_DIR / "GoSurvey-Field-Code-Template-Google-Sheets.xlsx", google_sheets_mode=True)
    build_csv(OUT_DIR / "GoSurvey-Field-Code-Template-Google-Sheets.csv")
    print(f"Generated Field-to-Finish templates in {OUT_DIR}")


if __name__ == "__main__":
    main()
