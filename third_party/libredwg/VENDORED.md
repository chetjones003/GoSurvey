# libredwg — GoSurvey's own copy, built from source

- Upstream: https://github.com/LibreDWG/libredwg
- Base: tag `0.14` (commit d9468ae948b8f07a08efa756c19f8916052358c0)
- Decision: D-2026-09-30-d / ADR-041 (h). GoSurvey maintains this copy: it is upstream's library
  plus the changes listed below. REQ-170 / ADR-041. Product licence is GPL-3.0-or-later because of
  this dependency; this directory is the corresponding source.

## What is here
- `src/`, `include/` — every file upstream tracks under those two directories at the base tag
  (the codepage tables `src/codepages/` included), plus `src/config.h`: the header upstream's CMake
  generates for MSVC x64 (`-DLIBREDWG_LIBONLY=ON -DLIBREDWG_DISABLE_JSON=ON
  -DLIBREDWG_DISABLE_WRITE=OFF -DBUILD_SHARED_LIBS=OFF`), committed so nothing is configured.
- `programs/my_stat.h`, the one upstream header outside `src/` the library includes (from `dwg.c`).
- `COPYING`, `AUTHORS`, `README`, `NEWS` from upstream.
- Not copied: upstream's `test/`, `examples/`, `doc/`, the rest of `programs/`, `bindings/` and
  build system.
  GoSurvey builds only the library (upstream's library-only sources and flags; 0.14 adds
  `logging.c`, `decode2.c`, `encode2.c`). `cmake/ThirdParty.cmake` links the committed
  `third_party/prebuilt/win-x64/libredwg.lib`, so a change here takes effect only once that file is
  rebuilt and committed with it (see "Rebuilding the prebuilt library" below).
  `src/out_dxfb.c` (binary DXF *writing*) is left out of the build: nothing calls
  `dwg_write_dxfb`, and it was the slowest file in the whole build (~107 s). Add it back
  to the source list if GoSurvey ever writes binary DXF.

## GoSurvey's changes to upstream
Each change is its own commit. Keep this list current.

