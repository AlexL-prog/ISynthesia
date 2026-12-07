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

if not exist "build\obj\test_dsp" mkdir "build\obj\test_dsp"
if not exist "build\obj\test_chord" mkdir "build\obj\test_chord"
if not exist "build\obj\test_input_gui" mkdir "build\obj\test_input_gui"
if not exist "build\obj\test_practice_generator" mkdir "build\obj\test_practice_generator"
if not exist "build\obj\test_practice_session" mkdir "build\obj\test_practice_session"
if not exist "build\obj\test_practice_gui" mkdir "build\obj\test_practice_gui"
if not exist "build\bin" mkdir "build\bin"

if exist "third_party\sfizz\bin\*.dll" (
    copy /Y "third_party\sfizz\bin\*.dll" "build\bin\" >nul
    if errorlevel 1 goto :fail
)

set "CXXFLAGS=/nologo /std:c++17 /Zc:__cplusplus /utf-8 /EHsc /W4 /O2 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /DUNICODE /D_UNICODE /Isrc /Ithird_party\sfizz\include"
set "WINLIBS=user32.lib gdi32.lib d2d1.lib dwrite.lib ole32.lib uuid.lib winmm.lib avrt.lib"
set "SFIZZLIB=third_party\sfizz\lib\sfizz.lib"
set "MANIFEST_FLAGS=/MANIFEST:EMBED /MANIFESTINPUT:src\app\ISynthesia.manifest"

echo === Building test_dsp ===
cl %CXXFLAGS% ^
  src\dsp\Freeverb.cpp ^
  src\dsp\SfizzAdapter.cpp ^
  src\dsp\PianoEngine.cpp ^
  tests\test_dsp.cpp ^
  /Fo:build\obj\test_dsp\ ^
  /Fe:build\bin\test_dsp.exe ^
  /link /SUBSYSTEM:CONSOLE %MANIFEST_FLAGS% "%SFIZZLIB%"
if errorlevel 1 goto :fail

echo === Running test_dsp ===
build\bin\test_dsp.exe
if errorlevel 1 goto :fail

echo === Building test_chord ===
cl %CXXFLAGS% ^
  src\chord\ChordRecognizer.cpp ^
  tests\test_chord.cpp ^
  /Fo:build\obj\test_chord\ ^
  /Fe:build\bin\test_chord.exe ^
  /link /SUBSYSTEM:CONSOLE
if errorlevel 1 goto :fail

echo === Running test_chord ===
build\bin\test_chord.exe
if errorlevel 1 goto :fail

echo === Building test_input_gui ===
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
  tests\test_input_gui.cpp ^
  /Fo:build\obj\test_input_gui\ ^
  /Fe:build\bin\test_input_gui.exe ^
  /link /SUBSYSTEM:CONSOLE %MANIFEST_FLAGS% %WINLIBS% "%SFIZZLIB%"
if errorlevel 1 goto :fail

echo === Running test_input_gui ===
build\bin\test_input_gui.exe
if errorlevel 1 goto :fail

if exist "tests\test_acceptance.cpp" (
    if not exist "build\obj\test_acceptance" mkdir "build\obj\test_acceptance"
    echo === Building test_acceptance ===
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
      tests\test_acceptance.cpp ^
      /Fo:build\obj\test_acceptance\ ^
      /Fe:build\bin\test_acceptance.exe ^
      /link /SUBSYSTEM:CONSOLE %MANIFEST_FLAGS% %WINLIBS% "%SFIZZLIB%"
    if errorlevel 1 goto :fail

    echo === Running test_acceptance ===
    build\bin\test_acceptance.exe
    if errorlevel 1 goto :fail
)

echo === Building test_practice_generator ===
cl %CXXFLAGS% ^
  src\practice\MusicTheory.cpp ^
  src\practice\AnimeProgressionGenerator.cpp ^
  tests\test_practice_generator.cpp ^
  /Fo:build\obj\test_practice_generator\ ^
  /Fe:build\bin\test_practice_generator.exe ^
  /link /SUBSYSTEM:CONSOLE
if errorlevel 1 goto :fail

echo === Running test_practice_generator ===
build\bin\test_practice_generator.exe
if errorlevel 1 goto :fail

echo === Building test_practice_session ===
cl %CXXFLAGS% ^
  src\practice\MusicTheory.cpp ^
  src\practice\AnimeProgressionGenerator.cpp ^
  src\practice\PracticeSession.cpp ^
  tests\test_practice_session.cpp ^
  /Fo:build\obj\test_practice_session\ ^
  /Fe:build\bin\test_practice_session.exe ^
  /link /SUBSYSTEM:CONSOLE
if errorlevel 1 goto :fail

echo === Running test_practice_session ===
build\bin\test_practice_session.exe
if errorlevel 1 goto :fail

echo === Building test_practice_gui ===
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
  tests\test_practice_gui.cpp ^
  /Fo:build\obj\test_practice_gui\ ^
  /Fe:build\bin\test_practice_gui.exe ^
  /link /SUBSYSTEM:CONSOLE %MANIFEST_FLAGS% %WINLIBS% "%SFIZZLIB%"
if errorlevel 1 goto :fail

echo === Running test_practice_gui ===
build\bin\test_practice_gui.exe
if errorlevel 1 goto :fail

echo [OK] All test suites passed.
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
echo [ERROR] Test run failed.
popd
exit /b 1
