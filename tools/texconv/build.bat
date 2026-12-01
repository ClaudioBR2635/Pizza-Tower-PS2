@echo off
rem SPDX-License-Identifier: GPL-3.0-or-later
rem Compila tools\texconv (PC). Saída em build\tools\texconv.exe. Nada vai para o C: (TEMP local).
setlocal
set ROOT=%~dp0..\..
set TEMP=%ROOT%\_deps\tmp
set TMP=%ROOT%\_deps\tmp
if not exist "%ROOT%\build\tools" mkdir "%ROOT%\build\tools"
call "%~dp0..\vcvars.bat" || exit /b 1
cl /nologo /O2 /W3 /utf-8 /D_CRT_SECURE_NO_WARNINGS /Fo"%ROOT%\build\tools\\" /Fe"%ROOT%\build\tools\texconv.exe" "%ROOT%\tools\texconv\texconv.c" || exit /b 1
echo OK: build\tools\texconv.exe
