@echo off
setlocal
cd /d "%~dp0"
if /i not "%VSCMD_ARG_TGT_ARCH%"=="x86" (
    for /f "usebackq delims=" %%I in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%I\VC\Auxiliary\Build\vcvars32.bat"
)
where cl >nul 2>&1
if errorlevel 1 (
    echo Microsoft C++ Build Tools with the x86 compiler are required.
    exit /b 1
)
if not exist build mkdir build
cl /nologo /std:c++17 /O2 /W4 /EHsc /MT /LD /DWIN32_LEAN_AND_MEAN /DNOMINMAX /Fobuild\ src\plugin.cpp src\upload.cpp /link /DEF:src\exports.def /OUT:build\Fastest-Attempt-Plugin.dll /IMPLIB:build\Fastest-Attempt-Plugin.lib bcrypt.lib winhttp.lib
exit /b %errorlevel%
