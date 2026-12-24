#!/usr/bin/env python3
"""
extract_game_files.py - Extract Tricycle Racers game_files/ from the original CD image.

Supports:
  - MODE1/2352 raw BIN images (with or without .cue)
  - 2048-byte/sector ISO images
  - Zero external dependencies (Python 3 stdlib only: struct, zlib, bz2, pathlib)

Usage:
  python extract_game_files.py "Tricycle Racers (Europe).bin" -o game_files
  python extract_game_files.py   # auto-detects *.bin / *.iso in current or parent folder
"""

from __future__ import annotations

import argparse
import bz2
import os
import struct
import sys
import zlib
from pathlib import Path
from typing import Dict, List, Optional, Tuple


# ---------------------------------------------------------------------------
# Minimal ISO9660 / Joliet reader (supports MODE1/2352 BIN and 2048-byte ISO)
# ---------------------------------------------------------------------------

class DiscImage:
    def __init__(self, path: Path):
        self.path = path
        self.f = path.open("rb")
        self.size = path.stat().st_size
        self.sector_size, self.data_off = self._detect_format()
        self.root_lba, self.root_size, self.is_joliet = self._find_root()

    def close(self) -> None:
        self.f.close()

    def __enter__(self) -> "DiscImage":
        return self

    def __exit__(self, *args) -> None:
        self.close()

    def _detect_format(self) -> Tuple[int, int]:
        # Check MODE1/2352 (sync pattern 00 FF*10 00, CD001 at sector 16 + 16)
        for sector_size, data_off in ((2352, 16), (2048, 0), (2352, 24)):
            self.f.seek(16 * sector_size + data_off)
            vd = self.f.read(6)
            if vd == b"\x01CD001":
                return sector_size, data_off
        raise ValueError(f"Unsupported or unrecognized disc image: {self.path}")

    def read_sector(self, lba: int) -> bytes:
        self.f.seek(lba * self.sector_size + self.data_off)
        return self.f.read(2048)

    def read_bytes(self, lba: int, length: int) -> bytes:
        out = bytearray()
        remaining = length
        cur = lba
        while remaining > 0:
            sec = self.read_sector(cur)
            take = min(remaining, 2048)
            out.extend(sec[:take])
            remaining -= take
            cur += 1
        return bytes(out)

    def _find_root(self) -> Tuple[int, int, bool]:
        pvd = None
        svd = None
        lba = 16
        while lba < 64:
            sec = self.read_sector(lba)
            if len(sec) < 2048 or sec[1:6] != b"CD001":
                break
            vd_type = sec[0]
            if vd_type == 1 and pvd is None:
                pvd = sec
            elif vd_type == 2 and svd is None:
                esc = sec[88:91]
                if esc in (b"%/@", b"%/C", b"%/E"):
                    svd = sec
            elif vd_type == 255:
                break
            lba += 1
        if svd is not None:
            rec = svd[156:190]
            return struct.unpack_from("<I", rec, 2)[0], struct.unpack_from("<I", rec, 10)[0], True
        if pvd is not None:
            rec = pvd[156:190]
            return struct.unpack_from("<I", rec, 2)[0], struct.unpack_from("<I", rec, 10)[0], False
        raise ValueError("No ISO9660 Primary/Supplementary Volume Descriptor found.")

    def _decode_name(self, raw: bytes) -> str:
        if self.is_joliet:
            name = raw.decode("utf-16-be", errors="replace")
        else:
            name = raw.decode("ascii", errors="replace")
        if ";" in name:
            name = name.split(";", 1)[0]
        if name.endswith("."):
            name = name[:-1]
        return name

    def list_dir(self, lba: int, size: int) -> List[Tuple[str, int, int, bool]]:
        data = self.read_bytes(lba, size)
        entries: List[Tuple[str, int, int, bool]] = []
        pos = 0
        while pos < len(data):
            rec_len = data[pos]
            if rec_len == 0:
                pos = ((pos // 2048) + 1) * 2048
                continue
            if pos + rec_len > len(data):
                break
            rec = data[pos : pos + rec_len]
            elba = struct.unpack_from("<I", rec, 2)[0]
            esize = struct.unpack_from("<I", rec, 10)[0]
            flags = rec[25]
            nlen = rec[32]
            raw_name = rec[33 : 33 + nlen]
            pos += rec_len
            if raw_name in (b"\x00", b"\x01"):
                continue
            name = self._decode_name(raw_name)
            entries.append((name, elba, esize, bool(flags & 2)))
        return entries

    def read_file_by_path(self, rel_path: str) -> bytes:
        parts = [p for p in rel_path.replace("\\", "/").split("/") if p]
        cur_lba, cur_size = self.root_lba, self.root_size
        for idx, part in enumerate(parts):
            want = part.lower()
            found = None
            for name, elba, esize, is_dir in self.list_dir(cur_lba, cur_size):
                if name.lower() == want:
                    found = (elba, esize, is_dir)
                    break
            if found is None:
                raise FileNotFoundError(f"Path not found in disc image: {rel_path} (missing '{part}')")
            cur_lba, cur_size, is_dir = found
            if idx < len(parts) - 1 and not is_dir:
                raise NotADirectoryError(f"Expected directory for '{part}' in {rel_path}")
        return self.read_bytes(cur_lba, cur_size)


# ---------------------------------------------------------------------------
# Clickteam Install Creator SFX extractor
# ---------------------------------------------------------------------------

def decompress_clickteam_block(raw: bytes, skip_header: bool = True) -> bytes:
    if skip_header:
        if len(raw) < 5:
            return b""
        # Layout: <uint32 uncompressed_size><uint8 method><payload>
        _usize, method = struct.unpack_from("<IB", raw, 0)
        payload = raw[5:]
    else:
        method = 1
        payload = raw

    if method == 0:
        return payload
    if method == 1:
        return zlib.decompress(payload)
    if method == 2:
        return bz2.decompress(payload)
    raise ValueError(f"Unsupported Clickteam compression method: {method}")


def parse_clickteam_blocks(sfx: bytes, start_off: int = 0x21006) -> Dict[int, Tuple[int, int, int]]:
    """Return {block_id: (flags, payload_offset, payload_size)}."""
    blocks: Dict[int, Tuple[int, int, int]] = {}
    pos = start_off
    if pos + 8 > len(sfx) or struct.unpack_from("<H", sfx, pos)[0] != 0x1435:
        # Fallback scan for Clickteam block 0x1435 header (flags=1)
        pos = sfx.find(b"\x35\x14\x01\x00", 0x10000)
        if pos < 0:
            raise ValueError("Could not locate Clickteam Install Creator block stream in setup.exe")

    while pos + 8 <= len(sfx):
        bid, flags, size = struct.unpack_from("<HHI", sfx, pos)
        blocks[bid] = (flags, pos + 8, size)
        pos += 8 + size
        if bid == 0x7F7F:
            break
    return blocks


def extract_clickteam_sfx(sfx: bytes, out_dir: Path, verbose: bool = True) -> int:
    blocks = parse_clickteam_blocks(sfx)
    if 0x143A not in blocks or 0x7F7F not in blocks:
        raise ValueError("Missing Clickteam file table (0x143a) or data block (0x7f7f)")

    _flags, tbl_off, tbl_size = blocks[0x143A]
    tbl_raw = sfx[tbl_off : tbl_off + tbl_size]
    tbl = decompress_clickteam_block(tbl_raw, skip_header=True)

    _dflags, data_base, _data_size = blocks[0x7F7F]

    file_count = struct.unpack_from("<I", tbl, 0)[0]
    pos = 4
    extracted = 0
    mismatches = 0

    for idx in range(file_count):
        if pos + 2 > len(tbl):
            raise ValueError(f"Truncated file table at entry {idx}/{file_count}")
        esz = struct.unpack_from("<H", tbl, pos)[0]
        if esz < 46 or pos + esz > len(tbl):
            raise ValueError(f"Invalid entry size {esz} at entry {idx}")
        entry = tbl[pos : pos + esz]
        pos += esz

        # Header layout (verified on Tricycle Racers setup.exe):
        #   0x00: uint16 entry_size
        #   0x02: uint16 flags (0x0002 = uninstall metadata)
        #   0x06: uint32 data_offset (relative to start of 0x7f7f payload)
        #   0x0a: uint32 comp_size
        #   0x12: uint32 uncomp_size
        #   0x3e: NUL-terminated relative path
        flags = struct.unpack_from("<H", entry, 0x02)[0]
        data_off = struct.unpack_from("<I", entry, 0x06)[0]
        comp_sz = struct.unpack_from("<I", entry, 0x0A)[0]
        expected_sz = struct.unpack_from("<I", entry, 0x12)[0]

        # Skip entry 0 (Uninstal.exe stub metadata)
        if idx == 0 and (flags & 0x0002):
            continue

        name_off = 0x3E
        if name_off >= len(entry):
            continue
        nul = entry.find(b"\x00", name_off)
        rel_str = entry[name_off : nul if nul >= 0 else len(entry)].decode("cp1252", errors="replace").strip()
        if not rel_str:
            continue

        # Safety: reject path traversal
        rel_norm = rel_str.replace("\\", "/").lstrip("/")
        if ".." in rel_norm.split("/"):
            raise ValueError(f"Unsafe path in installer archive: {rel_str}")

        dst = out_dir / rel_norm
        dst.parent.mkdir(parents=True, exist_ok=True)

        # Per-file chunk starts with <uint32 crc_or_tag><uint8 method> followed by comp_sz bytes.
        raw_start = data_base + data_off
        if comp_sz == 0 and expected_sz == 0:
            payload = b""
        else:
            method = sfx[raw_start + 4] if (raw_start + 5) <= len(sfx) else -1
            if method == 1:
                payload = zlib.decompress(sfx[raw_start + 5 : raw_start + 5 + comp_sz])
            elif method == 2:
                payload = bz2.decompress(sfx[raw_start + 5 : raw_start + 5 + comp_sz])
            elif method == 0:
                payload = sfx[raw_start + 5 : raw_start + 5 + comp_sz]
            else:
                payload = sfx[raw_start : raw_start + comp_sz]

        dst.write_bytes(payload)
        extracted += 1
        if expected_sz != 0 and len(payload) != expected_sz:
            # Verify via header check only when expected_sz looks like a real size
            if expected_sz < 100_000_000:
                mismatches += 1
                if verbose:
                    print(f"[warn] size mismatch {rel_norm}: got {len(payload)}, expected {expected_sz}")

    if verbose:
        print(f"[extract] Extracted {extracted} files to {out_dir} ({mismatches} size mismatches)")
    return extracted


def find_default_image() -> Optional[Path]:
    for base in (Path.cwd(), Path(__file__).resolve().parents[2], Path(__file__).resolve().parent):
        for pat in ("*Tricycle*Racers*.bin", "*Tricycle*Racers*.iso", "*.bin", "*.iso"):
            hits = sorted(base.glob(pat))
            if hits:
                return hits[0]
    return None


def main() -> int:
    ap = argparse.ArgumentParser(
        description="Extract Tricycle Racers game_files/ from the original CD .bin/.iso image."
    )
    ap.add_argument("image", nargs="?", help="Path to Tricycle Racers (Europe).bin or .iso")
    ap.add_argument("-o", "--output", default="game_files", help="Output directory (default: game_files)")
    args = ap.parse_args()

    img_path = Path(args.image) if args.image else find_default_image()
    if img_path is None or not img_path.is_file():
        print("Error: Could not find disc image (.bin/.iso). Pass the path explicitly.", file=sys.stderr)
        return 1

    out_dir = Path(args.output)
    print(f"[extract] Opening {img_path} ...")
    with DiscImage(img_path) as disc:
        fmt = f"MODE1/{disc.sector_size} (off {disc.data_off})"
        print(f"[extract] Format: {fmt}, Joliet={disc.is_joliet}")
        print("[extract] Reading Full/Tricycle Racers/setup.exe from image ...")
        sfx = disc.read_file_by_path("Full/Tricycle Racers/setup.exe")
        print(f"[extract] setup.exe size: {len(sfx):,} bytes")

    count = extract_clickteam_sfx(sfx, out_dir, verbose=True)
    if count < 100:
        print(f"[extract] Warning: only {count} files extracted — expected ~305.", file=sys.stderr)
        return 2
    print("[extract] Done! You can now launch TrikeRacersRecomp.exe.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
