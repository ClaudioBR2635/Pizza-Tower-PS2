# Semântica do GameMaker: suposições do runtime

Cada item marca se foi **verificado** no jogo ou é **suposição** a confirmar com teste.

## Loop de eventos (por frame) — `runtime/core/game.c`
1. transição de room pendente; 2. `xprevious/yprevious = x/y`; 3. Begin Step; 4. alarmes (decrementa; dispara ao chegar em 0 e volta a -1);
5. Step; 6. movimento (fricção, gravidade, `x += hspeed`); 7. *(colisões: M3)*; 8. End Step;
9. animação (`image_index += image_speed · velocidade_do_sprite`; Animation End ao dar a volta) — **suposição** quanto à posição;
10. desenho; 11. limpeza das instâncias destruídas.

## Desenho — verificado com o `obj_screensizer` do jogo
- O mundo é desenhado na **application_surface** (render target do tamanho da extensão das portas das views).
- **Pre Draw**, **Post Draw** e a **GUI** vão para o **back buffer** (960×540, depois escalado para a janela/720p).
- Se o jogo chama `application_surface_draw_enable(false)` (o Pizza Tower chama), ele mesmo desenha a application_surface no Post Draw. Senão o runtime a desenha com letterbox.
- Ordem: layers e instâncias ordenadas por depth decrescente; em empate, layer antes de instância, depois ordem de criação.

## Rooms — suposição baseada na documentação do GM
Por instância: pre-create da room → Pre Create → Create → creation code da instância. Depois: creation code da room → Game Start (só na primeira) → Room Start.
Instâncias persistentes sobrevivem à troca; rooms persistentes ainda não guardam estado.

## Valores
- Constantes inteiras (`pushi.e`, `push.i`) ficam int32 na pilha, mas viram **real** ao entrar numa variável (`typeof` = "number"). **Suposição.**
- Conversão real→int (índices) **trunca**. **Suposição.**
- Comparação de reais usa epsilon 0.00001. `div` trunca; `mod` = fmod.
- `bbox_left/top` arredondam; `bbox_right/bottom` = borda − 1. **Suposição**; colisão bit a bit no M3.

## Saves
`game_save_id`/saves → `out/save/` no PC (nunca `%LOCALAPPDATA%`, que fica no C:). No PS3: `/dev_hdd0/game/<TITLEID>/USRDIR/`.
`working_directory` → `out/pkg/datafiles/` (somente leitura).
