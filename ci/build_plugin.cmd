@echo off
rem Builds evodrv\evodrv_plugin.c into build\evodrv.dll with MSVC x64.
rem Run from a normal cmd prompt (the script locates VS itself via vswhere).
setlocal
for %%i in ("%~dp0..") do set "ROOT=%%~fi"

set "VSWWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWWHERE%" (
  echo [evodrv] vswhere.exe not found
  exit /b 1
)

set "VSDIR="
for /f "usebackq tokens=*" %%i in (`"%VSWWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (
  echo [evodrv] Visual Studio with C++ x64 tools not found
  exit /b 1
)
echo [evodrv] using Visual Studio: %VSDIR%

call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 (
  echo [evodrv] vcvars64.bat failed
  exit /b 1
)

if not exist "%ROOT%\build" mkdir "%ROOT%\build"

cl /nologo /O2 /W3 /std:c11 /D_CRT_SECURE_NO_WARNINGS /I "%ROOT%\Cheat Engine\plugin" /I "%ROOT%\evodrv" /c "%ROOT%\evodrv\evodrv_plugin.c" /Fo:"%ROOT%\build\evodrv_plugin.obj"
if errorlevel 1 (
  echo [evodrv] compile failed
  exit /b 1
)

link /nologo /DLL /DEF:"%ROOT%\evodrv\evodrv_plugin.def" /OUT:"%ROOT%\build\evodrv.dll" "%ROOT%\build\evodrv_plugin.obj" "%ROOT%\Cheat Engine\plugin\lua53-64.lib" kernel32.lib
if errorlevel 1 (
  echo [evodrv] link failed
  exit /b 1
)

echo [evodrv] built %ROOT%\build\evodrv.dll
exit /b 0