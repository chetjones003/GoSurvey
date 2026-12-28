# GRADINGRULE

**Command:** `GRADINGRULE`
**Category overview:** [[Point Groups and Surfaces]]

Sets the rules [[Commands/gradingoptimize]] judges a grading group's answer by. A **Must** rule
comes first; a **Should** rule is kept when it can be without breaking a Must rule. New rules are Must.

| Usage | Effect |
|---|---|
| `GRADINGRULE <group>` or `GRADINGRULE <group>, List` | List the rules, numbered |
| `GRADINGRULE <group>, <rule>[, Should]` | Add a rule |
| `GRADINGRULE <group>, Must, <n>` / `Should, <n>` | Change a rule's strength |
| `GRADINGRULE <group>, Remove, <n>` | Remove a rule |

**New rule…** on the **Rules** tab of the Grading Optimization window does the same without typing. A rule about a
place asks you to click it after **Add**.

## Rules

A member is named by its feature line: a grading's daylight line, an infill's boundary, or a
grading's baseline. Points are typed in drawing coordinates. Slopes and grades are in percent.

| Rule | Holds when |
|---|---|
| `Slope, <member>, <min %>, <max %>` | Every triangle of the member slopes within the range |
| `Fall, <member>, <x>, <y>[, <deg>]` or `Fall, <member>, <drain>[, <deg>]` | The member falls toward the point or drain, within 30 degrees unless you set another |
| `Elevation, <x>, <y>, <z>` | The grade at the point is z |
| `Range, <x>, <y>, <low>, <high>` | The grade at the point is within the range |
| `Below, <member>, <other>, <ft>[, <x>, <y>, <other x>, <other y>]` | The member sits at least that far below the other, where they are closest or between the two points. Refused when the two are one feature, since they move together |
| `Depth, <member>, <ft>` | The member cuts or fills no deeper than that |
| `Grade, <feature line>, <max %>` | No segment of the line is steeper than that |
| `Cross, <feature line>, <max %>` | The grade square to the line is no steeper than that on either side. Each side is measured by itself over the first 1 ft, at the ends of every segment and at least every 5 ft along it |
| `Same, <x1>, <y1>, <x2>, <y2>` | The grade is the same at both points |
| `Drain` | No low area on the group holds water. Water that reaches a [[Commands/drain]] drains away |
| `Flow, <member>` | Water from every part of the member reaches a drain or a marked outlet ([[Commands/gradinggroup]]). Measured as the share of its area that drains nowhere |
| `Valley[, <min %>]` | Every valley line the Drainage regrade drew falls at least that much, 0.5% unless you set another. It also sets the least fall the regrade gives every flow path. A Drainage run judges a Must Valley rule at 0.5% until you add your own |

A Fall rule lets its member tilt even when its mode is Auto and it is drawn flat. Must rules can
still break when nothing meets them all; the optimizer then picks the answer that breaks the fewest,
by the least. A group starts with one rule, Must drain. A drain with a range on the group adds a Must rule that
its rim stays in range, and a drain with a Fixed rim adds one that the grade meets its rim.

GRADINGOPTIMIZE reports every broken rule with how far off it is, then a tally. A broken rule does
not stop Apply. Rules are one undo step per change and are saved with the group.

---

## Related

- [[Commands/gradingoptimize]]
- [[Commands/gradinggroup]]
- [[Commands/drain]]
- [[Command Reference]]
