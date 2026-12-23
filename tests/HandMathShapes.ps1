# Second opinion on HandMathShapes.inc, in another language and by the plain meaning of length: put a great many points on
# the curve and add up the chords. Twice the points cuts the shortfall to a quarter, so two sums give the length itself.
# Each quarter of an ellipse and each span of a spline is done apart, with its points crowded toward the ends.
Add-Type -TypeDefinition @'
using System; using System.Collections.Generic; using System.Globalization; using System.IO;
public class Chords {
  public SortedDictionary<string, double[]> Worst = new SortedDictionary<string, double[]>();
  void Check(string what, double got, double want) {
    double[] w; if (!Worst.TryGetValue(what, out w)) Worst[what] = w = new double[2];
    w[0]++; w[1] = Math.Max(w[1], Math.Abs(got-want)/Math.Max(Math.Abs(want), 1e-9));
  }
  static double Sum(Func<double, double[]> at, double a, double b, int n) {
    double sum = 0, keep = 0; double[] p = at(a);
    for (int i = 1; i <= n; i++) {
      double u = (double)i/n, share = u*u*u*(10 + u*(6*u - 15)); var q = at(i == n ? b : a + share*(b-a));
      double leg = Math.Sqrt((q[0]-p[0])*(q[0]-p[0]) + (q[1]-p[1])*(q[1]-p[1])) - keep, next = sum + leg;
      keep = (next - sum) - leg; sum = next; p = q;
    }
    return sum;
  }
  static double Along(Func<double, double[]> at, double a, double b) {
    double one = Sum(at, a, b, 200000), two = Sum(at, a, b, 400000); return two + (two-one)/3;
  }
  static double Basis(int i, int p, double u, double[] k) {  // Cox-de Boor, straight from the definition
    if (p == 0) return k[i] <= u && u < k[i+1] ? 1 : 0;
    double l = k[i+p] > k[i] ? (u-k[i])/(k[i+p]-k[i])*Basis(i, p-1, u, k) : 0;
    return l + (k[i+p+1] > k[i+1] ? (k[i+p+1]-u)/(k[i+p+1]-k[i+1])*Basis(i+1, p-1, u, k) : 0);
  }
  static double Spline(int kind, List<double[]> pts) {
    int n = pts.Count; double sum = 0;
    if (kind == 1) {  // round and round: each piece blends four points by the uniform cubic's own weights
      for (int i = 0; i < n; i++) {
        var p = new[] {pts[i], pts[(i+1)%n], pts[(i+2)%n], pts[(i+3)%n]};
        sum += Along(t => { double s = 1-t; double[] w = {s*s*s/6, (3*t*t*t-6*t*t+4)/6, (-3*t*t*t+3*t*t+3*t+1)/6, t*t*t/6};
          return new[] {w[0]*p[0][0]+w[1]*p[1][0]+w[2]*p[2][0]+w[3]*p[3][0], w[0]*p[0][1]+w[1]*p[1][1]+w[2]*p[2][1]+w[3]*p[3][1]}; }, 0, 1);
      }
      return sum;
    }
    if (kind == 0) {
      var k = new double[n+4]; for (int i = 0; i < n+4; i++) k[i] = Math.Max(0, Math.Min(n-3, i-3));
      for (int s = 0; s < n-3; s++)
        sum += Along(t => { double x = 0, y = 0;
          if (t >= n-3) return pts[n-1];
          for (int i = 0; i < n; i++) { double w = Basis(i, 3, t, k); x += w*pts[i][0]; y += w*pts[i][1]; } return new[] {x, y}; }, s, s+1);
      return sum;
    }
    // Through the points: slopes that match curvature from piece to piece and leave none at the ends, found by going round
    // until they settle.
    var h = new double[n-1]; for (int i = 0; i < n-1; i++) h[i] = Math.Sqrt(Math.Pow(pts[i+1][0]-pts[i][0],2) + Math.Pow(pts[i+1][1]-pts[i][1],2));
    var m = new double[2][]; 
    for (int a = 0; a < 2; a++) {
      m[a] = new double[n];
      for (int turn = 0; turn < 400; turn++) {
        m[a][0] = (3*(pts[1][a]-pts[0][a])/h[0] - m[a][1])/2;
        for (int i = 1; i < n-1; i++)
          m[a][i] = (3*((pts[i+1][a]-pts[i][a])/h[i]/h[i] + (pts[i][a]-pts[i-1][a])/h[i-1]/h[i-1]) - m[a][i-1]/h[i-1] - m[a][i+1]/h[i]) / (2/h[i-1] + 2/h[i]);
        m[a][n-1] = (3*(pts[n-1][a]-pts[n-2][a])/h[n-2] - m[a][n-2])/2;
      }
    }
    for (int i = 0; i < n-1; i++)
      sum += Along(t => { var q = new double[2]; for (int a = 0; a < 2; a++)
        q[a] = pts[i][a]*(1+2*t)*(1-t)*(1-t) + h[i]*m[a][i]*t*(1-t)*(1-t) + pts[i+1][a]*t*t*(3-2*t) + h[i]*m[a][i+1]*t*t*(t-1); return q; }, 0, 1);
    return sum;
  }
  public void Read(string file) {
    List<double[]> pts = null; double[] flow = null, first = null;
    Action finish = () => { if (flow != null) Check(new[] {"open splines", "closed splines", "splines through points"}[(int)flow[0]], Spline((int)flow[0], pts), flow[1]); flow = null; };
    foreach (var raw in File.ReadLines(file)) {
      int open = raw.IndexOf('('); if (open < 0 || raw.StartsWith("//")) continue; string k = raw.Substring(0, open);
      var v = Array.ConvertAll(raw.Substring(open+1).TrimEnd(')','\r').Replace("LL","").Split(','), s => double.Parse(s, CultureInfo.InvariantCulture));
      if (k == "THROUGH") { if (first == null) first = v; pts.Add(new[] {(v[0]-first[0])/1000, (v[1]-first[1])/1000}); continue; }
      finish();
      if (k == "FLOWING") { flow = v; first = null; pts = new List<double[]>(); }
      if (k == "BEND") { double r = v[2]/1000, a = v[4]*Math.PI/6480000; Check("arcs", Along(t => new[] {r*Math.Cos(t), r*Math.Sin(t)}, 0, Math.Abs(a)), v[5]); }
      if (k == "ROUND") { double r = v[2]/1000; Check("circles", Along(t => new[] {r*Math.Cos(t), r*Math.Sin(t)}, 0, 2*Math.PI), v[3]); Check("circle areas", v[3]*v[3]/4/Math.PI, v[4]); }
      if (k == "OVAL") {
        double a = v[7], b = v[8], s = v[5]*Math.PI/6480000, e = s + v[6]*Math.PI/6480000, lo = Math.Min(s, e), hi = Math.Max(s, e), sum = 0, q = Math.PI/2, area = 0;
        for (double from = lo; from < hi - 1e-12;) {
          double to = Math.Min(hi, (Math.Floor(from/q + 1e-9) + 1)*q); sum += Along(t => new[] {a*Math.Cos(t), b*Math.Sin(t)}, from, to); from = to;
        }
        Check("ellipses", sum, v[9]);
        for (int i = 0; i < 200000; i++) {  // the slice between the curve and its chord, fanned from its start
          double t0 = lo + (hi-lo)*i/200000, t1 = lo + (hi-lo)*(i+1)/200000;
          area += ((Math.Cos(t0)-Math.Cos(lo))*(Math.Sin(t1)-Math.Sin(lo)) - (Math.Cos(t1)-Math.Cos(lo))*(Math.Sin(t0)-Math.Sin(lo)))*a*b/2;
        }
        Check("ellipse areas", area, v[10]);
      }
    }
    finish();
  }
}
'@
$c = [Chords]::new()
$c.Read((Join-Path $PSScriptRoot 'HandMathShapes.inc'))
foreach ($k in $c.Worst.Keys) { '{0,-24} {1,3} checked, worst disagreement {2:e1} of the answer' -f $k, $c.Worst[$k][0], $c.Worst[$k][1] }
