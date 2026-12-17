$ErrorActionPreference = 'Stop'

# build.bat routes -D/-U flags to CMake configure and everything else to cmake --build (tools/build-args.ps1).
# These cases pin that down, including the ones cmd.exe's own argument splitting got wrong (issue #1834).
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$buildBat = Join-Path $repoRoot 'build.bat'

# Runs build.bat from cmd.exe with a raw command line, as a developer or CI types it.
function Get-BuildBatRouting([string]$CommandLine) {
  $env:GOSURVEY_BUILD_PRINT_ARGS = '1'
  try {
    $output = cmd.exe /d /c "`"$buildBat`" $CommandLine"
    if ($LASTEXITCODE -ne 0) { throw "build.bat $CommandLine exited $LASTEXITCODE`n$($output -join "`n")" }
  } finally {
    Remove-Item Env:GOSURVEY_BUILD_PRINT_ARGS
  }
  [pscustomobject]@{
    Configure = (($output | Where-Object { $_ -like 'CFG:*' }) -replace '^CFG:', '').Trim()
    Build = (($output | Where-Object { $_ -like 'BLD:*' }) -replace '^BLD:', '').Trim()
    Other = @($output | Where-Object { $_ -notlike 'CFG:*' -and $_ -notlike 'BLD:*' })
  }
}

$cases = @(
  @{ Line = 'release -DFOO=BAR'; Configure = '"-DFOO=BAR"'; Build = '' },
  # A value that starts with '-' (release.yml's -dev.<run> suffix) used to be dropped and sent to the build.
  @{ Line = 'release -DGOSURVEY_VERSION_SUFFIX=-dev.42'; Configure = '"-DGOSURVEY_VERSION_SUFFIX=-dev.42"'; Build = '' },
  @{ Line = 'release -DGOSURVEY_VERSION_SUFFIX=-beta.7 --target GoSurveyQt'
     Configure = '"-DGOSURVEY_VERSION_SUFFIX=-beta.7"'; Build = '--target GoSurveyQt' },
  # An empty value stays empty, whatever follows it.
  @{ Line = 'release -DGOSURVEY_VERSION_SUFFIX= --target GoSurveyQt'
     Configure = '"-DGOSURVEY_VERSION_SUFFIX="'; Build = '--target GoSurveyQt' },
  @{ Line = 'release -DGOSURVEY_VERSION_SUFFIX= -DGOSURVEY_BUILD_CHANNEL=dev'
     Configure = '"-DGOSURVEY_VERSION_SUFFIX=" "-DGOSURVEY_BUILD_CHANNEL=dev"'; Build = '' },
  @{ Line = 'release -DGOSURVEY_VERSION_SUFFIX='; Configure = '"-DGOSURVEY_VERSION_SUFFIX="'; Build = '' },
  # Each argument is read where it stands, whatever came before it.
  @{ Line = 'release "-DFOO=old" -DFOO= --target GoSurveyQt'; Configure = '"-DFOO=old" "-DFOO="'; Build = '--target GoSurveyQt' },
  @{ Line = 'release "-DFOOBAR=old" -DFOO=-dev'; Configure = '"-DFOOBAR=old" "-DFOO=-dev"'; Build = '' },
  # ';' and ',' are part of a value, as cmake.exe itself reads them; a tab separates like a space.
  @{ Line = "release -DFOO=a;b -DBAR=1,2`t--target GoSurveyQt"; Configure = '"-DFOO=a;b" "-DBAR=1,2"'; Build = '--target GoSurveyQt' },
  # Spaces and shell characters inside a quoted value stay in it and are never run.
  @{ Line = 'release "-DCMAKE_CXX_FLAGS_RELEASE=/O2 /DNDEBUG" "-DFOO=a&echo INJECTED"'
     Configure = '"-DCMAKE_CXX_FLAGS_RELEASE=/O2 /DNDEBUG" "-DFOO=a&echo INJECTED"'; Build = '' },
  @{ Line = '-UQt6*_DIR --clean-first -j 4'; Configure = '"-UQt6*_DIR"'; Build = '--clean-first -j 4' },
  @{ Line = 'debug -DFOO=1'; Configure = '"-DFOO=1"'; Build = '' },
  @{ Line = 'vs release --configure-only'; Configure = ''; Build = '--configure-only' },
  @{ Line = ''; Configure = ''; Build = '' }
)

$failures = @()
foreach ($case in $cases) {
  $routing = Get-BuildBatRouting $case.Line
  if ($routing.Configure -ne $case.Configure -or $routing.Build -ne $case.Build -or $routing.Other) {
    $failures += "build.bat $($case.Line): configure [$($routing.Configure)] build [$($routing.Build)] " +
                 "other [$($routing.Other -join ' | ')]; expected configure [$($case.Configure)] build [$($case.Build)]"
  }
}
if ($failures) { throw ($failures -join "`n") }
"build.bat argument routing: $($cases.Count) cases passed"
