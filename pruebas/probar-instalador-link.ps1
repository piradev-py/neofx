# Prueba el instalador de NeoFX Link en una carpeta temporal. No toca el OBS real ni el firewall.
$ErrorActionPreference='Stop'
$raiz=(Resolve-Path "$PSScriptRoot\..").Path; $d="$env:TEMP\neofx-link-prueba"; $fallos=0
function Comprobar($bien,$que){ if($bien){"ok     $que"}else{"FALLO  $que"; $script:fallos++} }
if(Test-Path $d){ Remove-Item -Recurse -Force $d }
& "$raiz\empaquetar.ps1" -Link -Prueba $d
$exe="$raiz\dist\NeoFX-Link-prueba.exe"; $mudo='/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART'
function Correr($f){ (Start-Process $f -ArgumentList $mudo -Wait -PassThru).ExitCode }
$m=New-Object Threading.Mutex $false,'NeoFXLinkPrueba'
$c=Correr $exe; Comprobar ($c -ne 0 -and -not (Test-Path "$d\plugins")) "con OBS abierto no instala nada (codigo $c)"
$m.Dispose()
$c=Correr $exe; Comprobar ($c -eq 0) "con OBS cerrado instala (codigo $c)"
$dll='neofx-link\bin\64bit\neofx-link.dll'
$hay=@(Get-ChildItem "$d\plugins" -Recurse -File)
Comprobar ($hay.Count -eq 2 -and (Test-Path "$d\plugins\neofx-link\data\neofx.ico") -and (Get-FileHash "$d\plugins\$dll").Hash -eq (Get-FileHash "$raiz\.herramientas\salida\$dll").Hash) 'instala solo el plugin de Link, identico al compilado'
$c=Correr $exe; Comprobar ($c -eq 0) 'se puede instalar encima, como al actualizar'
$m=New-Object Threading.Mutex $false,'NeoFXLinkPrueba'
$p=Start-Process $exe -ArgumentList ($mudo+'/ESPERAOBS') -PassThru; $null=$p.Handle
Start-Sleep 4; $sigue=-not $p.HasExited; $m.Dispose(); $p.WaitForExit()
Comprobar ($sigue -and $p.ExitCode -eq 0) "al actualizar desde OBS espera a que se cierre y sigue solo (codigo $($p.ExitCode))"
$u="$d\programa\unins000.exe"
$c=Correr $u
for($i=0; $i -lt 100 -and (Test-Path "$d\programa"); $i++){ Start-Sleep -Milliseconds 100 } # el desinstalador se borra a si mismo al final
Comprobar ($c -eq 0 -and -not (Test-Path "$d\plugins\neofx-link") -and -not (Test-Path "$d\programa")) 'desinstala sin dejar restos'
Remove-Item -Recurse -Force $d -ErrorAction SilentlyContinue; Remove-Item $exe
"$fallos fallos"; exit $fallos
