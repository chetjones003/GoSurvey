# Second opinion on HandMathSurfaces.inc, in another language and by other formulas. The triangles come from their
# definition again, but by circle centres and by what each shot can see past the breakline, not by swapping sides. Grades
# come from the width of the triangle along its middle shot's level line, areas from side lengths, contours from that same
# width, and the profiles and lines of sight are walked in small steps to show that no break in the ground was left out.
Add-Type -TypeDefinition @'
using System; using System.Collections.Generic; using System.Globalization; using System.IO;
public class Ground {
  class Tri { public int[] V; public double[] Lo, Mid, Hi; public double Area, Width, Grade, Aspect; public double[] Other; }
  List<double[]> P = new List<double[]>(); List<Tri> T = new List<Tri>(); int[] B;
  double ox, oy;
  public SortedDictionary<string, double[]> Worst = new SortedDictionary<string, double[]>();
  void Note(string what, double got, double want) {
    double[] w; if (!Worst.TryGetValue(what, out w)) Worst[what] = w = new double[2];
    double d = Math.Abs(got - want); w[0]++; w[1] = double.IsNaN(d) ? 1e99 : Math.Max(w[1], d);
  }
  static double Side(double[] a, double[] b, double[] c) { return (b[0]-a[0])*(c[1]-a[1]) - (b[1]-a[1])*(c[0]-a[0]); }
  static double Dist(double[] a, double[] b) { return Math.Sqrt((a[0]-b[0])*(a[0]-b[0]) + (a[1]-b[1])*(a[1]-b[1])); }
  static bool Meets(double[] a, double[] b, double[] c, double[] d) {
    return Side(a,b,c)*Side(a,b,d) <= 0 && Side(c,d,a)*Side(c,d,b) <= 0;
  }
  bool Keep(int[] t) {
    double[] a = P[t[0]], b = P[t[1]], c = P[t[2]];
    double w = 2*Side(a,b,c); if (w == 0) return false;
    if (B != null) {  // the breakline may not run through the triangle
      for (int k = 0; k < 3; k++) {
        int i = t[k], j = t[(k+1)%3];
        if (i == B[0] || i == B[1] || j == B[0] || j == B[1]) continue;
        if (Meets(P[i], P[j], P[B[0]], P[B[1]])) return false;
      }
      foreach (int e in B) {
        int at = Array.IndexOf(t, e); if (at < 0) continue;
        int far = e == B[0] ? B[1] : B[0]; if (Array.IndexOf(t, far) >= 0) continue;
        if (Side(P[e], P[far], P[t[(at+1)%3]]) * Side(P[e], P[far], P[t[(at+2)%3]]) < 0 &&
            (Meets(P[t[(at+1)%3]], P[t[(at+2)%3]], P[e], P[far]))) return false;
      }
    }
    double bx = b[0]-a[0], by = b[1]-a[1], cx = c[0]-a[0], cy = c[1]-a[1], bb = bx*bx+by*by, cc = cx*cx+cy*cy;
    var o = new[] { a[0] + (cy*bb - by*cc)/w, a[1] + (bx*cc - cx*bb)/w };
    double r = Dist(o, a);
    for (int i = 0; i < P.Count; i++) {
      if (Array.IndexOf(t, i) >= 0 || Dist(o, P[i]) >= r) continue;
      bool hidden = B != null && i != B[0] && i != B[1];
      for (int k = 0; hidden && k < 3; k++) hidden = Meets(P[i], P[t[k]], P[B[0]], P[B[1]]);
      if (!hidden) return false;
    }
    return true;
  }
  void Build() {
    for (int i = 0; i < P.Count; i++) for (int j = i+1; j < P.Count; j++) for (int k = j+1; k < P.Count; k++) {
      var t = new[] {i, j, k}; if (!Keep(t)) continue;
      var s = new List<double[]> { P[i], P[j], P[k] }; s.Sort((p, q) => p[2].CompareTo(q[2]));
      var r = new Tri { V = t, Lo = s[0], Mid = s[1], Hi = s[2], Area = Math.Abs(Side(P[i],P[j],P[k]))/2 };
      if (r.Hi[2] > r.Lo[2]) {
        double f = (r.Mid[2]-r.Lo[2])/(r.Hi[2]-r.Lo[2]);
        r.Other = new[] { r.Lo[0]+f*(r.Hi[0]-r.Lo[0]), r.Lo[1]+f*(r.Hi[1]-r.Lo[1]) };
        r.Width = Dist(r.Other, r.Mid); r.Grade = (r.Hi[2]-r.Lo[2])*r.Width/(2*r.Area);
        double dx = r.Other[1]-r.Mid[1], dy = r.Mid[0]-r.Other[0];  // square to the level line, turned downhill
        if (dx*(r.Lo[0]-r.Hi[0]) + dy*(r.Lo[1]-r.Hi[1]) < 0) { dx = -dx; dy = -dy; }
        r.Aspect = Math.Atan2(dx, dy)*180/Math.PI; if (r.Aspect < 0) r.Aspect += 360;
      }
      T.Add(r);
    }
  }
  Tri Over(double x, double y) {
    var q = new[] {x, y}; Tri best = null; double top = -1e-9;
    foreach (var t in T) {
      double d = Side(P[t.V[0]],P[t.V[1]],P[t.V[2]]);
      double m = Math.Min(Math.Min(Side(P[t.V[0]],P[t.V[1]],q)/d, Side(P[t.V[1]],P[t.V[2]],q)/d), Side(P[t.V[2]],P[t.V[0]],q)/d);
      if (m > top) { top = m; best = t; }
    }
    return best;
  }
  double Z(double x, double y) {
    var t = Over(x, y); if (t == null) return double.NaN;
    var q = new[] {x, y}; var v = t.V; double d = Side(P[v[0]],P[v[1]],P[v[2]]);
    return (Side(P[v[1]],P[v[2]],q)*P[v[0]][2] + Side(P[v[2]],P[v[0]],q)*P[v[1]][2] + Side(P[v[0]],P[v[1]],q)*P[v[2]][2])/d;
  }
  static double Heron(double a, double b, double c) {  // Kahan's order, steady for thin triangles
    var s = new[] {a, b, c}; Array.Sort(s); a = s[2]; b = s[1]; c = s[0];
    return Math.Sqrt(Math.Max(0, (a+(b+c))*(c-(a-b))*(c+(a-b))*(a+(b-c))))/4;
  }
  static double D3(double[] a, double[] b) { return Math.Sqrt(Dist(a,b)*Dist(a,b) + (a[2]-b[2])*(a[2]-b[2])); }
  Func<double, double[]> path; double length; List<double[]> marks = new List<double[]>(); string kind;
  void Walk() {
    if (path == null) return;
    foreach (var m in marks) { var p = path(m[0]); Note(kind + " heights", Z(p[0], p[1]), m[1]); }
    const int n = 20000; Tri last = null; int seen = 0;
    for (int i = 0; i <= n; i++) {
      double s = length*i/n; var p = path(s); var t = Over(p[0], p[1]);
      if (i > 0 && t != last) {  // the ground changed in this step, so a mark must stand in it
        double near = 1e99; foreach (var m in marks) near = Math.Min(near, Math.Max(0, Math.Max(length*(i-1)/n - m[0], m[0] - s)));
        Note(kind + " breaks missed by", near, 0); seen++;
      }
      last = t;
    }
    path = null; marks.Clear();
  }
  public void Read(string file) {
    double step = 0;
    foreach (var raw in File.ReadLines(file)) {
      int open = raw.IndexOf('('); if (open < 0) continue;
      string k = raw.Substring(0, open);
      var v = Array.ConvertAll(raw.Substring(open+1).TrimEnd(')','\r').Replace("LL","").Split(','), s => double.Parse(s, CultureInfo.InvariantCulture));
      if (k != "MARK") Walk();
      if (k == "SURFACE") { P.Clear(); T.Clear(); B = null; step = v[0]/1000; ox = double.NaN; }
      else if (k == "SHOT") { if (double.IsNaN(ox)) { ox = v[0]; oy = v[1]; } P.Add(new[] {(v[0]-ox)/1000, (v[1]-oy)/1000, v[2]/1000}); }
      else if (k == "BREAKLINE") B = new[] {(int)v[0], (int)v[1]};
      else if (k == "TOTALS") {
        Build();
        double plan = 0, face = 0, lo = 1e99, hi = -1e99;
        foreach (var t in T) {
          plan += t.Area; face += Heron(D3(P[t.V[0]],P[t.V[1]]), D3(P[t.V[1]],P[t.V[2]]), D3(P[t.V[2]],P[t.V[0]]));
          lo = Math.Min(lo, t.Area); hi = Math.Max(hi, t.Area);
        }
        Note("triangles", T.Count, v[0]); Note("plan area, share", plan/v[1], 1); Note("surface area, share", face/v[2], 1);
        Note("triangle area, share", lo/v[5], 1); Note("triangle area, share", hi/v[6], 1);
      } else if (k == "GRADES") {
        double g0 = 1e99, g1 = 0, gm = 0, a0 = 1e99, a1 = 0, am = 0, sum = 0;
        foreach (var t in T) {
          double g = 100*t.Grade, a = Math.Atan(t.Grade)*180/Math.PI;
          g0 = Math.Min(g0,g); g1 = Math.Max(g1,g); gm += g*t.Area; a0 = Math.Min(a0,a); a1 = Math.Max(a1,a); am += a*t.Area; sum += t.Area;
        }
        var got = new[] {g0, g1, gm/sum, a0, a1, am/sum};
        for (int i = 0; i < 6; i++) Note("grades, share", got[i]/(v[i] == 0 ? 1 : v[i]), v[i] == 0 ? 0 : 1);
      } else if (k == "LEVEL") {
        double z = v[0]/1000, len = 0, mx = 0, my = 0;
        foreach (var t in T) {
          if (!(t.Lo[2] < z && z <= t.Hi[2])) continue;
          double f = z <= t.Mid[2] ? (z-t.Lo[2])/(t.Mid[2]-t.Lo[2]) : (t.Hi[2]-z)/(t.Hi[2]-t.Mid[2]);
          var tip = z <= t.Mid[2] ? t.Lo : t.Hi; double w = f*t.Width; len += w;
          mx += w*(tip[0] + f*((t.Mid[0]+t.Other[0])/2 - tip[0])); my += w*(tip[1] + f*((t.Mid[1]+t.Other[1])/2 - tip[1]));
        }
        Note("contour length", len, v[1]); if (len > 0) { Note("contour centre", mx/len, v[2]/v[1]); Note("contour centre", my/len, v[3]/v[1]); }
      } else if (k == "SPOT" || k == "OFF") {
        double x = (v[0]-ox)/1000, y = (v[1]-oy)/1000, z = Z(x, y);
        Note("spots on or off", double.IsNaN(z) ? 0 : 1, k == "SPOT" ? 1 : 0);
        if (k == "SPOT") {
          Note("spot heights", z, v[2]); var t = Over(x, y);
          if (v[3] >= 0) { Note("spot grade", 100*t.Grade, v[3]); Note("spot slope", Math.Atan(t.Grade)*180/Math.PI, v[4]); }
          if (v[5] >= 0) Note("spot aspect", t.Aspect, v[5]);
        }
      } else if (k == "MARK") marks.Add(v);
      else if (k == "LINE") {
        double x = (v[0]-ox)/1000, y = (v[1]-oy)/1000, dx = (v[2]-v[0])/1000, dy = (v[3]-v[1])/1000; length = Math.Sqrt(dx*dx+dy*dy);
        double l = length; path = s => new[] {x + dx*s/l, y + dy*s/l}; kind = "profile";
      } else if (k == "ROUTE") {
        double x = (v[0]-ox)/1000, y = (v[1]-oy)/1000, az = v[2]/10000*Math.PI/180, t0 = v[3]/1000, r = v[4]/1000,
               delta = v[5]/10000*Math.PI/180, h = v[6] == 1 ? 1 : -1;
        length = t0 + r*delta + v[7]/1000; kind = "route";
        path = s => {  // chords by deflection angle from the start of the curve
          double a = Math.Min(s, t0), c = Math.Max(0, Math.Min(s-t0, r*delta)), e = Math.Max(0, s-t0-r*delta);
          double half = c/r/2, chord = 2*r*Math.Sin(half), on = az + h*delta;
          return new[] { x + a*Math.Sin(az) + chord*Math.Sin(az+h*half) + e*Math.Sin(on), y + a*Math.Cos(az) + chord*Math.Cos(az+h*half) + e*Math.Cos(on) };
        };
      } else if (k == "SIGHT") {
        double x0 = (v[0]-ox)/1000, y0 = (v[1]-oy)/1000, x1 = (v[3]-ox)/1000, y1 = (v[4]-oy)/1000;
        double e0 = Z(x0,y0)+v[2]/1000, e1 = Z(x1,y1)+v[5]/1000; const int n = 20000; double at = -1;
        for (int i = 0; i <= n && at < 0; i++) {
          double s = (double)i/n; if (Z(x0+s*(x1-x0), y0+s*(y1-y0)) > e0 + s*(e1-e0) + 1e-7) at = s;
        }
        Note("sight blocked or not", at < 0 ? 0 : 1, v[6]);
        if (at >= 0 && v[6] == 1) {
          double run = Math.Sqrt((x1-x0)*(x1-x0)+(y1-y0)*(y1-y0));
          double want = Math.Sqrt(Math.Pow(v[7]-v[0]/1000,2)+Math.Pow(v[8]-v[1]/1000,2))/run;
          Note("sight, steps past the block", Math.Max(0, Math.Max(want-at, at-want-2.0/n))*n, 0);
        }
      }
    }
    Walk();
  }
}
'@
$g = [Ground]::new()
$g.Read((Join-Path $PSScriptRoot 'HandMathSurfaces.inc'))
foreach ($k in $g.Worst.Keys) { '{0,-30} {1,8} checked, worst disagreement {2:e2}' -f $k, $g.Worst[$k][0], $g.Worst[$k][1] }
