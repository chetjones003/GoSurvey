# Second opinion on HandMathCurves.inc, in another language and with the surveying handbook's formulas: chord and
# tangent formulas for arcs, the X = L(1 - t^2/10 + ...) and Y = L(t/3 - t^3/42 + ...) series for spirals, and
# "PVC elevation + g1 x + r x^2 / 2" for vertical curves.
$I = [System.Numerics.Complex]::ImaginaryOne
$tenth = [math]::PI / 6480000
$worst = [ordered]@{ node = 0.0; point = 0.0; bearing = 0.0; offset = 0.0; spiral = 0.0; curve = 0.0; corner = 0.0; crossing = 0.0; station = 0; level = 0.0; grade = 0.0 }
$count = @{}
function Note($what, $error) { $script:worst[$what] = [math]::Max($script:worst[$what], [math]::Abs($error)) }
function Turn($a) { [System.Numerics.Complex]::Exp($I * $a) }                      # ahead + i right
function Ray($az) { $I * [System.Numerics.Complex]::Exp(-$I * $az) }               # east + i north
function Handbook($rate, $t) {                                                     # from the spiral's flat end
  $theta = $rate * $t * $t / 2; $x = 0.0; $y = 0.0; $term = 1.0
  for ($n = 0; $n -lt 80; $n++) {
    if ($n % 2 -eq 0) { $x += $term / (2 * $n + 1) * $(if ($n % 4) { -1 } else { 1 }) } else { $y += $term / (2 * $n + 1) * $(if ($n % 4 -eq 3) { -1 } else { 1 }) }
    $term *= $theta / ($n + 1)
  }
  [System.Numerics.Complex]::new($t * $x, $t * $y)
}
function Walk($p, $s) {                                                            # -> move (ahead + i right), turn
  $hand = if ($p.right) { 1 } else { -1 }
  $k0 = if ($p.r0) { 1000 / $p.r0 * $hand } else { 0.0 }; $k1 = if ($p.r1) { 1000 / $p.r1 * $hand } else { 0.0 }
  $len = $p.len / 1000
  if ($k0 -eq $k1) {
    if ($k0 -eq 0) { return @([System.Numerics.Complex]$s, 0.0) }
    $half = $k0 * $s / 2
    return @(((Turn $half) * (2 / $k0 * [math]::Sin($half))), ($k0 * $s))
  }
  $rate = ($k1 - $k0) / $len; $turn = ($k0 + $rate * $s / 2) * $s; $t0 = $k0 / $rate
  if ([math]::Max([math]::Abs($rate * $t0 * $t0 / 2), [math]::Abs($rate * ($t0 + $s) * ($t0 + $s) / 2)) -lt 4) {
    return @((((Handbook $rate ($t0 + $s)) - (Handbook $rate $t0)) * (Turn (-$rate * $t0 * $t0 / 2))), $turn)
  }
  $n = 4000; $h = $s / $n; $sum = [System.Numerics.Complex]::Zero                   # radii nearly alike, or wound up tight: Simpson's rule
  for ($j = 0; $j -le $n; $j++) {
    $u = $j * $h; $w = if ($j -eq 0 -or $j -eq $n) { 1 } elseif ($j % 2) { 4 } else { 2 }
    $sum += (Turn (($k0 + $rate * $u / 2) * $u)) * $w
  }
  @(($sum * $h / 3), $turn)
}
function Place($at, $az, $move) { $at + (Ray $az) * [System.Numerics.Complex]::Conjugate($move) }
function Z($a, $b) { [System.Numerics.Complex]::new([double]$a, [double]$b) }
function Gap($a, $b) { [System.Numerics.Complex]::Abs($a - $b) }
function Degrees($what, $rad, $deg) { $d = [math]::Abs($rad * 180 / [math]::PI - [double]$deg) % 360; Note $what ([math]::Min($d, 360 - $d)) }

