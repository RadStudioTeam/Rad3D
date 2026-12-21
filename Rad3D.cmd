@echo off
setlocal
set "PATH=%~dp0.deps\occt\Library\bin;%PATH%"
if not exist "%~dp0build\windows-x64\app\1.0.0\Release\Rad3D.exe" (
    echo Build Rad3D with scripts\windows.ps1 first.
    pause
    exit /b 1
)
start "Rad3D" "%~dp0build\windows-x64\app\1.0.0\Release\Rad3D.exe"
