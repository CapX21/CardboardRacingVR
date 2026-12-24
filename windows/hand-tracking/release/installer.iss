; Instalador de RealityDesk Manos (Inno Setup 6). Lo compila .github/workflows/release-hands.yml:
;   ISCC /DVersion=0.1.0-beta.1 /DNumeric=0.1.0 /DSource=<carpeta creada por package.mjs> installer.iss
; Se instala solo para tu usuario, sin permisos de administrador.
#define Name "RealityDesk Manos"

[Setup]
AppId={{6C0C5B0E-3B0E-4B53-9A55-7D2C1E5B7A41}
AppName={#Name}
AppVersion={#Version}
AppVerName={#Name} {#Version}
AppPublisher=RealityDesk
AppPublisherURL=https://github.com/bycaphub/RealityDesk
AppSupportURL=https://github.com/bycaphub/RealityDesk/issues
VersionInfoVersion={#Numeric}
DefaultDirName={localappdata}\Programs\{#Name}
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
SetupIconFile={#Source}\icon.ico
UninstallDisplayIcon={app}\icon.ico
OutputDir={#Source}\..
OutputBaseFilename=RealityDesk-Manos-{#Version}-setup

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "es"; MessagesFile: "compiler:Languages\Spanish.isl"

[CustomMessages]
en.Running=RealityDesk Manos is open. Close its black window and try again.
es.Running=RealityDesk Manos está abierto. Cierra su ventana negra y vuelve a intentarlo.

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"

[InstallDelete]
Type: filesandordirs; Name: "{app}\app"

[Files]
Source: "{#Source}\*"; DestDir: "{app}"; Flags: recursesubdirs ignoreversion

[Icons]
Name: "{autoprograms}\{#Name}"; Filename: "{app}\{#Name}.cmd"; IconFilename: "{app}\icon.ico"; Flags: runminimized
Name: "{autodesktop}\{#Name}"; Filename: "{app}\{#Name}.cmd"; IconFilename: "{app}\icon.ico"; Flags: runminimized; Tasks: desktopicon

[Run]
Filename: "{app}\{#Name}.cmd"; Description: "{cm:LaunchProgram,{#Name}}"; Flags: postinstall shellexec nowait skipifsilent runminimized

[Code]
{ Un programa en marcha no se puede abrir para escribir }
function Running(): Boolean;
var F: TFileStream; Exe: String;
begin
  Result := False;
  Exe := ExpandConstant('{app}\app\node.exe');
  if not FileExists(Exe) then Exit;
  try
    F := TFileStream.Create(Exe, fmOpenReadWrite);
    F.Free;
  except
    Result := True;
  end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  if Running() then Result := CustomMessage('Running') else Result := '';
end;

function InitializeUninstall(): Boolean;
begin
  Result := not Running();
  if not Result then SuppressibleMsgBox(CustomMessage('Running'), mbError, MB_OK, IDOK);
end;
