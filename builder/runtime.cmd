@echo off
setlocal EnableExtensions DisableDelayedExpansion
rem Called by Build MSR.cmd only when no suitable Python is installed.
if not defined LOCALAPPDATA goto unavailable
if not defined cache goto unavailable
if not defined portable goto unavailable
if /i not "%PROCESSOR_ARCHITECTURE%"=="AMD64" if /i not "%PROCESSOR_ARCHITEW6432%"=="AMD64" goto unavailable
set "tools=%SystemRoot%\System32"
set "ps=%tools%\WindowsPowerShell\v1.0\powershell.exe"
if not exist "%tools%\curl.exe" goto unavailable
if not exist "%tools%\tar.exe" goto unavailable
if not exist "%ps%" goto unavailable
"%ps%" -NoLogo -NoProfile -STA -Command "Add-Type -AssemblyName System.Windows.Forms; if ([Windows.Forms.MessageBox]::Show('The builder needs Python 3.11 or newer. Download a verified portable copy from Astral on GitHub (22 MiB)? It stays in your user cache and does not change system Python.', 'MSR-3DS', 'OKCancel') -ne 'OK') { exit 2 }"
if errorlevel 2 exit /b 2
if errorlevel 1 goto unavailable
set "url=https://github.com/astral-sh/python-build-standalone/releases/download/20261215/cpython-3.13.18%%2B20261215-x86_64-pc-windows-msvc-install_only_stripped.tar.gz"
set "digest=8eeb270d51cc9cd544cb6c314719f170b251859b61016ec7915494d016ef5932"
set "stage=%cache%\.setup-%RANDOM%-%RANDOM%"
mkdir "%stage%" || goto unavailable
set "archive=%stage%\runtime.tar.gz"
echo Downloading portable Python for MSR-3DS...
"%tools%\curl.exe" -fLS --proto "=https" --proto-redir "=https" --max-filesize 33554432 --connect-timeout 20 --max-time 420 -o "%archive%" "%url%"
if errorlevel 1 goto cleanup
"%ps%" -NoLogo -NoProfile -Command "$ErrorActionPreference='Stop'; if ((Get-FileHash -LiteralPath $env:archive -Algorithm SHA256).Hash -ne $env:digest) { exit 1 }"
if errorlevel 1 goto cleanup
"%tools%\tar.exe" -xzf "%archive%" -C "%stage%"
if errorlevel 1 goto cleanup
if not exist "%stage%\python\python.exe" goto cleanup
if exist "%portable%" goto cleanup
move "%stage%\python" "%portable%" >nul
if errorlevel 1 goto cleanup
del /q "%archive%"
rmdir "%stage%"
exit /b 0
:cleanup
if exist "%archive%" del /q "%archive%"
rmdir "%stage%" 2>nul
:unavailable
echo Could not set up portable Python. Install 64-bit Python 3.11 or newer from python.org and try again.
exit /b 1
