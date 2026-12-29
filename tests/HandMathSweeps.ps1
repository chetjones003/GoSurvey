# Second opinion on HandMathSweeps.inc, in another language and by the plain meaning of a solid: read what was drawn and typed,
# lay a net of small triangles over the solid's skin, and add up the pyramids from there to one spot. Halving the net five times
# shows where the sums are heading (Romberg). It checks volume, skin, centroid and both sets of moments of every solid,
# and needs AutoCAD for none of them. Nothing here comes from HandMathSweeps.py but the .inc itself:
#  - an outline is carried round a bend by two mirrors; its corners are where the lines they travel along cross
#  - an arc is walked by its chords, so no centre is worked out
#  - a wall's rails meet where Newton's method says they do
# Run: pwsh tests/HandMathSweeps.ps1
$ErrorActionPreference = 'Stop'
Add-Type -TypeDefinition @'
using System; using System.Collections.Generic; using System.Globalization; using System.IO; using System.Linq;
public class Skins {
  public SortedDictionary<string, double[]> Worst = new SortedDictionary<string, double[]>();
  static readonly CultureInfo C = CultureInfo.InvariantCulture;
  // ---- places and mirrors
  static double[] V(double x, double y, double z) { return new[] {x, y, z}; }
  static double[] Add(double[] a, double[] b, double k = 1) { return V(a[0]+k*b[0], a[1]+k*b[1], a[2]+k*b[2]); }
  static double Dot(double[] a, double[] b) { return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]; }
  static double[] Cross(double[] a, double[] b) { return V(a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]); }
  static double Len(double[] a) { return Math.Sqrt(Dot(a, a)); }
  static double[] Unit(double[] a) { return Add(V(0,0,0), a, 1/Len(a)); }
  static double[] Mirror(double[] p, double[] n) { return Add(p, n, -2*Dot(p, n)/Dot(n, n)); }
  static double[] Spin(double[] p, double t) { double c = Math.Cos(t), s = Math.Sin(t); return V(c*p[0]-s*p[1], s*p[0]+c*p[1], p[2]); }
  static double[] Carry(double[] p, double[] from, double[] to) {  // the short way round from one direction to another
    if (Len(Add(from, to)) < 1e-12) return V(p[0], -p[1], -p[2]);
    return Mirror(Mirror(p, from), Add(from, to));
  }
  static void Must(bool ok, string what) { if (!ok) throw new Exception(what); }

  // ---- one leg of an outline or a path
  class Leg {
    public double[] A, B; public double Turn;
    public Leg(double[] a, double[] b, double turn) { A = a; B = b; Turn = turn; }
    public double[] At(double u) {
      if (Turn == 0) return Add(A, Add(B, A, -1), u);
      return Add(A, Spin(Add(B, A, -1), Turn*(u-1)/2), Math.Sin(Turn*u/2)/Math.Sin(Turn/2));
    }
    public double[] Way(double u) { return Unit(Turn == 0 ? Add(B, A, -1) : Spin(Add(B, A, -1), Turn*(u-0.5))); }
    public double[] Beside(double u, double off) { return Add(At(u), Cross(V(0,0,1), Way(u)), off); }
  }
  class Shape { public bool Closed; public List<double[]> P = new List<double[]>(); public List<double> Bulge = new List<double>();
    public List<Leg> Legs() { var l = new List<Leg>(); int n = P.Count;
      for (int i = 0; i < (Closed ? n : n-1); i++) l.Add(new Leg(P[i], P[(i+1)%n], 4*Math.Atan(Bulge[i]))); return l; }
    public double[] Middle() { var m = V(0,0,0); foreach (var p in P) m = Add(m, p, 1.0/P.Count); return m; } }

  // ---- the sums: volume, skin, three first moments, six second moments
  double[] sum, flat, seat;  // seat: a spot near the solid's middle, where the pyramids meet
  void Tri(double[] a, double[] b, double[] c, bool curved) {
    a = Add(a, seat, -1); b = Add(b, seat, -1); c = Add(c, seat, -1);
    var n = Cross(Add(b, a, -1), Add(c, a, -1)); double v = Dot(a, n)/6;
    sum[0] += v; if (curved) sum[1] += Len(n)/2; else flat = Add(flat, n, 0.5);
    var s = Add(Add(a, b), c);
    for (int i = 0, k = 5; i < 3; i++) { sum[2+i] += v*s[i]/4;
      for (int j = i; j < 3; j++) sum[k++] += v/20*(a[i]*a[j]+b[i]*b[j]+c[i]*c[j]+s[i]*s[j]); }
  }
  void Net(Func<double, double, double[]> at, int n, int m, bool curved) {  // n across, m along
    var row = new double[n+1][]; for (int i = 0; i <= n; i++) row[i] = at((double)i/n, 0);
    for (int j = 1; j <= m; j++) { var next = new double[n+1][]; for (int i = 0; i <= n; i++) next[i] = at((double)i/n, (double)j/m);
      for (int i = 0; i < n; i++) { Tri(row[i], row[i+1], next[i+1], curved); Tri(row[i], next[i+1], next[i], curved); } row = next; }
  }
  void Flat(Action lay) { flat = V(0,0,0); lay(); sum[1] += Len(flat); }
  void Lid(List<Func<double, double[]>> ring, int n, bool back) {
    var mid = V(0,0,0); foreach (var c in ring) mid = Add(mid, c(0), 1.0/ring.Count);
    Flat(() => { foreach (var c in ring) for (int i = 0; i < n; i++) { var p = c((double)i/n); var q = c((i+1.0)/n); if (back) Tri(mid, q, p, false); else Tri(mid, p, q, false); } });
  }

  // ---- the three commands
  static double[] Cross2(double[] a, double[] d, double[] b, double[] e) {  // where two lines cross
    var n = Cross(d, e); double s = Dot(Add(b, a, -1), Cross(e, n))/Dot(n, n); var p = Add(a, d, s);
    var gap = Add(p, b, -1); Must(Len(Add(gap, e, -Dot(gap, e))) < 1e-9, "the lines a corner travels along do not cross"); return p;
  }
  void Sweep(Shape ring, Shape way, bool turns, int n) {
    var outline = ring.Legs(); var path = way.Legs(); int K = path.Count, Q = outline.Count; var mid = ring.Middle(); var up = V(0,0,1);
    Func<int, bool> bent = k => Len(Cross(path[(k+K-1)%K].Way(1), path[k%K].Way(0))) > 1e-9;
    // How the outline sits at the start of each leg.
    var sit = new Func<double[], double[]>[K+1]; double[] first = path[0].Way(0);
    if (turns) sit[0] = p => Carry(p, up, first); else sit[0] = p => p;
    for (int k = 0; k < K; k++) { int i = k; var here = path[k]; var before = sit[k];
      if (!turns) { sit[k+1] = before; continue; }
      double[] a = here.Way(1), b = path[(k+1)%K].Way(0); bool bend = (k+1 < K || way.Closed) && bent(k+1);
      sit[k+1] = p => { var q = Spin(before(p), here.Turn); return bend ? Carry(q, a, b) : q; };
    }
    Func<int, double[], double[]> start = (k, p) => {  // an outline corner at joint k
      int now = k % K; bool ends = !way.Closed && (k == 0 || k == K);
      if (!turns || ends || !bent(k)) { if (k == K) { var last = path[K-1]; return Add(last.B, Spin(sit[K-1](p), turns ? last.Turn : 0)); } return Add(path[k].A, sit[k](p)); }
      int was = (k+K-1) % K; Must(path[was].Turn == 0 && path[now].Turn == 0, "a corner beside an arc");
      return Cross2(Add(path[was].A, sit[was](p)), path[was].Way(0), Add(path[now].A, sit[now](p)), path[now].Way(0));
    };
    if (way.Closed) foreach (var c in outline) { var p = Add(c.A, mid, -1); Must(Len(Add(start(0, p), start(K, p), -1)) < 1e-9, "the ring does not close"); }
    foreach (var c in outline) for (int k = 0; k < K; k++) {
      int kk = k; var leg = path[k];
      if (leg.Turn == 0) {
        bool still = c.Turn == 0;
        var from = new double[n+1][]; var to = new double[n+1][];
        for (int i = 0; i <= n; i++) { var p = Add(c.At((double)i/n), mid, -1); from[i] = start(k, p); to[i] = start(k+1, p); }
        int m = still ? 1 : n;
        Net((u, v) => { int i = (int)Math.Round(u*n); return Add(from[i], Add(to[i], from[i], -1), v); }, n, m, true);
      } else Net((u, v) => Add(leg.At(v), Spin(sit[kk](Add(c.At(u), mid, -1)), turns ? leg.Turn*v : 0)), n, n, true);
    }
    if (way.Closed) return;
    Lid(outline.Select(c => (Func<double, double[]>)(u => start(0, Add(c.At(u), mid, -1)))).ToList(), n, true);
    Lid(outline.Select(c => (Func<double, double[]>)(u => start(K, Add(c.At(u), mid, -1)))).ToList(), n, false);
  }
  void Loft(List<Shape> rings, int n) {
    var all = rings.Select(r => r.Legs()).ToList();
    for (int k = 0; k+1 < all.Count; k++) for (int j = 0; j < all[k].Count; j++) { var a = all[k][j]; var b = all[k+1][j];
      Net((u, v) => Add(a.At(u), Add(b.At(u), a.At(u), -1), v), n, n, true); }
    Lid(all[0].Select(c => (Func<double, double[]>)c.At).ToList(), n, true);
    Lid(all[all.Count-1].Select(c => (Func<double, double[]>)c.At).ToList(), n, false);
  }
  static double[] Meet(Leg p, Leg q, double off) {  // how far along each leg their rails cross
    double s = 1, t = 0;
    for (int i = 0; i < 60; i++) {
      var gap = Add(q.Beside(t, off), p.Beside(s, off), -1); if (Len(gap) < 1e-13) break; const double h = 1e-6;
      var a = Add(p.Beside(s+h, off), p.Beside(s-h, off), -1); var b = Add(q.Beside(t+h, off), q.Beside(t-h, off), -1);
      double d = (a[0]*b[1]-a[1]*b[0])/(2*h); s += (gap[0]*b[1]-gap[1]*b[0])/d; t += (gap[0]*a[1]-gap[1]*a[0])/d;
    }
    Must(Len(Add(q.Beside(t, off), p.Beside(s, off), -1)) < 1e-11, "the rails do not meet"); return new[] {s, t};
  }
  void Wall(List<Leg> path, bool closed, double w, double h, string side, int n) {
    int K = path.Count; double[] offs = side == "L" ? new[] {0, -w} : side == "C" ? new[] {w/2, -w/2} : new[] {w, 0};
    var from = new double[2, K]; var to = new double[2, K];
    for (int r = 0; r < 2; r++) for (int k = 0; k < K; k++) { to[r, k] = 1; }
    for (int r = 0; r < 2; r++) for (int k = 0; k < K; k++) { int b = (k+K-1)%K;
      if ((k == 0 && !closed) || Len(Cross(path[b].Way(1), path[k].Way(0))) < 1e-9) continue;
      var m = Meet(path[b], path[k], offs[r]); to[r, b] = m[0]; from[r, k] = m[1]; }
    Func<int, int, double, double, double[]> rail = (r, k, u, z) => Add(path[k].Beside(from[r, k]+(to[r, k]-from[r, k])*u, offs[r]), V(0,0,1), z);
    for (int k = 0; k < K; k++) { int i = k;
      Net((u, v) => rail(0, i, 1-u, v*h), n, 1, true); Net((u, v) => rail(1, i, u, v*h), n, 1, true); }
    foreach (bool top in new[] {true, false}) Flat(() => { for (int k = 0; k < K; k++) { int i = k; double z = top ? h : 0;
      Net((u, v) => { double x = top ? u : 1-u; return Add(rail(1, i, x, z), Add(rail(0, i, x, z), rail(1, i, x, z), -1), v); }, n, 1, false); } });
    if (closed) return;
    Net((u, v) => Add(rail(0, 0, 0, v*h), Add(rail(1, 0, 0, v*h), rail(0, 0, 0, v*h), -1), u), 1, 1, true);
    Net((u, v) => Add(rail(1, K-1, 1, v*h), Add(rail(0, K-1, 1, v*h), rail(1, K-1, 1, v*h), -1), u), 1, 1, true);
  }

  // ---- reading the key
  static decimal[] Places(string s) { return s.Split(',').Select(x => decimal.Parse(x.Trim(), NumberStyles.Float, C)).ToArray(); }
  static double[] Numbers(string s) { return s.Split(',').Select(x => double.Parse(x, C)).ToArray(); }
  static string Inside(string s) { int a = s.IndexOf('('); return s.Substring(a+1, s.LastIndexOf(')')-a-1); }
  void Check(string what, double off) { double[] w; if (!Worst.TryGetValue(what, out w)) Worst[what] = w = new double[2]; w[0]++; w[1] = Math.Max(w[1], off); Must(!double.IsNaN(off), what); }
  public int Bad;
  public void Run(string file) {
    var cases = new List<List<string>>(); foreach (var l in File.ReadLines(file)) { if (l.StartsWith("//")) continue; if (l.StartsWith("CASE")) cases.Add(new List<string>()); cases[cases.Count-1].Add(l); }
    for (int number = 0; number < cases.Count; number++) One(number, cases[number]);
  }
  void One(int number, List<string> lines) {
    decimal[] zero = null; var shapes = new List<Shape>(); var typed = new List<string>(); double[] solid = null; var moments = new List<double[]>(); decimal[] centre = null;
    Func<decimal[], double[]> near = p => { if (zero == null) zero = p; return V((double)(p[0]-zero[0]), (double)(p[1]-zero[1]), (double)(p[2]-zero[2])); };
    foreach (var l in lines) {
      if (l.StartsWith("ROUND")) { var p = Places(Inside(l)); decimal r = p[3]/1000; var s = new Shape {Closed = true};
        foreach (int k in new[] {1, -1}) { s.P.Add(near(new[] {p[0]/1000+k*r, p[1]/1000, p[2]/1000})); s.Bulge.Add(1); } shapes.Add(s); }
      if (l.StartsWith("SHAPE")) shapes.Add(new Shape {Closed = Inside(l) == "1"});
      if (l.StartsWith("POINT")) { var p = Places(Inside(l)); var s = shapes[shapes.Count-1]; s.P.Add(near(new[] {p[0]/1000, p[1]/1000, p[2]/1000})); s.Bulge.Add((double)p[3]); }
      if (l.StartsWith("TYPE")) typed.Add(Inside(l).Trim('"'));
      if (l.StartsWith("SOLID")) { solid = Numbers(Inside(l)); centre = Places(Inside(l)).Skip(2).ToArray(); }
      if (l.StartsWith("MOMENTS")) moments.Add(Numbers(Inside(l)));
    }
    string kind; Action<int> build;
    if (typed.Contains("LOFT")) { kind = "loft"; build = n => Loft(shapes, n); }
    else if (typed.Contains("SWEEP")) { bool turns = !typed.Contains("A N"); kind = turns ? "sweep" : "sweep, A N"; build = n => Sweep(shapes[0], shapes[1], turns, n); }
    else { kind = "wall"; double h = double.Parse(typed[1].Substring(2), C), w = double.Parse(typed[2].Substring(2), C); string side = typed[3].Substring(2);
      List<Leg> path; bool closed;
      if (typed[4] == "O") { path = shapes[0].Legs(); closed = shapes[0].Closed; }
      else { path = new List<Leg>(); closed = false; bool arc = false; double[] at = near(Places(typed[4]));
        foreach (var t in typed.Skip(5)) { if (t == "A") arc = true; else if (t == "L") arc = false; else if (t == "") break;
          else if (t == "C") { path.Add(new Leg(at, path[0].A, 0)); closed = true; }
          else { var p = near(Places(t)); double turn = 0; if (arc) { var on = path[path.Count-1].Way(1); var to = Add(p, at, -1); turn = 2*Math.Atan2(on[0]*to[1]-on[1]*to[0], Dot(on, to)); }
            path.Add(new Leg(at, p, turn)); at = p; } } }
      build = n => Wall(path, closed, w, h, side, n); }
    // Halve the net again and again; what is left of the error goes by even powers.
    seat = V(0,0,0); sum = new double[11]; build(8); seat = V(sum[2]/sum[0], sum[3]/sum[0], sum[4]/sum[0]);
    var rows = new List<double[]>();
    for (int step = 0, n = 8; step < 5; step++, n *= 2) { sum = new double[11]; build(n); var now = sum; if (now[0] < 0) for (int i = 0; i < 11; i++) if (i != 1) now[i] = -now[i];
      var next = new List<double[]> {now}; double four = 4;
      foreach (var old in rows) { var last = next[next.Count-1]; next.Add(last.Select((x, i) => x+(x-old[i])/(four-1)).ToArray()); four *= 4; } rows = next; }
    var s1 = rows[rows.Count-1]; double vol = s1[0]; var c = V(s1[2]/vol, s1[3]/vol, s1[4]/vol);
    var world = new double[3]; for (int i = 0; i < 3; i++) world[i] = (double)centre[i];
    // The second moments are xx xy xz yy yz zz, about the seat; move them to the centroid, then to 0,0,0.
    // Products carry the minus sign MASSPROP shows.
    int[] I = {0,0,0,1,1,2}, J = {0,1,2,1,2,2}; Func<double[], double[]> about = to => { var m = new double[6];
      for (int k = 0; k < 6; k++) m[k] = s1[5+k]-vol*c[I[k]]*c[J[k]]+vol*to[I[k]]*to[J[k]]; return new[] {m[3]+m[5], m[0]+m[5], m[0]+m[3], -m[1], -m[2], -m[4]}; };
    double size = Math.Pow(vol, 1.0/3);
    var off = new List<double> {Math.Abs(vol/solid[0]-1), Math.Abs(s1[1]/solid[1]-1), 0, 0, 0};
    for (int i = 0; i < 3; i++) off[2] = Math.Max(off[2], Math.Abs(seat[i]+c[i]-(double)(centre[i]-zero[i]))/size);
    var mine = new[] {about(V(0,0,0)), about(world)};
    for (int set = 0; set < 2; set++) for (int k = 0; k < 6; k++) off[3+set] = Math.Max(off[3+set], Math.Abs(mine[set][k]-moments[set][k])/moments[set].Take(3).Max());
    string[] names = {"volume", "skin", "centroid", "moments", "moments about 0,0"};
    for (int i = 0; i < 5; i++) { Check(kind+": "+names[i], off[i]); if (!(off[i] < 1e-8)) { Bad++; Console.WriteLine("case {0} {1} {2}: off by {3:e1}", number, kind, names[i], off[i]); } }
  }
}
'@
$skins = New-Object Skins
$skins.Run((Join-Path $PSScriptRoot 'HandMathSweeps.inc'))
foreach ($w in $skins.Worst.GetEnumerator()) { '{0,-32} {1,4} solids, worst {2:e1}' -f $w.Key, $w.Value[0], $w.Value[1] }
if ($skins.Bad) { throw "$($skins.Bad) figures disagree with the key" }
