# DRAIN

**Command:** `DRAIN`
**Category overview:** [[Point Groups and Surfaces]]

Places a drain: a point the finished grade must meet at its rim. In [[Commands/gradingoptimize]] a
drain with a Fixed rim is a lock: the group member it sits on stays where it is.

| Usage | Effect |
|---|---|
| `DRAIN <name>, <x>, <y>` | Place a drain with a Free rim, or move an existing one |
| `DRAIN <name>[, <x>, <y>], Rim <elev>` | Fix the rim at that elevation |
| `DRAIN <name>[, <x>, <y>], Range <low> <high>` | Let the rim follow the grade, but only within the range |
| `DRAIN <name>[, <x>, <y>], Rim Free` | Let the rim follow the grade anywhere |
| `DRAIN <name>[, <x>, <y>], Sump <depth> <radius>` | Sink the grade that far below its surroundings, out to the radius |
| `DRAIN <name>, Sump None` | Remove the sump, so the rim meets the grade |
| `DRAIN <name>` | Show one drain |
| `DRAIN <name>, Remove` | Remove it |
| `DRAIN List` | List every drain |

Coordinates are typed in the drawing's coordinates; elevations and the sump are in feet. An edit
keeps whatever it does not name, and names match without regard to case. Each change is one undo
step, and drains are saved with the drawing.

In the drawing a drain shows as a grate symbol with its name and rim beside it, a ring when it has
a sump, and a padlock when its rim is Fixed.

---

## Related

- [[Commands/gradingoptimize]]
- [[Commands/gradinggroup]]
- [[Point Groups and Surfaces]]
- [[Command Reference]]
