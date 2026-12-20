#!/usr/bin/env python3
"""
lift_bbmodule.py — Deterministic static recompiler for Tricycle Racers' Blitz3D
BBModule (RCDATA #10/#1111/#1033) -> clean, portable C11 (x64 & x86 safe).

Zero external pip dependencies. Drives MSVC dumpbin.exe /disasm:nobytes on a
temporary i386 COFF wrapper, validates 100% of instructions and relocations,
and emits:
  recomp/src/generated/game_recomp.h
  recomp/src/generated/game_data.h
  recomp/src/generated/game_data.c
  recomp/src/generated/game_recomp_0.c .. game_recomp_{N-1}.c

Aligned strictly with recomp/src/runtime/bb_api.h and bb_signatures.json.
"""

from __future__ import annotations

import bisect
import json
import os
import re
import struct
import subprocess
import tempfile
from collections import Counter, defaultdict

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
EXE_PATH = os.path.join(ROOT, "game_files", "TricycleRacers.exe")
SIG_PATH = os.path.join(ROOT, "recomp", "src", "runtime", "bb_signatures.json")
OUT_DIR = os.path.join(ROOT, "recomp", "src", "generated")
DUMPBIN = r"C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207\bin\Hostx64\x86\dumpbin.exe"

DATA_START = 0x528F0  # Matches BB_MODULE_DATA_START in bb_api.h
NUM_SHARDS = 8

REG32_NAMES = {"eax", "ebx", "ecx", "edx", "esi", "edi", "ebp", "esp"}

FX_RNG_FUNCS = {
    "_ftreeupdate",
    "_ftreenew",
    "_ftreegenerate",
    "_ftreeaddbranch",
    "_femitterupdate",
    "_fparticlenew",
    "_fplayerrandomname",
    "_fmenunew",
}

RT_TYPE_ADDR_MAP = {
    "__bbIntType": "BB_TYPE_INT_ADDR",
    "__bbFltType": "BB_TYPE_FLT_ADDR",
    "__bbStrType": "BB_TYPE_STR_ADDR",
}


def c_ident(name: str) -> str:
    return re.sub(r"[^A-Za-z0-9_]", "_", name)


def parse_hex_or_dec(tok: str) -> int:
    tok = tok.strip()
    if tok.endswith("h") or tok.endswith("H"):
        return int(tok[:-1], 16)
    return int(tok, 10)


def to_i32(val: int) -> int:
    val &= 0xFFFFFFFF
    return val - 0x100000000 if val >= 0x80000000 else val


def extract_rcdata_1111(exe_path: str) -> bytes:
    with open(exe_path, "rb") as f:
        data = f.read()
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe:pe + 4] != b"PE\x00\x00":
        raise RuntimeError("Not a valid PE file")
    nsec = struct.unpack_from("<H", data, pe + 6)[0]
    optsz = struct.unpack_from("<H", data, pe + 20)[0]
    opt = pe + 24
    res_rva, _ = struct.unpack_from("<II", data, opt + 96 + 16)
    sec_off = opt + optsz
    secs = []
    for i in range(nsec):
        o = sec_off + i * 40
        vsz, va, rsz, rptr = struct.unpack_from("<IIII", data, o + 8)
        secs.append((va, vsz, rptr, rsz))

    def r2o(rva: int) -> int:
        for va, vsz, rptr, rsz in secs:
            if va <= rva < va + max(vsz, rsz):
                return rptr + (rva - va)
        raise RuntimeError(f"RVA {rva:#x} out of sections")

    ro_base = r2o(res_rva)
    found = []

    def walk(dir_off: int, path: tuple[int, ...]) -> None:
        n_named, n_id = struct.unpack_from("<HH", data, ro_base + dir_off + 12)
        for i in range(n_named + n_id):
            e_off = ro_base + dir_off + 16 + i * 8
            name_id, sub_off = struct.unpack_from("<II", data, e_off)
            if name_id & 0x80000000:
                continue
            if sub_off & 0x80000000:
                walk(sub_off & 0x7FFFFFFF, path + (name_id,))
            else:
                if path == (10, 1111):
                    drva, dsz, _, _ = struct.unpack_from("<IIII", data, ro_base + sub_off)
                    doff = r2o(drva)
                    found.append(data[doff:doff + dsz])

    walk(0, ())
    if not found:
        raise RuntimeError("RCDATA #10/#1111 not found")
    return found[0]


def read_cstr(buf: bytes, p: int) -> tuple[str, int]:
    e = buf.find(b"\x00", p)
    if e == -1:
        raise RuntimeError(f"Unterminated string at {p:#x}")
    return buf[p:e].decode("latin1"), e + 1


