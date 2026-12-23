@echo off
rem Before a program is linked (CMakeLists.txt, Windows): if it is running, Windows lets nobody write its file, but it may
rem be renamed. The running one goes on as NAME.old-NUMBER, the new one gets the name and is there at the next start.
rem Usage: free_program.bat PATH_OF_THE_EXE
if not exist "%~1" exit /b 0
rem (what earlier builds left behind and nobody runs any more)
del /q "%~1.old-*" >nul 2>nul
2>nul (>>"%~1" (call )) && exit /b 0
ren "%~1" "%~nx1.old-%RANDOM%" >nul 2>nul && echo %~nx1 is running: it goes on, the new one is there at the next start.
exit /b 0
