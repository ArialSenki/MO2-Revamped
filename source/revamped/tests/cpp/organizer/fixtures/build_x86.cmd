@echo off
rem MO2 Revamped: builds the 32-bit stand-in game and proxy DLLs of importpatch_test (the x86 toolchain
rem needs a shell of its own):  build_x86.cmd <folder with fake_game.cpp and fake_proxy.cpp> <output folder>
rem Makes <output>\x86\game.exe, <output>\x86\d3d11.dll and <output>\x86\alt\d3d11.dll (returns 42).
if "%VSDEVCMD%"=="" set "VSDEVCMD=%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\Common7\Tools\VsDevCmd.bat"
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
call "%VSDEVCMD%" -no_logo -arch=x86 -host_arch=amd64 >nul
if errorlevel 1 exit /b 1
if not exist "%~2\x86\alt" mkdir "%~2\x86\alt"
cd /d "%~2\x86"
cl /nologo /LD /MD "%~1\fake_proxy.cpp" /Fe:d3d11.dll >nul || exit /b 1
cl /nologo /MD "%~1\fake_game.cpp" /Fe:game.exe d3d11.lib >nul || exit /b 1
cd alt
cl /nologo /LD /MD /DPROXY_RESULT=42 "%~1\fake_proxy.cpp" /Fe:d3d11.dll >nul || exit /b 1
