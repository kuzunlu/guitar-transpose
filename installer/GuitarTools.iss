; Installer for Guitar Tools, made with Inno Setup 6 (https://jrsoftware.org/isinfo.php).
; scripts\make-release.ps1 builds it after the plugin:
;   ISCC /DAppVersion=0.1.0 installer\GuitarTools.iss
; It installs the VST3 into the standard VST3 folder, and the standalone app into
; Program Files with a Start menu shortcut. Copied from Guitar Lab's installer.

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif

#ifndef BuildDir
  #define BuildDir "..\build\Release\plugin\TransposePlugin_artefacts\Release"
#endif

[Setup]
; Never change AppId: Windows uses it to recognise updates of the same program.
AppId={{05D74C23-4718-40F9-9CEF-B69F99EB7989}
AppName=Guitar Tools
AppVersion={#AppVersion}
AppPublisher=Kursat
DefaultDirName={autopf}\Guitar Tools
DisableDirPage=yes
DefaultGroupName=Guitar Tools
DisableProgramGroupPage=yes
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\build\installer
OutputBaseFilename=Guitar-Tools-Setup-{#AppVersion}
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes
UninstallDisplayName=Guitar Tools
UninstallDisplayIcon={app}\Guitar Tools.exe

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut for the standalone app"; Flags: unchecked

[Files]
Source: "{#BuildDir}\VST3\Guitar Tools.vst3\*"; DestDir: "{commoncf64}\VST3\Guitar Tools.vst3"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#BuildDir}\Standalone\Guitar Tools.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\THIRD_PARTY_NOTICES.txt"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\Guitar Tools"; Filename: "{app}\Guitar Tools.exe"
Name: "{autodesktop}\Guitar Tools"; Filename: "{app}\Guitar Tools.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\Guitar Tools.exe"; Description: "Start the Guitar Tools standalone app"; Flags: postinstall nowait skipifsilent unchecked

[UninstallDelete]
Type: filesandordirs; Name: "{commoncf64}\VST3\Guitar Tools.vst3"
