#!/usr/bin/env python3
"""
make_lha.py — Build a standard AmigaOS-compatible Level-1 LHA (.lha) archive
using method -lh0- (exact CRC-16, Amiga OS ID 'A', MS-DOS timestamps).
Compatible with AmigaOS LhA, UnArc, XADMaster, and Unix lha/7z.
"""

import os
import struct
import sys
import time


def crc16_lha(data: bytes) -> int:
    crc = 0
    for b in data:
        crc ^= b
        for _ in range(8):
            if crc & 1:
                crc = (crc >> 1) ^ 0xA001
            else:
                crc >>= 1
    return crc


def dos_datetime(ts: float) -> int:
    tm = time.localtime(ts)
    yr = max(0, tm.tm_year - 1980)
    d = ((yr & 0x7F) << 9) | ((tm.tm_mon & 0x0F) << 5) | (tm.tm_mday & 0x1F)
    t = ((tm.tm_hour & 0x1F) << 11) | ((tm.tm_min & 0x3F) << 5) | ((tm.tm_sec // 2) & 0x1F)
    return (d << 16) | t


def build_lha_entry(rel_path: str, data: bytes, mtime: float) -> bytes:
    """Build a Level-1 LHA header (-lh0-) + file payload."""
    rel_path = rel_path.replace("\\", "/")
    if "/" in rel_path:
        dirname, filename = rel_path.rsplit("/", 1)
        dirname_bytes = dirname.replace("/", "\xff").encode("latin-1") + b"\xff"
    else:
        filename = rel_path
        dirname_bytes = b""

    fname_bytes = filename.encode("latin-1")
    crc = crc16_lha(data)
    dt = dos_datetime(mtime)

    # Extended headers (Level 1):
    #   - Common CRC / placeholder or Directory Name (type 0x02) + Terminator (0x0000)
    ext = bytearray()
    if dirname_bytes:
        # Extended header: [next_size:u16][type:u8][payload]
        ext_chunk = bytes([0x02]) + dirname_bytes
        ext += struct.pack("<H", len(ext_chunk) + 2) + ext_chunk
    # Terminator for extended headers (next_size = 0)
    ext += struct.pack("<H", 0)

    # Level-1 base header (without first 2 bytes [hdr_size, hdr_sum]):
    #   method(5) = b"-lh0-"
    #   skip_size(4) = len(data) + len(ext) - 2? Wait: in LHA Level 1:
    #   compressed_size field = len(data) + sum(all extended header sizes AFTER base header's next_ext_size)
    #   Base header ends with first next_ext_size (2 bytes).
    first_ext_size = struct.unpack("<H", ext[:2])[0]
    rest_ext = bytes(ext[2:])
    skip_size = len(data) + len(rest_ext)

    base = bytearray()
    base += b"-lh0-"
    base += struct.pack("<I", skip_size)   # skip size (extended headers + payload)
    base += struct.pack("<I", len(data))   # original size
    base += struct.pack("<I", dt)          # MS-DOS timestamp
    base += bytes([0x20, 0x01])            # attr=0x20, header level=1
    base += bytes([len(fname_bytes)]) + fname_bytes
    base += struct.pack("<H", crc)
    base += b"A"                           # OS ID: Amiga
    base += struct.pack("<H", first_ext_size)

    hdr_size = len(base)
    hdr_sum = sum(base) & 0xFF
    return bytes([hdr_size, hdr_sum]) + bytes(base) + rest_ext + data


def create_lha(src_dir: str, out_lha: str) -> None:
    entries = []
    for root, dirs, files in os.walk(src_dir):
        dirs.sort()
        files.sort()
        for fn in files:
            full = os.path.join(root, fn)
            rel = os.path.relpath(full, src_dir)
            with open(full, "rb") as f:
                data = f.read()
            st = os.stat(full)
            entries.append(build_lha_entry(rel, data, st.st_mtime))

    with open(out_lha, "wb") as f:
        for e in entries:
            f.write(e)
        f.write(b"\x00")  # End-of-archive marker

    print(f"Created {out_lha} ({len(entries)} files, {os.path.getsize(out_lha)} bytes)")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        print("Usage: make_lha.py <staging_dir> <out.lha>")
        sys.exit(1)
    create_lha(sys.argv[1], sys.argv[2])