def parse_bbmodule(blob: bytes):
    pos = 0
    code_sz = struct.unpack_from("<I", blob, pos)[0]
    pos += 4
    code = blob[pos:pos + code_sz]
    pos += code_sz

    n_syms = struct.unpack_from("<I", blob, pos)[0]
    pos += 4
    syms: dict[str, int] = {}
    for _ in range(n_syms):
        nm, pos = read_cstr(blob, pos)
        syms[nm] = struct.unpack_from("<I", blob, pos)[0]
        pos += 4

    n_rel = struct.unpack_from("<I", blob, pos)[0]
    pos += 4
    rel_relocs: list[tuple[str, int]] = []
    for _ in range(n_rel):
        nm, pos = read_cstr(blob, pos)
        rel_relocs.append((nm, struct.unpack_from("<I", blob, pos)[0]))
        pos += 4

    n_abs = struct.unpack_from("<I", blob, pos)[0]
    pos += 4
    abs_relocs: list[tuple[str, int]] = []
    for _ in range(n_abs):
        nm, pos = read_cstr(blob, pos)
        abs_relocs.append((nm, struct.unpack_from("<I", blob, pos)[0]))
        pos += 4

    if pos != len(blob):
        raise RuntimeError(f"Trailing bytes in BBModule: {len(blob) - pos}")
    return code, syms, rel_relocs, abs_relocs


def disassemble_with_dumpbin(code: bytes) -> list[tuple[int, str, str]]:
    code_region = code[:DATA_START]
    coff_hdr = struct.pack("<HHIIIHH", 0x014C, 1, 0, 0, 0, 0, 0)
    sec_hdr = struct.pack(
        "<8sIIIIIIHHI",
        b".text\x00\x00\x00", 0, 0, len(code_region), 60, 0, 0, 0, 0, 0x60000020
    )
    with tempfile.TemporaryDirectory(prefix="bb_lift_") as td:
        obj_path = os.path.join(td, "bb.obj")
        with open(obj_path, "wb") as f:
            f.write(coff_hdr + sec_hdr + code_region)
        res = subprocess.run([DUMPBIN, "/disasm:nobytes", obj_path], capture_output=True, text=True, check=True)

    line_re = re.compile(r"^\s+([0-9A-Fa-f]{8}):\s+([a-z0-9]+)(?:\s+(.*))?$")
    insns: list[tuple[int, str, str]] = []
    for line in res.stdout.splitlines():
        m = line_re.match(line)
        if not m:
            continue
        off = int(m.group(1), 16)
        if off >= DATA_START:
            break
        insns.append((off, m.group(2), (m.group(3) or "").strip()))
    return insns


def split_operands(ops: str) -> list[str]:
    if not ops:
        return []
    return [p.strip() for p in ops.split(",")]


def parse_mem_expr(expr: str) -> str:
    e = expr.strip()
    m = re.match(r"^(eax|ebx|ecx|edx|esi|edi|ebp|esp)([+-])([0-9A-Fa-f]+h?)$", e)
    if m:
        reg, sign, num_s = m.groups()
        val = to_i32(parse_hex_or_dec(num_s))
        if sign == "-":
            val = -val
        if val >= 0:
            return f"(uint32_t)(s->{reg} + {val:#x}u)"
        return f"(uint32_t)(s->{reg} - {-val:#x}u)"
    if e in REG32_NAMES:
        return f"s->{e}"
    raise ValueError(f"Unsupported mem expr: [{expr}]")


def abs_reloc_slot(code: bytes, off: int, end: int, reloc_off: int, mnem: str, ops: list[str]) -> str:
    d = reloc_off - off
    length = end - off
    op0 = code[off]

    if len(ops) == 1:
        return "dst"

    dst_is_ds = ops[0].startswith("dword ptr ds:[")
    src_is_ds = len(ops) >= 2 and ops[1].startswith("dword ptr ds:[")

    if dst_is_ds:
        if op0 == 0xA3:
            return "dst"
        if d == 2:
            return "dst"
        if d == length - 4 and ops[1] not in REG32_NAMES and not ops[1].startswith("dword ptr"):
            return "src"
        raise ValueError(f"Ambiguous dst_is_ds reloc at {off:#x} (d={d}, len={length}, op0={op0:#x}): {mnem} {ops}")

    if src_is_ds:
        return "src"

    if len(ops) == 3:
        return "imm2"
    return "src"


def load_sym_expr(nm: str, syms: dict[str, int]) -> str:
    if nm in syms:
        off = syms[nm]
        assert off >= DATA_START, f"Unexpected code symbol in abs_reloc: {nm} ({off:#x})"
        return f"BB_DATA_ADDR({off:#x}u)"
    if nm in RT_TYPE_ADDR_MAP:
        return RT_TYPE_ADDR_MAP[nm]
    raise KeyError(f"Unexpected external abs_reloc symbol: {nm}")


