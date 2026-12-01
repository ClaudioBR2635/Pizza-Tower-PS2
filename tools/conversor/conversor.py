# SPDX-License-Identifier: GPL-3.0-or-later
"""Conversor de dados: a SUA instalação do Pizza Tower (Steam) -> PizzaTower-PS3.zip, o arquivo que
o runtime do PS3 (ptrun.pkg) carrega. Uma janela e um botão; nada do jogo vem junto com o programa.

Etapas (as mesmas dos scripts de tools/, chamadas como funções):
  1. data.win -> pacote big-endian (tools/converter/build_pkg.py)
  2. texturas -> DXT5 (texconv.exe)
  3. áudio: cada evento renderizado com o FMOD da própria instalação (audioconv.exe +
     tools/audioconv/build_audio.py)
  4. tudo num .zip sem compressão (tools/make_zip.py)

Uso: conversor.exe (janela)  |  conversor.exe --game PASTA --out PASTA --sem-janela [--manter-pasta]
Empacotado em um .exe por tools/conversor/build.bat (PyInstaller).
"""
import argparse
import os
import queue
import re
import shutil
import subprocess
import sys
import threading
import time
import traceback

FROZEN = getattr(sys, 'frozen', False)
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, '..', '..'))
if not FROZEN:
    for sub in ('tools', os.path.join('tools', 'converter'), os.path.join('tools', 'audioconv')):
        sys.path.insert(0, os.path.join(ROOT, sub))
import build_pkg  # noqa: E402
import build_audio  # noqa: E402
import make_zip  # noqa: E402
from datawin import DataWin  # noqa: E402
from gamedir import find_game  # noqa: E402

TOOLS = os.path.join(sys._MEIPASS, 'tools') if FROZEN else os.path.join(ROOT, 'build', 'tools')
TEXCONV = os.path.join(TOOLS, 'texconv.exe')
AUDIOCONV = os.path.join(TOOLS, 'audioconv.exe')
NOWIN = getattr(subprocess, 'CREATE_NO_WINDOW', 0)


# ---- idioma da interface: o do Windows (en/pt/es/fr/de/it; outros ficam em inglês). PT_LANG força.
def _ui_lang():
    try:
        import ctypes
        lid = ctypes.windll.kernel32.GetUserDefaultUILanguage() & 0x3FF
        return {0x16: 'pt', 0x0A: 'es', 0x0C: 'fr', 0x07: 'de', 0x10: 'it'}.get(lid, 'en')
    except Exception:
        return 'en'