| # | Files | What and why | Offered upstream |
|---|-------|--------------|------------------|
| 1 | `src/dwg2.spec` (GEODATA) | The R2000–R2007 (class version 1) GEODATA layout read a second `unknown_b` bit after `zero2` that AutoCAD does not write, so LibreDWG misread AutoCAD's GEODATA and AutoCAD refused one LibreDWG wrote (`eDwgCRCDoesNotMatch`). Found by decoding an AutoCAD-saved R2000 GEODATA bit by bit (REQ-362 item 3, TASK-299). | not yet |
| 2 | `src/encode.c` (`in_postprocess_SEQEND`) | INSERT attribute chains: use `absolute_ref` when rebuilding `first_attrib`/`last_attrib`, not `handleref.value` after offset encoding (issue #606). | not yet |
| 3 | `src/dwg_api.c` (`dwg_add_ATTRIB`) | Re-resolve INSERT `Dwg_Object*` after `API_ADD_ENTITY` may grow `dwg->object[]` (issue #605 heap corruption on 3+ attribs). | not yet |
| 4 | `src/dwg_api.c`, `include/dwg_api.h` | `dwg_add_MLEADERSTYLE`, `dwg_add_MULTILEADER`, `dwg_add_MULTILEADER_branches` for R2010+ native multileader DWG export (issue #619). | not yet |
| 5 | `src/objects.in`, `src/objects.c`, `src/dwg.c` | MLEADERSTYLE marked STABLE; dictionary lookup uses `description` as style name (issue #619). | not yet |
| 6 | GoSurvey `CMakeLists.txt` (`DEBUG_CLASSES`) | Keep `ACAD_MATERIAL` / MATERIAL objects on DWG encode (REQ-372 export); upstream `fixup_NOD` strips them by default. | not yet |
| 7 | `src/dwg_api.c` (`dwg_add_POLYLINE_PFACE`) | Last face vertex `prev_entity` links to the previous owned vertex, not `handle-1` (issue #663). | not yet |
| 8 | `src/out_dxf.c`, `src/common.h`, `src/dwg_spec_shared.h`, `src/dwg.spec` | `dwg_convert_SAB_to_SAT1` reads **ASM BinaryFile** (ShapeManager) streams: **15-byte** ASM magic skip (`BinaryFile4`), RecordTable→SAT `$` remap (tag 12), `body` record boundary, `num_blocks` fix, SAB tag-4/21 plain ints, drop dangling `encr_sat_data` alias; `free_3dsolid` off-by-one (`i < num_blocks`); `CAN_ACIS_IN_DS_DATA` (REQ-320 increment 2, TASK-734, issue #786). | not yet |
| 9 | `src/acds.spec` | AcDs ACIS/ASM records bind to their `3DSOLID` through the index — `datidx` slot (`segment + 48 + offset`: size, 1, `RLL` handle, `RL` local offset) and record (`segment + objdata_algn_offset * 16 + local offset`: `RL` length, bytes) — instead of handing the n-th blob found in the section to the n-th pending handle, which gave 27 of 89 solids in a Plant 3D drawing a neighbour's body. Records of other schemas (preview PNGs) and non-3DSOLID handles are skipped (D-2026-10-08-a, issue #786). | not yet |
| 10 | `src/out_dxf.c` (`SAT_boolean`) | The face logical counter (sense / sides / containment) resets at every record identifier; it used to carry from one face to the next when records with no logicals sat between them, naming a `forward single` face `out forward` (issue #786). | not yet |
| 11 | `src/out_dxf.c` (`SAB_RD1`) | SAB → SAT writes doubles with `%.17g` (exact round trip), not `%g`'s six digits, which made full-circle edges read back as 6.28318 and closed solids fail exact closure checks (issue #786). | not yet |
| 12 | `src/decode.c`, `src/decode_r2007.c` (class section) | The class record's `dwg_version` / `maint_version` are read as `BL` (as the R13–R2000 reader and `Dwg_Class` already have them), not `BS`: a value ≥ 256 mis-framed every later class, so R2018 Plant 3D classes lost their entity flag and decoded as objects (D-2026-10-08-b, issue #786). The encoder still writes `BS`, identical for values < 256. | not yet |
| 13 | `src/bits.c`, `src/bits.h`, `src/encode.c` | Correct R2007+ UMC variable-length integer output and distinguish zero-terminated TU strings from length-delimited TU strings; encode length-delimited class names without a null terminator. These low-level encodings are used by the R2018 writer and are validated by AutoCAD-authored controls (TASK-1013). | not yet |
| 14 | `include/dwg.h`, `src/acds.spec`, `src/decode.c`, `src/free.c` | Preserve decompressed AcDs payload bytes when a segment schema is not modeled, and release that retained data with the drawing. This keeps unsupported AcDs schemas intact through read/write instead of silently dropping them (TASK-1013). | not yet |
| 15 | `src/encode.c`, `src/header.spec`, `src/header_variables.spec`, `src/dwg_api.c`, `src/enc_macros.h` | R2007+ writer correctness for GoSurvey-created documents, verified by AutoCAD Core Console: emit the R2018 section/page map, encrypted header copy and CRCs in AutoCAD-compatible order; preserve object-record tail bits and stable PLACEHOLDER/LAYOUT type codes; initialize target-version header defaults. These changes are coupled to producing an AutoCAD-readable R2018 file (TASK-1013). | not yet |
| 16 | `src/encode.c` | Terminate R2004+ CLASSES sections with eight reserved zero bytes, as AutoCAD does. The legacy four-byte `0x0DCA` trailer causes AutoCAD to reject otherwise valid exports with `eDwgCRCDoesNotMatch` (issue #993 for R2010+, issue #1996 for R2004). | not yet |
| 17 | `src/dwg2.spec`, `src/dwg_api.c` | R2010+ MULTILEADER: gate the legacy arrowhead array to R2007 and earlier only; R2018 stores block-label count immediately after `is_annotative`. Initialize `num_arrowheads` / `num_blocklabels` in `dwg_add_MULTILEADER_branches`. Regression tests round-trip AutoCAD R2018 control and Rapides export (issue #993, REQ-479). | done in-tree |
| 18 | `src/dwg_api.c` (`dwg_add_MLEADERSTYLE`, `dwg_add_MULTILEADER_branches`, `dwg_set_class_app`, `dwg_mleader_proxy_gfx`) and `src/dwg2.spec` (MULTILEADER) | Native multileaders AutoCAD accepts (issue #1010, decision D-2026-10-29-b): ByBlock linetype and lineweight on style, entity and leader lines; AutoCAD class application names and proxy flags for MLEADERSTYLE and MULTILEADER; an AutoCAD-style preview block; the arrowhead count and four R2010+ fields (`is_neg_textdir`, `ipe_alignment`, `justification`, `scale_factor`) that the spec omitted and that shifted every later bit. Found by decoding an AutoCAD-authored R2018 MULTILEADER and comparing bit positions. | not yet |

| 19 | `src/bits.c`, `src/encode.c` | Opaque partial bytes use MSB-first packing on both read and write. The previous LSB-first tail corrupted final Civil group/style handles. Covered at all eight alignments and all partial-byte lengths. | not yet |
| 20 | `src/dwg_api.c` (ATTRIB/ATTDEF) | Set valid width/content-type defaults and flags; ATTRIBs belong to their INSERT, whose R2004+ attribute vector owns them with handle code 3. Preserve the referenced block, fix previous-attribute links, and re-resolve object pointers after adding SEQEND. AutoCAD otherwise erases orphaned attributes. | not yet |
| 21 | `src/dwg.spec` (ATTRIB) | Remove the non-existent binary `keep_duplicate_records` byte from ATTRIB; ATTDEF retains it. A native AutoCAD R2018 control failed decoding with error 64, and rewrites gained eight bits in the attribute body. The native control and GoSurvey's one-point export now open in AutoCAD with AUDIT reporting zero errors. Regression checks both class boundaries. | not yet |
| 22 | `src/dwg_api.c` (POLYLINE_PFACE) | Re-resolve the polyface object after adding vertices/faces, which can relocate the object array. Prevents a stale-pointer crash while exporting the baseline TIN. | not yet |
| 23 | `src/bits.c` (BOT), `src/decode_r2007.c`, `src/encode.c` (section strings) | Preserve custom-class type IDs outside the compact one-byte window and full-width section string-size footers. Keep class-section reserved fields zero. Regression coverage includes the supplied Civil class inventory and same-version raw records. | not yet |
| 24 | `src/dwg.spec` (ATTRIB, ATTDEF DXF output) | ATTRIB writes the `AcDbXrecord` marker, its 280 and the 70 MText flag only for a multiline attribute, and the R2010+ 280 class version first, as AutoCAD does; on a single-line ATTRIB AutoCAD read them as a truncated embedded MTEXT and discarded the whole DXF ("Premature end of object"). ATTDEF group 70 is the attribute flags, not `mtext_type`, which made every definition invisible. Verified by AutoCAD 2026 Core Console against its own DXFOUT. | not yet |
| 25 | `src/out_dxf.c` (`dxf_CMC`), `src/dwg.spec` (LAYER), `src/dwg.c`, `include/dwg.h` (`dwg_find_nearest_color_index`) | A true color writes group 62 as the nearest ACI (negative for an off layer) and group 420 as the 24-bit RGB without the DWG method byte. It wrote 62 = 0 (ByBlock) and the raw color word, which AutoCAD's AUDIT reports as "Color Out of Range". | not yet |
| 26 | `include/dwg.h`, `src/dwg2.spec`, `src/dwg_spec_shared.h`, `src/dynapi.c` | Decode and encode native R2010+ table placement and linked table data. Correct the R2013+ field gate, column and row records, cell styles, and inline UTF-16 values. Check compact table arrays against their serialized minimum sizes. Regression uses an AutoCAD-generated R2018 table (issue #1788). | not yet |

| 27 | `src/dwg.c` | Keep the first index entry for duplicate handle keys, matching the linear lookup's result. Retain duplicate references for ownership without disabling fast lookup for the rest of a DWG export. | not yet |
| 28 | `src/out_dxf.c` (`dxf_TABLESTYLE_flat`), `src/dwg2.spec` (TABLESTYLE), `src/dwg.spec` (MTEXT) | DXF output AutoCAD's AUDIT accepts (issue #1787). An R2010+ TABLESTYLE is written in the classic flat `AcDbTableStyle` layout AutoCAD's own R2018 DXFOUT uses, one block each for the data, title and header cell styles (ids 3, 1, 2; a missing one, and a cell's unset text style, height, alignment, text color or borders, falls back to the table's base cell style; one border record may cover several borders through its index mask), with a true color's RGB in groups 420–427 after its ACI, instead of the TABLEFORMAT / CELLSTYLE blocks. MTEXT writes its `101 Embedded Object` block only when it has columns, and its extrusion (210) and X direction (11) after the style and only when not the default. AUDIT of the same drawing went from 30 errors to 0 in AutoCAD 2025 Core Console, and the table styles match its DXFOUT group for group. The binary writer `out_dxfb.c`, not built, still has the old TABLESTYLE layout. | not yet |
| 29 | `src/in_dxf.c` (`add_TABLESTYLE`, `TABLESTYLE` defaults) | Read the classic flat `AcDbTableStyle` per-cell true colors (420–427), preserve ByLayer (`0xc0`) / ByBlock (`0xc1`) / ACI (`0xc3`) / true color (`0xc2`) methods on cell text, fill and border colors, store border lineweights (274–279) as signed hundredths of mm directly instead of converting to a 5-bit entity index, initialize all 6 default borders with ByLayer, resolve UTF-16LE R2007+ `STYLE` names by scanning `DWG_TYPE_STYLE` when `dwg_find_tablehandle_silent` misses under `DWG_OPTS_INDXF`, and keep reading when a referenced text style is missing (issue #1858). | not yet |
| 30 | `src/common_entity_data.spec`, `src/in_dxf.c`, `include/dwg.h` (comments) | Entity transparency: AutoCAD marks a set value with type 2 and stores opacity (255 = opaque). DXF group 440 is written as that whole number, not its low byte, for ByBlock too, and read back the same way. It was written only for type 3, which AutoCAD never uses. Checked against an AutoCAD 2026 drawing (issue #1957). | not yet |

| 31 | `src/encode.c` | Preserve the supplied R2018 handle-stream length when writing a newly authored opaque entity or object. Compute trailing byte padding separately so the reader starts the handle stream at the same bit as the author. | not yet |
| 32 | `src/enc_macros.h` (`START_HANDLE_STREAM`) | Widen R2007+ object string-stream footer size from 15-bit `RS` to `RL` (`0x8000` flag) whenever the string stream exceeds `0x7fff` bits, matching `bit_write_RL` / `decode_r2007.c`. Without this, Civil 3D `AEC_DISP_REPS` dictionaries with >65,535-bit string streams fail to open in Civil 3D (`ErrorStatus=53`). | not yet |

## Rebuilding the prebuilt library
`third_party/prebuilt/win-x64/libredwg.lib` is a Release, `/MD` static library built from `src/` with
MSVC x64 and archived with `llvm-lib`, using the recipe `cmake/ThirdParty.cmake` had before the
switch to prebuilt libraries (commit d1284d23): C99, `/w /utf-8`, definitions
`_CRT_NONSTDC_NO_WARNINGS _CRT_SECURE_NO_WARNINGS DEBUG_CLASSES`, include directories `src/` and
`include/`, and the sources `bits.c codepages.c common.c logging.c classes.c objects.c decode.c
decode2.c decode_r11.c decode_r2007.c dwg.c hash.c dwg_api.c dynapi.c dxfclasses.c free.c geom.c
out_dxf.c encode.c encode2.c in_dxf.c reedsolomon.c print.c`. Commit the rebuilt `.lib` with the
source change: unlike GoSurvey's own prebuilt app libraries, which live on a GitHub release, this one
is tracked in git.

## Moving to a newer upstream release
A recorded decision (ADR-041 (h)). Replace `src/` and `include/` with the new tag's tracked files,
regenerate `src/config.h` with upstream's CMake using the flags above, re-apply every change in the
table, update the version in `CMakeLists.txt` (`GOSURVEY_LIBREDWG_VERSION`), then rebuild and run
ctest (the `[libredwg]` / `[dwg]` / `[dxf]` cases exercise the codec).
