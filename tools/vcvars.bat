@echo off
rem SPDX-License-Identifier: GPL-3.0-or-later
rem Prepara o compilador do Visual Studio (MSVC, x64) para os scripts de build.
rem Ordem: variável VCVARS (caminho do vcvars64.bat), depois o vswhere do instalador do VS.
if defined VCVARS goto found
set VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe
if not exist "%VSWHERE%" goto missing
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -find VC\Auxiliary\Build\vcvars64.bat`) do set VCVARS=%%i
if not defined VCVARS goto missing
:found
call "%VCVARS%" >nul
exit /b %errorlevel%
:missing
echo Visual Studio (C++ Build Tools) nao encontrado. Instale-o ou defina VCVARS com o caminho do vcvars64.bat.
exit /b 1
