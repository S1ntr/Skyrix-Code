; Inno Setup script for Skyrix Code on Windows (tools\package.ps1 runs it).
; Installs for the current user (no administrator rights), unsigned by choice.
; /SILENT (the in-app updater): closes the running app, installs, starts it again.

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef SourceDir
  #define SourceDir "..\..\build\release\deploy"
#endif
#ifndef OutputDir
  #define OutputDir "..\..\build\installer"
#endif

[Setup]
AppId={{8E4C2F6B-3A1D-4C59-9B7E-5D2F1A6C8E30}
AppName=Skyrix Code
AppVersion={#AppVersion}
AppVerName=Skyrix Code {#AppVersion}
AppPublisher=Skyrix
AppPublisherURL=https://github.com/S1ntr/Skyrix-Code
DefaultDirName={localappdata}\Programs\Skyrix Code
DefaultGroupName=Skyrix Code
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
OutputDir={#OutputDir}
OutputBaseFilename=SkyrixCode-{#AppVersion}-setup
SetupIconFile=..\..\assets\icon\icon.ico
UninstallDisplayIcon={app}\SkyrixCode.exe
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
CloseApplications=yes
RestartApplications=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "czech"; MessagesFile: "compiler:Languages\Czech.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\Skyrix Code"; Filename: "{app}\SkyrixCode.exe"
Name: "{autodesktop}\Skyrix Code"; Filename: "{app}\SkyrixCode.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\SkyrixCode.exe"; Description: "{cm:LaunchProgram,Skyrix Code}"; Flags: nowait postinstall skipifsilent
; After an update from inside the app (silent): back where the user was.
Filename: "{app}\SkyrixCode.exe"; Flags: nowait; Check: WizardSilent