LANG = os.environ.get('PT_LANG') or _ui_lang()
_LANGS = ['en', 'es', 'fr', 'de', 'it']
TR = {
    'Escolha a pasta onde o Pizza Tower está instalado.': ['Choose the folder where Pizza Tower is installed.', 'Elige la carpeta donde está instalado Pizza Tower.', 'Choisis le dossier où Pizza Tower est installé.', 'Wähle den Ordner, in dem Pizza Tower installiert ist.', 'Scegli la cartella in cui è installato Pizza Tower.'],
    'data.win ilegível: %s': ['Unreadable data.win: %s', 'data.win ilegible: %s', 'data.win illisible : %s', 'data.win nicht lesbar: %s', 'data.win illeggibile: %s'],
    'Esse data.win não é do Pizza Tower (%s).': ["This data.win isn't from Pizza Tower (%s).", 'Este data.win no es de Pizza Tower (%s).', "Ce data.win n'est pas de Pizza Tower (%s).", 'Diese data.win ist nicht von Pizza Tower (%s).', 'Questo data.win non è di Pizza Tower (%s).'],
    'Aviso: versão do jogo diferente da testada (bytecode %d); pode não funcionar.': ['Warning: game version differs from the tested one (bytecode %d); it may not work.', 'Aviso: versión del juego distinta de la probada (bytecode %d); puede no funcionar.', 'Attention : version du jeu différente de celle testée (bytecode %d) ; cela peut ne pas marcher.', 'Achtung: andere Spielversion als getestet (Bytecode %d); funktioniert eventuell nicht.', 'Attenzione: versione del gioco diversa da quella testata (bytecode %d); potrebbe non funzionare.'],
    'A pasta de saída não pode ficar dentro da pasta do jogo.': ["The output folder can't be inside the game folder.", 'La carpeta de salida no puede estar dentro de la carpeta del juego.', 'Le dossier de sortie ne peut pas être dans le dossier du jeu.', 'Der Zielordner darf nicht im Spielordner liegen.', 'La cartella di destinazione non può stare dentro la cartella del gioco.'],
    'Pouco espaço livre em %s: %.1f GB (precisa de uns %d GB).': ['Not enough free space on %s: %.1f GB (needs about %d GB).', 'Poco espacio libre en %s: %.1f GB (necesita unos %d GB).', "Pas assez d'espace libre sur %s : %.1f Go (il faut environ %d Go).", 'Zu wenig freier Speicher auf %s: %.1f GB (braucht etwa %d GB).', 'Poco spazio libero su %s: %.1f GB (servono circa %d GB).'],
    'Etapa 1 de 4: lendo o data.win e montando o pacote...': ['Step 1 of 4: reading data.win and building the package...', 'Paso 1 de 4: leyendo data.win y armando el paquete...', 'Étape 1 sur 4 : lecture de data.win et création du paquet...', 'Schritt 1 von 4: data.win wird gelesen und das Paket erstellt...', 'Passo 1 di 4: lettura di data.win e creazione del pacchetto...'],
    'Etapa 2 de 4: texturas para o formato do PS3 (DXT5)...': ['Step 2 of 4: textures to the PS3 format (DXT5)...', 'Paso 2 de 4: texturas al formato de PS3 (DXT5)...', 'Étape 2 sur 4 : textures au format PS3 (DXT5)...', 'Schritt 2 von 4: Texturen ins PS3-Format (DXT5)...', 'Passo 2 di 4: texture nel formato PS3 (DXT5)...'],
    'Etapa 2 de 4: texturas (%s)': ['Step 2 of 4: textures (%s)', 'Paso 2 de 4: texturas (%s)', 'Étape 2 sur 4 : textures (%s)', 'Schritt 2 von 4: Texturen (%s)', 'Passo 2 di 4: texture (%s)'],
    'texconv falhou (código %d)': ['texconv failed (code %d)', 'texconv falló (código %d)', 'texconv a échoué (code %d)', 'texconv fehlgeschlagen (Code %d)', 'texconv non riuscito (codice %d)'],
    'Etapa 3 de 4: áudio (renderizado com o FMOD do jogo; é a parte demorada)...': ["Step 3 of 4: audio (rendered with the game's FMOD; this is the slow part)...", 'Paso 3 de 4: audio (renderizado con el FMOD del juego; es la parte lenta)...', "Étape 3 sur 4 : audio (rendu avec le FMOD du jeu ; c'est la partie longue)...", 'Schritt 3 von 4: Audio (mit dem FMOD des Spiels gerendert; dauert am längsten)...', 'Passo 3 di 4: audio (renderizzato con il FMOD del gioco; è la parte lenta)...'],
    'Etapa 3 de 4: áudio, evento %d de %d': ['Step 3 of 4: audio, event %d of %d', 'Paso 3 de 4: audio, evento %d de %d', 'Étape 3 sur 4 : audio, événement %d sur %d', 'Schritt 3 von 4: Audio, Ereignis %d von %d', 'Passo 3 di 4: audio, evento %d di %d'],
    'Etapa 4 de 4: juntando tudo no .zip...': ['Step 4 of 4: putting everything in the .zip...', 'Paso 4 de 4: juntando todo en el .zip...', 'Étape 4 sur 4 : tout est réuni dans le .zip...', 'Schritt 4 von 4: alles kommt in die .zip...', 'Passo 4 di 4: tutto nel .zip...'],
    'Etapa 4 de 4: .zip %.0f%%': ['Step 4 of 4: .zip %.0f%%', 'Paso 4 de 4: .zip %.0f%%', 'Étape 4 sur 4 : .zip %.0f%%', 'Schritt 4 von 4: .zip %.0f%%', 'Passo 4 di 4: .zip %.0f%%'],
    'Pronto!': ['Done!', '¡Listo!', 'Terminé !', 'Fertig!', 'Fatto!'],
    'Conversor de dados - Pizza Tower para PS3': ['Data converter - Pizza Tower for PS3', 'Conversor de datos - Pizza Tower para PS3', 'Convertisseur de données - Pizza Tower pour PS3', 'Datenkonverter - Pizza Tower für PS3', 'Convertitore di dati - Pizza Tower per PS3'],
    'Pizza Tower para PS3: conversor de dados': ['Pizza Tower for PS3: data converter', 'Pizza Tower para PS3: conversor de datos', 'Pizza Tower pour PS3 : convertisseur de données', 'Pizza Tower für PS3: Datenkonverter', 'Pizza Tower per PS3: convertitore di dati'],
    'Gera o PizzaTower-PS3.zip a partir da SUA cópia do jogo (Steam). Depois, copie o .zip para o PS3 (pendrive FAT32 ou HD) e escolha-o ao abrir o ptrun.pkg. O .zip contém dados do jogo: é para uso próprio, não compartilhe.': ['Creates PizzaTower-PS3.zip from YOUR copy of the game (Steam). Then copy the .zip to the PS3 (FAT32 USB drive or HDD) and open the game. The .zip contains game data: it is for your own use, do not share it.', 'Crea PizzaTower-PS3.zip a partir de TU copia del juego (Steam). Después copia el .zip a la PS3 (USB FAT32 o disco duro) y abre el juego. El .zip contiene datos del juego: es para uso propio, no lo compartas.', 'Crée PizzaTower-PS3.zip à partir de TA copie du jeu (Steam). Ensuite copie le .zip sur la PS3 (clé USB FAT32 ou disque dur) et lance le jeu. Le .zip contient des données du jeu : il est pour ton usage personnel, ne le partage pas.', 'Erstellt PizzaTower-PS3.zip aus DEINER Kopie des Spiels (Steam). Kopiere die .zip danach auf die PS3 (FAT32-USB-Stick oder Festplatte) und starte das Spiel. Die .zip enthält Spieldaten: nur für den eigenen Gebrauch, nicht weitergeben.', 'Crea PizzaTower-PS3.zip dalla TUA copia del gioco (Steam). Poi copia il .zip sulla PS3 (chiavetta USB FAT32 o hard disk) e avvia il gioco. Il .zip contiene dati del gioco: è per uso personale, non condividerlo.'],
    'Procurar...': ['Browse...', 'Buscar...', 'Parcourir...', 'Durchsuchen...', 'Sfoglia...'],
    'Pasta do Pizza Tower:': ['Pizza Tower folder:', 'Carpeta de Pizza Tower:', 'Dossier de Pizza Tower :', 'Pizza-Tower-Ordner:', 'Cartella di Pizza Tower:'],
    'Salvar o .zip em:': ['Save the .zip to:', 'Guardar el .zip en:', 'Enregistrer le .zip dans :', '.zip speichern in:', 'Salva il .zip in:'],
    'Pasta do Pizza Tower': ['Pizza Tower folder', 'Carpeta de Pizza Tower', 'Dossier de Pizza Tower', 'Pizza-Tower-Ordner', 'Cartella di Pizza Tower'],
    'Onde salvar o .zip': ['Where to save the .zip', 'Dónde guardar el .zip', 'Où enregistrer le .zip', 'Wo die .zip gespeichert wird', 'Dove salvare il .zip'],
    'Manter também a pasta descompactada (para jogar no PC com o ptrun.exe)': ['Also keep the unpacked folder (to play on PC with ptrun.exe)', 'Conservar también la carpeta descomprimida (para jugar en PC con ptrun.exe)', 'Garder aussi le dossier décompressé (pour jouer sur PC avec ptrun.exe)', 'Entpackten Ordner auch behalten (zum Spielen am PC mit ptrun.exe)', 'Tieni anche la cartella estratta (per giocare su PC con ptrun.exe)'],
    'Converter': ['Convert', 'Convertir', 'Convertir', 'Konvertieren', 'Converti'],
    'Jogo encontrado.': ['Game found.', 'Juego encontrado.', 'Jeu trouvé.', 'Spiel gefunden.', 'Gioco trovato.'],
    'Conversor': ['Converter', 'Conversor', 'Convertisseur', 'Konverter', 'Convertitore'],
    'Gerado: %s (%.2f GB).\n\nCopiar agora para o pendrive %s: (%s, %.1f GB livres)?\nDepois é só conectar o pendrive no PS3 e abrir o jogo.': ['Created: %s (%.2f GB).\n\nCopy it now to the USB drive %s: (%s, %.1f GB free)?\nThen just plug the USB drive into the PS3 and open the game.', 'Creado: %s (%.2f GB).\n\n¿Copiar ahora al USB %s: (%s, %.1f GB libres)?\nDespués solo conecta el USB a la PS3 y abre el juego.', 'Créé : %s (%.2f Go).\n\nCopier maintenant sur la clé USB %s: (%s, %.1f Go libres) ?\nEnsuite, branche la clé sur la PS3 et lance le jeu.', 'Erstellt: %s (%.2f GB).\n\nJetzt auf den USB-Stick %s: kopieren (%s, %.1f GB frei)?\nDann den Stick an die PS3 stecken und das Spiel starten.', 'Creato: %s (%.2f GB).\n\nCopiarlo ora sulla chiavetta USB %s: (%s, %.1f GB liberi)?\nPoi collega la chiavetta alla PS3 e avvia il gioco.'],
    'Copiando para o pendrive %s: %.0f%%': ['Copying to the USB drive %s: %.0f%%', 'Copiando al USB %s: %.0f%%', 'Copie sur la clé USB %s: %.0f%%', 'Kopiere auf den USB-Stick %s: %.0f%%', 'Copia sulla chiavetta USB %s: %.0f%%'],
    'Falha ao copiar para o pendrive: %s': ['Copying to the USB drive failed: %s', 'Error al copiar al USB: %s', 'Échec de la copie sur la clé USB : %s', 'Kopieren auf den USB-Stick fehlgeschlagen: %s', 'Copia sulla chiavetta USB non riuscita: %s'],
    'Pendrive': ['USB drive', 'USB', 'Clé USB', 'USB-Stick', 'Chiavetta USB'],
    'O pendrive conectado não serve: o PS3 só lê pendrive em FAT32, e o arquivo precisa de %.1f GB livres. Formate o pendrive em FAT32 (ou copie o .zip para o HD do PS3 por FTP).': ["The connected USB drive won't work: the PS3 only reads FAT32 drives, and the file needs %.1f GB free. Format the drive as FAT32 (or copy the .zip to the PS3 HDD via FTP).", 'El USB conectado no sirve: la PS3 solo lee USB en FAT32 y el archivo necesita %.1f GB libres. Formatea el USB en FAT32 (o copia el .zip al disco de la PS3 por FTP).', 'La clé USB branchée ne convient pas : la PS3 ne lit que le FAT32, et le fichier demande %.1f Go libres. Formate la clé en FAT32 (ou copie le .zip sur le disque de la PS3 par FTP).', 'Der angeschlossene USB-Stick passt nicht: Die PS3 liest nur FAT32, und die Datei braucht %.1f GB frei. Formatiere den Stick als FAT32 (oder kopiere die .zip per FTP auf die PS3-Festplatte).', "La chiavetta collegata non va bene: la PS3 legge solo FAT32 e il file richiede %.1f GB liberi. Formatta la chiavetta in FAT32 (o copia il .zip sull'hard disk della PS3 via FTP)."],
    'Gerado: %s (%.2f GB).\n\nCopie esse arquivo para a raiz de um pendrive FAT32, conecte no PS3 e abra o jogo.\n\nAbrir a pasta agora?': ['Created: %s (%.2f GB).\n\nCopy this file to the root of a FAT32 USB drive, plug it into the PS3 and open the game.\n\nOpen the folder now?', 'Creado: %s (%.2f GB).\n\nCopia este archivo a la raíz de un USB FAT32, conéctalo a la PS3 y abre el juego.\n\n¿Abrir la carpeta ahora?', "Créé : %s (%.2f Go).\n\nCopie ce fichier à la racine d'une clé USB FAT32, branche-la sur la PS3 et lance le jeu.\n\nOuvrir le dossier maintenant ?", 'Erstellt: %s (%.2f GB).\n\nKopiere diese Datei ins Hauptverzeichnis eines FAT32-USB-Sticks, stecke ihn an die PS3 und starte das Spiel.\n\nOrdner jetzt öffnen?', 'Creato: %s (%.2f GB).\n\nCopia questo file nella cartella principale di una chiavetta USB FAT32, collegala alla PS3 e avvia il gioco.\n\nAprire la cartella ora?'],
    'Pronto! Pendrive %s: com os dados do jogo.': ['Done! USB drive %s: has the game data.', '¡Listo! USB %s: con los datos del juego.', 'Terminé ! Clé USB %s: avec les données du jeu.', 'Fertig! USB-Stick %s: mit den Spieldaten.', 'Fatto! Chiavetta USB %s: con i dati del gioco.'],
    'Os dados foram copiados para o pendrive %s:.\n\n1. Remova o pendrive com segurança e conecte no PS3.\n2. Abra o jogo pelo XMB: na primeira vez ele copia os dados para o HD sozinho (alguns minutos).\n3. Depois o pendrive pode ser retirado.': ['The data was copied to the USB drive %s:.\n\n1. Safely remove the USB drive and plug it into the PS3.\n2. Open the game from the XMB: the first time it copies the data to the HDD by itself (a few minutes).\n3. After that the USB drive can be removed.', 'Los datos se copiaron al USB %s:.\n\n1. Retira el USB de forma segura y conéctalo a la PS3.\n2. Abre el juego desde el XMB: la primera vez copia los datos al disco duro solo (unos minutos).\n3. Después puedes quitar el USB.', 'Les données ont été copiées sur la clé USB %s:.\n\n1. Éjecte la clé en toute sécurité et branche-la sur la PS3.\n2. Lance le jeu depuis le XMB : la première fois, il copie tout seul les données sur le disque dur (quelques minutes).\n3. Ensuite, tu peux retirer la clé.', 'Die Daten wurden auf den USB-Stick %s: kopiert.\n\n1. Stick sicher entfernen und an die PS3 stecken.\n2. Spiel über das XMB starten: Beim ersten Mal kopiert es die Daten selbst auf die Festplatte (ein paar Minuten).\n3. Danach kann der Stick raus.', "I dati sono stati copiati sulla chiavetta USB %s:.\n\n1. Rimuovi la chiavetta in sicurezza e collegala alla PS3.\n2. Avvia il gioco dal XMB: la prima volta copia da solo i dati sull'hard disk (qualche minuto).\n3. Poi puoi togliere la chiavetta."],
    'Erro: ': ['Error: ', 'Error: ', 'Erreur : ', 'Fehler: ', 'Errore: '],
    'Faltam arquivos do jogo nessa pasta: ': ['Game files missing in this folder: ', 'Faltan archivos del juego en esta carpeta: ', 'Il manque des fichiers du jeu dans ce dossier : ', 'In diesem Ordner fehlen Spieldateien: ', 'Mancano file del gioco in questa cartella: '],
    'A conversão ainda está rodando. Sair mesmo assim?': ['The conversion is still running. Quit anyway?', 'La conversión sigue en marcha. ¿Salir de todos modos?', 'La conversion est toujours en cours. Quitter quand même ?', 'Die Konvertierung läuft noch. Trotzdem beenden?', 'La conversione è ancora in corso. Uscire comunque?'],
}


