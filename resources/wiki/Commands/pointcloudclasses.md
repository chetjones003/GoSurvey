# POINTCLOUDCLASSES

**Command:** `POINTCLOUDCLASSES` — alias: `PCCLASSES`
**Category overview:** [[Point Clouds]]

Shows and hides a scan's points by class.

**Ribbon:** Point Cloud tab > Clean Up > **Classes**. The window lists each class in the selected scans,
its color, and about how much of the scan it is. Clear a box to hide that class. **Show Only This**
hides all the others, **Show All** brings everything back, and **Color by class** colors the scan.

**Command line:** `POINTCLOUDCLASSES HIDE <classes>`, `SHOW <classes>`, `SHOW ALL` or `ONLY <classes>`.
Separate several classes with commas. `POINTCLOUDCLASSES` alone opens the window.

Classes come from LAS and LAZ files. Other formats have none, so all their points start as class 0,
Never classified. Use [[Commands/pointcloudclass]] to give points a class by hand and
[[Commands/pointcloudstray]] to find stray ones.

---

## Related

- [[Point Clouds]]
- [[Command Reference]]
