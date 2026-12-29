"""Build test doubles from RC.6 public headers and prepare two fresh instances."""
from pathlib import Path
from zipfile import ZipFile
from hashlib import sha256
import re
import runpy
import sys

ROOT = Path.cwd()
SRC = Path(__file__).resolve().parents[4]
HEADERS = SRC / "upstream/modorganizer_super/uibase/src"
TESTS = SRC / "revamped/tests/stability"

def stub(header, class_name, base, fields, methods):
    code = (HEADERS / header).read_text(encoding="utf-8-sig")
    code = re.sub(r"/\*.*?\*/|//[^\n]*", "", code, flags=re.S)
    code = re.sub(r"virtual\s+~\w+\(\)\s*\{\s*\}", "", code)
    signatures = re.findall(r"virtual\s+([^;{}]+?)\s*=\s*0\s*;", code)
    seen = set()
    lines = [f"struct {class_name} final : {base} {{", fields]
    for signature in signatures:
        sig = " ".join(signature.split())
        name = re.search(r"(\w+)\(", sig)[1]
        seen.add(name)
        body = methods.get(name, f'throw std::runtime_error("Unexpected {base}::{name}");')
        lines.append(f"  {sig} override {{ {body} }}")
    assert set(methods) <= seen, (base, set(methods) - seen)
    print(base, len(signatures), "overrides")
    return "\n".join(lines + ["};", ""])

def doubles():
    organizer = stub("imoinfo.h", "Organizer", "IOrganizer",
        "  QString root;\n  bool prefer = true;\n  mutable int lookups = 0;", {
        "basePath": 'return root;',
        "modsPath": 'return root + "/mods";',
        "downloadsPath": 'return root + "/downloads";',
        "profilePath": 'return root + "/profiles/Default";',
        "profileName": 'return "Default";',
        "overwritePath": 'return root + "/overwrite";',
        "pluginSetting": 'return key == "prefer" && prefer;',
        "persistent": 'if (key != "ignored_missing_files") throw std::runtime_error("unknown setting"); ++lookups; return def;'
    })
    mod = stub("imodinterface.h", "Mod", "IModInterface", "  QString site;", {
        "url": "return site;", "setUrl": "site = url;"
    })
    with (ROOT / "doubles.h").open("x", encoding="utf-8") as file:
        file.write(organizer + mod)

def snapshots(suite):
    return {f.relative_to(suite).as_posix(): sha256(f.read_bytes()).hexdigest()
            for f in sorted(suite.rglob("*")) if f.is_file()}

def animated_previews(directory, config):
    # A looping 1x1 GIF with alternating black and white frames.
    gif = bytes.fromhex(
        "47494638396101000100800000000000ffffff21ff0b4e45545343415045322e300301000000"
        "21f904000a0000002c0000000001000100000202440100"
        "21f904000a0000002c00000000010001000002024c01003b"
    )
    for name, ext in (("AnimatedLower", "gif"), ("AnimatedUpper", "GIF")):
        path = "images/preview." + ext
        with ZipFile(directory / (name + ".zip"), "x") as archive:
            archive.writestr(path, gif)
            archive.writestr("fomod/ModuleConfig.xml",
                             config.format(name=name, preview=f'<image path="{path}"/>'))
            for item in ("base", "choice", "other"):
                archive.writestr(item + ".txt", item)

def hidden_first_step(directory):
    # SelectAll starts checked even on a hidden step. The regular navigation
    # verifier rejects any hidden.txt that leaked into the installed files.
    hidden = (
        '<installStep name="Hidden"><visible operator="And">'
        '<flagDependency flag="neverSet" value="yes"/></visible>'
        '<optionalFileGroups><group name="Hidden" type="SelectAll"><plugins>'
        '<plugin name="Hidden"><files><file source="Blue.txt" destination="data/hidden.txt"/>'
        '</files><typeDescriptor><type name="Required"/></typeDescriptor></plugin>'
        '</plugins></group></optionalFileGroups></installStep>'
    )
    start = b'<installSteps order="Explicit">'
    with ZipFile(directory / "Wizard.zip") as original, ZipFile(directory / "History.zip", "x") as out:
        for entry in original.namelist():
            data = original.read(entry)
            if entry.endswith("fomod/ModuleConfig.xml"):
                assert data.count(start) == 1
                data = data.replace(start, start + hidden.encode())
            out.writestr(entry, data)

def main(action, run):
    if not re.fullmatch("run[0-9]+", run):
        raise ValueError("use a fresh directory name of the form run123")
    base = ROOT / run
    if not __debug__:
        raise RuntimeError("Run without -O so validation checks remain enabled")
    if action == "make":
        base.mkdir()
        doubles()
    elif action not in ("check", "mid"):
        raise ValueError(action)
    for suite, script in [("smoke", "fomod_smoke"), ("navigation", "fomod_navigation")]:
        test = runpy.run_path(str(TESTS / (script + ".py")))
        instance = base / suite
        if action == "make":
            for folder in ["mods", "profiles/Default", "overwrite"]:
                (instance / folder).mkdir(parents=True)
            test["make"](instance / "downloads")
            if suite == "smoke":
                animated_previews(instance / "downloads", test["CONFIG"])
            else:
                hidden_first_step(instance / "downloads")
            for archive in (instance / "downloads").glob("*.zip"):
                with ZipFile(archive) as z:
                    assert z.testzip() is None
                    z.extractall(instance / "source" / archive.stem)
            (base / (suite + ".initial")).write_text(repr(snapshots(instance)))
        elif action == "mid" and suite == "navigation":
            assert (base / (suite + ".initial")).read_text() == repr(snapshots(instance))
            print("navigation untouched")
        else:
            test["check"](instance / "mods" if suite == "smoke" else instance)
            if suite == "navigation":
                test["check"](instance, finish="History Finish")
            if suite == "smoke":
                if action == "mid":
                    with (base / "smoke.mid").open("x") as f:
                        f.write(repr(snapshots(instance)))
                else:
                    assert (base / "smoke.mid").read_text() == repr(snapshots(instance))
                    print("smoke untouched after navigation")
if __name__ == "__main__":
    main(*sys.argv[1:])
