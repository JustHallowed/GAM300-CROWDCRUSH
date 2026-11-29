; ============================================================
;  CrowdCrush.iss - Windows installer for the packaged game (Inno Setup 7 or 6)
;
;  1. Package the game first: PackageProject.bat Release (or Development).
;  2. Build the installer:    Installer\BuildInstaller.bat Release
;     or open this file in the Inno Setup Compiler and press F9
;     (it then uses the defaults below: Release, today's date as version).
;
;  Defines that can be given on the ISCC command line (/DName=Value):
;    Config      Release or Development   (which Packaged\<Config> to take)
;    BuildDir    the packaged Windows folder, if not Packaged\<Config>\Windows
;    AppVersion  the version shown in Add/Remove Programs
;
;  Installs per user into %LOCALAPPDATA%\Programs\CrowdCrush, no admin needed.
;  On purpose: a Development .exe writes its Saved folder (logs, settings, the
;  OSM map's working copy) next to itself, which Program Files doesn't allow.
; ============================================================

#define AppName      "CrowdCrush"
#define AppExe       "Gam300.exe"
#define AppPublisher "GAM300 CrowdCrush team"

#ifndef Config
  #define Config "Release"
#endif

#ifndef BuildDir
  #define BuildDir AddBackslash(SourcePath) + "..\Packaged\" + Config + "\Windows"
#endif

#ifndef AppVersion
  #define AppVersion GetDateTimeString('yyyy.mm.dd', '', '')
#endif

#if !FileExists(BuildDir + "\" + AppExe)
  #error No packaged game found at the BuildDir. Run PackageProject.bat first (or pass /DBuildDir=...).
#endif

; The Visual C++ runtime installer, staged by -prereqs (Release only). UE 5.8 stages
; Microsoft's vc_redist.x64.exe here (older engines staged UEPrereqSetup_x64.exe).
#define PrereqRel "Engine\Extras\Redist\en-us\vc_redist.x64.exe"

[Setup]
; AppId identifies the app for upgrades and uninstall: never change it.
AppId={{88D0AA59-BBB0-4A99-8810-50CAF0F95E14}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppPublisher}
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
UninstallDisplayIcon={app}\{#AppExe}
UninstallDisplayName={#AppName}
OutputDir=..\Packaged\Installer
#if Config == "Release"
OutputBaseFilename={#AppName}-Setup-{#AppVersion}
#else
OutputBaseFilename={#AppName}-Setup-{#AppVersion}-{#Config}
#endif
; The .pak files are already compressed; LZMA2 still shrinks the loose files (OSM database, models).
Compression=lzma2/max
SolidCompression=yes
; Inno Setup 7 dropped LZMAUseSeparateProcess (warns if given)
#if Ver < EncodeVer(7, 0, 0)
LZMAUseSeparateProcess=yes
#endif
LZMANumBlockThreads=4
; If ISCC says the setup is too big for one file, uncomment these (it then writes .bin files beside the .exe):
;DiskSpanning=yes
;DiskSliceSize=max
WizardStyle=modern
CloseApplications=yes
RestartApplications=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"

[Files]
; The whole packaged folder, except debug files, UAT's manifests and the prerequisites (run from {tmp} below)
Source: "{#BuildDir}\*"; DestDir: "{app}"; \
  Excludes: "*.pdb,Manifest_*.txt,\Engine\Extras\Redist\*,\Gam300\Saved\*"; \
  Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#BuildDir}\{#PrereqRel}"; DestDir: "{tmp}"; \
  Flags: deleteafterinstall skipifsourcedoesntexist

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\{#AppExe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExe}"; Tasks: desktopicon

[Run]
; Only when the Visual C++ runtime is missing or old; it asks for admin rights (UAC) itself.
Filename: "{tmp}\vc_redist.x64.exe"; Parameters: "/install /passive /norestart"; \
  StatusMsg: "Installing the Microsoft Visual C++ runtime..."; \
  Verb: "runas"; Flags: shellexec waituntilterminated skipifdoesntexist; Check: NeedsVCRuntime
Filename: "{app}\{#AppExe}"; Description: "{cm:LaunchProgram,{#AppName}}"; \
  Flags: nowait postinstall skipifsilent

[UninstallDelete]
; What the game wrote next to itself (logs, settings, a Development build's Saved folder).
; The user's projects, layouts, replays and reports in %LOCALAPPDATA%\CrowdCrush and Documents are kept.
Type: filesandordirs; Name: "{app}\Gam300\Saved"

[Code]
// Minimum Visual C++ 2015-2022 runtime minor version (14.<n>); UE 5.8 is built with VS 2022 17.x.
const
  MinVCMinor = 40;

function VCRuntimeOk(RootKey: Integer): Boolean;
var
  Installed, Major, Minor: Cardinal;
  Key: String;
begin
  Key := 'SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64';
  Result := RegQueryDWordValue(RootKey, Key, 'Installed', Installed) and (Installed = 1)
    and RegQueryDWordValue(RootKey, Key, 'Major', Major)
    and RegQueryDWordValue(RootKey, Key, 'Minor', Minor)
    and ((Major > 14) or ((Major = 14) and (Minor >= MinVCMinor)));
end;

function NeedsVCRuntime: Boolean;
begin
  // The x64 redistributable registers under either registry view depending on its version
  Result := not (VCRuntimeOk(HKLM64) or VCRuntimeOk(HKLM32));
end;