def _(s):
    if LANG == 'pt' or s not in TR:
        return s
    return TR[s][_LANGS.index(LANG) if LANG in _LANGS else 0]

ZIP_NAME = 'PizzaTower-PS3.zip'
NEED_GB = 5   # pasta do pacote (~2 GB) + zip (~0,8 GB) + WAVs temporários do áudio + folga
# versão testada (Steam, nov/2026): o runtime conhece este bytecode
EXPECT_NAME, EXPECT_BYTECODE = 'PizzaTower_GM2', 17
# peso aproximado de cada etapa na barra (tempo num PC fraco)
WEIGHTS = (25, 5, 60, 10)


# ------------------------------------------------------------------ achar o jogo
def check_game(game):
    """(ok, aviso): ok=False impede a conversão; aviso é mostrado mesmo quando ok."""
    if not game or not os.path.isdir(game):
        return False, _('Escolha a pasta onde o Pizza Tower está instalado.')
    need = ['data.win', 'fmod.dll', 'fmodstudio.dll', os.path.join('sound', 'Desktop', 'Master.bank'),
            os.path.join('sound', 'Desktop', 'music.bank'), os.path.join('sound', 'Desktop', 'sfx.bank')]
    missing = [n for n in need if not os.path.isfile(os.path.join(game, n))]
    if missing:
        return False, _('Faltam arquivos do jogo nessa pasta: ') + ', '.join(missing)
    try:
        dw = DataWin(os.path.join(game, 'data.win'))
        g = dw.gen8()
        dw.close()
    except Exception as e:   # noqa: BLE001
        return False, _('data.win ilegível: %s') % e
    if g['name'] != EXPECT_NAME:
        return False, _('Esse data.win não é do Pizza Tower (%s).') % g['name']
    if g['bytecode_version'] != EXPECT_BYTECODE:
        return True, _('Aviso: versão do jogo diferente da testada (bytecode %d); pode não funcionar.') % g['bytecode_version']
    return True, ''


