# Estado do projeto (2026-11-15)

## Funciona (PC)

- O jogo roda da tela de carregamento à intro, menu, hub e fases, a ~5–9 ms por quadro no
  Pentium G620 (antes: 1–5 fps). Varredura das 849 rooms via `PT_GOTO` sem nenhum erro fatal.
- Gráficos em OpenGL 2.1 com os shaders do próprio jogo (GLSL 1.20 que o data.win traz):
  troca de paleta do Peppino, flashes etc. Blend igual ao GM.
- Áudio: FMOD Studio da instalação do usuário (fiel). Alternativa: mini-engine própria.
- Jogável com teclado ou controle (só com controle também, testado).

## PS3

- `build/ps3/ptrun.pkg` compila e empacota (RSX em modo safe, DXT5, áudio pela mini-engine
  com libaudio, libpad, XMB, log em `USRDIR/runtime.log`, tela vermelha em erro fatal).
- Testado sem o console: o núcleo roda em PowerPC64 big-endian no qemu (mesma sequência de
  rooms do PC, sem erros); pico de ~95 MB de RAM; o modo "sem shaders + DXT + softpal" foi
  simulado no PC (`PT_NOSHADERS=1 --dxt`) e renderiza certo.
- Rodou no console (superslim + HEN): abre, o seletor carrega o `.zip` (pendrive ou HD) e o jogo
  roda. Resolvido: tela preta depois do menu do botão PS (o estado fixo da RSX é reenviado a cada quadro).
- Dados: um `.zip` só, gerado pelo `ConversorPizzaTowerPS3.exe` (docs/conversor.md).

## Pendências conhecidas

- PS3: shaders do jogo em assembly NV40 (hit, afterimages, outline...), desempenho no Cell,
  ajustes que o primeiro teste no console mostrar.
- Áudio da mini-engine: só a variante de `state` muda; `isnoise`/`swapmode` no padrão; a
  troca de seção é imediata; atenuação 3D é uma suposição.
- `obj_tv` no menu principal mostra telas vazias (provavelmente surfaces que o menu deveria
  preencher; investigar).
- (resolvido) "linhas brancas" nos sprites: o QOI do GameMaker usa diferenças em complemento de dois.
- (resolvido) abertura: ordem com depth igual (a instância mais nova fica atrás), soco final, e
  atraso em relação à música (pré-carga de texturas do jogo + frames de recuperação).
- Áudio no PC: o `--headless` é mudo de propósito.
- Rooms de teste/editor do jogo (cortadas) geram erros de GML ao serem visitadas à força.
- (decidido) Código aberto, GPL-3.0-or-later (LICENSE, THIRD_PARTY.txt).
