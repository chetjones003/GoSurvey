# Second opinion on HandMathTraverses.inc, by other methods in another language: each course is walked as a
# complex number, and each loop is adjusted by condition equations instead of by station coordinates.
$I = [System.Numerics.Complex]::ImaginaryOne
$sec = [math]::PI / 648000
$R = 6371000 / 0.3048
$worst = @{ course = 0.0; adjusted = 0.0; reference = 0.0; ratio = 0.0; ellipse = 0.0; network = 0.0 }
$loops = 0
function Note($what, $error) { $script:worst[$what] = [math]::Max($script:worst[$what], [math]::Abs($error)) }

function Walk($s) {  # -> position, forward azimuth, horizontal distance, elevation
  $az = $s.back + $s.ang * $sec / 10
  $ray = [System.Numerics.Complex]::Exp($I * ($s.zen * $sec / 10)) * ($s.sd / 1000)  # real part up, imaginary part level
  $h = $ray.Imaginary
  @(($s.at + $I * $h * [System.Numerics.Complex]::Exp(-$I * $az)), $az, $h, ($s.z + $ray.Real + ($s.hi - $s.ht) / 1000 + 0.86 * $h * $h / 2 / $R))
}

function Check-Loop($loop, $legs) {
  $m = $legs.Count
  $ang = @($legs | ForEach-Object { $_.ang * $sec / 10 }); $dist = @($legs | ForEach-Object { $_.h })
  $obsA = $ang.Clone(); $obsD = $dist.Clone()
  $sa = 5 * $sec; $sd = @($obsD | ForEach-Object { 0.01 + 3e-6 * $_ })
  for ($pass = 0; $pass -lt 8; $pass++) {
    $pts = @([System.Numerics.Complex]$loop.at); $back = $loop.az; $rays = @()
    for ($k = 0; $k -lt $m; $k++) {
      $az = $back + $ang[$k]; $u = $I * [System.Numerics.Complex]::Exp(-$I * $az)
      $rays += $u; $pts += $pts[-1] + $u * $dist[$k]; $back = $az + [math]::PI
    }
    $a11 = 0; $a12 = 0; $a22 = 0; $w = $pts[$m] - $pts[0]; $B = @()
    for ($k = 0; $k -lt $m; $k++) {
      $t = -$I * ($pts[$m] - $pts[$k])  # how the closing point swings when angle k opens
      $B += , @($t, $rays[$k])
      $w += $t * ($obsA[$k] - $ang[$k]) + $rays[$k] * ($obsD[$k] - $dist[$k])
      foreach ($p in @(@($t, $sa), @($rays[$k], $sd[$k]))) {
        $q = $p[1] * $p[1]; $a11 += $q * $p[0].Real * $p[0].Real; $a12 += $q * $p[0].Real * $p[0].Imaginary; $a22 += $q * $p[0].Imaginary * $p[0].Imaginary
      }
    }
    $det = $a11 * $a22 - $a12 * $a12
    $k1 = ($a22 * $w.Real - $a12 * $w.Imaginary) / $det; $k2 = ($a11 * $w.Imaginary - $a12 * $w.Real) / $det
    $sum = 0
    for ($k = 0; $k -lt $m; $k++) {
      $va = -$sa * $sa * ($B[$k][0].Real * $k1 + $B[$k][0].Imaginary * $k2)
      $vd = -$sd[$k] * $sd[$k] * ($B[$k][1].Real * $k1 + $B[$k][1].Imaginary * $k2)
      $ang[$k] = $obsA[$k] + $va; $dist[$k] = $obsD[$k] + $vd
      $sum += $va * $va / $sa / $sa + $vd * $vd / $sd[$k] / $sd[$k]
    }
  }
  $back = $loop.az; $p = [System.Numerics.Complex]$loop.at
  for ($k = 0; $k -lt $m; $k++) {
    $az = $back + $ang[$k]; $p += $I * [System.Numerics.Complex]::Exp(-$I * $az) * $dist[$k]; $back = $az + [math]::PI
    Note adjusted ([System.Numerics.Complex]::Abs($p - $legs[$k].adj))
  }
  Note reference ([math]::Sqrt($sum / 2) - $loop.ref)
  # The third station's spread: carry the four measurements that place it, less what closing the loop pins down.
  $C = @(0, 0, 0); $G1 = @(0, 0); $G2 = @(0, 0)  # C = ee, en, nn; G = cross terms with the two closures
  for ($k = 0; $k -lt 2; $k++) {
    foreach ($q in @(@((-$I * ($pts[2] - $pts[$k])), $B[$k][0], $sa), @($rays[$k], $B[$k][1], $sd[$k]))) {
      $s2 = $q[2] * $q[2]; $j = $q[0]; $b0 = $q[1]
      $C[0] += $s2 * $j.Real * $j.Real; $C[1] += $s2 * $j.Real * $j.Imaginary; $C[2] += $s2 * $j.Imaginary * $j.Imaginary
      $G1[0] += $s2 * $j.Real * $b0.Real; $G1[1] += $s2 * $j.Real * $b0.Imaginary
      $G2[0] += $s2 * $j.Imaginary * $b0.Real; $G2[1] += $s2 * $j.Imaginary * $b0.Imaginary
    }
  }
  $less = { param($x, $y) ($x[0] * ($a22 * $y[0] - $a12 * $y[1]) + $x[1] * ($a11 * $y[1] - $a12 * $y[0])) / $det }
  $f0 = $sum / 2
  $ee = ($C[0] - (& $less $G1 $G1)) * $f0; $en = ($C[1] - (& $less $G1 $G2)) * $f0; $nn = ($C[2] - (& $less $G2 $G2)) * $f0
  $t = $loop.axis * [math]::PI / 180  # spread along and across the long axis the key gives
  $along = $ee * [math]::Pow([math]::Sin($t), 2) + 2 * $en * [math]::Sin($t) * [math]::Cos($t) + $nn * [math]::Pow([math]::Cos($t), 2)
  Note ellipse ([math]::Sqrt($along) - $loop.major); Note ellipse ([math]::Sqrt($ee + $nn - $along) - $loop.minor)
}

