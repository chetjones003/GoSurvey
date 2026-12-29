# POINTCLOUDPOLE

**Command:** `POINTCLOUDPOLE` — alias: `PCPOLE`
**Category overview:** [[Point Clouds]]

Click a scanned pole, tree or sign post. GoSurvey follows the shaft down to the ground and up to its end, measures how thick and how
high it is and how far it leans, and puts a numbered survey point at its foot.

**Ribbon:** Point Cloud tab > Poles & Control > **Pole, Tree or Sign**.

1. Click the trunk or post itself, clear of leaves and signs. It is outlined over the scan.
2. Check the report, and what it was taken for.
3. **Place**, or **Enter**. Click the next one, or **Done**.

| Setting | What it does |
|---|---|
| **Square up, within** | Off: drawn exactly as scanned, with its lean and its own thickness at every height. On: made plumb when it is this close, a whole inch across at the foot and at the top, with a straight taper |
| **It is a** | **Auto**: a tree when there are leaves round the shaft, a sign when a plate is fixed to it, else a pole. Choose it yourself when that is wrong |
| **Draw it** | The shaft as a solid. For a tree also a circle on the ground as wide as its leaves, and for a sign the outline of its plate |
| **Survey point at its foot** | A numbered point on the ground |
| **Point code** | The first word of the point's description. Pick one or write your own. Each kind keeps the code used last |

The description of the point has the code, how thick it is in inches, and how high in feet, as in `POLE 12.7IN HT37.8`. A tree also has the
radius of its leaves: `TREE 13.8IN D7.9 HT25.1`. With the code `TREE`, [[Commands/f2frebuild|Field to Finish]] then draws its symbol and leaves and lists it in the
tree table, so the circle is not drawn twice. Numbers carry on from the ones in **Create Points**, which also sets the layer.

While the command runs, `SQUARE`, `SCANNED`, `TOLERANCE 2`, `KIND TREE`, `SOLID OFF`, `POINT ON` and `CODE OAK` do the same.

## The report

| Row | What it tells |
|---|---|
| **Off the scan** | How far the scan points are from the shaft as it will be drawn, on average and at worst |
| **Diameter** | At 4.5 feet above the ground, where trunks are measured, or halfway up something lower. **Width** when it is thin or not round: its widest side |
| **Whole inch** | The nearest whole number of inches, and how far off that it is |
| **Foot and top** | How thick it is at both ends |
| **Height** | From the ground to the highest leaf of a tree, the top of a sign, or the end of a pole |
| **Ground** | Its elevation. It says so when no ground was scanned beside it |
| **Plumb**, **Kept sloping**, **Lean** | How it stands, and how far the top is from above the foot, and which way |
| **Seen** | How much of the way round was scanned |
| **Trunk**, **Leaves** | How high the trunk was seen, and how wide the tree is |
| **Sign**, **Faces** | The size of the plate, how high its lower edge is, and the two ways it can face |

## Good to know

- Shafts from 1 inch to 10 feet across, that lean up to 25 degrees. About a sixth of the way round must have been scanned.
- Gaps of up to 6 feet, behind leaves or a sign, are bridged.
- Arms, lamps and wires are left out. The top of a pole is where the shaft ends, not the end of a lamp on an arm.
- Trees whose leaves touch are parted at the dip between their tops. Two that stand so close that there is no dip are taken as one.
- The width of the leaves is the middle of all sides, not the farthest branch.
- A scan taken without leaves on shows a trunk with branches. Choose **Tree** if it says pole: its height and width are then those of the branches.
- Thinning and clips count: a post an inch wide needs a dense scan.
- Each **Place** is one undo step. The drawing has to be in feet.

---

## Related

- [[Point Clouds]]
- [[Commands/pointcloudpoint]]
- [[Commands/pointcloudtank]]
- [[Survey Points]]
- [[Command Reference]]
