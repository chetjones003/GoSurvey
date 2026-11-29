# 3DROTATE

**Command:** `3DROTATE`
**Category overview:** [[Modify Tools]]

Rotates the selected objects with an on-screen 3D gizmo. Works in model space only.

### Workflow

1. **Select objects**, then press **Enter**. Ctrl+click picks a solid's face, edge or vertex.
2. **Base point**: click, snap, or type `X,Y[,Z]`. **Enter** uses the centre of the selection.
3. **Gizmo**: click a ring (X red, Y green, Z blue) to turn about that UCS axis, then click to place or type an angle in degrees.

**Esc** cancels at any step.

A hatch turned out of plan keeps its pattern in its own plane (see HATCH in [[Drawing Tools]]).
TEXT, MTEXT, tables, linear and aligned dimensions and a multileader's label stand up in their own
plane, as in AutoCAD; angular dimensions stay in plan and the command line names them.

---

## Related

- [[Modify Tools]]
- [[Command Reference]]
