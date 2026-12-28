@echo off
setlocal
cd /d "%~dp0" || exit /b 1
if not exist out\temp mkdir out\temp
set "TEMP=%CD%\out\temp"
set "TMP=%TEMP%"
set "CXX=cl /nologo /utf-8 /std:c++20 /EHsc /O2 /MT /DUNICODE /D_UNICODE /Ilauncher"
%CXX% /Foout\prepare.obj prepare.cpp /Feout\prepare.exe || exit /b 1
set "MODE=game"
if /i "%~1"=="launcher" set "MODE=launcher"
if /i "%~1"=="portable" goto portable
out\prepare.exe %MODE% || exit /b 1
rc /nologo /fo out\launcher.res launcher\launcher.rc || exit /b 1
%CXX% /Foout\launcher.obj launcher\launcher.cpp out\launcher.res /Feout\HP5.Launcher.exe /link /SUBSYSTEM:WINDOWS || exit /b 1
if "%MODE%"=="launcher" exit /b 0
pushd out\project || exit /b 1
call ..\kit\build-game.cmd 8
set "RC=%ERRORLEVEL%"
popd
if not "%RC%"=="0" exit /b %RC%
copy /y out\project\hp5.exe out\game\hp5.exe >nul || exit /b 1
echo Build complete. See out\game and out\HP5.Launcher.exe.
exit /b 0

:portable
out\prepare.exe portable || exit /b 1
rc /nologo /fo out\portable\portable.res launcher\portable.rc || exit /b 1
%CXX% /Iout\portable /Foout\portable\portable.obj launcher\portable.cpp out\portable\portable.res /Feout\portable\HP5.Recompiled.exe /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /MANIFESTINPUT:launcher\utf8.manifest || exit /b 1
exit /b 0
