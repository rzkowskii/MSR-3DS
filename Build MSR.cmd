@echo off
setlocal EnableExtensions DisableDelayedExpansion
title MSR-3DS Disc Builder
cd /d "%~dp0"
set "disc="
if not "%~1"=="" set disc="%~f1"
py -3 -I -B -c "import sys,ctypes,ssl;sys.exit(sys.version_info < (3,11) or sys.maxsize < 2**32)" >nul 2>&1
if not errorlevel 1 goto pylauncher
python -I -B -c "import sys,ctypes,ssl;sys.exit(sys.version_info < (3,11) or sys.maxsize < 2**32)" >nul 2>&1
if not errorlevel 1 goto python
set "cache=%LOCALAPPDATA%\MSR-3DS"
set "portable=%cache%\python-3.13.18-20261215-x64"
if exist "%portable%\python.exe" goto portable
call "%~dp0builder\runtime.cmd"
if errorlevel 2 exit /b 0
if errorlevel 1 goto failed
:portable
"%portable%\python.exe" -I -B -X utf8 "%~dp0build.py" --gui %disc%
goto done
:pylauncher
py -3 -I -B -X utf8 "%~dp0build.py" --gui %disc%
goto done
:python
python -I -B -X utf8 "%~dp0build.py" --gui %disc%
:done
if not errorlevel 1 exit /b 0
:failed
pause
exit /b 1
