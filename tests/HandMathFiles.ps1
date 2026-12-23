# Has AutoCAD open the drawings HandMathFileTests.cpp saves and measure every shape in them, and holds its lengths, areas and
# corners to the answer keys (issue #1908). Needs AutoCAD 2025.
#   $env:GOSURVEY_HANDMATH_FILES = 'C:\some\folder'; <unit tests> "[files]"; pwsh tests/HandMathFiles.ps1 C:\some\folder
param([Parameter(Mandatory)][string]$Folder, [string]$Console = 'C:\Program Files\Autodesk\AutoCAD 2025\accoreconsole.exe')
$ErrorActionPreference = 'Stop'
$lisp = @'
(setq f (open "OUTFILE" "w"))
(defun n (v) (rtos v 2 12))
(defun p2 (p) (strcat (n (car p)) " " (n (cadr p))))
; A spline by AutoCAD's own points along it: the length AREA and LIST give for one is only good to 1 part in 10,000.
(defun walked (e / d c a b mark q p sum prev first)
  (setq d (entget e) mark (entlast) sum 0.0)
  (foreach x d (if (= 10 (car x)) (setq c (cons (cdr x) c))))
  (setq a (last c) b (car c))
  (command "_.DIVIDE" e 10000)
  (setq q (entnext mark))
  (while q
    (setq p (cdr (assoc 10 (entget q))))
    (if prev (setq sum (+ sum (distance prev p))) (setq first p))
    (setq prev p mark q q (entnext q))
    (entdel mark))
  ; the last step: from both ends to the first and last of its points, or between those two on a closed curve
  (+ sum (min (distance prev first) (+ (distance a first) (distance b prev)) (+ (distance b first) (distance a prev)))))
