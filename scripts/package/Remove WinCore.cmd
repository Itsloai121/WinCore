@echo off
rem Puts back everything WinCore changed in Windows and removes it. Your settings are kept unless you add --settings.
"%~dp0program\wincore-cli.exe" uninstall %*
echo.
pause
