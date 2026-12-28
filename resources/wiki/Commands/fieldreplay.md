# FIELDREPLAY — Field Day Replay Timeline

**Aliases:** `REPLAY`, `DAYREPLAY`

**Ribbon:** Survey → Field-to-Finish → **Field Replay**

Plays back the crew's field day in chronological shot order so you can spot out-of-sequence point numbers, setup moves, and idle gaps at a glance.

## Timestamp sources
Shot timestamps (`capturedAtIso`), capture order (`shotOrder`), and instrument setup numbers (`setupNumber`) are persisted on every `SurveyPoint` (surviving `.gs` save/reopen and project point databases) and automatically feed `FIELDPHOTOS` EXIF timestamp tie-breaking:

- **RW5 (`IMPORTRW5`):** Reads `JB` job dates, `G0` GNSS timestamps, inline `DT`/`TM`/`TS` fields, and `--` date/time comment notes on setups, control points, total-station shots, and GNSS shots.
- **Trimble JobXML (`.jxl`):** Reads `TimeStamp` attributes on `<PointRecord>` entries and carries them through `CommitTraverseToDrawing`.
- **CSV (`IMPORTPOINTS`):** Reads an optional `Timestamp`, `DateTime`, or `Date` + `Time` column (or auto-detects a trailing date-time cell) and records file row order.
- **Untimestamped drawings:** Fall back cleanly to raw-file / import capture order so every survey can still be replayed.

## Controls & viewport behavior
- **Transport & speed:** Play/Pause, First/Prev/Next/Last, and shot-paced speed (`0.5/s` to `25/s`) so lunch breaks never stall playback.
- **Timeline scrubber:** Scales to real elapsed time when timestamps exist, highlighting gaps (`>= 15 min`, such as lunch or travel) as amber bands, setup moves in purple with `S1`/`S2` ticks, and out-of-sequence point IDs as coral ticks with a quick-jump badge.
- **Crew trail & highlight:** Hides future shots (or dims them with **Ghost future**), draws the crew travel path with an age gradient (breaking across gaps and setup moves), highlights the latest shot with a beacon ring, and displays a live viewport HUD readout.
- **Setup filter & click-to-jump:** Filter playback to any single instrument setup or GNSS group, and click any visible shot in the viewport to jump the timeline straight to it. Closing the dock restores the full drawing untouched.
