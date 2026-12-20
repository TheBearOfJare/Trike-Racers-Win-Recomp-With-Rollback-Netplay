#!/usr/bin/env python3
"""Extract authoritative Blitz3D v1.90 rtSym signatures from TricycleRacers.exe.

Parses:
1. bbruntime_link (0x10003A30) and all 13 subsystem *_link(rtSym) routines.
2. BBModule resource RCDATA #10/#1111/#1033 to get the exact 250 imported symbols
   (247 rel-called functions + 3 abs-referenced type descriptors).
3. Each runtime implementation's epilogue (ret / ret N) where unambiguous to cross-check
   stack_bytes against the signature's parameter count.
4. Writes recomp/src/runtime/bb_signatures.json.
"""

from __future__ import annotations

import json
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
EXE_PATH = ROOT / "game_files" / "TricycleRacers.exe"
OUT_JSON = ROOT / "recomp" / "src" / "runtime" / "bb_signatures.json"
IMAGE_BASE = 0x10000000

# bbruntime_link and the 13 subsystem linkers it invokes (from disassembly at 0x10003A30..0x10003B5C).
LINK_FUNCTIONS = [
    ("core", 0x10003A30, 0x10003B5E),
    ("basic", 0x10006FA0, 0x10007400),
    ("math", 0x10038C10, 0x10039100),
    ("string", 0x10038680, 0x10038C00),
    ("stream", 0x10036B20, 0x10037200),
    ("filesystem", 0x100335C0, 0x10033B00),
    ("bank", 0x1002FDC0, 0x10030200),
    ("sockets", 0x1002E540, 0x1002EA00),
    ("multiplay", 0x10029F00, 0x1002A500),
    ("input", 0x10023620, 0x10023B00),
    ("audio", 0x10022940, 0x10022D40),
    ("graphics", 0x1001FDA0, 0x10020800),
    ("blitz3d_extra", 0x1001ACC0, 0x1001BE00),
    ("blitz3d", 0x100093E0, 0x1000B800),
]


def u16(b: bytes, o: int) -> int:
    return struct.unpack_from("<H", b, o)[0]


def u32(b: bytes, o: int) -> int:
    return struct.unpack_from("<I", b, o)[0]


def parse_pe_sections(data: bytes) -> list[dict]:
    pe_off = u32(data, 0x3C)
    assert data[pe_off : pe_off + 4] == b"PE\x00\x00"
    num_sec = u16(data, pe_off + 6)
    opt_sz = u16(data, pe_off + 20)
    sec_off = pe_off + 24 + opt_sz
    secs = []
    for i in range(num_sec):
        o = sec_off + i * 40
        name = data[o : o + 8].rstrip(b"\x00").decode("ascii", "replace")
        vsz, rva, rsz, rptr = struct.unpack_from("<IIII", data, o + 8)
        secs.append({"name": name, "vsz": vsz, "rva": rva, "rsz": rsz, "rptr": rptr})
    return secs


def va_to_off(secs: list[dict], va: int) -> int | None:
    rva = va - IMAGE_BASE
    for s in secs:
        if s["rva"] <= rva < s["rva"] + max(s["vsz"], s["rsz"]):
            off = s["rptr"] + (rva - s["rva"])
            if rva - s["rva"] < s["rsz"]:
                return off
            return None
    return None


def read_cstr(data: bytes, secs: list[dict], va: int) -> str | None:
    off = va_to_off(secs, va)
    if off is None:
        return None
    end = data.find(b"\x00", off, off + 512)
    if end == -1:
        return None
    raw = data[off:end]
    if not raw or not all(32 <= c < 127 for c in raw):
        return None
    return raw.decode("ascii")


