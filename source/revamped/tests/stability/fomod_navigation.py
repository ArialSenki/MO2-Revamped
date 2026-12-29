"""Exercise cancellation and backtracking in a disposable Skyrim SE profile.

Run make DIR and install DIR/Wizard.zip as "Navigation Cancel". Choose Blue,
Next, Gold, Cancel. Reopen the ZIP as "Navigation Finish". Choose Blue, Next,
Gold, Back, Red, Next, Silver, Install. Close MO2 and run check INSTANCE with
the portable instance directory. Use a fresh Default profile.
"""

import argparse
from pathlib import Path
from zipfile import ZipFile


def page(number, choices):
    plugins = "".join(
        f'<plugin name="{color}"><description>Choose {color}</description>'
        f'<files><file source="{color}.txt" destination="data/{color}.txt"/></files>'
        f'<conditionFlags><flag name="color{number}">{color}</flag></conditionFlags>'
        '<typeDescriptor><type name="Optional"/></typeDescriptor></plugin>'
        for color in choices
    )
    return (
        f'<installStep name="Page {number}"><optionalFileGroups order="Explicit">'
        f'<group name="Group {number}" type="SelectExactlyOne">'
        f'<plugins order="Explicit">{plugins}</plugins>'
        '</group></optionalFileGroups></installStep>'
    )


def make(directory):
    first = ("Blue", "Red")
    second = ("Gold", "Silver")
    patterns = "".join(
        '<pattern><dependencies operator="And">'
        f'<flagDependency flag="color1" value="{color}"/>'
        '<flagDependency flag="color2" value="Silver"/></dependencies>'
        f'<files><file source="{color}.txt" destination="data/bonus{color}.txt"/>'
        '</files></pattern>'
        for color in first
    )
    config = (
        '<config><moduleName>Wizard</moduleName><installSteps order="Explicit">'
        f'{page(1, first)}{page(2, second)}</installSteps>'
        f'<conditionalFileInstalls><patterns>{patterns}</patterns>'
        '</conditionalFileInstalls></config>'
    )
    directory.mkdir(parents=True, exist_ok=True)
    prefix = "Carpeta raíz/Edición especial/"
    with ZipFile(directory / "Wizard.zip", "x") as archive:
        archive.writestr(prefix + "fomod/ModuleConfig.xml", config)
        for color in first + second:
            archive.writestr(prefix + color + ".txt", color)


def check(instance, cancel="Navigation Cancel", finish="Navigation Finish"):
    mods = instance / "mods"
    if (mods / cancel).exists():
        raise AssertionError("Cancelled mod left on disk")
    folder = mods / finish
    files = {f.relative_to(folder).as_posix() for f in folder.rglob("*") if f.is_file()}
    expected = {"data/Red.txt": "Red", "data/Silver.txt": "Silver", "data/bonusRed.txt": "Red"}
    if files != set(expected) | {"meta.ini"}:
        raise AssertionError(files)
    for name, value in expected.items():
        if (folder / name).read_text() != value:
            raise AssertionError(name)
    profile = instance / "profiles/Default/modlist.txt"
    entries = profile.read_text(encoding="utf-8-sig").splitlines()
    # Match Profile::refreshModStatus, including legacy names without a marker.
    targets = (cancel.casefold(), finish.casefold())
    matches = []
    for line in entries:
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        name = line[1:].strip() if line[0] in "+-*" else line
        if name.casefold() in targets:
            matches.append(name.casefold())
    if matches != [finish.casefold()]:
        raise AssertionError("Unexpected mod list after cancellation and install")
    print("FOMOD navigation OK")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("make", "check"))
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    (make if args.action == "make" else check)(args.directory)
