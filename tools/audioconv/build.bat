@echo off
rem SPDX-License-Identifier: GPL-3.0-or-later
rem Compila tools\audioconv (PC). Saída em build\tools\audioconv.exe. Nada vai para o C: (TEMP local).
rem libogg/libvorbis (BSD) em _deps\vorbis, baixados de downloads.xiph.org (ver docs/audio.md).
setlocal enabledelayedexpansion
set ROOT=%~dp0..\..
set TEMP=%ROOT%\_deps\tmp
set TMP=%ROOT%\_deps\tmp
set OGG=%ROOT%\_deps\vorbis\libogg-1.3.5
set VOR=%ROOT%\_deps\vorbis\libvorbis-1.3.7
if not exist "%VOR%\lib\vorbisenc.c" (echo falta _deps\vorbis: baixe libogg-1.3.5 e libvorbis-1.3.7 & exit /b 1)
if not exist "%ROOT%\build\tools\vorbis" mkdir "%ROOT%\build\tools\vorbis"
call "%~dp0..\vcvars.bat" || exit /b 1
set VSRC="%OGG%\src\bitwise.c" "%OGG%\src\framing.c"
for %%f in (analysis bitrate block codebook envelope floor0 floor1 info lookup lpc lsp mapping0 mdct psy registry res0 sharedbook smallft synthesis vorbisenc window) do set VSRC=!VSRC! "%VOR%\lib\%%f.c"
cl /nologo /O2 /W3 /utf-8 /D_CRT_SECURE_NO_WARNINGS /wd4244 /wd4267 /wd4305 /wd4996 /I"%OGG%\include" /I"%VOR%\include" /I"%VOR%\lib" /Fo"%ROOT%\build\tools\vorbis\\" /Fe"%ROOT%\build\tools\audioconv.exe" "%ROOT%\tools\audioconv\audioconv.c" !VSRC! || exit /b 1
echo OK: build\tools\audioconv.exe
