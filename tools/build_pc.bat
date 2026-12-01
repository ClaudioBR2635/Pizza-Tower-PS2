@echo off
rem SPDX-License-Identifier: GPL-3.0-or-later
rem Compila o runtime de PC (SDL2) com o MSVC do D:. Nada é gravado no C:
rem (TEMP/TMP apontam para _deps\tmp dentro do projeto).
rem Uso: build_pc.bat          release em build\pc
rem      build_pc.bat asan     depuração com AddressSanitizer em build\pc_asan
rem      build_pc.bat engine   mini-engine de áudio (a do PS3) em vez do FMOD, em build\pc_engine
rem      build_pc.bat sdlren   backend SDL_Renderer (sem shaders) em build\pc_sdlren
setlocal
set ROOT=%~dp0..
set SDL=%ROOT%\_deps\sdl2_x\SDL2-2.30.9
set OUT=%ROOT%\build\pc
set CFLAGS=/O2 /Zi
if /i "%1"=="asan" set OUT=%ROOT%\build\pc_asan
if /i "%1"=="asan" set CFLAGS=/Od /Zi /fsanitize=address
set GFX=%ROOT%\runtime\platform\sdl2\gfx_gl.c
set GFXLIB=opengl32.lib
if /i "%1"=="sdlren" set OUT=%ROOT%\build\pc_sdlren
if /i "%1"=="sdlren" set GFX=%ROOT%\runtime\platform\sdl2\gfx_sdlren.c
if /i "%1"=="sdlren" set GFXLIB=
set AUDIO=%ROOT%\runtime\platform\sdl2\audio_fmod.c
if /i "%1"=="engine" set OUT=%ROOT%\build\pc_engine
if /i "%1"=="engine" set CFLAGS=%CFLAGS% /DPT_AENGINE
if /i "%1"=="engine" set AUDIO=%ROOT%\runtime\audio\aengine.c %ROOT%\runtime\audio\stb_vorbis_impl.c
rem PT_OUT=pasta: compila em outra pasta (ex.: com o ptrun.exe de build\pc aberto)
if not "%PT_OUT%"=="" set OUT=%PT_OUT%
set TEMP=%ROOT%\_deps\tmp
set TMP=%ROOT%\_deps\tmp
if not exist "%TEMP%" mkdir "%TEMP%"
if not exist "%OUT%\obj" mkdir "%OUT%\obj"

call "%~dp0vcvars.bat" || exit /b 1

set SRC=%ROOT%\runtime\core\value.c %ROOT%\runtime\core\names.c %ROOT%\runtime\core\pkg.c ^
 %ROOT%\runtime\core\inst.c %ROOT%\runtime\core\vm.c %ROOT%\runtime\core\game.c ^
 %ROOT%\runtime\core\draw.c %ROOT%\runtime\core\texmgr.c %ROOT%\runtime\core\json.c %ROOT%\runtime\core\softpal.c ^
 %ROOT%\runtime\core\vfs.c %ROOT%\runtime\core\inflate.c %ROOT%\runtime\core\picker.c %ROOT%\runtime\core\uitext.c %ROOT%\runtime\platform\file_stdio.c ^
 %ROOT%\runtime\builtins\registry.c %ROOT%\runtime\builtins\bi_core.c %ROOT%\runtime\builtins\bi_math.c ^
 %ROOT%\runtime\builtins\bi_string.c %ROOT%\runtime\builtins\bi_ds.c %ROOT%\runtime\builtins\bi_instance.c ^
 %ROOT%\runtime\builtins\bi_draw.c %ROOT%\runtime\builtins\bi_io.c %ROOT%\runtime\builtins\bi_audio.c %ROOT%\runtime\builtins\bi_stub.c ^
 %ROOT%\runtime\platform\sdl2\main_sdl2.c %ROOT%\runtime\platform\sdl2\prof_win.c %GFX% %AUDIO% %ROOT%\runtime\platform\sdl2\audio_sdl.c

cl /nologo /std:c11 %CFLAGS% /W3 /utf-8 /D_CRT_SECURE_NO_WARNINGS /I"%SDL%\include" /Fo"%OUT%\obj\\" /Fd"%OUT%\obj\\" /Fe"%OUT%\ptrun.exe" ^
 %SRC% /link /LIBPATH:"%SDL%\lib\x64" SDL2.lib %GFXLIB% dbghelp.lib winmm.lib psapi.lib /DEBUG /OPT:REF /SUBSYSTEM:CONSOLE || exit /b 1

copy /y "%SDL%\lib\x64\SDL2.dll" "%OUT%\" >nul
if /i "%1"=="asan" copy /y "%VCToolsInstallDir%bin\Hostx64\x64\clang_rt.asan_dynamic-x86_64.dll" "%OUT%\" >nul
echo OK: %OUT%\ptrun.exe