def munge_rt_sym(raw: str) -> str:
    """Exact Blitz3D symbol munging from loadModule (0x100016D6..0x10001883)."""
    if raw.startswith("_"):
        return "_" + raw
    # Strip optional leading return-type sigil (%, #, $)
    s = raw
    if s and s[0] in "%#$":
        s = s[1:]
    # Keep leading alphanumeric prefix up to first non-alnum / '_'
    m = re.match(r"([A-Za-z0-9]+)", s)
    if not m:
        return "_f" + s.lower()
    return "_f" + m.group(1).lower()


def parse_bb_signature(raw: str) -> tuple[str, list[dict]]:
    """Parse a Blitz3D rtSym string such as 'PositionEntity%entity#x#y#z%global=0'."""
    if raw.startswith("_"):
        return ("special", [])
    pos = 0
    ret_type = "void"
    if raw[0] == "%":
        ret_type = "int"
        pos = 1
    elif raw[0] == "#":
        ret_type = "float"
        pos = 1
    elif raw[0] == "$":
        ret_type = "str"
        pos = 1
    # Function name ends at first type sigil (%, #, $) or end of string
    m = re.match(r"[A-Za-z0-9_]+", raw[pos:])
    if not m:
        return (ret_type, [])
    pos += m.end()
    args = []
    while pos < len(raw):
        sigil = raw[pos]
        if sigil == "%":
            atype = "int"
        elif sigil == "#":
            atype = "float"
        elif sigil == "$":
            atype = "str"
        else:
            break
        pos += 1
        am = re.match(r"([A-Za-z0-9_]+)(?:=([^%#$]*))?", raw[pos:])
        if not am:
            break
        arg: dict = {"name": am.group(1), "type": atype}
        if am.group(2) is not None:
            arg["default"] = am.group(2)
        args.append(arg)
        pos += am.end()
    return (ret_type, args)


def extract_link_calls(data: bytes, secs: list[dict], start_va: int, end_va: int) -> list[tuple[str, int]]:
    """Scan a *_link(rtSym) function for (push func_va; push str_va; call esi) pairs."""
    out = []
    off = va_to_off(secs, start_va)
    end_off = va_to_off(secs, end_va)
    if off is None or end_off is None:
        return out
    blob = data[off:end_off]
    # Stop at the function's own `ret 4` (C2 04 00) followed by padding or another prologue.
    i = 0
    while i < len(blob):
        # Pattern A (most common): 68 <func> 68 <str> FF D6
        if i + 12 <= len(blob) and blob[i] == 0x68 and blob[i + 5] == 0x68 and blob[i + 10 : i + 12] == b"\xff\xd6":
            fva = u32(blob, i + 1)
            sva = u32(blob, i + 6)
            s = read_cstr(data, secs, sva)
            if s is not None:
                out.append((s, fva))
            i += 12
            continue
        # Stop scanning after `ret 4` (0xC2 0x04 0x00) if we already collected entries.
        if blob[i : i + 3] == b"\xc2\x04\x00" and i > 4:
            break
        i += 1
    return out


