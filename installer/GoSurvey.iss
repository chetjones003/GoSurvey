; GoSurvey installer (Inno Setup 6) — ADR-029 (c).
;
; This ONE script replaces the per-version copies (0.3.1.iss, 0.4.0.iss) that were
; hand-edited per release and carried absolute C:\Users\chetj\... paths, which meant
; the shipped artifact could only be produced on one machine.
;
; Version resolution, in priority order:
;   1. ISCC /DAppVersion=... /DAppVersionQuad=...   (what CI passes)
;   2. build\.cmake\release\generated\version.iss                  (written by CMake from project(VERSION))
;   3. the 0.0.0-local fallback below               (an un-configured tree)
; The fallback is deliberately not a plausible release number: a build that reaches it
; has bypassed the single version source and should be obvious at a glance.
;
; Build it locally with:   iscc installer\GoSurvey.iss
; Or with an explicit version: iscc /DAppVersion=0.5.0-beta.7 /DAppVersionQuad=0.5.0.7 installer\GoSurvey.iss

#ifndef AppVersion
  #ifexist "..\build\.cmake\release\generated\version.iss"
    #include "..\build\.cmake\release\generated\version.iss"
  #endif
#endif
#ifndef AppVersion
  #define AppVersion "0.0.0-local"
#endif
#ifndef AppVersionQuad
  #define AppVersionQuad "0.0.0.0"
#endif

; Where the built binaries live, relative to this script. CI overrides for an out-of-tree build.
#ifndef BuildDir
  #define BuildDir "..\build"
#endif
#ifndef OutputDir
  #define OutputDir "Output"
#endif

; The offline installer must carry the Microsoft VC++ runtime. CI and local packaging put it in
; build/ before ISCC; fail instead of silently producing an installer that needs a network fetch.
#ifnexist "..\build\vc_redist.x64.exe"
  #error Missing build\vc_redist.x64.exe; fetch it with tools\fetch-vc-redist.ps1 before packaging.
#endif

#define MyAppName "GoSurvey"
#define MyAppPublisher "Chet Jones"
#define MyAppURL "https://github.com/chetjones003/GoSurvey"
; Stable, version-free executable name (ADR-029 (b)). Do not reintroduce the version here:
; the installed path must not change per release or shortcuts, or the REQ-078 update flow breaks.
#define MyAppExeName "GoSurvey.exe"

