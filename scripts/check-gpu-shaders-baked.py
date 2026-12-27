#!/usr/bin/env python3
"""Checks that the GPU compositor's baked shaders (src/render/shaders/GpuShaders.inc) are what its sources bake to: a shader
changed and not baked again draws, everywhere, as it did before the change.

  scripts/check-gpu-shaders-baked.py /path/to/Qt/6.8.3/gcc_64/bin/qsb

What is in each baked shader is compared, not how it was packed, which differs with the system's zlib; another version of
Qt's qsb may write the same shader in other words.
"""
import os
import re
import subprocess
import sys
import tempfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
BAKED = os.path.join(HERE, "..", "src", "render", "shaders", "GpuShaders.inc")


def shaders(path):
    with open(path, encoding="ascii") as f:
        text = f.read()
    # (each a length, then zlib)
    return {
        m[1]: zlib.decompress(bytes(int(b, 16) for b in re.findall(r"0x([0-9a-f]{2})", m[2]))[4:])
        for m in re.finditer(r"unsigned char k(\w+)Qsb\[\] = \{(.*?)\};", text, re.S)
    }


def main():
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    with tempfile.TemporaryDirectory() as folder:
        now = os.path.join(folder, "GpuShaders.inc")
        subprocess.run([os.path.join(HERE, "bake-gpu-shaders.sh"), sys.argv[1], now], check=True, stdout=subprocess.DEVNULL)
        want = shaders(now)
    have = shaders(BAKED)
    wrong = sorted(name for name in want.keys() | have.keys() if want.get(name) != have.get(name))
    if wrong or not want:
        raise SystemExit("not baked from the sources as they are (run scripts/bake-gpu-shaders.sh): " + (", ".join(wrong) or "none at all"))
    print(f"{len(want)} shaders, baked from the sources as they are")


if __name__ == "__main__":
    main()
