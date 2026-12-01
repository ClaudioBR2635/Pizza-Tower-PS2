# Áudio (M4)

O jogo usa a extensão `fmod_gms` (FMOD Studio 2.02.09) com eventos parametrizados.
As funções GML chegam a `runtime/builtins/bi_audio.c`, que só traduz argumentos para a
interface `aud_*` de `runtime/platform/platform.h`.

## Assinaturas (deduzidas das chamadas no bytecode)

| função | argumentos |
|---|---|
| `fmod_init` | (canais) |
| `fmod_bank_load` | (caminho, flags) — `working_directory + "sound/Desktop/X.bank"` |
| `fmod_bank_load_sample_data` | (caminho) |
| `fmod_event_one_shot` | (caminho do evento) |
| `fmod_event_one_shot_3d` | (caminho, x, y) |
| `fmod_event_create_instance` | (caminho) → instância |
| `fmod_event_instance_play` | (instância) — um ponto do jogo passa (caminho, x, y) por engano; vira no-op |
| `fmod_event_instance_stop` | (instância, imediato) |
| `fmod_event_instance_set_parameter` | (instância, nome, valor, ignorar seek) |
| `fmod_event_instance_set_3d_attributes` | (instância, x, y) |
| `fmod_set_parameter` / `fmod_get_parameter` | parâmetros globais (nome, valor, ignorar seek) |
| `fmod_set_listener_attributes` | (índice, x, y) |

Coordenadas 3D: posição `(x, y, 0)`, forward `(0,0,1)`, up `(0,1,0)` (suposição; o pan
esquerda/direita só depende de x).

## PC

`runtime/platform/sdl2/audio_fmod.c` carrega `fmod.dll` e `fmodstudio.dll` **da instalação do
usuário** (caminho em `out/pkg/pc_gamedir.txt`, gravado pelo conversor) e lê os `.bank` de lá.
Nada do FMOD é distribuído. Sem a DLL, o jogo roda mudo. No `--headless` a saída é muda, mas os
eventos rodam. `PT_AUDIO_LOG=1` loga cada evento novo e cada música que começa.

## PS3: mini-engine (runtime/audio/aengine.c)

O formato interno dos `.bank` (timelines, regiões de loop, transições) não é documentado. Em vez de
interpretá-lo, o conversor **renderiza cada evento offline com o FMOD do próprio usuário** e a
engine toca o resultado:

1. `tools/audioconv` (C, PC): `list` (eventos, timeline, one-shot, 3D, parâmetros), `render`
   (saída `WAVWRITER_NRT` a 32 kHz: mistura por update, sem tempo real, ~170x mais rápido que o
   tempo real) e `encode` (IMA-ADPCM em blocos, formato PTA1 descrito no fonte).
   Sons com 6 s ou mais (música, ambientes) saem em **PTV1**: o mesmo cabeçalho de 32 bytes
   seguido de um stream Ogg Vorbis (libvorbis, VBR q0.2, ~80 kbps em 32 kHz), ~3x menor que o
   ADPCM. No runtime cada voz abre um decodificador `stb_vorbis` sobre o arquivo em memória e
   decodifica blocos de 1024 quadros; seek só em loop, troca de variante ou `set_timeline`
   (o seek do stb cai na amostra exata: `tools/tests/vorbis_seek_test.c`). O decodificador é
   aberto fora do lock do mixer (a voz toca silêncio por alguns ms até ele ficar pronto).
   Dependências (fora do git, em `_deps/vorbis`): libogg 1.3.5 e libvorbis 1.3.7 (BSD,
   downloads.xiph.org) para o encoder; `stb_vorbis.c` (domínio público) para o runtime.
2. `tools/audioconv/loopfind.py`: o render passa do fim da região de loop; depois do fim o FMOD
   volta ao começo, então x[E+k] == x[S+k]. Correlação por FFT acha o comprimento, um refino acha
   S exato. Ex.: `music/w1/entrance` = 52,5 s de introdução + loop de 322 s.
3. `tools/audioconv/build_audio.py`: para cada evento renderiza as variantes de `state`
   (0..3 em música, 0..5 em SFX; descarta mudas e repetidas), recorta introdução + uma volta do
   loop e grava `out/pkg/audio/NNNN.pta` + `index.tsv`. ~460 s para os 621 eventos.

A engine (independente de plataforma; saída por `plat_audio_open`: SDL no PC, libaudio no PS3)
mistura até 64 vozes a 48 kHz, troca de variante quando o jogo muda `state` (mantendo a posição),
abafa a música com `musicmuffle` (passa-baixa) e abaixa com `pillarfade`. 3D: a extensão original
passa (x, y, 0) em pixels direto para o FMOD, com forward (0,0,1) e up (0,1,0) (lido da
`fmod-gamemaker.dll`, igual ao backend do PC). Medindo com `audioconv render ... @x=N` (fonte a N px
do ouvinte), o FMOD atenua de forma quadrática de ~65 a ~1330 px e o pan é forte (a 400 px à
direita o canal esquerdo fica com ~40% do direito); a engine usa esse modelo.

Testar no PC com a mesma engine do PS3: `tools/build_pc.bat engine` gera `build/pc_engine/ptrun.exe`;
`PT_AUDIO_WAV=arquivo.wav` grava a mistura (útil no `--headless`).

Limitações conhecidas: outros parâmetros (`isnoise`, `swapmode`...) ficam no padrão; a troca de
`state` é imediata (o FMOD espera o ponto de transição da música); parâmetros globais ignorados.
