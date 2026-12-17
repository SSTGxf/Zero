@echo off
setlocal
cd /d "%~dp0"
if defined VSCMD_ARG_TGT_ARCH if /i "%VSCMD_ARG_TGT_ARCH%"=="x64" goto compile
for /f "usebackq tokens=*" %%v in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%v"
if not defined VSROOT (echo Install Visual Studio C++ x64 Build Tools. & exit /b 1)
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" || exit /b 1
:compile
if not exist build mkdir build
pushd build
set "FLAGS=/nologo /std:c++20 /EHsc /O2 /MT /W4 /WX /c"
cl %FLAGS% ..\rt_main.cpp || exit /b 1
fxc /nologo /T cs_5_0 /E main /O3 /Fh rt_shader.h /Vn zero_shader ..\rt_gpu.hlsl || exit /b 1
fxc /nologo /T cs_5_0 /E main /O3 /D GROUP_Y=16 /D GROUP_LEAVES=1 /Fh fermi_shader.h /Vn fermi_shader ..\rt_gpu.hlsl || exit /b 1
cl %FLAGS% /DZERO_GPU /arch:AVX2 ..\rt.cpp || exit /b 1
link /nologo rt_main.obj rt.obj user32.lib gdi32.lib /out:zero-gpu.exe || exit /b 1
popd
echo Built build\zero-gpu.exe