[Setup]
; AppId identifies the application across versions — it is what makes an install an UPGRADE
; rather than a second copy. It is unchanged from 0.3.1/0.4.0 on purpose.
AppId={{02774040-27C9-4A9A-A999-86E641C42F78}
AppName={#MyAppName}
AppVersion={#AppVersion}
; AppVersion may carry a prerelease suffix ("0.5.0-beta.7"), which is not a valid version
; resource, so the numeric quad is stated separately rather than inferred.
VersionInfoVersion={#AppVersionQuad}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
AppSupportURL={#MyAppURL}
AppUpdatesURL={#MyAppURL}
; ADR-072: every install belongs to the current Windows user. This also keeps normal updates
; writable without elevation and gives new installs a stable per-user path.
DefaultDirName={localappdata}\Programs\{#MyAppName}
UsePreviousAppDir=no
UninstallDisplayIcon={app}\{#MyAppExeName}
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
DisableProgramGroupPage=yes
LicenseFile=License.txt
InfoAfterFile=InfoAfter.txt
PrivilegesRequired=lowest
OutputDir={#OutputDir}
OutputBaseFilename=GoSurvey-{#AppVersion}-Installer
SetupIconFile=..\resources\icons\app.ico
SolidCompression=yes
WizardStyle=modern dynamic

; REQ-078 / ADR-029 (f): the running application publishes these mutexes (see
; PublishInstallerDetectionMutex in src/app/main.cpp). Without them a silent update
; cannot tell that GoSurvey is running, and fails trying to replace a locked .exe.
; Both namespaces are published so the legacy elevated build and the per-user build can
; detect the same running app during migration/update.
AppMutex=GoSurveyAppMutex,Global\GoSurveyAppMutex
CloseApplications=yes
RestartApplications=yes
; [Registry] makes GoSurvey open projects, so Explorer must reread the file types.
ChangesAssociations=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[InstallDelete]
; Sweep the version-stamped executables shipped up to 0.4.0 (ADR-029 (b)). Without this an
; upgraded install keeps the stable GoSurvey.exe path, now backed by the Qt application.
; shortcut still pointing at it would launch a version that can never update itself again.
Type: files; Name: "{app}\GoSurvey-*.exe"
Type: files; Name: "{app}\GoSurvey.exe"
; Clear the bundled resource trees before laying down the new payload so an icon/hatch/block
; that was renamed or removed between releases does not linger in the installed copy. These are
; app assets only — user data lives in %APPDATA%\GoSurvey and is untouched.
Type: filesandordirs; Name: "{app}\resources\icons"
Type: filesandordirs; Name: "{app}\resources\hatches"
Type: filesandordirs; Name: "{app}\resources\linetypes"
Type: filesandordirs; Name: "{app}\resources\blocks"
Type: filesandordirs; Name: "{app}\resources\field-code-templates"
; The licence texts are rebuilt each release (REQ-520), so a licence removed between releases must not linger.
Type: filesandordirs; Name: "{app}\licenses"

[Files]
Source: "{#BuildDir}\{#MyAppExeName}"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#BuildDir}\resources\*"; DestDir: "{app}\resources"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\samples\maple-topo.csv"; DestDir: "{app}\samples"; Flags: ignoreversion
Source: "..\samples\maple-day2.csv"; DestDir: "{app}\samples"; Flags: ignoreversion
Source: "..\samples\Site Design.dwg"; DestDir: "{app}\samples"; Flags: ignoreversion
Source: "..\samples\Maple Drive Plat.pdf"; DestDir: "{app}\samples"; Flags: ignoreversion
Source: "..\samples\topo-site-clean.csv"; DestDir: "{app}\samples"; Flags: ignoreversion
Source: "..\samples\topo-site-field-review-test.csv"; DestDir: "{app}\samples"; Flags: ignoreversion
Source: "..\samples\maple-control.rw5"; DestDir: "{app}\samples"; Flags: ignoreversion
Source: "..\samples\road-control.rw5"; DestDir: "{app}\samples"; Flags: ignoreversion
Source: "..\samples\riverside-network.dat"; DestDir: "{app}\samples"; Flags: ignoreversion
Source: "{#BuildDir}\pdfium.dll"; DestDir: "{app}"; Flags: ignoreversion
; Qt6Test.dll is not part of the app; tools/verify-qt-deployment.ps1 excludes it from the deployed set too.
Source: "{#BuildDir}\*.dll"; DestDir: "{app}"; Excludes: "Qt6Test.dll"; Flags: ignoreversion
Source: "{#BuildDir}\qt.conf"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#BuildDir}\qt-plugins\*"; DestDir: "{app}\qt-plugins"; Flags: ignoreversion recursesubdirs createallsubdirs
; The licence texts that installer/License.txt names (REQ-520). Relative to this script's folder.
Source: "licenses\*"; DestDir: "{app}\licenses"; Flags: ignoreversion recursesubdirs createallsubdirs
; The full notice (License.txt) is installed too, so the LibreDWG source offer and every third-party notice
; are on the user's machine, not only on the installer's licence page (REQ-520).
Source: "License.txt"; DestDir: "{app}\licenses"; DestName: "NOTICE.txt"; Flags: ignoreversion
; Redistributable under Microsoft's license terms; installed quietly during setup (see [Run]).
Source: "{#BuildDir}\vc_redist.x64.exe"; DestDir: "{app}\redist"; DestName: "VC_redist.x64.exe"; Flags: ignoreversion
; NOTE: Don't use "Flags: ignoreversion" on any shared system files

[Icons]
Name: "{autoprograms}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Registry]
; Double-clicking a project, or one a coworker sent, opens it (#1931). Per-user like the install itself.
; Drawings (.dwg) are left with whichever CAD program the user has chosen for them.
Root: HKCU; Subkey: "Software\Classes\.gsproj"; ValueType: string; ValueData: "GoSurvey.Project"; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKCU; Subkey: "Software\Classes\GoSurvey.Project"; ValueType: string; ValueData: "GoSurvey project"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\GoSurvey.Project\DefaultIcon"; ValueType: string; ValueData: "{app}\{#MyAppExeName},0"
Root: HKCU; Subkey: "Software\Classes\GoSurvey.Project\shell\open\command"; ValueType: string; ValueData: """{app}\{#MyAppExeName}"" ""%1"""
Root: HKCU; Subkey: "Software\Classes\.gspack"; ValueType: string; ValueData: "GoSurvey.SharedProject"; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKCU; Subkey: "Software\Classes\GoSurvey.SharedProject"; ValueType: string; ValueData: "GoSurvey shared project"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\GoSurvey.SharedProject\DefaultIcon"; ValueType: string; ValueData: "{app}\{#MyAppExeName},0"
Root: HKCU; Subkey: "Software\Classes\GoSurvey.SharedProject\shell\open\command"; ValueType: string; ValueData: """{app}\{#MyAppExeName}"" ""%1"""

[Code]
const
  AppUninstallKey = 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{02774040-27C9-4A9A-A999-86E641C42F78}_is1';

// A direct installer launch must not replace a build already installed at this version or newer. The bootstrap
// performs the same check before downloading; this protects users who run the installer itself.
function IsVersionInstalledAtLeast(RootKey: Integer): Boolean;
var
  InstalledVersion: String;
  InstalledPackedVersion: Int64;
  SetupPackedVersion: Int64;
begin
  Result := False;
  if RegQueryStringValue(RootKey,
       AppUninstallKey,
       'DisplayVersion', InstalledVersion) and
     StrToVersion(InstalledVersion, InstalledPackedVersion) and
     StrToVersion('{#AppVersion}', SetupPackedVersion) then
    Result := ComparePackedVersion(InstalledPackedVersion, SetupPackedVersion) >= 0;
end;

// A machine-wide (Program Files) install is registered under HKLM. Setup runs per-user, so it
// cannot replace that copy; it has to be removed with one UAC consent. Returns True when the
// registration exists in this registry view, with the uninstaller path it names.
function FindMachineInstallIn(RootKey: Integer; var Uninstaller: String): Boolean;
var
  Location: String;
begin
  Result := RegKeyExists(RootKey, AppUninstallKey);
  if not Result then
    Exit;
  if not RegQueryStringValue(RootKey, AppUninstallKey, 'InstallLocation', Location) or (Location = '') then
    Location := GetEnv('ProgramW6432') + '\{#MyAppName}';
  Uninstaller := AddBackslash(Location) + 'unins000.exe';
end;

function FindMachineInstall(var Uninstaller: String): Boolean;
begin
  Result := FindMachineInstallIn(HKLM64, Uninstaller) or FindMachineInstallIn(HKLM32, Uninstaller);
end;

function HasMachineInstall: Boolean;
var
  Ignored: String;
begin
  Result := FindMachineInstall(Ignored);
end;

// A machine-wide copy always needs removing, even when its version is current: leaving it keeps
// the shared Start Menu shortcut pointing at Program Files, which is how 0.7.4 kept launching
// after an update to the per-user copy.
function IsVersionAlreadyInstalled: Boolean;
begin
  Result := (not HasMachineInstall) and IsVersionInstalledAtLeast(HKCU);
end;

function CopyUserData(const Source, Dest: String): Boolean;
var
  ResultCode: Integer;
begin
  Result := Exec(ExpandConstant('{sys}\xcopy.exe'),
    '"' + Source + '\*" "' + Dest + '\" /E /I /H /Y /Q', '', SW_HIDE, ewWaitUntilTerminated, ResultCode)
    and (ResultCode = 0);
end;

// Removes the machine-wide install with a UAC prompt. The old uninstaller also deletes
// %APPDATA%\GoSurvey, so settings are copied aside first and put back afterwards.
// Returns '' on success, otherwise the reason Setup must stop.
function RemoveMachineInstall: String;
var
  Uninstaller, DataPath, BackupPath, ShortcutPath: String;
  ResultCode: Integer;
  HadData: Boolean;
begin
  Result := '';
  if not FindMachineInstall(Uninstaller) then
    Exit;
  if not FileExists(Uninstaller) then
  begin
    Result := 'GoSurvey is installed for all users, but its uninstaller (' + Uninstaller +
      ') is missing. Remove the old GoSurvey from Windows Settings > Apps, then run Setup again.';
    Exit;
  end;

  DataPath := ExpandConstant('{userappdata}\{#MyAppName}');
  BackupPath := ExpandConstant('{localappdata}\{#MyAppName}-migration-backup');
  HadData := DirExists(DataPath);
  if HadData then
  begin
    DelTree(BackupPath, True, True, True);
    if not CopyUserData(DataPath, BackupPath) then
    begin
      Result := 'Setup could not back up your GoSurvey settings, so the old all-users copy was not removed.';
      Exit;
    end;
  end;

  Log('Removing the machine-wide GoSurvey install with ' + Uninstaller);
  if not ShellExec('runas', Uninstaller, '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART', '',
                   SW_SHOWNORMAL, ewWaitUntilTerminated, ResultCode) then
    Result := 'GoSurvey is installed for all users and Windows did not allow Setup to remove it (error ' +
      IntToStr(ResultCode) + '). Approve the Windows administrator prompt, or remove the old GoSurvey from Windows Settings > Apps, then run Setup again.'
  else if ResultCode <> 0 then
    Result := 'The old all-users GoSurvey uninstaller returned exit code ' + IntToStr(ResultCode) + '. Setup did not install the new version.'
  else if HasMachineInstall then
    Result := 'The old all-users GoSurvey is still registered after its uninstaller finished. Setup did not install the new version.';

  if HadData then
  begin
    if CopyUserData(BackupPath, DataPath) then
      DelTree(BackupPath, True, True, True)
    else if Result = '' then
      Result := 'Setup could not restore your GoSurvey settings. They are saved in ' + BackupPath + '.';
  end;
  if Result <> '' then
    Exit;

  // The shared shortcut must not survive: it would keep opening the Program Files copy.
  ShortcutPath := GetEnv('ProgramData') + '\Microsoft\Windows\Start Menu\Programs\{#MyAppName}.lnk';
  if FileExists(ShortcutPath) and not DeleteFile(ShortcutPath) then
    Log('Could not remove the shared Start Menu shortcut ' + ShortcutPath);
end;

// Runs after the wizard (or silent flow) and before any file is written, so a refused UAC prompt
// stops Setup with the old install intact instead of leaving two copies.
function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := RemoveMachineInstall;
end;

function InitializeSetup: Boolean;
begin
  Result := not IsVersionAlreadyInstalled;
  if not Result then
  begin
    Log('GoSurvey {#AppVersion} or newer is already installed; Setup will not replace it.');
    if not WizardSilent then
      MsgBox('GoSurvey {#AppVersion} or newer is already installed.', mbInformation, MB_OK);
  end;
end;

// True when Setup was started by the in-app updater with /RELAUNCH=1 (REQ-078).
//
// Needed because /RESTARTAPPLICATIONS cannot do this job: it only restarts applications that
// Restart Manager itself shut down, and the updater's own process has already exited by the time
// Setup performs its Restart Manager scan. Nothing is registered, so nothing is restarted — which
// is exactly what happened in the first live update: the app closed and never came back.
//
// Gated on the parameter rather than on "was this a silent install" so that an ordinary scripted
// deployment (/SILENT from an IT script) still does NOT pop a GUI on someone's screen.
function WantsRelaunch: Boolean;
begin
  Result := ExpandConstant('{param:RELAUNCH|0}') = '1';
end;

// The per-user bootstrap and in-app updater carry the licensed app-local CRT DLLs beside the
// executable. The Microsoft Store installation keeps using the shared redistributable.
function WantsRuntimeRedist: Boolean;
begin
  Result := ExpandConstant('{param:SKIPVCREDIST|0}') <> '1';
end;

[Run]
; Store path retains the shared redistributable. Per-user bootstrap/updater paths carry local CRT DLLs.
Filename: "{app}\redist\VC_redist.x64.exe"; Parameters: "/install /quiet /norestart"; StatusMsg: "Installing Microsoft Visual C++ runtime..."; Flags: waituntilterminated; Check: WantsRuntimeRedist
Filename: "{app}\{#MyAppExeName}"; Description: "{cm:LaunchProgram,{#StringChange(MyAppName, '&', '&&')}}"; Flags: nowait postinstall skipifsilent
; The updater's relaunch, routed through Explorer to keep the app in the current user's shell.
; Setup is now per-user under ADR-072; the Explorer launch remains the established update route.
;
; `runasoriginaluser` is the flag meant for this and it was tried first. Setup's log showed it
; accepted the entry ("Run as: Original user", "Type: Exec", correct Filename) and then silently
; produced no process — it depends on obtaining the original user's shell token, which is not
; reliably available when Setup was started from a context that was already elevated. Handing the
; path to Explorer instead makes the shell perform the launch, so the new process inherits
; Explorer's non-elevated token. Verified directly: launched, and measured as non-elevated via
; the process token.
;
; Cost of this route, accepted: Explorer returns immediately and reports nothing, so Setup cannot
; tell whether the app actually started, and on a machine with no running shell the relaunch is a
; silent no-op. Both are acceptable for a best-effort restart -- the update itself has already
; succeeded by this point.
Filename: "{win}\explorer.exe"; Parameters: """{app}\{#MyAppExeName}"""; Flags: nowait; Check: WantsRelaunch

[UninstallRun]
; Clear Windows icon cache to ensure new icon is displayed on reinstall
Filename: "cmd.exe"; Parameters: "/c ""del /f /q %LocalAppData%\IconCache.db"""; Flags: runhidden
; issue #264 retired standalone .gs drawings. This only clears the stale per-user Explorer cache;
; the installer does not register or advertise that extension.
; entry on uninstall/upgrade so an older install's association doesn't linger.
Filename: "reg.exe"; Parameters: "delete ""HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Explorer\FileExts\.gs"" /f"; Flags: runhidden
; Delete user application data (history, layout files, preferences).
; UninstallRun does NOT execute during an upgrade, so an update keeps the user's settings.
Filename: "cmd.exe"; Parameters: "/c ""rmdir /s /q %APPDATA%\GoSurvey"""; Flags: runhidden
