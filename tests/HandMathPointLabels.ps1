# The second method for HandMathPointLabels.inc: whole numbers only. Every length is turned into units of which the metre,
# both feet and both inches are whole multiples, and a printed number is right when it lies within half its last digit.
# Run: pwsh tests/HandMathPointLabels.ps1
$ErrorActionPreference = 'Stop'
# 1 m = 3937 * 10000 * 12 parts; US ft = 1200 * 10000 * 12; intl ft = 3048 * 3937 * 12; inches a twelfth.
$metre = [bigint]472440000; $us = [bigint]144000000; $intl = [bigint]143999712
$checked = 0; $wrong = 0
foreach ($line in Get-Content "$PSScriptRoot/HandMathPointLabels.inc") {
  if ($line -notmatch '^LABEL\((\d), (true|false), (-?\d+)LL, (-?\d+)LL, (-?\d+)LL, (\d), "(.*)"\)$') { continue }
  $code = [int]$Matches[1]; $foot = if ($Matches[2] -eq 'true') { $us } else { $intl }; $p = [int]$Matches[6]; $shown = $Matches[7] -split ' '
  $world = [bigint]$Matches[4], [bigint]$Matches[3], [bigint]$Matches[5]
  if ($code -eq 1) { $foot = $intl }
  $unit = switch ($code) { 1 { $intl / 12 } 2 { $foot } 6 { $metre } }
  $targets = $unit, $metre, $foot, ($foot / 12); $tens = [bigint]::Pow(10, $p)
  for ($i = 0; $i -lt 12; $i++) {
    $have = [bigint]::Abs($world[[Math]::Floor($i / 4)]) * $unit * $tens * 2; $target = $targets[$i % 4] * 1000
    $s = $shown[$i]; $t = [bigint]::Abs([bigint]::Parse($s.Replace('.', '')))
    $negative = $world[[Math]::Floor($i / 4)].Sign -lt 0 -and -not $t.IsZero
    $ok = (2 * $t - 1) * $target -le $have -and $have -lt (2 * $t + 1) * $target -and $s.StartsWith('-') -eq $negative
    $checked++; if (-not $ok) { $wrong++; if ($wrong -lt 9) { "wrong: $s in $line" } }
  }
}
"$checked numbers checked, $wrong wrong"
