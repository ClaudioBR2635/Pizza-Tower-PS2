# SPDX-License-Identifier: GPL-3.0-or-later
"""M0: lê o data.win do usuário e gera um relatório, validando as contagens esperadas.

Uso:
    python tools/converter/m0_report.py [--game "PASTA DO PIZZA TOWER"] [--out out/m0]

A saída vai para out/ (ignorado pelo git). Nada é gravado na pasta do jogo.
"""
from __future__ import annotations

import argparse
import collections
import json
import os
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from datawin import DataWin  # noqa: E402
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from gamedir import require_game  # noqa: E402

DEFAULT_GAME = ""   # vazio: acha a instalação da Steam (tools/gamedir.py)
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))

EXPECTED_CHUNKS = ("GEN8 OPTN LANG EXTN SOND AGRP SPRT BGND PATH SCPT GLOB SHDR FONT TMLN "
                   "OBJT FEDS ACRV SEQN TAGS ROOM DAFL EMBI TPAG TGIN CODE VARI FUNC FEAT STRG TXTR AUDO").split()
EXPECTED_SHADERS = {
    "shd_outline", "shd_hit", "shd_rainbow", "shd_color_afterimage", "shd_supernoise",
    "shd_blue_afterimage", "shd_rank", "shd_clip_mask", "shd_aa", "shd_alphafix", "Shader4",
    "shd_noise_afterimage", "shd_pal_swapper", "shd_hitOLD", "shd_panicbg", "shd_darker",
    "shd_firemouth_afterimage", "shd_war",
}
INTERNAL_PREFIXES = ("gml_Script_", "gml_GlobalScript_", "gml_Object_", "gml_Room", "gml_Timeline_")


