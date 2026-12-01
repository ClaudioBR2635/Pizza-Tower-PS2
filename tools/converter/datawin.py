# SPDX-License-Identifier: GPL-3.0-or-later
"""Leitor do container data.win (GameMaker 2.3+, bytecode 17).

Escrito do zero a partir da documentação pública do formato
(UndertaleModTool / wiki da comunidade). Só lê; nunca escreve no arquivo.
Todos os valores no data.win são little-endian.
"""
from __future__ import annotations

import mmap
import struct
from dataclasses import dataclass, field

_U8 = struct.Struct("<B")
_U16 = struct.Struct("<H")
_U32 = struct.Struct("<I")
_I32 = struct.Struct("<i")
_U64 = struct.Struct("<Q")


@dataclass
class Chunk:
    name: str
    offset: int  # início dos dados (logo após o cabeçalho de 8 bytes)
    length: int

    @property
    def end(self) -> int:
        return self.offset + self.length


@dataclass
class CodeEntry:
    name: str
    length: int
    locals_count: int
    args_count: int
    bytecode_offset: int  # absoluto no arquivo (início do blob, compartilhado com filhas)
    offset_in_blob: int = 0  # onde esta entrada começa dentro do blob


@dataclass
class TextureGroup:
    name: str
    texture_pages: list[int] = field(default_factory=list)
    sprites: list[int] = field(default_factory=list)
    spine_sprites: list[int] = field(default_factory=list)
    fonts: list[int] = field(default_factory=list)
    tilesets: list[int] = field(default_factory=list)


@dataclass
class TexturePage:
    index: int
    fmt: str  # "png", "qoi", "bz2qoi" ou "?"
    width: int
    height: int
    data_offset: int


