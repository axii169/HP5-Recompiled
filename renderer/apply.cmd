@echo off
setlocal
if "%~1"=="" (
    echo Usage: renderer\apply.cmd path-to-rexglue-sdk
    exit /b 2
)
set "SDK=%~f1"
set "BASE=0834472ee354e10b90555019c89a921dc14369f0"
set "GPU=%SDK%\src\gpu\xenos"
set "SMAA=%GPU%\shaders\smaa"
set "PATCH=%~dp0rexglue-0.13.1.patch"
set "REV="
for /f %%V in ('git -C "%SDK%" rev-parse --verify HEAD') do set "REV=%%V"
if not "%REV%"=="%BASE%" (
    echo Expected a checkout of ReXGlue v0.13.1 at %BASE%.
    exit /b 1
)
if not exist "%GPU%\d3d12\command_processor.cpp" exit /b 1
git -C "%SDK%" apply --reverse --check "%PATCH%" 2>nul && goto files
git -C "%SDK%" apply --check "%PATCH%" || exit /b 1
git -C "%SDK%" apply "%PATCH%" || exit /b 1
:files
set "TOAST=%~dp0quiet-toasts.patch"
git -C "%SDK%" apply --reverse --check "%TOAST%" 2>nul && goto shaders
git -C "%SDK%" apply --check "%TOAST%" || exit /b 1
git -C "%SDK%" apply "%TOAST%" || exit /b 1
:shaders
if not exist "%SMAA%\Textures" mkdir "%SMAA%\Textures" || exit /b 1
copy /y "%~dp0hp5_*" "%GPU%\d3d12\" >nul || exit /b 1
for %%F in (SMAA.hlsl smaa_swap.hlsl smaa_edges.inc smaa_weights.inc smaa_blend.inc d3d12_smaa.inc) do (
    copy /y "%~dp0%%F" "%SMAA%\" >nul || exit /b 1
)
for %%F in (AreaTex.h SearchTex.h) do (
    copy /y "%~dp0%%F" "%SMAA%\Textures\" >nul || exit /b 1
)
echo HP5 patches applied to "%SDK%".
