#!/usr/bin/env python3
"""Check that Out of Zero's frame-limiter signature matches a Sky.exe build.

The mod locates Sky's frame limiter with a byte signature and then patches the
short branch that selects the display-derived frame rate.  Both the signature
and the branch are build-specific, so after every game update run:

    python tools/verify_sky.py "D:/Steam/.../Sky.exe"

The script is dependency-free: it only needs Python 3 and the PE image itself.
Exit code 0 means the build is supported by the current mod source.
"""

import struct
import sys

# Signature used by src/hooks.c (sig_FrameLimiter).
SIGNATURE = """
    55 56 48 83 EC 58 48 8D 6C 24 50 C5 F9 29 75 F0 48 89 CE
    48 8B 49 40 48 8D 55 E8 4C 8D 45 EC E8 ? ? ? ? 84 C0 74 52
    8B 86 40 05 00 00
"""

# Object offsets read by the limiter (see src/hooks.c).
OFF_DISPLAY_HZ = 0x4A8
OFF_TARGET_FPS = 0x4AC

# How far the branch patcher scans from the function entry.
PATCH_SCAN_LEN = 0x200
PATCH_TARGET_MAX = 0x300


def load_dword_rsi(off):
    """Bytes of `mov eax, dword ptr [rsi + off]` (8B 86 imm32)."""
    return bytes([0x8B, 0x86]) + struct.pack("<I", off)


def parse_signature(text):
    out = []
    for part in text.split():
        out.append(None if part in ("?", "??") else int(part, 16))
    return out


def find_pattern(data, pattern):
    """Return every offset where pattern matches; None entries are wildcards."""
    hits = []
    first = next((i for i, b in enumerate(pattern) if b is not None), None)
    if first is None:
        return hits
    needle = bytes([pattern[first]])
    start = 0
    while True:
        i = data.find(needle, start)
        if i < 0:
            return hits
        off = i - first
        if off >= 0 and off + len(pattern) <= len(data):
            if all(b is None or data[off + j] == b
                   for j, b in enumerate(pattern)):
                hits.append(off)
        start = i + 1


class PE:
    def __init__(self, path):
        with open(path, "rb") as f:
            self.data = f.read()
        d = self.data
        if d[:2] != b"MZ":
            raise ValueError("not a PE file")
        e_lfanew = struct.unpack_from("<I", d, 0x3C)[0]
        if d[e_lfanew:e_lfanew + 4] != b"PE\0\0":
            raise ValueError("missing PE signature")
        coff = e_lfanew + 4
        num_sections = struct.unpack_from("<H", d, coff + 2)[0]
        opt_size = struct.unpack_from("<H", d, coff + 16)[0]
        opt = coff + 20
        magic = struct.unpack_from("<H", d, opt)[0]
        if magic != 0x20B:
            raise ValueError("not a PE32+ image (Sky.exe is x86-64)")
        self.image_base = struct.unpack_from("<Q", d, opt + 24)[0]
        self.sections = []
        sec = opt + opt_size
        for i in range(num_sections):
            name = d[sec:sec + 8].rstrip(b"\0").decode("ascii", "replace")
            vsize, vaddr, rawsize, rawptr = struct.unpack_from(
                "<IIII", d, sec + 8)
            chars = struct.unpack_from("<I", d, sec + 36)[0]
            self.sections.append({
                "name": name,
                "vaddr": vaddr,
                "vsize": vsize,
                "rawptr": rawptr,
                "rawsize": rawsize,
                "executable": bool(chars & 0x20000000),
            })
            sec += 40

    def read_rva(self, rva, size):
        for s in self.sections:
            span = max(s["vsize"], s["rawsize"])
            if s["vaddr"] <= rva and rva + size <= s["vaddr"] + span:
                off = s["rawptr"] + (rva - s["vaddr"])
                return self.data[off:off + size]
        raise ValueError("RVA 0x%X is not mapped" % rva)

    def executable_sections(self):
        return [s for s in self.sections if s["executable"]]


def check_branch(code, func_rva):
    """Mirror OzPatchLimiterBranch() from src/hooks.c."""
    target_load = load_dword_rsi(OFF_TARGET_FPS)
    display_load = load_dword_rsi(OFF_DISPLAY_HZ)
    candidates = []

    for i in range(PATCH_SCAN_LEN):
        if code[i] != 0x77:  # JA rel8
            continue
        rel = code[i + 1] - 256 if code[i + 1] >= 128 else code[i + 1]
        target = i + 2 + rel
        if not (i + 2 < target < PATCH_TARGET_MAX):
            continue
        # Fall-through path must load the display refresh rate.
        if code[i + 2:i + 8] != display_load:
            continue
        # Jump target must convert the requested rate to double (VCVTSI2SD).
        if code[target] != 0xC5 or code[target + 2] != 0x2A:
            continue
        # The branch must follow the load of the requested rate.
        if target_load not in code[max(0, i - 16):i]:
            continue
        candidates.append((i, target))

    return candidates


def main(argv):
    if len(argv) != 2:
        print("usage: verify_sky.py <path-to-Sky.exe>")
        return 2

    pe = PE(argv[1])
    sig = parse_signature(SIGNATURE)

    hits = []
    for s in pe.executable_sections():
        span = max(s["vsize"], s["rawsize"])
        body = pe.data[s["rawptr"]:s["rawptr"] + span]
        for off in find_pattern(body, sig):
            hits.append(s["vaddr"] + off)

    print("Sky.exe : %s" % argv[1])
    print("ImageBase: 0x%X" % pe.image_base)
    print("Signature hits: %d" % len(hits))
    for rva in hits:
        print("  RVA 0x%X  (VA 0x%X)" % (rva, pe.image_base + rva))

    if len(hits) != 1:
        print("FAIL: expected exactly one frame-limiter match.")
        return 1

    func_rva = hits[0]
    code = pe.read_rva(func_rva, PATCH_TARGET_MAX + 16)
    branches = check_branch(code, func_rva)

    print("Target FPS field : +0x%X" % OFF_TARGET_FPS)
    print("Display Hz field : +0x%X" % OFF_DISPLAY_HZ)
    print("Branch candidates: %d" % len(branches))
    for i, target in branches:
        print("  JA at +0x%X -> +0x%X (patch to JMP)" % (i, target))

    if len(branches) != 1:
        print("FAIL: expected exactly one patchable branch.")
        return 1

    print("OK: this Sky build is supported by the current mod source.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
