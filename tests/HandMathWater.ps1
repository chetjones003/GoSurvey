# Second opinion on HandMathWater.inc, in another language and by simulation: let drops go on a grid of spots, walk each one
# downhill in small straight steps (along a dead level ditch, the shorter way out), and count where they end. The walk knows
# nothing of where water parts; that comes out of it. It agrees to about the spacing of the grid, but for two surfaces that
# it lists:
#   10: a level ditch closes on the border in a wedge narrower than a step, so the walk ends 44 ft short of the corner it
#       leaves at, and is counted as over the edge.
#   15: a ditch reaches a border shot at 5% and the ground goes on along another at 0.5%. The walk runs straight off; the
#       key keeps to the ground, as the ground on both sides of that shot slopes back in.
Add-Type -TypeDefinition @'
using System; using System.Collections.Generic; using System.Globalization; using System.IO;
public class Drops {
  List<double[]> P = new List<double[]>(); List<double[]> T = new List<double[]>();  // corners x y z three times, fall x, fall y, grade
  List<double[]> basins = new List<double[]>(), outlets = new List<double[]>(); int[] B; double ox, oy;
  public SortedDictionary<string, double[]> Worst = new SortedDictionary<string, double[]>();
  public List<string> Apart = new List<string>(); int num;
  void Note(string what, double off) {
    if (Math.Abs(off) > 0.02) Apart.Add(string.Format("  surface {0}, {1}: {2:p1} apart", num, what, off));
    double[] w; if (!Worst.TryGetValue(what, out w)) Worst[what] = w = new double[2];
    w[0]++; w[1] = Math.Max(w[1], Math.Abs(off));
  }
  static double Side(double[] a, double[] b, double[] c) { return (b[0]-a[0])*(c[1]-a[1]) - (b[1]-a[1])*(c[0]-a[0]); }
  static bool Meets(double[] a, double[] b, double[] c, double[] d) { return Side(a,b,c)*Side(a,b,d) <= 0 && Side(c,d,a)*Side(c,d,b) <= 0; }
  // A triangle belongs when no shot it can see past the breakline is inside its circle, as in HandMathSurfaces.ps1.
  bool Keep(int[] t) {
    double[] a = P[t[0]], b = P[t[1]], c = P[t[2]]; double w = 2*Side(a,b,c); if (w == 0) return false;
    if (B != null) {
      for (int k = 0; k < 3; k++) {
        int i = t[k], j = t[(k+1)%3];
        if (Array.IndexOf(B, i) < 0 && Array.IndexOf(B, j) < 0 && Meets(P[i], P[j], P[B[0]], P[B[1]])) return false;
      }
      foreach (int e in B) {
        int at = Array.IndexOf(t, e), far = e == B[0] ? B[1] : B[0]; if (at < 0 || Array.IndexOf(t, far) >= 0) continue;
        double[] p = P[t[(at+1)%3]], q = P[t[(at+2)%3]];
        if (Side(P[e], P[far], p) * Side(P[e], P[far], q) < 0 && Meets(p, q, P[e], P[far])) return false;
      }
    }
    double bx = b[0]-a[0], by = b[1]-a[1], cx = c[0]-a[0], cy = c[1]-a[1], bb = bx*bx+by*by, cc = cx*cx+cy*cy;
    double x = a[0] + (cy*bb - by*cc)/w, y = a[1] + (bx*cc - cx*bb)/w, r = Math.Sqrt((x-a[0])*(x-a[0]) + (y-a[1])*(y-a[1]));
    for (int i = 0; i < P.Count; i++) {
      if (Array.IndexOf(t, i) >= 0 || Math.Sqrt((x-P[i][0])*(x-P[i][0]) + (y-P[i][1])*(y-P[i][1])) >= r) continue;
      bool hidden = B != null && Array.IndexOf(B, i) < 0;
      for (int k = 0; hidden && k < 3; k++) hidden = Meets(P[i], P[t[k]], P[B[0]], P[B[1]]);
      if (!hidden) return false;
    }
    return true;
  }
  double[] last;
  static bool On(double[] t, double x, double y) {
    return (t[3]-t[0])*(y-t[1]) - (t[4]-t[1])*(x-t[0]) >= 0 && (t[6]-t[3])*(y-t[4]) - (t[7]-t[4])*(x-t[3]) >= 0
        && (t[0]-t[6])*(y-t[7]) - (t[1]-t[7])*(x-t[6]) >= 0;
  }
  double[] Over(double x, double y) {
    if (last != null && On(last, x, y)) return last;
    foreach (var t in T) if (On(t, x, y)) return last = t;
    return null;
  }
  static double Height(double[] t, double x, double y) { return t[2] - ((x-t[0])*t[9] + (y-t[1])*t[10])*t[11]; }
  // Just off the surface the ground is taken to go on as the nearest face does, so water at the edge can run off it.
  double[] Beside(double x, double y) {
    double[] best = null; double least = -1e99;
    foreach (var t in T) {
      double inside = 1e99;
      for (int k = 0; k < 3; k++) {
        double ax = t[3*k], ay = t[3*k+1], bx = t[(3*k+3)%9]-ax, by = t[(3*k+4)%9]-ay;
        inside = Math.Min(inside, (bx*(y-ay) - by*(x-ax))/Math.Sqrt(bx*bx+by*by));
      }
      if (inside > least) { least = inside; best = t; }
    }
    return best;
  }
  double Ring(double x, double y, double step, double turn) {
    double u = x + step*Math.Cos(turn), v = y + step*Math.Sin(turn); var t = Over(u, v);
    return Height(t ?? Beside(u, v), u, v);
  }
  // The dips all round a spot where the ground does not simply go on falling: look all round it, then more closely.
  // Each is {height, direction}, lowest first.
  List<double[]> Dips(double x, double y, double step) {
    const int M = 48; var dips = new List<double[]>(); var z = new double[M];
    for (int k = 0; k < M; k++) z[k] = Ring(x, y, step, k*2*Math.PI/M);
    for (int k = 0; k < M; k++) {
      double low = z[k], at = k*2*Math.PI/M; if (low > z[(k+1)%M] || low > z[(k+M-1)%M]) continue;
      for (double w = Math.PI/M; w > 1e-9; w /= 2) foreach (double d in new[] {-w, w})
        for (double other; (other = Ring(x, y, step, at+d)) < low; at += d) low = other;
      dips.Add(new[] {low, at});
    }
    dips.Sort((p, q) => p[0].CompareTo(q[0]));
    return dips;
  }
  // Along a dead level ditch from a spot, starting out in one direction: the spots on the way to where the ground falls
  // again or ends, or null when it does neither.
  List<double[]> Along(double x, double y, double step, double turn) {
    var way = new List<double[]>(); double z = Height(Over(x, y), x, y);
    while (true) {
      x += step*Math.Cos(turn); y += step*Math.Sin(turn); way.Add(new[] {x, y});
      var dips = Dips(x, y, step); if (dips.Count > 0 && dips[0][0] < z - 1e-8 || NearEdge(x, y, step)) return way;
      // Every level dip but the one it came by.
      dips.RemoveAll(d => d[0] > z + 1e-8); dips.Sort((p, q) => Math.Cos(p[1]-turn).CompareTo(Math.Cos(q[1]-turn)));
      if (dips.Count < 2) return null;
      turn = dips[dips.Count-1][1];
    }
  }
  bool NearEdge(double x, double y, double step) {
    for (int k = 0; k < 48; k++) if (Over(x + step*Math.Cos(k*Math.PI/24), y + step*Math.Sin(k*Math.PI/24)) == null) return true;
    return false;
  }
  void Run() {
    if (P.Count == 0) return;
    T.Clear(); last = null; num++;
    for (int i = 0; i < P.Count; i++) for (int j = i+1; j < P.Count; j++) for (int k = j+1; k < P.Count; k++) {
      if (!Keep(new[] {i,j,k})) continue;
      double[] a = P[i], b = P[j], c = P[k]; if (Side(a,b,c) < 0) { var s = b; b = c; c = s; }
      // How far the ground rises going a foot east and a foot north, from the plane's normal.
      double ux = b[0]-a[0], uy = b[1]-a[1], uz = b[2]-a[2], vx = c[0]-a[0], vy = c[1]-a[1], vz = c[2]-a[2];
      double nx = uy*vz-uz*vy, ny = uz*vx-ux*vz, nz = ux*vy-uy*vx, h = Math.Sqrt(nx*nx+ny*ny);
      T.Add(new[] {a[0],a[1],a[2],b[0],b[1],b[2],c[0],c[1],c[2], h > 0 ? nx/h : 0, h > 0 ? ny/h : 0, h/nz});
    }
    double x0 = 1e99, x1 = -1e99, y0 = 1e99, y1 = -1e99;
    foreach (var p in P) { x0 = Math.Min(x0,p[0]); x1 = Math.Max(x1,p[0]); y0 = Math.Min(y0,p[1]); y1 = Math.Max(y1,p[1]); }
    const int N = 40; double size = Math.Max(x1-x0, y1-y0), step = size/1000; int total = 0;
    double all = 0; foreach (var b in basins) all += b[2];
    var ended = new double[basins.Count]; var passed = new double[outlets.Count];
    double lost = 0, edge = 0, wantEdge = 0, level = 0, wantLevel = 0;
    for (int i = 0; i < N; i++) for (int j = 0; j < N; j++) {
      double x = x0 + (i+0.5)/N*(x1-x0), y = y0 + (j+0.5)/N*(y1-y0); var t = Over(x, y); if (t == null) continue;
      double st = step; int fine = 0;  // finer steps at the edge, which may be a narrow end of a ditch
      total++; bool flat = false; var near = new bool[outlets.Count];
      while (true) {
        for (int k = 0; k < outlets.Count; k++) if (!near[k]) near[k] = Math.Abs(x-outlets[k][0]) + Math.Abs(y-outlets[k][1]) < 3*step;
        if (t[11] == 0) { flat = true; break; }
        double z = Height(t, x, y), u = x + t[9]*st, v = y + t[10]*st; var next = Over(u, v);
        if (next == null && st == step) { st = step/64; fine = 640; continue; }
        if (fine > 0 && --fine == 0) st = step;
        if (next != null && Height(next, u, v) > z - t[11]*st*0.999) {
          var dips = Dips(x, y, st);
          if (dips[0][0] > z - 1e-8) {
            if (NearEdge(x, y, st)) { t = null; break; }
            List<double[]> way = null;
            foreach (var d in dips) {
              if (d[0] > z + 1e-8) continue;
              var other = Along(x, y, st, d[1]); if (other != null && (way == null || other.Count < way.Count)) way = other;
            }
            if (way == null) break;
            foreach (var w in way)
              for (int k = 0; k < outlets.Count; k++) if (Math.Abs(w[0]-outlets[k][0]) + Math.Abs(w[1]-outlets[k][1]) < 3*step) near[k] = true;
            x = way[way.Count-1][0]; y = way[way.Count-1][1]; t = Over(x, y); dips = Dips(x, y, st);
            if (t == null || NearEdge(x, y, st)) { t = null; break; }
          }
          u = x + st*Math.Cos(dips[0][1]); v = y + st*Math.Sin(dips[0][1]); next = Over(u, v);
        }
        x = u; y = v; t = next; if (t == null) break;
      }
      for (int k = 0; k < outlets.Count; k++) if (near[k]) passed[k]++;
      if (flat) { level++; continue; }
      int best = -1; double close = 6*step;
      for (int k = 0; k < basins.Count; k++) {
        if (basins[k][0] == 2 || (basins[k][0] == 0) != (t == null) || (basins[k][0] == 0 && basins[k][1] == 0)) continue;
        double d = Math.Sqrt(Math.Pow(x-basins[k][3],2) + Math.Pow(y-basins[k][4],2));
        if (d < close) { close = d; best = k; }
      }
      if (best >= 0) ended[best]++; else if (t == null) edge++; else lost++;
    }
    for (int k = 0; k < basins.Count; k++) {
      if (basins[k][0] == 2) wantLevel += basins[k][2];
      else if (basins[k][0] == 0 && basins[k][1] == 0) wantEdge += basins[k][2];
      else Note(basins[k][0] == 1 ? "low spots" : "ditches off the edge", ended[k]/total - basins[k][2]/all);
    }
    Note("drops ending nowhere", lost/total); Note("over the edge", edge/total - wantEdge/all); Note("level ground", level/total - wantLevel/all);
    // An outlet a few steps from a low spot can't be told from it by who passes near.
    foreach (var b in basins) for (int k = 0; k < outlets.Count; k++)
      if (b[0] == 1 && Math.Abs(b[3]-outlets[k][0]) + Math.Abs(b[4]-outlets[k][1]) < 6*step) passed[k] = -1;
    for (int k = 0; k < outlets.Count; k++)
      if (passed[k] < 0) Note("(left out: beside a low spot)", 0); else Note("catchments of ditches", passed[k]/total - outlets[k][2]/all);
    P.Clear(); basins.Clear(); outlets.Clear(); B = null;
  }
  public void Read(string file) {
    foreach (var raw in File.ReadLines(file)) {
      int open = raw.IndexOf('('); if (open < 0) continue; string k = raw.Substring(0, open);
      if (k == "SURFACE") { Run(); ox = double.NaN; continue; }
      var v = Array.ConvertAll(raw.Substring(open+1).TrimEnd(')','\r').Replace("LL","").Split(','), s => double.Parse(s, CultureInfo.InvariantCulture));
      if (k == "SHOT") { if (double.IsNaN(ox)) { ox = v[0]; oy = v[1]; } P.Add(new[] {(v[0]-ox)/1000, (v[1]-oy)/1000, v[2]/1000}); }
      else if (k == "BREAKLINE") B = new[] {(int)v[0], (int)v[1]};
      else if (k == "BASIN") basins.Add(new[] {v[0], v[1], v[2], v[3]-ox/1000, v[4]-oy/1000});
      else if (k == "CATCHMENT" && v[2] == 1) outlets.Add(new[] {v[3]-ox/1000, v[4]-oy/1000, v[6]});
    }
    Run();
  }
}
'@
$d = [Drops]::new()
$d.Read((Join-Path $PSScriptRoot 'HandMathWater.inc'))
foreach ($k in $d.Worst.Keys) { '{0,-24} {1,5} checked, worst disagreement {2:p2} of the surface' -f $k, $d.Worst[$k][0], $d.Worst[$k][1] }
$d.Apart
