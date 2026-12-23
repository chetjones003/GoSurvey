$ErrorActionPreference = "Stop"
# Second opinion on HandMathSections.inc in ordinary doubles: the circle through each three shots is found by its centre,
# heights by weighing the three shots, and each road point by the chord and deflection angle a curve is staked with.
# Heights taken between the breaks catch a break left out.
$worst = [ordered]@{ road = 0.0; height = 0.0; between = 0.0 }; $count = @{}
function Note($what, $off) { $script:worst[$what] = [math]::Max($script:worst[$what], [math]::Abs($off)); $script:count[$what]++ }
function Read-Height($x, $y) {
  foreach ($t in $script:faces) {
    $dx = $x - $t[0]; $dy = $y - $t[1]
    $b = ($dx * $t[6] - $dy * $t[5]) / $t[8]; $c = ($dy * $t[3] - $dx * $t[4]) / $t[8]
    if ($b -ge -1e-9 -and $c -ge -1e-9 -and $b + $c -le 1 + 1e-9) { return $t[2] + $b * ($t[7][0] - $t[2]) + $c * ($t[7][1] - $t[2]) }
  }
  return $null
}
function Find-Faces {
  $script:faces = @(); $n = $shots.Count
  for ($i = 0; $i -lt $n; $i++) { for ($j = $i + 1; $j -lt $n; $j++) { for ($k = $j + 1; $k -lt $n; $k++) {
    $a = $shots[$i]; $ax = $shots[$j][0] - $a[0]; $ay = $shots[$j][1] - $a[1]; $bx = $shots[$k][0] - $a[0]; $by = $shots[$k][1] - $a[1]
    $d = $ax * $by - $ay * $bx
    if ([math]::Abs($d) -lt 1e-9) { continue }
    $p = $ax * $ax + $ay * $ay; $q = $bx * $bx + $by * $by
    $cx = ($by * $p - $ay * $q) / 2 / $d; $cy = ($ax * $q - $bx * $p) / 2 / $d; $r = $cx * $cx + $cy * $cy; $empty = $true
    foreach ($s in $shots) {
      $ex = $s[0] - $a[0] - $cx; $ey = $s[1] - $a[1] - $cy
      if ($ex * $ex + $ey * $ey -lt $r * (1 - 1e-10)) { $empty = $false; break }
    }
    if ($empty) { $script:faces += , @($a[0], $a[1], $a[2], $ax, $ay, $bx, $by, @($shots[$j][2], $shots[$k][2]), $d) }
  } } }
}
foreach ($line in Get-Content "$PSScriptRoot/HandMathSections.inc") {
  if ($line -notmatch '^(\w+)\((.*)\)$') { continue }
  $what = $Matches[1]; $v = $Matches[2] -replace 'LL|"' -split ', '
  if ($what -eq 'GROUND') { $shots = @(); $faces = $null }
  elseif ($what -eq 'SHOT') {
    if (-not $shots.Count) { $ox = [decimal]$v[0]; $oy = [decimal]$v[1] }
    $shots += , @([double](([decimal]$v[0] - $ox) / 1000), [double](([decimal]$v[1] - $oy) / 1000), ([double]$v[2] / 1000))
  } elseif ($what -eq 'ROAD') {
    if ($null -eq $faces) { Find-Faces }
    $x0 = [double](([decimal]$v[0] - $ox) / 1000); $y0 = [double](([decimal]$v[1] - $oy) / 1000); $az = [double]$v[2] / 10000
    $t0 = [double]$v[3] / 1000; $r = [double]$v[4] / 1000; $turn = if ($v[6] -eq '1') { 1 } else { -1 }; $step = [double]$v[7] / 1000; $at = 0
  } elseif ($what -eq 'LINE') {
    $go = $step * $at++; $on = [math]::Min($go, $t0); $a = $az * [math]::PI / 180
    $x = $x0 + $on * [math]::Sin($a); $y = $y0 + $on * [math]::Cos($a)
    if ($go -gt $t0) {
      $half = ($go - $t0) / $r / 2; $chord = 2 * $r * [math]::Sin($half)
      $x += $chord * [math]::Sin($a + $turn * $half); $y += $chord * [math]::Cos($a + $turn * $half); $a += 2 * $turn * $half
    }
    $ux = [math]::Cos($a); $uy = -[math]::Sin($a); $last = $null
    Note 'road' ($x - [double]([decimal]$v[1] - $ox / 1000)); Note 'road' ($y - [double]([decimal]$v[2] - $oy / 1000))
    Note 'road' ($ux - [double]$v[3]); Note 'road' ($uy - [double]$v[4])
  } elseif ($what -eq 'POINT') {
    $t = [double]$v[0]; $z = [double]$v[1]
    Note 'height' ((Read-Height ($x + $t * $ux) ($y + $t * $uy)) - $z)
    if ($last) {
      foreach ($part in 0.1, 0.37, 0.5, 0.82) {
        $m = $last[0] + $part * ($t - $last[0]); $h = Read-Height ($x + $m * $ux) ($y + $m * $uy)
        if ($last[2] -eq '1') { Note 'between' ($h - ($last[1] + $part * ($z - $last[1]))) } elseif ($null -ne $h) { Note 'between' 1 }
      }
    }
    $last = @($t, $z, $v[2])
  }
}
$worst.Keys | ForEach-Object { '{0,-10} {1,6} checked, worst {2:g3}' -f $_, $count[$_], $worst[$_] }
if (($worst.Values | Measure-Object -Maximum).Maximum -gt 1e-6) { 'DISAGREES'; exit 1 }
'agrees'
