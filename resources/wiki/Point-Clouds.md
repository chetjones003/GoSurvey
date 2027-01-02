# Point Clouds

Attach a laser scan, show only the part you need, clean it up, and take geometry from it.

Select a scan to open the **Point Cloud** tab. Its commands work on the selected scans, or on every
visible one when none is selected.

---

## Attach and export

[[Commands/pointcloudattach]] reads E57, LAS, LAZ, PTS and PTX files. To write points out, use
[[Commands/exportlas]], [[Commands/exportlaz]], [[Commands/exportpts]] or [[Commands/exportptx]].

## Visit scanner setups

In Model space, select an E57 cloud and choose **Scanner Setups** on the **Point Cloud** tab, or run
`POINTCLOUDSETUPS`. The markers and list show the scanner positions recorded in the visible E57 clouds.
Click a marker or choose a setup in the list to move the drawing camera to that scanner position.

Use the image menu to switch between linked photos and panoramas. Panoramas are displayed as flat images.
**Actual size** lets you scroll through the image at its loaded resolution. Choose **Return to overview**
to restore the view you had before visiting a setup.

For mobile scans, one registered cloud can contain many panorama capture positions. Blue markers show
the panorama positions recorded in the E57. Click a blue marker or choose its panorama to move the
drawing camera to that capture position and open the matching image.

Keep the source E57 available. If GoSurvey reports that an older attachment has stacked setups,
reattach the E57 to browse its registered positions.

## Put a scan where it belongs

[[Commands/pointcloudfit]] moves a scan onto control points, or onto another scan, and tells how far off it is at each. Do this
before you take anything from the scan.

## Show only part of a scan

| Tool | What it does |
|---|---|
| [[Commands/pointcloudclip]] | Clip to a rectangle, a polygon or a 3D box, keeping the inside or the outside |
| [[Commands/pointcloudunclip]] | Take off the last clip, or all of them |
| [[Commands/pointcloudclasses]] | Show, hide and color points by class |
| [[Commands/pointcloudthin]] | Keep one point in each cube of a given size |
| [[Commands/pointcloudslice]] | Look at a thin slice, move it with a slider, and draw on it |

## Clean a scan up

| Tool | What it does |
|---|---|
| [[Commands/pointcloudstray]] | Find stray points, mark them as Noise and hide them |
| [[Commands/pointcloudclass]] | Give points a class by hand |

## Ground, surfaces and survey points

| Tool | What it does |
|---|---|
| [[Commands/pointcloudground]] | Find the ground, or use the ground the scan came with |
| [[Commands/pointcloudsurface]] | Make a surface that stays linked to the scan |
| [[Commands/pointcloudpoint]] | Click scan points to make numbered survey points |
| [[Commands/pointcloudgrid]] | Make survey points at the crossings of a grid |

For a surface of the ground: press **Find Ground**, check the colors, correct what is wrong in the
**Classes** window, then press **Surface**.

## Take geometry from a scan

| Tool | What it does |
|---|---|
| [[Commands/pointcloudpipe]] | Click a pipe to draw it, bends and flanges included |
| [[Commands/pointcloudflange]] | Put a standard flange or nozzle on a scanned one |
| [[Commands/pointcloudsteel]] | Click a beam, column, channel, angle or tube to draw it as its AISC or European shape |
| [[Commands/pointcloudtank]] | Click a tank or vessel for its size, lean, out-of-round and volume by height |
| [[Commands/pointcloudface]] | Click a wall, slab or plate to outline it, and draw where faces meet |
| [[Commands/pointcloudedge]] | Click a curb, pavement edge or break in the ground to follow it |
| [[Commands/pointcloudpole]] | Click a pole, tree or sign for its height, thickness and lean, with a survey point at its foot |
| [[Commands/extractcenterline]] | Place a centerline along a scanned pipe, pole or column |

All but the centerline are drawn exactly as scanned, unless you turn on **Square up**. Either way a report tells how far
it is from the scan, and from level, plumb, 45 and 90 degrees and standard sizes where it has them. Nothing is added to the
drawing until you press **Place**.

## Check the design against a scan

| Tool | What it does |
|---|---|
| [[Commands/pointcloudcompare]] | Color the scan by how far it is from a surface, solids or pipes, with a tolerance and a report |
| [[Commands/pointcloudclash]] | List what runs into the scan or comes too close to it, and the closest gap of the rest |

Hide stray points first. Both only look: nothing is saved with the drawing.

---

## What hiding means

A hidden point does not exist for the drawing. It is not drawn or snapped to, extraction, surfaces and
survey points do not use it, and exports leave it out. Properties shows about how many points are left.

Nothing here changes the scan. Clips, classes and thinning are saved with the drawing, each change is one
undo step, and all of them move with the scan. Classes found by a command are kept in a small `.gsclass`
file beside the scan's `.gscloud` index. Keep the two together. When a `.gsclass` file is missing, the
drawing still opens, with the classes the scan came with and the ones you painted, and the command line
says so. Stray points then have to be found again.

Now and then the command line says that GoSurvey is *reading the scan again to bring its preview up to
date*. It does this in the background after a `.gsclass` file was lost, or when a large scan from an older
drawing is thinned. You can keep working meanwhile.

---

## Related

- [[Import and Export]]
- [[Point Groups and Surfaces]]
- [[Command Reference]]
