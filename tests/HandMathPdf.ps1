$ErrorActionPreference = "Stop"
# Second opinion on HandMathPdf.inc in ordinary doubles: areas by strips under each side, angles as the difference of two
# directions, lengths from a side and its direction, and scales by inches of paper.
$metres = 0.0254, 0.3048, 0.9144, 1609.344, 0.001, 0.01, 1.0, 1000.0
$worst = [ordered]@{ printed = 0.0; check = 0.0; written = 0.0 }; $count = @{ printed = 0; check = 0; written = 0 }
function Note($what, $off) { $script:worst[$what] = [math]::Max($script:worst[$what], [math]::Abs($off)); $script:count[$what]++ }
function Side($p, $q) {
  $dx = $q[0] - $p[0]; $dy = $q[1] - $p[1]
  $way = [math]::Atan2($dy, $dx)
  if ([math]::Abs($dx) -gt [math]::Abs($dy)) { return @(($dx / [math]::Cos($way)), $way) }
  return @(($dy / [math]::Sin($way)), $way)
}
function Finish-Sheet {
  if (-not $script:sheet) { return }
  $f = $script:sheet; $n = $spots.Count
  $per = [double]$f[2] * $metres[[int]$f[3]] / ([double]$f[0] * $metres[[int]$f[1]]) / 12 * 0.3048 / $metres[[int]$f[3]]  # ground units to an inch
  $half = 0.5 * [math]::Pow(10, -[int]$f[4]); $sides = 0.0; $area = 0.0
  for ($i = 0; $i -lt $n; $i++) {
    $p = $spots[$i]; $q = $spots[($i + 1) % $n]
    if ($i -eq 0) { $first = (Side $p $q)[0] }
    if ($i -eq $n - 1) { $path = $sides }
    $sides += (Side $p $q)[0]; $area += ($q[0] - $p[0]) * ($q[1] + $p[1]) / 2
  }
  $turn = [math]::Abs((Side $spots[1] $spots[0])[1] - (Side $spots[1] $spots[2])[1]) * 180 / [math]::PI
  if ($turn -gt 180) { $turn = 360 - $turn }
  $answers = ($first * $per), ($path * $per), ([math]::Abs($area) * $per * $per), ($sides * $per), $turn
  for ($i = 0; $i -lt 5; $i++) {
    $got = [double]$f[5 + $i].Trim(' ', '"')
    Note printed ([math]::Max(0, [math]::Abs($got - $answers[$i]) - $half) / (1 + [math]::Abs($got)))
  }
  if ($checked) {
    $second = (Side $spots[1] $spots[2])[0] / $first * [double]$checked[0] * $metres[[int]$f[3]] / $metres[[int]$checked[1]]
    Note check ($second / [double]$checked[3] - 1)
    Note check (100 * ($second / [double]$checked[2] - 1) - [double]$checked[4])
  }
  $script:sheet = $null; $script:checked = $null
}
foreach ($line in Get-Content "$PSScriptRoot/HandMathPdf.inc") {
  if ($line -match '^SHEET\((.*)\)$') { Finish-Sheet; $sheet = $Matches[1] -split ', '; $spots = @(); $checked = $null }
  elseif ($line -match '^SPOT\((-?\d+), (-?\d+)\)$') { $spots += , @(([double]$Matches[1] / 1152), ([double]$Matches[2] / 1152)) }  # inches
  elseif ($line -match '^CHECKED\((.*)\)$') { $checked = $Matches[1] -split ', ' }
  elseif ($line -match '^SAYS\(R"\((\d+)''[- ](\d+) (\d+)/(\d+)"\)", 1, (.*)\)$') {
    $inches = [double]$Matches[1] * 12 + [double]$Matches[2] + [double]$Matches[3] / [double]$Matches[4]
    Note written ($inches / 12 / [double]$Matches[5] - 1)
  } elseif ($line -match '^SAYS\(R"\(([\d.]+) \w+\)", \d, (.*)\)$') { Note written ([double]$Matches[1] / [double]$Matches[2] - 1) }
}
Finish-Sheet
$worst.Keys | ForEach-Object { "{0}: {1} answers, worst {2:e1}" -f $_, $count[$_], $worst[$_] }
if (($worst.Values | Measure-Object -Maximum).Maximum -gt 1e-9 -or $count.printed -ne 1400 -or $count.check -ne 560 -or $count.written -ne 360) { throw "HandMathPdf.inc disagrees" }
