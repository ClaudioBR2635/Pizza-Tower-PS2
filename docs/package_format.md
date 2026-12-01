# Pacote convertido (`out/pkg/`)

Gerado por `tools/converter/build_pkg.py` a partir da cópia do usuário. **Nunca vai para o git.**

```
out/pkg/game.ptp            tabelas + bytecode (big-endian)
out/pkg/tex/NNN.qoi         páginas de textura em QOI do GameMaker (docs/texture_qoi.md)
out/pkg/datafiles/lang/...  arquivos de idioma copiados da instalação
```

## game.ptp
Cabeçalho: `"PTP1"` · versão u32 · nº de seções u32 · tabela `[tag(4) · offset u32 · tamanho u32]`.
Todos os inteiros são **big-endian** (o PS3 lê direto; no PC o runtime usa `runtime/core/be.h`).

| seção | conteúdo (registros em u32, salvo indicação) |
|---|---|
| `GEN ` | nome · largura · altura · fps (f32) · nº de rooms · ordem das rooms |
| `STR ` | n · offsets[n] · dados UTF-8 terminados em NUL (mesma ordem do STRG) |
| `VAR ` | n · nº de vars de instância · máx. locais · `[nome, tipo_instância, var_id]` |
| `FUN ` | n · `[nome, código]` (código = -1 → built-in, resolvida por nome no runtime) |
| `CODE` | n · `[nome, blob, offset_no_blob, (locais<<16 \| args)]` |
| `BLOB`/`BCOD` | blobs de bytecode **reescrito**: palavras BE; operandos de variável = `tipo_ref<<24 \| índice VAR`; `call` = índice FUN; `push.i` de função com bit `0x8000` e operando = índice FUN; double/int64 em BE |
| `SCPT`, `GLOB` | scripts `[nome, código]`; códigos de inicialização global |
| `OBJT` / `EVNT` | 39 palavras por objeto (nome, sprite, visível, managed, sólido, depth, persistente, pai, máscara, início[15], qtd[15]); eventos `[subtipo, código]` |
| `SPRT` / `FRAM` / `MASK` | 17 palavras por sprite; frames → índice TPAG; máscaras brutas (M3) |
| `TPAG` | 11×u16 + 2 bytes de padding |
| `BGND` / `TILE` | tilesets (11 palavras) e ids de tile |
| `TXTR` / `TGRP` | páginas `[w, h, grupo, bytes]`; grupos `[nome, n, páginas…]` |
| `ROOM` + `RVIW` `RINS` `RLAY` `RLID` `RASP` `RTIL` | rooms (15), views (14), instâncias (12), layers (24), ids de instância das layers, sprites de layer (11), dados de tile |
