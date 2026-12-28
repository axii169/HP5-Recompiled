@echo off
setlocal
set "KIT=%~dp0"
set "PATH=%KIT%runtime;%KIT%llvm\bin;%KIT%cmake\bin;%KIT%ninja;%SystemRoot%\System32;%SystemRoot%"
call "%KIT%msvc\setup_x64.bat"
set "CMAKE_PREFIX_PATH=%KIT%sdk"
set "TEMP=%CD%\temp"
set "TMP=%TEMP%"
if not exist temp mkdir temp
set "OPTION=-DHP5_PORTABLE=OFF"
if "%2"=="portable" set "OPTION=-DHP5_PORTABLE=ON"
cmake --preset win-amd64 -DCMAKE_FIND_USE_PACKAGE_REGISTRY=OFF -DCMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY=OFF %OPTION% || exit /b 1
cmake --build --preset win-amd64-release --parallel %1 || exit /b 1
mt.exe -nologo "-inputresource:hp5.exe;#1" -manifest "%KIT%utf8.manifest" "-outputresource:hp5.exe;#1" || exit /b 1
