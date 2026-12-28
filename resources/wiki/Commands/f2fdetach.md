# F2FDETACH

**Command:** `F2FDETACH`
**Category overview:** [[Field to Finish]]

Detaches the currently selected Field-to-Finish polylines, block symbols or arc labels so they become ordinary editable CAD geometry.

Detaching a polyline also detaches the labels on its automatic arcs. Detaching clears the entity's `fieldToFinishKey` and records it in the drawing's detached list so subsequent rebuilds will not overwrite or duplicate your drafted edits. Run `F2FRELINK` to restore live Field-to-Finish ownership.

---

## Related

- [[Field to Finish]]
- [[Command Reference]]
