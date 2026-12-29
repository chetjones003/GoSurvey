# Moves grips in AutoCAD 2025 (accoreconsole) and writes what each entity became (issue #1908).
# grips-oracle.cs is compiled here with the compiler PowerShell carries, against the .NET 8 AutoCAD 2025 runs on, so no SDK is needed.
param(
  [Parameter(Mandatory)][string]$Cases,
  [Parameter(Mandatory)][string]$Result,
  [string]$AutoCAD = 'C:\Program Files\Autodesk\AutoCAD 2025',
  [int]$TimeoutSeconds = 300
)
$ErrorActionPreference = 'Stop'
$out = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\build\artifacts\autocad-transform-oracle'))
New-Item -ItemType Directory -Force -Path $out | Out-Null
Add-Type -Path "$PSHOME\Microsoft.CodeAnalysis.dll"; Add-Type -Path "$PSHOME\Microsoft.CodeAnalysis.CSharp.dll"
$net = (Get-ChildItem 'C:\Program Files\dotnet\shared\Microsoft.NETCore.App' -Directory | Where-Object Name -like '8.*' | Select-Object -Last 1).FullName
$refs = [Collections.Generic.List[Microsoft.CodeAnalysis.MetadataReference]]::new()
$files = @(Get-ChildItem "$net\System*.dll" | Where-Object Name -notmatch 'Native' | ForEach-Object FullName) + "$AutoCAD\accoremgd.dll", "$AutoCAD\acdbmgd.dll"
foreach ($f in $files) { $refs.Add([Microsoft.CodeAnalysis.MetadataReference]::CreateFromFile($f)) }
$trees = [Collections.Generic.List[Microsoft.CodeAnalysis.SyntaxTree]]::new()
$trees.Add([Microsoft.CodeAnalysis.CSharp.CSharpSyntaxTree]::ParseText([IO.File]::ReadAllText("$PSScriptRoot\grips-oracle.cs")))
$library = [Microsoft.CodeAnalysis.CSharp.CSharpCompilationOptions]::new([Microsoft.CodeAnalysis.OutputKind]::DynamicallyLinkedLibrary)
$dll = Join-Path $out 'grips-oracle.dll'
$stream = [IO.File]::Create($dll)
$built = [Microsoft.CodeAnalysis.CSharp.CSharpCompilation]::Create('grips-oracle', $trees, $refs, $library).Emit($stream)
$stream.Close()
if (-not $built.Success) { throw ($built.Diagnostics | Where-Object Severity -eq 'Error' | Out-String) }

$script = Join-Path $out 'grips.scr'
@('(setvar "SECURELOAD" 0)', '_.NETLOAD', ($dll -replace '\\', '/'), 'GRIPSORACLE', '_.QUIT _Y') | Set-Content -LiteralPath $script -Encoding ASCII
$env:GRIPS_CASES = (Resolve-Path $Cases).Path
$env:GRIPS_OUT = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Result)
if (Test-Path $env:GRIPS_OUT) { Remove-Item $env:GRIPS_OUT }
$raw = Join-Path $out 'grips.out.txt'
$run = Start-Process -FilePath "$AutoCAD\accoreconsole.exe" -ArgumentList '/s', "`"$script`"" -RedirectStandardOutput $raw -PassThru -NoNewWindow
if (-not $run.WaitForExit($TimeoutSeconds * 1000)) { $run.Kill(); throw "accoreconsole did not finish (see $raw)" }
if (-not (Test-Path $env:GRIPS_OUT)) { throw "nothing was written (see $raw)" }
"$((Get-Content $env:GRIPS_OUT).Count) cases"
