# PIPECATALOG

**Command:** `PIPECATALOG` — aliases: `PCAT`
**Category overview:** [[Drawing Tools]]

Looks up a fitting in the fitting library.

`PIPECATALOG <part type> <nominal size> [second size] [pressure class]`, e.g. `PIPECATALOG tee 4in CS150` or
`PIPECATALOG reducer 4in 3in`. The second size is a reducer's small end or a branch's size.

Part types: `elbow-90`, `elbow-45`, `tee`, `olet`, `cross`, `reducer`, `flange`, `valve`, `coupling`,
`cap`, `nozzle`, `other`. An ambiguous match lists the candidates.

Your own parts are looked up first. A standard part is used when you have none that fits.

---

## Related

- [[Drawing Tools]]
- [[Command Reference]]
