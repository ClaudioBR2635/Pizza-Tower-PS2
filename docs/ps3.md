# PS3 (M5)

## Compilar (no WSL, toolchain em /usr/local/ps3dev)

    make -f Makefile.ps3 -j2        # na pasta do projeto, num Linux/WSL com o PSL1GHT em /usr/local/ps3dev

Gera `build/ps3/ptrun.pkg` (e `.self`, `.fake.self`, `.elf`). O pacote **não tem nada do jogo**.

Artes do XMB (opcional): ponha `ICON0.PNG` (320x176, pode ter transparência) e `PIC1.PNG`
(1920x1080, fundo) em `out/xmb/` antes de compilar. São arte do jogo, então ficam fora do git;
sem elas o pacote usa o ícone padrão do PSL1GHT.

## Testar no console (HEN/CFW)

1. Instale `build/ps3/ptrun.pkg` pelo Package Manager do HEN (copie para a raiz de um pendrive
   ou para `/dev_hdd0/packages`).
2. Gere as texturas DXT5 (uma vez): `tools/texconv/build.bat` e depois
   `build/tools/texconv.exe out/pkg/tex` (cria `out/pkg/tex/NNN.dxt`, ~1 GB, em segundos).
   Gere também o áudio: `tools/audioconv/build.bat` e `python tools/audioconv/build_audio.py`
   (usa o FMOD da sua instalação; ~10 min). Depois junte tudo num arquivo só:
   `python tools/make_zip.py` gera **`out/PizzaTower-PS3.zip`** (~2,7 GB, sem compressão, ~1 min).
3. Copie o `.zip` para o PS3: pode ficar num **pendrive FAT32** ou no **HD** (qualquer pasta;
   pelo FTP do webMAN/multiMAN ou com o gerenciador de arquivos). O HD carrega mais rápido.
4. Abra "Pizza Tower (runtime GM)" no XMB. Na primeira vez abre o **seletor de dados**: navegue
   até o `.zip` com o direcional e aperte ✕ (○ volta). A escolha fica salva em
   `USRDIR/datapath.txt`; para trocar depois, **segure SELECT** enquanto o jogo abre.
   Também serve uma pasta com `game.ptp` (escolha "[ Usar esta pasta ]" dentro dela), um zip
   feito pelo Windows/7-Zip da pasta `pkg` (com compressão: funciona, mas carrega mais devagar)
   ou a pasta `USRDIR/pkg`, usada direto se existir.
5. Depois do teste, pegue **`/dev_hdd0/game/PZTW00001/USRDIR/runtime.log`** (o log é gravado a cada
   linha, então sobrevive a travamentos; a cada 5 s tem uma linha `[perf]` com ms por quadro).

Se a tela ficar **vermelha por 8 s** e voltar ao XMB, houve um erro fatal; o motivo está no
`runtime.log`.

Leitura dos dados: `runtime/core/vfs.c` lê de uma pasta ou de dentro do zip (store direto do
arquivo; deflate e zip64 suportados), sem extrair nada. O seletor (`runtime/core/picker.c`) é
desenhado pelo runtime com uma fonte bitmap própria; no PC, `ptrun --picker` mostra o mesmo
seletor e `ptrun --data arquivo.zip` roda direto do zip.

Controle: ✕ = A, ○ = B, ▢ = X, △ = Y, L1/R1, L2/R2, Start, Select, direcional e analógicos
(mapeados para as constantes `gp_*` do GameMaker). Saia pelo XMB (botão PS → Sair do jogo).

## Estado

- Modo "safe": sem os shaders do jogo. A troca de paleta (cores do Peppino e cia.) é feita por
  software (`runtime/core/softpal.c`): cada frame desenhado com o `shd_pal_swapper` vira uma
  cópia recolorida na CPU a partir das cores exatas do QOI. No PC: `PT_SOFTPAL=1` testa esse caminho.
- `shd_alphafix` (pré-multiplica a cor pelo alpha ao desenhar surfaces) é emulado pelo blend:
  (one, X) vira (src_alpha, X). Sem isso a tela inteira fica branca no modo sem shaders.
- Simular o PS3 inteiro no PC: `PT_NOSHADERS=1 build/pc/ptrun.exe --dxt` (sem shaders, DXT,
  softpal); áudio do PS3 com `build/pc_engine/ptrun.exe`.
- Som: mini-engine com os eventos pré-renderizados (`out/pkg/audio`, ver docs/audio.md).
- Texturas em DXT5 (`tools/texconv`, 4 MB por página 2048²) na memória da RSX, até 150 MB (LRU);
  o hub usa ~19 páginas por quadro (~76 MB). Sem os `.dxt`, cai para QOI→RGBA8 (16 MB por página).
- DXT5 não preserva as cores exatas (por isso a troca de paleta por software lê o QOI). No PC o
  padrão é RGBA (fiel); `ptrun --dxt` testa o caminho do PS3.
- Memória principal: o núcleo inteiro (pacote de 61 MB + VM + instâncias) chega ao hub com pico de
  ~95 MB de RSS no teste big-endian (qemu incluso), bem dentro dos 256 MB.
- Detalhes do renderer em `runtime/platform/ps3/gfx_rsx.c` (buffer de comandos próprio rebobinado
  por quadro, sync por label, liberações adiadas, log `rsx: TRAVOU` se a RSX parar por 3 s).

## Testar o núcleo em big-endian sem o console

O PS3 é big-endian; o PC é little-endian. `tools/ps3/test_be.sh` compila o núcleo para Linux
PowerPC64 big-endian (backend nulo, `runtime/platform/null/`) e roda no qemu-user. O compilador
cruzado e o qemu ficam extraídos em `_deps/ppc64` (pacotes `.deb` baixados com `apt-get download`
e abertos com `dpkg -x`, sem instalar nada no WSL):

    tools/ps3/test_be.sh --frames 600   # no Linux/WSL, na pasta do projeto

O log vai para `out/save_be/runtime.log`; compare a sequência de rooms e os erros com o PC.
