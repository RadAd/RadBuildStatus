; RadBuildStatus installer (Inno Setup 6.6 or later).
;
; Build the Release configuration first, then:
;   ISCC.exe installer\RadBuildStatus.iss /DPlatform=x64
; This creates Bin\Installer\RadBuildStatus-x64-setup.exe
;
; Defines (all can be overridden with /D on the ISCC command line):
;   Platform   - x64 or x86
;   SourceDir  - the folder with RadBuildStatus.exe (default: the Release output for the platform)
;   OutputDir  - where the setup .exe is written

#if Ver < EncodeVer(6, 6, 0)
  #error Inno Setup 6.6 or later is needed (for dark mode).
#endif
#ifndef Platform
  #define Platform "x64"
#endif
#if Platform != "x64" && Platform != "x86"
  #error Platform must be x64 or x86
#endif
#ifndef SourceDir
  #define SourceDir "..\Bin\" + (Platform == "x86" ? "Win32" : Platform) + "Release"
#endif
#ifndef OutputDir
  #define OutputDir "..\Bin\Installer"
#endif
; The tests change these, so that they don't touch the real copy
#ifndef AppName
  #define AppName "RadBuildStatus"
#endif
#ifndef AppGuid
  #define AppGuid "B0B1D9B4-3B0C-4E43-9E2C-6C1B6F6C2D57"
#endif
#define AppExe "RadBuildStatus.exe"

#if !FileExists(AddBackslash(SourcePath) + SourceDir + "\" + AppExe) && !FileExists(SourceDir + "\" + AppExe)
  #error RadBuildStatus.exe was not found in SourceDir. Build the Release configuration first.
#endif
#define ExePath FileExists(SourceDir + "\" + AppExe) ? SourceDir + "\" + AppExe : AddBackslash(SourcePath) + SourceDir + "\" + AppExe
#define AppVersion GetVersionNumbersString(ExePath)

; The Windows App Runtime has to be at least the version of the package that the app is built with
#define RuntimeRelease ""
#define ConfigLine ""
#define ConfigFile
#sub ReadConfigLine
  #define public ConfigLine FileRead(ConfigFile)
  #if Pos('id="Microsoft.WindowsAppSDK.Runtime"', ConfigLine) > 0
    #define VersionPos Pos('version="', ConfigLine) + 9
    #define public RuntimeRelease Copy(ConfigLine, VersionPos, Pos('"', Copy(ConfigLine, VersionPos)) - 1)
  #endif
#endsub
#for {ConfigFile = FileOpen(AddBackslash(SourcePath) + "..\packages.config"); !FileEof(ConfigFile); ""} ReadConfigLine
#expr FileClose(ConfigFile)
#if RuntimeRelease == ""
  #error Microsoft.WindowsAppSDK.Runtime was not found in packages.config
#endif
#define RuntimeMajor Copy(RuntimeRelease, 1, Pos(".", RuntimeRelease) - 1)
#define RuntimeMajorMinor Copy(RuntimeRelease, 1, RPos(".", RuntimeRelease) - 1)
#define RuntimePackage "Microsoft.WindowsAppRuntime." + RuntimeMajor
#define RuntimeUrl "https://aka.ms/windowsappsdk/" + RuntimeMajorMinor + "/" + RuntimeRelease + "/windowsappruntimeinstall-" + Platform + ".exe"

