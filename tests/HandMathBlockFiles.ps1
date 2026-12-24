# Has AutoCAD open the blocks HandMathBlockTests.cpp saves, explode them, and holds both ends of every line and the centre of
# every circle, arc and ellipse in them to the answer key (issue #1908). Needs AutoCAD 2025.
#   $env:GOSURVEY_HANDMATH_BLOCK_FILES = 'C:\some\folder'; <unit tests> "[blocks][files]"; pwsh tests/HandMathBlockFiles.ps1 C:\some\folder
param([Parameter(Mandatory)][string]$Folder, [string]$Console = 'C:\Program Files\Autodesk\AutoCAD 2025\accoreconsole.exe')
$ErrorActionPreference = 'Stop'
$lisp = @'
(defun n (v) (rtos v 2 12))
(defun p3 (p) (strcat (n (car p)) " " (n (cadr p)) " " (n (caddr p))))
; Down to lines and arcs. What AutoCAD can't explode it keeps in a block of its own, *E1.
(repeat 3
  (if (setq s (ssget "_X" '((0 . "INSERT,LWPOLYLINE,POLYLINE"))))
    (repeat (setq i (sslength s)) (command "_.EXPLODE" (ssname s (setq i (1- i)))))))
(setq f (open "OUTFILE" "w") e (entnext))
(while e
  (setq d (entget e))
  (if (= "LINE" (cdr (assoc 0 d))) (write-line (strcat (p3 (cdr (assoc 10 d))) " " (p3 (cdr (assoc 11 d)))) f))
  (if (member (cdr (assoc 0 d)) '("CIRCLE" "ARC")) (write-line (p3 (trans (cdr (assoc 10 d)) e 0)) f))
  (if (= "ELLIPSE" (cdr (assoc 0 d))) (write-line (p3 (cdr (assoc 10 d))) f))
  (setq e (entnext e)))
(close f)
'@
# The lines and centres of each case.
$want = @()
foreach ($line in Get-Content "$PSScriptRoot/HandMathBlocks.inc") {
  if ($line -match '^PLACED\(') { $want += , [Collections.Generic.List[object]]::new() }
  elseif ($line -match '^LINE\((.*)\)$') { $want[-1].Add([double[]]($Matches[1] -split ',\s*')) }
  elseif ($line -match '^CURVE\((.*)\)$') { $want[-1].Add([double[]](($Matches[1] -split ',\s*')[2..4])) }
}
$work = New-Item -ItemType Directory -Force (Join-Path ([IO.Path]::GetTempPath()) "handmath-acad-blocks-$PID")
$failed = 0; $lines = 0; $worst = 0.0
for ($k = 0; $k -lt $want.Count; $k++) {
  foreach ($kind in 'dwg', 'dxf') {
    $file = Join-Path $Folder "block$k.$kind"; $out = Join-Path $work "$k.$kind.txt"
    Set-Content "$work/m.lsp" $lisp.Replace('OUTFILE', $out.Replace('\', '/'))
    Set-Content "$work/m.scr" "(load `"$("$work/m.lsp".Replace('\', '/'))`")`r`n_.QUIT _Y`r`n"
    $null | & $Console /i $file /s "$work\m.scr" | Out-Null
    $seen = @(if (Test-Path $out) { Get-Content $out | ForEach-Object { , [double[]]($_ -split ' ') } })
    $off = 0.0
    foreach ($w in $want[$k]) {
      $best = [double]::MaxValue
      foreach ($v in $seen) {
        if ($v.Count -ne $w.Count) { continue }
        foreach ($turn in 0, 3) {  # a line may run the other way
          $d = 0.0
          for ($i = 0; $i -lt $w.Count; $i++) { $d = [Math]::Max($d, [Math]::Abs($v[($i + $turn) % $w.Count] - $w[$i])) }
          $best = [Math]::Min($best, $d)
        }
      }
      $off = [Math]::Max($off, $best); $lines++
    }
    $worst = [Math]::Max($worst, $off)
    if ($off -gt 3e-8) { "block$k.$kind`: $off ft off"; $failed++ }  # AutoCAD reads a DXF's text to about 1e-8 at 13 million
  }
}
Remove-Item -Recurse -Force $work
"$lines lines and centres, worst $worst ft"
if ($failed) { throw "$failed file(s) wrong" }
'AutoCAD agrees with the answer key.'
