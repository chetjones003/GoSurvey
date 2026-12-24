// Moves grips in AutoCAD itself, through the API its own grip editing calls, and writes what each entity became.
// Built and run by run-grips-oracle.ps1. Cases come from tests/HandMathGrips.py (issue #1908), one a line:
//   what is drawn | the grip's place | where it goes
using System; using System.Collections.Generic; using System.Globalization; using System.IO; using System.Linq;
using Autodesk.AutoCAD.DatabaseServices; using Autodesk.AutoCAD.Geometry; using Autodesk.AutoCAD.Runtime;

public class GripsOracle {
  static double N(string s) { return double.Parse(s, CultureInfo.InvariantCulture); }
  static string Say(params double[] v) { return string.Join(" ", v.Select(x => x.ToString("R", CultureInfo.InvariantCulture))); }

  static Entity Make(string[] w) {
    Func<int, Point3d> at = i => new Point3d(N(w[i]), N(w[i + 1]), 0);
    switch (w[0]) {
      case "LINE": return new Line(at(1), at(3));
      case "CIRCLE": return new Circle(at(1), Vector3d.ZAxis, N(w[3]));
      case "ARC": return new Arc(at(1), w[6] == "1" ? Vector3d.ZAxis : -Vector3d.ZAxis, N(w[3]), N(w[4]), N(w[5]));
      case "TILTED": return new Arc(new Point3d(N(w[1]), N(w[2]), N(w[3])), new Vector3d(N(w[7]), N(w[8]), N(w[9])), N(w[4]), N(w[5]), N(w[6]));
      case "PLINE": {
        int faces = int.Parse(w[2]);
        var p = new Polyline(); p.Normal = faces == 1 ? Vector3d.ZAxis : -Vector3d.ZAxis;
        for (int i = 3; i < w.Length; i += 3) p.AddVertexAt(p.NumberOfVertices, new Point2d(faces * N(w[i]), N(w[i + 1])), N(w[i + 2]), 0, 0);
        p.Closed = w[1] == "1"; return p;
      }
      default: {
        var style = HostApplicationServices.WorkingDatabase.Dimstyle;
        if (w[1] == "A") return new AlignedDimension(at(2), at(4), at(6), "", style);
        return new RotatedDimension(w[1] == "H" ? 0 : Math.PI / 2, at(2), at(4), at(6), "", style);
      }
    }
  }

  static string Tell(Entity e, string kind) {
    var l = e as Line; if (l != null) return "LINE " + Say(l.StartPoint.X, l.StartPoint.Y, l.EndPoint.X, l.EndPoint.Y);
    var c = e as Circle; if (c != null) return "CIRCLE " + Say(c.Center.X, c.Center.Y, c.Radius);
    var a = e as Arc;
    if (a != null && kind == "ARC") return "ARC " + Say(a.Center.X, a.Center.Y, a.Radius, a.StartPoint.X, a.StartPoint.Y, a.EndPoint.X, a.EndPoint.Y, a.TotalAngle);
    if (a != null) return "TILTED " + Say(a.Center.X, a.Center.Y, a.Center.Z, a.Radius, a.StartPoint.X, a.StartPoint.Y, a.StartPoint.Z, a.EndPoint.X, a.EndPoint.Y, a.EndPoint.Z, a.TotalAngle);
    var p = e as Polyline; if (p != null) return "PLINE " + string.Join(" ", Enumerable.Range(0, p.NumberOfVertices).Select(i => Say(p.GetPoint3dAt(i).X, p.GetPoint3dAt(i).Y, p.GetBulgeAt(i))));
    // A dimension's grips: its two measured points, then the two ends of its line.
    var g = new Point3dCollection(); e.GetGripPoints(g, new IntegerCollection(), new IntegerCollection());
    return "DIM " + Say(g[0].X, g[0].Y, g[1].X, g[1].Y, g[2].X, g[2].Y, g[3].X, g[3].Y, ((Dimension)e).Measurement);
  }

  [CommandMethod("GRIPSORACLE")]
  public static void Run() {
    var db = HostApplicationServices.WorkingDatabase; var told = new List<string>(); int number = 0;
    foreach (string line in File.ReadAllLines(Environment.GetEnvironmentVariable("GRIPS_CASES"))) {
      var part = line.Split('|').Select(s => s.Split(new[] {' '}, StringSplitOptions.RemoveEmptyEntries)).ToArray();
      using (var t = db.TransactionManager.StartTransaction()) {
        var e = Make(part[0]);
        var space = (BlockTableRecord)t.GetObject(db.CurrentSpaceId, OpenMode.ForWrite); space.AppendEntity(e); t.AddNewlyCreatedDBObject(e, true);
        var dim = e as Dimension; if (dim != null) dim.RecomputeDimensionBlock(true);
        var grips = new Point3dCollection(); e.GetGripPoints(grips, new IntegerCollection(), new IntegerCollection());
        Func<string[], Point3d> at = w => new Point3d(N(w[0]), N(w[1]), w.Length > 2 ? N(w[2]) : 0);
        var spot = at(part[1]); int which = 0;
        for (int i = 1; i < grips.Count; i++) if (grips[i].DistanceTo(spot) < grips[which].DistanceTo(spot)) which = i;
        if (grips[which].DistanceTo(spot) > 1e-5) told.Add("CASE " + number + " no grip there");
        else {
          e.MoveGripPointsAt(new IntegerCollection(new[] {which}), at(part[2]) - spot);
          if (dim != null) dim.RecomputeDimensionBlock(true);
          told.Add("CASE " + number + " " + Tell(e, part[0][0]));
        }
        t.Abort();
      }
      number++;
    }
    File.WriteAllLines(Environment.GetEnvironmentVariable("GRIPS_OUT"), told);
  }
}
