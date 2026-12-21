@echo off
rem Vita-Wind Converter: double-click this
rem The first time it fetches uv (https://github.com/astral-sh/uv), a small program that brings a Python of its own and what
rem the converter needs. All of it stays in the folder .python beside this file; nothing is installed on the computer.
setlocal
cd /d "%~dp0"
set "KEEP=%~dp0.python"
set "UV=%KEEP%\uv-0.12.17.exe"
set "UV_CACHE_DIR=%KEEP%\cache"
set "UV_PYTHON_INSTALL_DIR=%KEEP%\python"
set "UV_PYTHON_PREFERENCE=only-managed"
set "UV_NO_CONFIG=1"
if not exist "%~dp0tools\converter\app.py" (
  echo Unzip the whole folder first: right-click the zip, Extract All, then open Windows.bat in the folder that makes.
  goto failed
)
if exist "%UV%" goto run

set "KIND=x86_64-pc-windows-msvc"
set "SUM=a252121d5b59398fcb137c6ea448176459a44010f33f67e0072305a637119ca7"
echo Getting the converter ready (once, about 100 MB to download)...
if not exist "%KEEP%" mkdir "%KEEP%"
if not exist "%KEEP%" (
  echo This folder can't be written to: move the converter somewhere else, such as the Desktop.
  goto failed
)
powershell -NoProfile -ExecutionPolicy Bypass -Command "$ErrorActionPreference='Stop'; $ProgressPreference='SilentlyContinue'; [Net.ServicePointManager]::SecurityProtocol='Tls12'; $z=Join-Path $env:KEEP 'uv.zip'; Invoke-WebRequest -UseBasicParsing -Uri ('https://github.com/astral-sh/uv/releases/download/0.12.17/uv-'+$env:KIND+'.zip') -OutFile $z; if ((Get-FileHash $z -Algorithm SHA256).Hash -ne $env:SUM) { throw 'What was fetched is not what it should be.' }; Expand-Archive -Force $z (Join-Path $env:KEEP 'uv'); Move-Item -Force (Join-Path $env:KEEP 'uv\uv.exe') $env:UV; Remove-Item -Recurse -Force $z, (Join-Path $env:KEEP 'uv')"
if not exist "%UV%" (
  echo It couldn't be fetched: is this computer online? Open this again to try once more.
  goto failed
)

:run
"%UV%" run --no-project --quiet --python 3.13 --with-requirements tools\converter\requirements.txt tools\converter\app.py %*
if not errorlevel 1 exit /b 0

:failed
echo.
pause
exit /b 1
