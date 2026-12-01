/* SPDX-License-Identifier: GPL-3.0-or-later
 * Textos do menu de dados/carregamento no idioma do sistema (PS3: idioma do XMB). A fonte do menu
 * só tem letras latinas: idiomas com outro alfabeto ficam em inglês. */
#ifndef PT_UITEXT_H
#define PT_UITEXT_H

enum {
    UT_HOLD_SELECT, UT_USE_FOLDER, UT_OPENING, UT_ZIP_ERR, UT_ZIP_NODATA, UT_DIR_NODATA, UT_CHOOSE,
    UT_DEVICES, UT_EMPTY, UT_NODEV, UT_BACK, UT_HELP, UT_LOADING, UT_COPYING, UT_COPY_NOTE, UT_NOTFOUND,
    UT_COUNT
};
/* idioma pelo código do sistema do PS3 (SYSUTIL_SYSTEMPARAM_ID_LANG); -1 = inglês */
void ui_lang_set_ps3(int code);
void ui_lang_set_name(const char* name);   /* "pt", "en", "es", "fr", "de", "it" (PC: PT_LANG) */
const char* ut(int id);

#endif
