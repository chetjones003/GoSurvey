# QUICKPROFILE


![QUICKPROFILE command overview](wiki-img:commands/quickprofile.png)
**Command:** `QUICKPROFILE` — aliases: `QPROF`
**Category overview:** [[Point Groups and Surfaces]]

Quick profile along two points: QUICKPROFILE <surface>[, <x1>, <y1>, <x2>, <y2>]

With a surface selected, choose **Quick Profile** and click both ends. A window opens with the profile graph.

See [[Point Groups and Surfaces]] for related tools and workflows.

---

## Related

- [[Point Groups and Surfaces]]
- [[Command Reference]]

## Breaks in the ground

Both forms also read the ground at every triangle edge the line crosses, so ridges, ditches and the surface's border are
in the profile at their exact station and elevation, however far apart the samples are.

## Along an alignment

`QUICKPROFILE <surface>, <alignment>` samples the surface along the alignment from its start to its end, one foot apart
(in 4,000 even steps on a longer alignment), and shows the same profile graph as the two-point form. Points off the surface are left out of the graph, and the
command says how many were on it. The alignment itself has no elevation: this reads the ground from the surface (REQ-497)
and nothing is stored on the alignment.