def emit_read(op: str, sym_override: str | None, syms: dict[str, int]) -> str:
    if op in REG32_NAMES:
        return f"s->{op}"
    if op.startswith("dword ptr ds:["):
        if sym_override is None:
            inner = op[len("dword ptr ds:["):-1]
            addr = f"(uint32_t){parse_hex_or_dec(inner):#x}u"
        else:
            addr = load_sym_expr(sym_override, syms)
        return f"bb_r32(s, {addr})"
    if op.startswith("dword ptr ["):
        inner = op[len("dword ptr ["):-1]
        return f"bb_r32(s, {parse_mem_expr(inner)})"
    if sym_override is not None:
        return load_sym_expr(sym_override, syms)
    val = parse_hex_or_dec(op) & 0xFFFFFFFF
    return f"{val:#x}u"


def emit_addr(op: str, sym_override: str | None, syms: dict[str, int]) -> str:
    if op.startswith("dword ptr ds:["):
        if sym_override is not None:
            return load_sym_expr(sym_override, syms)
        inner = op[len("dword ptr ds:["):-1]
        return f"(uint32_t){parse_hex_or_dec(inner):#x}u"
    if op.startswith("dword ptr ["):
        inner = op[len("dword ptr ["):-1]
        return parse_mem_expr(inner)
    raise ValueError(f"Not a memory operand: {op}")


def emit_write(dst: str, rhs: str, sym_override: str | None, syms: dict[str, int]) -> str:
    if dst in REG32_NAMES:
        return f"s->{dst} = {rhs};"
    return f"bb_w32(s, {emit_addr(dst, sym_override, syms)}, {rhs});"


