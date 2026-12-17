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
cl %FLAGS% ..\zero.cpp || exit /b 1
cl %FLAGS% /arch:AVX2 ..\vector.cpp ..\gemm.cpp || exit /b 1
ml64 /nologo /c ..\panel.asm || exit /b 1
link /nologo panel.obj zero.obj vector.obj gemm.obj /out:zero.exe || exit /b 1
popd
echo Built build\zero.exe
