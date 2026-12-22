@echo off
chcp 65001 >nul
title RealityDesk - Manos (cierra esta ventana para salir / close this window to quit)
if not exist "%~dp0app\node.exe" (
  echo Primero extrae el ZIP entero: clic derecho, "Extraer todo".
  echo Extract the whole ZIP first: right click, "Extract all".
  pause
  exit /b 1
)
cd /d "%~dp0app"
"%~dp0app\node.exe" server.js --hands-only %*
pause
