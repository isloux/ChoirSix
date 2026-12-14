; Inno Setup 6 script for ChoirSix (Windows x64).
; Built by scripts/build-installer.ps1, which passes:
;   /DAppVersion=1.0.0  /DReleaseLabel=rc1  /DArtefacts=<build>\ChoirSix_artefacts\Release  /DOutputDir=<dir>
;
; Installs:
;   VST3        -> C:\Program Files\Common Files\VST3\ChoirSix.vst3   (where hosts, incl. Ableton Live, look)
;   Standalone  -> C:\Program Files\Subterra Software\ChoirSix\ChoirSix.exe (optional)
; User presets (%APPDATA%\Subterra Software\ChoirSix\Presets) are never touched, also not on uninstall.

#ifndef AppVersion
  #error AppVersion must be defined (/DAppVersion=x.y.z)
#endif
#ifndef Artefacts
  #error Artefacts must be defined (/DArtefacts=...\ChoirSix_artefacts\Release)
#endif
#ifndef OutputDir
  #define OutputDir "."
#endif
#ifndef ReleaseLabel
  #define ReleaseLabel ""
#endif

#define AppName "ChoirSix"
#define Publisher "Subterra Software"
#if ReleaseLabel == ""
  #define VersionText AppVersion
#else
  #define VersionText AppVersion + "-" + ReleaseLabel
#endif

[Setup]
; Never change AppId once released: Windows uses it to find the installed copy for upgrades/uninstall.
AppId={{6290444B-AAB8-4342-A7DD-EB3B5599A1C6}
AppName={#AppName}
AppVersion={#VersionText}
AppVerName={#AppName} {#VersionText}
AppPublisher={#Publisher}
VersionInfoVersion={#AppVersion}
DefaultDirName={autopf}\{#Publisher}\ChoirSix
DefaultGroupName={#Publisher}
DisableProgramGroupPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
MinVersion=10.0
OutputDir={#OutputDir}
OutputBaseFilename=ChoirSix-{#VersionText}-Windows-x64
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
UninstallDisplayName={#AppName}
CloseApplications=yes
; LicenseFile=..\..\LICENSE.rtf   ; add the end-user licence before a public release (see RELEASE.md)

[Types]
Name: "full"; Description: "VST3 plug-in and standalone application"
Name: "plugin"; Description: "VST3 plug-in only"
Name: "custom"; Description: "Custom"; Flags: iscustom

[Components]
Name: "vst3"; Description: "VST3 plug-in"; Types: full plugin custom; Flags: fixed
Name: "standalone"; Description: "Standalone application"; Types: full

[Files]
Source: "{#Artefacts}\VST3\ChoirSix.vst3\*"; DestDir: "{commoncf64}\VST3\ChoirSix.vst3"; \
    Components: vst3; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Artefacts}\Standalone\ChoirSix.exe"; DestDir: "{app}"; Components: standalone; Flags: ignoreversion

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\ChoirSix.exe"; Components: standalone

[UninstallDelete]
Type: filesandordirs; Name: "{commoncf64}\VST3\ChoirSix.vst3"

[Code]
// Hosts keep the plug-in DLL loaded, so it can't be replaced while they run.
function IsRunning(const ExeName: String): Boolean;
var
  ResultCode: Integer;
begin
  Result := Exec(ExpandConstant('{cmd}'), '/C tasklist /FI "IMAGENAME eq ' + ExeName + '" | find /I "' + ExeName + '"',
                 '', SW_HIDE, ewWaitUntilTerminated, ResultCode) and (ResultCode = 0);
end;

function InitializeSetup(): Boolean;
begin
  Result := True;
  while IsRunning('Ableton Live 12 Suite.exe') or IsRunning('Ableton Live 12 Standard.exe') or
        IsRunning('Ableton Live 12 Intro.exe') or IsRunning('Ableton Live 12 Lite.exe') or
        IsRunning('reaper.exe') or IsRunning('Cubase14.exe') or IsRunning('Bitwig Studio.exe') do
  begin
    if MsgBox('Please close your music software (Ableton Live, Reaper, Cubase, Bitwig) before installing.',
              mbError, MB_RETRYCANCEL) = IDCANCEL then
    begin
      Result := False;
      Exit;
    end;
  end;
end;
