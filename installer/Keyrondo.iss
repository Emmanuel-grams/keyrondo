; Keyrondo installer (Inno Setup). Built by release.ps1:
;   ISCC.exe /DAppVersion=1.0.0 installer\Keyrondo.iss
; Per user by default, without an admin prompt, like EG Player.

#ifndef AppVersion
  #define AppVersion "1.0.0"
#endif
#ifdef TestBuild
  #define AppName "Keyrondo Test"
  #define AppGuid "{{6E1B40C7-2F8D-4A95-9C33-KR0000000TST}"
  #define OldKey "{2D0C5C1B-7E54-4D53-9B7B-EG0000000TST}_is1"
  #define RunName "Keyrondo Test"
  #define OldRunName "EG Macros Test"
#else
  #define AppName "Keyrondo"
  #define AppGuid "{{9D3F61A8-0C7E-4F52-B1D4-7A2E58C90B36}"
  ; EG Macros, the name until 1.3
  #define OldKey "{B7C41E52-93D8-4B0F-8A16-5D2E7F90C3A4}_is1"
  #define RunName "Keyrondo"
  #define OldRunName "EG Macros"
#endif
#define AppExe "Keyrondo.exe"
#ifndef SrcDir
  #define SrcDir "..\dist\Keyrondo"
#endif
#ifndef OutDir
  #define OutDir "..\releases"
#endif