def load_tsv(path: str) -> dict[str, int]:
    out = {}
    with open(path, encoding="utf-8") as f:
        next(f)
        for line in f:
            parts = line.rstrip("\n").split("\t")
            if len(parts) == 2 and parts[1]:
                out[parts[1]] = int(parts[0])
    return out


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--game", default=DEFAULT_GAME)
    ap.add_argument("--out", default=os.path.join(ROOT, "out", "m0"))
    args = ap.parse_args()

    game = os.path.abspath(require_game(args.game))
    out_dir = os.path.abspath(args.out)
    if os.path.commonpath([game, out_dir]) == game:
        sys.exit("recusado: a saída não pode ficar dentro da pasta do jogo")
    os.makedirs(out_dir, exist_ok=True)

    dw = DataWin(os.path.join(game, "data.win"))
    checks: list[tuple[str, object, object, bool]] = []

    def check(label, got, expected, ok=None):
        checks.append((label, got, expected, (got == expected) if ok is None else ok))

    # --- chunks ---
    chunk_info = {n: dw.chunks[n].length for n in dw.chunk_order}
    check("ordem dos chunks", " ".join(dw.chunk_order), " ".join(EXPECTED_CHUNKS))

    # --- GEN8 ---
    gen = dw.gen8()
    check("bytecode", gen["bytecode_version"], 17)
    check("nome interno", gen["name"], "PizzaTower_GM2")
    check("janela", f'{gen["window_width"]}x{gen["window_height"]}', "960x540")

    # --- contagens ---
    counts = {
        "SPRT": len(dw.chunk_ptrs("SPRT")),
        "BGND": len(dw.chunk_ptrs("BGND")),
        "OBJT": len(dw.chunk_ptrs("OBJT")),
        "SCPT": len(dw.chunk_ptrs("SCPT")),
        "ROOM": len(dw.chunk_ptrs("ROOM")),
        "TPAG": len(dw.chunk_ptrs("TPAG")),
        "FONT": len(dw.chunk_ptrs("FONT")),
        "SHDR": len(dw.chunk_ptrs("SHDR")),
        "TXTR": len(dw.chunk_ptrs("TXTR")),
        "SOND": len(dw.chunk_ptrs("SOND")),
        "AUDO": len(dw.chunk_ptrs("AUDO")),
        "PATH": len(dw.chunk_ptrs("PATH")),
        "TMLN": len(dw.chunk_ptrs("TMLN")),
        "EXTN": len(dw.chunk_ptrs("EXTN")),
        "STRG": len(dw.chunk_ptrs("STRG")),
        "GLOB": len(dw.chunk_ptrs("GLOB")),
    }
    code = dw.code_entries()
    counts["CODE"] = len(code)
    for k, v in {"SPRT": 4640, "BGND": 147, "OBJT": 1229, "SCPT": 2515, "ROOM": 849,
                 "TPAG": 31554, "FONT": 4, "SHDR": 18, "CODE": 12708, "TXTR": 287}.items():
        check(f"{k} (quantidade)", counts[k], v)
    check("ROOM ≈ 57 MB", round(chunk_info["ROOM"] / 2**20, 1), "~57",
          ok=abs(chunk_info["ROOM"] / 2**20 - 57) < 3)

    # --- shaders ---
    shaders = dw.names_of("SHDR")
    check("nomes dos shaders", len(set(shaders) & EXPECTED_SHADERS), len(EXPECTED_SHADERS))

    # --- código ---
    code_names = {c.name for c in code}
    check("gml_Object_obj_player_Step_0 existe", "gml_Object_obj_player_Step_0" in code_names, True)
    code_bytes = sum(c.length for c in code)

    # --- extensões ---
    ext_names = []
    for p in dw.chunk_ptrs("EXTN"):
        cand = [dw.string_at(dw.u32(p + 4 * k)) for k in range(4) if dw.is_string_ptr(dw.u32(p + 4 * k))]
        ext_names.append(next((c for c in cand if c), "?") if len(cand) < 2 else cand[1])
    for e in ("Steamworks", "gameframe_native", "fmod_gms"):
        check(f"extensão {e}", any(e.lower() in (n or "").lower() for n in ext_names), True)

    # --- texturas ---
    pages = dw.texture_pages()
    fmt_count = collections.Counter(p.fmt for p in pages)
    size_count = collections.Counter(f"{p.width}x{p.height}" for p in pages)
    rgba_bytes = sum(p.width * p.height * 4 for p in pages)
    check("texturas em 2zoq (bz2+QOI)", fmt_count.get("bz2qoi", 0), len(pages),
          ok=fmt_count.get("bz2qoi", 0) >= len(pages) * 0.9)
    tgin_ver, groups = dw.texture_groups()
    check("TGIN versão", tgin_ver, 1)
    check("texture groups ≈ 36", len(groups), "~36", ok=30 <= len(groups) <= 42)
    gmap = {g.name: len(g.texture_pages) for g in groups}
    for name, n in {"Default": 38, "playergroup": 15, "hubgroup": 31, "bossgroup": 19,
                    "kidspartygroup": 25, "freezergroup": 23}.items():
        check(f"grupo {name} (páginas)", gmap.get(name), n)

    # --- funções: built-ins vs scripts ---
    script_names = set(dw.names_of("SCPT"))
    funcs = dw.functions()
    builtins = {}
    for f in funcs:
        n = f["name"] or ""
        if n.startswith(INTERNAL_PREFIXES) or n in script_names:
            continue
        builtins[n] = builtins.get(n, 0) + f["occurrences"]
    tsv = load_tsv(os.path.join(ROOT, "docs", "pizzatower_builtins.tsv"))
    only_win = sorted(set(builtins) - set(tsv))
    only_tsv = sorted(set(tsv) - set(builtins))
    usage_diff = sorted(n for n in set(builtins) & set(tsv) if builtins[n] != tsv[n])
    check("built-ins (quantidade)", len(builtins), 556)
    check("built-ins = TSV", (len(only_win), len(only_tsv)), (0, 0))
    check("usos por built-in = TSV", len(usage_diff), 0)

    variables = dw.variables()

    # --- banks ---
    bank_dir = os.path.join(game, "sound", "Desktop")
    banks = {}
    for b in ("Master.bank", "Master.strings.bank", "music.bank", "sfx.bank"):
        p = os.path.join(bank_dir, b)
        if not os.path.exists(p):
            banks[b] = None
            continue
        with open(p, "rb") as fh:
            data = fh.read()
        banks[b] = {"bytes": len(data), "fsb5": data.count(b"FSB5")}
    check("banks presentes", all(banks.values()), True)

    # --- relatório ---
    passed = sum(1 for c in checks if c[3])
    report = {
        "gen8": {k: v for k, v in gen.items() if k != "room_order"},
        "room_order_len": len(gen["room_order"]),
        "chunks": chunk_info,
        "counts": counts,
        "code_bytes": code_bytes,
        "variables": len(variables),
        "functions_total": len(funcs),
        "builtins": len(builtins),
        "builtins_only_in_datawin": only_win,
        "builtins_only_in_tsv": only_tsv,
        "builtins_usage_mismatch": {n: [builtins[n], tsv[n]] for n in usage_diff},
        "extensions": ext_names,
        "texture_formats": dict(fmt_count),
        "texture_sizes": dict(size_count),
        "texture_rgba_gib": round(rgba_bytes / 2**30, 2),
        "texture_groups": gmap,
        "banks": banks,
        "checks": [{"check": c[0], "got": str(c[1]), "expected": str(c[2]), "ok": c[3]} for c in checks],
    }
    with open(os.path.join(out_dir, "report.json"), "w", encoding="utf-8") as fh:
        json.dump(report, fh, indent=2, ensure_ascii=False)

    md = ["# Relatório M0 — data.win", "", f"**{passed}/{len(checks)} verificações OK**", "",
          "| verificação | obtido | esperado | |", "|---|---|---|---|"]
    md += [f"| {c[0]} | {c[1]} | {c[2]} | {'✅' if c[3] else '❌'} |" for c in checks]
    md += ["", "## Chunks (bytes)", "", "| chunk | tamanho |", "|---|---:|"]
    md += [f"| {n} | {chunk_info[n]:,} |" for n in dw.chunk_order]
    md += ["", "## Contagens", ""] + [f"- {k}: {v:,}" for k, v in counts.items()]
    md += [f"- bytecode total: {code_bytes:,} bytes", f"- VARI: {len(variables):,}",
           f"- FUNC: {len(funcs):,} (built-ins: {len(builtins)})",
           f"- extensões: {', '.join(map(str, ext_names))}", "",
           "## Texturas", "", f"- formatos: {dict(fmt_count)}", f"- tamanhos: {dict(size_count)}",
           f"- RGBA descomprimido: {report['texture_rgba_gib']} GiB", "",
           "| grupo | páginas |", "|---|---:|"]
    md += [f"| {g} | {n} |" for g, n in sorted(gmap.items(), key=lambda x: -x[1])]
    md += ["", "## Banks FMOD", ""] + [f"- {b}: {v}" for b, v in banks.items()]
    if only_win or only_tsv or usage_diff:
        md += ["", "## Diferenças de built-ins vs TSV", "",
               f"- só no data.win: {only_win}", f"- só no TSV: {only_tsv}",
               f"- usos diferentes: {report['builtins_usage_mismatch']}"]
    with open(os.path.join(out_dir, "report.md"), "w", encoding="utf-8") as fh:
        fh.write("\n".join(md) + "\n")

    print(f"M0: {passed}/{len(checks)} verificações OK -> {os.path.relpath(out_dir, ROOT)}/report.md")
    for c in checks:
        if not c[3]:
            print(f"  FALHOU: {c[0]}: obtido={c[1]} esperado={c[2]}")
    dw.close()
    return 0 if passed == len(checks) else 1


if __name__ == "__main__":
    sys.exit(main())
