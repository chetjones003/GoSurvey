# The second method for HandMathSlopes.inc: whole numbers only, no square roots taken. A printed distance t is right when
# the true one lies within half a unit of its last digit, which is checked on the squares.
# Run: pwsh tests/HandMathSlopes.ps1
$ErrorActionPreference = 'Stop'
$checked = 0; $wrong = 0
function Units([string]$s) { [bigint]::Parse($s.Replace('.', '')) }
# num/den (den > 0) printed with some places, halves away from zero
function Rounds([bigint]$num, [bigint]$den, [string]$shown, [int]$places) {
  $n = [bigint]::Abs($num) * [bigint]::Pow(10, $places)
  $q = [bigint]::Divide(2 * $n + $den, 2 * $den)
  $want = if ($num.Sign -lt 0) { -$q } else { $q }
  $script:checked++; if ((Units $shown) -ne $want) { $script:wrong++; "wrong: $shown" }
}
# sqrt(num/den) printed with some places
function Root([bigint]$num, [bigint]$den, [string]$shown, [int]$places, [int]$sign = 1) {
  $t = [bigint]::Abs((Units $shown)); $scaled = 4 * $num * [bigint]::Pow(100, $places)
  $low = (2 * $t - 1); $high = (2 * $t + 1)
  $ok = ($t.IsZero -or $low * $low * $den -le $scaled) -and ($scaled -lt $high * $high * $den) -and ($t.IsZero -or $shown.StartsWith('-') -eq ($sign -lt 0))
  $script:checked++; if (-not $ok) { $script:wrong++; "wrong root: $shown" }
}
foreach ($line in Get-Content "$PSScriptRoot/HandMathSlopes.inc") {
  if ($line -notmatch '^SLOPE\([^,]+, [^,]+, [^,]+, (-?\d+), (-?\d+), (-?\d+), (\d), "dX = (\S+)  dY = (\S+)  dZ = (\S+)  slope dist = (\S+)", "(.*)"\)$') { continue }
  $de, $dn, $dz = [bigint]$Matches[1], [bigint]$Matches[2], [bigint]$Matches[3]; $p = [int]$Matches[4]; $grade = $Matches[9]
  $x, $y, $z, $s = $Matches[5..8]
  $run = $de * $de + $dn * $dn; $thousand = [bigint]1000; $million = [bigint]1000000
  Rounds $de $thousand $x $p; Rounds $dn $thousand $y $p; Rounds $dz $thousand $z $p; Root ($run + $dz * $dz) $million $s $p
  if ($grade -notmatch 'horiz (\S+)  vert (\S+?)(\. No grade\.)?$') { $wrong++; "unread: $grade"; continue }
  $h, $v = $Matches[1..2]; Root $run $million $h $p; Rounds $dz $thousand $v $p
  if ($grade -match '^grade (\S+)%  slope (\S+):1') {
    $g, $r = $Matches[1..2]
    Root ($dz * $dz * 10000) $run $g 2 $dz.Sign; Root $run ($dz * $dz) $r 2
  } elseif (($dz.IsZero -and -not $run.IsZero) -ne $grade.StartsWith('level')) { $wrong++; "level or vertical: $grade" }
}
"$checked values checked, $wrong wrong"
