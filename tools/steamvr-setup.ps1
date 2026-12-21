# Prepara SteamVR para Cardboard Racing VR (Fase 5) o deshace los cambios.
#   powershell -ExecutionPolicy Bypass -File tools\steamvr-setup.ps1            # aplicar
#   powershell -ExecutionPolicy Bypass -File tools\steamvr-setup.ps1 -Restore   # volver a la copia de seguridad
# Aplicar hace:
#   1. Copia de seguridad de steamvr.vrsettings (una sola vez: steamvr.vrsettings.crvr-backup).
#   2. Registra el driver (vrpathreg adddriver build\windows\steamvr-driver\cardboardracing).
#   3. Desactiva los drivers PhoneVR, VRidge e iVRy y fuerza "cardboardracing" como driver del visor.
#   4. Supersampling manual al 100 % (estaba al 300 %).
# SteamVR debe estar cerrado (si no, sobrescribe el archivo al salir).
#   -NoStartupDashboard  además pone "startDashboardFromAppLaunch": false. Sin mandos no hay botón para cerrar el
#                        dashboard que SteamVR abre al arrancar, y mientras está abierto oscurece el juego (~57 %).
param([switch]$Restore, [switch]$NoStartupDashboard)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$steam = (Get-ItemProperty HKCU:\Software\Valve\Steam).SteamPath -replace '/', '\'
$settings = Join-Path $steam 'config\steamvr.vrsettings'
$backup = "$settings.crvr-backup"
$vrpathreg = Join-Path $steam 'steamapps\common\SteamVR\bin\win64\vrpathreg.exe'
$driverDir = Join-Path $root 'build\windows\steamvr-driver\cardboardracing'

if (Get-Process vrserver, vrmonitor -ErrorAction SilentlyContinue) { throw 'Cierra SteamVR antes de ejecutar este script.' }

if ($Restore) {
    if (Test-Path $backup) { Copy-Item $backup $settings -Force; Write-Host "Restaurado $settings desde la copia." }
    else { Write-Host 'No hay copia de seguridad: nada que restaurar.' }
    & $vrpathreg removedriver $driverDir
    Write-Host 'Driver eliminado del registro de SteamVR.'
    exit 0
}

if (-not (Test-Path (Join-Path $driverDir 'bin\win64\driver_cardboardracing.dll'))) { throw "No está compilado el driver: $driverDir" }
if (-not (Test-Path $backup)) { Copy-Item $settings $backup; Write-Host "Copia de seguridad: $backup" }

$json = Get-Content $settings -Raw -Encoding UTF8 | ConvertFrom-Json
function Set-Section($obj, $section, $key, $value) {
    if (-not ($obj.PSObject.Properties.Name -contains $section)) { $obj | Add-Member -NotePropertyName $section -NotePropertyValue ([pscustomobject]@{}) }
    $s = $obj.$section
    if ($s.PSObject.Properties.Name -contains $key) { $s.$key = $value } else { $s | Add-Member -NotePropertyName $key -NotePropertyValue $value }
}
foreach ($d in 'driver_phonevr', 'driver_vridge', 'driver_ivry') { Set-Section $json $d 'enable' $false }
Set-Section $json 'driver_cardboardracing' 'enable' $true
Set-Section $json 'steamvr' 'forcedDriver' 'cardboardracing'
Set-Section $json 'steamvr' 'supersampleManualOverride' $true
Set-Section $json 'steamvr' 'supersampleScale' 1.0
if ($NoStartupDashboard) { Set-Section $json 'steamvr' 'startDashboardFromAppLaunch' $false }
$out = $json | ConvertTo-Json -Depth 10
[IO.File]::WriteAllText($settings, $out, (New-Object Text.UTF8Encoding $false))
Write-Host "Ajustes de SteamVR actualizados: $settings"

& $vrpathreg adddriver $driverDir
& $vrpathreg show
