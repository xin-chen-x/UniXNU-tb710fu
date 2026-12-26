#!/usr/bin/env python3
"""Host-side checks for the userland Pogo pixel-scroll engine."""
import json
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ENGINE_DIR = ROOT / "tools/tb710fu-pogo-scroll"
WIRE_DIR = ROOT / "package/Tb710fuInput"
OUT = ROOT / "build/tb710fu-pogo-scroll-host"
TESTS = ENGINE_DIR / "PogoScrollEngineTests.c"
SOURCES = [ENGINE_DIR / "PogoScrollEngine.c", TESTS]
HEADERS = [ENGINE_DIR / "PogoScrollEngine.h", ENGINE_DIR / "PogoScrollCG.h",
           WIRE_DIR / "Tb710fuPogoWire.h"]
CFLAGS = ["-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
          "-Wno-unused-parameter", "-Wshadow", "-Wvla", "-fno-strict-aliasing"]


def compiler():
    for candidate in (["cc"], ["gcc"], ["clang"]):
        if shutil.which(candidate[0]):
            return candidate
    raise SystemExit("no C compiler found (cc/gcc/clang)")


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    cc = compiler()
    binary = OUT / "tb710fu-pogo-scroll-host-tests"
    command = [*cc, *CFLAGS, "-I", str(WIRE_DIR), "-I", str(ENGINE_DIR),
               *map(str, SOURCES), "-lm", "-o", str(binary)]
    built = subprocess.run(command, text=True, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT)
    (OUT / "compile.log").write_text(built.stdout)
    if built.returncode:
        raise SystemExit(built.stdout[-6000:])
    tested = subprocess.run([str(binary)], text=True, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT)
    (OUT / "tests.log").write_text(tested.stdout)
    print(tested.stdout, end="")
    if tested.returncode:
        raise SystemExit(f"engine host tests failed ({tested.returncode})")
    report = {
        "compiler": built.args[0],
        "command": command,
        "sources": {str(p.relative_to(ROOT)): p.stat().st_size for p in HEADERS},
        "result": "PASS",
    }
    (OUT / "host-report.json").write_text(json.dumps(report, indent=2) + "\n")
    binary.unlink(missing_ok=True)
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
