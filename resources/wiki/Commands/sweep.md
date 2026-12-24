# SWEEP


![SWEEP command overview](wiki-img:commands/sweep.png)
**Command:** `SWEEP` — aliases: `SWP`
**Category overview:** [[Drawing Tools]]

Sweep a closed profile along a line, arc or open polyline path (T twist, A path-alignment)

- The middle of the profile rides on the path. The profile turns to stay square to it, through every bend, however
  slight.
- `A N` carries the profile along without turning it, arcs and corners included. A path that comes back through
  the profile's plane is refused, because the solid would overlap itself. Along an arc this differs from
  AutoCAD, whose *Alignment: No* skips only the first turn and then follows the curve.
- `T` twists the profile. The twisted sides run straight from end to end, so the solid holds less than a true twist
  (a third less at 90°). SWEEP says so when it builds one.

Arcs in the profile stay true arcs. An arc that curves inward, or any arc on a path with a sharp corner, is
refused with a message, unless the profile is carried with `A N`. A closed path must be level: one that climbs brings
the profile back turned, and is refused.

See [[Drawing Tools]] for related tools and workflows.

---

## Related

- [[Drawing Tools]]
- [[Command Reference]]