"""Extract the pinned Windows 2.0.0 release for package.py without running setup.

Download MO2-Revamped-Setup-2.0.0.exe and SHA256SUMS.txt from
https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.0
Check sha256sum -c SHA256SUMS.txt, then run
python3 extract_windows.py MO2-Revamped-Setup-2.0.0.exe resources
Use source/revamped/branding/MO2-Revamped-icon.png as the icon for package.py.
"""
import argparse
import hashlib
import json
import mmap
from pathlib import Path
import tempfile
import zipfile


# Byte ranges are valid ONLY for this exact asset. The .NET compiler embeds
# these resources verbatim. Pinning the asset also excludes the Elden Ring
# delta and nested Qt runtime archives without a PE parser or Wine.
SETUP_SHA256 = "8b2db6a49861574f7d3c149e5af59224857bbdab99cd49dbebe53c0a7722febb"
PAYLOAD = "Mo2RevampedSetup.payload.zip"
MANIFEST = "Mo2RevampedSetup.payload-manifest.json"
RESOURCES = {PAYLOAD: (139652, 224148796), MANIFEST: (224288452, 340853)}


def extract(setup, output):
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output) as temp:
        stage = Path(temp)
        with setup.open("rb") as src, mmap.mmap(src.fileno(), 0, access=mmap.ACCESS_READ) as data:
            if hashlib.sha256(data).hexdigest() != SETUP_SHA256:
                raise ValueError("Expected the official Windows 2.0.0 setup. Check SHA256SUMS.txt.")
            for name, (offset, size) in RESOURCES.items():
                with memoryview(data)[offset:offset + size] as resource:
                    (stage / name).write_bytes(resource)

        manifest = json.loads((stage / MANIFEST).read_bytes())
        files = manifest["Files"]
        with zipfile.ZipFile(stage / PAYLOAD) as archive:
            if manifest["Version"] != "2.0.0" or len(archive.infolist()) != len(files):
                raise ValueError("Unexpected Windows payload")
            for entry in files:
                name = entry["Path"].replace("\\", "/")
                digest = hashlib.sha256()
                with archive.open(name) as stream:
                    for chunk in iter(lambda: stream.read(1024 ** 2), b""):
                        digest.update(chunk)
                if (archive.getinfo(name).file_size != entry["Length"] or
                        digest.hexdigest() != entry["Sha256"].lower()):
                    raise ValueError(f"Payload mismatch: {name}")
        for name in RESOURCES:
            (stage / name).replace(output / name)
        print(f"Verified Windows 2.0.0, {len(files)} files in {output / PAYLOAD}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("setup", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    extract(args.setup, args.output)
