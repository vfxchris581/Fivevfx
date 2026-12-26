; FIVE CLICK MIX - Windows installer (Inno Setup 6)
#ifndef AppVersion
  #define AppVersion "0.1.0"
#endif
#ifndef BuildDir
  #define BuildDir "..\..\build"
#endif
[Setup]
AppId={{B1B8F6A2-7C0E-4B53-9E0D-5F1C1C5A0F1E}
AppName=FIVE CLICK MIX
AppVersion={#AppVersion}
AppPublisher=VFX Audio
AppPublisherURL=https://github.com/vfxchris581/Fivevfx
DefaultDirName={autopf}\VFX Audio\FIVE CLICK MIX
DisableProgramGroupPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
MinVersion=10.0
OutputBaseFilename=FIVE-CLICK-MIX-{#AppVersion}-Windows-Setup
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ChangesAssociations=yes
UninstallDisplayIcon={app}\FIVE CLICK MIX.exe
[Types]
Name: "full"; Description: "Application and VST3 plug-in"
Name: "custom"; Description: "Custom"; Flags: iscustom
[Components]
Name: "app"; Description: "FIVE CLICK MIX application"; Types: full custom
Name: "vst3"; Description: "VST3 plug-ins (FIVE CLICK MIX, Strip and Send)"; Types: full custom
[Tasks]
Name: "desktop"; Description: "Create a desktop shortcut"; Components: app; Flags: unchecked
[Files]
Source: "{#BuildDir}\FiveClickMix_artefacts\Release\FIVE CLICK MIX.exe"; DestDir: "{app}"; Components: app; Flags: ignoreversion
Source: "{#BuildDir}\FiveClickMixStrip_artefacts\Release\VST3\FIVE CLICK MIX Strip.vst3\*"; DestDir: "{commoncf64}\VST3\FIVE CLICK MIX Strip.vst3"; Components: vst3; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#BuildDir}\FiveClickMixPlugin_artefacts\Release\VST3\FIVE CLICK MIX.vst3\*"; DestDir: "{commoncf64}\VST3\FIVE CLICK MIX.vst3"; Components: vst3; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#BuildDir}\FiveClickMixSend_artefacts\Release\VST3\FIVE CLICK MIX Send.vst3\*"; DestDir: "{commoncf64}\VST3\FIVE CLICK MIX Send.vst3"; Components: vst3; Flags: ignoreversion recursesubdirs createallsubdirs
[Icons]
Name: "{autoprograms}\FIVE CLICK MIX"; Filename: "{app}\FIVE CLICK MIX.exe"; Components: app
Name: "{autodesktop}\FIVE CLICK MIX"; Filename: "{app}\FIVE CLICK MIX.exe"; Tasks: desktop
[Registry]
Root: HKLM; Subkey: "Software\Classes\.fcmix"; ValueType: string; ValueData: "FiveClickMix.Session"; Flags: uninsdeletevalue; Components: app
Root: HKLM; Subkey: "Software\Classes\FiveClickMix.Session\shell\open\command"; ValueType: string; ValueData: """{app}\FIVE CLICK MIX.exe"" ""%1"""; Flags: uninsdeletekey; Components: app
[Run]
Filename: "{app}\FIVE CLICK MIX.exe"; Description: "Start FIVE CLICK MIX"; Flags: nowait postinstall skipifsilent; Components: app
