; Instalador propio de NeoFX Overlay, aparte del de NeoFX. Se genera con: empaquetar.ps1 -Overlay
; Con /DPRUEBA=<carpeta> sale una variante que instala ahi, sin administrador y sin mirar el OBS real.
#define Version "0.9.0"

[Setup]
#ifdef PRUEBA
AppId={{5B9E3D72-4C1A-4F8E-9D26-A0B7C3E815F9}
AppName=NeoFX Overlay (prueba)
DefaultDirName={#PRUEBA}\programa
PrivilegesRequired=lowest
OutputBaseFilename=NeoFX-Overlay-prueba
#define Plugins PRUEBA + "\plugins"
#define Mutex "NeoFXOverlayPrueba"
#else
AppId={{C47A1E90-8D35-4B62-AF03-6E9218D5B4C7}
AppName=NeoFX Overlay
DefaultDirName={autopf}\NeoFX Overlay
PrivilegesRequired=admin
OutputBaseFilename=NeoFX-Overlay-{#Version}-instalador
#define Plugins "{commonappdata}\obs-studio\plugins"
#define Mutex "OBSStudioCore,OBSStudioPortable"
#endif
AppVersion={#Version}
AppPublisher=Pira Gaming
VersionInfoVersion={#Version}
OutputDir=..\dist
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
DisableDirPage=yes
DisableProgramGroupPage=yes
; OBS puede estar emitiendo: nunca se cierra solo, se pide cerrarlo (ver [Code]).
CloseApplications=no
SetupIconFile=..\logo\iconos\neofx.ico
UninstallDisplayIcon={app}\neofx.ico
WizardStyle=modern
WizardSmallImageFile=..\logo\iconos\neofx-256.png
Compression=lzma2/max
SolidCompression=yes

[Languages]
Name: "es"; MessagesFile: "compiler:Languages\Spanish.isl"
Name: "en"; MessagesFile: "compiler:Default.isl"

[CustomMessages]
es.CierraObs=OBS Studio está abierto. Ciérralo cuando puedas (si estás en directo, termina antes) y pulsa Reintentar.
en.CierraObs=OBS Studio is running. Close it when you can (finish your stream first) and click Retry.
es.SinObs=No se ha encontrado OBS Studio en este equipo. NeoFX Overlay lo necesita para funcionar.%n%n¿Quieres instalarlo de todos modos?
en.SinObs=OBS Studio was not found on this computer. NeoFX Overlay needs it to work.%n%nInstall anyway?
es.ObsAntiguo=Tienes OBS Studio %1 y NeoFX Overlay necesita la versión 33. Con la tuya, el plugin no aparecerá.%n%nLo mejor es actualizar OBS primero. ¿Quieres instalarlo de todos modos?
en.ObsAntiguo=You have OBS Studio %1 and NeoFX Overlay needs version 33. The plugin will not show up in yours.%n%nUpdating OBS first is recommended. Install anyway?

[Files]
Source: "..\.herramientas\salida\neofx-overlay\*"; DestDir: "{#Plugins}\neofx-overlay"; Flags: recursesubdirs ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "..\logo\iconos\neofx.ico"; DestDir: "{app}"; Flags: ignoreversion


[Code]
{ False si la persona cancela, o si es una instalacion silenciosa con OBS abierto. }
function EsperarCierreDeObs: Boolean;
begin
  Result := True;
  while Result and CheckForMutexes('{#Mutex}') do
    Result := SuppressibleMsgBox(CustomMessage('CierraObs'), mbError, MB_RETRYCANCEL, IDCANCEL) = IDRETRY;
end;

{ /ESPERAOBS lo pasa la actualizacion desde OBS, que se esta cerrando: se le da un minuto. }
procedure DarTiempoACerrar;
var
  I: Integer;
begin
  if Pos('/ESPERAOBS', Uppercase(GetCmdTail)) > 0 then
    for I := 1 to 120 do
    begin
      if not CheckForMutexes('{#Mutex}') then
        Break;
      Sleep(500);
    end;
end;

function InitializeSetup: Boolean;
var
  Carpeta, Version: String;
begin
  DarTiempoACerrar;
  Result := EsperarCierreDeObs;
  if not Result then
    Exit;
  if not RegQueryStringValue(HKLM64, 'SOFTWARE\OBS Studio', '', Carpeta) then
    RegQueryStringValue(HKLM32, 'SOFTWARE\OBS Studio', '', Carpeta);
  if not GetVersionNumbersString(Carpeta + '\bin\64bit\obs64.exe', Version) then
    Result := SuppressibleMsgBox(CustomMessage('SinObs'), mbConfirmation, MB_YESNO, IDYES) = IDYES
  else if StrToIntDef(Copy(Version, 1, Pos('.', Version) - 1), 0) < 33 then
    Result := SuppressibleMsgBox(FmtMessage(CustomMessage('ObsAntiguo'), [Version]), mbConfirmation, MB_YESNO, IDYES) = IDYES;
end;

{ Por si se abre OBS con el asistente ya en marcha: su DLL quedaria bloqueada. }
function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  if not EsperarCierreDeObs then
    Result := CustomMessage('CierraObs');
end;

function InitializeUninstall: Boolean;
begin
  Result := EsperarCierreDeObs;
end;
