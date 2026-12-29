$ErrorActionPreference = "Stop"
# Second opinion on HandMathEdits.inc, in another language and by other methods. Moves, turns and scales are redone as
# complex numbers from the typed text; mirrors by folding each spot over the line; arrays by stepping; ALIGN by checking
# that no small change of the fit gets the control any closer. Offsets: every new corner and every new piece's middle
# must be the typed distance from the original line or circle, on the right side. No code or formula is shared.
Add-Type -TypeDefinition @'
using System; using System.Collections.Generic; using System.Globalization; using System.IO; using System.Numerics;
public static class Edits {
  static double N(string s) { return double.Parse(s, NumberStyles.Float, CultureInfo.InvariantCulture); }
  static Dictionary<string, double> worst = new Dictionary<string, double>(); static Dictionary<string, int> count = new Dictionary<string, int>();
  static void Note(string what, double off) { double w; worst.TryGetValue(what, out w); worst[what] = Math.Max(w, double.IsNaN(off) ? 1e9 : Math.Abs(off)); int c; count.TryGetValue(what, out c); count[what] = c + 1; }
  static double Deg(string t) {
    double sign = t.StartsWith("-") ? -1 : 1; var p = t.TrimStart('-').Split('d', 'm', 's'); double v = N(p[0]);
    if (p.Length > 1 && p[1] != "") v += N(p[1]) / 60; if (p.Length > 2 && p[2] != "") v += N(p[2]) / 3600; return sign * v; }
  static string name; static decimal e, n; static List<string> typed; static List<string[]> spots;
  static Complex P(string t) { var p = t.Split(','); return new Complex((double)(decimal.Parse(p[0], CultureInfo.InvariantCulture) - e), (double)(decimal.Parse(p[1], CultureInfo.InvariantCulture) - n)); }
  static Complex Turn(double degClockwise) { return Complex.FromPolarCoordinates(1, -degClockwise * Math.PI / 180); }
  static double Azimuth(Complex d) { return Math.Atan2(d.Real, d.Imaginary) * 180 / Math.PI; }
  static double Miss(List<Complex> src, List<Complex> dst, Complex k, Complex t) { double s = 0; for (int i = 0; i < src.Count; i++) { var d = k * src[i] + t - dst[i]; s += d.Real * d.Real + d.Imaginary * d.Imaginary; } return s; }
  static void Finish(List<Complex> start) {
    if (name == null) return; int per = start.Count, copies = spots.Count / per; var q = typed; string kind = name.Split(' ')[0];
    var got = new List<Complex>(); foreach (var s in spots) got.Add(new Complex((double)(decimal.Parse(s[3], CultureInfo.InvariantCulture) - e), (double)(decimal.Parse(s[4], CultureInfo.InvariantCulture) - n)));
    if (kind == "ALIGN") {
      var src = new List<Complex>(); var dst = new List<Complex>(); for (int i = 0; i + 1 < q.Count; i += 2) { src.Add(P(q[i])); dst.Add(P(q[i + 1])); }
      Complex k = (got[1] - got[0]) / (start[1] - start[0]), t = got[0] - k * start[0], mid = 0; foreach (var c in src) mid += c / src.Count;
      for (int i = 0; i < per; i++) Note("align: one fit for all", (k * start[i] + t - got[i]).Magnitude);
      bool rigid = name.EndsWith("RIGID"); if (rigid) Note("align: no scale", (k.Magnitude - 1) * 1000);
      double best = Miss(src, dst, k, t);                                  // a least-squares fit is level in every direction
      foreach (var d in new[] { new Complex(1e-6, 0), new Complex(0, 1e-6) }) {
        Note("align: cannot do better", (Miss(src, dst, k, t + 1000 * d) - Miss(src, dst, k, t - 1000 * d)) / 1000 );
        if (rigid && d.Imaginary == 0) continue; var step = rigid ? k * d : d;    // turn or stretch about the middle of the control
        Note("align: cannot do better", (Miss(src, dst, k + step, t - step * mid) - Miss(src, dst, k - step, t + step * mid)) / 1000 );
      } return; }
    for (int c = 0; c < copies; c++) for (int i = 0; i < per; i++) {
      Complex z = start[i], w = z;
      if (kind == "MOVE" || kind == "COPY") w = c == copies - 1 ? z + P(q[1]) - P(q[0]) : z;
      else if (kind == "ROTATE") { if (c == copies - 1) { double turn;
          if (q[1] == "R") { double was = Azimuth(P(q[3]) - P(q[2])), to = q[4] == "P" ? Azimuth(P(q[6]) - P(q[5])) : Deg(q[4]); turn = to - was; } else turn = Deg(q[q.Count - 1]);
          w = P(q[0]) + (z - P(q[0])) * Turn(turn); } }
      else if (kind == "SCALE") { double f = q[1] != "R" ? N(q[1]) : (q.Count == 6 ? (P(q[5]) - P(q[4])).Magnitude : N(q[4])) / (P(q[3]) - P(q[2])).Magnitude; w = P(q[0]) + (z - P(q[0])) * f; }
      else if (kind == "MIRROR") { if (c == copies - 1) { Complex a = P(q[0]), u = P(q[1]) - a; u /= u.Magnitude; var d = z - a; double off = d.Imaginary * u.Real - d.Real * u.Imaginary; w = z - 2 * off * u * Complex.ImaginaryOne; } }
      else if (q[0] == "R") { int cols = int.Parse(q[1]); w = z; for (int s = 0; s < c % cols; s++) w += N(q[2]); for (int s = 0; s < c / cols; s++) w += new Complex(0, N(q[4])); }
      else { double fill = N(q[3]); int m = int.Parse(q[2]); var step = Turn(-(Math.Abs(fill) == 360 ? fill / m : fill / (m - 1))); var d = z - P(q[1]); for (int s = 0; s < c; s++) d *= step; w = P(q[1]) + d; }
      Note(kind.ToLower(), (w - got[c * per + i]).Magnitude); } }

