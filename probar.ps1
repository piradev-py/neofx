# Compila un plugin y lo prueba en el motor de OBS, sin abrir OBS. Ejemplo: .\probar.ps1 neofx-escenas
param([string]$Plugin = 'neofx-video')
$raiz = $PSScriptRoot
$h = "$raiz\.herramientas"
$obs = "$env:ProgramFiles\obs-studio\bin\64bit"
$prueba = $Plugin -replace '^neofx-', 'probar-'
$img = "$h\salida\imagenes"
& "$raiz\compilar.ps1" -Plugin $Plugin
$env:PATH = "$h\compilador\w64devkit\bin;$obs;$env:PATH"
gcc -std=gnu17 -O2 -Wall "-I$h\config" "-I$h\obs-studio\libobs" -o "$h\salida\$prueba.exe" "$raiz\pruebas\$prueba.c" "$obs\obs.dll" "$obs\obs-frontend-api.dll" -lws2_32 -lwinhttp -lbcrypt -lshell32 -luser32
if ($LASTEXITCODE) { exit 1 }
Push-Location $obs
$foto = if ($Plugin -eq "neofx-stinger") { "$raiz\pruebas\logo.png" } else { "$img\original.png" }
& "$h\salida\$prueba.exe" "$h\salida\$Plugin\bin\64bit\$Plugin.dll" "$h\salida\$Plugin\data" $foto $img
$r = $LASTEXITCODE
Pop-Location
exit $r
