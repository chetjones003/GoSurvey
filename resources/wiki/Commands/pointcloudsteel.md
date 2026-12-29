# POINTCLOUDSTEEL

**Command:** `POINTCLOUDSTEEL` — alias: `PCSTEEL`
**Category overview:** [[Point Clouds]]

Click a scanned beam, column, brace, channel, angle or tube once. GoSurvey measures its cross-section, looks it up in
the AISC or the European tables, follows the member to both ends and draws it as a solid.

**Ribbon:** Point Cloud tab > Steel, Tanks & Edges > **Steel**.

1. Click a face of the member, away from its connections. It is outlined over the scan.
2. Check the report and the size.
3. **Place**, or **Enter**. Click the next one, or **Done**.

| Setting | What it does |
|---|---|
| **Square up, within** | Off: drawn exactly as scanned. On: a member this close to level, plumb or 45 degrees is made exactly that, and turned upright when it nearly is |
| **Tables** | **AISC**, or **European** for HEA, HEB, HEM and IPE. A change looks at the same member again |
| **Type** | **Auto** takes what fits best. **W** is every I and H shape (W, M, S, HP), **C** channels (C, MC), **L** angles, **HSS** square and rectangular tube. With the European tables: **IPE**, **HEA**, **HEB**, **HEM** |
| **Size** | The sizes that fit, the best first, then the others of the same type |

While the command runs, `SQUARE`, `SCANNED`, `TOLERANCE 2`, `TABLES EUROPEAN`, `TYPE C`, `SIZE W12x26` and `SIZE AUTO` do the same.

## The report

| Row | What it tells |
|---|---|
| **Off the scan** | How far the scan points are from the shape as it will be drawn, on average and at worst |
| **Depth**, **Width** | Measured, and for this size, in inches, or in millimeters for European steel. When only one side was scanned it says so |
| **Wall** | Of tube. It cannot be seen from outside; 1/4 inch, or the nearest made, is taken unless you choose the size |
| **Nearly as good** | Other sizes that fit almost as well |
| **Level**, **Plumb**, **At 45 degrees**, **Kept sloping** | How the member lies, and by how much it misses |
| **Turned** | How far it is rolled from upright |
| **Bow** | The most it bends away from a straight between its ends |

> **Check the size.** Neighbouring sizes can differ by a few hundredths of an inch, which is less than a scan shows.
> The size is the best guess, not proof. Check it against a tape or a drawing where it matters.

## Good to know

- At least two sides of the member must have been scanned where you click.
- The European tables have HEA, HEB and HEM 100 to 1000 and IPE 80 to 600. European channels, angles and tube are not known.
- Set **Tables** to where the steel was made. The two are never mixed, but some sizes are nearly the same: with AISC chosen, an
  HEB200 can come out as a W8x31, which is 3 mm larger.
- Members shorter than 2 feet are not found.
- Gaps of up to 1.5 feet, at a clamp or in a shadow, are bridged. A member ends at a larger one: click the other part.
- The solid has square corners: the fillets, and the slope of S and C flanges, are left out.
- Round tube is pipe: use [[Commands/pointcloudpipe]].
- Each **Place** is one undo step. The drawing has to be in feet.

---

## Related

- [[Point Clouds]]
- [[Commands/pointcloudpipe]]
- [[Commands/pointcloudface]]
- [[Command Reference]]