  class Leg { public Complex a, b, c; public double r, side; }             // side: +1 curving left, -1 right, 0 straight
  static Leg Make(Complex a, Complex b, double size) { var l = new Leg { a = a, b = b }; if (Math.Abs(size) < 1e-12) return l;
    // three points on the arc give its circle
    var m = (a + b) / 2 - Complex.ImaginaryOne * (b - a) * size / 2; Complex p = b - a, q = m - a; double x = 2 * (p.Real * q.Imaginary - p.Imaginary * q.Real);
    double pp = p.Real * p.Real + p.Imaginary * p.Imaginary, qq = q.Real * q.Real + q.Imaginary * q.Imaginary;
    l.c = a + new Complex((q.Imaginary * pp - p.Imaginary * qq) / x, (p.Real * qq - q.Real * pp) / x); l.r = (l.c - a).Magnitude; l.side = Math.Sign(size); return l; }
  static double Left(Leg l, Complex p) { if (l.side == 0) { var u = (l.b - l.a) / (l.b - l.a).Magnitude; var d = p - l.a; return d.Imaginary * u.Real - d.Real * u.Imaginary; } return l.side * (l.r - (p - l.c).Magnitude); }
  static void Path(bool closed, double d, List<string[]> from, List<string[]> to) {
    decimal ox = decimal.Parse(from[0][0]) / 1000, oy = decimal.Parse(from[0][1]) / 1000; Func<string, decimal> D = s => decimal.Parse(s, NumberStyles.Float, CultureInfo.InvariantCulture);
    var src = new List<Complex>(); var size = new List<double>(); foreach (var c in from) { src.Add(new Complex((double)(D(c[0]) / 1000 - ox), (double)(D(c[1]) / 1000 - oy))); size.Add(N(c[2]) / 1e6); }
    var dst = new List<Complex>(); var dsize = new List<double>(); foreach (var c in to) { dst.Add(new Complex((double)(D(c[0]) - ox), (double)(D(c[1]) - oy))); dsize.Add(N(c[2])); }
    int legs = closed ? src.Count : src.Count - 1, pieces = closed ? dst.Count : dst.Count - 1, at = 0;
    for (int i = 0; i < legs; i++) { var leg = Make(src[i], src[(i + 1) % src.Count], size[i]); if (at >= pieces) { Note("offset", 1e9); return; }
      Complex p = dst[at], q = dst[(at + 1) % dst.Count], m = (p + q) / 2 - Complex.ImaginaryOne * (q - p) * dsize[at] / 2;
      foreach (var s in new[] { p, q, m }) Note("offset", Left(leg, s) - d);
      if (leg.side == 0) { var u = (leg.b - leg.a); var v = q - p; if (u.Real * v.Real + u.Imaginary * v.Imaginary <= 0) Note("offset", 1e9); } else if (Math.Sign(dsize[at]) != Math.Sign(leg.side)) Note("offset", 1e9);
      at++;
      bool isJoin = at < pieces && (i + 1 < legs || closed) && at + (legs - i - 1) < pieces + 0 && Joins(src, size, dst, dsize, legs, i, at, d);
      if (isJoin) { var corner = src[(i + 1) % src.Count]; Complex a = dst[at], b = dst[(at + 1) % dst.Count], mid = (a + b) / 2 - Complex.ImaginaryOne * (b - a) * dsize[at] / 2;
        foreach (var s in new[] { a, b, mid }) Note("offset join", (s - corner).Magnitude - Math.Abs(d)); at++; } }
    if (at != pieces) Note("offset", 1e9); }
  static bool Joins(List<Complex> src, List<double> size, List<Complex> dst, List<double> dsize, int legs, int i, int at, double d) {
    var corner = src[(i + 1) % src.Count]; if (dsize[at] == 0) return false; Complex a = dst[at], b = dst[(at + 1) % dst.Count], mid = (a + b) / 2 - Complex.ImaginaryOne * (b - a) * dsize[at] / 2;
    var next = Make(corner, src[(i + 2) % src.Count], size[(i + 1) % src.Count]); return Math.Abs((mid - corner).Magnitude - Math.Abs(d)) < 1e-6 && Math.Abs(Left(next, mid) - d) > 1e-6 || Math.Abs(dsize[at]) < 1e-6 && size[(i + 1) % src.Count] == 0; }