def lift_insn(
    off: int,
    mnem: str,
    ops_raw: str,
    end: int,
    code: bytes,
    rel_target: str | None,
    abs_hit: tuple[int, str] | None,
    syms: dict[str, int],
    rt_sym_ids: dict[str, str],
) -> tuple[str, str | None]:
    ops = split_operands(ops_raw)
    dst_sym = None
    src_sym = None
    imm2_sym = None
    if abs_hit is not None:
        ro, anm = abs_hit
        slot = abs_reloc_slot(code, off, end, ro, mnem, ops)
        if slot == "dst":
            dst_sym = anm
        elif slot == "src":
            src_sym = anm
        else:
            imm2_sym = anm

    comment = rel_target if rel_target else (abs_hit[1] if abs_hit else None)

    if mnem == "nop":
        return "", comment

    if mnem == "mov":
        rhs = emit_read(ops[1], src_sym, syms)
        return emit_write(ops[0], rhs, dst_sym, syms), comment

    if mnem == "lea":
        inner = ops[1].strip()
        assert inner.startswith("[") and inner.endswith("]")
        return emit_write(ops[0], parse_mem_expr(inner[1:-1]), None, syms), comment

    if mnem == "movzx":
        assert ops[0] == "eax" and ops[1] == "al"
        return "s->eax = s->eax & 0xFFu;", comment

    if mnem == "push":
        return f"bb_push32(s, {emit_read(ops[0], dst_sym, syms)});", comment

    if mnem == "pop":
        assert ops[0] in REG32_NAMES
        return f"s->{ops[0]} = bb_pop32(s);", comment

    if mnem == "add":
        if ops[0] in REG32_NAMES:
            rhs = emit_read(ops[1], src_sym, syms)
            return f"s->{ops[0]} = bb_add32(s, s->{ops[0]}, {rhs});", comment
        addr = emit_addr(ops[0], dst_sym, syms)
        rhs = emit_read(ops[1], src_sym, syms)
        return f"{{ uint32_t _a = {addr}; bb_w32(s, _a, bb_add32(s, bb_r32(s, _a), {rhs})); }}", comment

    if mnem == "sub":
        if ops[0] in REG32_NAMES:
            rhs = emit_read(ops[1], src_sym, syms)
            return f"s->{ops[0]} = bb_sub32(s, s->{ops[0]}, {rhs});", comment
        addr = emit_addr(ops[0], dst_sym, syms)
        rhs = emit_read(ops[1], src_sym, syms)
        return f"{{ uint32_t _a = {addr}; bb_w32(s, _a, bb_sub32(s, bb_r32(s, _a), {rhs})); }}", comment

    if mnem == "cmp":
        lhs = emit_read(ops[0], dst_sym, syms)
        rhs = emit_read(ops[1], src_sym, syms)
        return f"bb_cmp32(s, {lhs}, {rhs});", comment

    if mnem == "and":
        assert ops[0] in REG32_NAMES and ops[1] in REG32_NAMES
        return f"s->{ops[0]} = bb_and32(s, s->{ops[0]}, s->{ops[1]});", comment

    if mnem == "or":
        assert ops[0] in REG32_NAMES and ops[1] in REG32_NAMES
        return f"s->{ops[0]} = bb_or32(s, s->{ops[0]}, s->{ops[1]});", comment

    if mnem == "neg":
        assert ops[0] in REG32_NAMES
        return f"s->{ops[0]} = bb_neg32(s, s->{ops[0]});", comment

    if mnem == "shl":
        assert ops[0] in REG32_NAMES
        sh = parse_hex_or_dec(ops[1]) & 31
        return f"s->{ops[0]} = (uint32_t)(s->{ops[0]} << {sh}u);", comment

    if mnem == "sar":
        assert ops[0] in REG32_NAMES
        sh = parse_hex_or_dec(ops[1]) & 31
        return f"s->{ops[0]} = (uint32_t)((int32_t)s->{ops[0]} >> {sh}u);", comment

    if mnem == "imul":
        assert ops[0] in REG32_NAMES
        if len(ops) == 2:
            rhs = emit_read(ops[1], src_sym, syms)
            return f"s->{ops[0]} = (uint32_t)((int32_t)s->{ops[0]} * (int32_t)({rhs}));", comment
        if len(ops) == 3:
            src = emit_read(ops[1], src_sym, syms)
            imm = emit_read(ops[2], imm2_sym, syms)
            return f"s->{ops[0]} = (uint32_t)((int32_t)({src}) * (int32_t)({imm}));", comment
        raise ValueError(f"Unsupported imul: {ops}")

    if mnem == "cdq":
        return "s->edx = ((int32_t)s->eax < 0) ? 0xFFFFFFFFu : 0u;", comment

    if mnem == "idiv":
        assert ops == ["eax", "ecx"]
        return "bb_idiv32(s, s->ecx);", comment

    setcc_map = {
        "sete":  "s->zf",
        "setne": "!s->zf",
        "setg":  "(!s->zf && (s->sf == s->of))",
        "setge": "(s->sf == s->of)",
        "setl":  "(s->sf != s->of)",
        "setle": "(s->zf || (s->sf != s->of))",
        "seta":  "(!s->cf && !s->zf)",
        "setae": "!s->cf",
        "setb":  "s->cf",
        "setbe": "(s->cf || s->zf)",
    }
    if mnem in setcc_map:
        assert ops == ["al"]
        return f"s->eax = (s->eax & 0xFFFFFF00u) | (uint32_t)({setcc_map[mnem]} ? 1u : 0u);", comment

    if mnem == "fld":
        addr = emit_addr(ops[0], dst_sym, syms)
        return f"bb_fpu_push(s, (double)bb_rf32(s, {addr}));", comment
    if mnem == "fstp":
        addr = emit_addr(ops[0], dst_sym, syms)
        return f"bb_wf32(s, {addr}, (float)bb_fpu_pop(s));", comment
    if mnem == "fild":
        addr = emit_addr(ops[0], dst_sym, syms)
        return f"bb_fpu_push(s, (double)(int32_t)bb_r32(s, {addr}));", comment
    if mnem == "fistp":
        addr = emit_addr(ops[0], dst_sym, syms)
        return f"bb_w32(s, {addr}, (uint32_t)bb_fpu_fistp(s));", comment
    if mnem == "faddp":
        return "bb_fpu_faddp(s);", comment
    if mnem == "fsubp":
        return "bb_fpu_fsubp(s);", comment
    if mnem == "fsubrp":
        return "bb_fpu_fsubrp(s);", comment
    if mnem == "fmulp":
        return "bb_fpu_fmulp(s);", comment
    if mnem == "fdivp":
        return "bb_fpu_fdivp(s);", comment
    if mnem == "fdivrp":
        return "bb_fpu_fdivrp(s);", comment
    if mnem == "fchs":
        return "bb_fpu_fchs(s);", comment
    if mnem == "fucompp":
        return "bb_fpu_fucompp(s);", comment
    if mnem == "fnstsw":
        assert ops == ["ax"]
        return "s->eax = (s->eax & 0xFFFF0000u) | (uint32_t)s->fpu_sw;", comment
    if mnem == "sahf":
        return "bb_sahf(s);", comment

    if mnem == "call":
        assert rel_target is not None, f"Unresolved call at {off:#x}"
        if rel_target in syms:
            if rel_target.startswith("_f"):
                # Internal #1111 callee expects 4-byte return slot ([ebp+0x14]=arg0) and pops 4+N
                return f"bb_push32(s, 0u); bb_fn_{c_ident(rel_target)}(s);", comment
            # Intra-function Blitz3D trampoline (e.g. __MAIN's `call _2_begin; jmp _2_leave`)
            assert rel_target == "_2_begin", f"Unexpected non-_f internal call target: {rel_target} at {off:#x}"
            return f"bb_push32(s, 0u); goto L_{syms[rel_target]:06x};", comment
        # Runtime contract (bb_api.h): [esp+0]=arg0, callee pops stack_bytes
        return f"bb_rt_call(s, {rt_sym_ids[rel_target]});", comment

    jcc_map = {
        "jmp": None,
        "je":  "s->zf",
        "jne": "!s->zf",
        "jg":  "(!s->zf && (s->sf == s->of))",
        "jge": "(s->sf == s->of)",
        "jl":  "(s->sf != s->of)",
        "jle": "(s->zf || (s->sf != s->of))",
    }
    if mnem in jcc_map:
        assert rel_target is not None, f"Unresolved {mnem} at {off:#x}"
        lbl = f"L_{syms[rel_target]:06x}"
        cond = jcc_map[mnem]
        if cond is None:
            return f"goto {lbl};", comment
        return f"if ({cond}) goto {lbl};", comment

    if mnem == "ret":
        if not ops and off == 0x2D2E:
            # Return from __MAIN's `call _2_begin` trampoline straight to `_2_leave`
            return "s->esp += 4u; goto L_002d2f;", "_2_leave"
        n = parse_hex_or_dec(ops[0]) if ops else 0
        return f"s->esp += {4 + n}u; return;", comment

    raise ValueError(f"Unhandled instruction at {off:#x}: {mnem} {ops_raw}")


