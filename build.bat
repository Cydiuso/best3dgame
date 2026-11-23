@echo off
rem Builds best3dgame. Usage: build.bat [Release|Debug]   (default: Release)
setlocal
set CONFIG=%1
if "%CONFIG%"=="" set CONFIG=Release

for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set VSDIR=%%i
if not defined VSDIR (
  echo Visual Studio not found.
  exit /b 1
)
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1

cmake -S "%~dp0." -B "%~dp0build\%CONFIG%" -G Ninja -DCMAKE_BUILD_TYPE=%CONFIG% || exit /b 1
cmake --build "%~dp0build\%CONFIG%" || exit /b 1

rem Web interface for the server (tools/server-ui, not part of CMake). Without Node.js it is skipped,
rem the game does not need it.
set "SERVER_UI_BUILT=0"
where npm >nul 2>nul
if errorlevel 1 (
  echo.
  echo Note: npm not found - tools\server-ui is not built.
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
echo Done: build\%CONFIG%\best3dgame.exe (game)
echo         build\%CONFIG%\best3dgame_server.exe (dedicated server)
if "%SERVER_UI_BUILT%"=="1" echo         tools\server-ui\dist (server interface, start with npm start)
