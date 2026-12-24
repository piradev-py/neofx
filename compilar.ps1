# Compila un plugin y, con -Instalar, lo copia a la carpeta de plugins de OBS.
param([string]$Plugin = 'neofx-video', [switch]$Instalar)
$ErrorActionPreference = 'Stop'
$raiz = $PSScriptRoot
$obs = "$env:ProgramFiles\obs-studio\bin\64bit\obs.dll"
$env:PATH = "$raiz\.herramientas\compilador\w64devkit\bin;$env:PATH"
# NeoFX Link se publica aparte, con su propio número de versión.
$iss = if ($Plugin -eq 'neofx-link') { 'neofx-link.iss' } else { 'neofx.iss' }
$version = [regex]::Match((Get-Content -Raw "$raiz\instalador\$iss"), '#define Version "([^"]+)"').Groups[1].Value
# shortcut: Overlay aún no tiene instalador; cuando exista neofx-overlay.iss, su versión saldrá de ahí.
if ($Plugin -eq 'neofx-overlay') { $version = '0.9.0' }
$salida = "$raiz\.herramientas\salida\$Plugin"
New-Item -ItemType Directory -Force "$salida\bin\64bit" | Out-Null
if (Test-Path "$salida\data") { Remove-Item -Recurse -Force "$salida\data" }
if (Test-Path "$raiz\$Plugin\data") { Copy-Item -Recurse "$raiz\$Plugin\data" "$salida\data" }
# neofx-link usa la red y el FFmpeg que ya trae OBS. Cabeceras: libavcodec/*.h y libavutil/*.h de la etiqueta n8.1.2
# de github.com/FFmpeg/FFmpeg en .herramientas\ffmpeg, y libavutil\avconfig.h escrito a mano en .herramientas\config.
$extra = @()
if ($Plugin -eq 'neofx-link') {
    $extra = "-I$raiz\.herramientas\ffmpeg", "$(Split-Path $obs)\avcodec-62.dll", "$(Split-Path $obs)\avutil-60.dll", '-lws2_32'
    # El modo CPU usa libvmx (git clone https://github.com/openmediatransport/libvmx .herramientas\libvmx, commit 31724bb).
    # shortcut: compilado para AVX2 como hace su autor; en un procesador de antes de 2013 el modo CPU no iría.
    $vmx = "$raiz\.herramientas\libvmx\src"
    $obj = "$raiz\.herramientas\salida\vmx"
    New-Item -ItemType Directory -Force $obj | Out-Null
    foreach ($f in 'vmxcodec', 'vmxcodec_x86', 'vmxcodec_avx2') {
        if (-not (Test-Path "$obj\$f.o")) {
            g++ -O3 -march=haswell -std=c++17 -D_WINDOWS -c "$vmx\$f.cpp" -o "$obj\$f.o"
            if ($LASTEXITCODE) { throw "No compila $f" }
        }
        $extra += "$obj\$f.o"
    }
    $extra += '-static', '-lstdc++'
}
gcc -std=gnu17 -O2 -Wall -Wextra -shared -static-libgcc -s "-DNEOFX_VER=$version" "-I$raiz\.herramientas\config" "-I$raiz\.herramientas\obs-studio\libobs" `
    -o "$salida\bin\64bit\$Plugin.dll" (Get-ChildItem "$raiz\$Plugin\*.c").FullName $obs "$(Split-Path $obs)\obs-frontend-api.dll" -lwinhttp -lbcrypt -lshell32 -luser32 -lgdi32 @extra
if ($LASTEXITCODE) { throw "No compila $Plugin" }
"Compilado: $salida"
if ($Instalar) {
    if (Get-Process obs64 -ErrorAction SilentlyContinue) { throw 'Cierra OBS antes de instalar' }
    $destino = "$env:ProgramData\obs-studio\plugins\$Plugin"
    New-Item -ItemType Directory -Force $destino | Out-Null
    Copy-Item -Recurse -Force "$salida\*" $destino
    "Instalado: $destino"
}
