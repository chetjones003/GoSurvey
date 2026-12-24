# The second method for HandMathAngles.inc: the law of cosines' cousin for wide corners, tan = cross product over dot
# product, both worked exactly in whole numbers. Run: pwsh tests/HandMathAngles.ps1
$checked = 0; $wrong = 0
foreach ($line in Get-Content "$PSScriptRoot/HandMathAngles.inc") {
  if ($line -notmatch '^ANGLE\([^,]+, [^,]+, (-?\d+)LL, (-?\d+)LL, (-?\d+)LL, (-?\d+)LL, "([\d.]+)", "([\d.]+)"\)$') { continue }
  $a, $b, $c, $d = $Matches[1..4] | ForEach-Object { [bigint]$_ }
  $turn = [Math]::Atan2([double][bigint]::Abs($a * $d - $b * $c), [double]($a * $c + $b * $d)) * 180 / [Math]::PI
  $checked++
  if ([Math]::Abs($turn - [double]$Matches[5]) -gt 1e-12 * 180 -or [Math]::Abs(360 - $turn - [double]$Matches[6]) -gt 1e-12 * 360) { $wrong++; "wrong: $line" }
}
"$checked corners checked, $wrong wrong"
