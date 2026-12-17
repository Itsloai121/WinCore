@echo off
rem Installs WinCore for you only. It does not ask for administrator rights and downloads nothing.
"%~dp0program\wincore-cli.exe" install --start
echo.
pause