def load_rt_signatures(syms: dict[str, int], rel_relocs, abs_relocs) -> list[dict]:
    all_ext = sorted({nm for nm, _ in rel_relocs if nm not in syms} | {nm for nm, _ in abs_relocs if nm not in syms})
    with open(SIG_PATH, "r", encoding="utf-8") as f:
        sig = json.load(f)
    entries = sorted(sig["symbols"], key=lambda e: e["id"])
    sig_names = [e["symbol"] for e in entries]
    missing = set(all_ext) - set(sig_names)
    if missing:
        raise RuntimeError(f"bb_signatures.json missing {len(missing)} symbols: {sorted(missing)}")
    extra = set(sig_names) - set(all_ext)
    if extra:
        raise RuntimeError(f"bb_signatures.json has {len(extra)} unexpected symbols: {sorted(extra)}")
    for idx, e in enumerate(entries):
        if e["id"] != idx:
            raise RuntimeError(f"Non-contiguous id in bb_signatures.json: {e}")
    return entries


INLINE_ALU_FPU_HELPERS = """/* Exact x86 ALU/flag & x87 _PC_24 inline helpers (aligned with bb_api.h) */
#include <math.h>

static inline uint32_t bb_add32(BBState *s, uint32_t a, uint32_t b) {
    uint32_t r = a + b;
    s->cf = (uint8_t)(r < a);
    s->of = (uint8_t)((~(a ^ b) & (a ^ r)) >> 31);
    bb_update_szp32(s, r);
    return r;
}

static inline uint32_t bb_sub32(BBState *s, uint32_t a, uint32_t b) {
    uint32_t r = a - b;
    s->cf = (uint8_t)(a < b);
    s->of = (uint8_t)(((a ^ b) & (a ^ r)) >> 31);
    bb_update_szp32(s, r);
    return r;
}

static inline void bb_cmp32(BBState *s, uint32_t a, uint32_t b) {
    (void)bb_sub32(s, a, b);
}

static inline uint32_t bb_and32(BBState *s, uint32_t a, uint32_t b) {
    uint32_t r = a & b;
    s->cf = 0u;
    s->of = 0u;
    bb_update_szp32(s, r);
    return r;
}

static inline uint32_t bb_or32(BBState *s, uint32_t a, uint32_t b) {
    uint32_t r = a | b;
    s->cf = 0u;
    s->of = 0u;
    bb_update_szp32(s, r);
    return r;
}

static inline uint32_t bb_neg32(BBState *s, uint32_t a) {
    uint32_t r = 0u - a;
    s->cf = (uint8_t)(a != 0u);
    s->of = (uint8_t)(a == 0x80000000u);
    bb_update_szp32(s, r);
    return r;
}

static inline void bb_idiv32(BBState *s, uint32_t den_u) {
    int64_t num = ((int64_t)(int32_t)s->edx << 32) | (uint64_t)s->eax;
    int32_t den = (int32_t)den_u;
    if (den == 0) {
        if (s->cb.on_runtime_error) s->cb.on_runtime_error(s, "idiv by zero");
        s->eax = 0u;
        s->edx = 0u;
        return;
    }
    s->eax = (uint32_t)(int32_t)(num / den);
    s->edx = (uint32_t)(int32_t)(num % den);
}

static inline int32_t bb_fpu_fistp(BBState *s) {
    double v = bb_fpu_pop(s);
    /* _RC_NEAR default (round half to even), matching Blitz3D x87 control word */
    return (int32_t)lrint(v);
}

static inline void bb_fpu_faddp(BBState *s) {
    double a = bb_fpu_pop(s);
    double *t = bb_fpu_ptr(s, 0);
    *t = bb_f24(*t + a);
}

static inline void bb_fpu_fsubp(BBState *s) {
    double a = bb_fpu_pop(s);
    double *t = bb_fpu_ptr(s, 0);
    *t = bb_f24(*t - a);
}

static inline void bb_fpu_fsubrp(BBState *s) {
    double a = bb_fpu_pop(s);
    double *t = bb_fpu_ptr(s, 0);
    *t = bb_f24(a - *t);
}

static inline void bb_fpu_fmulp(BBState *s) {
    double a = bb_fpu_pop(s);
    double *t = bb_fpu_ptr(s, 0);
    *t = bb_f24(*t * a);
}

static inline void bb_fpu_fdivp(BBState *s) {
    double a = bb_fpu_pop(s);
    double *t = bb_fpu_ptr(s, 0);
    *t = bb_f24(*t / a);
}

static inline void bb_fpu_fdivrp(BBState *s) {
    double a = bb_fpu_pop(s);
    double *t = bb_fpu_ptr(s, 0);
    *t = bb_f24(a / *t);
}

static inline void bb_fpu_fchs(BBState *s) {
    double *t = bb_fpu_ptr(s, 0);
    *t = -(*t);
}

static inline void bb_fpu_fucompp(BBState *s) {
    double st0 = bb_fpu_pop(s);
    double st1 = bb_fpu_pop(s);
    bb_fpu_cmp(s, st0, st1);
}
"""