[Setup]
; Identifies the app for upgrades and uninstall - never change it. Installing x86 replaces x64, and the other way around.
AppId={{{#AppGuid}}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher=RadAd
AppPublisherURL=https://github.com/RadAd/RadBuildStatus
AppSupportURL=https://github.com/RadAd/RadBuildStatus/issues
VersionInfoVersion={#AppVersion}
VersionInfoDescription={#AppName} Setup

; For the current user only, as the services, tokens and Start with Windows are too. No administrator prompt.
PrivilegesRequired=lowest
DefaultDirName={autopf}\{#AppName}
DisableProgramGroupPage=yes
#if Platform == "x64"
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
#endif
MinVersion=10.0.17763

OutputDir={#OutputDir}
OutputBaseFilename={#AppName}-{#Platform}-setup
SetupIconFile=..\res\RadBuildStatus.ico
UninstallDisplayIcon={app}\{#AppExe}
UninstallDisplayName={#AppName}
; Light or dark, as Windows is
WizardStyle=modern dynamic
Compression=lzma2/max
SolidCompression=yes

; Tasks are for this run only, as Start with Windows can be changed in the app afterwards
UsePreviousTasks=no
; A running copy is closed in [Code]. This would only hide its window.
CloseApplications=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
; Not ticked when upgrading, as it may have been turned off. Unticked leaves it as it is.
Name: "startup"; Description: "Start {#AppName} with Windows"; GroupDescription: "Startup:"; Check: not IsUpgrade and not HasStartup
Name: "startupupgrade"; Description: "Start {#AppName} with Windows"; GroupDescription: "Startup:"; Flags: unchecked; Check: IsUpgrade and not HasStartup
; Only shown when it isn't installed
Name: "runtime"; Description: "Download and install the Windows App Runtime {#RuntimeMajorMinor} (required, about 120 MB from Microsoft)"; \
    GroupDescription: "Required component:"; Check: RuntimeMissing

[Files]
Source: "{#SourceDir}\*"; Excludes: "*.pdb,*.lib,*.exp,*.winmd"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\{#AppExe}"

[Registry]
; The same as Start with Windows in the app's settings (src\Options.cpp). Removed in [Code].
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "{#AppName}"; \
    ValueData: """{app}\{#AppExe}"""; Tasks: startup startupupgrade
; It may have been turned off in Task Manager
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\Run"; ValueType: none; ValueName: "{#AppName}"; \
    Flags: deletevalue; Tasks: startup startupupgrade

[Run]
Filename: "{app}\{#AppExe}"; Description: "Launch {#AppName}"; Flags: nowait postinstall skipifsilent
; A silent upgrade starts it again if it was running
Filename: "{app}\{#AppExe}"; Flags: nowait; Check: IsRestartNeeded

[Code]
const
  RunKey = 'Software\Microsoft\Windows\CurrentVersion\Run';
  ApprovedKey = 'Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\Run';
  WM_COMMAND = $0111;
  ID_FILE_EXIT = 40002;     // resource.h
  PROCESS_QUERY_LIMITED_INFORMATION = $1000;
  PROCESS_SYNCHRONIZE = $100000;

  RuntimeInstalled = 0;
  RuntimeNotInstalled = 1;
  RuntimeUnknown = 2;

var
  AppClosed: Boolean;         // It was running, and has been closed
  DownloadPage: TDownloadWizardPage;
  RuntimeState: Integer;      // 0 not checked yet, 1 installed, 2 missing
  RuntimeDownloaded: Boolean; // So that going Back and clicking Install again doesn't download it twice

function FindWindowEx(Parent, After: HWND; ClassName: String; Title: Cardinal): HWND;
  external 'FindWindowExW@user32.dll stdcall';
function GetWindowThreadProcessId(Wnd: HWND; var ProcessId: Cardinal): Cardinal;
  external 'GetWindowThreadProcessId@user32.dll stdcall';
function OpenProcess(Access: Cardinal; Inherit: BOOL; ProcessId: Cardinal): THandle;
  external 'OpenProcess@kernel32.dll stdcall';
function QueryFullProcessImageName(Process: THandle; Flags: Cardinal; Name: String; var Size: Cardinal): Cardinal;
  external 'QueryFullProcessImageNameW@kernel32.dll stdcall';
function WaitForSingleObject(Handle: THandle; Milliseconds: Cardinal): Cardinal;
  external 'WaitForSingleObject@kernel32.dll stdcall';
function CloseHandle(Handle: THandle): BOOL;
  external 'CloseHandle@kernel32.dll stdcall';

// Posts Exit to the windows of the copy in Exe, and returns its process, or 0 if it isn't running
function PostExit(Exe: String): THandle;
var
  Wnd: HWND;
  ProcessId, Size: Cardinal;
  Process: THandle;
  Name: String;
begin
  Result := 0;
  Wnd := FindWindowEx(0, 0, 'WinUIDesktopWin32WindowClass', 0);
  while Wnd <> 0 do
  begin
    GetWindowThreadProcessId(Wnd, ProcessId);
    Process := OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION or PROCESS_SYNCHRONIZE, False, ProcessId);
    if Process <> 0 then
    begin
      Size := 1024;
      Name := StringOfChar(' ', Size);
      if (QueryFullProcessImageName(Process, 0, Name, Size) <> 0) and (CompareText(Copy(Name, 1, Size), Exe) = 0) then
      begin
        // It has several windows, and only the main one acts on this
        PostMessage(Wnd, WM_COMMAND, ID_FILE_EXIT, 0);
        if Result = 0 then
        begin
          Result := Process;
          Process := 0;
        end;
      end;
      if Process <> 0 then
        CloseHandle(Process);
    end;
    Wnd := FindWindowEx(0, Wnd, 'WinUIDesktopWin32WindowClass', 0);
  end;
end;

// Exits the copy in Exe, as Exit in its menu does. Copies in other folders are left running.
// Returns False if it doesn't exit within 10 seconds.
function CloseApp(Exe: String): Boolean;
var
  Process: THandle;
begin
  Result := True;
  Process := PostExit(Exe);
  while Result and (Process <> 0) do
  begin
    Log('Closing ' + Exe);
    Result := WaitForSingleObject(Process, 10000) = 0;
    CloseHandle(Process);
    if Result then
    begin
      AppClosed := True;
      Process := PostExit(Exe);   // In case it was started more than once
    end;
  end;
end;

function GetStartup: String;
begin
  if not RegQueryStringValue(HKCU, RunKey, '{#AppName}', Result) then
    Result := '';
end;

function IsUpgrade: Boolean;
begin
  Result := RegKeyExists(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{{#AppGuid}}_is1');
end;

// Whether it has been turned off in Task Manager
function IsTurnedOff: Boolean;
var
  Data: AnsiString;
begin
  Result := RegQueryBinaryValue(HKCU, ApprovedKey, '{#AppName}', Data) and (Length(Data) > 0) and (Ord(Data[1]) and 1 <> 0);
end;

// Whether this copy already starts with Windows
function HasStartup: Boolean;
begin
  Result := (CompareText(GetStartup, '"' + AddBackslash(WizardDirValue) + '{#AppExe}"') = 0) and not IsTurnedOff;
end;

function IsRestartNeeded: Boolean;
begin
  Result := WizardSilent and AppClosed;
end;

// Whether Windows itself can add the runtime to an app that isn't packaged (Windows 11 24H2 and later).
// Before that the runtime's DDLM package is needed as well.
function OsHasDynamicDependencies: Boolean;
var
  Version: TWindowsVersion;
begin
  GetWindowsVersionEx(Version);
  Result := Version.Build >= 26100;
end;

// Whether the runtime is installed for this user and architecture. Asks PowerShell, the 64-bit one on 64-bit
// Windows, since Get-AppxPackage doesn't work in the 32-bit one.
function CheckRuntime: Integer;
var
  Script, NeedDdlm: String;
  ResultCode: Integer;
begin
  if OsHasDynamicDependencies then
    NeedDdlm := '$false'
  else
    NeedDdlm := '$true';
  Script :=
    'try { ' +
      '$min = [version]''{#RuntimeRelease}.0''; ' +
      '$found = { param($name) [bool](Get-AppxPackage -Name $name | Where-Object { ' +
        '$v = [version]$_.Version; $_.Architecture -eq ''{#Platform}'' -and $v.Major -eq $min.Major -and $v -ge $min }) }; ' +
      'if (-not (& $found ''{#RuntimePackage}'')) { exit 11 }; ' +
      'if (' + NeedDdlm + ' -and -not (& $found ''Microsoft.WinAppRuntime.DDLM.*'')) { exit 11 }; ' +
      'exit 10 ' +
    '} catch { exit 12 }';
  // Distinct exit codes, so that a PowerShell that fails to start isn't taken as "not installed"
  Result := RuntimeUnknown;
  if Exec(ExpandConstant('{sysnative}\WindowsPowerShell\v1.0\powershell.exe'),
          '-NoProfile -NonInteractive -ExecutionPolicy Bypass -Command "' + Script + '"',
          '', SW_HIDE, ewWaitUntilTerminated, ResultCode) then
  begin
    if ResultCode = 10 then
      Result := RuntimeInstalled
    else if ResultCode = 11 then
      Result := RuntimeNotInstalled;
  end;
  Log(Format('Windows App Runtime {#RuntimeRelease} ({#Platform}) check: %d (0 installed, 1 missing, 2 unknown)', [Result]));
end;

// Checked once, as Setup asks several times. If it can't be told it is assumed to be installed, as Windows
// offers the download when the app starts without it.
function RuntimeMissing: Boolean;
begin
  if RuntimeState = 0 then
  begin
    if CheckRuntime = RuntimeNotInstalled then
      RuntimeState := 2
    else
      RuntimeState := 1;
  end;
  Result := RuntimeState = 2;
end;

procedure InitializeWizard;
begin
  DownloadPage := CreateDownloadPage(SetupMessage(msgWizardPreparing),
                                     'Downloading the Windows App Runtime {#RuntimeMajorMinor}, which {#AppName} needs...', nil);
end;

// After Install is clicked, and for silent installs, which take the default answer: install anyway
function NextButtonClick(CurPageID: Integer): Boolean;
var
  ResultCode: Integer;
begin
  Result := True;
  if (CurPageID <> wpReady) or not WizardIsTaskSelected('runtime') or not RuntimeMissing then
    exit;

  DownloadPage.Clear;
  DownloadPage.Add('{#RuntimeUrl}', 'windowsappruntimeinstall.exe', '');
  DownloadPage.Show;
  try
    if not RuntimeDownloaded then
    begin
      try
        DownloadPage.Download;
        RuntimeDownloaded := True;
      except
        // Cancelled: stay on this page, from where Back leads to the task
        if DownloadPage.AbortedByUser then
          Result := False
        else
          Result := SuppressibleMsgBox('The Windows App Runtime {#RuntimeMajorMinor} could not be downloaded:' + #13#10 +
                                       AddPeriod(GetExceptionMessage) + #13#10#13#10 +
                                       'Install {#AppName} anyway? It won''t start until the runtime is installed.',
                                       mbError, MB_YESNO, IDYES) = IDYES;
        exit;
      end;
    end;

    DownloadPage.SetText('Installing the Windows App Runtime {#RuntimeMajorMinor}...', '');
    DownloadPage.SetProgress(0, 0);
    if Exec(ExpandConstant('{tmp}\windowsappruntimeinstall.exe'), '--quiet', '', SW_HIDE, ewWaitUntilTerminated, ResultCode) then
      Log(Format('Windows App Runtime installer exit code: 0x%.8x', [ResultCode]))
    else
      Log('Windows App Runtime installer could not be started: ' + SysErrorMessage(ResultCode));

    // Judged by whether it is installed now rather than by the exit code
    if CheckRuntime = RuntimeNotInstalled then
      Result := SuppressibleMsgBox('The Windows App Runtime {#RuntimeMajorMinor} could not be installed.' + #13#10#13#10 +
                                   'Install {#AppName} anyway? It won''t start until the runtime is installed.',
                                   mbError, MB_YESNO, IDYES) = IDYES
    else
      RuntimeState := 1;
  finally
    DownloadPage.Hide;
  end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  if not CloseApp(ExpandConstant('{app}\{#AppExe}')) then
    Result := '{#AppName} is running and could not be closed. Exit it from the menu of its notification icon, then try again.';
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep <> usUninstall then
    exit;
  // Nothing has been removed yet. A silent uninstall gives up.
  while not CloseApp(ExpandConstant('{app}\{#AppExe}')) do
  begin
    if SuppressibleMsgBox('{#AppName} is running and could not be closed. Exit it from the menu of its notification icon, then try again.',
                          mbError, MB_RETRYCANCEL, IDCANCEL) <> IDRETRY then
      Abort;
  end;
  // It may have been set by the app rather than by Setup. Another copy's is left alone.
  if CompareText(GetStartup, ExpandConstant('"{app}\{#AppExe}"')) = 0 then
  begin
    RegDeleteValue(HKCU, RunKey, '{#AppName}');
    RegDeleteValue(HKCU, ApprovedKey, '{#AppName}');
  end;
end;