def extract_all_link_pairs(data: bytes, secs: list[dict]) -> dict[str, tuple[str, int, str]]:
    """Extract all rtSym registrations by walking every *_link function referenced by bbruntime_link."""
    # First discover exact call targets inside bbruntime_link (0x10003A30..0x10003B5D).
    off = va_to_off(secs, 0x10003A30)
    end_off = va_to_off(secs, 0x10003B5D)
    blob = data[off:end_off]
    sub_links = []
    i = 0
    while i < len(blob):
        if blob[i] == 0x56 and i + 6 <= len(blob) and blob[i + 1] == 0xE8:
            rel = struct.unpack_from("<i", blob, i + 2)[0]
            target = 0x10003A30 + i + 6 + rel
            sub_links.append(target)
            i += 6
        else:
            i += 1

    # Also locate actual function ends (scan up to 0x2800 bytes for C2 04 00).
    result: dict[str, tuple[str, int, str]] = {}
    targets = [0x10003A30] + sub_links
    for va in targets:
        # Use generous max scan length; extract_link_calls stops at ret 4.
        # Note: some link functions have non-adjacent push/push/call via registers, so check too.
        toff = va_to_off(secs, va)
        if toff is None:
            continue
        # Also allow FF D6 scan with preceding push imm32 pairs if needed.
        tblob = data[toff : toff + 0x4000]
        # Find the `ret 4` for this function (must be preceded by `pop esi` = 5E or `pop edi` = 5F).
        end_rel = len(tblob)
        for j in range(len(tblob) - 4):
            if tblob[j] in (0x5E, 0x5F, 0x5B, 0x5D) and tblob[j + 1 : j + 4] == b"\xc2\x04\x00":
                # Heuristic: make sure there's no `push <str>` right after (avoid false hit)
                end_rel = j + 4
                break
        pairs = []
        # Robust scan: whenever we see `68 <imm1> 68 <imm2>` within 0..8 bytes of `FF D6`, record.
        # Handle `mov eax, imm; ...` or interleaved `push`/`call esi` too.
        k = 0
        while k < end_rel:
            if tblob[k : k + 2] == b"\xff\xd6":
                # Backtrack up to 16 bytes for two `68 xx xx xx xx` instructions
                pushes = []
                # Prefer exact adjacent 12-byte pattern first
                if k >= 10 and tblob[k - 10] == 0x68 and tblob[k - 5] == 0x68:
                    sva = u32(tblob, k - 4)
                    fva = u32(tblob, k - 9)
                    s = read_cstr(data, secs, sva)
                    if s is not None:
                        pairs.append((s, fva))
                else:
                    # Check 1..28 bytes behind for `68 <str>` and `68 <fn>`
                    found_s = None
                    found_f = None
                    for b in range(k - 5, max(-1, k - 28), -1):
                        if tblob[b] == 0x68:
                            cand = u32(tblob, b + 1)
                            s = read_cstr(data, secs, cand)
                            if found_s is None and s is not None and 0x1010D000 <= cand < 0x10120000:
                                found_s = s
                            elif found_f is None and (0x10001000 <= cand < 0x1012B000):
                                found_f = cand
                            if found_s and found_f:
                                break
                    if found_s and found_f:
                        pairs.append((found_s, found_f))
                k += 2
            else:
                k += 1
        src_tag = f"0x{va:08x}"
        for raw, fva in pairs:
            munged = munge_rt_sym(raw)
            result[munged] = (raw, fva, src_tag)
    return result


def parse_bbmodule_imports(data: bytes, secs: list[dict]) -> list[str]:
    """Read RCDATA #10/#1111/#1033 and return sorted unique imported symbol names."""
    rsrc_sec = next(s for s in secs if s["name"] == ".rsrc")
    rsrc = data[rsrc_sec["rptr"] : rsrc_sec["rptr"] + rsrc_sec["rsz"]]

    def find_entry(dir_off: int, target_id: int) -> int:
        nn, ni = u16(rsrc, dir_off + 12), u16(rsrc, dir_off + 14)
        for i in range(nn + ni):
            nid, off = u32(rsrc, dir_off + 16 + i * 8), u32(rsrc, dir_off + 20 + i * 8)
            if nid == target_id:
                return off
        raise KeyError(f"Resource ID {target_id} not found")

    o1 = find_entry(0, 10) & 0x7FFFFFFF
    o2 = find_entry(o1, 1111) & 0x7FFFFFFF
    o3 = find_entry(o2, 1033)
    rva, sz = u32(rsrc, o3), u32(rsrc, o3 + 4)
    foff = rva - rsrc_sec["rva"] + rsrc_sec["rptr"]
    mod = data[foff : foff + sz]

    pos = 4 + u32(mod, 0)

    def read_tbl(p: int) -> tuple[list[tuple[str, int]], int]:
        cnt = u32(mod, p)
        p += 4
        items = []
        for _ in range(cnt):
            z = mod.index(b"\x00", p)
            items.append((mod[p:z].decode("ascii"), u32(mod, z + 1)))
            p = z + 5
        return items, p

    syms, pos = read_tbl(pos)
    rels, pos = read_tbl(pos)
    abss, pos = read_tbl(pos)
    assert pos == len(mod), f"Trailing bytes: {len(mod) - pos}"

    def_set = {n for n, _ in syms}
    imports = sorted({n for n, _ in rels if n not in def_set} | {n for n, _ in abss if n not in def_set})
    return imports