# The 3D adjustment has no short second route, so test what least squares means: moving any coordinate
# either way from the key's answer must raise the weighted sum of squares equally.
function Misfit($p, $loop, $legs) {
  $m = $legs.Count; $sum = 0
  for ($k = 0; $k -lt $m; $k++) {
    $a = $p[$k]; $b = $p[($k + 1) % $m]; $l = $legs[$k]
    $e = $b[0] - $a[0]; $n = $b[1] - $a[1]; $h = [math]::Sqrt($e * $e + $n * $n)
    $ref = if ($k -eq 0) { $loop.az } else { $q = $p[$k - 1]; [math]::Atan2($q[0] - $a[0], $q[1] - $a[1]) }
    $v1 = [math]::IEEERemainder([math]::Atan2($e, $n) - $ref - $l.ang * $sec / 10, 2 * [math]::PI) / (5 * $sec)
    $v2 = ($h - $l.h) / 0.01
    $seen = [math]::Atan2($l.h, $l.sd / 1000 * [math]::Cos($l.zen * $sec / 10) + ($l.hi - $l.ht) / 1000)
    $v3 = ([math]::Atan2($h, $b[2] - $a[2]) + 0.93 * $h / 2 / $R - $seen) / (10 * $sec)
    $sum += $v1 * $v1 + $v2 * $v2 + $v3 * $v3
  }
  $sum
}
function Check-Net($loop, $legs) {
  $p = @(, @($loop.at.Real, $loop.at.Imaginary, $loop.z)) + @($legs[0..($legs.Count - 2)] | ForEach-Object { , $_.net })
  $mid = Misfit $p $loop $legs
  for ($i = 1; $i -lt $p.Count; $i++) { foreach ($c in 0..2) {
    $keep = $p[$i][$c]
    $p[$i][$c] = $keep + 0.01; $up = Misfit $p $loop $legs
    $p[$i][$c] = $keep - 0.01; $down = Misfit $p $loop $legs
    $p[$i][$c] = $keep
    Note network (0.005 * ($up - $down) / ($up + $down - 2 * $mid))
  } }
}

$loop = $null; $legs = @()
foreach ($line in (Get-Content "$PSScriptRoot/HandMathTraverses.inc") + 'END()') {
  $kind, $rest = $line.Split('(', 2)
  $f = @($rest.TrimEnd(')').Replace('"', '').Split(',') | Where-Object { $_ -ne '' } | ForEach-Object { [double]$_ })
  if ($kind -in 'LOOP', 'END') {
    if ($loop) { Check-Loop $loop $legs; Check-Net $loop $legs; Note ratio (($per / [System.Numerics.Complex]::Abs($at - $loop.at) - $loop.ratio) / $loop.ratio); $loops++ }
    if ($kind -eq 'END') { break }
    $at = [System.Numerics.Complex]::new($f[1] / 1000, $f[2] / 1000); $z = $f[3] / 1000; $back = $f[4] * $sec / 10; $per = 0; $legs = @()
    $loop = @{ at = $at; z = $z; az = $back; ref = $f[9]; ratio = $f[8]; major = $f[10]; minor = $f[11]; axis = $f[12] }
    continue
  }
  $s = @{ at = $at; back = $back; z = $z; ang = $f[0]; zen = $f[1]; sd = $f[2]; hi = $f[3]; ht = $f[4] }
  if ($kind -eq 'SIDE') { $s.at = $was.at; $s.back = $was.back; $s.z = $was.z }
  $p, $az, $h, $up = Walk $s
  Note course ([System.Numerics.Complex]::Abs($p - [System.Numerics.Complex]::new($f[5], $f[6]))); Note course ($up - $f[7])
  if ($kind -eq 'LEG') {
    $was = $s; $at = $p; $back = $az + [math]::PI; $z = $up; $per += $h
    $legs += @{ zen = $s.zen; sd = $s.sd; hi = $s.hi; ht = $s.ht; net = @($f[11], $f[12], $f[13]); ang = $s.ang; h = $h; adj = [System.Numerics.Complex]::new($f[9], $f[10]) }
  }
}
"loops $loops  worst: course $($worst.course) ft, adjusted point $($worst.adjusted) ft, reference factor $($worst.reference), precision ratio $($worst.ratio), error ellipse $($worst.ellipse) ft, 3D network $($worst.network) ft"
if ($loops -ne 40 -or $worst.course -gt 1e-7 -or $worst.adjusted -gt 1e-7 -or $worst.reference -gt 1e-6 -or $worst.ratio -gt 1e-6 -or $worst.ellipse -gt 1e-7 -or $worst.network -gt 1e-5) { 'DISAGREES'; exit 1 }
