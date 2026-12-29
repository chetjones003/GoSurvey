# ADDPOINTTABLE

**Command:** `ADDPOINTTABLE` — no alias
**Ribbon:** Annotate → Labels & Tables → Add Tables
**Category overview:** [[Annotation]]

Make a table of survey points in a point table style. Each survey point is one row, below a header row.

## In the editor: the dialog

Choosing **Add Tables** (or typing `ADDPOINTTABLE`) opens **Point Table Creation**.

- **Table style** sets the columns and appearance. **Edit style** adjusts text, row and column sizes.
- **Table layer** defaults to `V-NODE-TABL`. Choose a layer from the drawing to use it instead.
- **Selection** combines checked label styles, point groups, and individual survey points. Each point appears once.
- **Select points from drawing** lets you click survey points to check or uncheck their rows. Press Enter to return to the dialog.
- **Split table** controls how many data rows each table holds, how many tables fit in a stack, the plotted gap,
  and whether tables tile across or down.
- **Dynamic** follows the selected points and point groups: values update, rows come and go, and a split table
  gains or drops tables as its rows need. **Static** keeps the values from insertion.

Press **OK** and then click where the table's upper-left corner goes.

## Typed prompts

Without the dialog (for example in a script), the command asks the same questions on the command line:

```
ADDPOINTTABLE — point table style (NameNEZD) or Enter:
ADDPOINTTABLE — points: numbers such as 1-5,8, a point group name, or Enter for all survey points:
ADDPOINTTABLE — 5 point(s). Specify the insertion point (upper-left corner):
```

Type point numbers such as `1-5,8`, a point group name, or press **Enter** for every survey point.

## What the table contains

- Rows are in point number order.
- The first row is a header with the column names.
- **NameNEZD** columns: Point Name, Northing, Easting, Elevation.
- **NameNEZD with Comments** adds a Description column with each point's description.

GoSurvey reads supported Civil 3D point tables from DWG, including tables based on individual point selections
and tables based on a point group. Point links persist in the GoSurvey drawing data. Tables created with
`ADDPOINTTABLE` are written as editable AutoCAD tables in R2018 DWG, with the cell values available in AutoCAD.

## Related

- [[Commands/table]]
- [[Survey-Points]]
- [[Annotation]]
- [[Command Reference]]
