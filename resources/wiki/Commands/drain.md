# DRAIN

**Command:** `DRAIN`
**Category overview:** [[Point Groups and Surfaces]]

Places a drain: a point the finished grade must meet at its rim. In [[Commands/gradingoptimize]] a
drain with a Fixed rim acts like a lock: the grade under it, at the bottom of any sump, is held at the
rim, and the member it sits on can only tilt about it. Water that reaches a drain runs away, so the
ponding check never counts it as standing water.

| Usage | Effect |
|---|---|
| `DRAIN <name>, <x>, <y>` | Place a drain with a Free rim, or move an existing one |
| `DRAIN <name>[, <x>, <y>], Rim <elev>` | Fix the rim at that elevation |
| `DRAIN <name>[, <x>, <y>], Range <low> <high>` | Let the rim follow the grade, but only within the range |
| `DRAIN <name>[, <x>, <y>], Rim Free` | Let the rim follow the grade anywhere |
| `DRAIN <name>[, <x>, <y>], Sump <depth> <radius>` | Sink the grading group that deep at the drain, back up to the grade at the radius |
| `DRAIN <name>, Sump None` | Remove the sump, so the rim meets the grade |
| `DRAIN <name>` | Show one drain |
| `DRAIN <name>, Remove` | Remove it |
| `DRAIN List` | List every drain |

Coordinates are typed in the drawing's coordinates; elevations and the sump are in feet. An edit
keeps whatever it does not name, and names match without regard to case. Each change is one undo
step, and drains are saved with the drawing. A drain cannot be named `List`.

### Sumps

A sump is part of the grading group's surface: the group dips to the sump depth at the drain and
climbs back to the grade at the radius. So [[Commands/volumes]], the 3D view and Grading
Optimization all count its cut. A feature line through the sump, or a vertex at the drain, sinks
with it. Adding, moving, resizing or removing a sump rebuilds every grading
group under it, in the same undo step. If a group cannot be rebuilt with the sump, nothing changes
and DRAIN says which group. A group that is a data shortcut is rebuilt in its source drawing.

In the drawing a drain shows as a grate symbol with its name and rim beside it, a ring when it has
a sump, and a padlock when its rim is Fixed.

---

## Related

- [[Commands/gradingoptimize]]
- [[Commands/gradinggroup]]
- [[Point Groups and Surfaces]]
- [[Command Reference]]
