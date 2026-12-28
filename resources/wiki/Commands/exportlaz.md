# EXPORTLAZ

**Command:** `EXPORTLAZ`
**Category overview:** [[Import and Export]]

Exports the selected point clouds, or all of them when none is selected, to a LAZ (compressed LAS) file. A save
dialog asks for the file name.

Points hidden by a clip, a class or thinning are left out. See [[Point Clouds]].
Classes are written too. This format holds classes 0 to 31; a higher one is written as 1, Unclassified,
and the command line says how many were.

---

## Related

- [[Import and Export]]
- [[Command Reference]]
