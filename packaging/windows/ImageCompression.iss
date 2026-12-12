; Build with ISCC /DStageDir=<absolute path> /DAppVersion=<version> /O<output dir>.
#ifndef StageDir
  #error StageDir must point to a fresh directory produced by stage-ucrt64.sh
#endif
#ifndef AppVersion
  #error AppVersion must be supplied on the command line
#endif

[Setup]
AppId={{0488B906-BA66-45AA-A3FB-9F9587A120F2}
AppName=Image Compression
AppVersion={#AppVersion}
DefaultDirName={localappdata}\Programs\Image Compression
DefaultGroupName=Image Compression
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
MinVersion=10.0.19045
UninstallDisplayIcon={app}\image-compression.exe
OutputBaseFilename=ImageCompression-Setup-{#AppVersion}-x64
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

[Files]
Source: "{#StageDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; GroupDescription: "Additional shortcuts:"; Flags: unchecked

[Icons]
Name: "{group}\Image Compression"; Filename: "{app}\image-compression.exe"; WorkingDir: "{app}"
Name: "{userdesktop}\Image Compression"; Filename: "{app}\image-compression.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\image-compression.exe"; Description: "Launch Image Compression"; WorkingDir: "{app}"; Flags: nowait postinstall skipifsilent
