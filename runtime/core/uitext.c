/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "uitext.h"
#include <string.h>
#include <stdlib.h>

enum { L_EN, L_PT, L_ES, L_FR, L_DE, L_IT, L_N };

static const char* const k_text[L_N][UT_COUNT] = {
    {   /* inglês */
        "Hold SELECT to choose another data folder or .zip",
        "[ Use this folder ]",
        "Opening...",
        ".zip error: %s",
        "This .zip doesn't have the game data (game.ptp)",
        "This folder doesn't have the game data (game.ptp)",
        "Choose the folder or .zip with the game data",
        "(devices)",
        "(empty)",
        "No devices found",
        ".. (back)",
        "X/START: open or choose    O: back",
        "Loading...",
        "Copying the game data to the HDD...",
        "Only the first time (or when the data changes). Then you can remove the USB drive.",
        "Game data not found: choose the folder or .zip",
    },
    {   /* português */
        "Segure SELECT para escolher outra pasta ou .zip de dados",
        "[ Usar esta pasta ]",
        "Abrindo...",
        "Erro no .zip: %s",
        "Esse .zip não tem os dados do jogo (game.ptp)",
        "Essa pasta não tem os dados do jogo (game.ptp)",
        "Escolha a pasta ou o .zip com os dados do jogo",
        "(dispositivos)",
        "(vazio)",
        "Nenhum dispositivo encontrado",
        ".. (voltar)",
        "X/START: abrir ou escolher    O: voltar",
        "Carregando...",
        "Copiando os dados do jogo para o HD...",
        "Só na primeira vez (ou quando os dados mudarem). Depois o pendrive pode sair.",
        "Dados do jogo não encontrados: escolha a pasta ou o .zip",
    },
    {   /* espanhol */
        "Mantén SELECT para elegir otra carpeta o .zip de datos",
        "[ Usar esta carpeta ]",
        "Abriendo...",
        "Error en el .zip: %s",
        "Este .zip no tiene los datos del juego (game.ptp)",
        "Esta carpeta no tiene los datos del juego (game.ptp)",
        "Elige la carpeta o el .zip con los datos del juego",
        "(dispositivos)",
        "(vacío)",
        "No se encontraron dispositivos",
        ".. (volver)",
        "X/START: abrir o elegir    O: volver",
        "Cargando...",
        "Copiando los datos del juego al disco duro...",
        "Solo la primera vez (o cuando cambien los datos). Después puedes quitar el USB.",
        "No se encontraron los datos del juego: elige la carpeta o el .zip",
    },
    {   /* francês */
        "Maintiens SELECT pour choisir un autre dossier ou .zip",
        "[ Utiliser ce dossier ]",
        "Ouverture...",
        "Erreur dans le .zip : %s",
        "Ce .zip ne contient pas les données du jeu (game.ptp)",
        "Ce dossier ne contient pas les données du jeu (game.ptp)",
        "Choisis le dossier ou le .zip avec les données du jeu",
        "(périphériques)",
        "(vide)",
        "Aucun périphérique trouvé",
        ".. (retour)",
        "X/START : ouvrir ou choisir    O : retour",
        "Chargement...",
        "Copie des données du jeu sur le disque dur...",
        "Seulement la première fois (ou si les données changent). Ensuite, tu peux retirer la clé USB.",
        "Données du jeu introuvables : choisis le dossier ou le .zip",
    },
    {   /* alemão */
        "SELECT halten, um einen anderen Ordner oder .zip zu wählen",
        "[ Diesen Ordner verwenden ]",
        "Wird geöffnet...",
        "Fehler in der .zip: %s",
        "Diese .zip enthält keine Spieldaten (game.ptp)",
        "Dieser Ordner enthält keine Spieldaten (game.ptp)",
        "Wähle den Ordner oder die .zip mit den Spieldaten",
        "(Geräte)",
        "(leer)",
        "Keine Geräte gefunden",
        ".. (zurück)",
        "X/START: öffnen oder wählen    O: zurück",
        "Wird geladen...",
        "Spieldaten werden auf die Festplatte kopiert...",
        "Nur beim ersten Mal (oder wenn sich die Daten ändern). Danach kann der USB-Stick raus.",
        "Spieldaten nicht gefunden: wähle den Ordner oder die .zip",
    },
    {   /* italiano */
        "Tieni premuto SELECT per scegliere un'altra cartella o .zip",
        "[ Usa questa cartella ]",
        "Apertura...",
        "Errore nel .zip: %s",
        "Questo .zip non contiene i dati del gioco (game.ptp)",
        "Questa cartella non contiene i dati del gioco (game.ptp)",
        "Scegli la cartella o il .zip con i dati del gioco",
        "(dispositivi)",
        "(vuota)",
        "Nessun dispositivo trovato",
        ".. (indietro)",
        "X/START: apri o scegli    O: indietro",
        "Caricamento...",
        "Copia dei dati del gioco sull'hard disk...",
        "Solo la prima volta (o quando i dati cambiano). Poi puoi togliere la chiavetta USB.",
        "Dati del gioco non trovati: scegli la cartella o il .zip",
    },
};

static int g_lang = L_EN, g_lang_set;

/* códigos do PS3: 1 inglês EUA, 2 francês, 3 espanhol, 4 alemão, 5 italiano, 7 português (Portugal),
 * 17 português (Brasil), 18 inglês Reino Unido; o resto (japonês, russo, coreano, chinês...) fica
 * em inglês */
void ui_lang_set_ps3(int code) {
    g_lang_set = 1;
    switch (code) {
    case 2: g_lang = L_FR; break;
    case 3: g_lang = L_ES; break;
    case 4: g_lang = L_DE; break;
    case 5: g_lang = L_IT; break;
    case 7: case 17: g_lang = L_PT; break;
    default: g_lang = L_EN; break;
    }
}
void ui_lang_set_name(const char* n) {
    g_lang_set = 1;
    if (!n) return;
    if (!strncmp(n, "pt", 2)) g_lang = L_PT;
    else if (!strncmp(n, "es", 2)) g_lang = L_ES;
    else if (!strncmp(n, "fr", 2)) g_lang = L_FR;
    else if (!strncmp(n, "de", 2)) g_lang = L_DE;
    else if (!strncmp(n, "it", 2)) g_lang = L_IT;
    else g_lang = L_EN;
}
const char* ut(int id) {
    if (!g_lang_set) ui_lang_set_name(getenv("PT_LANG"));   /* PC: PT_LANG=pt/es/fr/de/it */
    return (id >= 0 && id < UT_COUNT) ? k_text[g_lang][id] : "";
}