# ------------------------------------------------------------------ conversão
def convert(game, outdir, keep_pkg, log, progress):
    """progress(fração 0..1 total, texto da etapa). Retorna o caminho do zip."""
    outdir = os.path.abspath(outdir)
    game = os.path.abspath(game)
    if os.path.commonpath([game, outdir]) == game:
        raise RuntimeError(_('A pasta de saída não pode ficar dentro da pasta do jogo.'))
    os.makedirs(outdir, exist_ok=True)
    free = shutil.disk_usage(outdir).free / 2**30
    if free < NEED_GB:
        raise RuntimeError(_('Pouco espaço livre em %s: %.1f GB (precisa de uns %d GB).') % (outdir, free, NEED_GB))
    work = os.path.join(outdir, 'PizzaTower-PS3-pasta')
    tmp = os.path.join(outdir, '_conversor_tmp')
    # tudo também vai para conversor.log (ajuda a diagnosticar no PC de quem usa)
    logf = open(os.path.join(outdir, 'conversor.log'), 'w', encoding='utf-8')
    show = log

    def log(s):
        logf.write(s + '\n')
        logf.flush()
        show(s)
    prog_show = progress

    def progress(f, text):
        logf.write('[%5.1f%%] %s\n' % (f * 100, text))
        logf.flush()
        prog_show(f, text)

    def stage(i, frac, text):
        progress((sum(WEIGHTS[:i]) + WEIGHTS[i] * min(max(frac, 0.0), 1.0)) / sum(WEIGHTS), text)

    t0 = time.time()
    stage(0, 0, _('Etapa 1 de 4: lendo o data.win e montando o pacote...'))
    log('jogo: %s' % game)
    build_pkg.build(game, work, log=log)

    stage(1, 0, _('Etapa 2 de 4: texturas para o formato do PS3 (DXT5)...'))
    p = subprocess.Popen([TEXCONV, os.path.join(work, 'tex'), '--force'], stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT, creationflags=NOWIN)
    for raw in p.stdout:
        line = raw.decode('utf-8', 'replace').strip()
        m = re.match(r'(\d+) p', line)
        if m:
            stage(1, int(m.group(1)) / 287.0, _('Etapa 2 de 4: texturas (%s)') % line)
        elif line:
            log(line)
    if p.wait() != 0:
        raise RuntimeError(_('texconv falhou (código %d)') % p.returncode)

    stage(2, 0, _('Etapa 3 de 4: áudio (renderizado com o FMOD do jogo; é a parte demorada)...'))
    build_audio.run(game, os.path.join(work, 'audio'), exe=AUDIOCONV, tmpdir=os.path.join(tmp, 'audio'), log=log,
                    progress=lambda d, n: stage(2, d / max(n, 1), _('Etapa 3 de 4: áudio, evento %d de %d') % (d, n)))

    stage(3, 0, _('Etapa 4 de 4: juntando tudo no .zip...'))
    zpath = os.path.join(outdir, ZIP_NAME)
    make_zip.make(work, zpath, log=log,
                  progress=lambda d, n: stage(3, d / max(n, 1), _('Etapa 4 de 4: .zip %.0f%%') % (100.0 * d / max(n, 1))))
    if not keep_pkg:
        shutil.rmtree(work, ignore_errors=True)
    shutil.rmtree(tmp, ignore_errors=True)
    progress(1.0, _('Pronto!'))
    log('pronto em %.0f min: %s' % ((time.time() - t0) / 60, zpath))
    return zpath


