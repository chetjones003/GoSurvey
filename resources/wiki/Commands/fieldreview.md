# FIELDREVIEW

**Command:** `FIELDREVIEW` — aliases: `F2FREVIEW`
**Category overview:** [[Field to Finish]]

Toggles the dockable **Field Review** QA panel (two-column layout with findings on the left and the inspector + anchored actions on the right; auto-hides a docked **Properties** panel when opened to keep canvas room). Reviews the active drawing for:

- Unknown raw field codes
- Unclosed `BEG` line strings
- Segments exceeding the max length threshold
- Duplicate shots within horizontal tolerance
- Elevation jumps along line strings
- TIN surface elevation spikes on linked Field-to-Finish surfaces
- Arcs drawn without `PC` / `PT` codes, with the farthest shot from the circle: accept each one or keep its shots straight
- Squared buildings with largest corner move and per-corner residuals (accept or keep as surveyed), plus out-of-square corners outside tolerance left unsquared
- Utility structure inverts above rim and gravity pipes with reverse slope, flat slope, or missing inverts

Click any finding on the left to zoom to it, apply a one-click **Suggested fix** or edit its **Raw code** / **Elevation** on the right, dismiss intentional field conditions (persisted with the drawing), or adjust unit-aware tolerances in the **Thresholds** drawer.

---

## Related

- [[Field to Finish]]
- [[Survey Points]]
- [[Command Reference]]
