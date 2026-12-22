; CatoRAR Windows x64 Production Installer Script (Inno Setup 6)
; Copyright (c) 2026 CatHaxor (https://cathaxor.com) — MIT License

#define MyAppName "CatoRAR"
#define MyAppVersion "1.0.0"
#define MyAppPublisher "CatHaxor"
#define MyAppURL "https://cathaxor.com"
#define MyAppExeName "CatoRAR.exe"
#ifndef StageDir
  #define StageDir "..\dist\stage-x64"
#endif

[Setup]
AppId={{C7A09A21-7C5C-4F10-9B2A-CA70AA202600}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppVerName={#MyAppName} {#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
AppSupportURL={#MyAppURL}
AppUpdatesURL={#MyAppURL}
DefaultDirName={autopf}\{#MyAppName}
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes
LicenseFile=..\LICENSE
OutputDir=..\dist
OutputBaseFilename=CatoRAR-Setup-x64
SetupIconFile=..\assets\branding\catorar-mark.ico
UninstallDisplayIcon={app}\{#MyAppExeName}
Compression=lzma2/max
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
WizardStyle=modern
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
CloseApplications=yes
RestartApplications=no
ChangesEnvironment=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "Create a &desktop shortcut"; GroupDescription: "Additional shortcuts:"
Name: "startmenu"; Description: "Create a &Start Menu shortcut"; GroupDescription: "Additional shortcuts:"; Flags: checkedonce
Name: "contextmenu"; Description: "Enable Windows Explorer &context menu integration (per-user)"; GroupDescription: "Windows Explorer Integration:"; Flags: unchecked
Name: "fileassoc"; Description: "Register CatoRAR in Windows OpenWith / &File Associations (does not force defaults)"; GroupDescription: "Windows Explorer Integration:"; Flags: unchecked
Name: "addtopath"; Description: "Add catorar-cli.exe to user &PATH"; GroupDescription: "Command-Line Tools:"; Flags: unchecked

[Files]
Source: "{#StageDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: startmenu
Name: "{group}\Uninstall {#MyAppName}"; Filename: "{uninstallexe}"; Tasks: startmenu
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Registry]
; Optional per-user Explorer context menu (cleanly removed on uninstall)
Root: HKCU; Subkey: "Software\Classes\*\shell\CatoRAR"; ValueType: string; ValueName: "MUIVerb"; ValueData: "CatoRAR"; Tasks: contextmenu; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\*\shell\CatoRAR"; ValueType: string; ValueName: "Icon"; ValueData: """{app}\{#MyAppExeName}"",0"; Tasks: contextmenu
Root: HKCU; Subkey: "Software\Classes\*\shell\CatoRAR"; ValueType: string; ValueName: "SubCommands"; ValueData: ""; Tasks: contextmenu
Root: HKCU; Subkey: "Software\Classes\*\shell\CatoRAR\shell\01_Open"; ValueType: string; ValueName: "MUIVerb"; ValueData: "Open with CatoRAR"; Tasks: contextmenu
Root: HKCU; Subkey: "Software\Classes\*\shell\CatoRAR\shell\01_Open\command"; ValueType: string; ValueData: """{app}\{#MyAppExeName}"" ""%1"""; Tasks: contextmenu
Root: HKCU; Subkey: "Software\Classes\*\shell\CatoRAR\shell\02_AddArchive"; ValueType: string; ValueName: "MUIVerb"; ValueData: "Add to archive..."; Tasks: contextmenu
Root: HKCU; Subkey: "Software\Classes\*\shell\CatoRAR\shell\02_AddArchive\command"; ValueType: string; ValueData: """{app}\{#MyAppExeName}"" --add ""%1"""; Tasks: contextmenu
Root: HKCU; Subkey: "Software\Classes\*\shell\CatoRAR\shell\03_ExtractHere"; ValueType: string; ValueName: "MUIVerb"; ValueData: "Extract here"; Tasks: contextmenu
Root: HKCU; Subkey: "Software\Classes\*\shell\CatoRAR\shell\03_ExtractHere\command"; ValueType: string; ValueData: """{app}\{#MyAppExeName}"" --extract-here ""%1"""; Tasks: contextmenu
Root: HKCU; Subkey: "Software\Classes\*\shell\CatoRAR\shell\04_ExtractFolder"; ValueType: string; ValueName: "MUIVerb"; ValueData: "Extract to folder"; Tasks: contextmenu
Root: HKCU; Subkey: "Software\Classes\*\shell\CatoRAR\shell\04_ExtractFolder\command"; ValueType: string; ValueData: """{app}\{#MyAppExeName}"" --extract-folder ""%1"""; Tasks: contextmenu

; Optional per-user OpenWith ProgID (preserves existing user defaults)
Root: HKCU; Subkey: "Software\Classes\CatoRAR.Archive"; ValueType: string; ValueData: "CatoRAR Archive"; Tasks: fileassoc; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\CatoRAR.Archive\DefaultIcon"; ValueType: string; ValueData: """{app}\{#MyAppExeName}"",0"; Tasks: fileassoc
Root: HKCU; Subkey: "Software\Classes\CatoRAR.Archive\shell\open\command"; ValueType: string; ValueData: """{app}\{#MyAppExeName}"" ""%1"""; Tasks: fileassoc
Root: HKCU; Subkey: "Software\Classes\.zip\OpenWithProgids"; ValueType: string; ValueName: "CatoRAR.Archive"; ValueData: ""; Tasks: fileassoc; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Classes\.7z\OpenWithProgids"; ValueType: string; ValueName: "CatoRAR.Archive"; ValueData: ""; Tasks: fileassoc; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Classes\.rar\OpenWithProgids"; ValueType: string; ValueName: "CatoRAR.Archive"; ValueData: ""; Tasks: fileassoc; Flags: uninsdeletevalue

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "Launch {#MyAppName}"; Flags: nowait postinstall skipifsilent

[Code]
procedure EnvAddPath(Path: string);
var
  Paths: string;
begin
  if not RegQueryStringValue(HKEY_CURRENT_USER, 'Environment', 'Path', Paths) then
    Paths := '';
  if Pos(';' + Uppercase(Path) + ';', ';' + Uppercase(Paths) + ';') > 0 then
    Exit;
  if (Length(Paths) > 0) and (Paths[Length(Paths)] <> ';') then
    Paths := Paths + ';';
  Paths := Paths + Path;
  RegWriteExpandStringValue(HKEY_CURRENT_USER, 'Environment', 'Path', Paths);
end;

procedure EnvRemovePath(Path: string);
var
  Paths: string;
  P: Integer;
begin
  if not RegQueryStringValue(HKEY_CURRENT_USER, 'Environment', 'Path', Paths) then
    Exit;
  P := Pos(';' + Uppercase(Path) + ';', ';' + Uppercase(Paths) + ';');
  if P = 0 then
    Exit;
  Delete(Paths, P, Length(Path));
  if (P <= Length(Paths)) and (Paths[P] = ';') then
    Delete(Paths, P, 1)
  else if (P > 1) and (P - 1 <= Length(Paths)) and (Paths[P - 1] = ';') then
    Delete(Paths, P - 1, 1);
  RegWriteExpandStringValue(HKEY_CURRENT_USER, 'Environment', 'Path', Paths);
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if (CurStep = ssPostInstall) and WizardIsTaskSelected('addtopath') then
    EnvAddPath(ExpandConstant('{app}'));
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usPostUninstall then
    EnvRemovePath(ExpandConstant('{app}'));
end;
