# POINTCLOUDFLANGE

**Command:** `POINTCLOUDFLANGE` — alias: `PCFLANGE`
**Category overview:** [[Point Clouds]]

Places a standard flange or nozzle on a scanned one, ready to connect pipe to.

**Ribbon:** Point Cloud tab > Pipe & Slice > **Flange**.
**Command line:** `POINTCLOUDFLANGE [FLANGE|NOZZLE]`

1. Click the scanned flange, or the pipe up to 3 feet from it.
2. Under **Place a**, choose **Flange**, or **Nozzle** for one on the side of a tank or vessel. Check the size and class.
3. **Place**, or **Enter**.

The part goes on the pipe's axis with its face on the scanned face, pointing away from its pipe. Where two flanges
are bolted together you get the one on the side you click. Click the other side for the other one.

**Square up** makes the flange exactly level or plumb when it is within the tolerance. The report tells how wide the
rim is, how far the flange is from level or plumb, and how far the pipe behind it is off the scan. A nozzle has a neck of the
standard length, which can differ from the scanned one.

Start [[Commands/piperun]] and snap to the connection point on the flange's face to go on from it.

If a click finds something else, turn the view so that nothing is in front: the scan point nearest to you is used, even
where the scan is thin enough to see through.

---

## Related

- [[Point Clouds]]
- [[Commands/pointcloudpipe]]
- [[Commands/pipepalette]]
- [[Command Reference]]
