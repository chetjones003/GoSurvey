# F2FREBUILD

**Command:** `F2FREBUILD` — aliases: `FIELDTOFINISH`
**Category overview:** [[Field to Finish]]

Rebuilds all live Field-to-Finish 3D polylines, managed block symbols, and point styling/descriptions from the drawing's survey point raw codes, even if automatic rebuild is disabled.

Preserves stable entity IDs (`EntityAttributes::id`) across rebuilds so linked surface breaklines and labels stay attached. Detached objects (`F2FDETACH`) are left untouched until `F2FRELINK` is run.

---

## Related

- [[Field to Finish]]
- [[Survey Points]]
- [[Command Reference]]
