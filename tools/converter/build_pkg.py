# SPDX-License-Identifier: GPL-3.0-or-later
"""Conversor: data.win do usuário -> pacote big-endian para o runtime (PC e PS3).

Uso:
    python tools/converter/build_pkg.py [--game DIR] [--out out/pkg] [--no-textures]

Saída (formato em docs/package_format.md):
    out/pkg/game.ptp      tabelas + bytecode pré-resolvido (big-endian)
    out/pkg/tex/NNN.qoi   páginas de textura (QOI do GameMaker, já sem bzip2)
"""
from __future__ import annotations

import argparse
import bz2
import os
import shutil
import struct
import sys
import time

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from datawin import DataWin  # noqa: E402
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from gamedir import require_game  # noqa: E402
from disasm import Disassembler, PUSHES, TYPE_SIZE  # noqa: E402

DEFAULT_GAME = ""   # vazio: acha a instalação da Steam (tools/gamedir.py)
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
PKG_VERSION = 1
FUNCREF_FLAG = 0x8000  # bit nos 16 baixos de push.i: operando é índice de FUN
N_EVENT_TYPES = 15
LAYER_WORDS = 24
LOG = print   # o conversor com janela troca por uma função que escreve na tela


class Sec:
    """Acumula uma seção big-endian."""

    def __init__(self):
        self.b = bytearray()

    def u32(self, *vs):
        for v in vs:
            self.b += struct.pack(">I", v & 0xFFFFFFFF)

    def i32(self, *vs):
        for v in vs:
            self.b += struct.pack(">i", v)

    def f32(self, *vs):
        for v in vs:
            self.b += struct.pack(">f", v)

    def raw(self, data: bytes):
        self.b += data

    def align(self, n=4):
        while len(self.b) % n:
            self.b.append(0)


