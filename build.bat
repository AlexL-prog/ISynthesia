@echo off
setlocal
chcp 65001 >nul
pushd "%~dp0"

call :setup_msvc
if errorlevel 1 goto :fail

if not exist "third_party\sfizz\include\sfizz.h" (
    echo [ERROR] Missing third_party\sfizz\include\sfizz.h. Run: powershell -ExecutionPolicy Bypass -File scripts\fetch_deps.ps1
    goto :fail
)
if not exist "third_party\sfizz\lib\sfizz.lib" (
    echo [ERROR] Missing third_party\sfizz\lib\sfizz.lib. Run: powershell -ExecutionPolicy Bypass -File scripts\fetch_deps.ps1
    goto :fail
)

if not exist "build\obj\app" mkdir "build\obj\app"
if not exist "build\bin" mkdir "build\bin"

if exist "third_party\sfizz\bin\*.dll" (
    copy /Y "third_party\sfizz\bin\*.dll" "build\bin\" >nul
    if errorlevel 1 goto :fail
)

set "CXXFLAGS=/nologo /std:c++17 /Zc:__cplusplus /utf-8 /EHsc /W4 /O2 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /DUNICODE /D_UNICODE /Isrc /Ithird_party\sfizz\include"
set "WINLIBS=user32.lib gdi32.lib d2d1.lib dwrite.lib ole32.lib uuid.lib winmm.lib avrt.lib"
set "SFIZZLIB=third_party\sfizz\lib\sfizz.lib"
set "MANIFEST_FLAGS=/MANIFEST:EMBED /MANIFESTINPUT:src\app\ISynthesia.manifest"

cl %CXXFLAGS% ^
  src\dsp\Freeverb.cpp ^
  src\dsp\SfizzAdapter.cpp ^
  src\dsp\PianoEngine.cpp ^
  src\chord\ChordRecognizer.cpp ^
  src\input\KeyboardPianoController.cpp ^
  src\audio\WasapiAudioBackend.cpp ^
  src\audio\WaveOutAudioBackend.cpp ^
  src\practice\MusicTheory.cpp ^
  src\practice\AnimeProgressionGenerator.cpp ^
  src\practice\PracticeSession.cpp ^
  src\gui\PianoLayout.cpp ^
  src\gui\ControlPanelLayout.cpp ^
  src\gui\PracticeLayout.cpp ^
  src\gui\GrandStaffRenderer.cpp ^
  src\gui\MainWindow.cpp ^
  src\app\AppController.cpp ^
  src\app\main.cpp ^
  /Fo:build\obj\app\ ^
  /Fe:build\bin\ISynthesia.exe ^
  /link /SUBSYSTEM:WINDOWS %MANIFEST_FLAGS% %WINLIBS% "%SFIZZLIB%"

if errorlevel 1 goto :fail

echo [OK] Built build\bin\ISynthesia.exe
popd
exit /b 0

:setup_msvc
where cl >nul 2>nul
if not errorlevel 1 exit /b 0

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" (
    for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -products * -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
        if exist "%%i\VC\Auxiliary\Build\vcvars64.bat" (
            call "%%i\VC\Auxiliary\Build\vcvars64.bat" >nul
            if not errorlevel 1 exit /b 0
        )
    )
)

if exist "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat" (
    call "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
    if not errorlevel 1 exit /b 0
)
if exist "C:\Program Files\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" (
    call "C:\Program Files\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
    if not errorlevel 1 exit /b 0
)
if exist "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" (
    call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
    if not errorlevel 1 exit /b 0
)

echo [ERROR] Could not locate MSVC cl.exe or vcvars64.bat.
exit /b 1

:fail
echo [ERROR] Build failed.
popd
exit /b 1
