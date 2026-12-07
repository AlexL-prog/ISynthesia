@echo off
setlocal
chcp 65001 >nul
pushd "%~dp0"

if not exist "build\bin\ISynthesia.exe" (
    call build.bat
    if errorlevel 1 (
        popd
        exit /b 1
    )
)

start "" "build\bin\ISynthesia.exe" %*
popd
exit /b 0
