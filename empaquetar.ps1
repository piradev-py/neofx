# Compila los tres plugins y crea dist\NeoFX-<version>-instalador.exe.
# Con -Prueba <carpeta> crea una variante que instala en esa carpeta, sin administrador.
# Con -Link u -Overlay crea en su lugar el instalador propio de ese plugin.
param([string]$Prueba, [switch]$Link, [switch]$Overlay)
$ErrorActionPreference = 'Stop'
$raiz = $PSScriptRoot
$plugins, $iss = if ($Link) { @('neofx-link'), 'neofx-link.iss' } elseif ($Overlay) { @('neofx-overlay'), 'neofx-overlay.iss' } else { @('neofx-video', 'neofx-escenas', 'neofx-stinger'), 'neofx.iss' }
foreach ($p in $plugins) { & "$raiz\compilar.ps1" -Plugin $p }
$opciones = @('/Q')
if ($Prueba) { $opciones += "/DPRUEBA=$Prueba" }
& "$raiz\.herramientas\innosetup\ISCC.exe" @opciones "$raiz\instalador\$iss"
if ($LASTEXITCODE) { throw 'No se pudo crear el instalador' }
Get-ChildItem "$raiz\dist\*.exe" | Sort-Object LastWriteTime | Select-Object -Last 1 | ForEach-Object { '{0} ({1:n0} KB)' -f $_.FullName, ($_.Length / 1KB) }
