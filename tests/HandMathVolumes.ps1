# Second opinion on HandMathVolumes.inc, in another language and by another method: cut the ground into thin
# cross-sections, measure cut and fill area on each, and add them up (the average-end-area idea). No triangles are cut
# against triangles. The sections have a width, so it agrees to about a part in a hundred thousand, not to the last digit.
param([string]$Key = 'HandMathVolumes.inc')
Add-Type -TypeDefinition @'
using System; using System.Collections.Generic;
public class Sections {
  public List<double[]> P = new List<double[]>(), Q = new List<double[]>(), R = new List<double[]>();
  public List<int[]> F = new List<int[]>(), G = new List<int[]>();
  static List<double[]> Slice(List<double[]> pts, List<int[]> faces, double x) {  // y0, z0, y1, z1 along the section
    var got = new List<double[]>();
    foreach (var f in faces) {
      var e = new List<double[]>();
      for (int i = 0; i < 3; i++) {
        var a = pts[f[i]]; var b = pts[f[(i + 1) % 3]];
        if ((a[0] < x) == (b[0] < x)) continue;
        double t = (x - a[0]) / (b[0] - a[0]);
        e.Add(new[] { a[1] + t * (b[1] - a[1]), a[2] + t * (b[2] - a[2]) });
      }
      if (e.Count == 2) { if (e[0][0] > e[1][0]) e.Reverse(); got.Add(new[] { e[0][0], e[0][1], e[1][0], e[1][1] }); }
    }
    return got;
  }
  static double Z(double[] s, double y) { return s[2] == s[0] ? s[1] : s[1] + (y - s[0]) / (s[2] - s[0]) * (s[3] - s[1]); }
  public double[] Run(int n) {
    double lo = 1e99, hi = -1e99; var sum = new double[5];
    double ox = P[0][0], oy = P[0][1];
    foreach (var l in new[] { P, Q, R }) foreach (var p in l) { p[0] -= ox; p[1] -= oy; }
    foreach (var p in P) { lo = Math.Min(lo, p[0]); hi = Math.Max(hi, p[0]); }
    double h = (hi - lo) / n;
    for (int k = 0; k < n; k++) {
      double x = lo + (k + 0.5) * h;
      var a = Slice(P, F, x); var b = Slice(Q, G, x);
      var r = new List<double>();
      for (int i = 0; i < R.Count; i++) {
        var u = R[i]; var v = R[(i + 1) % R.Count];
        if ((u[0] < x) != (v[0] < x)) r.Add(u[1] + (x - u[0]) / (v[0] - u[0]) * (v[1] - u[1]));
      }
      r.Sort();
      if (R.Count == 0) { r.Add(-1e99); r.Add(1e99); }
      foreach (var s in a) foreach (var t in b) for (int i = 0; i + 1 < r.Count; i += 2) {
        double y0 = Math.Max(Math.Max(s[0], t[0]), r[i]), y1 = Math.Min(Math.Min(s[2], t[2]), r[i + 1]);
        if (y1 <= y0) continue;
        double d0 = Z(s, y0) - Z(t, y0), d1 = Z(s, y1) - Z(t, y1), w = y1 - y0;
        sum[0] += w;
        double up = d0 >= 0 && d1 >= 0 ? 1 : d0 <= 0 && d1 <= 0 ? 0 : Math.Max(d0, d1) / Math.Abs(d0 - d1);
        double top = up == 1 ? (d0 + d1) / 2 * w : up == 0 ? 0 : Math.Max(d0, d1) / 2 * up * w;
        sum[1] += up * w; sum[2] += (1 - up) * w; sum[3] += top; sum[4] += top - (d0 + d1) / 2 * w;
      }
    }
    for (int i = 0; i < 5; i++) sum[i] *= h;
    return sum;
  }
}
'@
$names = 'common area', 'cut area', 'fill area', 'cut', 'fill'
$worst = [double[]]::new(5); $pairs = 0
foreach ($line in Get-Content (Join-Path $PSScriptRoot $Key)) {
  if ($line -notmatch '^([A-Z_]+)\((.*)\)$') { continue }
  $kind = $matches[1]; $v = @($matches[2].Replace('LL', '') -split ', ')
  switch ($kind) {
    'PAIR' { $s = [Sections]::new() }
    'BASE_POINT' { $s.P.Add([double[]]@(($v[0] / 1000), ($v[1] / 1000), ($v[2] / 1000))) }
    'OTHER_POINT' { $s.Q.Add([double[]]@(($v[0] / 1000), ($v[1] / 1000), ($v[2] / 1000))) }
    'BASE_FACE' { $s.F.Add([int[]]$v) }
    'OTHER_FACE' { $s.G.Add([int[]]$v) }
    'RING' { $s.R.Add([double[]]@(($v[0] / 1000), ($v[1] / 1000))) }
    'ANSWER' {
      $got = $s.Run(20000); $pairs++
      # Judged against the whole job: the common area, or cut and fill together.
      for ($i = 0; $i -lt 5; $i++) {
        $size = if ($i -lt 3) { [double]$v[0] } else { [double]$v[3] + [double]$v[4] }
        if ($size -eq 0) { $size = 1 }
        $worst[$i] = [math]::Max($worst[$i], [math]::Abs($got[$i] - [double]$v[$i]) / $size)
      }
    }
  }
}
"$pairs pairs; worst disagreement as a share of the job:"
for ($i = 0; $i -lt 5; $i++) { '{0,-12} {1:e2}' -f $names[$i], $worst[$i] }
