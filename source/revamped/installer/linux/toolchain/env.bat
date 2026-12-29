@echo off
cd /d X:\
set VC=X:\tools\VC\Tools\MSVC\14.44.35207
set SDK=X:\tools\Windows Kits\10
set V=10.0.26100.0
set PATH=%VC%\bin\Hostx64\x64;%SDK%\bin\%V%\x64;X:\qt\bin;X:\;%PATH%
set INCLUDE=%VC%\include;%VC%\atlmfc\include;%SDK%\Include\%V%\ucrt;%SDK%\Include\%V%\shared;%SDK%\Include\%V%\um;%SDK%\Include\%V%\winrt
set LIB=%VC%\lib\x64;%VC%\atlmfc\lib\x64;%SDK%\Lib\%V%\ucrt\x64;%SDK%\Lib\%V%\um\x64
set VCToolsInstallDir=%VC%\
set WindowsSdkDir=%SDK%\
set WindowsSDKVersion=%V%\
set VSCMD_ARG_TGT_ARCH=x64
set PreferredToolArchitecture=x64
set CL=/utf-8 /bigobj /experimental:deterministic /pathmap:X:/source/modorganizer=MO2_SOURCE /pathmap:X:/source/nxmhandler=NXM_SOURCE /pathmap:X:/source/upstream=MO2_UPSTREAM /pathmap:X:/=MO2_DEPS/ /pathmap:C:/users/steamuser=MO2_USER
set QT_QPA_PLATFORM=windows:fontengine=freetype
