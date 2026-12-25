#!/usr/bin/env python3
"""Verify the TB710FU 16K-capable UEFI FD before it is packed into boot.img.

Checks the fixed 3 MiB layout, the required boot-chain modules in the real
nested FFS volumes, and that the DarwinBoot module carries both the 16 KiB
layout fixes and the TB710FU LZMA kernel decompression hook added by
tools/uefi/0002-darwinboot-lzma-kernel-28bf7ae.patch.

This is an offline source/binary check.  It does not prove that the firmware
boots on a device.
"""
import argparse
import hashlib
import json
import lzma
import struct
import sys
import uuid
from pathlib import Path

FD_BYTES = 0x300000
LZMA_GUID = uuid.UUID("ee4e5898-3914-4259-9d6e-dc7bd79403cf")

REQUIRED_MODULES = {
    "UniXNU": "9b665204-a133-47a2-9396-9e2b370a4e25",
    "UniXNUDxe": "29b950cf-586d-49ea-9d71-f88645ccdaf6",
    "UniXNURamDiskDxe": "75ca63ad-fbae-4a06-92a0-f937c671251d",
    "DarwinBoot": "1b64af87-8415-4b57-9b16-680d70913b9f",
    "DiskIoDxe": "6b38f7b4-ad98-40e9-9093-aca2b5a253c4",
    "PartitionDxe": "1fa1f39e-feff-4aae-bd7b-38a070a3b609",
    "Fat": "961578fe-b6b7-44c3-af35-6bc705cd2b1f",
    "EnglishDxe": "cd3bafb6-50fb-4fe8-8e4e-ab74d2c1a600",
}

# DarwinBoot 28bf7ae reads the 16K memory-floor property (f47689c0a0); the
# wide string is the Print() added by the LZMA patch.  TGran16 is only a
# DEBUG() log format string and is compiled out by the board's
# PcdDebugPropertyMask=0/PcdDebugPrintErrorLevel=0, so it is reported for
# information but is not required to be present in the binary.
MARKERS = {
    "TGran16": ("TGran16", False),
    "darwinboot-memory-floor": ("darwinboot-memory-floor", True),
    "LZMA kernel hook": ("DARWINBOOT: LZMA kernel", True),
}