(setq e (entnext) stop (entlast))
(while e
  (setq d (entget e) ty (cdr (assoc 0 d)))
  (cond
    ((= ty "LINE") (write-line (strcat "LINE " (p2 (cdr (assoc 10 d))) " " (p2 (cdr (assoc 11 d)))) f))
    ((= ty "ARC") (write-line (strcat "ARC " (p2 (cdr (assoc 10 d))) " " (n (cdr (assoc 40 d))) " " (rtos (cdr (assoc 50 d)) 2 14) " " (rtos (cdr (assoc 51 d)) 2 14)) f))
    ((member ty '("CIRCLE" "ELLIPSE" "LWPOLYLINE"))
      (command "_.AREA" "_O" e)
      (write-line (strcat ty " " (p2 (cdr (assoc 10 d))) " " (n (getvar "PERIMETER")) " " (n (getvar "AREA"))) f))
    ((= ty "SPLINE") (write-line (strcat ty " " (p2 (cdr (assoc 10 d))) " " (n (walked e)) " 0") f)))
  (setq e (if (eq e stop) nil (entnext e))))
(close f)
'@
# The keys, in the order the drawings hold them.
$num = { param($t) [double]($t -replace 'LL$', '') }
$want = @{ LINE = @(); CIRCLE = @(); ARC = @(); ELLIPSE = @(); SPLINE = @(); LWPOLYLINE = @() }
foreach ($line in Get-Content "$PSScriptRoot/HandMathShapes.inc", "$PSScriptRoot/HandMathAreas.inc") {
  if ($line -notmatch '^(\w+)\((.*)\)$') { continue }
  $a = $Matches[2] -split ',\s*'
  switch ($Matches[1]) {
    'ROUND' { $want.CIRCLE += , @((& $num $a[0]), (& $num $a[1]), [double]$a[3], [double]$a[4]) }
    'BEND' { $want.ARC += , @((& $num $a[0]), (& $num $a[1]), [double]$a[2], [double]$a[5]) }
    'OVAL' { $want.ELLIPSE += , @((& $num $a[0]), (& $num $a[1]), [double]$a[9], $(if ($a[10]) { [double]$a[10] } else { $null })) }
    'FLOWING' { $want.SPLINE += , @($null, $null, [double]$a[1], $null) }
    'SHAPE' { $want.LWPOLYLINE += , @($null, $null, [double]$a[2], $(if ($a[0] -in 'true', '1') { [double]$a[1] } else { $null })) }
    'CORNER' { $last = $want.LWPOLYLINE[-1]; if ($null -eq $last[0]) { $last[0] = & $num $a[0]; $last[1] = & $num $a[1] } }
  }
}
foreach ($line in Get-Content "$PSScriptRoot/HandMathCourses.inc") {
  if ($line -notmatch '^\{(-?\d+)(?:LL)?, (-?\d+)(?:LL)?, (-?\d+)(?:LL)?, (-?\d+)(?:LL)?,') { continue }
  $m = 1..4 | ForEach-Object { [double]$Matches[$_] }
  $want.LINE += , @($m[0], $m[1], ($m[0] + $m[2]), ($m[1] + $m[3]))
}
$work = New-Item -ItemType Directory -Force (Join-Path ([IO.Path]::GetTempPath()) "handmath-acad-$PID")
$failed = 0
foreach ($file in Get-ChildItem $Folder -File | Where-Object { $_.Extension -in '.dwg', '.dxf' -and $_.Name -notmatch 'AC1018|AC1027' }) {
  $out = Join-Path $work ($file.Name + '.txt')
  Set-Content "$work/m.lsp" $lisp.Replace('OUTFILE', $out.Replace('\', '/'))
  Set-Content "$work/m.scr" "(load `"$("$work/m.lsp".Replace('\', '/'))`")`r`n_.QUIT _Y`r`n"
  $null | & $Console /i $file.FullName /s "$work\m.scr" | Out-Null
  if (-not (Test-Path $out)) { "$($file.Name): AutoCAD could not open it"; $failed++; continue }
  $seen = @{ LINE = 0; CIRCLE = 0; ARC = 0; ELLIPSE = 0; SPLINE = 0; LWPOLYLINE = 0 }
  $worst = @{ corner = 0.0; length = 0.0; area = 0.0 }; $bad = 0
  foreach ($line in Get-Content $out) {
    $t = $line -split ' '; $kind = $t[0]; $v = $t[1..($t.Count - 1)] | ForEach-Object { [double]$_ }
    $k = $want[$kind][$seen[$kind]++]
    if ($null -ne $k[0]) {
      $off = [Math]::Max([Math]::Abs($v[0] - $k[0] / 1000), [Math]::Abs($v[1] - $k[1] / 1000))
      if ($kind -eq 'LINE') { $off = [Math]::Max($off, [Math]::Max([Math]::Abs($v[2] - $k[2] / 1000), [Math]::Abs($v[3] - $k[3] / 1000))) }
      $worst.corner = [Math]::Max($worst.corner, $off); if ($off -gt $(if ($file.Extension -eq '.dxf') { 3e-8 } else { 1e-8 })) { $bad++;  # AutoCAD reads a DXF's text to about 1e-8 at 13 million
        if ($bad -lt 6) { "  $kind $($seen[$kind]) is $off off" } }
    }
    if ($kind -eq 'LINE') { continue }
    if ($kind -eq 'ARC') {
      $turn = ($v[4] - $v[3]) % (2 * [Math]::PI); if ($turn -le 0) { $turn += 2 * [Math]::PI }
      $v = $v[0], $v[1], ($turn * $v[2]), 0.0; $k = $k[0], $k[1], $k[3], $null
    }
    $off = [Math]::Abs($v[2] - $k[2]) / (1 + $k[2]); $worst.length = [Math]::Max($worst.length, $off)
    # Steps of 1/10,000 of a spline cut across its sharpest bends; more of them and AutoCAD's own spacing gets uneven.
    if ($off -gt $(if ($kind -eq 'SPLINE') { 1e-4 } else { 2e-6 })) { $bad++; if ($bad -lt 6) { "  $kind $($seen[$kind]): length $($v[2]), by hand $($k[2])" } }
    # 37 to 40 cross over themselves with a curve; AutoCAD gives one area for the shape and another for its mirror image.
    if ($null -ne $k[3] -and -not ($kind -eq 'LWPOLYLINE' -and $seen[$kind] -in 37..40)) {
      $off = [Math]::Abs($v[3] - $k[3]) / (1 + $k[3]); $worst.area = [Math]::Max($worst.area, $off)
      if ($off -gt 2e-6) { $bad++; if ($bad -lt 6) { "  $kind $($seen[$kind]): area $($v[3]), by hand $($k[3])" } }
    }
  }
  $short = $seen.Keys | Where-Object { $seen[$_] -ne $want[$_].Count }
  if ($bad -or $short) { $failed++ }
  '{0}: {1} objects, {2} wrong{3}; worst corner {4:g2} ft, length {5:g2}, area {6:g2} of itself' -f $file.Name, ($seen.Values | Measure-Object -Sum).Sum, $bad,
    $(if ($short) { ", counts differ: $($short -join ' ')" }), $worst.corner, $worst.length, $worst.area
}
Remove-Item -Recurse -Force $work
if ($failed) { throw "$failed file(s) wrong" }
'AutoCAD agrees with the answer keys.'
