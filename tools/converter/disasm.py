# SPDX-License-Identifier: GPL-3.0-or-later
"""M1: disassembler do bytecode GameMaker v17 (GMS 2.3+).

Uso:
    python tools/converter/disasm.py gml_Object_obj_player_Step_0      # grava em out/m1/<nome>.asm
    python tools/converter/disasm.py --check-all                       # decodifica todas as entradas CODE
    python tools/converter/disasm.py --list obj_player                 # lista entradas cujo nome contém o texto

Formato das instruções documentado em docs/bytecode17.md.
"""
from __future__ import annotations

import argparse
import collections
import os
import struct
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from datawin import DataWin  # noqa: E402
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from gamedir import require_game  # noqa: E402

DEFAULT_GAME = ""   # vazio: acha a instalação da Steam (tools/gamedir.py)
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))

# ---- tabelas ---------------------------------------------------------------
OPCODES = {
    0x07: "conv", 0x08: "mul", 0x09: "div", 0x0A: "rem", 0x0B: "mod", 0x0C: "add",
    0x0D: "sub", 0x0E: "and", 0x0F: "or", 0x10: "xor", 0x11: "neg", 0x12: "not",
    0x13: "shl", 0x14: "shr", 0x15: "cmp", 0x45: "pop", 0x86: "dup", 0x9C: "ret",
    0x9D: "exit", 0x9E: "popz", 0xB6: "b", 0xB7: "bt", 0xB8: "bf", 0xBA: "pushenv",
    0xBB: "popenv", 0xC0: "push", 0xC1: "pushloc", 0xC2: "pushglb", 0xC3: "pushbltn",
    0x84: "pushi", 0xD9: "call", 0x99: "callv", 0xFF: "break",
}
TYPES = {0: "d", 1: "f", 2: "i", 3: "l", 4: "b", 5: "v", 6: "s", 7: "inst", 0xF: "e"}
TYPE_SIZE = {0: 8, 1: 4, 2: 4, 3: 8, 4: 4, 5: 4, 6: 4, 0xF: 0}
CMP = {1: "LT", 2: "LTE", 3: "EQ", 4: "NEQ", 5: "GTE", 6: "GT"}
INSTANCES = {-1: "self", -2: "other", -3: "all", -4: "noone", -5: "global", -6: "builtin",
             -7: "local", -9: "stacktop", -15: "arg", -16: "static"}
VARREF = {0x00: "array", 0x80: "stacktop", 0xA0: "", 0xE0: "instance",
          0x10: "arraypushaf", 0x90: "arraypopaf"}
BREAKS = {-1: "chkindex", -2: "pushaf", -3: "popaf", -4: "pushac", -5: "setowner",
          -6: "isstaticok", -7: "setstatic", -8: "savearef", -9: "restorearef",
          -10: "chknullish", -11: "pushref"}
BRANCHES = {0xB6, 0xB7, 0xB8, 0xBA, 0xBB}
PUSHES = {0xC0, 0xC1, 0xC2, 0xC3, 0x84}


class DecodeError(Exception):
    pass