def _scan_bytes(blob, state, depth):
    if depth > 8:
        raise ValueError("Unexpected firmware nesting depth")
    position = 0
    while True:
        signature = blob.find(b"_FVH", position)
        if signature < 0:
            return
        position = signature + 4
        start = signature - 40
        if start < 0 or start + 56 > len(blob):
            continue
        size = struct.unpack_from("<Q", blob, start + 32)[0]
        header = struct.unpack_from("<H", blob, start + 48)[0]
        if header < 56 or header % 2 or size < header or start + size > len(blob):
            continue
        volume = blob[start:start + size]
        if sum(struct.unpack("<" + "H" * (header // 2), volume[:header])) & 0xFFFF:
            continue
        digest = hashlib.sha256(volume).hexdigest()
        if digest in state["volumes"]:
            continue
        count, offset = 0, (header + 7) & ~7
        while offset + 24 <= len(volume):
            entry = volume[offset:offset + 24]
            if entry == b"\xff" * 24:
                break
            length, fixed = int.from_bytes(entry[20:23], "little"), 24
            if length == 0xFFFFFF:
                if offset + 32 > len(volume):
                    raise ValueError("Truncated large FFS file")
                length, fixed = struct.unpack_from("<Q", volume, offset + 24)[0], 32
            if length < fixed or offset + length > len(volume):
                raise ValueError("Invalid FFS file length")
            state["files"].add(str(uuid.UUID(bytes_le=entry[:16])).lower())
            count += 1
            if entry[18] != 0xF0:
                _sections(volume[offset + fixed:offset + length], state, depth + 1)
            offset = (offset + length + 7) & ~7
        state["volumes"][digest] = {
            "sha256": digest,
            "bytes": size,
            "ffs_files": count,
            "depth": depth,
        }


def _sections(blob, state, depth):
    offset = 0
    while offset + 4 <= len(blob):
        size = int.from_bytes(blob[offset:offset + 3], "little")
        kind, header = blob[offset + 3], 4
        if size == 0xFFFFFF:
            if offset + 8 > len(blob):
                break
            size, header = struct.unpack_from("<I", blob, offset + 4)[0], 8
        if size < header or offset + size > len(blob):
            break
        part = blob[offset:offset + size]
        if kind == 2 and size >= header + 20:
            guid = uuid.UUID(bytes_le=part[header:header + 16])
            start = struct.unpack_from("<H", part, header + 16)[0]
            if not header + 20 <= start <= size:
                raise ValueError("Invalid guided section offset")
            if guid == LZMA_GUID:
                decoded = lzma.decompress(
                    part[start:], format=lzma.FORMAT_ALONE,
                    memlimit=256 * 1024 * 1024)
                if len(decoded) > 128 * 1024 * 1024:
                    raise ValueError("Unexpectedly large decoded firmware section")
                state["decoded"].append(decoded)
                _sections(decoded, state, depth + 1)
                _scan_bytes(decoded, state, depth + 1)
            else:
                state["unhandled"].add(str(guid))
        elif kind == 0x17:
            _scan_bytes(part[header:], state, depth + 1)
        offset = (offset + size + 3) & ~3


def inspect(data):
    state = {"volumes": {}, "files": set(), "unhandled": set(), "decoded": []}
    _scan_bytes(data, state, 0)
    if not state["volumes"]:
        raise ValueError("No checksum-valid firmware volume found")
    return state


def has_marker(blobs, text):
    ascii_text = text.encode("ascii")
    wide_text = text.encode("utf-16-le")
    return any(ascii_text in blob or wide_text in blob for blob in blobs)


# Expected (base, length) tuples for RAM_Mid0, RAM_Mid1, RAM_High in MemoryMapLib.
RAM_PROFILES = {
    8: (
        (0x880000000, 0x2FB00000),
        (0x8B0000000, 0x09F00000),
        (0x8C0000000, 0x140000000),
    ),
    12: (
        (0x880000000, 0x2F900000),
        (0x8B0000000, 0x07F00000),
        (0x8C0000000, 0x22F600000),
    ),
}


def check_ram_profile(data, ram_gib):
    expected = RAM_PROFILES[ram_gib]
    anchor = struct.pack("<QQ", *expected[0])
    idx = data.find(anchor)
    if idx < 0:
        return False, f"RAM_Mid0 descriptor for {ram_gib} GiB not found"
    actual = []
    for i in range(3):
        base, length = struct.unpack_from("<QQ", data, idx + i * 0x48)
        actual.append((base, length))
    if tuple(actual) != expected:
        return False, f"RAM profile mismatch for {ram_gib} GiB: got {actual}, expected {list(expected)}"
    return True, None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("fd", type=Path)
    parser.add_argument("--ram-gib", type=int, choices=sorted(RAM_PROFILES))
    parser.add_argument("--json-out", type=Path)
    args = parser.parse_args()

    data = args.fd.read_bytes()
    problems = []
    if len(data) != FD_BYTES:
        problems.append(f"FD size {len(data):#x}, expected {FD_BYTES:#x}")

    ram_profile = None
    if args.ram_gib is not None:
        ok_ram, err = check_ram_profile(data, args.ram_gib)
        ram_profile = {"expected_gib": args.ram_gib, "ok": ok_ram, "error": err}
        if not ok_ram:
            problems.append(err)

    state = inspect(data)
    files = state["files"]
    modules = {}
    for name, guid in REQUIRED_MODULES.items():
        present = guid in files
        modules[name] = {"guid": guid, "present": present}
        if not present:
            problems.append(f"required module missing: {name} ({guid})")

    blobs = [data] + state["decoded"]
    markers = {}
    for name, (text, required) in MARKERS.items():
        ascii_hit = text.encode("ascii") in data or any(text.encode("ascii") in b for b in state["decoded"])
        wide_hit = any(text.encode("utf-16-le") in b for b in blobs)
        present = ascii_hit or wide_hit
        markers[name] = {"text": text, "required": required, "ascii": ascii_hit, "utf16le": wide_hit, "present": present}
        if required and not present:
            problems.append(f"required marker missing: {name} ({text!r})")

    report = {
        "stage": "offline-fd-verified",
        "hardware_boot_verified": False,
        "file": str(args.fd),
        "bytes": len(data),
        "sha256": hashlib.sha256(data).hexdigest(),
        "required_modules": modules,
        "markers": markers,
        "ram_profile": ram_profile,
        "volumes": list(state["volumes"].values()),
        "decoded_sections": len(state["decoded"]),
        "decoded_bytes": sum(len(b) for b in state["decoded"]),
        "unhandled_guided_sections": sorted(state["unhandled"]),
        "ok": not problems,
        "problems": problems,
    }
    if args.json_out:
        args.json_out.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report, indent=2))
    if problems:
        for problem in problems:
            print("FAIL:", problem, file=sys.stderr)
        return 1
    print("PASS: 3 MiB FD, required modules and 16K/LZMA DarwinBoot markers verified")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
