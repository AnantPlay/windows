; AnantPlay for Windows' installer (Inno Setup): the folder anantplay/build.sh stages (Win.apk's runtime, AnantPlay.exe,
; AnantPlay.apk), for the current user, no administrator needed. AnantPlay's data (%LOCALAPPDATA%\AnantPlay)
; stays when it is uninstalled.
#ifndef SourceDir
  #error Pass /DSourceDir=<the folder anantplay/build.sh staged>
#endif
#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif

[Setup]
AppId={{3F8A2D61-9C4E-4B7A-8E15-6D0B2A7C4F93}
AppName=AnantPlay
AppVersion={#AppVersion}
AppVerName=AnantPlay {#AppVersion}
AppPublisher=AnantPlay
AppPublisherURL=https://github.com/AnantPlay/windows
VersionInfoVersion={#AppVersion}
DefaultDirName={localappdata}\Programs\AnantPlay
DisableProgramGroupPage=yes
DisableDirPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
OutputBaseFilename=AnantPlay-Windows-Setup
SetupIconFile=icon.ico
UninstallDisplayIcon={app}\AnantPlay.exe
UninstallDisplayName=AnantPlay
WizardStyle=modern
Compression=lzma2/max
SolidCompression=yes
CloseApplications=yes

[Tasks]
Name: desktopicon; Description: "Put AnantPlay on the desktop"

[InstallDelete]
Type: filesandordirs; Name: "{app}\jre"
Type: files; Name: "{app}\bin\tools\framework-res.apk"
; the update check is AnantPlay.exe itself now (an older install's PowerShell one)
Type: files; Name: "{app}\update.ps1"

[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: recursesubdirs ignoreversion createallsubdirs

; The id is the runtime's for AnantPlay.apk ("WinApk.App." and the APK's name, native_notifications.cpp): the window
; joins the shortcut's taskbar button and notifications carry its name and icon.
[Icons]
Name: "{userprograms}\AnantPlay"; Filename: "{app}\AnantPlay.exe"; AppUserModelID: "WinApk.App.AnantPlay"
Name: "{userdesktop}\AnantPlay"; Filename: "{app}\AnantPlay.exe"; AppUserModelID: "WinApk.App.AnantPlay"; Tasks: desktopicon

[Run]
Filename: "{app}\bin\winapk-runtime.exe"; Parameters: "--cds-prepare"; StatusMsg: "Preparing AnantPlay for faster starts..."; Flags: runhidden
Filename: "{app}\AnantPlay.exe"; Description: "Open AnantPlay"; Flags: nowait postinstall skipifsilent
