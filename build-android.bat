@echo off
rem Builds best3dgame for Android (arm64) as an APK and starts it on the connected phone.
rem Usage: build-android.bat [Release|Debug] [build-only]
rem Needs: Android SDK (%%ANDROID_HOME%% or %%LOCALAPPDATA%%\Android\Sdk) with ndk, build-tools, platforms;
rem        a JDK (javac, keytool); CMake and Ninja (e.g. from Visual Studio). See android\README.md
setlocal
set CONFIG=%1
if "%CONFIG%"=="" set CONFIG=Release

set "SDK=%ANDROID_HOME%"
if "%SDK%"=="" set "SDK=%LOCALAPPDATA%\Android\Sdk"
if not exist "%SDK%\ndk" (
  echo Android SDK with NDK not found: %SDK%
  exit /b 1
)
rem Newest NDK
for /f "delims=" %%n in ('dir /b /ad /o:n "%SDK%\ndk"') do set "NDK=%SDK%\ndk\%%n"

rem Ninja: in the PATH or from Visual Studio
where ninja >nul 2>nul
if errorlevel 1 (
  for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "PATH=%%i\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%%i\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%PATH%"
)

set "B=%~dp0build\android-%CONFIG%"
cmake -S "%~dp0." -B "%B%" -G Ninja -DCMAKE_BUILD_TYPE=%CONFIG% ^
  -DCMAKE_TOOLCHAIN_FILE="%NDK%\build\cmake\android.toolchain.cmake" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-33 ^
  -DVulkan_GLSLC_EXECUTABLE="%NDK%\shader-tools\windows-x86_64\glslc.exe" -DANDROID_SDK="%SDK%" || exit /b 1
cmake --build "%B%" --target apk || exit /b 1

if "%2"=="build-only" exit /b 0
set "ADB=%SDK%\platform-tools\adb.exe"
"%ADB%" install -r "%B%\best3dgame.apk" || exit /b 1
"%ADB%" shell am start -n org.best3dgame.game/.B3dActivity || exit /b 1
echo.
echo Started. Output: "%ADB%" logcat -s best3dgame SDL
