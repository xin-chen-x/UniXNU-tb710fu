#!/usr/bin/env python3
"""Enable diagnostic framebuffer logs on a checkout of limingerf/unixnu-tb710uefi.

This reverses only the diagnostic-silencing parts of community commit
b6523b4dc on the CI checkout (not in the source repository): uncomment
GraphicsConsoleDxe and drop the Null SerialPortLib override so Print()
reaches the screen again while bringing up the 16K stack.  DEBUG output
stays off (ErrorLevel 0) and only ASSERT is enabled so the exception dump
starts at the top of the screen with all X registers and does not scroll
away earlier Print() stage messages.
"""
import sys
from pathlib import Path


def main():
    root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(".work/uefi-src")
    dxe = root / "Platform/Lenovo/tb710fuPkg/Include/DXE.inc"
    text = dxe.read_text(encoding="utf-8")
    old = "  # INF MdeModulePkg/Universal/Console/GraphicsConsoleDxe/GraphicsConsoleDxe.inf"
    new = "  INF MdeModulePkg/Universal/Console/GraphicsConsoleDxe/GraphicsConsoleDxe.inf"
    assert text.count(old) == 1, "GraphicsConsoleDxe line not found"
    dxe.write_text(text.replace(old, new), encoding="utf-8", newline="\n")

    dsc = root / "Platform/Lenovo/tb710fuPkg/tb710fu.dsc"
    text = dsc.read_text(encoding="utf-8")
    replacements = [
        (
            "gEfiMdePkgTokenSpaceGuid.PcdDebugPrintErrorLevel|0x00000000",
            "gEfiMdePkgTokenSpaceGuid.PcdDebugPrintErrorLevel|0x00000000",
        ),
        (
            "gEfiMdePkgTokenSpaceGuid.PcdDebugPropertyMask|0x00",
            "gEfiMdePkgTokenSpaceGuid.PcdDebugPropertyMask|0x03",
        ),
        (
            "  SerialPortLib|MdePkg/Library/BaseSerialPortLibNull/BaseSerialPortLibNull.inf\n",
            "",
        ),
    ]
    for old, new in replacements:
        assert text.count(old) == 1, f"DSC pattern not found: {old}"
        text = text.replace(old, new)
    dsc.write_text(text, encoding="utf-8", newline="\n")
    print("diagnostic framebuffer logs enabled on", root)


if __name__ == "__main__":
    main()
