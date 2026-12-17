<#
.SYNOPSIS
  Rebuilds the prebuilt app libraries in third_party/prebuilt/win-x64 from the current source (issue #1832).

.DESCRIPTION
  Builds gosurvey_pdf, gosurvey_io, gosurvey_domain and gosurvey_qt_frontend from source in the Release
  preset, then copies each library into third_party/prebuilt/win-x64 with <name>.inputs: its fingerprint
  (cmake/PrebuiltAppLibs.cmake) followed by the library's file names. A library larger than -MaxPartMB is split into <name>_1.lib, <name>_2.lib,
  ... so no file reaches GitHub's 100 MB limit. Finally it reconfigures the default build and fails if any
  of the libraries would still be built from source.

  Run it from the repository root after the source the libraries are built from is final, then commit
  the changed files in third_party/prebuilt/win-x64 together with that source.
#>
[CmdletBinding()]
param(
  [int]$MaxPartMB = 90
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$prebuilt = Join-Path $root 'third_party/prebuilt/win-x64'
$binary = Join-Path $root 'build/.cmake/release'
$names = 'gosurvey_pdf', 'gosurvey_io', 'gosurvey_domain', 'gosurvey_qt_frontend'
# The fingerprint includes these, so the libraries are built with the values a default build uses.
$identity = '-DGOSURVEY_RELEASE_SYMBOLS=OFF', '-DGOSURVEY_ENABLE_ANALYZE=OFF', '-DGOSURVEY_VERSION_SUFFIX=',
            '-DGOSURVEY_BUILD_CHANNEL=dev'

Push-Location $root
try {
  $dirty = git status --porcelain -- src cmake CMakeLists.txt
  if ($dirty) { Write-Warning "Uncommitted changes under src/ or cmake/: commit them with the refreshed libraries." }

  & .\build.bat release -DGOSURVEY_PREBUILT_APP_LIBS=OFF -DGOSURVEY_BUILD_APP=ON @identity --target GoSurveyQt
  if ($LASTEXITCODE -ne 0) { throw "Building the libraries from source failed (exit $LASTEXITCODE)." }

  $archiver = (Select-String -Path (Join-Path $binary 'CMakeCache.txt') -Pattern '^CMAKE_AR:FILEPATH=(.*)$').Matches[0].Groups[1].Value
  if (-not $archiver -or -not (Test-Path $archiver)) { throw "CMAKE_AR not found in the build cache." }

  foreach ($name in $names) {
    $lib = Join-Path $binary "lib/$name.lib"
    $stamp = Join-Path $binary "prebuilt-fingerprints/$name.inputs"
    if (-not (Test-Path $lib)) { throw "$lib was not built." }
    if (-not (Test-Path $stamp)) { throw "$stamp was not written: is git on PATH?" }
    Get-ChildItem $prebuilt -Filter "$name*.lib" |
      Where-Object { $_.BaseName -match "^$name(_\d+)?$" } | Remove-Item -Force

    $limit = [int64]$MaxPartMB * 1MB
    if ((Get-Item $lib).Length -le $limit) {
      Copy-Item $lib (Join-Path $prebuilt "$name.lib")
    } else {
      # Split by member into balanced parts. The members are the object files still in the build tree. A
      # part's index adds to its objects' size, so each written part is measured and the split retried
      # with one more part until every part fits.
      $members = & $archiver /list $lib | Where-Object { $_ }
      if ($LASTEXITCODE -ne 0) { throw "Listing $lib failed." }
      $objects = $members | ForEach-Object {
        $path = if ([IO.Path]::IsPathRooted($_)) { $_ } else { Join-Path $binary $_ }
        [pscustomobject]@{ Path = $path; Length = (Get-Item $path).Length }
      } | Sort-Object Length -Descending
      $count = [int][math]::Ceiling((Get-Item $lib).Length / $limit)
      while ($true) {
        $parts = @(for ($i = 0; $i -lt $count; ++$i) { , [System.Collections.Generic.List[string]]::new() })
        $sizes = [int64[]]::new($count)
        foreach ($object in $objects) {  # largest first, each into the smallest part so far
          $smallest = 0
          for ($i = 1; $i -lt $count; ++$i) { if ($sizes[$i] -lt $sizes[$smallest]) { $smallest = $i } }
          $parts[$smallest].Add($object.Path); $sizes[$smallest] += $object.Length
        }
        Get-ChildItem $prebuilt -Filter "$name*.lib" |
          Where-Object { $_.BaseName -match "^$name(_\d+)?$" } | Remove-Item -Force
        $fits = $true
        for ($i = 0; $i -lt $count; ++$i) {
          $part = Join-Path $prebuilt "$($name)_$($i + 1).lib"
          $response = Join-Path $binary "prebuilt-fingerprints/$name.part$($i + 1).rsp"
          Set-Content -Path $response -Value ($parts[$i] | ForEach-Object { '"' + $_ + '"' }) -Encoding ascii
          & $archiver /nologo "/out:$part" "@$response"
          if ($LASTEXITCODE -ne 0) { throw "Writing part $($i + 1) of $name failed." }
          if ((Get-Item $part).Length -gt $limit) { $fits = $false }
        }
        if ($fits) { break }
        if (++$count -gt $objects.Count) { throw "$name cannot be split into parts under $MaxPartMB MB." }
      }
    }
    # <name>.inputs: the fingerprint, then every file of the library, so a missing part is noticed.
    $files = Get-ChildItem $prebuilt -Filter "$name*.lib" |
      Where-Object { $_.BaseName -match "^$name(_\d+)?$" } |
      Sort-Object { if ($_.BaseName -match '_(\d+)$') { [int]$Matches[1] } else { 0 } } |
      ForEach-Object Name
    $fingerprint = (Get-Content $stamp -TotalCount 1).Trim()
    Set-Content -Path (Join-Path $prebuilt "$name.inputs") -Value (@($fingerprint) + $files) -Encoding ascii
    Write-Host "Refreshed $name"
  }

  # The default build must now take every library prebuilt.
  $configure = & .\build.bat release -DGOSURVEY_PREBUILT_APP_LIBS=ON @identity 2>&1 | Out-String
  if ($LASTEXITCODE -ne 0) { Write-Host $configure; throw "The default build failed with the refreshed libraries." }
  $stale = [regex]::Matches($configure, 'Prebuilt (\w+):') | ForEach-Object { $_.Groups[1].Value }
  if ($stale) { throw "Still built from source after the refresh: $($stale -join ', ')." }
  Write-Host 'The default build uses every refreshed prebuilt library.'
} finally {
  Pop-Location
}
