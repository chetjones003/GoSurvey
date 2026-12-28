# EXTRACTCENTERLINE

**Command:** `EXTRACTCENTERLINE`
**Category overview:** [[Import and Export]]

Fits a cylinder to point-cloud points and places a line along its axis.

Select the point cloud, then choose **Point Cloud > Centerline > Extract Centerline**, or type the
command. Hover a scanned pipe, pole or column. GoSurvey shows the axis it fits and a ring at each end,
so you can see the size it found. Click to place the line. The command line gives the diameter of the
fitted pipe. Keep clicking for more centerlines. **Esc** ends the command.

The scan does not have to reach all the way round the pipe. About 135 degrees of it is enough to find
the true centre. Points that belong to something else nearby, such as a flange or a hanger, count for less.

| Ribbon setting | What it does |
| --- | --- |
| Radius | How far round the cursor to look for points. Raise it for a big pipe, lower it in a crowded rack |
| Tolerance | How rough a pipe to accept, as a share of its radius |

---

## Related

- [[Point Clouds]]
- [[Import and Export]]
- [[Command Reference]]
