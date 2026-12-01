# BLOCKREDEF

**Command:** `BLOCKREDEF` — aliases: `REDEFINE`
**Category overview:** [[Import and Export]]

Replaces a block definition's content with the current selection, about a new base point.

`BLOCKREDEF <name>, <baseX>, <baseY>[, <baseZ>]`. References keep their transforms.

The command rejects a selection that would make the block reference itself directly or through
other blocks. A rejected redefinition leaves the block definition and undo history unchanged.

---

## Related

- [[Import and Export]]
- [[Command Reference]]
