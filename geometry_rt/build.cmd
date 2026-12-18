@echo off
setlocal
cd /d "%~dp0"
if defined VSCMD_ARG_TGT_ARCH if /i "%VSCMD_ARG_TGT_ARCH%"=="x64" goto compile
for /f "usebackq tokens=*" %%v in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%v"
if not defined VSROOT (echo Install Visual Studio C++ x64 Build Tools. & exit /b 1)
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" || exit /b 1
:compile
if not exist ..\build mkdir ..\build
cl /nologo /std:c++20 /EHsc /O2 /MT /arch:AVX2 test.cpp /Fo..\build\geometry_test.obj /Fe..\build\zero-geometry-test.exe || exit /b 1
fxc /nologo /T cs_5_0 /E main /O3 /Fh ..\build\geometry_shader.h /Vn geometry_shader trace.hlsl || exit /b 1
cl /nologo /std:c++20 /EHsc /O2 /MT /arch:AVX2 d3d_test.cpp /Fo..\build\d3d_test.obj /Fe..\build\zero-d3d-capture-test.exe d3d11.lib dxgi.lib || exit /b 1
..\build\zero-geometry-test.exe ..\build\geometry-reflection.ppm || exit /b 1
..\build\zero-d3d-capture-test.exe || exit /b 1
