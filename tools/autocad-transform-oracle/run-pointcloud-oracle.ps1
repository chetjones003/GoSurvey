# Point-cloud half of the AutoCAD transform oracle (issue #1700). Writes
# build/artifacts/autocad-transform-oracle/pointcloud/oracle.txt: one "### pointcloud-<case>" line per
# command, holding the attachment's placement (groups 12, 210, 211, 212) after it.
#
# AutoCAD cannot entmake a point cloud and the console cannot attach one without a real scan, so the
# console writes an empty DXF, pointcloud-oracle.py splices a point cloud into it, and each case opens
# that DXF in a fresh console, runs one command and saves a DXF the script reads back. Reading the
# entity with entget in the console crashes it (the definition names no real scan), so nothing is read
# there. COPY also crashes the console on such a cloud; the help states AutoCAD copies point clouds.
param(
  [string]$OutputDirectory = (Join-Path $PSScriptRoot '..\..\build\artifacts\autocad-transform-oracle\pointcloud'),
  [string]$AccoreConsole = '',
  [int]$TimeoutSeconds = 120
)

$ErrorActionPreference = 'Stop'
if ([string]::IsNullOrWhiteSpace($AccoreConsole)) {
  foreach ($year in 2027, 2026, 2025) {
    $candidate = "C:\Program Files\Autodesk\AutoCAD $year\accoreconsole.exe"
    if (Test-Path -LiteralPath $candidate) { $AccoreConsole = $candidate; break }
  }
}
if (-not (Test-Path -LiteralPath $AccoreConsole)) { throw 'accoreconsole.exe not found (pass -AccoreConsole explicitly)' }

$out = [System.IO.Path]::GetFullPath($OutputDirectory)
New-Item -ItemType Directory -Force -Path $out | Out-Null
$fwd = $out -replace '\\', '/'
$helper = Join-Path $PSScriptRoot 'pointcloud-oracle.py'

function Invoke-Console([string]$name, [string]$lisp, [string]$drawing) {
  Set-Content (Join-Path $out "$name.lsp") $lisp -Encoding ASCII
  $scr = Join-Path $out "$name.scr"
  @('SECURELOAD 0', "(load `"$fwd/$name.lsp`")", 'ORACLECASE', 'QUIT', 'Y') | Set-Content $scr -Encoding ASCII
  $args = @()
  if ($drawing) { $args += @('/i', "`"$drawing`"") }
  $args += @('/s', "`"$scr`"", '/l', 'en-US')
  $proc = Start-Process -FilePath $AccoreConsole -ArgumentList $args -RedirectStandardOutput (Join-Path $out "$name.out.txt") `
    -PassThru -NoNewWindow -WorkingDirectory $out
  if (-not $proc.WaitForExit($TimeoutSeconds * 1000)) { $proc.Kill(); Write-Warning "$name timed out" }
}

$dxfOut = '(command "_.DXFOUT" "{0}" "_V" "2018" "16")'
Invoke-Console 'base' (@"
(defun c:ORACLECASE () (setvar "CMDECHO" 0) (command "_.LINE" "0,0" "1,1" "") $($dxfOut -f "$fwd/base.dxf") (princ))
"@) $null
python $helper splice (Join-Path $out 'base.dxf') (Join-Path $out 'pc.dxf')

# MIRRTEXT 0 / MIRRHATCH 0 do not matter here; the mirror cases show the cloud is left as it is.
$cases = [ordered]@{
  'orig'           = ''
  'move'           = '(command "_.MOVE" e "" "0,0,0" "3,4,5")'
  'rotate30'       = '(command "_.ROTATE" e "" "0,0" "30")'
  'rotate185'      = '(command "_.ROTATE" e "" "0,0" "185")'
  'scale2'         = '(command "_.SCALE" e "" "0,0" "2")'
  'rot3d-y90'      = '(command "_.ROTATE3D" e "" "_Y" "0,0,0" "90")'
  'rot3d-x30'      = '(command "_.ROTATE3D" e "" "_X" "0,0,0" "30")'
  'mirror-y'       = '(command "_.MIRROR" e "" "0,0" "0,10" "_N")'
  'mirror-diag'    = '(command "_.MIRROR" e "" "0,0" "10,10" "_N")'
  'mirror-y-erase' = '(command "_.MIRROR" e "" "0,0" "0,10" "_Y")'
  'mirror3d-xy'    = '(command "_.MIRROR3D" e "" "_XY" "0,0,0" "_N")'
  'mirror3d-yz'    = '(command "_.MIRROR3D" e "" "_YZ" "0,0,0" "_N")'
  'mirror3d-erase' = '(command "_.MIRROR3D" e "" "_XY" "0,0,0" "_Y")'
  'rot30-mirror-y' = '(progn (command "_.ROTATE" e "" "0,0" "30") (command "_.MIRROR" e "" "0,0" "0,10" "_N"))'
  'stretch'        = '(command "_.STRETCH" "_C" "15,11" "17,13" "" "0,0" "5,3")'
}
foreach ($k in $cases.Keys) {
  Remove-Item (Join-Path $out "case-$k.dxf") -ErrorAction SilentlyContinue
  Invoke-Console "case-$k" (@"
(defun c:ORACLECASE ( / e)
  (setvar "CMDECHO" 0)
  (setvar "OSMODE" 0)
  (setq e (ssname (ssget "_X" '((0 . "ACDBPOINTCLOUDEX"))) 0))
  $($cases[$k])
  $($dxfOut -f "$fwd/case-$k.dxf")
  (princ))
"@) (Join-Path $out 'pc.dxf')
}
$result = Join-Path $out 'oracle.txt'
python $helper read $out @($cases.Keys) | Set-Content $result -Encoding UTF8
Write-Output "Wrote $result"
