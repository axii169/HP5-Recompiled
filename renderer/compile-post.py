"""Regenerate the embedded HP5 post shaders with the Windows SDK fxc tool."""
import argparse
from pathlib import Path
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--fxc", default="fxc.exe", help="Path to the x64 SDK compiler")
    args = parser.parse_args()
    folder = Path(__file__).resolve().parent
    source = folder / "hp5_post.hlsl"
    arrays = []
    with tempfile.TemporaryDirectory(dir=folder) as scratch:
        for entry in ("autofocus", "composite"):
            target = Path(scratch) / (entry + ".cso")
            subprocess.run([args.fxc, "/nologo", "/O3", "/WX", "/T", "cs_5_1",
                            "/E", entry, "/Fo", target, source], check=True)
            data = target.read_bytes()
            arrays.append(f"static constexpr unsigned char hp5{entry}[]={{")
            arrays.extend(",".join(map(str, data[i:i+32])) + ","
                          for i in range(0, len(data), 32))
            arrays.append("};")
    (folder / "hp5_post.inc").write_bytes(("\n".join(arrays) + "\n").encode("ascii"))


if __name__ == "__main__":
    main()
