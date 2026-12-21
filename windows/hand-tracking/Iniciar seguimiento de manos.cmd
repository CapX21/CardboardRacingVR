@echo off
title Seguimiento de manos - Cardboard Racing VR
cd /d "%~dp0"
set "PATH=%ProgramFiles%\nodejs;%PATH%"
node server.js %*
pause
