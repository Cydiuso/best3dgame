@echo off
rem Baut best3dgame fuer Android (arm64) als APK und startet es auf dem angeschlossenen Handy.
rem Aufruf: build-android.bat [Release|Debug] [nur-bauen]
rem Braucht: Android SDK (%%ANDROID_HOME%% oder %%LOCALAPPDATA%%\Android\Sdk) mit ndk, build-tools, platforms;
rem          ein JDK (javac, keytool); CMake und Ninja (z. B. aus Visual Studio). Siehe android\README.md
setlocal
set CONFIG=%1
if "%CONFIG%"=="" set CONFIG=Release

set "SDK=%ANDROID_HOME%"
if "%SDK%"=="" set "SDK=%LOCALAPPDATA%\Android\Sdk"
if not exist "%SDK%\ndk" (
  echo Android SDK mit NDK nicht gefunden: %SDK%
  exit /b 1
)
rem Neuestes NDK
for /f "delims=" %%n in ('dir /b /ad /o:n "%SDK%\ndk"') do set "NDK=%SDK%\ndk\%%n"

rem Ninja: im PATH oder aus Visual Studio
where ninja >nul 2>nul
if errorlevel 1 (
  for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "PATH=%%i\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%%i\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%PATH%"
)

set "B=%~dp0build\android-%CONFIG%"
cmake -S "%~dp0." -B "%B%" -G Ninja -DCMAKE_BUILD_TYPE=%CONFIG% ^
  -DCMAKE_TOOLCHAIN_FILE="%NDK%\build\cmake\android.toolchain.cmake" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-33 ^
  -DVulkan_GLSLC_EXECUTABLE="%NDK%\shader-tools\windows-x86_64\glslc.exe" -DANDROID_SDK="%SDK%" || exit /b 1
cmake --build "%B%" --target apk || exit /b 1

if "%2"=="nur-bauen" exit /b 0
set "ADB=%SDK%\platform-tools\adb.exe"
"%ADB%" install -r "%B%\best3dgame.apk" || exit /b 1
"%ADB%" shell am start -n org.best3dgame.spiel/.B3dActivity || exit /b 1
echo.
echo Gestartet. Ausgaben: "%ADB%" logcat -s best3dgame SDL
