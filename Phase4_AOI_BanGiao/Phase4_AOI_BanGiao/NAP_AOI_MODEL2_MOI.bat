@echo off
cd /d "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0SourceCode\tools\flash_aoi_model2.ps1" %*
if errorlevel 1 exit /b 1
pause
