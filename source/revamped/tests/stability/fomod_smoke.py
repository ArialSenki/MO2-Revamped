"""FOMOD smoke test for a disposable Skyrim SE instance.

Run this script with 'make DIR', then install both ZIPs from DIR in one
session. Leave the first option selected. Check that the nested archive
shows the preview. Run 'check MODS' with the instance's mods directory.
"""
import argparse
import base64
import re
from pathlib import Path
from zipfile import ZipFile

CASES = {"FomodRoot": "", "FomodNested": "Outer Folder/Sub/"}
PREVIEW = base64.b64decode(
    "iVBORw0KGgoAAAANSUhEUgAAAEkAAAAjCAIAAABXfrC3AAAAUUlEQVR4nN3OAQ0AMAjAsH3KkX4VhGRV0McMUdIlXdIlXdIlXdIlXdIlXdIlXdIlXdIlXdIlXdIlXdIlXdIlXdIlXdIlXdIlXdIlXdLldWDRB05OAUbe4WgZAAAAAElFTkSuQmCC"
)
CONFIG = """<config>
  <moduleName>{name}</moduleName>
  <requiredInstallFiles>
    <file source="base.txt" destination="data/base.txt"/>
  </requiredInstallFiles>
  <installSteps order="Explicit"><installStep name="Test">
    <optionalFileGroups order="Explicit"><group name="Group" type="SelectExactlyOne">
      <plugins order="Explicit">
        <plugin name="Green">
          <description>First option</description>{preview}
          <files><file source="choice.txt" destination="data/selected.txt"/></files>
          <typeDescriptor><type name="Recommended"/></typeDescriptor>
        </plugin>
        <plugin name="Other">
          <description>Unused</description>
          <files><file source="other.txt" destination="data/unwanted.txt"/></files>
          <typeDescriptor><type name="Optional"/></typeDescriptor>
        </plugin>
      </plugins>
    </group></optionalFileGroups>
  </installStep></installSteps>
</config>"""


def make(directory):
    directory.mkdir(parents=True, exist_ok=True)
    for name, prefix in CASES.items():
        with ZipFile(directory / (name + ".zip"), "x") as archive:
            preview = ""
            if prefix:
                archive.writestr(prefix + "fomod/info.xml",
                                 f"<fomod><Name>{name}</Name><Version>3.7.11</Version></fomod>")
                archive.writestr(prefix + "images/preview.png", PREVIEW)
                preview = r'<image path="images\preview.png"/>'
            archive.writestr(prefix + "fomod/ModuleConfig.xml",
                             CONFIG.format(name=name, preview=preview))
            for item in ("base", "choice", "other"):
                archive.writestr(prefix + item + ".txt", name + item)


def check(mods):
    for name, prefix in CASES.items():
        folder = mods / name
        actual = {f.relative_to(folder).as_posix() for f in folder.rglob("*") if f.is_file()}
        if actual != {"meta.ini", "data/base.txt", "data/selected.txt"}:
            raise AssertionError((name, actual))
        for filename, item in (("base", "base"), ("selected", "choice")):
            if (folder / "data" / (filename + ".txt")).read_text() != name + item:
                raise AssertionError((name, filename))
        meta = (folder / "meta.ini").read_text(encoding="utf-8-sig")
        if prefix and not re.search(r"^version=3\.7\.11(?:\.0)?$", meta, re.M):
            raise AssertionError("Missing version from nested info.xml")
        print(name, "OK")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("make", "check"))
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    (make if args.action == "make" else check)(args.directory)
