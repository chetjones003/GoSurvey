# 0033. DWG transparency is stored as AutoCAD stores it, and older GoSurvey files are told apart by a marker

- Status: Accepted
- Date: 2026-12-29

## Context

AutoCAD stores an object's transparency in a DWG as a marker byte 2 and an opacity byte (255 is opaque). It keeps a layer's transparency in extended data on the layer (`AcCmTransparency`, group 1071), in the same form. GoSurvey up to 0.9.0 wrote marker 3 and the transparency itself, so 25% in one program was 75% in the other. It also gave ByLayer objects their layer's value and did not keep the layer's own value in a form AutoCAD reads.

AutoCAD never writes marker 3. AutoCAD 2026 opens an object that has it as ByLayer.

## Decision

Write and read AutoCAD's form. When a DWG object has marker 3, GoSurvey wrote it, so read its byte as transparency, as before.

DXF has no such marker, so an old GoSurvey DXF is read as AutoCAD reads it.

## Consequences

- Objects and layers agree with AutoCAD in both directions, and ByLayer objects stay ByLayer.
- A DWG saved by an older GoSurvey opens as it did. Saving it once corrects the file for AutoCAD.
- An older GoSurvey that reads the DWG part of a new file shows object transparency reversed. Normally it reads its own copy of the drawing inside the file, which is right.
- If AutoCAD saved an old GoSurvey DWG in between, the values are already gone and cannot be recovered.