$paths = @(); $node = 0
foreach ($line in Get-Content (Join-Path $PSScriptRoot 'HandMathCurves.inc')) {
  if ($line -notmatch '^([A-Z]+)\((.*)\)$') { continue }
  $kind = $matches[1]; $v = @($matches[2].Replace('LL', '') -split ', '); $count[$kind]++
  switch ($kind) {
    'PATH' { $path = @{ pieces = @(); nodes = @((Z ($v[0] / 1000) ($v[1] / 1000))); az = @([double]$v[2] * $tenth); from = @(0.0) }; $paths += $path; $node = 0 }
    'PIECE' { $path.pieces += @{ len = [double]$v[1]; r0 = [double]$v[2]; r1 = [double]$v[3]; right = $v[4] -eq 'true' } }
    'NODE' {
      $p = $path.pieces[$node]; $m = Walk $p ($p.len / 1000)
      Note node (Gap (Place $path.nodes[$node] $path.az[$node] $m[0]) (Z $v[0] $v[1]))
      $path.nodes += Z $v[0] $v[1]; $path.az += $path.az[$node] + $m[1]; $path.from += $path.from[$node] + $p.len; $node++
      Degrees bearing $path.az[$node] $v[2]
    }
    'AT' {
      $k = 0; while ($path.from[$k + 1] -lt [double]$v[0]) { $k++ }
      $m = Walk $path.pieces[$k] (([double]$v[0] - $path.from[$k]) / 1000)
      $at = Place $path.nodes[$k] $path.az[$k] $m[0]; $az = $path.az[$k] + $m[1]
      Note point (Gap $at (Z $v[1] $v[2])); Degrees bearing $az $v[3]
      Note offset (Gap ($at + (Ray ($az + [math]::PI / 2)) * ($v[4] / 1000)) (Z $v[5] $v[6]))
    }
    'SPIRALDATA' {
      $k = [int]$v[0]; $p = $path.pieces[$k]; $r = ($p.r0 + $p.r1) / 1000; $len = $p.len / 1000; $theta = $len / 2 / $r
      $xy = Handbook (1 / $r / $len) $len
      $tl = $xy.Real - $xy.Imaginary / [math]::Tan($theta)
      $spi = if ($p.r0) { $path.nodes[$k + 1] - (Ray $path.az[$k + 1]) * $tl } else { $path.nodes[$k] + (Ray $path.az[$k]) * $tl }
      $want = @(($theta * 180 / [math]::PI), [math]::Sqrt($r * $len), $xy.Real, $xy.Imaginary, ($xy.Imaginary - $r * (1 - [math]::Cos($theta))), ($xy.Real - $r * [math]::Sin($theta)), $tl, ($xy.Imaginary / [math]::Sin($theta)), $spi.Real, $spi.Imaginary)
      for ($j = 0; $j -lt 10; $j++) { Note spiral ($want[$j] - [double]$v[$j + 1]) }
    }
    'CURVE' {
      $r = $v[3] / 1000; $d = [double]$v[4] * $tenth; $half = $d / 2; $az = [double]$v[2] * $tenth; $hand = if ($v[5] -eq 'true') { 1 } else { -1 }
      $pc = Z ($v[0] / 1000) ($v[1] / 1000); $t = if ($d -lt [math]::PI) { $r * [math]::Tan($half) } else { 0 }
      $want = @(($r * $d), $t, (2 * $r * [math]::Sin($half)), $(if ($t) { $t * [math]::Tan($d / 4) } else { 0 }), (2 * $r * [math]::Pow([math]::Sin($d / 4), 2)), (5729.5779513082320877 / $r), $(if ($r -gt 50) { 2 * [math]::Asin(50 / $r) * 180 / [math]::PI } else { 0 }))
      for ($j = 0; $j -lt 7; $j++) { Note curve ($want[$j] - [double]$v[$j + 6]) }
      Note curve (Gap ($pc + (Ray $az) * $t) (Z $v[13] $v[14]))
      Note curve (Gap ($pc + (Ray ($az + $hand * $d / 4)) * (2 * $r * [math]::Sin($d / 4))) (Z $v[15] $v[16]))
      Note curve (Gap ($pc + (Ray ($az + $hand * $half)) * $want[2]) (Z $v[17] $v[18]))
      Note curve (Gap ($pc + (Ray ($az + $hand * [math]::PI / 2)) * $r) (Z $v[19] $v[20]))
    }
    'CORNER' {  # walk it from the first tangent; the last joint must sit on the ahead tangent at its tangent distance
      $a = Z ($v[0] / 1000) ($v[1] / 1000); $pi = Z $v[2] $v[3]; $b = Z $v[4] $v[5]; $r = [double]$v[6]; $right = $v[9] -eq 'true'
      $u = ($pi - $a) / (Gap $pi $a); $w = ($b - $pi) / (Gap $b $pi); $q = $w / $u
      $d = [math]::Abs([math]::Atan2($q.Imaginary, $q.Real)); $az = [math]::Atan2($u.Real, $u.Imaginary)
      $joint = 0; $at = $pi - $u * [double]$v[10]; Note corner (Gap $at (Z $v[13] $v[14])); $long = Gap $at $a
      $mid = $r / 1000 * $d - ($v[7] / 1000 + $v[8] / 1000) / 2
      foreach ($p in @(@{ len = [double]$v[7]; r0 = 0.0; r1 = $r }, @{ len = $mid * 1000; r0 = $r; r1 = $r }, @{ len = [double]$v[8]; r0 = $r; r1 = 0.0 })) {
        if (-not $p.len) { continue }
        $p.right = $right; $m = Walk $p ($p.len / 1000); $at = Place $at $az $m[0]; $az += $m[1]; $joint++; $long += $p.len / 1000
        Note corner (Gap $at (Z $v[13 + 2 * $joint] $v[14 + 2 * $joint]))
      }
      Note corner (Gap $at ($pi + $w * [double]$v[11])); Note corner ($long + (Gap $at $b) - [double]$v[12])
    }
    'CROSSING' {
      $p = @{ len = [double]$v[5]; r0 = [double]$v[6]; r1 = [double]$v[7]; right = $v[8] -eq 'true' }
      $az = [double]$v[11] * [math]::PI / 180; $m = Walk $p ($v[12] / 1000)
      Note crossing (Gap (Place (Z $v[9] $v[10]) $az $m[0]) (Z $v[2] $v[3]))
      $on = $paths[[int]$v[0]]; $k = 0; while ($on.from[$k + 1] -lt [double]$v[1]) { $k++ }
      $n = Walk $on.pieces[$k] (([double]$v[1] - $on.from[$k]) / 1000)
      Note crossing (Gap (Place $on.nodes[$k] $on.az[$k] $n[0]) (Z $v[2] $v[3]))
      $cut = [math]::Abs([math]::Sin($az + $m[1] - $on.az[$k] - $n[1])); Note crossing (([math]::Asin($cut) * 180 / [math]::PI - [double]$v[13]) / 1000)
    }
    'STATION' {
      $value = [math]::Round([decimal]$v[0] / 1000, [int]$v[2], [MidpointRounding]::AwayFromZero); $size = [math]::Abs($value); $base = [decimal][math]::Pow(10, [int]$v[1])
      $major = [math]::Floor($size / $base); $zeros = '0' * [int]$v[1] + $(if ([int]$v[2]) { '.' + '0' * [int]$v[2] })
      $text = $(if ($value -lt 0) { '-' }) + "$major+" + ($size - $major * $base).ToString($zeros)
      if ($text -ne $v[3].Trim('"')) { $worst.station++; "station: $line -> $text" }
    }
    'PROFILE' { $pvi = @() }
    'PVI' { $pvi += , @([decimal]$v[0], [decimal]$v[1], [decimal]$v[2]) }
    'LEVEL' {
      $s = [decimal]$v[0]; $k = 0; while ($k + 2 -lt $pvi.Count -and $pvi[$k + 1][0] -le $s) { $k++ }
      $g = @(for ($j = 0; $j + 1 -lt $pvi.Count; $j++) { ($pvi[$j + 1][1] - $pvi[$j][1]) / ($pvi[$j + 1][0] - $pvi[$j][0]) })
      $z = $pvi[$k + 1][1] - $g[$k] * ($pvi[$k + 1][0] - $s); $grade = $g[$k]
      for ($j = 1; $j + 1 -lt $pvi.Count; $j++) {
        $long = $pvi[$j][2]; $x = $s - ($pvi[$j][0] - $long / 2)
        if ($long -and $x -ge 0 -and $x -le $long) {
          $r = ($g[$j] - $g[$j - 1]) / $long; $z = $pvi[$j][1] - $g[$j - 1] * $long / 2 + $g[$j - 1] * $x + $r * $x * $x / 2; $grade = $g[$j - 1] + $r * $x
        }
      }
      Note level ([double]($z / 1000 - [decimal]$v[1])); Note grade ([double]($grade - [decimal]$v[2]))
    }
  }
}
$count.GetEnumerator() | Sort-Object Name | ForEach-Object { "{0,-11} {1}" -f $_.Name, $_.Value }
'worst disagreement:'; $worst
