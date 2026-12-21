# Compila un plugin y, con -Instalar, lo copia a la carpeta de plugins de OBS.
param([string]$Plugin = 'neofx-video', [switch]$Instalar)
$ErrorActionPreference = 'Stop'
$raiz = $PSScriptRoot
$obs = "$env:ProgramFiles\obs-studio\bin\64bit\obs.dll"
$env:PATH = "$raiz\.herramientas\compilador\w64devkit\bin;$env:PATH"
$version = [regex]::Match((Get-Content -Raw "$raiz\instalador\neofx.iss"), '#define Version "([^"]+)"').Groups[1].Value
$salida = "$raiz\.herramientas\salida\$Plugin"
New-Item -ItemType Directory -Force "$salida\bin\64bit" | Out-Null
if (Test-Path "$salida\data") { Remove-Item -Recurse -Force "$salida\data" }
Copy-Item -Recurse "$raiz\$Plugin\data" "$salida\data"
gcc -std=gnu17 -O2 -Wall -Wextra -shared -static-libgcc -s "-DNEOFX_VER=$version" "-I$raiz\.herramientas\config" "-I$raiz\.herramientas\obs-studio\libobs" `
    -o "$salida\bin\64bit\$Plugin.dll" (Get-ChildItem "$raiz\$Plugin\*.c").FullName $obs "$(Split-Path $obs)\obs-frontend-api.dll" -lwinhttp -lshell32 -luser32
if ($LASTEXITCODE) { throw "No compila $Plugin" }
"Compilado: $salida"
if ($Instalar) {
    if (Get-Process obs64 -ErrorAction SilentlyContinue) { throw 'Cierra OBS antes de instalar' }
    $destino = "$env:ProgramData\obs-studio\plugins\$Plugin"
    New-Item -ItemType Directory -Force $destino | Out-Null
    Copy-Item -Recurse -Force "$salida\*" $destino
    "Instalado: $destino"
}
