# GRADINGOPTIMIZE

**Command:** `GRADINGOPTIMIZE`
**Ribbon:** Home > Optimize > Grading Optimization
**Category overview:** [[Point Groups and Surfaces]]

Raises or lowers a whole grading group so its earthwork balances, or reaches a net volume you set.

Every member of the group moves by the same amount. Plan positions, footprints and the source
gradings do not change. Only the area where the group and the ground overlap counts.

## The dialog

Typing `GRADINGOPTIMIZE`, or clicking the ribbon button, opens the dialog.

1. Pick the **Ground surface** and the **Grading group**.
2. Choose **Balance cut and fill**, or **Target net volume** and enter it in cubic yards. Net is
   fill minus cut, so a positive target brings material in.
3. Click **Preview**. The dialog shows how far the group moves and the cut, fill and net that
   result. Nothing in the drawing changes yet.
4. Click **Apply** to move the group. One undo puts it back.

Changing any input clears the preview, so Apply always uses what you last saw.

## Typed form

| Usage | Effect |
|---|---|
| `GRADINGOPTIMIZE <ground>, <group>` | Balance cut and fill |
| `GRADINGOPTIMIZE <ground>, <group>, <net yd3>` | Reach that net volume |
| `GRADINGOPTIMIZE <ground>, <group>[, <net yd3>], Preview` | Report the move without making it |

The target is met within 0.01 yd3. GoSurvey refuses, and changes nothing, when the group is not
built, the two surfaces do not overlap, or no elevation change reaches the target. A read-only
drawing accepts only `Preview`.

Re-adding a member, or rebuilding a grading and re-adding it, brings back that member's own
elevations. Run the optimization again afterwards to move the whole group together.

---

## Related

- [[Commands/gradinggroup]]
- [[Commands/volumes]]
- [[Point Groups and Surfaces]]
- [[Command Reference]]
