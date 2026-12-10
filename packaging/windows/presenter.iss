#ifndef MyAppVersion
  #define MyAppVersion "1.0.0"
#endif

[Setup]
AppId={{8E9F4A12-3C7B-4D6E-9A21-5F8B2C4D6E01}
AppName=Presenter
AppVersion={#MyAppVersion}
DefaultDirName={autopf}\Presenter
DefaultGroupName=Presenter
DisableDirPage=no
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
OutputDir=..\..\dist
OutputBaseFilename=Presenter-Setup
Compression=lzma2/normal
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
UninstallDisplayName=Presenter
UninstallDisplayIcon={app}\presenter.exe

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "..\..\dist\Presenter-Windows-x64\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\Presenter"; Filename: "{app}\presenter.exe"
Name: "{autodesktop}\Presenter"; Filename: "{app}\presenter.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\presenter.exe"; Description: "{cm:LaunchProgram,Presenter}"; Flags: nowait postinstall skipifsilent
