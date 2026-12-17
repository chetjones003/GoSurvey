@echo off
setlocal enabledelayedexpansion

rem Unified MSVC build.
rem Usage: build.bat [release|debug|vs|vs2022] [-DFOO=BAR ...] [cmake --build arguments]
rem   -D* and -U* flags are forwarded to CMake configure; all other flags go to cmake --build.
rem   Qt kit: GOSURVEY_QT_ROOT (default C:\Qt\6.8.3\msvc2022_64).
rem   Applications: build\ (Release), build\debug\ (Debug), build\Release\ (VS).

cd /d "%~dp0"
rem The command line as typed: unlike %1, %2, ... it still shows where each '=' was (see :collect).
set "RAWARGS=%*"

rem --- configuration selector ---------------------------------------------
set "PRESET=ninja-release"
set "BUILDDIR=build\.cmake\release"
set "CFGNAME=release"
set "CONSUMED=0"
set "VSMULTI=0"
set "VSCONFIG=Release"
set "VSCONFIGUREONLY=0"

if /i "%~1"=="release"   ( set "CONSUMED=1" )
if /i "%~1"=="-r"        ( set "CONSUMED=1" )
if /i "%~1"=="--release" ( set "CONSUMED=1" )
if /i "%~1"=="debug"     ( set "CONSUMED=1" & set "PRESET=ninja-debug" & set "BUILDDIR=build\.cmake\debug" & set "CFGNAME=debug" )
if /i "%~1"=="-d"        ( set "CONSUMED=1" & set "PRESET=ninja-debug" & set "BUILDDIR=build\.cmake\debug" & set "CFGNAME=debug" )
if /i "%~1"=="--debug"   ( set "CONSUMED=1" & set "PRESET=ninja-debug" & set "BUILDDIR=build\.cmake\debug" & set "CFGNAME=debug" )
if /i "%~1"=="vs"        ( set "CONSUMED=1" & set "PRESET=vs" & set "BUILDDIR=build\.cmake\vs" & set "CFGNAME=vs" & set "VSMULTI=1" )
if /i "%~1"=="vs2022"    ( set "CONSUMED=1" & set "PRESET=vs2022" & set "BUILDDIR=build\.cmake\vs2022" & set "CFGNAME=vs2022" & set "VSMULTI=1" )

if "%CONSUMED%"=="1" shift

if "%VSMULTI%"=="1" (
  if /i "%~1"=="debug"   ( set "VSCONFIG=Debug" & set "CFGNAME=vs-debug" & shift )
  if /i "%~1"=="release" ( set "VSCONFIG=Release" & set "CFGNAME=vs-release" & shift )
  if /i "%~1"=="--configure-only" ( set "VSCONFIGUREONLY=1" & shift )
)

rem Route -D* and -U* flags to CMake configure; route everything else to cmake --build.
rem Note: cmd.exe treats unquoted '=' as a token separator, so -DFOO=BAR arrives as
rem two tokens (-DFOO and BAR). Whether they belong together is read from the raw command line:
rem the character after "-DFOO=" is the start of the value, or a space (or nothing) for an empty
rem one. Guessing from the next token instead dropped values that start with '-', such as
rem -DGOSURVEY_VERSION_SUFFIX=-dev.42.
set "CFG_EXTRA="
set "BLD_EXTRA="
:collect
if "%~1"=="" goto :collected
set "ARG=%~1"
set "PFX=!ARG:~0,2!"
if "!PFX!"=="-D" (
  set "HAS_EQ=0"
  for /f "tokens=1* delims==" %%a in ("!ARG!") do (
    if not "%%a"=="!ARG!" set "HAS_EQ=1"
  )
  if "!HAS_EQ!"=="0" (
    rem No '=' in %1 -> cmd split an unquoted -DVAR=VAL. Peek %2.
    set "NEXT=%~2"
    set "JOINED=0"
    set "REST=!RAWARGS:*%ARG%=!"
    if not "!REST!"=="!RAWARGS!" (
      rem REST is what follows this -DVAR on the command line; continue from there next time.
      set "RAWARGS=!REST!"
      if "!REST:~0,1!"=="=" if not "!REST:~1,1!"=="" if not "!REST:~1,1!"==" " set "JOINED=1"
    ) else if defined NEXT if not "!NEXT:~0,1!"=="-" (
      set "JOINED=1"
    )
    if not defined NEXT set "JOINED=0"
    if "!JOINED!"=="1" (
      set "CFG_EXTRA=!CFG_EXTRA! "!ARG!=!NEXT!""
      shift
    ) else (
      set "CFG_EXTRA=!CFG_EXTRA! "!ARG!=""
    )
  ) else (
    set "CFG_EXTRA=!CFG_EXTRA! "!ARG!""
  )
) else if "!PFX!"=="-U" (
  set "CFG_EXTRA=!CFG_EXTRA! "!ARG!""
) else (
  set "BLD_EXTRA=!BLD_EXTRA! %1"
)
shift
goto :collect
:collected
rem tests/powershell/build-bat-args.tests.ps1 checks the routing without building.
if defined GOSURVEY_BUILD_PRINT_ARGS (
  echo CFG:!CFG_EXTRA!
  echo BLD:!BLD_EXTRA!
  exit /b 0
)

rem --- MSVC environment (fast direct lookup; falls back to vcvars64.bat) --
where cl >nul 2>&1
if not errorlevel 1 if defined INCLUDE if defined LIB goto :configured

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
  echo ERROR: vswhere.exe not found - is Visual Studio installed?
  exit /b 1
)

set "VSROOT="
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
  set "VSROOT=%%i"
)
if not defined VSROOT goto :novcvars