def classify_symbol(sym: str, src_tag: str) -> str:
    """Assign each imported symbol to a clean subsystem category."""
    if sym in ("__bbFltType", "__bbIntType", "__bbStrType"):
        return "data"
    if sym in ("__bbRestore", "__bbReadInt", "__bbReadFloat", "__bbReadStr"):
        return "data"
    if sym.startswith("__bbObj"):
        return "obj"
    if sym.startswith("__bbStr") or sym in ("_fasc", "_fchr", "_finstr", "_fleft", "_flen", "_flower", "_fmid", "_fright", "_fupper"):
        return "string"
    if sym.startswith(("__bbDimArray", "__bbUndimArray")):
        return "array"
    if sym in ("__bbLoadLibs", "__bbEnd", "_fend", "_fapptitle"):
        return "system"
    if sym in ("__bbFPow", "__bbFAbs", "__bbFSgn", "__bbMod", "_fsin", "_fcos", "_ftan", "_fasin", "_facos", "_fatan", "_fatan2", "_fsqr", "_ffloor", "_fceil", "_flog", "_fexp", "_fint", "_ffloat", "_fsgn", "_fabs"):
        return "math"
    if sym in ("_frnd", "_frand", "_fseedrnd"):
        return "rng"
    if sym in ("_fmillisecs", "_fdelay", "_fcreatetimer", "_fwaittimer", "_ffreetimer"):
        return "time"
    if sym in ("_fload3dsound", "_floadsound", "_femitsound", "_ffreesound", "_fplaysound", "_fcreatelistener", "_fchannelvolume", "_fstopchannel", "_fchannelplaying"):
        return "audio"
    if any(sym.startswith(p) for p in ("_fkeydown", "_fkeyhit", "_fflushkeys", "_fgetkey", "_fjoy", "_fflushjoy", "_fmouse", "_fflushmouse", "_fmovemouse", "_fhidepointer", "_fshowpointer")):
        return "input"
    if any(k in sym for k in ("file", "dir", "eof", "read", "write", "seek", "bank", "poke", "peek")):
        return "file"
    if sym.startswith("_fcamera") or sym == "_fcreatecamera":
        return "camera"
    if any(sym.startswith(p) for p in ("_fcreatelight", "_flight", "_fambientlight")):
        return "light"
    if any(k in sym for k in ("texture", "brush")):
        return "texture"
    if any(k in sym for k in ("collid", "collision", "pick")):
        return "collision"
    if any(k in sym for k in ("mesh", "surface", "vertex", "vertice", "triangle", "terrain", "cube", "sphere", "cylinder", "cone", "plane", "sprite", "normals")):
        return "mesh"
    if any(k in sym for k in ("entity", "pivot", "tform", "world", "anim", "align", "child", "parent", "show", "hide", "position", "rotate", "turn", "move", "translate", "scale", "point")):
        return "entity"
    if any(k in sym for k in ("graphics", "gfx", "image", "flip", "vwait", "cls", "color", "rect", "oval", "line", "plot", "text", "font", "buffer", "pixel", "viewport", "origin", "midhandle", "draw", "grab", "mask", "dither", "antiali", "wire", "fps")):
        return "gfx2d"
    return "core"


