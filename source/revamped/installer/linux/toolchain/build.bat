@echo off
call X:\env.bat
if errorlevel 1 exit /b 1
ninja.exe -f deps.ninja -j3
if errorlevel 1 exit /b 1
ninja.exe -f cross.ninja -j3 out/ModOrganizer.exe out/nxmhandler.exe
exit /b %errorlevel%