# ------------------------------------------------------------------ pendrive
def removable_drives():
    """[(letra, sistema de arquivos, GB livres)] dos pendrives/cartões conectados (Windows)."""
    out = []
    try:
        import ctypes
        k32 = ctypes.windll.kernel32
        mask = k32.GetLogicalDrives()
        for i in range(26):
            if not mask & (1 << i):
                continue
            root = '%s:\\' % chr(65 + i)
            if k32.GetDriveTypeW(root) != 2:   # DRIVE_REMOVABLE
                continue
            fs = ctypes.create_unicode_buffer(32)
            if not k32.GetVolumeInformationW(root, None, 0, None, None, None, fs, 32):
                continue
            out.append((chr(65 + i), fs.value, shutil.disk_usage(root).free / 2**30))
    except Exception:   # noqa: BLE001
        pass
    return out


def copy_file(src, dst, progress):
    """cópia em blocos, com progresso (0..1); grava em .tmp e renomeia no fim"""
    total = os.path.getsize(src)
    done = 0
    tmp = dst + '.tmp'
    with open(src, 'rb') as a, open(tmp, 'wb') as b:
        while True:
            chunk = a.read(8 << 20)
            if not chunk:
                break
            b.write(chunk)
            done += len(chunk)
            progress(done / max(total, 1))
    os.replace(tmp, dst)


