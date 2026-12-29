<#
.SYNOPSIS
  Rebuilds the prebuilt app libraries from the current source and publishes them (issues #1832, #1836).

.DESCRIPTION
  Builds gosurvey_pdf, gosurvey_io, gosurvey_domain and gosurvey_qt_frontend from source in the Release
  preset. A library larger than -MaxPartMB is split into parts so no file reaches GitHub's 100 MB limit.
  Each file is named <name>[_<n>]-<sha256 prefix>.lib and uploaded to the rolling `prebuilt-app-libs`
  GitHub release. third_party/prebuilt/win-x64/<name>.inputs is rewritten: the fingerprint
  (cmake/PrebuiltAppLibs.cmake), then one "<sha256> <file>" line per file. The libraries never enter git.

  Finally it reconfigures the default build with an empty cache of its own, which must download every
  file from the release, verify it and take all four libraries prebuilt; the checked files then join the
  shared per-user cache. Only then is every other file deleted from the release, so only the newest copy
  is kept.

  Run it from the repository root once the source the libraries are built from is final (needs `gh`
  signed in with write access), then commit the four .inputs files with that source. Until that commit
  is merged, builds of the branch the old .inputs came from build these libraries from source.
#>
[CmdletBinding()]
param(
  [int]$MaxPartMB = 90,
  [string]$Release = 'prebuilt-app-libs',
  # Seeds the final check's cache with the built files, so it does not download them again.
  [switch]$SkipDownloadCheck
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$prebuilt = Join-Path $root 'third_party/prebuilt/win-x64'
$binary = Join-Path $root 'build/.cmake/release'
$staging = Join-Path $binary 'prebuilt-staging'
$names = 'gosurvey_pdf', 'gosurvey_io', 'gosurvey_domain', 'gosurvey_qt_frontend'
# The fingerprint includes these, so the libraries are built with the values a default build uses.
$identity = '-DGOSURVEY_RELEASE_SYMBOLS=OFF', '-DGOSURVEY_ENABLE_ANALYZE=OFF', '-DGOSURVEY_VERSION_SUFFIX=',
            '-DGOSURVEY_BUILD_CHANNEL=dev', '-DGOSURVEY_FAST_DEV_BUILD=OFF'

Push-Location $root
try {
  gh auth status *> $null
  if ($LASTEXITCODE -ne 0) { throw 'gh is not signed in; the libraries are published to a GitHub release.' }
  $dirty = git status --porcelain -- src cmake CMakeLists.txt
  if ($dirty) { Write-Warning "Uncommitted changes under src/ or cmake/: commit them with the refreshed fingerprints." }

  & .\build.bat release -DGOSURVEY_PREBUILT_APP_LIBS=OFF -DGOSURVEY_BUILD_APP=ON @identity --target GoSurveyQt
  if ($LASTEXITCODE -ne 0) { throw "Building the libraries from source failed (exit $LASTEXITCODE)." }

  $archiver = (Select-String -Path (Join-Path $binary 'CMakeCache.txt') -Pattern '^CMAKE_AR:FILEPATH=(.*)$').Matches[0].Groups[1].Value
  if (-not $archiver -or -not (Test-Path $archiver)) { throw "CMAKE_AR not found in the build cache." }
  # The download cache the final check uses: whatever this build tree configured, not a guess at it.
  $cache = (Select-String -Path (Join-Path $binary 'CMakeCache.txt') -Pattern '^GOSURVEY_PREBUILT_CACHE:PATH=(.*)$').Matches[0].Groups[1].Value
  if (-not $cache) { throw "GOSURVEY_PREBUILT_CACHE not found in the build cache." }
  if (Test-Path $staging) { Remove-Item -Recurse -Force $staging }
  $limit = [int64]$MaxPartMB * 1MB
  $published = @{}  # name -> list of [pscustomobject]@{ Sha; File; Path }

  foreach ($name in $names) {
    $lib = Join-Path $binary "lib/$name.lib"
    $stamp = Join-Path $binary "prebuilt-fingerprints/$name.inputs"
    if (-not (Test-Path $lib)) { throw "$lib was not built." }
    if (-not (Test-Path $stamp)) { throw "$stamp was not written: is git on PATH?" }
    $dir = Join-Path $staging $name
    New-Item -ItemType Directory -Force $dir | Out-Null

    $written = @()
    if ((Get-Item $lib).Length -le $limit) {
      $part = Join-Path $dir "$name.lib"
      Copy-Item $lib $part
      $written += $part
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
        Get-ChildItem $dir -Filter '*.lib' | Remove-Item -Force
        $written = @(); $fits = $true
        for ($i = 0; $i -lt $count; ++$i) {
          $part = Join-Path $dir "$($name)_$($i + 1).lib"
          $response = Join-Path $dir "part$($i + 1).rsp"
          Set-Content -Path $response -Value ($parts[$i] | ForEach-Object { '"' + $_ + '"' }) -Encoding ascii
          & $archiver /nologo "/out:$part" "@$response"
          if ($LASTEXITCODE -ne 0) { throw "Writing part $($i + 1) of $name failed." }
          if ((Get-Item $part).Length -gt $limit) { $fits = $false }
          $written += $part
        }
        if ($fits) { break }
        if (++$count -gt $objects.Count) { throw "$name cannot be split into parts under $MaxPartMB MB." }
      }
    }
    # Content-addressed names: a file is never replaced in place, so an older fingerprint can only miss it.
    $published[$name] = @(foreach ($part in $written) {
      $sha = (Get-FileHash -Algorithm SHA256 $part).Hash.ToLowerInvariant()
      $file = "$([IO.Path]::GetFileNameWithoutExtension($part))-$($sha.Substring(0, 12)).lib"
      $target = Join-Path $dir $file
      Move-Item $part $target
      [pscustomobject]@{ Sha = $sha; File = $file; Path = $target; Fingerprint = (Get-Content $stamp -TotalCount 1).Trim() }
    })
  }

  # Publish: the release first, so no committed fingerprint ever names a file that is not there.
  gh release view $Release *> $null
  if ($LASTEXITCODE -ne 0) {
    gh release create $Release --prerelease --latest=false --target master --title 'Prebuilt app libraries (rolling)' `
      --notes 'Release builds of gosurvey_pdf, gosurvey_io, gosurvey_domain and gosurvey_qt_frontend for fast cold builds. Replaced by tools/update-prebuilt-libs.ps1; only the newest set is kept. See cmake/PrebuiltAppLibs.cmake.'
    if ($LASTEXITCODE -ne 0) { throw "Creating the $Release release failed." }
  }
  $files = @($published.Values | ForEach-Object { $_ } )
  gh release upload $Release @($files | ForEach-Object Path) --clobber
  if ($LASTEXITCODE -ne 0) { throw "Uploading to the $Release release failed." }

  foreach ($name in $names) {
    $lines = @($published[$name][0].Fingerprint) + @($published[$name] | ForEach-Object { "$($_.Sha) $($_.File)" })
    Set-Content -Path (Join-Path $prebuilt "$name.inputs") -Value $lines -Encoding ascii
    Write-Host "Refreshed $name ($($published[$name].Count) file(s))"
  }

  # The default build must now take every library prebuilt, downloading it from the release just uploaded
  # to. It checks into an empty cache of its own: the shared per-user cache may be in use by other worktrees.
  $repoUrl = gh repo view --json url -q .url
  if ($LASTEXITCODE -ne 0 -or -not $repoUrl) { throw 'Finding the repository URL failed.' }
  $verifyCache = Join-Path $binary 'prebuilt-verify-cache'
  if (Test-Path $verifyCache) { Remove-Item -Recurse -Force $verifyCache }
  if ($SkipDownloadCheck) {
    foreach ($file in $files) {
      $name = Split-Path -Leaf (Split-Path -Parent $file.Path)
      New-Item -ItemType Directory -Force (Join-Path $verifyCache $name) | Out-Null
      Copy-Item $file.Path (Join-Path $verifyCache "$name/$($file.File)")
    }
  }
  $configure = & .\build.bat release -DGOSURVEY_PREBUILT_APP_LIBS=ON "-DGOSURVEY_PREBUILT_CACHE=$verifyCache" `
    "-DGOSURVEY_PREBUILT_URL=$repoUrl/releases/download/$Release" @identity 2>&1 | Out-String
  $verifyExit = $LASTEXITCODE
  $fromSource = @([regex]::Matches($configure, 'Prebuilt (\w+): [^\r\n]*building from source') | ForEach-Object { $_.Groups[1].Value })
  $verified = $verifyExit -eq 0 -and -not $fromSource

  # Hand the checked files to the shared cache without replacing any file another worktree may be linking
  # (names are content-addressed, so an existing file is the same file), then point the build back at it.
  if ($verified) {
    foreach ($source in Get-ChildItem -Recurse -File $verifyCache) {
      $target = Join-Path $cache "$($source.Directory.Name)/$($source.Name)"
      if (Test-Path $target) { continue }
      New-Item -ItemType Directory -Force (Split-Path -Parent $target) | Out-Null
      $partial = "$target.$([guid]::NewGuid().ToString('N').Substring(0, 8)).download"
      Copy-Item $source.FullName $partial
      if (Test-Path $target) { Remove-Item -Force $partial } else { Move-Item $partial $target }
    }
  }
  & .\build.bat release -DGOSURVEY_PREBUILT_APP_LIBS=ON "-DGOSURVEY_PREBUILT_CACHE=$cache" -UGOSURVEY_PREBUILT_URL @identity *> $null
  $restoreExit = $LASTEXITCODE
  Remove-Item -Recurse -Force $verifyCache
  if ($verifyExit -ne 0) { Write-Host $configure; throw "The default build failed with the refreshed libraries." }
  if ($fromSource) { throw "Still built from source after the refresh: $($fromSource -join ', ')." }
  if ($restoreExit -ne 0) { throw "Rebuilding with the shared cache $cache failed (exit $restoreExit)." }
  Remove-Item -Recurse -Force $staging

  # Only the newest copy is kept: once the new set is proven, remove every other file from the release.
  # Branches whose .inputs name a removed file build those libraries from source until they take this one.
  $keep = [System.Collections.Generic.HashSet[string]]::new([string[]]@($files | ForEach-Object File))
  $assets = @(gh release view $Release --json assets -q '.assets[].name')
  if ($LASTEXITCODE -ne 0) { throw "Listing the $Release release failed; it was not pruned." }
  foreach ($asset in @($assets | Where-Object { $_ -and -not $keep.Contains($_) })) {
    gh release delete-asset $Release $asset --yes
    if ($LASTEXITCODE -ne 0) { throw "Deleting $asset from the $Release release failed." }
    Write-Host "Removed $asset from the release"
  }
  Write-Host 'The default build downloaded and uses every refreshed prebuilt library. Commit the .inputs files.'
} finally {
  Pop-Location
}
