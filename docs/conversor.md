# Conversor de dados (para quem só quer jogar)

O port segue o modelo "traga sua cópia": o `ptrun.pkg` (o runtime) não tem nada do jogo. Cada
pessoa gera os dados a partir da **própria** instalação do Pizza Tower (Steam), com o conversor:

1. Instale o Pizza Tower pela Steam no PC (Windows).
2. Abra `ConversorPizzaTowerPS3.exe`. Ele acha o jogo nas bibliotecas da Steam (ou escolha a
   pasta) e confere se é a versão suportada.
3. Clique em **Converter**. Leva de 20 a 40 minutos num PC fraco (a maior parte é o áudio) e
   precisa de ~9 GB livres durante a conversão. No fim sobra só o `PizzaTower-PS3.zip` (~3,6 GB).
4. Copie o `.zip` para o PS3 (pendrive FAT32 ou HD) e escolha-o no seletor ao abrir o jogo.

O `.zip` contém dados do jogo: é para uso próprio, **não compartilhe**. O conversor e o `ptrun.pkg`
não têm nada do jogo e podem ser distribuídos (GPL-3.0-or-later, ver LICENSE).

O Windows pode avisar que o programa não é conhecido (não é assinado digitalmente): "Mais
informações" → "Executar assim mesmo".

## O que ele faz

As mesmas etapas dos scripts de `tools/`, chamadas como funções (`tools/conversor/conversor.py`):

| etapa | o quê | código |
|---|---|---|
| 1 | `data.win` → `game.ptp` big-endian, texturas QOI, shaders, textos de idioma | `tools/converter/build_pkg.py` |
| 2 | texturas → DXT5 (formato da RSX) | `texconv.exe` (`tools/texconv`) |
| 3 | cada evento do FMOD renderizado com o FMOD da própria instalação → IMA-ADPCM | `audioconv.exe` + `tools/audioconv/build_audio.py` |
| 4 | tudo num `.zip` sem compressão | `tools/make_zip.py` |

Tudo vai também para `conversor.log`, na pasta de saída. Sem janela:
`ConversorPizzaTowerPS3.exe --sem-janela [--game PASTA] [--out PASTA] [--manter-pasta]`.

## Gerar o conversor (desenvolvimento)

    tools\conversor\build.bat

Cria um ambiente Python isolado em `_deps\venv_conv` com o PyInstaller e gera
`build\conversor\ConversorPizzaTowerPS3\` (pasta com o `.exe`, ~57 MB: Python, numpy, Tk e os dois
conversores em C, ligados estaticamente). É uma pasta (onedir) e não um `.exe` único, para não
extrair nada na pasta temporária do sistema a cada execução.

O mesmo script monta a release em `build\release\PizzaTowerPS3-runtime\` (+ `.zip`): o conversor,
o `ptrun.pkg` (o de `build\ps3`, com a arte do XMB de `out\xmb` se houver; `PT_PKG=...` escolhe
outro, ex. o de `make -f Makefile.ps3 publico`, sem arte), `LEIA-ME.txt` (instruções para quem
baixa, em `tools\conversor\LEIA-ME.txt`) e a licença.

O compilador C é achado pelo `tools\vcvars.bat` (variável `VCVARS` ou o `vswhere` do Visual
Studio); o jogo, pelo `tools\gamedir.py` (`--game`, variável `PT_GAME_DIR` ou a Steam).
