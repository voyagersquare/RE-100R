; RE-100R - Windows installer (Inno Setup 6)
;
; Built by GitHub Actions; locally:
;   iscc /DAppVersion=0.4.0 /DSourceDir=..\dist installer\RE-100R.iss
; SourceDir must contain RE-100R.exe, re100r-cli.exe, the RE-100R.vst3 bundle folder, README.md and
; THIRD_PARTY_NOTICES.md. Components: the application and the VST3 plugin (both by default).

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef SourceDir
  #define SourceDir "..\dist"
#endif
#ifndef OutputDir
  #define OutputDir "..\installer-out"
#endif

#define AppName      "RE-100R"
#define AppPublisher "VoyagerSquare"
#define AppExe       "RE-100R.exe"
#define AppURL       "https://github.com/voyagersquare/RE-100R"
#define ProgId       "RE100R.Project"

[Setup]
; never change AppId: Windows uses it to find the installed version for upgrades and uninstall
AppId={{6F1C3D52-8E4A-4B7B-9C21-5A0D3E7F1B64}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppPublisher}
AppPublisherURL={#AppURL}
AppSupportURL={#AppURL}/issues
AppUpdatesURL={#AppURL}/releases
VersionInfoVersion={#AppVersion}
VersionInfoProductName={#AppName}
VersionInfoDescription={#AppName} Setup
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
UninstallDisplayName={#AppName}
UninstallDisplayIcon={app}\{#AppExe}
SetupIconFile=..\Resources\icon.ico
WizardStyle=modern
OutputDir={#OutputDir}
OutputBaseFilename=RE-100R-Setup-{#AppVersion}-x64
Compression=lzma2/ultra64
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; Windows 10 1809 or newer (includes every Windows 11)
MinVersion=10.0.17763
; all users (Program Files) by default; the user may pick "only for me" without admin rights
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=commandline dialog
ChangesAssociations=yes
CloseApplications=yes
RestartApplications=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Types]
Name: "full";   Description: "Application and VST3 plugin"
Name: "app";    Description: "Application only"
Name: "plugin"; Description: "VST3 plugin only"
Name: "custom"; Description: "Custom"; Flags: iscustom

[Components]
Name: "app";  Description: "RE-100R application (standalone)"; Types: full app custom
Name: "vst3"; Description: "RE-100R VST3 plugin (Ableton Live, FL Studio, Cubase, Studio One, Reaper, Bitwig ...)"; Types: full plugin custom

[Tasks]
Name: "desktopicon";  Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Components: app
Name: "assocproject"; Description: "Open RE-100R projects (.re100r) with RE-100R"; GroupDescription: "File associations:"; Components: app
Name: "openwithaudio"; Description: "Add RE-100R to ""Open with"" for audio files (WAV, AIFF, FLAC, MP3, OGG)"; GroupDescription: "File associations:"; Components: app

[Files]
Source: "{#SourceDir}\{#AppExe}";                 DestDir: "{app}"; Flags: ignoreversion; Components: app
Source: "{#SourceDir}\re100r-cli.exe";            DestDir: "{app}"; Flags: ignoreversion; Components: app
; VST3: the standard folder, C:\Program Files\Common Files\VST3 (all users) or
; %LOCALAPPDATA%\Programs\Common\VST3 (install for me only) - every DAW scans these
Source: "{#SourceDir}\RE-100R.vst3\*";            DestDir: "{autocf}\VST3\RE-100R.vst3"; Flags: ignoreversion recursesubdirs createallsubdirs; Components: vst3
Source: "{#SourceDir}\README.md";                 DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\THIRD_PARTY_NOTICES.md";    DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\{#AppName}";                Filename: "{app}\{#AppExe}"; Components: app
Name: "{autodesktop}\{#AppName}";                 Filename: "{app}\{#AppExe}"; Tasks: desktopicon

[Registry]
; .re100r project files
Root: HKA; Subkey: "Software\Classes\.re100r"; ValueType: string; ValueName: ""; ValueData: "{#ProgId}"; Flags: uninsdeletevalue; Tasks: assocproject
Root: HKA; Subkey: "Software\Classes\.re100r\OpenWithProgids"; ValueType: string; ValueName: "{#ProgId}"; ValueData: ""; Flags: uninsdeletevalue; Tasks: assocproject
Root: HKA; Subkey: "Software\Classes\{#ProgId}"; ValueType: string; ValueName: ""; ValueData: "RE-100R project"; Flags: uninsdeletekey; Tasks: assocproject
Root: HKA; Subkey: "Software\Classes\{#ProgId}\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\{#AppExe},0"; Tasks: assocproject
Root: HKA; Subkey: "Software\Classes\{#ProgId}\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#AppExe}"" ""%1"""; Tasks: assocproject

; "Open with" entry for audio files (does not take over the default player)
Root: HKA; Subkey: "Software\Classes\Applications\{#AppExe}"; ValueType: string; ValueName: "FriendlyAppName"; ValueData: "{#AppName}"; Flags: uninsdeletekey; Tasks: openwithaudio
Root: HKA; Subkey: "Software\Classes\Applications\{#AppExe}\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\{#AppExe},0"; Tasks: openwithaudio
Root: HKA; Subkey: "Software\Classes\Applications\{#AppExe}\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#AppExe}"" ""%1"""; Tasks: openwithaudio
Root: HKA; Subkey: "Software\Classes\Applications\{#AppExe}\SupportedTypes"; ValueType: string; ValueName: ".wav";  ValueData: ""; Tasks: openwithaudio
Root: HKA; Subkey: "Software\Classes\Applications\{#AppExe}\SupportedTypes"; ValueType: string; ValueName: ".aif";  ValueData: ""; Tasks: openwithaudio
Root: HKA; Subkey: "Software\Classes\Applications\{#AppExe}\SupportedTypes"; ValueType: string; ValueName: ".aiff"; ValueData: ""; Tasks: openwithaudio
Root: HKA; Subkey: "Software\Classes\Applications\{#AppExe}\SupportedTypes"; ValueType: string; ValueName: ".flac"; ValueData: ""; Tasks: openwithaudio
Root: HKA; Subkey: "Software\Classes\Applications\{#AppExe}\SupportedTypes"; ValueType: string; ValueName: ".mp3";  ValueData: ""; Tasks: openwithaudio
Root: HKA; Subkey: "Software\Classes\Applications\{#AppExe}\SupportedTypes"; ValueType: string; ValueName: ".ogg";  ValueData: ""; Tasks: openwithaudio
Root: HKA; Subkey: "Software\Classes\Applications\{#AppExe}\SupportedTypes"; ValueType: string; ValueName: ".re100r"; ValueData: ""; Tasks: openwithaudio
Root: HKA; Subkey: "Software\Classes\.wav\OpenWithList\{#AppExe}";  ValueType: none; Flags: uninsdeletekey; Tasks: openwithaudio
Root: HKA; Subkey: "Software\Classes\.aif\OpenWithList\{#AppExe}";  ValueType: none; Flags: uninsdeletekey; Tasks: openwithaudio
Root: HKA; Subkey: "Software\Classes\.aiff\OpenWithList\{#AppExe}"; ValueType: none; Flags: uninsdeletekey; Tasks: openwithaudio
Root: HKA; Subkey: "Software\Classes\.flac\OpenWithList\{#AppExe}"; ValueType: none; Flags: uninsdeletekey; Tasks: openwithaudio
Root: HKA; Subkey: "Software\Classes\.mp3\OpenWithList\{#AppExe}";  ValueType: none; Flags: uninsdeletekey; Tasks: openwithaudio
Root: HKA; Subkey: "Software\Classes\.ogg\OpenWithList\{#AppExe}";  ValueType: none; Flags: uninsdeletekey; Tasks: openwithaudio

; App Paths: lets Win+R / "start RE-100R" find the program
Root: HKA; Subkey: "Software\Microsoft\Windows\CurrentVersion\App Paths\{#AppExe}"; ValueType: string; ValueName: ""; ValueData: "{app}\{#AppExe}"; Flags: uninsdeletekey; Components: app
Root: HKA; Subkey: "Software\Microsoft\Windows\CurrentVersion\App Paths\{#AppExe}"; ValueType: string; ValueName: "Path"; ValueData: "{app}"; Components: app

[Run]
Filename: "{app}\{#AppExe}"; Description: "{cm:LaunchProgram,{#AppName}}"; Flags: nowait postinstall skipifsilent; Components: app

[InstallDelete]
; files of the earlier "RE-100R Warp" builds, in case someone unpacked a zip into the install folder
Type: files; Name: "{app}\RE-100R Warp.exe"
