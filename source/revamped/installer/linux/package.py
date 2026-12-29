"""Build the standalone Linux installer from extract_windows.py's verified resources."""
import argparse
import hashlib
import json
from pathlib import Path
import tempfile
import zipfile

import install
from extract_inter import FACES

VERSION = install.VERSION
PAYLOAD_SHA256 = "b6cab4e6da23a16da15f2502a326a82dd9f836717314e436767e4ed52f2a2ccc"
MANIFEST_SHA256 = "2a1ba4a08717909fe92bdaa95c1eb0e3ca8a67db24f30d18d13eb05580ce053b"
SCRIPTS = ("install.py", "assistant_ui.py", "steam.py", "launcher.py")


def encode(value):
    return json.dumps(value, sort_keys=True, separators=(",", ":")).encode()


def member(name):
    # Ignore build-host time, file permissions and umask.
    info = zipfile.ZipInfo(name, (2000, 1, 1, 0, 0, 0))
    info.compress_type = zipfile.ZIP_DEFLATED
    info.external_attr = 0o100644 << 16
    return info


def legacy_manifests(installers):
    result = []
    for installer in installers:
        with zipfile.ZipFile(installer) as previous:
            older = (json.loads(previous.read("update.json")).get("legacy", [])
                     if "update.json" in previous.namelist() else [])
            for item in [json.loads(previous.read("manifest.json")), *older]:
                install.expanded_manifest(item["Files"])
                if item not in result:
                    result.append(item)
    return result


def overrides(folder):
    files = {}
    if not folder.is_dir() or folder.is_symlink():
        raise ValueError("Expected a Linux overrides directory")
    for path in folder.rglob("*"):
        name = path.relative_to(folder).as_posix()
        if path.is_symlink() or "\\" in name or not (path.is_dir() or path.is_file()):
            raise ValueError(f"Invalid Linux override: {name}")
        if path.is_file():
            files[name] = path
    required = {"ModOrganizer.exe", "nxmhandler.exe", "linux-version.txt", "fonts/inter/LICENSE.txt"}
    required.update(f"fonts/inter/Inter-{face}.ttf" for face in FACES)
    if required - files.keys():
        raise ValueError(f"Missing Linux overrides: {sorted(required - files.keys())}")
    if files["linux-version.txt"].read_text(encoding="ascii").strip() != VERSION:
        raise ValueError(f"Expected Linux {VERSION}")
    return files


def copy_checked(source, name, digest, length, target=None):
    # Stream even the largest Qt DLL. Verify the Windows files that are
    # superseded by local builds too, without adding them to the new archive.
    checksum = hashlib.sha256()
    size = 0
    for block in iter(lambda: source.read(1024 ** 2), b""):
        size += len(block)
        checksum.update(block)
        if target is not None:
            target.write(block)
    if checksum.hexdigest() != digest or size != length:
        raise ValueError(f"Payload mismatch: {name}")


def add_payload(bundle, manifest, overlay):
    raw = manifest.read_bytes()
    base = json.loads(raw)
    payload = manifest.with_name("Mo2RevampedSetup.payload.zip")
    if (base["Version"] != "2.0.0" or hashlib.sha256(raw).hexdigest() != MANIFEST_SHA256
            or install.sha(payload) != PAYLOAD_SHA256):
        raise ValueError("Expected the original Windows 2.0.0 manifest and ZIP")
    original = install.manifest(base["Files"])
    sizes = {f["Path"].replace("\\", "/"): f["Length"] for f in base["Files"]}
    files = original | {name: install.sha(path) for name, path in overlay.items()}
    expanded = install.with_runtime_copies(files)
    sources = {digest: name for name, digest in files.items()}
    entries = []
    with zipfile.ZipFile(payload) as windows:
        if sorted(windows.namelist()) != sorted(original) or sum(sizes.values()) != base["TotalBytes"]:
            raise ValueError("Windows ZIP and manifest disagree")
        for name in sorted(original.keys() & overlay.keys()):
            with windows.open(name) as src:
                copy_checked(src, name, original[name], sizes[name])
        for name, digest in sorted(expanded.items()):
            # A Wine runtime copy shares its source's exact content.
            src_name = name if name in files else sources[digest]
            path = overlay.get(src_name)
            size = path.stat().st_size if path else sizes[src_name]
            with (path.open("rb") if path else windows.open(src_name)) as src:
                with bundle.open(member("payload/" + name), "w") as dst:
                    copy_checked(src, name, digest, size, dst)
            entries.append(dict(Path=name, Length=size, Sha256=digest))
    return dict(Version=VERSION, TotalBytes=sum(f["Length"] for f in entries), Files=entries)


def build(manifest, icon, output, stub, folder, previous=()):
    header = stub.read_bytes()
    if not header.startswith(b"\x7fELF\x02\x01") or header[18:20] != b"\x3e\x00":
        raise ValueError("Expected a Linux x86-64 ELF stub")
    overlay = overrides(folder)
    legacy = legacy_manifests(previous)
    # A failed build never replaces the previous working installer.
    with tempfile.TemporaryDirectory(dir=output.parent) as temp:
        staged = Path(temp) / "installer"
        with staged.open("wb") as file:
            file.write(header)
            with zipfile.ZipFile(file, "w") as bundle:
                for script in SCRIPTS:
                    name = "__main__.py" if script == "install.py" else script
                    bundle.writestr(member(name), Path(__file__).with_name(script).read_bytes())
                bundle.writestr(member("icon.png"), icon.read_bytes())
                bundle.writestr(member("update.json"), encode(dict(legacy=legacy)))
                final = add_payload(bundle, manifest, overlay)
                bundle.writestr(member("manifest.json"), encode(final))
        staged.chmod(0o755)
        staged.replace(output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("manifest", "icon", "output", "stub", "overrides"):
        parser.add_argument(arg, type=Path)
    parser.add_argument("prior_installer", type=Path, nargs="*")
    args = parser.parse_args()
    build(args.manifest, args.icon, args.output, args.stub, args.overrides, args.prior_installer)
