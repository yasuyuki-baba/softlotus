[Setup]
SourceDir={#Payload}
AppId=io.github.yasuyuki-baba.SoftLotus
AppName=Soft Lotus Reverb
AppVersion={#BuildVersion}
VersionInfoVersion={#BuildVersion}.0
AppPublisher=babab
DefaultDirName={autopf}\Soft Lotus Reverb
DisableDirPage=yes
DisableProgramGroupPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
OutputBaseFilename=SoftLotus-Setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

[Types]
Name: "full"; Description: "All plug-in formats"
Name: "custom"; Description: "Custom"; Flags: iscustom

[Components]
Name: "vst3"; Description: "VST® 3"; Types: full
Name: "clap"; Description: "CLAP"; Types: full

[Files]
Source: "SoftLotus.vst3\*"; DestDir: "{commoncf64}\VST3\SoftLotus.vst3"; Components: vst3; Flags: ignoreversion recursesubdirs
Source: "SoftLotus.clap"; DestDir: "{commoncf64}\CLAP"; Components: clap; Flags: ignoreversion
Source: "SoftLotus.clap.resources\*"; DestDir: "{commoncf64}\CLAP\SoftLotus.clap.resources"; Components: clap; Flags: ignoreversion recursesubdirs
Source: "licenses\*"; DestDir: "{app}\licenses"; Flags: ignoreversion
Source: "INSTALL.md"; DestDir: "{app}"; Flags: ignoreversion
