@echo off
rem SPDX-License-Identifier: GPL-3.0-or-later
rem Gera o conversor com janela (build\conversor\ConversorPizzaTowerPS3\ConversorPizzaTowerPS3.exe)
rem com o PyInstaller de um ambiente Python isolado em _deps\venv_conv. Nada vai para o C:.
rem O resultado não tem nada do jogo: pode ser distribuído (GPLv3) junto com o ptrun.pkg.
setlocal
set ROOT=%~dp0..\..
set VENV=%ROOT%\_deps\venv_conv
set TEMP=%ROOT%\_deps\tmp
set TMP=%ROOT%\_deps\tmp
set PIP_CACHE_DIR=%ROOT%\_deps\tmp\pipcache
set PYINSTALLER_CONFIG_DIR=%ROOT%\_deps\tmp\pyicfg
if not exist "%TEMP%" mkdir "%TEMP%"

if not exist "%VENV%\Scripts\python.exe" (
  python -m venv "%VENV%" || exit /b 1
  "%VENV%\Scripts\python.exe" -m pip install --quiet pyinstaller numpy || exit /b 1
)
if not exist "%ROOT%\build\tools\texconv.exe" call "%ROOT%\tools\texconv\build.bat" || exit /b 1
if not exist "%ROOT%\build\tools\audioconv.exe" call "%ROOT%\tools\audioconv\build.bat" || exit /b 1

"%VENV%\Scripts\python.exe" -m PyInstaller --noconfirm --clean --onedir --windowed ^
  --name ConversorPizzaTowerPS3 ^
  --distpath "%ROOT%\build\conversor" --workpath "%ROOT%\_deps\tmp\pyi" --specpath "%ROOT%\_deps\tmp\pyi" ^
  --paths "%ROOT%\tools" --paths "%ROOT%\tools\converter" --paths "%ROOT%\tools\audioconv" ^
  --add-binary "%ROOT%\build\tools\texconv.exe;tools" --add-binary "%ROOT%\build\tools\audioconv.exe;tools" ^
  --exclude-module matplotlib --exclude-module scipy --exclude-module pandas ^
  "%ROOT%\tools\conversor\conversor.py" || exit /b 1
copy /y "%ROOT%\LICENSE" "%ROOT%\build\conversor\ConversorPizzaTowerPS3\LICENSE.txt" >nul
copy /y "%ROOT%\THIRD_PARTY.txt" "%ROOT%\build\conversor\ConversorPizzaTowerPS3\THIRD_PARTY.txt" >nul
echo OK: build\conversor\ConversorPizzaTowerPS3\ConversorPizzaTowerPS3.exe

rem Pasta para publicar: conversor + ptrun.pkg + LEIA-ME + licença (e um .zip dela).
rem O ptrun.pkg da release é o normal (com a arte do XMB de out\xmb, se existir). Para um pkg sem
rem arte: make -f Makefile.ps3 publico, e defina PT_PKG=build\ps3\publico\ptrun.pkg antes deste script.
set REL=%ROOT%\build\release\PizzaTowerPS3-runtime
if exist "%ROOT%\build\release" rmdir /s /q "%ROOT%\build\release"
mkdir "%REL%"
xcopy /e /i /q "%ROOT%\build\conversor\ConversorPizzaTowerPS3" "%REL%\ConversorPizzaTowerPS3" >nul
copy /y "%ROOT%\tools\conversor\README.txt" "%REL%\README.txt" >nul
copy /y "%ROOT%\THIRD_PARTY.txt" "%REL%\THIRD_PARTY.txt" >nul
copy /y "%ROOT%\LICENSE" "%REL%\LICENSE.txt" >nul
if "%PT_PKG%"=="" set PT_PKG=%ROOT%\build\ps3\ptrun.pkg
if exist "%PT_PKG%" (copy /y "%PT_PKG%" "%REL%\ptrun.pkg" >nul) else (echo aviso: %PT_PKG% nao existe [make -f Makefile.ps3]; a release vai sem ele)
powershell -NoProfile -Command "Compress-Archive -Path '%REL%' -DestinationPath '%ROOT%\build\release\PizzaTowerPS3-runtime.zip' -Force" || exit /b 1
echo OK: build\release\PizzaTowerPS3-runtime.zip (para publicar)