[Setup]
AppId={#AppGuid}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher=Keyrondo
AppComments=Macros and automation for Windows
VersionInfoVersion={#AppVersion}
VersionInfoProductName={#AppName}
VersionInfoDescription={#AppName} Setup
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
DisableDirPage=auto
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog commandline
UsePreviousPrivileges=yes
OutputDir={#OutDir}
OutputBaseFilename=Keyrondo-Setup-{#AppVersion}
SetupIconFile=..\assets\keyrondo.ico
UninstallDisplayIcon={app}\{#AppExe}
UninstallDisplayName={#AppName}
WizardStyle=modern
Compression=lzma2/max
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
ChangesAssociations=yes
CloseApplications=force
RestartApplications=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

; Keyrondo's type, EG Tessel, also here: Setup takes it along and lends it to itself while it runs (see InitializeSetup), so
; nothing is left on the PC. Where it's missing (the uninstaller), Windows' Segoe UI stands in, at the same sizes.
[LangOptions]
DialogFontName=EG Tessel
WelcomeFontName=EG Tessel

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"
Name: "autostart"; Description: "Start Keyrondo with Windows, so that hotkeys always work"; GroupDescription: "Windows integration:"; Flags: unchecked
Name: "assoc"; Description: "Open .keyrondo files with Keyrondo (and .egmacro files from EG Macros)"; GroupDescription: "Windows integration:"

[Files]
Source: "{#SrcDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
; for Setup's own pages only: never installed
Source: "..\assets\fonts\EGTessel-Regular.ttf"; Flags: dontcopy
Source: "..\assets\fonts\EGTessel-Bold.ttf"; Flags: dontcopy

[Icons]
#ifndef TestBuild
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\{#AppExe}"; Comment: "Macros and automation"; AppUserModelID: "Keyrondo.Keyrondo"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExe}"; Tasks: desktopicon; AppUserModelID: "Keyrondo.Keyrondo"

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "Keyrondo"; ValueData: """{app}\{#AppExe}"" --tray"; Tasks: autostart; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\.keyrondo"; ValueType: string; ValueData: "Keyrondo.macro"; Tasks: assoc; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\.egmacro"; ValueType: string; ValueData: "Keyrondo.macro"; Tasks: assoc; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\Keyrondo.macro"; ValueType: string; ValueData: "Keyrondo macro"; Tasks: assoc; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\Keyrondo.macro\DefaultIcon"; ValueType: string; ValueData: "{app}\{#AppExe},0"; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\Keyrondo.macro\shell\open\command"; ValueType: string; ValueData: """{app}\{#AppExe}"" ""%1"""; Tasks: assoc
#endif

[Run]
; also after a silent update, so that the app comes back by itself
Filename: "{app}\{#AppExe}"; Parameters: "{code:LaunchParams}"; Description: "{cm:LaunchProgram,{#AppName}}"; Flags: nowait postinstall

[Code]
const
  UninstallKey = 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{#OldKey}';
  RunKey = 'Software\Microsoft\Windows\CurrentVersion\Run';
  FR_PRIVATE = $10;

function AddFontResourceEx(FileName: String; Flags: Cardinal; Reserved: Cardinal): Integer;
  external 'AddFontResourceExW@gdi32.dll stdcall';
function RemoveFontResourceEx(FileName: String; Flags: Cardinal; Reserved: Cardinal): Integer;
  external 'RemoveFontResourceExW@gdi32.dll stdcall';

// A font of Keyrondo's for this process only (no other program sees it, and it goes when Setup ends)
procedure LendFont(Name: String);
begin
  ExtractTemporaryFile(Name);
  if AddFontResourceEx(ExpandConstant('{tmp}\' + Name), FR_PRIVATE, 0) = 0 then
    Log('The font ' + Name + ' could not be loaded: Segoe UI stands in');
end;

// before the wizard is made, which asks for EG Tessel in [LangOptions]
function InitializeSetup: Boolean;
begin
  LendFont('EGTessel-Regular.ttf');
  LendFont('EGTessel-Bold.ttf');
  Result := True;
end;

// handed back, so that Setup can delete its temporary folder
procedure DeinitializeSetup;
begin
  RemoveFontResourceEx(ExpandConstant('{tmp}\EGTessel-Regular.ttf'), FR_PRIVATE, 0);
  RemoveFontResourceEx(ExpandConstant('{tmp}\EGTessel-Bold.ttf'), FR_PRIVATE, 0);
end;

// EG Macros, as this was called until 1.3: where it is installed, if it is and may be removed from here
function OldValue(Name: String): String;
begin
  Result := '';
  if not RegQueryStringValue(HKCU, UninstallKey, Name, Result) then
    if IsAdmin then
      if not RegQueryStringValue(HKLM64, UninstallKey, Name, Result) then
        RegQueryStringValue(HKLM32, UninstallKey, Name, Result);
end;

// so that it is closed when it runs
procedure RegisterExtraCloseApplicationsResources;
var
  Dir: String;
begin
  Dir := OldValue('Inno Setup: App Path');
  if (Dir <> '') and FileExists(AddBackslash(Dir) + 'EGMacros.exe') then
#if Ver >= 0x07000000
    RegisterExtraCloseApplicationsResource(AddBackslash(Dir) + 'EGMacros.exe');
#else
    RegisterExtraCloseApplicationsResource(False, AddBackslash(Dir) + 'EGMacros.exe');
#endif
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  // also when it was turned on in the settings
  if CurUninstallStep = usPostUninstall then
    RegDeleteValue(HKCU, RunKey, '{#RunName}');
end;

// Its own uninstaller removes it. Macros and settings aren't part of that; Keyrondo takes them over at its first start.
procedure CurStepChanged(CurStep: TSetupStep);
var
  Uninstaller: String;
  Code: Integer;
  Auto: Boolean;
begin
  if CurStep <> ssPostInstall then   // not earlier: what runs is closed when the installation begins
    exit;
  Uninstaller := RemoveQuotes(OldValue('UninstallString'));
  Auto := RegValueExists(HKCU, RunKey, '{#OldRunName}');
  if (Uninstaller <> '') and FileExists(Uninstaller) then
  begin
    Log('EG Macros is installed; removing it: ' + Uninstaller);
    if not Exec(Uninstaller, '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART', '', SW_HIDE, ewWaitUntilTerminated, Code) then
      Log('That failed: ' + SysErrorMessage(Code))
    else
      Log(Format('Its uninstaller answered %d', [Code]));
#ifndef TestBuild
    // that took its file type along, which is ours now
    if WizardIsTaskSelected('assoc') then
      RegWriteStringValue(HKA, 'Software\Classes\.egmacro', '', 'Keyrondo.macro');
#endif
  end;
  // it started with Windows: then Keyrondo does
  if Auto and (Uninstaller <> '') then
  begin
    RegDeleteValue(HKCU, RunKey, '{#OldRunName}');
    if not RegValueExists(HKCU, RunKey, '{#RunName}') then
      RegWriteStringValue(HKCU, RunKey, '{#RunName}', '"' + ExpandConstant('{app}\{#AppExe}') + '" --tray');
  end;
end;

function LaunchParams(Param: String): String;
begin
  // a copy that still runs (a portable one, for example) makes room
  Result := '--replace';
  if ExpandConstant('{param:tray|0}') = '1' then
    Result := Result + ' --tray';
  // an update of a copy that was started with a data folder of its own
  if ExpandConstant('{param:data|}') <> '' then
    Result := Result + ' --data "' + ExpandConstant('{param:data|}') + '"';
end;