# ------------------------------------------------------------------ janela
def gui(args):
    import tkinter as tk
    from tkinter import filedialog, messagebox, ttk

    root = tk.Tk()
    root.title(_('Conversor de dados - Pizza Tower para PS3'))
    root.geometry('720x520')
    root.minsize(620, 460)
    q = queue.Queue()
    state = {'running': False}

    pad = {'padx': 10, 'pady': 4}
    tk.Label(root, text=_('Pizza Tower para PS3: conversor de dados'), font=('Segoe UI', 14, 'bold')).pack(anchor='w', **pad)
    tk.Label(root, justify='left', wraplength=690,
             text=_('Gera o PizzaTower-PS3.zip a partir da SUA cópia do jogo (Steam). Depois, copie o .zip para o PS3 (pendrive FAT32 ou HD) e escolha-o ao abrir o ptrun.pkg. O .zip contém dados do jogo: é para uso próprio, não compartilhe.')).pack(anchor='w', **pad)

    def row(label, var, browse):
        f = tk.Frame(root)
        f.pack(fill='x', **pad)
        tk.Label(f, text=label, width=22, anchor='w').pack(side='left')
        tk.Entry(f, textvariable=var).pack(side='left', fill='x', expand=True)
        tk.Button(f, text=_('Procurar...'), command=browse).pack(side='left', padx=(6, 0))

    game_var = tk.StringVar(value=args.game or find_game())
    out_var = tk.StringVar(value=args.out or default_out())
    keep_var = tk.BooleanVar(value=args.manter_pasta)
    row(_('Pasta do Pizza Tower:'), game_var,
        lambda: game_var.set(filedialog.askdirectory(title=_('Pasta do Pizza Tower'), initialdir=game_var.get()) or game_var.get()))
    row(_('Salvar o .zip em:'), out_var,
        lambda: out_var.set(filedialog.askdirectory(title=_('Onde salvar o .zip'), initialdir=out_var.get()) or out_var.get()))
    tk.Checkbutton(root, text=_('Manter também a pasta descompactada (para jogar no PC com o ptrun.exe)'),
                   variable=keep_var).pack(anchor='w', **pad)
    btn = tk.Button(root, text=_('Converter'), font=('Segoe UI', 11, 'bold'), width=16)
    btn.pack(**pad)
    bar = ttk.Progressbar(root, maximum=1000)
    bar.pack(fill='x', **pad)
    status = tk.Label(root, text='', anchor='w')
    status.pack(fill='x', **pad)
    logbox = tk.Text(root, height=10, state='disabled', font=('Consolas', 9))
    logbox.pack(fill='both', expand=True, **pad)

    def check():
        ok, msg = check_game(game_var.get())
        status.config(text=msg if msg else (_('Jogo encontrado.') if ok else ''), fg='black' if ok else 'red')
        return ok, msg

    def worker(game, out, keep):
        try:
            z = convert(game, out, keep, lambda s: q.put(('log', s)), lambda f, t: q.put(('prog', f, t)))
            q.put(('fim', z))
        except BaseException as e:   # noqa: BLE001
            q.put(('log', traceback.format_exc()))
            q.put(('erro', str(e) or e.__class__.__name__))

    def start():
        ok, msg = check()
        if not ok:
            messagebox.showerror(_('Conversor'), msg)
            return
        state['running'] = True
        btn.config(state='disabled')
        threading.Thread(target=worker, args=(game_var.get(), out_var.get(), keep_var.get()), daemon=True).start()

    def finished(zpath):
        size_b = os.path.getsize(zpath)
        size = size_b / 2**30
        usable = [d for d in removable_drives() if d[1].upper() == 'FAT32' and d[2] * 2**30 > size_b + (64 << 20)]
        other = [d for d in removable_drives() if d not in usable]
        if usable:
            letter = usable[0][0]
            if messagebox.askyesno(_('Pronto!'), _('Gerado: %s (%.2f GB).\n\nCopiar agora para o pendrive %s: (%s, %.1f GB livres)?\nDepois é só conectar o pendrive no PS3 e abrir o jogo.') % (zpath, size, letter, usable[0][1], usable[0][2])):
                state['running'] = True
                btn.config(state='disabled')

                def cp():
                    try:
                        copy_file(zpath, '%s:\\%s' % (letter, ZIP_NAME),
                                  lambda f: q.put(('prog', f, _('Copiando para o pendrive %s: %.0f%%') % (letter, f * 100))))
                        q.put(('copiado', letter))
                    except BaseException as e:   # noqa: BLE001
                        q.put(('erro', _('Falha ao copiar para o pendrive: %s') % e))
                threading.Thread(target=cp, daemon=True).start()
                return
        elif other:
            messagebox.showwarning(_('Pendrive'), _('O pendrive conectado não serve: o PS3 só lê pendrive em FAT32, e o arquivo precisa de %.1f GB livres. Formate o pendrive em FAT32 (ou copie o .zip para o HD do PS3 por FTP).') % size)
        if messagebox.askyesno(_('Pronto!'), _('Gerado: %s (%.2f GB).\n\nCopie esse arquivo para a raiz de um pendrive FAT32, conecte no PS3 e abra o jogo.\n\nAbrir a pasta agora?') % (zpath, size)):
            os.startfile(os.path.dirname(zpath))

    def poll():
        try:
            while True:
                m = q.get_nowait()
                if m[0] == 'log':
                    logbox.config(state='normal')
                    logbox.insert('end', m[1] + '\n')
                    logbox.see('end')
                    logbox.config(state='disabled')
                elif m[0] == 'prog':
                    bar['value'] = int(m[1] * 1000)
                    status.config(text=m[2], fg='black')
                elif m[0] == 'fim':
                    state['running'] = False
                    btn.config(state='normal')
                    finished(m[1])
                elif m[0] == 'copiado':
                    state['running'] = False
                    btn.config(state='normal')
                    status.config(text=_('Pronto! Pendrive %s: com os dados do jogo.') % m[1], fg='black')
                    messagebox.showinfo(_('Pronto!'), _('Os dados foram copiados para o pendrive %s:.\n\n1. Remova o pendrive com segurança e conecte no PS3.\n2. Abra o jogo pelo XMB: na primeira vez ele copia os dados para o HD sozinho (alguns minutos).\n3. Depois o pendrive pode ser retirado.') % m[1])
                elif m[0] == 'erro':
                    state['running'] = False
                    btn.config(state='normal')
                    status.config(text=_('Erro: ') + m[1], fg='red')
                    messagebox.showerror(_('Conversor'), m[1])
        except queue.Empty:
            pass
        root.after(100, poll)

    def on_close():
        if state['running'] and not messagebox.askyesno(_('Conversor'), _('A conversão ainda está rodando. Sair mesmo assim?')):
            return
        root.destroy()

    btn.config(command=start)
    root.protocol('WM_DELETE_WINDOW', on_close)
    root.after(100, check)
    root.after(100, poll)
    root.mainloop()