def main() -> int:
    os.makedirs(OUT_DIR, exist_ok=True)
    blob = extract_rcdata_1111(EXE_PATH)
    code, syms, rel_relocs, abs_relocs = parse_bbmodule(blob)
    insns = disassemble_with_dumpbin(code)

    rel_by_off = {off: nm for nm, off in rel_relocs}
    abs_by_off = {off: nm for nm, off in abs_relocs}
    assert len(rel_by_off) == len(rel_relocs)
    assert len(abs_by_off) == len(abs_relocs)

    rt_entries = load_rt_signatures(syms, rel_relocs, abs_relocs)
    rt_sym_ids = {e["symbol"]: f"BB_SYM_{c_ident(e['symbol']).upper()}" for e in rt_entries}

    func_list = sorted([(syms["__MAIN"], "__MAIN")] + [(syms[k], k) for k in syms if k.startswith("_f")])
    f_starts = [x[0] for x in func_list]
    func_ranges = []
    for i, (st, nm) in enumerate(func_list):
        en = func_list[i + 1][0] if i + 1 < len(func_list) else DATA_START
        func_ranges.append((st, en, nm))

    jump_targets: set[int] = set()
    matched_rel = 0
    matched_abs = 0
    func_insns: dict[str, list[tuple[int, int, str, str, str | None, tuple[int, str] | None]]] = defaultdict(list)

    for i, (off, mnem, ops_raw) in enumerate(insns):
        end = insns[i + 1][0] if i + 1 < len(insns) else DATA_START
        rel_t = None
        abs_h = None
        for ro in range(off, end):
            if ro in rel_by_off:
                assert rel_t is None
                rel_t = rel_by_off[ro]
                matched_rel += 1
            if ro in abs_by_off:
                assert abs_h is None
                abs_h = (ro, abs_by_off[ro])
                matched_abs += 1
        if mnem in ("jmp", "je", "jne", "jg", "jge", "jl", "jle") and rel_t:
            jump_targets.add(syms[rel_t])
        if mnem == "call" and rel_t == "_2_begin":
            jump_targets.add(syms[rel_t])
            jump_targets.add(syms["_2_leave"])
        fi = bisect.bisect_right(f_starts, off) - 1
        func_insns[func_ranges[fi][2]].append((off, end, mnem, ops_raw, rel_t, abs_h))

    code_abs_total = sum(1 for off in abs_by_off if off < DATA_START)
    assert matched_rel == len(rel_relocs)
    assert matched_abs == code_abs_total
    assert not (jump_targets - {x[0] for x in insns})

    lifted_funcs: list[tuple[str, str]] = []
    mnem_counts = Counter()
    total_stmts = 0
    tick_hook_applied = 0
    fx_wrapped_funcs = 0
    for _, _, fn in func_ranges:
        c_name = f"bb_fn_{c_ident(fn)}"
        use_fx = fn in FX_RNG_FUNCS
        body = [f"void {c_name}(BBState *s) {{"]
        if use_fx:
            body.append("    const int _bb_prev_fx = bb_rng_is_fx(s);")
            body.append("    bb_rng_use_fx(s, 1);")
            fx_wrapped_funcs += 1
        items = func_insns[fn]
        i = 0
        while i < len(items):
            off, end, mnem, ops_raw, rel_t, abs_h = items[i]
            # Surgical rollback tick hook in _fgamenew:
            # Replace { call _fgameupdate; sub esp, 4; mov [esp], 1.0f; call _fupdateworld }
            # with    { bb_game_tick_hook(s, 1.0f); } (net s->esp delta = 0).
            if (
                fn == "_fgamenew"
                and off == 0x01E14A
                and i + 3 < len(items)
                and items[i + 0][2] == "call" and items[i + 0][4] == "_fgameupdate"
                and items[i + 1][2] == "sub" and items[i + 1][3] == "esp,4"
                and items[i + 2][2] == "mov" and "3F800000h" in items[i + 2][3]
                and items[i + 3][2] == "call" and items[i + 3][4] == "_fupdateworld"
            ):
                for k in range(1, 4):
                    assert items[i + k][0] not in jump_targets, f"Unexpected jump into tick pair at {items[i+k][0]:#x}"
                if off in jump_targets:
                    body.append(f"L_{off:06x}:;")
                for k in range(4):
                    mnem_counts[items[i + k][2]] += 1
                body.append("    bb_game_tick_hook(s, 1.0f); /* 01e14a..01e15c: _fgameupdate + _fupdateworld(1.0f) */")
                total_stmts += 1
                tick_hook_applied += 1
                i += 4
                continue

            mnem_counts[mnem] += 1
            if off in jump_targets:
                body.append(f"L_{off:06x}:;")
            stmt, cmt = lift_insn(off, mnem, ops_raw, end, code, rel_t, abs_h, syms, rt_sym_ids)
            if stmt:
                if use_fx and stmt.endswith("return;"):
                    stmt = stmt[:-len("return;")] + "bb_rng_use_fx(s, _bb_prev_fx); return;"
                body.append(f"    {stmt} /* {off:06x}: {cmt} */" if cmt else f"    {stmt} /* {off:06x} */")
                total_stmts += 1
            i += 1
        body.append("}")
        lifted_funcs.append((fn, "\n".join(body)))
    assert tick_hook_applied == 1, f"Expected 1 _fgamenew tick hook site, got {tick_hook_applied}"
    assert fx_wrapped_funcs == len(FX_RNG_FUNCS), f"Expected {len(FX_RNG_FUNCS)} fx_rng funcs, got {fx_wrapped_funcs}"

    # Emit game_recomp.h
    hdr_lines = [
        "/* Auto-generated by recomp/tools/lift_bbmodule.py — DO NOT EDIT */",
        "#ifndef BB_GAME_RECOMP_H",
        "#define BB_GAME_RECOMP_H",
        "",
        '#include "runtime/bb_api.h"',
        '#include "runtime/bb_math.h"',
        '#include "game_data.h"',
        "",
        "#ifdef __cplusplus",
        'extern "C" {',
        "#endif",
        "",
        f"#define BB_SYM_COUNT {len(rt_entries)}",
        "",
        "typedef enum BBSymId {",
    ]
    for e in rt_entries:
        nm = e["symbol"]
        hdr_lines.append(f"    {rt_sym_ids[nm]} = {e['id']}, /* {nm} (stack={e['stack_bytes']}, ret={e['ret_type']}) */")
    hdr_lines += [
        "} BBSymId;",
        "",
        INLINE_ALU_FPU_HELPERS,
        "/* Rollback & fixed-timestep tick hook implemented by rollback_bridge.c */",
        "void bb_game_tick_hook(BBState *s, float elapsed);",
        "",
        "/* Lifted game functions (217: __MAIN + 216 _f* functions) */",
    ]
    for _, _, fn in func_ranges:
        hdr_lines.append(f"void bb_fn_{c_ident(fn)}(BBState *s);")
    hdr_lines += [
        "",
        "#ifdef __cplusplus",
        "}",
        "#endif",
        "#endif /* BB_GAME_RECOMP_H */",
        "",
    ]
    with open(os.path.join(OUT_DIR, "game_recomp.h"), "w", encoding="utf-8") as f:
        f.write("\n".join(hdr_lines))

    # Emit game_data.h
    data_sz = len(code) - DATA_START
    assert data_sz == 0x2A84, f"Expected BB_MODULE_DATA_SIZE 0x2A84, got {data_sz:#x}"
    dh_lines = [
        "/* Auto-generated by recomp/tools/lift_bbmodule.py — DO NOT EDIT */",
        "#ifndef BB_GAME_DATA_H",
        "#define BB_GAME_DATA_H",
        "",
        "#include <stdint.h>",
        '#include "runtime/bb_api.h"',
        "",
        "#ifdef __cplusplus",
        'extern "C" {',
        "#endif",
        "",
        "/* Named global/array/type/section guest addresses (via BB_DATA_ADDR) */",
    ]
    for nm in sorted(k for k in syms if k.startswith(("_v", "_a", "_t")) or k in ("__LIBS", "__DATA")):
        dh_lines.append(f"#define BB_ADDR_{c_ident(nm)} BB_DATA_ADDR({syms[nm]:#x}u)")
    dh_lines += [
        "",
        "/* Copy static data into s->mem at BB_DATA_BASE and patch all 417 data abs relocs. */",
        "void bb_game_data_init(BBState *s);",
        "",
        f"extern const uint8_t bb_game_data_image[{data_sz}];",
        "",
        "#ifdef __cplusplus",
        "}",
        "#endif",
        "#endif /* BB_GAME_DATA_H */",
        "",
    ]
    with open(os.path.join(OUT_DIR, "game_data.h"), "w", encoding="utf-8") as f:
        f.write("\n".join(dh_lines))

    # Emit game_data.c
    data_bytes = code[DATA_START:]
    data_abs_relocs = [(off, nm) for nm, off in abs_relocs if off >= DATA_START]
    dc_lines = [
        "/* Auto-generated by recomp/tools/lift_bbmodule.py — DO NOT EDIT */",
        '#include "game_data.h"',
        '#include "game_recomp.h"',
        "#include <string.h>",
        "",
        f"const uint8_t bb_game_data_image[{data_sz}] = {{",
    ]
    for i in range(0, len(data_bytes), 16):
        chunk = ", ".join(f"0x{b:02x}" for b in data_bytes[i:i + 16])
        dc_lines.append(f"    {chunk},")
    dc_lines += [
        "};",
        "",
        "void bb_game_data_init(BBState *s) {",
        "    /* Initialize Blitz3D scalar type descriptors in BB_RTDESC_BASE */",
        "    bb_w32(s, BB_TYPE_INT_ADDR + BB_TYPE_OFF_KIND, 1u);",
        "    bb_w32(s, BB_TYPE_FLT_ADDR + BB_TYPE_OFF_KIND, 2u);",
        "    bb_w32(s, BB_TYPE_STR_ADDR + BB_TYPE_OFF_KIND, 3u);",
        "",
        "    memcpy(s->mem + BB_DATA_BASE, bb_game_data_image, BB_MODULE_DATA_SIZE);",
        "    if (s->arena.data_used < BB_MODULE_DATA_SIZE) {",
        "        s->arena.data_used = BB_MODULE_DATA_SIZE;",
        "    }",
        "",
        f"    /* Patch {len(data_abs_relocs)} data-region absolute relocations */",
    ]
    for off, nm in sorted(data_abs_relocs):
        val = load_sym_expr(nm, syms)
        dc_lines.append(f"    bb_w32(s, BB_DATA_ADDR({off:#x}u), {val}); /* {nm} */")
    dc_lines += ["}", ""]
    with open(os.path.join(OUT_DIR, "game_data.c"), "w", encoding="utf-8") as f:
        f.write("\n".join(dc_lines))

    # Emit balanced C shards
    shards: list[list[str]] = [[] for _ in range(NUM_SHARDS)]
    shard_sizes = [0] * NUM_SHARDS
    for _, body in lifted_funcs:
        idx = min(range(NUM_SHARDS), key=lambda k: shard_sizes[k])
        shards[idx].append(body)
        shard_sizes[idx] += body.count("\n")

    for i, funcs_in_shard in enumerate(shards):
        p = os.path.join(OUT_DIR, f"game_recomp_{i}.c")
        with open(p, "w", encoding="utf-8") as f:
            f.write("/* Auto-generated by recomp/tools/lift_bbmodule.py — DO NOT EDIT */\n")
            f.write('#include "game_recomp.h"\n\n')
            f.write("#ifdef _MSC_VER\n")
            f.write("#pragma warning(disable: 4102 4101 4146 4244 4702)\n")
            f.write("#endif\n\n")
            f.write("\n\n".join(funcs_in_shard))
            f.write("\n")

    print("LIFT COMPLETE:")
    print(f"  Functions lifted : {len(lifted_funcs)}")
    print(f"  Total insns      : {len(insns)} (unique mnemonics: {len(mnem_counts)})")
    print(f"  Emitted C stmts  : {total_stmts}")
    print(f"  Rel relocs       : {matched_rel}/{len(rel_relocs)}")
    print(f"  Abs relocs       : {matched_abs} code + {len(data_abs_relocs)} data = {matched_abs + len(data_abs_relocs)}/{len(abs_relocs)}")
    print(f"  Runtime symbols  : {len(rt_entries)} (IDs 0..{len(rt_entries)-1} from bb_signatures.json)")
    print(f"  Jump targets     : {len(jump_targets)} (all valid insn starts)")
    print(f"  FX RNG wrapped   : {fx_wrapped_funcs}/{len(FX_RNG_FUNCS)} functions")
    print(f"  Tick hook sites  : {tick_hook_applied} (_fgamenew 01e14a..01e15c)")
    print(f"  Shards           : {NUM_SHARDS} -> line counts {shard_sizes}")
    print("  Unhandled        : 0")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
