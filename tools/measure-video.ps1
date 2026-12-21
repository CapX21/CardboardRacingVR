# Mide el streaming de vídeo de prueba (Fase 3) por USB en varias configuraciones y guarda los resultados.
# Requisitos: teléfono conectado por USB con la app instalada, build de Windows en build\windows.
# Uso:
#   powershell -ExecutionPolicy Bypass -File tools\measure-video.ps1 [-Seconds 40] [-Tag prueba]
#   powershell -ExecutionPolicy Bypass -File tools\measure-video.ps1 -Configs '2560x1440@72:hevc:40000' -Seconds 1800 -Tag estabilidad
param(
    [int]$Seconds = 40,
    [string]$Tag = 'matriz',
    [string[]]$Configs = @(
        '1920x1080@60:hevc:30000',
        '1920x1080@90:hevc:30000',
        '2560x1440@72:hevc:40000',
        '2560x1440@90:hevc:50000',
        '3840x2160@60:hevc:60000',
        '2560x1440@72:h264:40000'
    ),
    [string]$Extra = ''
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$probe = Join-Path $root 'build\windows\tracking-server\Release\crvr_probe.exe'
$adb = Join-Path $env:LOCALAPPDATA 'Android\Sdk\platform-tools\adb.exe'
if (-not (Test-Path $adb)) { $adb = (Get-Command adb).Source }
$date = Get-Date -Format 'yyyy-MM-dd'
$outDir = Join-Path $root 'tests\measurements'
$summary = Join-Path $outDir "$date-video-$Tag.md"

"# Vídeo de prueba por USB — $Tag ($date)`n" | Out-File -Encoding utf8 $summary
"Teléfono: $(& $adb shell getprop ro.product.model) · Android $(& $adb shell getprop ro.build.version.release)" | Out-File -Append -Encoding utf8 $summary
"Ajustes: low_power=$(& $adb shell settings get global low_power), refresh_rate_mode=$(& $adb shell settings get secure refresh_rate_mode)`n" | Out-File -Append -Encoding utf8 $summary

foreach ($c in $Configs) {
    $parts = $c.Split(':')
    $mode = $parts[0]; $codec = $parts[1]; $br = $parts[2]
    $name = ($mode -replace '[@x]', '_') + "-$codec"
    Write-Host "=== $c ($Seconds s) ==="
    & $adb shell input keyevent KEYCODE_WAKEUP | Out-Null
    & $adb logcat -c
    $log = Join-Path $outDir "$date-video-$Tag-$name.txt"
    $args = @('--seconds', $Seconds, '--start-app', '--video', $mode, '--codec', $codec, '--bitrate', $br)
    if ($Extra) { $args += $Extra.Split(' ') }
    & $probe @args 2>&1 | Out-File -Encoding utf8 $log
    $code = $LASTEXITCODE
    & $adb logcat -d -s CRVR-video | Out-File -Append -Encoding utf8 $log
    "## $c (código de salida $code)`n" | Out-File -Append -Encoding utf8 $summary
    '```' | Out-File -Append -Encoding utf8 $summary
    Get-Content $log -Encoding utf8 | Select-String -Pattern '^Vídeo PC|^  frames|^  render media|^  canal:|^  pérdidas|^  decodificador|^Teléfono:|^Latencia IMU' |
        ForEach-Object { $_.Line } | Out-File -Append -Encoding utf8 $summary
    # Últimas 5 líneas de estadísticas del teléfono (ventanas de 1 s).
    Get-Content $log -Encoding utf8 | Select-String -Pattern 'CRVR-video: fps' | Select-Object -Last 5 |
        ForEach-Object { ($_.Line -replace '^.*CRVR-video: ', 'teléfono: ') } | Out-File -Append -Encoding utf8 $summary
    '```' | Out-File -Append -Encoding utf8 $summary
    Start-Sleep 2
}
Write-Host "Resumen: $summary"
