# Prueba el instalador en una carpeta temporal: instalar, actualizar, desinstalar y negarse con OBS abierto.
$ErrorActionPreference='Stop'
$raiz=(Resolve-Path "$PSScriptRoot\..").Path; $d="$env:TEMP\neofx-prueba"; $fallos=0
function Comprobar($bien,$que){ if($bien){"ok     $que"}else{"FALLO  $que"; $script:fallos++} }
if(Get-Process obs64 -ErrorAction SilentlyContinue){ 'OBS esta abierto de verdad: la prueba no puede seguir'; exit 2 }
if(Test-Path $d){ Remove-Item -Recurse -Force $d }
& "$raiz\empaquetar.ps1" -Prueba $d
$exe="$raiz\dist\NeoFX-prueba.exe"; $mudo='/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART'
function Correr($f){ (Start-Process $f -ArgumentList $mudo -Wait -PassThru).ExitCode }
$m=New-Object Threading.Mutex $false,'OBSStudioCore'
$c=Correr $exe; Comprobar ($c -ne 0 -and -not (Test-Path "$d\plugins")) "con OBS abierto no instala nada (codigo $c)"
$m.Dispose()
$c=Correr $exe; Comprobar ($c -eq 0) "con OBS cerrado instala (codigo $c)"
$o="$raiz\.herramientas\salida"; $n=0; $iguales=$true
foreach($p in 'neofx-video','neofx-escenas','neofx-stinger'){ foreach($f in Get-ChildItem "$o\$p" -Recurse -File){ $r=$f.FullName.Substring("$o".Length); $x="$d\plugins$r"; $n++; if(-not (Test-Path $x) -or (Get-FileHash $x).Hash -ne (Get-FileHash $f.FullName).Hash){ $iguales=$false; "  distinto: $r" } } }
Comprobar ($iguales -and $n -eq 6 -and (Get-ChildItem "$d\plugins" -Recurse -File).Count -eq 6) "los $n archivos de los tres plugins son identicos y no sobra ninguno"
Comprobar ((Test-Path "$d\programa\LEEME.txt") -and (Test-Path "$d\programa\LICENSE.txt")) 'incluye leeme y licencia'
$c=Correr $exe; Comprobar ($c -eq 0) 'se puede instalar encima, como al actualizar'
$u="$d\programa\unins000.exe"; Comprobar (Test-Path $u) 'deja un desinstalador'
$m=New-Object Threading.Mutex $false,'OBSStudioCore'
$null=Correr $u; Comprobar (Test-Path "$d\plugins\neofx-video\bin\64bit\neofx-video.dll") 'con OBS abierto no desinstala'
$m.Dispose()
$c=Correr $u
for($i=0; $i -lt 100 -and (Test-Path "$d\programa"); $i++){ Start-Sleep -Milliseconds 100 } # el desinstalador se borra a si mismo al final
Comprobar ($c -eq 0 -and -not (Test-Path "$d\plugins\neofx-*") -and -not (Test-Path "$d\programa")) 'desinstala sin dejar restos'
Comprobar (-not (Get-ChildItem 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall' | Where-Object { $_.GetValue('DisplayName') -like 'NeoFX*' })) 'desaparece de la lista de aplicaciones'
Remove-Item -Recurse -Force $d -ErrorAction SilentlyContinue; Remove-Item $exe
"$fallos fallos"; exit $fallos
