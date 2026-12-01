# Texturas do GameMaker 2022 ("2zoq" / "fioq")

**(verificado)** Nas 287 páginas, o decodificador consome exatamente o fluxo inteiro, e a imagem resultante sai correta em ordem RGBA.

## Contêiner no data.win
`"2zoq"` · largura u16 · altura u16 · tamanho descomprimido u32 · fluxo bzip2 (`BZh9…`) que contém o QOI.
O conversor tira o bzip2 e grava `out/pkg/tex/NNN.qoi` (o QOI cru).

## QOI do GameMaker (variante de rascunho antigo do QOI, não o QOI 1.0)
Cabeçalho de 12 bytes: `"fioq"` · largura u16 LE · altura u16 LE · tamanho dos dados u32 LE.
Estado inicial: `px = (0,0,0,255)`, `index[64]` zerado, `run = 0`. Para cada pixel: se `run > 0`, decrementa e repete `px`; senão, lê `b1`:

| máscara | tag | efeito |
|---|---|---|
| `b1 & 0xC0 == 0x00` | INDEX | `px = index[b1 & 63]` |
| `b1 & 0xE0 == 0x40` | RUN_8 | `run = b1 & 0x1F` |
| `b1 & 0xE0 == 0x60` | RUN_16 | `run = ((b1 & 0x1F) << 8 | b2) + 32` |
| `b1 & 0xC0 == 0x80` | DIFF_8 | r += ((b1>>4)&3)-2, g += ((b1>>2)&3)-2, b += (b1&3)-2 |
| `b1 & 0xE0 == 0xC0` | DIFF_16 | r += (b1&31)-16, g += (b2>>4)-8, b += (b2&15)-8 |
| `b1 & 0xF0 == 0xE0` | DIFF_24 | r += ((b1&15)<<1 \| b2>>7)-16, g += ((b2&0x7C)>>2)-16, b += ((b2&3)<<3 \| (b3&0xE0)>>5)-16, a += (b3&31)-16 |
| `b1 & 0xF0 == 0xF0` | COLOR | bits 8/4/2/1 de b1: lê r/g/b/a seguintes |

Depois de cada tag (inclusive run), `index[(r^g^b^a) & 63] = px`. Os pixels saem em RGBA.
