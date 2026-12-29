# ADR-0015: Keep dimension definitions in DXF exports

- **Status:** Accepted
- **Issue:** [#1668](https://github.com/chetjones003/GoSurvey/issues/1668)

The standard DXF writer emits dimension strokes and labels as LINE and TEXT records. This is
how other CAD applications see the drawing. GoSurvey also needs the original double-precision
definition points and offset when reopening that file.

The label carries versioned extended data under the registered GOSURVEY application ID. The
data reuses the drawing JSON annotation representation and records the document origin. The
strokes reference the label's DXF handle. GoSurvey reads the definition, rebases it to the
imported drawing's origin, and consumes the associated strokes. An absent or unreadable
definition leaves the LINE and TEXT records available to the regular importer.

Dimensions on sheets and inside block definitions are written and read the same way
([#1915](https://github.com/chetjones003/GoSurvey/issues/1915)).

Native DIMENSION records use the LibreDWG definition. The DXF importer matches decoded
dimensions by handle and retains its regular parsing for other entities.
