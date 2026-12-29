$ErrorActionPreference = "Stop"
# Second opinion on HandMathFeatureLines.inc, the way a curve is staked: radius from chord and middle ordinate, then
# deflection angle and chord from the start of the arc. Offsets are taken from each start corner, so no digits are lost.
$worst = [ordered]@{ row = 0.0; shown = 0.0; added = 0.0; graded = 0.0 }; $count = @{}
function Note($what, $off) { $script:worst[$what] = [math]::Max($script:worst[$what], [math]::Abs($off)); $script:count[$what]++ }
$verts = @(); $legs = $null
foreach ($line in Get-Content "$PSScriptRoot/HandMathFeatureLines.inc") {
  if ($line -notmatch '^(\w+)\((.*)\)$') { continue }
  $what = $Matches[1]; $v = $Matches[2] -replace '"' -split ', '
  if ($what -eq 'LINE') { $closed = $v[0] -eq 'true'; $verts = @(); $legs = $null; $row = 0; $added = 0; $graded = 0; continue }
  if ($what -eq 'VERT') { $verts += , @($v | ForEach-Object { [decimal]$_ }); continue }
  $n = $verts.Count
  if (-not $legs) {
    $legs = @(); $station = 0.0
    for ($i = 0; $i -lt $(if ($closed) { $n } else { $n - 1 }); $i++) {
      $a = $verts[$i]; $b = $verts[($i + 1) % $n]
      $dx = [double]($b[0] - $a[0]) / 1000; $dy = [double]($b[1] - $a[1]) / 1000; $c = [math]::Sqrt($dx * $dx + $dy * $dy)
      $bulge = [double]$a[2] / 1e6; $len = $c; $r = 0.0; $m = $bulge * $c / 2
      if ($bulge) {
        $r = ($c * $c / 4 + $m * $m) / (2 * [math]::Abs($m)); $half = [math]::Asin([math]::Min(1.0, $c / 2 / $r))
        if ([math]::Abs($bulge) -gt 1) { $half = [math]::PI - $half }
        $len = 2 * $r * $half
      }
      $legs += @{ a = $a; dx = $dx; dy = $dy; c = $c; len = $len; r = $r; side = [math]::Sign($bulge); s = $station; rise = [double]($b[3] - $a[3]) / 1000 }
      $station += $len
    }
  }
  if ($what -eq 'ROW') {
    $leg = if ($row -lt $legs.Count) { $legs[$row] } else { @{ s = $station; len = 0.0 } }
    Note 'row' ($leg.s - [double]$v[0]); Note 'row' ($leg.len - [double]$v[1])
    $back = if ($row -or $closed) { $legs[($row + $legs.Count - 1) % $legs.Count] }
    foreach ($pair in @(@($v[2], $leg.s, 0.0005), @($v[3], $leg.len, 0.0005))) { Note 'shown' ([math]::Max(0.0, [math]::Abs([double]$pair[0] - $pair[1]) - $pair[2])) }
    if (($v[4] -eq '-') -ne (-not $back) -or ($v[5] -eq '-') -ne ($row -ge $legs.Count)) { Note 'shown' 1 }
    if ($back) { Note 'shown' ([math]::Max(0.0, [math]::Abs([double]$v[4] - 100 * $back.rise / $back.len) - 0.005)) }
    if ($v[5] -ne '-') { Note 'shown' ([math]::Max(0.0, [math]::Abs([double]$v[5] - 100 * $leg.rise / $leg.len) - 0.005)) }
    $row++
  } elseif ($what -eq 'ADDED') {
    $leg = $legs[$added++]; $d = [double]$v[0] / 1000 - $leg.s; $far = $d; $lean = 0.0
    if ($leg.r) { $far = 2 * $leg.r * [math]::Sin($d / 2 / $leg.r); $lean = -$leg.side * ($leg.len - $d) / 2 / $leg.r }
    $ux = $leg.dx / $leg.c; $uy = $leg.dy / $leg.c
    $x = $far * ($ux * [math]::Cos($lean) - $uy * [math]::Sin($lean)); $y = $far * ($uy * [math]::Cos($lean) + $ux * [math]::Sin($lean))
    Note 'added' ($x - [double]([decimal]$v[2] - $leg.a[0] / 1000)); Note 'added' ($y - [double]([decimal]$v[3] - $leg.a[1] / 1000))
  } elseif ($what -eq 'GRADED') {
    $leg = $legs[$graded++]
    Note 'graded' ([double]$leg.a[3] / 1000 + [double]$v[0] / 1000 / 100 * $leg.len - [double]$v[1])
  }
}
$worst.Keys | ForEach-Object { '{0,-10} {1,6} checked, worst {2:g3}' -f $_, $count[$_], $worst[$_] }
if (($worst.Values | Measure-Object -Maximum).Maximum -gt 1e-6) { 'DISAGREES'; exit 1 }
'agrees'
