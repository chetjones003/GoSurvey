$ErrorActionPreference = "Stop"
# Second opinion on HandMathAreas.inc, in another language and by other methods: areas add up trapezoids under each
# course plus thin strips between each arc and its chord; lengths use 2R asin(chord / 2R); every DIVIDE and MEASURE
# point must sit on the right course or arc, the right chord distance from the corner before it.
$worst = [ordered]@{ area = 0.0; perimeter = 0.0; middle = 0.0; divided = 0.0; measured = 0.0 }; $count = @{}
function Note($what, $off) { $script:worst[$what] = [math]::Max($script:worst[$what], [math]::Abs($off)); $script:count[$what]++ }

function ReadLeg($a, $b, [decimal]$bulge) {
  $dx = [double]($b[0] - $a[0]); $dy = [double]($b[1] - $a[1]); $c = [math]::Sqrt($dx * $dx + $dy * $dy)
  $leg = @{ a = $a; ux = $dx / $c; uy = $dy / $c; chord = $c; length = $c; strip = 0.0; radius = 0.0; side = [math]::Sign($bulge); major = $false }
  if ($bulge) {
    $rise = [math]::Abs([double]$bulge) * $c / 2; $r = ($c * $c / 4 + $rise * $rise) / (2 * $rise)
    $small = [math]::Min($rise, $c * $c / 4 / $rise)                              # rise of the shorter way round
    $n = 200; $sum = 0.0; $h = [math]::PI / $n
    for ($i = 1; $i -lt $n; $i++) {
      $phi = -[math]::PI / 2 + $i * $h; $x = $c / 2 * [math]::Sin($phi)
      $sum += ($small - $x * $x / ($r + [math]::Sqrt([math]::Max(0.0, $r * $r - $x * $x)))) * [math]::Cos($phi) * $c / 2 * $(if ($i % 2) { 4 } else { 2 })
    }
    $strip = $sum * $h / 3; $short = 2 * $r * [math]::Asin([math]::Min(1.0, $c / 2 / $r))
    $leg.major = [math]::Abs($bulge) -gt 1; $leg.radius = $r
    $leg.length = if ($leg.major) { 2 * [math]::PI * $r - $short } else { $short }
    $leg.strip = $leg.side * $(if ($leg.major) { [math]::PI * $r * $r - $strip } else { $strip })
  }
  $leg
}
function Off($leg, $s, $p) {                                                      # how far $p is from where it should be
  $x = [double]($p[0] - $leg.a[0]); $y = [double]($p[1] - $leg.a[1])
  $along = $x * $leg.ux + $y * $leg.uy; $left = $y * $leg.ux - $x * $leg.uy
  if (-not $leg.radius) { return [math]::Max([math]::Abs($along - $s), [math]::Abs($left)) }
  $r = $leg.radius; $far = 2 * $r * [math]::Sin($s / 2 / $r)
  $chordOff = [math]::Sqrt($x * $x + $y * $y) - $far
  # the deflection from the long chord is half the arc still to run
  $lean = ($leg.length - $s) / 2 / $r
  [math]::Max([math]::Abs($chordOff), [math]::Max([math]::Abs($along - $far * [math]::Cos($lean)), [math]::Abs($left + $leg.side * $far * [math]::Sin($lean))))
}
function Find($s) {
  foreach ($leg in $script:legs) { if ($s -le $leg.length + 1e-9) { return @($leg, $s) }; $s -= $leg.length }
  @($script:legs[-1], ($s + $script:legs[-1].length))
}
$corners = @(); $legs = $null; $middle = 0; $last = ''; $k = 0
foreach ($line in Get-Content "$PSScriptRoot/HandMathAreas.inc") {
  if ($line -notmatch '^(\w+)\((.*)\)$') { continue }
  $what = $Matches[1]; $v = $Matches[2] -split ', '
  if ($what -eq 'SHAPE') { $closed = $v[0] -eq 'true'; $area = [double]$v[1]; $around = [double]$v[2]; $corners = @(); $legs = $null; $middle = 0; $last = ''; continue }
  if ($what -eq 'CORNER') { $corners += , @(([decimal]$v[0] / 1000), ([decimal]$v[1] / 1000), ([decimal]$v[2] / 1000000)); continue }
  if (-not $legs) {
    $legs = @(); $sum = 0.0; $n = $corners.Count
    for ($i = 0; $i -lt $(if ($closed) { $n } else { $n - 1 }); $i++) {
      $a = $corners[$i]; $b = $corners[($i + 1) % $n]; $legs += ReadLeg $a $b $a[2]
      $sum += [double](($a[0] - $b[0]) * ($a[1] + $b[1] - 2 * $corners[0][1]) / 2) + $legs[-1].strip   # trapezoids
    }
    if ($closed) { Note 'area' (([math]::Abs($sum) - $area) / $area) }
    Note 'perimeter' ((($legs | ForEach-Object { $_.length } | Measure-Object -Sum).Sum) - $around)
  }
  if ($what -eq 'MIDDLE') { $leg = $legs[$middle++]; Note 'middle' (Off $leg ($leg.length / 2) @([decimal]$v[0], [decimal]$v[1])); continue }
  if ($what -ne $last) { $k = if ($what -eq 'DIVIDED' -and $closed) { 0 } else { 1 }; $last = $what }
  $s = if ($what -eq 'DIVIDED') { $around * $k / [int]$v[0] } else { [double]$v[0] / 1000 * $k }
  $leg, $s = Find $s; $k++
  Note $what.ToLower() (Off $leg $s @([decimal]$v[1], [decimal]$v[2]))
}
$worst.Keys | ForEach-Object { '{0,-10} {1,6} checked, worst {2:g3}' -f $_, $count[$_], $worst[$_] }
if (($worst.Values | Measure-Object -Maximum).Maximum -gt 1e-6) { 'DISAGREES'; exit 1 }
'agrees'
