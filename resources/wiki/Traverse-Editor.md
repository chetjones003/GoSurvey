# LSA Editor

Open **LSA Editor** from the Survey ribbon or type `LSAEDITOR` or `LSA EDITOR`. The aliases `LSA`, `TRAVERSE`, `TRAV`, and `TRAVERSEEDITOR` also open it.

## Importing raw data

Use **Import** or drop field files onto the editor. Raw imports append to the working session. Opening a saved session replaces it after you have a chance to save your edits.

After an import, a notice at the right end of the status bar names what came in and offers **Undo**.

Import a STAR*NET network into an empty session. Stations need no approximate coordinates (see [Networks](#networks)). The editor reports an error if an import would combine network observations with an existing session.

| Extension | Format |
|---|---|
| `.fbk` | Autodesk Field Book |
| `.dat` | MicroSurvey STAR*NET |
| `.rw5` | Carlson SurvCE / SurvPC and TDS raw data |
| `.jxl` or `.xml` | Trimble JobXML |

The **Raw source** tab shows each imported file as received. Double-click a source line number in the observation table to jump to that reading. Import errors include the reason and leave the existing observations in place.

For JobXML, the adjustment uses face readings when they are available, so edits to those readings affect the result. When the file supplies a mean turned angle without face readings, the editor uses the mean turned angle.

## Review and edit observations

- Select a setup to narrow the table. Expand or collapse its heading to show or hide its readings.
- Use the filters for legs, backsights, side shots, omitted shots, and suspect readings when those categories are present.
- The dots below readings show each shot's offset from the round mean. Each dashboard bar shows the larger spread from that setup's leg or backsight. Spread measures the difference between the highest and lowest readings in use after putting both faces on the same basis. The dashed line is the review limit. Click a bar to open the setup or a **Review** finding to locate its sight or reading.
- Edit a reading directly or select several shots to change their instrument height (**HI**), rod height (**HT**), prism constant (**PC**), or inclusion together. **Use** controls whether the shot contributes. **Use Z** controls whether its vertical measurement contributes to a 3D adjustment. A blank equipment field means the value was unspecified. Use **Undo** and **Redo** to reverse an edit.
- Use the **Stations** tab to review coordinates and set the start bearing, close a loop, or tie the end point. **Commands** provides text entry for the traverse and its measurements.

## Run and inspect an adjustment

1. Choose **2D** or **3D**, and review the instrument standard errors under **Settings**.
2. Select **Run adjustment** or press **F5**. **Auto-adjust** can rerun the calculation after edits once you have run an adjustment.
3. Review the fit and residuals. Double-click a residual to jump to its observations. The fit gauge compares the result with the expected range when there are enough independent measurements for the statistical test.
4. Use the plan to inspect sights and stations. **Ellipses** shows horizontal uncertainty and **Shifts** shows how far the adjustment moved each station. The plan labels any magnification of these graphics. **Replay** shows the station movement again.

### What counts as a check

Every measurement beyond the bare chain of legs is a check, on an open traverse, a closed loop, or a traverse tied to a
known end point:

- **Return shots**: backsight distances measured back along the leg before.
- **Tie points**: a point off the traverse shot from two or more setups under the same station name. A first backsight mark
  that was measured to counts as one of them.
- **Cross ties**: a side shot onto another station of the traverse.
- **A closing backsight**: a first backsight that is itself a station of the traverse, such as the last station of a loop.

The dashboard and the report list the checks found. With any of them present, the adjustment uses each reading on its own
and shows its residual, so a bust in a single return shot is flagged. With none, each leg is adjusted from its averaged
angle and distance. When a loop or linked traverse also has GPS vectors, return shots and ties are left out and the
result says so.

### Networks

A network needs control and measurements, but not coordinates for every station. Stations without coordinates get a
starting position from the angles, distances, azimuths and directions that reach them, and a starting elevation from
zenith angles and elevation differences. If nothing ties a station to the control, the adjustment stops and names it. Give
such a station approximate coordinates, or add a measurement to it. A station with no vertical measurement is adjusted in
position only, and the result names it. Two distances alone leave two possible positions, so
they also need an angle or a third distance.

## Command Text editor

![Commands tab showing hover help for a Face 2 backsight](images/lsa-editor-commands.png)

Use the **Commands** tab to enter or edit GoSurvey traverse commands. **Go to** jumps to an imported file, leg, side shot, or control point. Move the cursor to a line to see its fields in plain language below the editor. A raw shot shows the set, horizontal circle, slope distance, zenith, and any height, prism, or omission options on the line.

Type the start of a command to see completions, or use **Suggest** or **Ctrl+Space** at the cursor. Use the arrow keys to choose and **Enter** or **Tab** to insert. The hint under the editor names the field at the cursor and lists valid options where applicable. If a mistyped command has a clear match, the error banner offers a **Use** button to replace just that command word.

Hover over a command to see its syntax. Hover over a field or option to see what it controls, the field station name behind its ID, or the angle in degrees, minutes, and seconds. A dash in a raw shot's distance or zenith field means the reading was absent.

Put one directive on each line and separate its values with spaces. Start comments with `//`.
Header directives set up the job. Per-leg directives refer to the station occupied (**AT**) and
the station sighted (**TO**).

```
STATION 1 5000.0000 5000.0000 100.00
BEARING 0.0
LOOP ON
ERRORS 5.00 0.0200 2.00

STN 1 2
HANG REF 1 2 90.000000
HDIST 1 2 100.0000

STN 2 3
HANG 1 2 90.000000
HDIST 2 3 100.0000
```

| Directive | Meaning |
|---|---|
| `STATION <id> <e> <n> <z>` | The starting station's point number and coordinates |
| `NAME <id> <name>` | Original alphanumeric station name imported from a raw file (e.g. `KCP2`, `TP-1`) |
| `BEARING <deg>` | Reference orientation at the start station |
| `LOOP ON\|OFF` | Whether the traverse closes back to the start |
| `SCALE ON\|OFF [COMBINED\|GRID]` | Apply the drawing's ground→grid scale factor (REQ-401) |
| `ERRORS <angle-arcsec> <dist-const> <dist-ppm>` | Traverse-wide a-priori standard errors |
| `STN <at> <to> [SIDE \| CHECK [e n]]` | Declares a leg, or (with `SIDE`/`CHECK`) a side/check shot |
| `BS <at> <to> <deg>` | Backsight horizontal circle reading for a raw-observation leg or side shot |
| `BSF1` / `BSF2 <at> <to> <set> <hz> <sd> <va> [HI <hi>] [HT <ht>] [PC <pc>] [OFF]` | Raw Face-1 / Face-2 backsight check shots on a leg (`OFF` disables the shot without deleting it) |
| `F1` / `F2 <at> <to> <set> <hz> <sd> <va> [HI <hi>] [HT <ht>] [PC <pc>] [OFF]` | Raw Face-1 / Face-2 observation for set `<set>` on a leg or side/check shot, with optional instrument height (`HI`), rod height (`HT`), prism constant (`PC`), and disabled marker (`OFF`) |
| `HI <at> <to> <instrument>` | Instrument height alone (combined with per-shot `HT` during reduction without inventing a `0.0` target height) |
| `HEIGHTS <at> <to> <instrument> <target>` | Instrument and target heights above their stations |
| `HANG <from> <at> <to> <deg>` | Horizontal angle; `<from>` is informational (see below) |
| `HDIST` / `SDIST <at> <to> <dist>` | Horizontal / slope distance |
| `VANG <at> <to> <deg> [ZENITH\|ELEV]` | Vertical angle (zenith assumed if omitted) |
| `DESC <at> <to> <text>` | Station description |
| `PRISM <at> <to> <constant> <error>` | EDM prism constant correction and its a-priori error |
| `POLE <at> <to> <error>` | Pole centering a-priori error |
| `TSERR <at> <to> <arcsec> <dist-const> <dist-ppm>` | This leg's own equipment spec, overriding `ERRORS` |
| `EDIF <from> <to> <diff> [error]` | Elevation difference in a network |
| `LEVEL <from> <to> <diff> [error]` | The same, measured with a level: with no error given it uses the **level run** setting |

`HANG`'s `<from>` token has no effect on the computed bearing (that is always the start bearing
plus the running sum of turned angles) — it is informational, matching what the instrument's
backsight actually was, and GoSurvey fills it in for you whenever it regenerates this text. The
first leg has no modeled backsight station, so that slot always round-trips as the literal `REF`.

`PRISM`'s and `POLE`'s error values, and `TSERR`'s distance terms, only matter to the least-squares
adjustment — they describe how much to trust a measurement, not how to correct one (except for
`PRISM`'s constant, which is a real correction applied before reduction). A prism's rated accuracy
or a pole's centering error combine with the leg's own distance standard error in quadrature,
the same way a real adjustment package (StarNet, SALSA) treats them: a leg you trust less absorbs
more of a loop's misclosure, not less.

Settings the text has no line for (centering, zenith and level errors, refraction, iterations) stay
as they are when you edit the text.

The editor marks a malformed line with its line number and reason. Use **Jump to line** to go straight to it, then fix the line before saving or adjusting.

## Saving and reloading

Use **Save** or **Save As** to keep the observations, settings, and original imported files in a `.gstrav` session. Open it through **File** to resume work. Run the adjustment again to regenerate the results. A session saved inside the active writable GoSurvey Project is tracked as a project file.

## Committing to the drawing

After checking the result, select **Accept**, then **Commit to drawing**. Each mark becomes one survey point, with its field name as the description. Use drawing Undo to reverse the commit.

## Reports

The **Results** tab contains the report, adjusted coordinates, and residuals. Export the report as TXT, RTF, or PDF.

## Related

[[Survey Points]] · [[Coordinate Alignment]] · [[Inquiry Commands]] · [[Import and Export]]
