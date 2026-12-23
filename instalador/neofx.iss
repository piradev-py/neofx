; Instalador de NeoFX. Se genera con empaquetar.ps1, que antes compila los tres plugins.
; Con /DPRUEBA=<carpeta> sale una variante que instala ahi, sin permisos de administrador ni tocar OBS.
#define Version "0.9.4"
#define Salida "..\.herramientas\salida"

[Setup]
#ifdef PRUEBA
AppId={{B7A0C6E2-5E0F-4D0B-9C55-0D6E9C1F7E01}
AppName=NeoFX (prueba)
DefaultDirName={#PRUEBA}\programa
PrivilegesRequired=lowest
OutputBaseFilename=NeoFX-prueba
#define Plugins PRUEBA + "\plugins"
#else
AppId={{3C1E1B9D-6B3B-4C0E-8B53-6F0A7B5E2D47}
AppName=NeoFX Visual
DefaultDirName={autopf}\NeoFX
PrivilegesRequired=admin
OutputBaseFilename=NeoFX-Visual-{#Version}-instalador
#define Plugins "{commonappdata}\obs-studio\plugins"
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
es.Video=NeoFX Vídeo: 13 estilos para cámara, juego o escena
en.Video=NeoFX Video: 13 looks for your camera, game or scene
es.Escenas=NeoFX Escenas: modos Charlar y Reaccionar, y copia de fuente
en.Escenas=NeoFX Scenes: Chat and React modes, and source copy
es.Stinger=NeoFX Stinger: transiciones con tu logo y tus colores
en.Stinger=NeoFX Stinger: transitions with your logo and colors
es.IniciarObs=Iniciar OBS Studio
en.IniciarObs=Start OBS Studio
es.PreguntaObs=NeoFX Visual se ha actualizado.%n%n¿Quieres abrir OBS Studio ahora?
en.PreguntaObs=NeoFX Visual has been updated.%n%nDo you want to open OBS Studio now?
es.CierraObs=OBS Studio está abierto. Ciérralo cuando puedas (si estás en directo, termina antes) y pulsa Reintentar.
en.CierraObs=OBS Studio is running. Close it when you can (finish your stream first) and click Retry.
es.SinObs=No se ha encontrado OBS Studio en este equipo. NeoFX lo necesita para funcionar.%n%n¿Quieres instalar NeoFX de todos modos?
en.SinObs=OBS Studio was not found on this computer. NeoFX needs it to work.%n%nInstall NeoFX anyway?
es.ObsAntiguo=Tienes OBS Studio %1 y NeoFX necesita la versión 33 o posterior. Con la tuya, los plugins no aparecerán.%n%nLo mejor es actualizar OBS primero. ¿Quieres instalar NeoFX de todos modos?
en.ObsAntiguo=You have OBS Studio %1 and NeoFX needs version 33 or later. The plugins will not show up in yours.%n%nUpdating OBS first is recommended. Install NeoFX anyway?
es.AntesDeQuitar=Antes de desinstalar, abre OBS y apaga los modos Charlar y Reaccionar si tienes alguno activo. Si no, tus fuentes se quedarán donde las haya puesto el modo.%n%n¿Continuar con la desinstalación?
en.AntesDeQuitar=Before uninstalling, open OBS and turn off the Chat and React modes if any is active. Otherwise your sources will stay where the mode placed them.%n%nContinue uninstalling?

[Types]
Name: "full"; Description: "NeoFX Visual"; Flags: iscustom

[Components]
Name: "video"; Description: "{cm:Video}"; Types: full
Name: "escenas"; Description: "{cm:Escenas}"; Types: full
Name: "stinger"; Description: "{cm:Stinger}"; Types: full

[Files]
Source: "{#Salida}\neofx-video\*"; DestDir: "{#Plugins}\neofx-video"; Components: video; Flags: recursesubdirs ignoreversion
Source: "{#Salida}\neofx-escenas\*"; DestDir: "{#Plugins}\neofx-escenas"; Components: escenas; Flags: recursesubdirs ignoreversion
Source: "{#Salida}\neofx-stinger\*"; DestDir: "{#Plugins}\neofx-stinger"; Components: stinger; Flags: recursesubdirs ignoreversion
Source: "LEEME.txt"; DestDir: "{app}"; Flags: isreadme ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "..\logo\iconos\neofx.ico"; DestDir: "{app}"; Flags: ignoreversion

[Run]
; Con explorer.exe, OBS se abre sin los permisos de administrador del instalador.
Filename: "{win}\explorer.exe"; Parameters: """{code:RutaObs}"""; Description: "{cm:IniciarObs}"; Flags: postinstall nowait skipifsilent; Check: HayObs

[Code]
{ El acceso directo de OBS arranca en su carpeta, que es lo que necesita; si no está, el programa. }
function RutaObs(Param: String): String;
var
  Carpeta: String;
begin
  Result := ExpandConstant('{commonprograms}\OBS Studio.lnk');
  if FileExists(Result) then
    Exit;
  if not RegQueryStringValue(HKLM64, 'SOFTWARE\OBS Studio', '', Carpeta) then
    RegQueryStringValue(HKLM32, 'SOFTWARE\OBS Studio', '', Carpeta);
  Result := Carpeta + '\bin\64bit\obs64.exe';
end;

function HayObs: Boolean;
begin
  Result := FileExists(RutaObs(''));
end;

{ La actualización desde OBS va en silencio y no tiene pantalla final: se pregunta aquí. }
procedure CurStepChanged(CurStep: TSetupStep);
var
  Codigo: Integer;
begin
  if (CurStep = ssDone) and (Pos('/ESPERAOBS', Uppercase(GetCmdTail)) > 0) and HayObs then
    if SuppressibleMsgBox(CustomMessage('PreguntaObs'), mbConfirmation, MB_YESNO, IDNO) = IDYES then
      Exec(ExpandConstant('{win}\explorer.exe'), '"' + RutaObs('') + '"', '', SW_SHOWNORMAL, ewNoWait, Codigo);
end;

function ObsAbierto: Boolean;
begin
  Result := CheckForMutexes('OBSStudioCore,OBSStudioPortable');
end;

{ False si la persona cancela, o si es una instalacion silenciosa con OBS abierto. }
function EsperarCierreDeObs: Boolean;
begin
  Result := True;
  while Result and ObsAbierto do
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
      if not CheckForMutexes('OBSStudioCore,OBSStudioPortable') then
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

{ Por si se abre OBS con el asistente ya en marcha: sus DLL quedarian bloqueadas. }
function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  if not EsperarCierreDeObs then
    Result := CustomMessage('CierraObs');
end;

function InitializeUninstall: Boolean;
begin
  Result := SuppressibleMsgBox(CustomMessage('AntesDeQuitar'), mbConfirmation, MB_YESNO or MB_DEFBUTTON2, IDYES) = IDYES;
  if Result then
    Result := EsperarCierreDeObs;
end;
