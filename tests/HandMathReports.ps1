# Checks HandMathReports.inc by textbook formulas in ordinary doubles: every number in the tables, the CSV and the grade
# labels is worked out again from the typed pieces. Run: pwsh tests/HandMathReports.ps1
$ErrorActionPreference = 'Stop'
$wrong = 0; $checked = 0; $worst = 0.0
$pi = [math]::PI
function Same([string]$printed, [double]$value, [string]$what) {
  $script:checked++
  $places = if ($printed.Contains('.')) { $printed.Length - $printed.IndexOf('.') - 1 } else { 0 }
  $off = [math]::Abs([double]::Parse($printed, [cultureinfo]::InvariantCulture) - $value)
  $script:worst = [math]::Max($script:worst, $off * [math]::Pow(10, $places))
  if ($off -gt 0.5 * [math]::Pow(10, -$places) + 2e-7) { $script:wrong++; if ($script:wrong -lt 9) { "$what printed $printed, by formula $value" } }
}
function Degrees([string]$text) {
  if ($text -match '^([NS]) (.*) ([EW])$') {
    $d = Degrees $Matches[2]; $ns = ($text[0]); $ew = $text[-1]
    if ($ns -eq 'N') { if ($ew -eq 'E') { return $d } else { return 360 - $d } }
    if ($ew -eq 'E') { return 180 - $d } else { return 180 + $d }
  }
  $n = [regex]::Matches($text, '[\d.]+') | ForEach-Object { [double]::Parse($_.Value, [cultureinfo]::InvariantCulture) }
  if ($n -is [array] -and $n.Count -eq 3) { return $n[0] + $n[1] / 60 + $n[2] / 3600 }
  return [double]@($n)[0]
}
function Turn([string]$text, [double]$value, [string]$what, [bool]$wrap) {
  $script:checked++
  $unit = [math]::Pow(10, -$anglePlaces); if ($angleType -ne 0) { $unit /= 3600 }
  $off = (Degrees $text) - $value
  if ($wrap) { $off = [math]::IEEERemainder($off, 360) }
  if ([math]::Abs($off) -gt 0.5 * $unit + 1e-9) { $script:wrong++; if ($script:wrong -lt 9) { "$what printed $text, by formula $value" } }
}
function Station([string]$text, [double]$at, [string]$what) {
  if ($raw -ge 0 -and $at -ge $raw - 1e-9) { $at = $ahead + $at - $raw }
  Same ($text -replace '\+', '') $at $what
}
$deg = [string][char]0xB0
Get-Content "$PSScriptRoot/HandMathReports.inc" | ForEach-Object {
  $line = $_.Replace('\xC2\xB0""', $deg).Replace('\xE2\x88\x9E""', 'inf').Replace('\"', '"')
  if ($line -match '^PATH\((\d+)LL, (\d+)LL, (\d+)\)') { $pieces = @(); $az = [double]$Matches[3] / 36000; $row = 0; $n = 0 }
  elseif ($line -match '^PIECE\((\d), (\d+), (\d+), (\d+), (\w+)\)') {
    $pieces += , @([int]$Matches[1], ([double]$Matches[2] / 1000), ([double]$Matches[3] / 1000), ([double]$Matches[4] / 1000), ($Matches[5] -eq 'true'))
  }
  elseif ($line -match '^STYLE\((\d), (\d), (\d), (\d), (\d), (\d+), (-?\d+), (-?\d+), (\w+)\)') {
    $angleType = [int]$Matches[2]; $anglePlaces = [int]$Matches[3]; $at = [double]$Matches[6] / 1000; $start = $at
    $raw = [double]$Matches[7] / 1000; $ahead = [double]$Matches[8] / 1000
  }
  elseif ($line -match '^ROW\("(.*)"\)$') {
    $c = $Matches[1].Split('|'); $p = $pieces[$row]; $row++; $what = "$($c[0]) of the path at $start"
    Station $c[2] $at $what; Station $c[3] ($at + $p[1]) $what; Same $c[4] $p[1] $what
    $side = if ($p[4]) { 1 } else { -1 }
    if ($p[0] -eq 0) { Turn $c[5] $az $what $true; $theta = 0 }
    elseif ($p[0] -eq 1) { Same $c[6] $p[3] $what; $theta = $p[1] / $p[3] * 180 / $pi; Turn $c[7] $theta $what $false }
    else {
      $theta = 0.0; foreach ($r in $p[2], $p[3]) { if ($r) { $theta += $p[1] / (2 * $r) * 180 / $pi } }
      Turn $c[7] $theta $what $false
    }
    $at += $p[1]; $az += $side * $theta
  }
  elseif ($line -match '^(CURVEROW|SPIRALROW|LINEROW)\("(.*)"\)$') {
    $c = $Matches[2].Split('|'); $p = $pieces[$row - 1]; $what = "$($c[0]) of the path at $start"
    if ($p[0] -eq 1) {
      $half = $p[1] / $p[3] / 2
      Same $c[3] $p[3] $what; Same $c[5] $p[1] $what; Same $c[7] ([math]::Abs(2 * $p[3] * [math]::Sin($half))) $what
      if ($half -lt $pi / 2) { Same $c[6] ($p[3] * [math]::Tan($half)) $what } elseif ($c[6] -ne 'none') { $wrong++; "$what has a tangent" }
    }
    elseif ($p[0] -eq 2) {
      $a = if (-not $p[2]) { [math]::Sqrt($p[1] * $p[3]) } elseif (-not $p[3]) { [math]::Sqrt($p[1] * $p[2]) }
           else { [math]::Sqrt($p[1] * $p[2] * $p[3] / [math]::Abs($p[2] - $p[3])) }
      Same $c[3] $p[1] $what; Same $c[4] $a $what
    }
    else { Same $c[4] $p[1] $what }
  }
  elseif ($line -match '^NUMBERS\((.*)\)$') {
    $c = $Matches[1] -split ', '; $p = $pieces[$row - 1]; $checked++
    $by = if ($p[0] -eq 0) { @(0, $p[1]) } elseif ($p[0] -eq 1) { @(5, (2 * $p[3] * [math]::Sin($p[1] / $p[3] / 2))) } else { @(7, $p[1]) }
    if ([math]::Abs([double]::Parse($c[$by[0]], [cultureinfo]::InvariantCulture) - $by[1]) -gt 1e-8) { $wrong++; "CSV: $line" }
  }
  elseif ($line -match '^SLOPE\(\d+LL, \d+LL, \d+, (-?\d+), (-?\d+), (-?\d+), \d, "(.*)", "(.*)", "(.*)''"\)$') {
    $run = [math]::Sqrt([double]$Matches[1] * [double]$Matches[1] + [double]$Matches[2] * [double]$Matches[2]); $rise = [double]$Matches[3]
    $g = $Matches[4]; $s = $Matches[5]
    Same $Matches[6] ($run / 1000) $line
    if ($g -ne 'Vertical') { Same $g.TrimEnd('%') ($rise / $run * 100) $line }
    if ($s -ne 'Flat') { Same ($s -replace ':1$', '') ($run / [math]::Abs($rise)) $line }
  }
  elseif ($line -match '^NORTH\("(.*)", (\d+)LL, (\d+)LL, (\d+)LL, (\d+)LL, ([\d.]+), ([\d.]+)\)$') {
    # Grid north only: true north's second opinion is the app's CS-MAP library, which the test compares.
    $checked++
    $by = [math]::Atan2([double]$Matches[4] - [double]$Matches[2], [double]$Matches[5] - [double]$Matches[3]) * 180 / $pi * 3600
    $off = [math]::IEEERemainder([double]$Matches[6] - $by, 1296000)
    $turn = [math]::IEEERemainder([double]$Matches[7] - [double]$Matches[6], 1296000)
    if ([math]::Abs($off) -gt 1e-5 -or [math]::Abs($turn) -gt 6 * 3600) { $wrong++; "NORTH: $line" }
  }
}
"$checked printed values checked, $wrong wrong, worst $([math]::Round($worst, 6)) of the last printed place (0.5 allowed)"
exit $wrong