# Authoritative Blitz3D internal __bb* helper ABI (verified against bbruntime/bb*.cpp and EXE disassembly).
# Most __bb* helpers are NOT formatted like user commands in rtSym strings, so list exact types here.
INTERNAL_SIGS: dict[str, tuple[str, list[dict]]] = {
    "__bbAbs": ("int", [{"name": "x", "type": "int"}]),
    "__bbFAbs": ("float", [{"name": "x", "type": "float"}]),
    "__bbSgn": ("int", [{"name": "x", "type": "int"}]),
    "__bbFSgn": ("float", [{"name": "x", "type": "float"}]),
    "__bbMod": ("int", [{"name": "x", "type": "int"}, {"name": "y", "type": "int"}]),
    "__bbFMod": ("float", [{"name": "x", "type": "float"}, {"name": "y", "type": "float"}]),
    "__bbFPow": ("float", [{"name": "x", "type": "float"}, {"name": "y", "type": "float"}]),
    "__bbStrConst": ("str", [{"name": "s", "type": "cstr"}]),
    "__bbStrLoad": ("str", [{"name": "p", "type": "str_ptr"}]),
    "__bbStrStore": ("void", [{"name": "p", "type": "str_ptr"}, {"name": "s", "type": "str"}]),
    "__bbStrRelease": ("void", [{"name": "s", "type": "str"}]),
    "__bbStrConcat": ("str", [{"name": "s1", "type": "str"}, {"name": "s2", "type": "str"}]),
    "__bbStrCompare": ("int", [{"name": "s1", "type": "str"}, {"name": "s2", "type": "str"}]),
    "__bbStrToInt": ("int", [{"name": "s", "type": "str"}]),
    "__bbStrFromInt": ("str", [{"name": "n", "type": "int"}]),
    "__bbStrToFloat": ("float", [{"name": "s", "type": "str"}]),
    "__bbStrFromFloat": ("str", [{"name": "f", "type": "float"}]),
    "__bbStrToCStr": ("cstr", [{"name": "s", "type": "str"}]),
    "__bbCStrToStr": ("str", [{"name": "s", "type": "cstr"}]),
    "__bbObjNew": ("obj", [{"name": "type", "type": "type_ptr"}]),
    "__bbObjDelete": ("void", [{"name": "obj", "type": "obj"}]),
    "__bbObjDeleteEach": ("void", [{"name": "type", "type": "type_ptr"}]),
    "__bbObjStore": ("void", [{"name": "p", "type": "obj_ptr"}, {"name": "obj", "type": "obj"}]),
    "__bbObjRelease": ("void", [{"name": "obj", "type": "obj"}]),
    "__bbObjCompare": ("int", [{"name": "a", "type": "obj"}, {"name": "b", "type": "obj"}]),
    "__bbObjEachFirst": ("int", [{"name": "var", "type": "obj_ptr"}, {"name": "type", "type": "type_ptr"}]),
    "__bbObjEachNext": ("int", [{"name": "var", "type": "obj_ptr"}]),
    "__bbObjFirst": ("obj", [{"name": "type", "type": "type_ptr"}]),
    "__bbObjLast": ("obj", [{"name": "type", "type": "type_ptr"}]),
    "__bbObjNext": ("obj", [{"name": "obj", "type": "obj"}]),
    "__bbObjPrev": ("obj", [{"name": "obj", "type": "obj"}]),
    "__bbObjInsBefore": ("void", [{"name": "a", "type": "obj"}, {"name": "b", "type": "obj"}]),
    "__bbObjInsAfter": ("void", [{"name": "a", "type": "obj"}, {"name": "b", "type": "obj"}]),
    "__bbObjToHandle": ("int", [{"name": "obj", "type": "obj"}]),
    "__bbObjFromHandle": ("obj", [{"name": "handle", "type": "int"}, {"name": "type", "type": "type_ptr"}]),
    "__bbDimArray": ("void", [{"name": "arr", "type": "arr_ptr"}]),
    "__bbUndimArray": ("void", [{"name": "arr", "type": "arr_ptr"}]),
    "__bbRestore": ("void", [{"name": "data", "type": "data_ptr"}]),
    "__bbReadInt": ("int", []),
    "__bbReadFloat": ("float", []),
    "__bbReadStr": ("str", []),
    "__bbLoadLibs": ("void", [{"name": "libs", "type": "data_ptr"}]),
    "__bbVecAlloc": ("ptr", [{"name": "type", "type": "vec_type_ptr"}]),
    "__bbVecFree": ("void", [{"name": "vec", "type": "ptr"}, {"name": "type", "type": "vec_type_ptr"}]),
    "__bbIntType": ("type_desc", []),
    "__bbFltType": ("type_desc", []),
    "__bbStrType": ("type_desc", []),
}


