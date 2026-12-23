# Mide la carga del PC de juego para comparar NDI y NeoFX Link. Solo lee; no cambia nada.
# Uso, con OBS abierto:  .\pruebas\medir-carga.ps1 sin-envio | ndi | link
param([Parameter(Mandatory)][string]$Caso, [int]$Segundos = 60, [int]$Espera = 15)
$ErrorActionPreference = 'Stop'
$obs = Get-Process obs64 -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $obs) { throw 'Abre OBS antes de medir' }
"Caso «$Caso»: vuelve al juego. Empiezo a medir en $Espera s y dura $Segundos s."
Start-Sleep $Espera
[console]::Beep(800, 200)
$hilos = [Environment]::ProcessorCount
$cpuAntes = $obs.TotalProcessorTime.TotalSeconds
$redAntes = (Get-NetAdapterStatistics | Measure-Object SentBytes -Sum).Sum
$reloj = [Diagnostics.Stopwatch]::StartNew()
$muestras = while ($reloj.Elapsed.TotalSeconds -lt $Segundos) {
    $gpu, $codificador = (nvidia-smi --query-gpu=utilization.gpu,utilization.encoder --format=csv,noheader,nounits | Select-Object -First 1) -split ',\s*'
    $cpu = (Get-CimInstance Win32_PerfFormattedData_PerfOS_Processor -Filter "Name='_Total'").PercentProcessorTime
    [pscustomobject]@{ cpu = [double]$cpu; gpu = [double]$gpu; enc = [double]$codificador }
    Start-Sleep -Milliseconds 700
}
$s = $reloj.Elapsed.TotalSeconds
$obs.Refresh()
$media = @{}
foreach ($n in 'cpu', 'gpu', 'enc') { $media[$n] = ($muestras | Measure-Object $n -Average).Average }
$fila = [pscustomobject]@{
    hora          = Get-Date -Format 'HH:mm:ss'
    caso          = $Caso
    obs_cpu       = [math]::Round(($obs.TotalProcessorTime.TotalSeconds - $cpuAntes) / $s / $hilos * 100, 1)
    pc_cpu        = [math]::Round($media.cpu, 1)
    pc_gpu        = [math]::Round($media.gpu, 1)
    codificador   = [math]::Round($media.enc, 1)
    red_mbit      = [math]::Round(((Get-NetAdapterStatistics | Measure-Object SentBytes -Sum).Sum - $redAntes) * 8 / 1e6 / $s, 1)
}
$salida = "$PSScriptRoot\..\.herramientas\salida\carga.csv"
$fila | Export-Csv $salida -Append -NoTypeInformation -Encoding UTF8
[console]::Beep(1200, 400)
$fila | Format-List
