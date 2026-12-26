#!/usr/bin/env python3
"""Turns the addresses in a PlayStation report into functions and lines.

    python tools/psx_where.py report.txt [andesite.elf]     (or the report on standard input: -)

A report comes from the game's QR codes (platform_psx/src/report.cpp); paste them one after the other.
The .elf must be of the same build: the report's first line says which commit that was.
"""
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def compiler_tool(build):
    for line in open(os.path.join(build, "CMakeCache.txt"), encoding="utf-8"):
        if line.startswith("CMAKE_ADDR2LINE:"):
            return line.split("=", 1)[1].strip()
    sys.exit("no CMAKE_ADDR2LINE in the build's CMakeCache.txt")


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    text = sys.stdin.read() if sys.argv[1] == "-" else open(sys.argv[1], encoding="utf-8", errors="replace").read()
    elf = sys.argv[2] if len(sys.argv) > 2 else os.path.join(HERE, "..", "build-psx", "andesite.elf")
    text = re.sub(r"\n?Andesite \d+/\d+\r?\n", "", "\n" + text)  # the codes' own first lines
    places = []
    for name, pattern in (("stopped at", r"^at ([0-9a-f]+)"), ("called from", r"\bra ([0-9a-f]+)"), ("called from", r"^from ([0-9a-f]+)")):
        places += [(name, a) for a in re.findall(pattern, text, re.M)]
    for calls in re.findall(r"^calls ([0-9a-f ]+)$", text, re.M):
        places += [("on the stack", a) for a in calls.split()]
    if not places:
        sys.exit("no addresses in this report")
    tool = compiler_tool(os.path.dirname(os.path.abspath(elf)))
    for what, address in places:
        # A return address is two instructions after the call.
        at = 0x80000000 + int(address, 16) - (0 if what == "stopped at" else 8)
        out = subprocess.run([tool, "-Cfpe", elf, hex(at)], capture_output=True, text=True).stdout.strip()
        print("%-13s %s  %s" % (what, address, out))


if __name__ == "__main__":
    main()
