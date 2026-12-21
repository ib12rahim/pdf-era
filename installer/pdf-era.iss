; PDF ERA installer (Inno Setup 6). Built by GitHub Actions:
;   iscc /DMyAppVersion=0.1.0 /DSourceDir=<dist\PDF-ERA> installer\pdf-era.iss
#ifndef MyAppVersion
  #define MyAppVersion "0.1.0"
#endif
#ifndef SourceDir
  #define SourceDir "..\dist\PDF-ERA"
#endif
#define MyAppName "PDF ERA"
#define MyAppExe "PDF-ERA.exe"

[Setup]
AppId={{6F5B7A3E-2C1D-4E8B-9A57-0E7C3B2D9A11}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppVerName={#MyAppName} {#MyAppVersion}
AppPublisher=PDF ERA
AppPublisherURL=https://github.com/ib12rahim/pdf-era
DefaultDirName={autopf}\PDF ERA
DefaultGroupName=PDF ERA
DisableProgramGroupPage=yes
; Installs per user without admin rights; an administrator can choose "all users".
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputBaseFilename=PDF-ERA-Setup-{#MyAppVersion}
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
SetupIconFile=..\resources\pdf-era.ico
WizardImageFile=wizard-large.bmp
WizardSmallImageFile=wizard-small.bmp
UninstallDisplayIcon={app}\{#MyAppExe}
LicenseFile={#SourceDir}\LICENSE
ChangesAssociations=yes
CloseApplications=yes

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"
Name: "openwith"; Description: "Add PDF ERA to ""Open with"" for PDF files"; GroupDescription: "File types:"

[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\PDF ERA"; Filename: "{app}\{#MyAppExe}"
Name: "{group}\Uninstall PDF ERA"; Filename: "{uninstallexe}"
Name: "{autodesktop}\PDF ERA"; Filename: "{app}\{#MyAppExe}"; Tasks: desktopicon

[Registry]
; "Open with" entry only - Foxit or Adobe stays the default PDF program unless the user changes it.
Root: HKA; Subkey: "Software\Classes\PDFERA.Document"; ValueType: string; ValueName: ""; ValueData: "PDF Document (PDF ERA)"; Flags: uninsdeletekey; Tasks: openwith
Root: HKA; Subkey: "Software\Classes\PDFERA.Document\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\{#MyAppExe},0"; Tasks: openwith
Root: HKA; Subkey: "Software\Classes\PDFERA.Document\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#MyAppExe}"" ""%1"""; Tasks: openwith
Root: HKA; Subkey: "Software\Classes\.pdf\OpenWithProgids"; ValueType: none; ValueName: "PDFERA.Document"; Flags: uninsdeletevalue; Tasks: openwith
Root: HKA; Subkey: "Software\Classes\PDFERA.Document\Application"; ValueType: string; ValueName: "ApplicationName"; ValueData: "{#MyAppName}"; Tasks: openwith
; Windows 11 hides an Applications entry that has no open command.
Root: HKA; Subkey: "Software\Classes\Applications\{#MyAppExe}"; ValueType: string; ValueName: "FriendlyAppName"; ValueData: "{#MyAppName}"; Flags: uninsdeletekey; Tasks: openwith
Root: HKA; Subkey: "Software\Classes\Applications\{#MyAppExe}\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\{#MyAppExe},0"; Tasks: openwith
Root: HKA; Subkey: "Software\Classes\Applications\{#MyAppExe}\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#MyAppExe}"" ""%1"""; Tasks: openwith
Root: HKA; Subkey: "Software\Classes\Applications\{#MyAppExe}\SupportedTypes"; ValueType: string; ValueName: ".pdf"; ValueData: ""; Tasks: openwith
; Listed in Settings > Apps > Default apps.
Root: HKA; Subkey: "Software\PDF ERA\Capabilities"; ValueType: string; ValueName: "ApplicationName"; ValueData: "{#MyAppName}"; Flags: uninsdeletekey; Tasks: openwith
Root: HKA; Subkey: "Software\PDF ERA\Capabilities"; ValueType: string; ValueName: "ApplicationDescription"; ValueData: "PDF reader, search and OCR for engineering documents"; Tasks: openwith
Root: HKA; Subkey: "Software\PDF ERA\Capabilities\FileAssociations"; ValueType: string; ValueName: ".pdf"; ValueData: "PDFERA.Document"; Tasks: openwith
Root: HKA; Subkey: "Software\RegisteredApplications"; ValueType: string; ValueName: "{#MyAppName}"; ValueData: "Software\PDF ERA\Capabilities"; Flags: uninsdeletevalue; Tasks: openwith
Root: HKA; Subkey: "Software\Microsoft\Windows\CurrentVersion\App Paths\{#MyAppExe}"; ValueType: string; ValueName: ""; ValueData: "{app}\{#MyAppExe}"; Flags: uninsdeletekey

[Run]
Filename: "{app}\{#MyAppExe}"; Description: "{cm:LaunchProgram,PDF ERA}"; Flags: nowait postinstall skipifsilent
