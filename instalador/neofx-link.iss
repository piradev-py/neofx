; Instalador propio de NeoFX Link, aparte del de NeoFX. Se genera con: empaquetar.ps1 -Link
; Con /DPRUEBA=<carpeta> sale una variante que instala ahi, sin administrador, sin firewall y sin mirar el OBS real.
#define Version "0.2.4"
; El mismo que PUERTO en neofx-link\red.h.
#define Puerto "47800"

[Setup]
#ifdef PRUEBA
AppId={{D1F4A7C9-2B6E-4E38-A1C5-7F90B3D2E6A4}
AppName=NeoFX Link (prueba)
DefaultDirName={#PRUEBA}\programa
PrivilegesRequired=lowest
OutputBaseFilename=NeoFX-Link-prueba
#define Plugins PRUEBA + "\plugins"
#define Mutex "NeoFXLinkPrueba"
#else
AppId={{8E2C5B14-9A7D-4F63-B0E8-1C4D6A93F52B}
AppName=NeoFX Link
DefaultDirName={autopf}\NeoFX Link
PrivilegesRequired=admin
OutputBaseFilename=NeoFX-Link-{#Version}-instalador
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
es.SinObs=No se ha encontrado OBS Studio en este equipo. NeoFX Link lo necesita para funcionar.%n%n¿Quieres instalarlo de todos modos?
en.SinObs=OBS Studio was not found on this computer. NeoFX Link needs it to work.%n%nInstall anyway?
es.ObsAntiguo=Tienes OBS Studio %1 y NeoFX Link necesita la versión 33. Con la tuya, el plugin no aparecerá.%n%nLo mejor es actualizar OBS primero. ¿Quieres instalarlo de todos modos?
en.ObsAntiguo=You have OBS Studio %1 and NeoFX Link needs version 33. The plugin will not show up in yours.%n%nUpdating OBS first is recommended. Install anyway?

[Files]
Source: "..\.herramientas\salida\neofx-link\*"; DestDir: "{#Plugins}\neofx-link"; Flags: recursesubdirs ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "..\.herramientas\libvmx\LICENSE.txt"; DestDir: "{app}"; DestName: "LICENSE-VMX.txt"; Flags: ignoreversion
Source: "..\logo\iconos\neofx.ico"; DestDir: "{app}"; Flags: ignoreversion

#ifndef PRUEBA
; Solo desde la red local y en redes privadas o de dominio. Se borra antes para no duplicar al actualizar.
[Run]
Filename: "{sys}\netsh.exe"; Parameters: "advfirewall firewall delete rule name=""NeoFX Link"""; Flags: runhidden
Filename: "{sys}\netsh.exe"; Parameters: "advfirewall firewall add rule name=""NeoFX Link"" dir=in action=allow protocol=TCP localport={#Puerto} remoteip=localsubnet profile=private,domain"; Flags: runhidden
; UDP: para que el otro PC encuentre este sin escribir la IP.
Filename: "{sys}\netsh.exe"; Parameters: "advfirewall firewall add rule name=""NeoFX Link"" dir=in action=allow protocol=UDP localport={#Puerto} remoteip=localsubnet profile=private,domain"; Flags: runhidden

[UninstallRun]
Filename: "{sys}\netsh.exe"; Parameters: "advfirewall firewall delete rule name=""NeoFX Link"""; Flags: runhidden; RunOnceId: "firewall"
#endif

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
