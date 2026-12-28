# 0025. Standard pipe parts are made from dimension tables, not shipped as drawings

- Status: Accepted
- Date: 2026-12-27

## Context

The fittings library held three bundled parts, so routing a pipe or placing an elbow meant drawing or importing one first (#1951). The standard butt-weld, socket-weld and threaded fittings, branch outlets and flanged nozzles from 1/2 in to 24 in come to more than a thousand parts. A drawing file for each is about 120 KB, over 100 MB in all, and a wrong dimension could only be found by opening the file.

## Decision

1. **Rows of published dimensions.** Each family is a table: ASME B16.9 (butt weld), ASME B16.11 class 3000 (socket weld and threaded), MSS SP-97 (olets) and ASME B16.5 (nozzle flanges). `StandardPipeParts` lists the parts and builds one's solid and connection points when it is used.
2. **An ordinary block once used.** Placing a part adds a normal block definition to the drawing. It saves, exports and edits like any other, and an open drawing never depends on the tables. Its name, such as `4in_ELBOW_90_LR`, is how the library knows it again.
3. **The user's own parts win.** The catalogue lookup offers a standard part only when no part the user made or imported fits. One make of each type is marked automatic, and only that one is placed without being chosen: long-radius butt-weld elbows, tees and reducers, weldolets.
4. **A port says how far it stands from the centre.** `CadBlockConnection::centreToEnd` is where the port is; the engagement length keeps its old meaning, how far a pipe runs in. Parts made before it, which state no centre-to-end, are cut back by the engagement length as they always were.

## Consequences

- Block names are part of the file format in effect: renaming one makes drawings that hold it treat it as the user's own part.
- Correcting a dimension changes parts placed from then on. Parts already in a drawing keep the solid they were placed with.
- What the standards leave open is a drawing convention here: walls are schedule 40, a nozzle projects 6, 8 or 10 in, a cap's head is six conical bands, and an olet's base stops at 0.97 of the pipe's radius.