  public static string Check(string file) {
    List<Complex> start = null; List<string[]> from = null, to = null; bool closed = false; double d = 0; double[] oval = null;
    Action flush = () => { if (from != null) Path(closed, d, from, to); from = null; if (name != null) { if (start == null) { } } };
    // where everything stood: the first COPY leaves its originals alone
    var lines = File.ReadAllLines(file); bool copy = false; decimal ce = 0, cn = 0; start = new List<Complex>();
    foreach (var l in lines) { if (l.StartsWith("EDIT(")) { if (start.Count > 0) break; copy = l.Contains("\"COPY\""); var p = l.Substring(5).TrimEnd(')').Split(new[] { ", " }, 0); ce = decimal.Parse(p[1]) / 1000; cn = decimal.Parse(p[2]) / 1000; }
      else if (copy && l.StartsWith("SPOT(0, ")) { var p = l.Substring(5).TrimEnd(')').Split(new[] { ", " }, 0); start.Add(new Complex((double)(decimal.Parse(p[3], CultureInfo.InvariantCulture) - ce), (double)(decimal.Parse(p[4], CultureInfo.InvariantCulture) - cn))); } }
    foreach (var l in lines) { int o = l.IndexOf('('); if (o < 0 || l.StartsWith("//")) continue; string what = l.Substring(0, o); var p = l.Substring(o + 1, l.Length - o - 2).Split(new[] { ", " }, 0);
      if (what == "TYPE") { typed.Add(l.Substring(o + 2, l.Length - o - 4)); continue; } if (what == "SPOT") { spots.Add(p); continue; }
      if (what == "CORNER") { from.Add(p); continue; } if (what == "MOVED") { to.Add(p); continue; }
      if (what == "RIM") { // the nearest spot on the ellipse, by narrowing in on it
        double x = (double)(decimal.Parse(p[0], CultureInfo.InvariantCulture) - (decimal)oval[0]), y = (double)(decimal.Parse(p[1], CultureInfo.InvariantCulture) - (decimal)oval[1]);
        Func<double, double> away = t => { double c = Math.Cos(t), s = Math.Sin(t); return new Complex(x - oval[2] * c + oval[3] * oval[4] * s, y - oval[3] * c - oval[2] * oval[4] * s).Magnitude; };
        double best = 0; for (int i = 1; i < 720; i++) if (away(i * Math.PI / 360) < away(best)) best = i * Math.PI / 360; double lo = best - 0.01, hi = best + 0.01;
        for (int i = 0; i < 100; i++) { double m1 = lo + (hi - lo) / 3, m2 = hi - (hi - lo) / 3; if (away(m1) < away(m2)) hi = m2; else lo = m1; }
        double a = Math.Sqrt(oval[2] * oval[2] + oval[3] * oval[3]), u = (x * oval[2] + y * oval[3]) / a / a, v = (y * oval[2] - x * oval[3]) / a / a / oval[4]; double sign = u * u + v * v > 1 ? 1 : -1;
        Note("ellipse", sign * away(lo) - oval[5]); continue; }
      flush(); Finish(start); name = null;
      if (what == "EDIT") { name = p[0].Trim('"'); e = decimal.Parse(p[1]) / 1000; n = decimal.Parse(p[2]) / 1000; typed = new List<string>(); spots = new List<string[]>(); }
      if (what == "PATH") { closed = p[0] == "true"; d = N(p[1]) / 1000; from = new List<string[]>(); to = new List<string[]>(); }
      if (what == "OVAL") oval = new[] { N(p[0]) / 1000, N(p[1]) / 1000, N(p[2]) / 1000, N(p[3]) / 1000, N(p[4]) / 1e6, N(p[5]) / 1000 }; }
    flush(); Finish(start); string r = ""; bool bad = false;
    foreach (var k in worst.Keys) { r += string.Format("{0,-24} {1,6} checked, worst {2:g3}\n", k, count[k], worst[k]); bad |= worst[k] > 1e-6; }
    return r + (bad ? "DISAGREES" : "agrees"); }
}
'@
$said = [Edits]::Check("$PSScriptRoot/HandMathEdits.inc"); $said
if ($said.EndsWith('DISAGREES')) { exit 1 }
