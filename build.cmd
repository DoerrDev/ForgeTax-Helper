@echo off
setlocal
cd /d "%~dp0"
if /i not "%VSCMD_ARG_TGT_ARCH%"=="x64" (
    set "vswhere=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
    call :setup
    if errorlevel 1 exit /b 1
)
if not exist build mkdir build
cl /nologo /std:c++17 /EHsc /W4 /WX /O2 /MT /utf-8 /LD /Fo:build\ /Fe:build\ForgeOracle.dll oracle-helper.cpp /link user32.lib /MACHINE:X64
if errorlevel 1 exit /b 1
rc /nologo /fo build\trainer.res trainer.rc
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /EHsc /W4 /WX /O2 /MT /utf-8 /Fo:build\ /Fe:Trainer.exe trainer.cpp window.cpp i18n.cpp build\trainer.res /link bcrypt.lib gdiplus.lib gdi32.lib user32.lib dwmapi.lib shell32.lib /MACHINE:X64 /SUBSYSTEM:WINDOWS
exit /b %errorlevel%

:setup
if not exist "%vswhere%" (
    echo Visual Studio C++ Build Tools were not found.
    exit /b 1
)
for /f "usebackq delims=" %%I in (`"%vswhere%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "vsdir=%%I"
if not defined vsdir (
    echo Visual Studio C++ Build Tools were not found.
    exit /b 1
)
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
call "%vsdir%\VC\Auxiliary\Build\vcvars64.bat"
exit /b %errorlevel%
