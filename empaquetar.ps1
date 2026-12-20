# Compila los tres plugins y crea dist\NeoFX-<version>-instalador.exe.
# Con -Prueba <carpeta> crea una variante que instala en esa carpeta, sin administrador.
param([string]$Prueba)
$ErrorActionPreference = 'Stop'
$raiz = $PSScriptRoot
foreach ($p in 'neofx-video', 'neofx-escenas', 'neofx-stinger') { & "$raiz\compilar.ps1" -Plugin $p }
$opciones = @('/Q')
if ($Prueba) { $opciones += "/DPRUEBA=$Prueba" }
& "$raiz\.herramientas\innosetup\ISCC.exe" @opciones "$raiz\instalador\neofx.iss"
if ($LASTEXITCODE) { throw 'No se pudo crear el instalador' }
Get-ChildItem "$raiz\dist\*.exe" | Sort-Object LastWriteTime | Select-Object -Last 1 | ForEach-Object { '{0} ({1:n0} KB)' -f $_.FullName, ($_.Length / 1KB) }
