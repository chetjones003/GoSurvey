$ErrorActionPreference = "Stop"
# Second opinion on HandMathGrading.inc in ordinary doubles. Each answer is checked as a surveyor would check it in the
# field: it is on the ground, and square to each side beside it the rise over the distance is the slope asked for. Then
# the slope is walked out in small steps to see that it meets the ground nowhere sooner, or nowhere at all.
$worst = [ordered]@{ ground = 0.0; slope = 0.0; sooner = 0.0; answers = 0.0 }; $count = @{}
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
function Test-Line {
  if (-not $script:corners) { return }
  $n = $corners.Count
  if ($answers.Count -ne $n) { Note 'answers' 1 }
  $area = 0.0
  for ($i = 0; $i -lt $n; $i++) { $p = $corners[$i]; $q = $corners[($i + 1) % $n]; $area += $p[0] * $q[1] - $q[0] * $p[1] }
  $side = if ($closed) { if ($area -gt 0) { -1 } else { 1 } } elseif ($left) { 1 } else { -1 }
  for ($i = 0; $i -lt $n; $i++) {
    $p = $corners[$i]; $beside = @()
    foreach ($k in ($i - 1), $i) {
      if (-not $closed -and ($k -lt 0 -or $k -ge $n - 1)) { continue }
      $a = $corners[($k + $n) % $n]; $b = $corners[($k + 1) % $n]
      $angle = [math]::Atan2($b[1] - $a[1], $b[0] - $a[0]) + $side * [math]::PI / 2
      $beside += , @([math]::Cos($angle), [math]::Sin($angle))
    }
    $ux = $beside[0][0] + $beside[-1][0]; $uy = $beside[0][1] + $beside[-1][1]; $long = [math]::Sqrt($ux * $ux + $uy * $uy); $ux /= $long; $uy /= $long
    $from = if ($target -eq 'S') { Read-Height $p[0] $p[1] } else { 0.0 }
    $answer = $answers[$i]
    if ($answer) {
      $dx = $answer[0] - $p[0]; $dy = $answer[1] - $p[1]; $rise = $answer[2] - $p[2]; $far = [math]::Sqrt($dx * $dx + $dy * $dy)
      foreach ($s in $beside) {
        $square = $dx * $s[0] + $dy * $s[1]
        if ($target -eq 'D') { Note 'slope' ($square - $value); Note 'slope' ($rise - $value * $percent / 100) }
        else { Note 'slope' ($square - [math]::Abs($rise) * $(if ($rise -gt 0) { $cut } else { $fill })) }
      }
      if ($target -eq 'A') { Note 'ground' ($answer[2] - $value) } elseif ($target -eq 'R') { Note 'ground' ($rise - $value) }
      if ($far -gt 1e-9 -and [math]::Abs($rise) -gt 1e-9 -and ($rise -gt 0) -ne $answer[3]) { Note 'answers' 1 }
      if ($target -ne 'S') { continue }
      Note 'ground' ((Read-Height $answer[0] $answer[1]) - $answer[2])
    }
    if ($target -ne 'S') { continue }
    # Per foot along the way out, the slope rises 1 in run on the square distance.
    $grade = $(if ($from -gt $p[2]) { 1 / $cut } else { -1 / $fill }) * ($ux * $beside[0][0] + $uy * $beside[0][1])
    for ($k = 1; $k -lt 400; $k++) {
      $t = if ($answer) { $far * $k / 400 } else { $reach * $k / 400 }
      $h = Read-Height ($p[0] + $t * $ux) ($p[1] + $t * $uy)
      if ($null -eq $h) { if ($answer) { Note 'sooner' 1 }; break }
      if (($p[2] + $grade * $t - $h) * ($p[2] - $from) -lt -1e-7) { Note 'sooner' 1 } else { Note 'sooner' 0 }
    }
  }
  $script:corners = $null
}
foreach ($line in Get-Content "$PSScriptRoot/HandMathGrading.inc") {
  if ($line -notmatch '^(\w+)\((.*)\)$') { continue }
  $what = $Matches[1]; $v = $Matches[2] -replace "LL|'" -split ', '
  if ($what -eq 'GROUND') { Test-Line; $shots = @(); $faces = $null }
  elseif ($what -eq 'SHOT') {
    if (-not $shots.Count) { $ox = [decimal]$v[0] / 1000; $oy = [decimal]$v[1] / 1000 }
    $shots += , @([double]([decimal]$v[0] / 1000 - $ox), [double]([decimal]$v[1] / 1000 - $oy), ([double]$v[2] / 1000))
  } elseif ($what -eq 'BASELINE') {
    Test-Line
    if ($null -eq $faces) { Find-Faces; $reach = 0.0; foreach ($s in $shots) { $reach = [math]::Max($reach, 2 * [math]::Abs($s[0]) + 2 * [math]::Abs($s[1])) } }
    $closed = $v[0] -eq '1'; $left = $v[1] -eq '1'; $cut = [double]$v[2] / 1000; $fill = [double]$v[3] / 1000; $target = $v[4]
    $value = [double]$v[5] / 1000; $percent = [double]$v[6] / 1000; $corners = @(); $answers = @()
  } elseif ($what -eq 'CORNER') { $corners += , @([double]([decimal]$v[0] / 1000 - $ox), [double]([decimal]$v[1] / 1000 - $oy), ([double]$v[2] / 1000)) }
  elseif ($what -eq 'MEETS') { $answers += , @([double]([decimal]$v[0] - $ox), [double]([decimal]$v[1] - $oy), [double]$v[2], ($v[3] -eq '1')) }
  elseif ($what -eq 'MISSES') { $answers += , $null }
}
Test-Line
$worst.Keys | ForEach-Object { '{0,-10} {1,6} checked, worst {2:g3}' -f $_, $count[$_], $worst[$_] }
if (($worst.Values | Measure-Object -Maximum).Maximum -gt 1e-6) { 'DISAGREES'; exit 1 }
'agrees'
