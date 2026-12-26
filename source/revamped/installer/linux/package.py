"""Build the standalone Linux installer with python3 package.py SETUP MANIFEST ICON OUTPUT [ELF [PRIOR_INSTALLER ...]]."""
from pathlib import Path
import hashlib
import json
import mmap
import sys
import zipfile

src, manifest, icon, out = map(Path, sys.argv[1:5])
digest = hashlib.sha256()
with src.open("rb") as f:
    for block in iter(lambda: f.read(1024**2), b""):
        digest.update(block)
# C# embeds this resource verbatim. Locate it at build time so an update
# can read files without re-running setup against a populated prefix.
payload = manifest.with_name("Mo2RevampedSetup.payload.zip")
with src.open("rb") as setup, payload.open("rb") as raw, mmap.mmap(
        setup.fileno(), 0, access=mmap.ACCESS_READ) as data:
    offset = data.find(raw.read(4096))
    if offset < 0:
        raise ValueError("Missing embedded Linux payload")
    raw.seek(0)
    pos = offset
    for block in iter(lambda: raw.read(1024**2), b""):
        if data[pos:pos+len(block)] != block:
            raise ValueError("Payload differs from setup")
        pos += len(block)
legacy = []
for installer in sys.argv[6:]:
    with zipfile.ZipFile(installer) as previous:
        legacy.append(json.loads(previous.read("manifest.json")))
with out.open("wb") as file:
    if len(sys.argv) >= 6:
        stub = Path(sys.argv[5]).read_bytes()
        if not stub.startswith(b"\x7fELF"):
            raise ValueError("Invalid ELF")
        file.write(stub)
    else:
        file.write(b"#!/usr/bin/python3 -I\n")
    with zipfile.ZipFile(file, "w") as archive:
        archive.write(Path(__file__).with_name("install.py"), "__main__.py")
        archive.write(src, "setup.exe")
        archive.writestr("update.json", json.dumps(dict(offset=offset, size=pos-offset,
                          legacy=legacy)), compress_type=zipfile.ZIP_DEFLATED)
        archive.write(manifest, "manifest.json", compress_type=zipfile.ZIP_DEFLATED)
        archive.write(icon, "icon.png")
        archive.writestr("setup.sha256", digest.hexdigest())
out.chmod(0o755)
