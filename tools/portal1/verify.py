"""Checks L4D2VR/portal1/offsets_portal1.h against a Portal installation, e.g. after a game update.

    pip install pefile capstone
    python tools/portal1/verify.py "C:\\Program Files (x86)\\Steam\\steamapps\\common\\Portal"

Each signature must match exactly once, and the function there must still remove the same number of bytes from
the stack on return, because the hook's arguments depend on it.
"""
import re
import sys
from pathlib import Path

import capstone
import pefile

TABLE = Path(__file__).resolve().parents[2] / "L4D2VR" / "portal1" / "offsets_portal1.h"
ENTRY = re.compile(r'Offset\s+(\w+)\s*=\s*\{\s*"([\w.]+)",\s*0x[0-9A-Fa-f]+,\s*"([^"]+)"\s*\};\s*//\s*pops\s+(\d+)')


def find(folder, name):
    for candidate in (folder / "portal" / "bin" / name, folder / "bin" / name, folder / name):
        if candidate.is_file():
            return candidate
    sys.exit(f"{name} not found under {folder}")


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    folder = Path(sys.argv[1])
    entries = ENTRY.findall(TABLE.read_text(encoding="utf-8"))
    if not entries:
        sys.exit(f"No entries read from {TABLE}")

    disasm = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
    code = {}
    failed = 0
    for name, module, signature, pops in entries:
        if module not in code:
            pe = pefile.PE(str(find(folder, module)), fast_load=True)
            text = next(s for s in pe.sections if s.Name.startswith(b".text"))
            code[module] = text.get_data()
        data = code[module]
        pattern = b"".join(b"." if t == "?" else re.escape(bytes([int(t, 16)])) for t in signature.split())
        hits = [m.start() for m in re.finditer(b"(?=" + pattern + b")", data, re.S)]
        if len(hits) != 1:
            result = f"FAIL: {len(hits)} matches"
        else:
            found = None
            for ins in disasm.disasm(data[hits[0]:hits[0] + 0x3000], 0):
                if ins.mnemonic == "ret":
                    found = int(ins.op_str, 0) if ins.op_str else 0
                    break
            result = "ok" if found == int(pops) else f"FAIL: pops {found}, expected {pops}"
        failed += result != "ok"
        print(f"{name:20} {module:11} {result}")
    print(f"{len(entries) - failed} of {len(entries)} ok")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
