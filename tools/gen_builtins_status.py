# SPDX-License-Identifier: GPL-3.0-or-later
"""Gera docs/builtins_status.md a partir do TSV (usos) e das tabelas em runtime/builtins/*.c.

Classificação:
  ✅ implementada | 🟡 parcial (lista PARCIAIS abaixo) | ⛔ stub (bi_stub.c ou handlers no-op) | ❌ falta
"""
import glob, os, re

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
NOOP_HANDLERS = {'gpu_noop', 'shader_set', 'shader_reset', 'shader_current', 'shader_get_uniform',
                 'shader_get_sampler_index', 'shader_set_uniform', 'window_noop', 'gamepad_noop',
                 'texture_get_texel', 'texture_get_size', 'buffer_async_stub', 'font_add', 'font_delete',
                 'font_add_enable_aa', 'font_get_info', 'sprite_create_from_surface', 'surface_getpixel',
                 'view_get_surface_id', 'view_set_surface_id', 'layer_force_draw_depth', 'show_debug_overlay',
                 'game_restart', 'mouse_wheel', 'sprite_get_uvs', 'sprite_get_texture', 'surface_get_texture'}
PARCIAIS = {
    'place_meeting': 'só bbox (máscara precisa no M3)', 'instance_place': 'só bbox', 'instance_place_list': 'só bbox',
    'position_meeting': 'só bbox', 'collision_line': 'só bbox', 'collision_line_list': 'só bbox',
    'collision_rectangle': 'só bbox', 'draw_text': 'só fontes de sprite', 'draw_text_color': 'só fontes de sprite',
    'draw_text_colour': 'só fontes de sprite', 'draw_text_ext_transformed': 'sem quebra/rotação',
    'string_width': 'só fontes de sprite', 'string_height': 'só fontes de sprite', 'surface_resize': 'perde conteúdo',
    'gpu_set_blendmode_ext': 'aproximado', 'file_find_first': 'sem atributos', 'array_sort': 'ok', 'round': 'ok',
}

tab = {}
for f in glob.glob(os.path.join(ROOT, 'runtime', 'builtins', 'bi_*.c')):
    src = open(f, encoding='utf-8').read()
    stubfile = f.endswith('bi_stub.c')
    for m in re.finditer(r'REG\((\w+)\)', src):
        tab[m.group(1)] = '⛔' if stubfile or m.group(1) in NOOP_HANDLERS else '✅'
    for m in re.finditer(r'REGN\("([^"]+)",\s*(\w+)\)', src):
        tab[m.group(1)] = '⛔' if stubfile or m.group(2) in NOOP_HANDLERS else '✅'

rows = []
for line in open(os.path.join(ROOT, 'docs', 'pizzatower_builtins.tsv'), encoding='utf-8').read().splitlines()[1:]:
    parts = line.split('\t')
    if len(parts) == 2 and parts[1]:
        rows.append((int(parts[0]), parts[1]))

def fam(n):
    return '@@interno' if n.startswith('@@') else (n.split('_')[0] + '_*' if '_' in n else 'geral')

out, count = [], {'✅': 0, '🟡': 0, '⛔': 0, '❌': 0}
for uses, name in rows:
    st = tab.get(name, '❌')
    note = ''
    if st == '✅' and name in PARCIAIS and PARCIAIS[name] != 'ok':
        st, note = '🟡', PARCIAIS[name]
    count[st] += 1
    out.append(f'| {uses} | `{name}` | {fam(name)} | {st} | {note} |')

hdr = ['# Status das funções built-in', '',
       'Gerado por `python tools/gen_builtins_status.py`. Legenda: ✅ implementada · 🟡 parcial · ⛔ stub · ❌ falta', '',
       'O runtime grava em `out/save/builtins_missing.txt` as que o jogo chama e não estão registradas, e loga uma vez cada uma chamada.', '',
       f'Total: {len(rows)} · ✅ {count["✅"]} · 🟡 {count["🟡"]} · ⛔ {count["⛔"]} · ❌ {count["❌"]}', '',
       '| usos | função | família | status | nota |', '|---:|---|---|:-:|---|']
open(os.path.join(ROOT, 'docs', 'builtins_status.md'), 'w', encoding='utf-8').write('\n'.join(hdr + out) + '\n')
print(f'{len(rows)} built-ins: {count}')