class Converter:
    def __init__(self, dw: DataWin):
        self.dw = dw
        self.d = Disassembler(dw)
        strg = dw.chunk_ptrs("STRG")
        self.str_index = {p + 4: i for i, p in enumerate(strg)}  # ptr do texto -> índice
        self.n_strings = len(strg)
        self.tpag_index = {p: i for i, p in enumerate(dw.chunk_ptrs("TPAG"))}
        self.sections: dict[str, Sec] = {}

    def s(self, ptr: int) -> int:
        """Ponteiro de string -> índice na tabela STR (0xFFFFFFFF = nulo)."""
        if ptr == 0:
            return 0xFFFFFFFF
        return self.str_index[ptr]

    def sec(self, tag: str) -> Sec:
        assert len(tag) == 4
        self.sections[tag] = Sec()
        return self.sections[tag]

    # ------------------------------------------------------------------ GEN
    def gen(self):
        dw = self.dw
        o = dw.chunks["GEN8"].offset
        g = dw.gen8()
        ro = o + 128
        n = dw.u32(ro)
        fps = struct.unpack_from("<f", dw.buf, ro + 4 + 4 * n + 40)[0]
        s = self.sec("GEN ")
        s.u32(self.s(dw.u32(o + 40)), g["window_width"], g["window_height"])
        s.f32(fps)
        s.u32(len(g["room_order"]), *g["room_order"])

    def strings(self):
        dw = self.dw
        s = self.sec("STR ")
        data = bytearray()
        offs = []
        for p in dw.chunk_ptrs("STRG"):
            n = dw.u32(p)
            offs.append(len(data))
            data += dw.buf[p + 4:p + 4 + n] + b"\0"
        s.u32(len(offs), *offs)
        s.raw(bytes(data))
        s.align()

    def variables_functions(self):
        dw = self.dw
        vari = dw.chunks["VARI"].offset
        s = self.sec("VAR ")
        n = len(self.d.vars)
        s.u32(n, dw.u32(vari), dw.u32(vari + 8))  # count, instance var count, max locals
        for i in range(n):
            e = vari + 12 + i * 20
            s.u32(self.s(dw.u32(e)))
            s.i32(dw.i32(e + 4), dw.i32(e + 8))
        code_idx = {c.name: i for i, c in enumerate(self.d.code)}
        f = self.sec("FUN ")
        func = dw.chunks["FUNC"].offset
        f.u32(len(self.d.funcs))
        for i, fn in enumerate(self.d.funcs):
            e = func + 4 + i * 12
            f.u32(self.s(dw.u32(e)))
            f.i32(code_idx.get(fn["name"], -1))

    # ------------------------------------------------------------------ CODE
    def code(self):
        dw, d = self.dw, self.d
        blob_ids = {}
        bcode = bytearray()
        blobs = []
        for base, ents in d.blobs.items():
            parent = d.parent_of(ents[0])
            blob_ids[base] = len(blobs)
            start = len(bcode)
            bcode += self._rewrite(base, parent.length)
            blobs.append((start, parent.length))
        c = self.sec("CODE")
        c.u32(len(d.code))
        for e in d.code:
            c.u32(self.s(dw.u32(self._code_ptr(e))), blob_ids[e.bytecode_offset], e.offset_in_blob)
            c.u32((e.locals_count << 16) | e.args_count)
        b = self.sec("BLOB")
        b.u32(len(blobs))
        for st, ln in blobs:
            b.u32(st, ln)
        self.sec("BCOD").raw(bytes(bcode))

    def _code_ptr(self, entry):
        if not hasattr(self, "_code_ptrs"):
            self._code_ptrs = {}
            for p in self.dw.chunk_ptrs("CODE"):
                self._code_ptrs[self.dw.string_at(self.dw.u32(p))] = p
        return self._code_ptrs[entry.name]

    def _rewrite(self, base: int, length: int) -> bytes:
        dw, d = self.dw, self.d
        out = bytearray()
        a, end = base, base + length
        while a < end:
            size, _, _, op = d.decode(a)
            w = dw.u32(a)
            t1 = (w >> 16) & 0xF
            if op in PUSHES:
                if t1 == 2 and a in d.func_at:
                    out += struct.pack(">I", w | FUNCREF_FLAG)
                    out += struct.pack(">I", d.func_at[a])
                else:
                    out += struct.pack(">I", w)
                    o = a + 4
                    if t1 == 0:
                        out += struct.pack(">d", struct.unpack_from("<d", dw.buf, o)[0])
                    elif t1 == 3:
                        out += struct.pack(">q", struct.unpack_from("<q", dw.buf, o)[0])
                    elif t1 == 5:
                        out += struct.pack(">I", (dw.u32(o) & 0xF8000000) | d.var_at[a])
                    elif TYPE_SIZE.get(t1, 0) == 4:
                        out += struct.pack(">I", dw.u32(o))
            elif op == 0x45 and size == 8:
                out += struct.pack(">I", w)
                out += struct.pack(">I", (dw.u32(a + 4) & 0xF8000000) | d.var_at[a])
            elif op == 0xD9:
                out += struct.pack(">I", w)
                out += struct.pack(">I", d.func_at[a])
            else:
                out += struct.pack(">I", w)
                if size == 8:
                    out += struct.pack(">I", dw.u32(a + 4))
            a += size
        assert len(out) == length
        return bytes(out)

    # ------------------------------------------------------------------ scripts / globais
    def scripts(self):
        dw = self.dw
        s = self.sec("SCPT")
        ptrs = dw.chunk_ptrs("SCPT")
        s.u32(len(ptrs))
        for p in ptrs:
            cid = dw.i32(p + 4)
            s.u32(self.s(dw.u32(p)))
            s.i32(cid & 0x7FFFFFFF if cid != -1 else -1)
        g = self.sec("GLOB")
        c = dw.chunks["GLOB"].offset
        g.u32(len(dw.chunk_ptrs("GLOB")), *dw.chunk_ptrs("GLOB"))

    # ------------------------------------------------------------------ objetos
    def objects(self):
        dw = self.dw
        o = self.sec("OBJT")
        ev = self.sec("EVNT")
        ptrs = dw.chunk_ptrs("OBJT")
        o.u32(len(ptrs))
        n_ev = 0
        for p in ptrs:
            f = [dw.u32(p + 4 * k) for k in range(21)]
            nverts = f[17]
            evl = p + 84 + nverts * 8
            types = dw.ptr_list(evl)
            assert len(types) == N_EVENT_TYPES, (dw.string_at(f[0]), len(types))
            o.u32(self.s(f[0]))
            o.i32(dw.i32(p + 4))  # sprite
            o.u32(f[2], f[3], f[4])  # visible, managed, solid
            o.i32(dw.i32(p + 20), )  # depth
            o.u32(f[6])  # persistent
            o.i32(dw.i32(p + 28), dw.i32(p + 32))  # parent, mask
            starts, counts = [], []
            for tp in types:
                evs = dw.ptr_list(tp)
                starts.append(n_ev)
                counts.append(len(evs))
                for e in evs:
                    sub = dw.u32(e)
                    acts = dw.ptr_list(e + 4)
                    cid = dw.i32(acts[0] + 32) if acts else -1
                    ev.u32(sub)
                    ev.i32(cid)
                    n_ev += 1
            o.u32(*starts)
            o.u32(*counts)

    # ------------------------------------------------------------------ sprites / tpag / backgrounds
    def sprites(self):
        dw = self.dw
        s = self.sec("SPRT")
        fr = self.sec("FRAM")
        mk = self.sec("MASK")
        ptrs = dw.chunk_ptrs("SPRT")
        s.u32(len(ptrs))
        n_fr = 0
        for p in ptrs:
            w, h = dw.u32(p + 4), dw.u32(p + 8)
            assert dw.i32(p + 56) == -1, "sprite sem marcador GMS2"
            ver, stype = dw.u32(p + 60), dw.u32(p + 64)
            speed = struct.unpack_from("<f", dw.buf, p + 68)[0]
            speed_type = dw.u32(p + 72)
            q = p + 76
            if ver >= 2:
                q += 4
            if ver >= 3:
                q += 4
            frames = dw.ptr_list(q) if stype == 0 else []
            q += 4 + 4 * len(frames)
            nmask = dw.u32(q) if stype == 0 else 0
            mask_bytes = ((w + 7) // 8) * h
            mask_off = len(mk.b)
            if nmask:
                mk.raw(bytes(dw.buf[q + 4:q + 4 + nmask * mask_bytes]))
            s.u32(self.s(dw.u32(p)), w, h)
            s.i32(dw.i32(p + 12), dw.i32(p + 16), dw.i32(p + 20), dw.i32(p + 24))  # margens L R B T
            s.u32(dw.u32(p + 40), dw.u32(p + 44))  # bboxmode, sepmasks
            s.i32(dw.i32(p + 48), dw.i32(p + 52))  # origin
            s.f32(speed)
            s.u32(speed_type, n_fr, len(frames), mask_off, nmask)
            for fp in frames:
                fr.u32(self.tpag_index[fp])
            n_fr += len(frames)
        mk.align()

    def tpag(self):
        dw = self.dw
        t = self.sec("TPAG")
        ptrs = dw.chunk_ptrs("TPAG")
        t.u32(len(ptrs))
        for p in ptrs:
            vals = struct.unpack_from("<11H", dw.buf, p)
            t.raw(struct.pack(">11H", *vals) + b"\0\0")

    def backgrounds(self):
        dw = self.dw
        s = self.sec("BGND")
        ids = self.sec("TILE")
        ptrs = dw.chunk_ptrs("BGND")
        s.u32(len(ptrs))
        n_ids = 0
        for p in ptrs:
            tp = dw.u32(p + 16)
            f = [dw.u32(p + 4 * k) for k in range(16)]
            tw, th, bx, by, cols, items, count = f[6], f[7], f[8], f[9], f[10], f[11], f[12]
            frame_len = dw.u64(p + 56)
            s.u32(self.s(f[0]), self.tpag_index.get(tp, 0xFFFFFFFF), tw, th, bx, by, cols, items, count,
                  frame_len & 0xFFFFFFFF, n_ids)
            total = count * items
            ids.u32(*struct.unpack_from(f"<{total}I", dw.buf, p + 64))
            n_ids += total

    # ------------------------------------------------------------------ fontes
    def fonts(self):
        dw = self.dw
        f = self.sec("FONT")
        g = self.sec("FGLY")
        ptrs = dw.chunk_ptrs("FONT")
        f.u32(len(ptrs))
        ng = 0
        for p in ptrs:
            glyphs = dw.ptr_list(p + 48)
            lineh = 0
            for gp in glyphs:
                ch, x, y, w, h = struct.unpack_from("<5H", dw.buf, gp)
                shift, off = struct.unpack_from("<2h", dw.buf, gp + 10)
                g.u32(ch, x, y, w, h)
                g.i32(shift, off)
                lineh = max(lineh, h)
            f.u32(self.s(dw.u32(p)), self.tpag_index.get(dw.u32(p + 28), 0xFFFFFFFF), ng, len(glyphs), lineh,
                  dw.u32(p + 44))
            ng += len(glyphs)

    # ------------------------------------------------------------------ texturas
    def textures(self, out_dir: str, write_files: bool):
        dw = self.dw
        pages = dw.texture_pages()
        _, groups = dw.texture_groups()
        page_group = [0xFFFFFFFF] * len(pages)
        for gi, g in enumerate(groups):
            for pg in g.texture_pages:
                if page_group[pg] == 0xFFFFFFFF:
                    page_group[pg] = gi
        t = self.sec("TXTR")
        t.u32(len(pages))
        tex_dir = os.path.join(out_dir, "tex")
        os.makedirs(tex_dir, exist_ok=True)
        total = 0
        t0 = time.time()
        for pg in pages:
            if pg.fmt != "bz2qoi":
                raise SystemExit(f"página {pg.index}: formato {pg.fmt} não suportado ainda")
            path = os.path.join(tex_dir, f"{pg.index:03d}.qoi")
            if write_files and not os.path.exists(path):
                o = pg.data_offset + 12  # "2zoq" w h tamanho_descomprimido | BZh...
                assert dw.buf[o:o + 3] == b"BZh"
                dec = bz2.BZ2Decompressor()
                qoi = dec.decompress(dw.buf[o:])
                with open(path + ".tmp", "wb") as fh:
                    fh.write(qoi)
                os.replace(path + ".tmp", path)
                if pg.index % 20 == 0:
                    LOG(f"  textura {pg.index}/{len(pages)} ({time.time() - t0:.0f}s)")
            size = os.path.getsize(path) if os.path.exists(path) else 0
            total += size
            t.u32(pg.width, pg.height, page_group[pg.index], size)
        g = self.sec("TGRP")
        g.u32(len(groups))
        for gr in groups:
            g.u32(self.str_index_of(gr.name), len(gr.texture_pages), *gr.texture_pages)
        return total

    def str_index_of(self, text: str) -> int:
        if not hasattr(self, "_by_text"):
            self._by_text = {}
            for p, i in self.str_index.items():
                self._by_text.setdefault(self.dw.string_at(p), i)
        return self._by_text.get(text, 0xFFFFFFFF)

    # ------------------------------------------------------------------ rooms
    def rooms(self):
        dw = self.dw
        r = self.sec("ROOM")
        rv = self.sec("RVIW")
        ri = self.sec("RINS")
        rl = self.sec("RLAY")
        rid = self.sec("RLID")
        ra = self.sec("RASP")
        rt = self.sec("RTIL")
        ptrs = dw.chunk_ptrs("ROOM")
        r.u32(len(ptrs))
        n = collections_counter = {"v": 0, "i": 0, "l": 0, "id": 0, "a": 0, "t": 0}
        for p in ptrs:
            f = [dw.u32(p + 4 * k) for k in range(24)]
            views = dw.ptr_list(f[11])
            insts = dw.ptr_list(f[12])
            layers = dw.ptr_list(f[22])
            r.u32(self.s(f[0]), f[2], f[3], f[4], f[5], f[6], f[7])
            r.i32(dw.i32(p + 32))
            r.u32(f[9], n["v"], len(views), n["i"], len(insts), n["l"], len(layers))
            for vp in views:
                rv.u32(*[dw.u32(vp + 4 * k) for k in range(14)])
            n["v"] += len(views)
            for ip in insts:
                ri.u32(*[dw.u32(ip + 4 * k) for k in range(12)])
            n["i"] += len(insts)
            for lp in layers:
                self._layer(lp, rl, rid, ra, rt, n)
            n["l"] += len(layers)

    def _layer(self, lp, rl, rid, ra, rt, n):
        dw = self.dw
        h = [dw.u32(lp + 4 * k) for k in range(9)]
        ltype = h[2]
        q = lp + 36
        # campos de efeito (2022.1+): enabled, tipo (string), propriedades (lista inline)
        neff = dw.u32(q + 8)
        q += 12 + neff * 12
        rec = [self.s(h[0])] + h[1:9]
        if ltype == 1:  # background
            rec += [dw.u32(q + 4 * k) for k in range(10)]
        elif ltype == 2:  # instâncias
            ids = dw.id_list(q)
            rec += [n["id"], len(ids)]
            rid.u32(*ids)
            n["id"] += len(ids)
        elif ltype == 3:  # assets: só sprites por enquanto
            sprites = dw.ptr_list(dw.u32(q + 4))
            rec += [n["a"], len(sprites)]
            for sp in sprites:
                vals = [dw.u32(sp + 4 * k) for k in range(11)]
                vals[0] = self.s(vals[0])
                ra.u32(*vals)
            n["a"] += len(sprites)
        elif ltype == 4:  # tiles
            bg, tx, ty = dw.i32(q), dw.u32(q + 4), dw.u32(q + 8)
            rec += [bg & 0xFFFFFFFF, tx, ty, n["t"]]
            rt.u32(*struct.unpack_from(f"<{tx * ty}I", dw.buf, q + 12))
            n["t"] += tx * ty
        rec += [0] * (LAYER_WORDS - len(rec))
        rl.u32(*rec)

    # ------------------------------------------------------------------ saída
    def write(self, path: str):
        tags = list(self.sections)
        header = 12 + 12 * len(tags)
        off = header
        table = []
        for t in tags:
            self.sections[t].align()
            table.append((t, off, len(self.sections[t].b)))
            off += len(self.sections[t].b)
        with open(path + ".tmp", "wb") as fh:
            fh.write(b"PTP1" + struct.pack(">II", PKG_VERSION, len(tags)))
            for t, o, ln in table:
                fh.write(t.encode("ascii") + struct.pack(">II", o, ln))
            for t in tags:
                fh.write(self.sections[t].b)
        os.replace(path + ".tmp", path)
        return table


def export_shaders(dw: DataWin, out: str) -> int:
    """Grava os shaders GLSL 1.20 (versão desktop que o próprio GameMaker guarda no data.win)
    em out/shaders/NN.vert|.frag e a lista de nomes em out/shaders/names.txt.
    O backend OpenGL do PC compila esses textos; nada disso vai para o git."""
    d = os.path.join(out, "shaders")
    os.makedirs(d, exist_ok=True)
    names = []
    for i, p in enumerate(dw.chunk_ptrs("SHDR")):
        name = dw.string_at(dw.u32(p))
        vs, fs = dw.string_at(dw.u32(p + 16)), dw.string_at(dw.u32(p + 20))
        for ext, src in (("vert", vs), ("frag", fs)):
            with open(os.path.join(d, f"{i:02d}.{ext}"), "w", encoding="utf-8", newline="\n") as fh:
                fh.write(src.replace("\r\n", "\n"))
        names.append(f"{i} {name}")
    with open(os.path.join(d, "names.txt"), "w", encoding="utf-8") as fh:
        fh.write("\n".join(names) + "\n")
    return len(names)


def build(game: str, out: str, textures: bool = True, only_shaders: bool = False, log=print) -> None:
    """Converte a instalação do jogo em `game` para o pacote em `out` (ver o topo do arquivo)."""
    global LOG
    LOG = log
    game, out = os.path.abspath(game), os.path.abspath(out)
    if os.path.commonpath([game, out]) == game:
        raise SystemExit("recusado: a saída não pode ficar dentro da pasta do jogo")
    os.makedirs(out, exist_ok=True)
    # Só o PC: o runtime carrega o FMOD Studio e os .bank direto da instalação do usuário.
    with open(os.path.join(out, "pc_gamedir.txt"), "w", encoding="utf-8") as fh:
        fh.write(game + "\n")

    t0 = time.time()
    dw = DataWin(os.path.join(game, "data.win"))
    LOG(f"shaders: {export_shaders(dw, out)}")
    if only_shaders:
        return
    cv = Converter(dw)
    cv.gen(); cv.strings(); cv.variables_functions(); cv.code(); cv.scripts()
    cv.objects(); cv.tpag(); cv.sprites(); cv.backgrounds(); cv.rooms(); cv.fonts()
    tex_bytes = cv.textures(out, textures)
    # Arquivos incluídos lidos em runtime (idiomas). Cópia da instalação do usuário, fica em out/.
    src_lang = os.path.join(game, "lang")
    if os.path.isdir(src_lang):
        dst_lang = os.path.join(out, "datafiles", "lang")
        if os.path.isdir(dst_lang):
            shutil.rmtree(dst_lang)
        shutil.copytree(src_lang, dst_lang)
    # textos incluídos na raiz da instalação (créditos)
    for name in os.listdir(game):
        if name.lower().endswith(".txt"):
            os.makedirs(os.path.join(out, "datafiles"), exist_ok=True)
            shutil.copy2(os.path.join(game, name), os.path.join(out, "datafiles", name))
    table = cv.write(os.path.join(out, "game.ptp"))
    total = sum(ln for _, _, ln in table)
    LOG(f"game.ptp: {total / 2**20:.1f} MiB em {len(table)} seções; texturas: {tex_bytes / 2**20:.1f} MiB; "
        f"{time.time() - t0:.0f}s")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--game", default=DEFAULT_GAME)
    ap.add_argument("--out", default=os.path.join(ROOT, "out", "pkg"))
    ap.add_argument("--no-textures", action="store_true")
    ap.add_argument("--only-shaders", action="store_true", help="só exporta os shaders (rápido)")
    args = ap.parse_args()
    free = shutil.disk_usage(os.path.splitdrive(os.path.abspath(args.out))[0] + "\\").free
    if free < 5 * 2**30:
        sys.exit(f"pouco espaço livre ({free / 2**30:.1f} GiB)")
    build(require_game(args.game), args.out, textures=not args.no_textures, only_shaders=args.only_shaders)
    return 0


if __name__ == "__main__":
    sys.exit(main())