def writable(d):
    try:
        os.makedirs(d, exist_ok=True)
        t = os.path.join(d, '.conversor_teste')
        open(t, 'w').close()
        os.remove(t)
        return True
    except OSError:
        return False


def default_out():
    """Ao lado do conversor (portátil); se essa pasta não puder ser gravada (ex.: dentro de
    "Arquivos de Programas"), em Documentos/PizzaTower-PS3."""
    here = os.path.dirname(sys.executable) if FROZEN else os.path.join(ROOT, 'out')
    if writable(here):
        return here
    return os.path.join(os.path.expanduser('~'), 'Documents', 'PizzaTower-PS3')


def main():
    ap = argparse.ArgumentParser(description='Converte a sua instalação do Pizza Tower no .zip do runtime do PS3.')
    ap.add_argument('--game', default='')
    ap.add_argument('--out', default='')
    ap.add_argument('--manter-pasta', action='store_true', help='mantém a pasta descompactada (para o PC)')
    ap.add_argument('--sem-janela', action='store_true', help='roda no terminal, sem janela')
    args = ap.parse_args()
    if not args.sem_janela:
        gui(args)
        return 0
    game = args.game or find_game()
    ok, msg = check_game(game)
    if msg:
        print(msg)
    if not ok:
        return 1
    last = [-1]

    def prog(f, text):
        pct = int(f * 100)
        if pct != last[0]:
            last[0] = pct
            print('[%3d%%] %s' % (pct, text), flush=True)
    convert(game, args.out or default_out(), args.manter_pasta, lambda s: print(s, flush=True), prog)
    return 0


if __name__ == '__main__':
    sys.exit(main())