class Disassembler:
    def __init__(self, dw: DataWin):
        self.dw = dw
        self.strings = [dw.string_at(p + 4) for p in dw.chunk_ptrs("STRG")]
        self.objects = dw.names_of("OBJT")
        self.vars = dw.variables()
        self.funcs = dw.functions()
        self.code = dw.code_entries()
        self.code_by_name = {c.name: c for c in self.code}
        # Cada referência forma uma cadeia: o operando guarda (27 bits) a distância
        # até a próxima ocorrência, a partir do endereço da instrução.
        self.var_at: dict[int, int] = {}
        self.func_at: dict[int, int] = {}
        vari = dw.chunks["VARI"].offset
        for i in range(len(self.vars)):
            e = vari + 12 + i * 20
            self._walk_chain(dw.u32(e + 16), dw.u32(e + 12), i, self.var_at, operand_addr=False)
        func = dw.chunks["FUNC"].offset
        for i in range(len(self.funcs)):
            e = func + 4 + i * 12
            self._walk_chain(dw.u32(e + 8), dw.u32(e + 4), i, self.func_at, operand_addr=True)
        # Entradas filhas (funções anônimas, construtores) compartilham o blob do pai.
        self.blobs: dict[int, list] = collections.defaultdict(list)
        for c in self.code:
            self.blobs[c.bytecode_offset].append(c)

    def _walk_chain(self, addr: int, count: int, idx: int, table: dict, operand_addr: bool) -> None:
        # Verificado no data.win (bytecode 17): VARI.first_address aponta para a
        # instrução; FUNC.first_address aponta para o operando (instrução - 4 bytes).
        # Em ambos, os 27 bits baixos do operando são a distância até a próxima ocorrência.
        if operand_addr:
            addr -= 4
        for _ in range(count):
            table[addr] = idx
            addr += self.dw.u32(addr + 4) & 0x07FFFFFF

    # ---- nomes ----
    def inst_name(self, v: int) -> str:
        if v in INSTANCES:
            return INSTANCES[v]
        if 0 <= v < len(self.objects):
            return self.objects[v]
        return f"inst{v}"

    def var_name(self, addr: int, inst: int, operand: int) -> str:
        idx = self.var_at.get(addr)
        if idx is None:
            raise DecodeError(f"referência de variável não resolvida em 0x{addr:x}")
        kind = VARREF.get((operand >> 24) & 0xF8, f"ref{(operand >> 24) & 0xF8:#x}")
        prefix = f"[{kind}]" if kind else ""
        return f"{prefix}{self.inst_name(inst)}.{self.vars[idx]['name']}"

    # ---- decodificação ----
    def decode(self, addr: int) -> tuple[int, str, int | None, int]:
        """Retorna (tamanho, texto, alvo_de_desvio, opcode)."""
        u32 = self.dw.u32
        w = u32(addr)
        op = w >> 24
        name = OPCODES.get(op)
        if name is None:
            raise DecodeError(f"opcode desconhecido 0x{op:02x} em 0x{addr:x}")
        t1, t2 = (w >> 16) & 0xF, (w >> 20) & 0xF
        low = w & 0xFFFF
        slow = low - 0x10000 if low & 0x8000 else low

        if op in BRANCHES:
            if op == 0xBB and (w & 0xFFFFFF) == 0xF00000:
                return 4, "popenv [drop]", None, op
            off = w & 0x7FFFFF
            if off & 0x400000:
                off -= 0x800000
            target = addr + off * 4
            return 4, name, target, op

        if op in PUSHES:
            tn = TYPES.get(t1, f"?{t1}")
            if t1 not in TYPE_SIZE:
                raise DecodeError(f"tipo inválido {t1} em push 0x{addr:x}")
            size = 4 + TYPE_SIZE[t1]
            o = addr + 4
            if t1 == 0xF:
                arg = str(slow)
            elif t1 == 0:
                arg = repr(struct.unpack_from("<d", self.dw.buf, o)[0])
            elif t1 == 1:
                arg = repr(struct.unpack_from("<f", self.dw.buf, o)[0])
            elif t1 == 2:
                if addr in self.func_at:
                    arg = f"[function]{self.funcs[self.func_at[addr]]['name']}"
                else:
                    arg = str(self.dw.i32(o))
            elif t1 == 3:
                arg = str(struct.unpack_from("<q", self.dw.buf, o)[0])
            elif t1 == 4:
                arg = "true" if u32(o) else "false"
            elif t1 == 6:
                s = u32(o)
                if s >= len(self.strings):
                    raise DecodeError(f"string {s} fora da tabela em 0x{addr:x}")
                arg = '"' + self.strings[s].replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n") + '"'
            else:  # variável
                arg = self.var_name(addr, slow, u32(o))
            return size, f"{name}.{tn} {arg}", None, op

        if op == 0x45:  # pop
            if t1 == 0xF:  # pop.e.v N  -> troca na pilha, sem operando
                return 4, f"pop.e.{TYPES.get(t2, t2)} {low}", None, op
            return 8, f"pop.{TYPES.get(t1, t1)}.{TYPES.get(t2, t2)} {self.var_name(addr, slow, u32(addr + 4))}", None, op

        if op == 0xD9:  # call
            idx = self.func_at.get(addr)
            if idx is None:
                raise DecodeError(f"chamada não resolvida em 0x{addr:x}")
            return 8, f"call.{TYPES.get(t1, t1)} {self.funcs[idx]['name']}(argc={low})", None, op

        if op == 0x99:
            return 4, f"callv.{TYPES.get(t1, t1)} {low}", None, op

        if op == 0x86:  # dup
            extra = (w >> 8) & 0xFF
            size = w & 0xFF
            return 4, f"dup.{TYPES.get(t1, t1)} {size}" + (f" {extra}" if extra else ""), None, op

        if op == 0x15:
            return 4, f"cmp.{TYPES.get(t1, t1)}.{TYPES.get(t2, t2)} {CMP.get((w >> 8) & 0xFF, '?')}", None, op

        if op == 0xFF:
            bname = BREAKS.get(slow, f"break{slow}")
            if t1 == 2:  # variante com operando (pushref / referência de asset)
                return 8, f"{bname}.i {self.dw.i32(addr + 4)}", None, op
            return 4, f"{bname}.{TYPES.get(t1, t1)}", None, op

        if op in (0x9C, 0x9D, 0x9E, 0x11, 0x12):
            return 4, f"{name}.{TYPES.get(t1, t1)}", None, op

        # binários e conv: dois tipos
        return 4, f"{name}.{TYPES.get(t1, t1)}.{TYPES.get(t2, t2)}", None, op

    def decode_blob(self, start: int, length: int):
        """Decodifica [start, start+length). Retorna lista de (addr, tam, texto, alvo)."""
        out = []
        addr, end = start, start + length
        while addr < end:
            size, text, target, _ = self.decode(addr)
            out.append((addr, size, text, target))
            addr += size
        if addr != end:
            raise DecodeError(f"última instrução passa do fim do blob (0x{addr:x} > 0x{end:x})")
        return out

    def parent_of(self, entry):
        sibs = self.blobs[entry.bytecode_offset]
        return max(sibs, key=lambda c: c.length)

    def listing(self, name: str) -> str:
        entry = self.code_by_name[name]
        parent = self.parent_of(entry)
        base = parent.bytecode_offset
        instrs = self.decode_blob(base, parent.length)
        children = {base + c.offset_in_blob: c.name for c in self.blobs[base] if c is not parent}
        labels = {t for *_, t in instrs if t is not None}
        label_name = {t: f"L{(t - base) // 4}" for t in sorted(labels)}

        lines = [f"; {entry.name}"]
        if parent is not entry:
            lines.append(f"; entrada filha de {parent.name}, começa em +0x{entry.offset_in_blob:x}")
        lines.append(f"; blob {parent.length} bytes, locals={parent.locals_count}, args={parent.args_count}")
        for c in self.blobs[base]:
            if c is not parent:
                lines.append(f";   filha +0x{c.offset_in_blob:05x} {c.name} (args={c.args_count}, locals={c.locals_count})")
        lines.append("")
        for addr, size, text, target in instrs:
            if addr in children:
                lines.append(f"\n; ---- {children[addr]} ----")
            if addr in label_name:
                lines.append(f"{label_name[addr]}:")
            if target is not None:
                text += f" {label_name[target]}"
            lines.append(f"  {addr - base:05x}  {text}")
        if base + parent.length in label_name:
            lines.append(f"{label_name[base + parent.length]}:  ; fim")
        return "\n".join(lines) + "\n"

    def check_all(self) -> dict:
        stats = collections.Counter()
        errors = []
        seen = set()
        for c in self.code:
            if c.bytecode_offset in seen:
                continue
            seen.add(c.bytecode_offset)
            parent = self.parent_of(c)
            base = parent.bytecode_offset
            try:
                instrs = self.decode_blob(base, parent.length)
            except DecodeError as ex:
                errors.append(f"{parent.name}: {ex}")
                continue
            starts = {a for a, *_ in instrs} | {base + parent.length}
            for c2 in self.blobs[base]:
                if base + c2.offset_in_blob not in starts:
                    errors.append(f"{c2.name}: início da filha fora de limite de instrução")
            for addr, _, text, target in instrs:
                stats[text.split(" ")[0]] += 1
                if target is not None and target not in starts:
                    errors.append(f"{parent.name}: desvio em 0x{addr - base:x} para fora de instrução")
            stats["#blobs"] += 1
            stats["#instr"] += len(instrs)
        refs_var = len(self.var_at)
        refs_func = len(self.func_at)
        exp_var = sum(v["occurrences"] for v in self.vars)
        exp_func = sum(f["occurrences"] for f in self.funcs)
        return {"stats": stats, "errors": errors, "var_refs": (refs_var, exp_var),
                "func_refs": (refs_func, exp_func)}


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("names", nargs="*")
    ap.add_argument("--game", default=DEFAULT_GAME)
    ap.add_argument("--out", default=os.path.join(ROOT, "out", "m1"))
    ap.add_argument("--check-all", action="store_true")
    ap.add_argument("--list", metavar="TEXTO")
    ap.add_argument("--dump-all", action="store_true", help="grava todas as entradas em out/m1/all.asm (para grep)")
    args = ap.parse_args()

    dw = DataWin(os.path.join(require_game(args.game), "data.win"))
    d = Disassembler(dw)

    if args.list:
        hits = [c.name for c in d.code if args.list in c.name]
        print("\n".join(hits[:200]) + (f"\n... (+{len(hits) - 200})" if len(hits) > 200 else ""))
        return 0

    if args.dump_all:
        os.makedirs(args.out, exist_ok=True)
        with open(os.path.join(args.out, "all.asm"), "w", encoding="utf-8") as fh:
            for c in d.code:
                try:
                    fh.write(d.listing(c.name) + "\n")
                except Exception as e:  # noqa: BLE001
                    fh.write(f"; {c.name}: erro {e}\n")
        print("ok: out/m1/all.asm")
        return 0

    if args.check_all:
        r = d.check_all()
        s = r["stats"]
        print(f"blobs: {s['#blobs']}  instruções: {s['#instr']}")
        print(f"refs de variável resolvidas: {r['var_refs'][0]} / ocorrências declaradas {r['var_refs'][1]}")
        print(f"refs de função resolvidas:   {r['func_refs'][0]} / ocorrências declaradas {r['func_refs'][1]}")
        os.makedirs(args.out, exist_ok=True)
        with open(os.path.join(args.out, "check_all.txt"), "w", encoding="utf-8") as fh:
            fh.write("\n".join(f"{v:9d} {k}" for k, v in s.most_common()) + "\n\n")
            fh.write("\n".join(r["errors"]) + "\n")
        print(f"erros: {len(r['errors'])}  (detalhes em {os.path.relpath(args.out, ROOT)}/check_all.txt)")
        for e in r["errors"][:10]:
            print("  " + e)
        return 0 if not r["errors"] else 1

    os.makedirs(args.out, exist_ok=True)
    for n in args.names:
        if n not in d.code_by_name:
            print(f"não encontrado: {n}")
            continue
        path = os.path.join(args.out, n + ".asm")
        text = d.listing(n)
        with open(path, "w", encoding="utf-8") as fh:
            fh.write(text)
        print(f"{n}: {text.count(chr(10))} linhas -> {os.path.relpath(path, ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
