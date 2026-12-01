# SPDX-License-Identifier: GPL-3.0-or-later
"""Acha a instalação do Pizza Tower (Steam) no PC: variável PT_GAME_DIR, registro do Windows,
bibliotecas da Steam (libraryfolders.vdf) e pastas comuns em outros discos. Usado pelo conversor
com janela e pelos scripts de tools/ quando --game não é passado."""
import os
import re

GAME_FOLDER = 'Pizza Tower'


def steam_libraries():
    roots = []
    try:
        import winreg
        for hive, key, val in ((winreg.HKEY_CURRENT_USER, r'Software\Valve\Steam', 'SteamPath'),
                               (winreg.HKEY_LOCAL_MACHINE, r'SOFTWARE\WOW6432Node\Valve\Steam', 'InstallPath'),
                               (winreg.HKEY_LOCAL_MACHINE, r'SOFTWARE\Valve\Steam', 'InstallPath')):
            try:
                with winreg.OpenKey(hive, key) as k:
                    roots.append(os.path.normpath(winreg.QueryValueEx(k, val)[0]))
            except OSError:
                pass
    except ImportError:
        pass
    # Linux/Steam Deck (o conversor é para Windows, mas os scripts rodam em qualquer lugar)
    home = os.path.expanduser('~')
    roots += [os.path.join(home, '.steam', 'steam'), os.path.join(home, '.local', 'share', 'Steam')]
    libs = []
    for r in roots:
        libs.append(r)
        vdf = os.path.join(r, 'steamapps', 'libraryfolders.vdf')
        try:
            text = open(vdf, encoding='utf-8', errors='replace').read()
            for m in re.finditer(r'"path"\s+"([^"]+)"', text):
                libs.append(os.path.normpath(m.group(1).replace('\\\\', '\\')))
        except OSError:
            pass
    if os.name == 'nt':   # bibliotecas comuns em outros discos, caso o registro não ajude
        for d in 'CDEFGHIJKLMN':
            libs.append(d + r':\SteamLibrary')
            libs.append(d + r':\Program Files (x86)\Steam')
            libs.append(d + r':\Steam')
    seen, out = set(), []
    for lib in libs:
        if lib.lower() not in seen:
            seen.add(lib.lower())
            out.append(lib)
    return out


def find_game():
    """Pasta do jogo (com data.win) ou '' se não achar."""
    env = os.environ.get('PT_GAME_DIR', '')
    if env and os.path.isfile(os.path.join(env, 'data.win')):
        return env
    for lib in steam_libraries():
        p = os.path.join(lib, 'steamapps', 'common', GAME_FOLDER)
        if os.path.isfile(os.path.join(p, 'data.win')):
            return p
    return ''


def require_game(arg):
    """Para os scripts: a pasta passada em --game, ou a achada; erro claro se não houver."""
    game = arg or find_game()
    if not game or not os.path.isfile(os.path.join(game, 'data.win')):
        raise SystemExit('Pizza Tower não encontrado: passe --game "PASTA DO JOGO" ou defina PT_GAME_DIR')
    return game
