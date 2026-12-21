@echo off
rem Abre Cardboard Racing VR, el seguimiento de manos y SteamVR, en ese orden.
"%SystemRoot%\System32\tasklist.exe" /fi "imagename eq CardboardRacingVR.exe" | "%SystemRoot%\System32\find.exe" /i "CardboardRacingVR.exe" >nul || start "" "%~dp0..\..\build\windows\desktop-app\Release\CardboardRacingVR.exe"
"%SystemRoot%\System32\netstat.exe" -ano | "%SystemRoot%\System32\find.exe" "127.0.0.1:47720" | "%SystemRoot%\System32\find.exe" "LISTENING" >nul || start "Seguimiento de manos" /min "%~dp0Iniciar seguimiento de manos.cmd"
"%SystemRoot%\System32\timeout.exe" /t 5 /nobreak >nul
"%SystemRoot%\System32\tasklist.exe" /fi "imagename eq vrserver.exe" | "%SystemRoot%\System32\find.exe" /i "vrserver.exe" >nul || start "" "%ProgramFiles(x86)%\Steam\steamapps\common\SteamVR\bin\win64\vrstartup.exe"
