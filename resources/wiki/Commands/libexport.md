# LIBEXPORT

**Command:** `LIBEXPORT`
**Category overview:** [[Import and Export]]

Writes a fitting block to its own `.dwg`, plus a `.json` metadata sidecar, for the fitting library.
The DWG includes all nested block definitions the fitting uses. If a referenced definition is
missing, the command reports its name and stops the export.

`LIBEXPORT <name>[, <path.dwg>]`. Without a path it writes to the user library folder. The block must
be tagged with [[Commands/blockfitting]] first.

---

## Related

- [[Import and Export]]
- [[Command Reference]]
