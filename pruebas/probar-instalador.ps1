# Prueba el instalador en una carpeta temporal: instalar, actualizar, desinstalar y negarse con OBS abierto.
# Con -Overlay prueba el instalador propio de NeoFX Overlay.
param([switch]$Overlay)
$ErrorActionPreference='Stop'
$raiz=(Resolve-Path "$PSScriptRoot\..").Path; $d="$env:TEMP\neofx-prueba"; $fallos=0
function Comprobar($bien,$que){ if($bien){"ok     $que"}else{"FALLO  $que"; $script:fallos++} }
# La variante de Overlay usa un mutex propio: se puede probar con OBS abierto.
if(-not $Overlay -and (Get-Process obs64 -ErrorAction SilentlyContinue)){ 'OBS esta abierto de verdad: la prueba no puede seguir'; exit 2 }
if(Test-Path $d){ Remove-Item -Recurse -Force $d }
$nombre,$mutex,$plugins,$total=if($Overlay){ 'NeoFX-Overlay-prueba','NeoFXOverlayPrueba',@('neofx-overlay'),3 }else{ 'NeoFX-prueba','OBSStudioCore',@('neofx-video','neofx-escenas','neofx-stinger'),$null }
& "$raiz\empaquetar.ps1" -Prueba $d -Overlay:$Overlay
$exe="$raiz\dist\$nombre.exe"; $mudo='/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART'
function Correr($f){ (Start-Process $f -ArgumentList $mudo -Wait -PassThru).ExitCode }
$m=New-Object Threading.Mutex $false,$mutex
$c=Correr $exe; Comprobar ($c -ne 0 -and -not (Test-Path "$d\plugins")) "con OBS abierto no instala nada (codigo $c)"
$m.Dispose()
$c=Correr $exe; Comprobar ($c -eq 0) "con OBS cerrado instala (codigo $c)"
$o="$raiz\.herramientas\salida"; $n=0; $iguales=$true
foreach($p in $plugins){ foreach($f in Get-ChildItem "$o\$p" -Recurse -File){ $r=$f.FullName.Substring("$o".Length); $x="$d\plugins$r"; $n++; if(-not (Test-Path $x) -or (Get-FileHash $x).Hash -ne (Get-FileHash $f.FullName).Hash){ $iguales=$false; "  distinto: $r" } } }
if(-not $total){ $total=$n }
Comprobar ($iguales -and $n -eq $total -and (Get-ChildItem "$d\plugins" -Recurse -File).Count -eq $total) "los $n archivos instalados son identicos y no sobra ninguno"
Comprobar (($Overlay -or (Test-Path "$d\programa\LEEME.txt")) -and (Test-Path "$d\programa\LICENSE.txt")) 'incluye leeme y licencia'
$c=Correr $exe; Comprobar ($c -eq 0) 'se puede instalar encima, como al actualizar'
$u="$d\programa\unins000.exe"; Comprobar (Test-Path $u) 'deja un desinstalador'
$m=New-Object Threading.Mutex $false,$mutex
$null=Correr $u; Comprobar (Test-Path "$d\plugins\$($plugins[0])\bin\64bit\$($plugins[0]).dll") 'con OBS abierto no desinstala'
$m.Dispose()
$c=Correr $u
for($i=0; $i -lt 100 -and (Test-Path "$d\programa"); $i++){ Start-Sleep -Milliseconds 100 } # el desinstalador se borra a si mismo al final
Comprobar ($c -eq 0 -and -not (Test-Path "$d\plugins\neofx-*") -and -not (Test-Path "$d\programa")) 'desinstala sin dejar restos'
Comprobar (-not (Get-ChildItem 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall' | Where-Object { $_.GetValue('DisplayName') -like 'NeoFX*' })) 'desaparece de la lista de aplicaciones'
Remove-Item -Recurse -Force $d -ErrorAction SilentlyContinue; Remove-Item $exe
"$fallos fallos"; exit $fallos
