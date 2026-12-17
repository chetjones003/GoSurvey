$ErrorActionPreference = 'Stop'

# build.bat routes -D/-U flags to CMake configure and everything else to cmake --build. cmd.exe splits an
# unquoted -DVAR=VALUE at '=', so build.bat has to put the pieces back together; these cases pin that down.
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$buildBat = Join-Path $repoRoot 'build.bat'

function Get-BuildBatRouting([string[]]$Arguments) {
  $env:GOSURVEY_BUILD_PRINT_ARGS = '1'
  try {
    $output = & $buildBat @Arguments
    if ($LASTEXITCODE -ne 0) { throw "build.bat exited $LASTEXITCODE" }
  } finally {
    Remove-Item Env:GOSURVEY_BUILD_PRINT_ARGS
  }
  [pscustomobject]@{
    Configure = (($output | Where-Object { $_ -like 'CFG:*' }) -replace '^CFG:', '').Trim()
    Build = (($output | Where-Object { $_ -like 'BLD:*' }) -replace '^BLD:', '').Trim()
  }
}

$cases = @(
  @{ Args = @('release', '-DFOO=BAR'); Configure = '"-DFOO=BAR"'; Build = '' },
  # A value that starts with '-' (release.yml's -dev.<run> suffix) used to be dropped and sent to the build.
  @{ Args = @('release', '-DGOSURVEY_VERSION_SUFFIX=-dev.42'); Configure = '"-DGOSURVEY_VERSION_SUFFIX=-dev.42"'; Build = '' },
  @{ Args = @('release', '-DGOSURVEY_VERSION_SUFFIX=-beta.7', '--target', 'GoSurveyQt');
     Configure = '"-DGOSURVEY_VERSION_SUFFIX=-beta.7"'; Build = '--target GoSurveyQt' },
  # An empty value stays empty, whatever follows it.
  @{ Args = @('release', '-DGOSURVEY_VERSION_SUFFIX=', '--target', 'GoSurveyQt');
     Configure = '"-DGOSURVEY_VERSION_SUFFIX="'; Build = '--target GoSurveyQt' },
  @{ Args = @('release', '-DGOSURVEY_VERSION_SUFFIX=', '-DGOSURVEY_BUILD_CHANNEL=dev');
     Configure = '"-DGOSURVEY_VERSION_SUFFIX=" "-DGOSURVEY_BUILD_CHANNEL=dev"'; Build = '' },
  @{ Args = @('release', '-DGOSURVEY_VERSION_SUFFIX='); Configure = '"-DGOSURVEY_VERSION_SUFFIX="'; Build = '' },
  # The same variable twice: each occurrence is read where it stands.
  @{ Args = @('release', '-DFOO=', '-DFOO=-x'); Configure = '"-DFOO=" "-DFOO=-x"'; Build = '' },
  @{ Args = @('-UQt6*_DIR', '--clean-first', '-j', '4'); Configure = '"-UQt6*_DIR"'; Build = '--clean-first -j 4' }
)

$failures = @()
foreach ($case in $cases) {
  $routing = Get-BuildBatRouting $case.Args
  if ($routing.Configure -ne $case.Configure -or $routing.Build -ne $case.Build) {
    $failures += "build.bat $($case.Args -join ' '): configure [$($routing.Configure)] build [$($routing.Build)]; " +
                 "expected configure [$($case.Configure)] build [$($case.Build)]"
  }
}
if ($failures) { throw ($failures -join "`n") }
"build.bat argument routing: $($cases.Count) cases passed"
