# Second opinion on HandMathZones.inc, in another language and with other formulas: Snyder's tan(pi/4 - lat/2) form of
# the Lambert cone, Krueger's series in n for the Transverse Mercator, and complex numbers for ground to grid.
Add-Type -ReferencedAssemblies System.Runtime.Numerics, System.Linq, System.Collections, System.Console @'
using System; using System.Collections.Generic; using System.Globalization; using System.Numerics;
public static class Zones {
  const double A = 6378137, F = 1 / 298.257222101, Ft = 1200.0 / 3937; static readonly double E2 = F * (2 - F), Ecc = Math.Sqrt(E2);
  static double R(double d, double m) { return (d + m / 60) * Math.PI / 180; }
  static double M(double p) { return Math.Cos(p) / Math.Sqrt(1 - E2 * Math.Sin(p) * Math.Sin(p)); }
  static double T(double p) { double s = Ecc * Math.Sin(p); return Math.Tan(Math.PI / 4 - p / 2) / Math.Pow((1 - s) / (1 + s), Ecc / 2); }
  static double[] Cone(double s, double n, double o, double lon0, double e0, double n0, double p, double l) {
    double k = Math.Log(M(s) / M(n)) / Math.Log(T(s) / T(n)), f = M(s) / (k * Math.Pow(T(s), k));
    double r0 = A * f * Math.Pow(T(o), k), r = A * f * Math.Pow(T(p), k), g = k * (l - lon0);
    return new[] { e0 + r * Math.Sin(g), n0 + r0 - r * Math.Cos(g), r * k / (A * M(p)) };
  }
  static readonly double N = F / (2 - F);
  static readonly double[] Al = { N/2 - 2*N*N/3 + 5*N*N*N/16 + 41*N*N*N*N/180, 13*N*N/48 - 3*N*N*N/5 + 557*N*N*N*N/1440, 61*N*N*N/240 - 103*N*N*N*N/140, 49561*N*N*N*N/161280 };
  static Complex Tm(double p, double dl) {
    double s = Math.Sin(p), t = Math.Sinh(Math.Atanh(s) - Ecc * Math.Atanh(Ecc * s));
    var z = new Complex(Math.Atan2(t, Math.Cos(dl)), Math.Atanh(Math.Sin(dl) / Math.Sqrt(1 + t * t))); var w = z;
    for (int j = 0; j < 4; j++) w += Al[j] * Complex.Sin(2 * (j + 1) * z);
    return w * (A / (1 + N) * (1 + N * N / 4 + N * N * N * N / 64));   // north + i east
  }
  static double[] Cyl(double k0, double o, double lon0, double e0, double p, double l) {
    var w = Tm(p, l - lon0); double h = 1e-3, m = Math.Sqrt(1 - E2 * Math.Sin(p) * Math.Sin(p));
    double k = Complex.Abs(Tm(p, l - lon0 + h) - Tm(p, l - lon0 - h)) * 4 / 3 - Complex.Abs(Tm(p, l - lon0 + 2 * h) - Tm(p, l - lon0 - 2 * h)) / 6;
    return new[] { e0 + k0 * w.Imaginary, k0 * (w.Real - Tm(o, 0).Real), k0 * k / (2 * h * A * Math.Cos(p) / m) };
  }
  static double[] Grid(string z, double p, double l) {
    switch (z) {
      case "TX83-NCF": case "TX83-NC": return Cone(R(32,8), R(33,58), R(31,40), -R(98,30), 600000, 2000000, p, l);
      case "TX83-CF": return Cone(R(30,7), R(31,53), R(29,40), -R(100,20), 700000, 3000000, p, l);
      case "TX83-SF": return Cone(R(26,10), R(27,50), R(25,40), -R(98,30), 300000, 5000000, p, l);
      case "LA83-SF": return Cone(R(29,18), R(30,42), R(28,30), -R(91,20), 1000000, 0, p, l);
      case "CA83-VF": return Cone(R(34,2), R(35,28), R(33,30), -R(118,0), 2000000, 500000, p, l);
      case "FL83-EF": return Cyl(1 - 1.0 / 17000, R(24,20), -R(81,0), 200000, p, l);
      case "GA83-WF": return Cyl(1 - 1.0 / 10000, R(30,0), -R(84,10), 700000, p, l);
      case "AZ83-CIF": return Cyl(1 - 1.0 / 10000, R(31,0), -R(111,55), 213360, p, l);
      case "UTM83-16": return Cyl(0.9996, 0, -R(87,0), 500000, p, l);
    }
    throw new Exception(z);
  }
  static double Unit(string z) { return z == "AZ83-CIF" ? 0.3048 : z.EndsWith("F") ? Ft : 1; }
  public static void Run(string file) {
    double place = 0, scale = 0, shot = 0; int places = 0, shots = 0; string zone = ""; double[] g = null;
    foreach (var line in System.IO.File.ReadLines(file)) {
      int open = line.IndexOf('('); if (open < 0) continue;
      var name = line.Substring(0, open); var f = line.Substring(open + 1).TrimEnd(')').Split(',');
      Func<int, double> n = i => double.Parse(f[i], CultureInfo.InvariantCulture);
      if (name == "ZONE") zone = f[0].Trim('"');
      else if (name == "PLACE") {
        double r = Math.PI / 180 / 3600 / 100000; var v = Grid(zone, n(0) * r, n(1) * r); double u = Unit(zone);
        place = Math.Max(place, Math.Max(Math.Abs(v[0] / u - n(2)), Math.Abs(v[1] / u - n(3)))); scale = Math.Max(scale, Math.Abs(v[2] - n(4))); places++;
      } else if (name == "GROUND") { zone = f[0].Trim('"'); g = new double[f.Length]; for (int i = 1; i < f.Length; i++) g[i] = n(i); }
      else if (name == "SHOT") {
        double tenth = Math.PI / 6480000, R0 = A / Unit(zone);
        Complex local = new Complex(g[2], g[3]), grid = new Complex(g[4], g[5]);
        Complex turn = g[1] == 2 ? (new Complex(g[12], g[13]) - grid) / (new Complex(g[10], g[11]) - local) : Complex.Exp(Complex.ImaginaryOne * (g[8] - g[9]) * tenth);
        var at = (grid + (new Complex(n(0), n(1)) - local) * turn / Complex.Abs(turn) * (g[6] / 1e12) * R0 / (R0 + g[7] / 1000)) / 1000;
        shot = Math.Max(shot, Complex.Abs(at - new Complex(n(2), n(3)))); shots++;
      }
    }
    Console.WriteLine($"{places} places: worst position {place:G3} units, worst scale factor {scale:G3}");
    Console.WriteLine($"{shots} ground shots: worst {shot:G3} units");
  }
}
'@
[Zones]::Run((Join-Path $PSScriptRoot 'HandMathZones.inc'))
