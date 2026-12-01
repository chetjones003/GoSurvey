# BLOCK


![BLOCK command overview](wiki-img:commands/block.png)
**Command:** `BLOCK`
**Category overview:** [[Import and Export]]

Define a block from the selection: BLOCK <name>, <x>, <y>[, CONVERT|DELETE|RETAIN][, <z>]

| Mode | Selected objects | Block reference |
| --- | --- | --- |
| `CONVERT` (default) | Replaced by the reference | Inserted at the base point |
| `DELETE` | Erased | Not inserted |
| `RETAIN` | Kept | Not inserted |

Leaving the mode out or blank means `CONVERT`, so `BLOCK A,0,0,,5` converts with a base-point Z
of 5. Any other mode is refused and the drawing is not changed.

See [[Import and Export]] for related tools and workflows.

---

## Related

- [[Import and Export]]
- [[Command Reference]]