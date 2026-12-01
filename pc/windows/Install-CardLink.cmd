@echo off
rem CardLink for Windows: creates the "CardLink" shortcut / legt die Verknuepfung "CardLink" an
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0Install-CardLink.ps1" %*
echo.
pause