set "MSVC_VER="
if exist "%VSROOT%\VC\Tools\MSVC" (
  for /f "delims=" %%v in ('dir /b /ad /on "%VSROOT%\VC\Tools\MSVC"') do set "MSVC_VER=%%v"
)
set "SDK_ROOT=%ProgramFiles(x86)%\Windows Kits\10"
set "SDK_VER="
if exist "%SDK_ROOT%\Include" (
  for /f "delims=" %%v in ('dir /b /ad /on "%SDK_ROOT%\Include\10.*" 2^>nul') do (
    if exist "%SDK_ROOT%\Lib\%%v\um\x64\kernel32.lib" set "SDK_VER=%%v"
  )
)

if defined MSVC_VER if defined SDK_VER (
  set "MSVC_DIR=%VSROOT%\VC\Tools\MSVC\%MSVC_VER%"
  set "PATH=!MSVC_DIR!\bin\Hostx64\x64;!SDK_ROOT!\bin\!SDK_VER!\x64;%PATH%"
  set "INCLUDE=!MSVC_DIR!\include;!SDK_ROOT!\Include\!SDK_VER!\ucrt;!SDK_ROOT!\Include\!SDK_VER!\shared;!SDK_ROOT!\Include\!SDK_VER!\um;!SDK_ROOT!\Include\!SDK_VER!\winrt"
  set "LIB=!MSVC_DIR!\lib\x64;!SDK_ROOT!\Lib\!SDK_VER!\ucrt\x64;!SDK_ROOT!\Lib\!SDK_VER!\um\x64"
  goto :configured
)

set "VCVARS=%VSROOT%\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" goto :novcvars
call "%VCVARS%" >nul
if errorlevel 1 (
  echo ERROR: vcvars64.bat failed.
  exit /b 1
)

:configured
where cl >nul 2>&1
if errorlevel 1 (
  echo ERROR: cl.exe not found. Open "x64 Native Tools Command Prompt for VS" or install the C++ build tools.
  exit /b 1
)

if not defined GOSURVEY_QT_ROOT set "GOSURVEY_QT_ROOT=C:\Qt\6.8.3\msvc2022_64"
set "CACHEARGS="
if "%VSMULTI%"=="0" if defined GOSURVEY_USE_SCCACHE (
  set "GOSURVEY_SCCACHE="
  for /f "usebackq tokens=*" %%i in (`where sccache 2^>nul`) do if not defined GOSURVEY_SCCACHE set "GOSURVEY_SCCACHE=%%i"
  if not defined GOSURVEY_SCCACHE if exist "%LOCALAPPDATA%\Programs\sccache\sccache.exe" set "GOSURVEY_SCCACHE=%LOCALAPPDATA%\Programs\sccache\sccache.exe"
  if defined GOSURVEY_SCCACHE (
    if not defined SCCACHE_CACHE_SIZE set "SCCACHE_CACHE_SIZE=20G"
    if not defined SCCACHE_GHA_ENABLED set "SCCACHE_GHA_ENABLED=false"
    set "CACHEARGS="-DCMAKE_C_COMPILER_LAUNCHER=!GOSURVEY_SCCACHE!" "-DCMAKE_CXX_COMPILER_LAUNCHER=!GOSURVEY_SCCACHE!" -DGOSURVEY_USE_PCH=OFF"
  )
)

set "RUNTIMEDIR=%CD%\build"
if /i "%CFGNAME%"=="debug" set "RUNTIMEDIR=%CD%\build\debug"
if "%VSMULTI%"=="1" set "RUNTIMEDIR=%CD%\build\%VSCONFIG%"

set "QTARGS=-DGOSURVEY_BUILD_TESTS=ON "-DCMAKE_PREFIX_PATH=!GOSURVEY_QT_ROOT!" -UQt6*_DIR -UGOSURVEY_WINDEPLOYQT !CACHEARGS!!CFG_EXTRA!"

rem --- run with pretty colored progress UI when Python is available -------
where python >nul 2>&1
if not errorlevel 1 (
  set "UI_VS="
  if "%VSMULTI%"=="1" set "UI_VS=--vs-config %VSCONFIG%"
  set "UI_CFGONLY="
  if "%VSCONFIGUREONLY%"=="1" set "UI_CFGONLY=--configure-only"
  set "GOSURVEY_UI_CFG_ARGS=!QTARGS!"
  set "GOSURVEY_UI_BLD_ARGS=!BLD_EXTRA!"
  python "%~dp0tools\build-ui.py" --preset %PRESET% --config %CFGNAME% --build-dir "%BUILDDIR%" --runtime-dir "%RUNTIMEDIR%" --source-dir "%CD%" !UI_VS! !UI_CFGONLY!
  exit /b !errorlevel!
)

rem --- plain fallback when Python is unavailable --------------------------
cmake --preset %PRESET% %QTARGS%
if errorlevel 1 exit /b 1
if "%VSCONFIGUREONLY%"=="1" exit /b 0
if "%VSMULTI%"=="1" (
  cmake --build "%BUILDDIR%" --config %VSCONFIG%%BLD_EXTRA%
) else (
  cmake --build "%BUILDDIR%"%BLD_EXTRA%
)
if errorlevel 1 exit /b 1
cmake "-DRES_SRC=%CD%\resources" "-DCSMAP_SRC=%CD%\third_party\csmap\dictionaries" "-DOUT=%RUNTIMEDIR%\resources" -P "%~dp0cmake\StageResourcesFast.cmake"
if errorlevel 1 exit /b 1

echo.
echo Built ^(%CFGNAME%^). Applications: %RUNTIMEDIR%
exit /b 0

:novcvars
echo ERROR: could not locate vcvars64.bat - install the MSVC C++ build tools.
exit /b 1
