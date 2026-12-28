# POINTCLOUDTHIN

**Command:** `POINTCLOUDTHIN` — alias: `PCTHIN`
**Category overview:** [[Point Clouds]]

Thins a scan evenly: one point is kept in each cube of the size you give.

**Ribbon:** Point Cloud tab > Clean Up > **Thin**, with the size in the **Every** box. **All Points**
turns thinning off.
**Command line:** `POINTCLOUDTHIN <spacing>` or `POINTCLOUDTHIN OFF`

The size is in drawing units, 0.001 or more. Thinning again replaces the last setting, and nothing is lost: the scan
file is not changed.

---

## Related

- [[Point Clouds]]
- [[Command Reference]]