class DataWin:
    def __init__(self, path: str):
        self._f = open(path, "rb")
        self.buf = mmap.mmap(self._f.fileno(), 0, access=mmap.ACCESS_READ)
        if self.buf[0:4] != b"FORM":
            raise ValueError("não é um data.win (sem FORM)")
        form_end = 8 + self.u32(4)
        self.chunks: dict[str, Chunk] = {}
        self.chunk_order: list[str] = []
        pos = 8
        while pos < form_end:
            name = self.buf[pos:pos + 4].decode("ascii")
            ln = self.u32(pos + 4)
            self.chunks[name] = Chunk(name, pos + 8, ln)
            self.chunk_order.append(name)
            pos += 8 + ln
        strg = self.chunks.get("STRG")
        self._strg_range = (strg.offset, strg.end) if strg else (0, len(self.buf))

    def close(self) -> None:
        self.buf.close()
        self._f.close()

    # ---- primitivas -------------------------------------------------------
    def u8(self, o: int) -> int: return _U8.unpack_from(self.buf, o)[0]
    def u16(self, o: int) -> int: return _U16.unpack_from(self.buf, o)[0]
    def u32(self, o: int) -> int: return _U32.unpack_from(self.buf, o)[0]
    def i32(self, o: int) -> int: return _I32.unpack_from(self.buf, o)[0]
    def u64(self, o: int) -> int: return _U64.unpack_from(self.buf, o)[0]

    def string_at(self, ptr: int) -> str | None:
        """Ponteiros de string apontam para o texto; o tamanho fica em ptr-4."""
        if ptr == 0:
            return None
        n = self.u32(ptr - 4)
        return self.buf[ptr:ptr + n].decode("utf-8", "replace")

    def is_string_ptr(self, ptr: int) -> bool:
        lo, hi = self._strg_range
        if not (lo + 8 <= ptr < hi):
            return False
        n = self.u32(ptr - 4)
        return ptr + n < hi and self.buf[ptr + n] == 0

    def ptr_list(self, off: int) -> list[int]:
        n = self.u32(off)
        return list(struct.unpack_from(f"<{n}I", self.buf, off + 4))

    def id_list(self, off: int) -> list[int]:
        return self.ptr_list(off)  # mesmo layout: count + u32[]

    def chunk_ptrs(self, name: str, header: int = 0) -> list[int]:
        c = self.chunks.get(name)
        if c is None or c.length == 0:
            return []
        return self.ptr_list(c.offset + header)

    def names_of(self, name: str, header: int = 0) -> list[str]:
        """Para chunks cujos elementos começam com o ponteiro do nome."""
        return [self.string_at(self.u32(p)) or "" for p in self.chunk_ptrs(name, header)]

    # ---- GEN8 -------------------------------------------------------------
    def gen8(self) -> dict:
        o = self.chunks["GEN8"].offset
        g = {
            "disable_debugger": self.u8(o),
            "bytecode_version": self.u8(o + 1),
            "filename": self.string_at(self.u32(o + 4)),
            "config": self.string_at(self.u32(o + 8)),
            "last_obj": self.u32(o + 12),
            "last_tile": self.u32(o + 16),
            "game_id": self.u32(o + 20),
            "name": self.string_at(self.u32(o + 40)),
            "version": [self.u32(o + 44), self.u32(o + 48), self.u32(o + 52), self.u32(o + 56)],
            "window_width": self.u32(o + 60),
            "window_height": self.u32(o + 64),
            "info_flags": self.u32(o + 68),
            "display_name": self.string_at(self.u32(o + 100)),
            "steam_app_id": self.i32(o + 120),
        }
        g["room_order"] = self.id_list(o + 128)
        return g

    # ---- CODE / VARI / FUNC -----------------------------------------------
    def code_entries(self) -> list[CodeEntry]:
        out = []
        for p in self.chunk_ptrs("CODE"):
            rel = self.i32(p + 12)
            out.append(CodeEntry(
                name=self.string_at(self.u32(p)) or "",
                length=self.u32(p + 4),
                locals_count=self.u16(p + 8),
                args_count=self.u16(p + 10) & 0x7FFF,
                bytecode_offset=p + 12 + rel,
                offset_in_blob=self.u32(p + 16),
            ))
        return out

    def variables(self) -> list[dict]:
        c = self.chunks["VARI"]
        n = (c.length - 12) // 20
        out = []
        for i in range(n):
            e = c.offset + 12 + i * 20
            out.append({
                "name": self.string_at(self.u32(e)),
                "instance_type": self.i32(e + 4),
                "var_id": self.i32(e + 8),
                "occurrences": self.u32(e + 12),
            })
        return out

    def functions(self) -> list[dict]:
        o = self.chunks["FUNC"].offset
        n = self.u32(o)
        out = []
        for i in range(n):
            e = o + 4 + i * 12
            out.append({"name": self.string_at(self.u32(e)), "occurrences": self.u32(e + 4)})
        return out

    # ---- TXTR / TGIN ------------------------------------------------------
    def texture_pages(self) -> list[TexturePage]:
        ptrs = self.chunk_ptrs("TXTR")
        if not ptrs:
            return []
        size = (ptrs[1] - ptrs[0]) if len(ptrs) > 1 else 28
        out = []
        for i, p in enumerate(ptrs):
            data = self.u32(p + size - 4)  # ponteiro dos dados é o último campo
            magic = bytes(self.buf[data:data + 4])
            if magic == b"\x89PNG":
                fmt = "png"
                w, h = struct.unpack_from(">II", self.buf, data + 16)
            elif magic == b"2zoq":
                fmt = "bz2qoi"
                w, h = self.u16(data + 4), self.u16(data + 6)
            elif magic == b"fioq":
                fmt = "qoi"
                w, h = self.u16(data + 4), self.u16(data + 6)
            else:
                fmt, w, h = "?", 0, 0
            out.append(TexturePage(i, fmt, w, h, data))
        return out

    def texture_groups(self) -> tuple[int, list[TextureGroup]]:
        c = self.chunks.get("TGIN")
        if not c:
            return 0, []
        version = self.u32(c.offset)
        groups = []
        for g in self.ptr_list(c.offset + 4):
            tg = TextureGroup(self.string_at(self.u32(g)) or "")
            # Entre o nome e as listas podem existir campos opcionais
            # (diretório, extensão, tipo de carga). As listas são os primeiros
            # ponteiros que caem dentro do próprio chunk TGIN.
            o = g + 4
            for _ in range(4):
                v = self.u32(o)
                if c.offset <= v < c.end:
                    break
                o += 4
            lists = [self.id_list(self.u32(o + 4 * k)) for k in range(5)]
            tg.texture_pages, tg.sprites, tg.spine_sprites, tg.fonts, tg.tilesets = lists
            groups.append(tg)
        return version, groups
