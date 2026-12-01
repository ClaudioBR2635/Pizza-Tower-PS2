# Bytecode GameMaker v17: notas de formato

Base: documentação pública da comunidade / UndertaleModTool. Os pontos marcados com **(verificado)** foram confirmados contra o data.win do Pizza Tower pelo `disasm.py --check-all`.

## Palavra de instrução (32 bits, little-endian)
```
31      24 23   20 19   16 15                0
[ opcode ][ tipo2 ][ tipo1 ][ operando de 16 bits ]
```
Tipos: `0 d`(double) `1 f`(float) `2 i`(int32) `3 l`(int64) `4 b`(bool) `5 v`(variável) `6 s`(string) `7 inst` `F e`(int16).

| opcode | mnemônico | observação |
|---|---|---|
| 07 | conv | tipo1 → tipo2 |
| 08–14 | mul div rem mod add sub and or xor neg not shl shr | binários usam tipo1/tipo2 |
| 15 | cmp | bits 8–15: 1 LT, 2 LTE, 3 EQ, 4 NEQ, 5 GTE, 6 GT |
| 45 | pop | operando de 4 bytes (ref. de variável); se tipo1 = `e`, é troca de pilha sem operando |
| 86 | dup | bits 0–7 = tamanho; bits 8–15 ≠ 0 = variante de troca (2.3) |
| 9C/9D/9E | ret / exit / popz | |
| B6/B7/B8 | b / bt / bf | desvio com sinal de 23 bits, em palavras, relativo à instrução |
| BA/BB | pushenv / popenv | `with`; popenv com 24 bits baixos = `0xF00000` → `popenv [drop]` |
| C0/C1/C2/C3/84 | push / pushloc / pushglb / pushbltn / pushi | operando extra conforme o tipo: d 8, f 4, i 4, l 8, b 4, v 4, s 4, e 0 |
| D9 | call | 16 bits baixos = argc; operando de 4 bytes = ref. de função |
| 99 | callv | 16 bits baixos = argc |
| FF | break | 16 bits baixos (com sinal) = sub-opcode estendido; tipo `i` traz operando de 4 bytes |

Sub-opcodes de `break`: -1 chkindex, -2 pushaf, -3 popaf, -4 pushac, -5 setowner, -6 isstaticok, -7 setstatic, -8 savearef, -9 restorearef, -10 chknullish, -11 pushref.

## Referências de variável
- Em push/pop do tipo `v`, os 16 bits baixos da palavra trazem a instância: -1 self, -2 other, -3 all, -4 noone, -5 global, -6 builtin, -7 local, -9 stacktop, -15 arg, -16 static; um valor ≥ 0 é o índice de um objeto.
- No operando de 4 bytes, os bits 24–31 (`& 0xF8`) indicam o tipo de referência: `0x00` array, `0x80` stacktop, `0xA0` normal, `0xE0` instance, `0x10`/`0x90` variantes de array 2.3.

## Cadeias de ocorrência (VARI / FUNC)
No arquivo, os 27 bits baixos do operando de cada ocorrência guardam a distância até a próxima ocorrência da mesma variável ou função. O runtime e o conversor resolvem isso uma vez só, percorrendo a cadeia a partir do primeiro endereço.
- **(verificado)** `VARI.first_address` aponta para a **instrução**.
- **(verificado)** `FUNC.first_address` aponta para o **operando**, ou seja, a instrução fica 4 bytes antes. As ocorrências de FUNC são `call.i` e `push.i` (referência a função, usada com `method`).
- **(verificado)** 140.019 ocorrências de variável e 36.588 de função, todas resolvidas.

## Entradas CODE (bytecode ≥ 15)
`nome(u32 ptr) · tamanho(u32) · locals(u16) · args(u16, bit 15 = flag) · offset relativo do bytecode(i32, relativo ao próprio campo) · offset dentro do blob(u32)`.
- **(verificado)** Funções anônimas e construtores (`gml_Script_anon_...`) são entradas **filhas** que compartilham o blob do pai, cada uma com o seu próprio início. São 645 blobs com filhas e 2.024 entradas filhas. O pai costuma pular o corpo delas com um `b` logo no início.
- **(verificado)** 10.684 blobs, 465.660 instruções; todo desvio cai em início de instrução.

## Pilha em bytes, `dup` e troca (verificado nos padrões do jogo)
A pilha do runner é medida em **bytes**: `v`/`s` ocupam 16, `d`/`l` 8, `i`/`b`/`f`/`e` 4 (`pushi.e` empilha um inteiro de 4 bytes).
- `dup.T n` (byte de troca = 0): duplica os `(n+1)·tam(T)` bytes do topo. Ex.: `dup.i 1` duplica instância + índice.
- `dup.T n m` (byte extra com bit 7 ligado; `m = (extra >> 3) & 0xF`): **troca**. Move os `n·tam(T)` bytes do topo para baixo dos `m·tam(T)` bytes seguintes.
  - `dup.v 1 1` (extra 0x88): `[X, A] → [A, X]`. Usado antes de `callv` para pôr o `self` acima dos argumentos.
  - `dup.i 4 6` (extra 0xB0): `[inst, idx, V, V] → [V, inst, idx, V]`. É o pós-incremento `a[i]++`.
- `callv.v n`: desempilha a função, depois o `self`, depois `n` argumentos.

## Arrays (2.3)
- `push.v [array]` desempilha o índice e depois a instância, e empilha `var[idx]`.
- `push.v [arraypushaf]` (0x10) faz o mesmo para leitura encadeada; `pushac`/`pushaf` desempilham o índice e depois o array, e empilham `array[idx]`.
- `push.v [arraypopaf]` (0x90) desempilha o índice e a instância, e empilha `var[idx]`, criando sub-array se faltar. Em seguida, `popaf` desempilha o índice, o array e o valor, e faz `array[idx] = valor`.
- `savearef`/`restorearef` não alteram a pilha; tratados como no-op (só seguram a referência).
- `setowner` desempilha um inteiro (id do dono) para o copy-on-write de arrays. O jogo emite 1.646 deles, o que indica COW ativo: escrever num array cujo dono difere do atual o copia primeiro.
- `isstaticok` empilha se as `static` da função atual já foram inicializadas; `setstatic` marca como inicializadas.
- `pop.v.T [array]`: desempilha o índice, a instância e depois o valor (o valor foi empilhado antes).
- `pop.i.T [array]` (tipo de destino `i`, 7 ocorrências): o valor está no **topo**; desempilha o valor, o índice e a instância. Gerado no pós-incremento depois do `dup` com troca.
- Instância `-9` (stacktop) empilhada antes de `push.v [stacktop]` ou `pushenv` significa: "a instância real é o próximo valor da pilha". Desempilha o `-9` e depois o alvo.
- **(verificado)** O desvio do `pushenv` aponta para o **próprio `popenv`**. Se o `with` não tem alvos, a execução continua na instrução seguinte ao `popenv`. O desvio do `popenv` aponta para o início do corpo.
- **(verificado)** Além de `[stacktop]` (ref 0x80), o tipo de **instância -9** com referência normal (`push.v stacktop.x`, sem colchetes) também tira o alvo da pilha. É usado em chamadas de método: `dup.v 0` seguido de `push.v stacktop.metodo` e `callv`.
- **(verificado)** O VARI tem entradas `argumentN` com `var_id >= 0` e instância -6, além das com `var_id = -6`. Variável built-in deve ser identificada **pelo nome** em todas as entradas. Errar isso fazia `argument1` ler o argumento 0.
