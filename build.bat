@echo off
rem Baut best3dgame. Aufruf: build.bat [Release|Debug]   (Standard: Release)
setlocal
set CONFIG=%1
if "%CONFIG%"=="" set CONFIG=Release

for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set VSDIR=%%i
if not defined VSDIR (
  echo Visual Studio nicht gefunden.
  exit /b 1
)
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1

cmake -S "%~dp0." -B "%~dp0build\%CONFIG%" -G Ninja -DCMAKE_BUILD_TYPE=%CONFIG% || exit /b 1
cmake --build "%~dp0build\%CONFIG%" || exit /b 1

rem Web-Oberflaeche fuer den Server (tools/server-ui, nicht Teil von CMake). Ohne Node.js wird sie uebersprungen,
rem das Spiel braucht sie nicht.
set "SERVER_UI_BUILT=0"
where npm >nul 2>nul
if errorlevel 1 (
  echo.
  echo Hinweis: npm nicht gefunden - tools\server-ui wird nicht gebaut.
) else (
  pushd "%~dp0tools\server-ui"
  if not exist node_modules (
    call npm install || (popd & exit /b 1)
  )
  call npm run build || (popd & exit /b 1)
  popd
  set "SERVER_UI_BUILT=1"
)

echo.
echo Fertig: build\%CONFIG%\best3dgame.exe (Spiel)
echo         build\%CONFIG%\best3dgame_server.exe (dedizierter Server)
if "%SERVER_UI_BUILT%"=="1" echo         tools\server-ui\dist (Server-Oberflaeche, starten mit npm start)
