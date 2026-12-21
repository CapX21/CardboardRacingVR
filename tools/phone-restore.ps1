# Devuelve el Galaxy S24 a los ajustes que tenía antes de la sesión nocturna del 2026-11-30.
# Valores originales leídos con adb antes de cambiarlos:
#   global low_power = 1                 (Ahorro de energía activado)
#   secure refresh_rate_mode = 0         (Fluidez de movimiento: Estándar, 60 Hz)
#   global stay_on_while_plugged_in = 0  (la pantalla se apaga aunque esté conectado)
#   com.cardboardracing.vr no estaba en la lista blanca de optimización de batería
# Uso: powershell -ExecutionPolicy Bypass -File tools\phone-restore.ps1
$ErrorActionPreference = 'Continue'
$adb = Join-Path $env:LOCALAPPDATA 'Android\Sdk\platform-tools\adb.exe'
if (-not (Test-Path $adb)) { $adb = (Get-Command adb -ErrorAction Stop).Source }

& $adb shell svc power stayon false
& $adb shell settings put global low_power 1
& $adb shell settings put secure refresh_rate_mode 0
& $adb shell dumpsys deviceidle whitelist -com.cardboardracing.vr

Write-Host ("low_power=" + (& $adb shell settings get global low_power))
Write-Host ("refresh_rate_mode=" + (& $adb shell settings get secure refresh_rate_mode))
Write-Host ("stay_on_while_plugged_in=" + (& $adb shell settings get global stay_on_while_plugged_in))
Write-Host "Si el ahorro de energía no aparece activado en Ajustes, actívalo a mano desde el panel rápido."
