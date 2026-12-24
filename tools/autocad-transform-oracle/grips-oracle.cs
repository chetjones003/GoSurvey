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

  static string Tell(Entity e) {
    var l = e as Line; if (l != null) return "LINE " + Say(l.StartPoint.X, l.StartPoint.Y, l.EndPoint.X, l.EndPoint.Y);
    var c = e as Circle; if (c != null) return "CIRCLE " + Say(c.Center.X, c.Center.Y, c.Radius);
    var a = e as Arc; if (a != null) return "ARC " + Say(a.Center.X, a.Center.Y, a.Radius, a.StartPoint.X, a.StartPoint.Y, a.EndPoint.X, a.EndPoint.Y);
    var p = e as Polyline; if (p != null) return "PLINE " + string.Join(" ", Enumerable.Range(0, p.NumberOfVertices).Select(i => Say(p.GetPoint3dAt(i).X, p.GetPoint3dAt(i).Y, p.GetBulgeAt(i))));
    var d = e as AlignedDimension; if (d != null) return "DIM " + Say(d.XLine1Point.X, d.XLine1Point.Y, d.XLine2Point.X, d.XLine2Point.Y, d.DimLinePoint.X, d.DimLinePoint.Y, d.Measurement);
    var r = (RotatedDimension)e; return "DIM " + Say(r.XLine1Point.X, r.XLine1Point.Y, r.XLine2Point.X, r.XLine2Point.Y, r.DimLinePoint.X, r.DimLinePoint.Y, r.Measurement);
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
        var spot = new Point3d(N(part[1][0]), N(part[1][1]), 0); int which = 0;
        for (int i = 1; i < grips.Count; i++) if (grips[i].DistanceTo(spot) < grips[which].DistanceTo(spot)) which = i;
        if (grips[which].DistanceTo(spot) > 1e-5) told.Add("CASE " + number + " no grip there");
        else {
          e.MoveGripPointsAt(new IntegerCollection(new[] {which}), new Point3d(N(part[2][0]), N(part[2][1]), 0) - spot);
          if (dim != null) dim.RecomputeDimensionBlock(true);
          told.Add("CASE " + number + " " + Tell(e));
        }
        t.Abort();
      }
      number++;
    }
    File.WriteAllLines(Environment.GetEnvironmentVariable("GRIPS_OUT"), told);
  }
}
