# A typed Z is the elevation itself

- Status: Accepted
- Date: 2026-12-16

## Context

`ELEV` is stored as the active UCS's origin Z, not as a separate setting. So a point typed as `x,y,z` with ELEV set went through the UCS transform and landed at `ELEV + z`. At ELEV 10, `LINE 0,0,5` started at 15, while the solid commands, which still read Z as a world elevation, put `CYLINDER 0,0,5 …` at 5. Fixing the solid commands to follow a tilted UCS (issue #1797) would have moved them onto the `ELEV + z` rule too. The owner decided that a hand-typed Z must win: "if elev is set at 10 but I hand type an elev at 5 it should go to 5. And that goes for all objects."

## Decision

A frame is **level** when its Z axis is world +Z, within 1e-6 (`ucs::IsLevel`). That covers World, ELEV, and any UCS only moved or turned in plan.

- **Level frame.** A typed Z is the absolute elevation. ELEV is only the default for a point typed without a Z. X and Y still go through the UCS.
- **Tilted frame.** Z is not an elevation, so all three typed numbers are UCS coordinates. Z is the distance along the UCS Z axis from the UCS origin.

`ucs::TypedPointToWorld` applies the rule and `ucs::WorldToTypedPoint` inverts it. Every readout that shows a point to be typed back uses the inverse: the dynamic-input boxes, the status-bar coordinates and ID. Relative entry (`@dx,dy,dz`) is unaffected, because a difference does not depend on where Z is measured from.

## Consequences

On a frame that is level only within the tolerance, the point is the in-plane `(x, y)` moved straight up or down to the typed elevation, so X and Y do not drift at survey elevations, and the readout inverts it exactly.

The rule applies at the shared point parser, the solid and pipe base-point parser, and every UCS command point prompt, including the direction points (X axis, XY plane, Z axis). A point is a point: at ELEV 10, `UCS ZA`, Enter for the origin, then `0,0,1` names elevation 1, below the origin, so the new Z axis points down. Type `0,0,11`, or leave the Z off, for an axis pointing up. 3DPOLY, FEATURELINE and MOVE/COPY on a level frame already read a typed Z as a world elevation, so they agree. Under a tilted UCS, 3DPOLY and FEATURELINE still read Z as a world elevation, which is a known difference.

A UCS whose origin was moved straight up with the UCS command is indistinguishable from ELEV. A typed Z there is also absolute, unlike AutoCAD, where it would be measured from the moved origin. For a survey drawing, where Z means elevation, this is the intended reading.
