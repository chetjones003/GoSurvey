# POINTCLOUDPOINT

**Command:** `POINTCLOUDPOINT` — alias: `PCPOINT`
**Category overview:** [[Point Clouds]]

Makes a numbered survey point at each scan point you click.

**Ribbon:** Point Cloud tab > Ground & Surface > **Pick Points**.
**Command line:** `POINTCLOUDPOINT [<code>]`

1. Enter a code, or leave it empty, and press **Start Picking**.
2. Click points of the scan. Each click takes the scan point itself, with its elevation.
3. To change the code on the way, type another. A full stop stands for no code.
4. Press Enter to finish.

Numbers carry on from the ones in **Create Points**, which also sets the layer. A code works as in any
other survey point: description keys, point groups and [[Commands/f2frebuild|Field to Finish]] use it.

Each point is one undo step.

---

## Related

- [[Point Clouds]]
- [[Commands/pointcloudgrid]]
- [[Survey Points]]
- [[Command Reference]]
