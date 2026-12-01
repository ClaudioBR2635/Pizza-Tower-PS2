# Pizza Tower for PS3

A GameMaker runtime (VM for bytecode 17) for the PlayStation 3, made with PSL1GHT. It runs the
original `data.win` of **Pizza Tower** (Steam) on a PS3 with HEN or CFW.

> **Bring your own copy.** This repository contains no assets, code or data from the game.
> The converter runs on your PC over **your** Steam installation and creates the data package
> that goes to the PS3.

## Playing (most people want this)

Download the latest release (`ptrun.pkg` + the converter) from the **Releases** page and follow
its `README.txt`. In short:

1. On a Windows PC with Pizza Tower installed from Steam, run `ConversorPizzaTowerPS3.exe` and
   click **Convert** (40-60 minutes). It creates `PizzaTower-PS3.zip` and can copy it to a FAT32
   USB drive.
2. Install `ptrun.pkg` on the PS3 (HEN or CFW).
3. Plug in the USB drive and open **Pizza Tower** from the XMB. The first time, it copies the data
   to the HDD by itself.

Requirements: PS3 with HEN or CFW, your own copy of Pizza Tower on Steam, a Windows PC, a FAT32 USB
drive with 1 GB free and about 1 GB free on the PS3 HDD.

## Reporting bugs

Please open an **Issue** with:
- what happened and where (level/room, what you were doing);
- the log: `/dev_hdd0/game/PZTW00001/USRDIR/runtime.log` (copy it with multiMAN/FTP);
- if the screen goes black or the game gets stuck, press **L3+R3** (click both sticks) before
  quitting: it writes the list of game objects to the log;
- for the red error screen, a photo of it (it shows the reason).

Only the current Steam version of the game is tested.

## Building from source

### Data (PC)
```
python tools/converter/build_pkg.py       # out/pkg: package + QOI textures + shaders
tools/texconv/build.bat                   # texture converter
build/tools/texconv.exe out/pkg/tex       # DXT5 textures for the PS3
tools/audioconv/build.bat                 # audio converter (libogg/libvorbis in _deps/vorbis)
python tools/audioconv/build_audio.py     # audio for the runtime's own sound engine
python tools/make_zip.py                  # out/PizzaTower-PS3.zip
```
`tools/conversor/build.bat` builds the end-user converter (PyInstaller) and the release folder.

### PC runtime (debugging)
```
tools/build_pc.bat                        # build/pc/ptrun.exe (SDL2 + OpenGL, MSVC)
build/pc/ptrun.exe                        # saves and log in out/save/
```
Variants: `tools/build_pc.bat engine` (the PS3 sound engine), `sdlren` (no OpenGL), `asan`.
Debug options: `--headless --frames N --shot F:file.bmp --press F:VK[:dur]`, and the environment
variables `PT_GOTO=room@frame`, `PT_WARP=obj@frame`, `PT_SET=obj.var=value@frame`,
`PT_WATCH=obj.var`, `PT_NOSHADERS=1` / `PT_SOFTPAL=1` (behave like the PS3), `PT_AUDIO_WAV=file.wav`.

### PS3
See [docs/ps3.md](docs/ps3.md). With the ps3toolchain/PSL1GHT installed:
`make -f Makefile.ps3` builds `build/ps3/ptrun.pkg` (`make PROFILE=1` adds a GML profiler to the log).

## Layout
```
tools/converter/   data.win parser, disassembler, package builder
tools/texconv/     textures -> DXT5
tools/audioconv/   FMOD events rendered offline -> ADPCM / Ogg Vorbis
tools/conversor/   end-user converter (Windows GUI)
runtime/core/      VM, instances, events, rooms, drawing, texture manager
runtime/builtins/  GameMaker built-in functions by family
runtime/audio/     sound engine that replaces FMOD
runtime/platform/  sdl2/ (PC) and ps3/ (RSX, libaudio, libpad)
docs/              formats and notes (mostly in Portuguese)
```

## License

GPL-3.0-or-later (see [LICENSE](LICENSE)). Third-party components: [THIRD_PARTY.txt](THIRD_PARTY.txt).
The data.win format was studied from community documentation and UndertaleModTool; no code from
it was copied.

Pizza Tower belongs to Tour De Pizza. This is an unofficial fan project, not affiliated with them.
The data package created by the converter contains game data: it is for your own use only, do not
share it.