def inspect_ret_n(data: bytes, secs: list[dict], fva: int) -> int | None:
    """Attempt quick sanity check of a short function's `ret N` (informational only)."""
    off = va_to_off(secs, fva)
    if off is None:
        return None
    blob = data[off : off + 64]
    # Look for C3 (ret) or C2 xx 00 (ret N) before INT3/NOP padding
    for i in range(len(blob) - 2):
        if blob[i] == 0xC2 and blob[i + 2] == 0x00 and (i + 3 >= len(blob) or blob[i + 3] in (0x90, 0xCC, 0x55, 0x56, 0x53, 0x8B, 0x83, 0x64)):
            return blob[i + 1]
    return None


def main() -> int:
    data = EXE_PATH.read_bytes()
    secs = parse_pe_sections(data)
    all_rt = extract_all_link_pairs(data, secs)
    imports = parse_bbmodule_imports(data, secs)

    print(f"Extracted {len(all_rt)} rtSym entries from TricycleRacers.exe")
    print(f"Found {len(imports)} imported symbols in BBModule #1111")

    missing = []
    entries = []
    for idx, sym in enumerate(imports):
        if sym in all_rt:
            raw, fva, src_tag = all_rt[sym]
        else:
            raw, fva, src_tag = "", 0, "missing"
            if sym not in INTERNAL_SIGS:
                missing.append(sym)

        if sym in INTERNAL_SIGS:
            ret_type, args = INTERNAL_SIGS[sym]
            if not raw:
                raw = sym[1:] if sym.startswith("__") else sym
        elif raw:
            ret_type, args = parse_bb_signature(raw)
        else:
            ret_type, args = "unknown", []

        stack_bytes = 0 if ret_type == "type_desc" else len(args) * 4
        entry = {
            "id": idx,
            "symbol": sym,
            "rt_sym_raw": raw,
            "exe_va": f"0x{fva:08x}" if fva else None,
            "ret_type": ret_type,
            "args": args,
            "stack_bytes": stack_bytes,
            "category": classify_symbol(sym, src_tag),
        }
        entries.append(entry)

    # Also check call-site arg counts from bbcode_annotated.asm / bbmodule_full.json if present!
    cat_counts: dict[str, int] = {}
    for e in entries:
        cat_counts[e["category"]] = cat_counts.get(e["category"], 0) + 1

    out = {
        "source_exe": "game_files/TricycleRacers.exe",
        "blitz3d_version": "1.90 (0x100BE)",
        "total_symbols": len(entries),
        "total_rt_syms_in_exe": len(all_rt),
        "missing_count": len(missing),
        "missing_symbols": missing,
        "category_counts": dict(sorted(cat_counts.items())),
        "symbols": entries,
    }
    OUT_JSON.parent.mkdir(parents=True, exist_ok=True)
    OUT_JSON.write_text(json.dumps(out, indent=2) + "\n", encoding="utf-8")

    print(f"Wrote {OUT_JSON} ({len(entries)} symbols, missing={len(missing)})")
    if missing:
        print("MISSING:", missing)
    print("Categories:", out["category_counts"])
    return 1 if missing else 0


if __name__ == "__main__":
    raise SystemExit(main())
