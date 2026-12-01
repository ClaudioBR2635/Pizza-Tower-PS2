/* SPDX-License-Identifier: GPL-3.0-or-later
 * Seletor dos dados do jogo, mostrado antes de carregar o pacote: navega pelas pastas
 * (HD, pendrives...) com o controle ou o teclado e escolhe uma pasta com game.ptp ou um
 * .zip gerado por tools/make_zip.py. Usa só gfx_* e a entrada da plataforma, com uma fonte
 * bitmap própria (nada do jogo, que ainda não foi carregado). */
#ifndef PT_PICKER_H
#define PT_PICKER_H

/* Mostra o seletor começando na lista de raízes (as que não existem são escondidas).
 * Em caso de sucesso o caminho escolhido já está montado (vfs_mount) e é copiado para out.
 * frame_cb (opcional) é chamado a cada quadro antes do gfx_present.
 * Retorna 0 se pediram para fechar o programa. */
int picker_run(const char* const* roots, int nroots, const char* msg, char* out, int outlen, void (*frame_cb)(void));

/* Tela curta de abertura ("segure SELECT para trocar a pasta"); retorna 1 se SELECT (ou
 * Shift no teclado) foi segurado durante os quadros dados. */
int picker_splash(int frames, void (*frame_cb)(void));

/* Uma tela de aviso (ex.: "Carregando..."), um quadro só. */
void picker_message(const char* text, void (*frame_cb)(void));

/* Tela de progresso (ex.: copiando os dados para o HD): duas linhas de texto e uma barra. */
void picker_error(const char* msg, void (*frame_cb)(void));
void picker_progress(const char* line1, const char* line2, double frac, void (*frame_cb)(void));

#endif
