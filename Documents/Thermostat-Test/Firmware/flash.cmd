@echo off
rem Double-click to flash the thermostat firmware with a J-Link (no J-Flash needed).
rem Extra arguments are passed through, e.g.  flash.cmd -Count 3
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0flash.ps1" %*
echo.
pause
