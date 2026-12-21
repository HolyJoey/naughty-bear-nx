@echo off
rem Builds Naughty Bear for the Switch from YOUR OWN copy of the game (Windows).
rem Usage: build_pack.bat "C:\path\to\Naughty Bear.iso"   (or drag the file onto this script)
rem The "switch" folder for your SD card appears next to this script.
setlocal
if "%~1"=="" (
  echo Pass your copy of the game: build_pack.bat "C:\path\to\Naughty Bear.iso"
  pause
  exit /b 1
)
set "GAME=%~f1"
cd /d "%~dp0"
where py >nul 2>nul && (set "PY=py -3") || (set "PY=python")
%PY% --version >nul 2>nul || (
  echo Python 3 is needed: https://www.python.org/downloads/
  pause
  exit /b 1
)
%PY% builder\build_pack.py "%GAME%" --out .
if errorlevel 1 (
  echo Building failed.
  pause
  exit /b 1
)
pause
