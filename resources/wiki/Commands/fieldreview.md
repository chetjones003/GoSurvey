# FIELDREVIEW

**Command:** `FIELDREVIEW` — aliases: `F2FREVIEW`
**Category overview:** [[Field to Finish]]

Toggles the dockable **Field Review** QA panel. Reviews the active drawing for:

- Unknown raw field codes
- Unclosed `BEG` line strings
- Segments exceeding the max length threshold
- Duplicate shots within horizontal tolerance
- Elevation jumps along line strings
- TIN surface elevation spikes on linked Field-to-Finish surfaces
- Arcs drawn without `PC` / `PT` codes, with the farthest shot from the circle: accept each one or keep its shots straight
- Squared buildings with largest corner move and per-corner residuals (accept or keep as surveyed), plus out-of-square corners outside tolerance left unsquared
- Utility structure inverts above rim and gravity pipes with reverse slope, flat slope, or missing inverts

Click any finding to zoom to it, edit its **Raw code** or **Elevation** inline via the **Quick Fix** bar, dismiss intentional field conditions (persisted with the drawing), or adjust unit-aware thresholds.

---

## Related

- [[Field to Finish]]
- [[Survey Points]]
- [[Command Reference]]
