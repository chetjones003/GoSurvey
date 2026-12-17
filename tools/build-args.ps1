# Reads build.bat's arguments and prints its settings as NAME=VALUE lines (issue #1834).
#
# build.bat runs this as `powershell -File tools\build-args.ps1 <build.bat's arguments>`. The arguments are
# taken from this process's command line, split by the standard Windows rules that cmake.exe also uses:
# only spaces and tabs separate them, quotes group them, and '=' ; , are ordinary characters. cmd.exe's own
# %1 %2 ... split at '=', ';' and ',' and expose '&' inside quotes, which lost values like
# -DGOSURVEY_VERSION_SUFFIX=-dev.42.
#
#   build.bat [release|debug|vs|vs2022] [debug|release|--configure-only after vs] [-D...|-U... ...] [cmake --build args]
#
# -D and -U arguments go to CMake configure (CFG_EXTRA); every other argument goes to cmake --build (BLD_EXTRA).

$argv = [Environment]::GetCommandLineArgs()
$self = 0
for ($i = 0; $i -lt $argv.Count; ++$i) {
  if ($argv[$i] -like '*build-args.ps1') { $self = $i; break }
}
$arguments = @()
if ($self -gt 0 -and $self -lt $argv.Count - 1) { $arguments = @($argv[($self + 1)..($argv.Count - 1)]) }

$settings = [ordered]@{
  PRESET = 'ninja-release'; BUILDDIR = 'build\.cmake\release'; CFGNAME = 'release'
  VSMULTI = '0'; VSCONFIG = 'Release'; VSCONFIGUREONLY = '0'; CFG_EXTRA = ''; BLD_EXTRA = ''
}
$next = 0
if ($arguments.Count -gt 0) {
  switch -Regex ($arguments[0]) {
    '^(release|-r|--release)$' { $next = 1 }
    '^(debug|-d|--debug)$' {
      $settings.PRESET = 'ninja-debug'; $settings.BUILDDIR = 'build\.cmake\debug'; $settings.CFGNAME = 'debug'; $next = 1
    }
    '^(vs|vs2022)$' {
      $name = $arguments[0].ToLowerInvariant()
      $settings.PRESET = $name; $settings.BUILDDIR = "build\.cmake\$name"; $settings.CFGNAME = $name
      $settings.VSMULTI = '1'; $next = 1
    }
  }
}
if ($settings.VSMULTI -eq '1' -and $next -lt $arguments.Count) {
  switch ($arguments[$next].ToLowerInvariant()) {
    'debug' { $settings.VSCONFIG = 'Debug'; $settings.CFGNAME = 'vs-debug'; ++$next }
    'release' { $settings.VSCONFIG = 'Release'; $settings.CFGNAME = 'vs-release'; ++$next }
    '--configure-only' { $settings.VSCONFIGUREONLY = '1'; ++$next }
  }
}

# Quote what cmd.exe or the command line would otherwise split or interpret. A '"' inside a value cannot be
# passed on through cmd.exe, so it is refused rather than mangled.
function Format-Argument([string]$value, [bool]$alwaysQuote) {
  if ($value.Contains('"')) { throw "build.bat: an argument cannot contain a double quote: $value" }
  if ($alwaysQuote -or $value -match '[\s&|<>^(),;=%!]' -or $value -eq '') { return '"' + $value + '"' }
  return $value
}

$configure = @(); $build = @()
for ($i = $next; $i -lt $arguments.Count; ++$i) {
  $argument = $arguments[$i]
  if ($argument.StartsWith('-D') -or $argument.StartsWith('-U')) { $configure += Format-Argument $argument $true }
  else { $build += Format-Argument $argument $false }
}
# Leading spaces match how build.bat appends these to its own command lines.
if ($configure.Count) { $settings.CFG_EXTRA = ' ' + ($configure -join ' ') }
if ($build.Count) { $settings.BLD_EXTRA = ' ' + ($build -join ' ') }
foreach ($key in $settings.Keys) { "$key=$($settings[$key])" }
