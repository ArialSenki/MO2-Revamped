"""Reproduce the Linux bundle's original Inter text faces and SIL OFL.

Download https://github.com/rsms/inter/releases/download/v4.1/Inter-4.1.zip
and run python3 extract_inter.py Inter-4.1.zip DIST/fonts/inter.
"""
import argparse
import hashlib
from pathlib import Path
import zipfile


ARCHIVE_SHA256 = "9883fdd4a49d4fb66bd8177ba6625ef9a64aa45899767dde3d36aa425756b11e"
FACES = ("Regular", "Medium", "SemiBold", "Bold", "Italic")


def extract(archive, output):
    with archive.open("rb") as src:
        sha = hashlib.sha256()
        for block in iter(lambda: src.read(1024 * 1024), b""):
            sha.update(block)
        if sha.hexdigest() != ARCHIVE_SHA256:
            raise ValueError("Expected the original Inter-4.1.zip from rsms/inter v4.1")
        with zipfile.ZipFile(src) as z:
            files = {"LICENSE.txt": z.read("LICENSE.txt")}
            for face in FACES:
                name = f"Inter-{face}.ttf"
                files[name] = z.read("extras/ttf/" + name)
    output.mkdir(parents=True, exist_ok=True)
    for name, data in files.items():
        dest = output / name
        dest.write_bytes(data)
        print(hashlib.sha256(data).hexdigest(), name, sep="  ")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("output", type=Path)
    options = parser.parse_args()
    extract(options.archive, options.output)
