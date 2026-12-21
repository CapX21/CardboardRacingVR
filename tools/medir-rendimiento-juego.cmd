@echo off
rem Mide el rendimiento de SteamVR mientras juegas (Assetto Corsa u otro juego VR) y guarda el resultado en
rem tests\measurements. Abrelo cuando quieras (antes o despues de SteamVR), entra a pista con coches de la IA y
rem conduce: mide 2 minutos despues de 20 s de margen para la carga.
chcp 65001 >nul
set "ROOT=%~dp0.."
for /f %%t in ('powershell -NoProfile -Command "Get-Date -Format yyyy-MM-dd_HHmm"') do set "TS=%%t"
set "OUT=%ROOT%\tests\measurements\%TS%-rendimiento-juego"
echo Esperando a SteamVR...
:esperar
"%SystemRoot%\System32\tasklist.exe" /fi "imagename eq vrserver.exe" | "%SystemRoot%\System32\find.exe" /i "vrserver.exe" >nul || (powershell -NoProfile -Command "Start-Sleep 3" & goto esperar)
echo SteamVR abierto. Entra a pista y conduce con trafico (espera hasta 10 minutos a que abras el juego).
powershell -NoProfile -Command "& '%ROOT%\build\windows\steamvr-driver\Release\crvr_frametiming.exe' --wait-app 600 --no-home --warmup 20 --seconds 120 --csv '%OUT%.csv' | Tee-Object -FilePath '%OUT%.txt'"
echo.
if exist "%OUT%.txt" (echo Resultado: %OUT%.txt) else (echo No se pudo medir. Si SteamVR se abrio desde Steam como administrador, abre este archivo con clic derecho, Ejecutar como administrador.)
pause
