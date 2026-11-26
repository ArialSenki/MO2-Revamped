"""Window coverage walk-through: the checklist of MO2's windows and the report of
what a manual walk left untried.

    python gui_walk.py checklist [--source <repo>\\source] [--md <out.md>] [--json <out.json>]
    python gui_walk.py report --cobertura <walk.cobertura.xml> [--trace <ui-trace.jsonl> ...]
        [--auto <coverage.ps1 cobertura>] [--json checklist.json] [--md <out.md>] [--tsv <out.tsv>]

checklist reads source/modorganizer/src: every Qt Designer form (.ui: its buttons,
check boxes, actions, tabs, choices) and every C++ class's code (the texts given to
buttons, actions, menus, check boxes and tabs it creates, with their line), and
lists them per window class. The windows are the classes that derive from a
dialog, a main window, a settings tab, a mod info tab or a wizard page, plus the
classes that build menus (context menus of the lists).

report reads the Cobertura export of the instrumented MO2 (C:\\MO2 Revamped-Cov),
and per window says how much of its code ran, which of its functions never ran,
and which checklist items sit in code that never ran (an option never shown or a
button never pressed). With --trace (the Tester mode's ui-trace.jsonl) it adds the
windows that were opened and the controls used; with --auto (coverage.ps1's
Cobertura, the automated tests) it gives the automatic figure in its own column.

Only the standard library: it runs with any Python 3.10+.
"""

from __future__ import annotations

import argparse
import json
import re
import sys
import xml.etree.ElementTree as ET
from collections import defaultdict
from dataclasses import asdict, dataclass, field
from pathlib import Path

WINDOW_BASES = {
    "QDialog": "dialog",
    "QMainWindow": "main window",
    "MOBase::TutorableDialog": "dialog",
    "TutorableDialog": "dialog",
    "QWizard": "dialog",
    "FluentContentDialog": "dialog",
    "SettingsTab": "settings tab",
    "ModInfoDialogTab": "mod info tab",
    "GenericFilesTab": "mod info tab",
    "Page": "wizard page",
    "QMenu": "menu",
}

UI_KINDS = {
    "QPushButton": "button",
    "QToolButton": "button",
    "QCommandLinkButton": "button",
    "QCheckBox": "check box",
    "QRadioButton": "option",
    "QComboBox": "choice",
    "QGroupBox": "group",
    "QLineEdit": "field",
    "QSpinBox": "field",
    "QDoubleSpinBox": "field",
    "QSlider": "slider",
    "QTreeView": "list",
    "QTreeWidget": "list",
    "QListView": "list",
    "QListWidget": "list",
    "QTableView": "list",
    "QTableWidget": "list",
}

# what a tr("...") is given to: the last of these calls before it in the statement
CODE_KINDS = [
    (re.compile(r"\baddMenu\s*\(|\bQMenu\s*[\(\{]|\bQMenu\s+\w+\s*\("), "menu"),
    (re.compile(r"\baddAction\s*\(|\bQAction\s*[\(\{]|\bQAction\s+\w+\s*\("), "action"),
    (re.compile(r"\b(?:QPushButton|QToolButton|QCommandLinkButton|\w*Button)\s*[\(\{]|\baddButton\s*\("), "button"),
    (re.compile(r"\b(?:QCheckBox|\w*Toggle\w*|\w*Switch)\s*[\(\{]"), "check box"),
    (re.compile(r"\bQRadioButton\s*[\(\{]"), "option"),
    (re.compile(r"\b(?:addTab|insertTab|setTabText)\s*\("), "tab"),
    (re.compile(r"\b(?:addItem|insertItem)\s*\("), "choice"),
    (re.compile(r"\bQGroupBox\s*[\(\{]|\bsetTitle\s*\("), "group"),
]


def kind_before(before: str) -> str | None:
    """The kind of the call a text is an argument of, or None."""
    # only the current statement
    stmt = re.split(r"[;{}]", before)[-1]
    best, best_pos = None, -1
    for pattern, kind in CODE_KINDS:
        for m in pattern.finditer(stmt):
            if m.start() > best_pos:
                best, best_pos = kind, m.start()
    return best

FUNC_DEF = re.compile(
    r"^(?:[\w:<>,\*&~\s]+?\s+|)(?:[\*&]\s*)?((?:\w+::)*\w+)::(~?\w+)\s*\(")
CLASS_DECL = re.compile(
    r"^\s*class\s+(?:\w+\s+)?(\w+)\s*(?:final\s*)?:\s*public\s+((?:\w+::)?\w+)", re.M)
TR = re.compile(r'\btr\s*\(\s*"((?:[^"\\]|\\.)*)"')
SLOT_NAME = re.compile(r"^on_(\w+?)_(clicked|triggered|toggled|currentIndexChanged|"
                       r"activated|stateChanged|textChanged|valueChanged|"
                       r"customContextMenuRequested|doubleClicked|currentChanged|"
                       r"textEdited|editingFinished|itemChanged|returnPressed)$")


@dataclass
class Item:
    kind: str
    text: str
    name: str = ""
    file: str = ""
    line: int = 0
    # the function the item is made in (code items) or the slot that handles it
    function: str = ""


@dataclass
class Window:
    cls: str
    kind: str
    files: list[str] = field(default_factory=list)
    title: str = ""
    opened_from: list[str] = field(default_factory=list)
    items: list[Item] = field(default_factory=list)


def clean(text: str) -> str:
    text = text.replace("\\n", " ").replace('\\"', '"')
    if "\t" in text:
        text = text.split("\t", 1)[0]
    text = text.replace("&&", "\x01").replace("&", "").replace("\x01", "&")
    return " ".join(text.split())


def strip_comments(code: str) -> str:
    """Comments out, line numbers kept; strings left as they are."""
    out = []
    i, n = 0, len(code)
    while i < n:
        c = code[i]
        if c == '"':
            j = i + 1
            while j < n and code[j] != '"':
                j += 2 if code[j] == "\\" else 1
            out.append(code[i:j + 1])
            i = j + 1
        elif code.startswith("//", i):
            j = code.find("\n", i)
            i = n if j < 0 else j
        elif code.startswith("/*", i):
            j = code.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append("\n" * code.count("\n", i, j))
            i = j
        else:
            out.append(c)
            i += 1
    return "".join(out)


def read(path: Path) -> str:
    return path.read_text(encoding="utf-8", errors="replace")


def window_classes(src: Path) -> dict[str, Window]:
    windows: dict[str, Window] = {}
    for header in sorted(src.glob("*.h")):
        for m in CLASS_DECL.finditer(strip_comments(read(header))):
            cls, base = m.group(1), m.group(2)
            kind = WINDOW_BASES.get(base) or WINDOW_BASES.get(base.split("::")[-1])
            if kind and cls not in windows:
                windows[cls] = Window(cls, kind)
    return windows


def functions_of(code: str) -> list[tuple[int, str]]:
    """(line, Class::method) of each function definition at column 0."""
    found = []
    for no, line in enumerate(code.splitlines(), 1):
        if not line or line[0].isspace() or line.startswith(("#", "}", "{")):
            continue
        m = FUNC_DEF.match(line)
        if m and not line.rstrip().endswith(";"):
            found.append((no, f"{m.group(1)}::{m.group(2)}"))
    return found


def function_at(funcs: list[tuple[int, str]], line: int) -> str:
    current = ""
    for no, name in funcs:
        if no > line:
            break
        current = name
    return current


def code_items(path: Path, rel: str) -> list[tuple[str, Item]]:
    """(class, item) for each UI text a .cpp creates."""
    code = strip_comments(read(path))
    lines = code.splitlines()
    funcs = functions_of(code)
    stem = path.stem
    result = []
    for no, line in enumerate(lines, 1):
        for m in TR.finditer(line):
            before = (" ".join(lines[max(0, no - 3):no - 1]) + " " + line[:m.start()]).rstrip()
            kind = kind_before(before)
            if kind is None:
                continue
            func = function_at(funcs, no)
            cls = func.rsplit("::", 1)[0].split("::")[-1] if func else stem
            result.append((cls, Item(kind, clean(m.group(1)), "", rel, no, func)))
    return result


def ui_items(path: Path, rel: str) -> tuple[str, str, list[Item]]:
    root = ET.parse(path).getroot()
    cls = root.findtext("class") or path.stem
    title = ""
    top = root.find("widget")
    if top is not None:
        for prop in top.findall("property"):
            if prop.get("name") == "windowTitle":
                title = clean(prop.findtext("string") or "")
    items = []

    def text_of(el: ET.Element) -> str:
        for prop in el.findall("property"):
            if prop.get("name") in ("text", "title"):
                return clean(prop.findtext("string") or "")
        return ""

    for el in root.iter("widget"):
        wclass, name = el.get("class", ""), el.get("name", "")
        kind = UI_KINDS.get(wclass)
        if kind:
            text = text_of(el)
            if not text:
                for prop in el.findall("property"):
                    if prop.get("name") in ("toolTip", "placeholderText"):
                        text = clean(prop.findtext("string") or "")
                        break
            if wclass == "QComboBox":
                choices = [clean(i.findtext("property/string") or "") for i in el.findall("item")]
                if choices:
                    text = (text + " " if text else "") + "(" + ", ".join(c for c in choices if c) + ")"
            items.append(Item(kind, text, name, rel))
        if wclass == "QTabWidget":
            for page in el.findall("widget"):
                for attr in page.findall("attribute"):
                    if attr.get("name") == "title":
                        items.append(Item("tab", clean(attr.findtext("string") or ""),
                                          page.get("name", ""), rel))
    for el in root.iter("action"):
        text = ""
        for prop in el.findall("property"):
            if prop.get("name") == "text":
                text = clean(prop.findtext("string") or "")
        items.append(Item("action", text, el.get("name", ""), rel))
    for el in root.iter("widget"):
        if el.get("class") == "QMenu":
            for prop in el.findall("property"):
                if prop.get("name") == "title":
                    items.append(Item("menu", clean(prop.findtext("string") or ""),
                                      el.get("name", ""), rel))
    return cls, title, items


def opened_from(src: Path, classes: set[str]) -> dict[str, list[str]]:
    """Where each window class is created: 'file:function'."""
    pat = re.compile(r"\b(" + "|".join(sorted(classes, key=len, reverse=True)) +
                     r")\b\s*(?:\w+\s*[\(\{]|\(|\{)|new\s+(" +
                     "|".join(sorted(classes, key=len, reverse=True)) + r")\b|make_unique<(" +
                     "|".join(sorted(classes, key=len, reverse=True)) + r")>")
    found: dict[str, set[str]] = defaultdict(set)
    for path in sorted(src.glob("*.cpp")):
        code = strip_comments(read(path))
        funcs = functions_of(code)
        for no, line in enumerate(code.splitlines(), 1):
            for m in pat.finditer(line):
                cls = m.group(1) or m.group(2) or m.group(3)
                func = function_at(funcs, no)
                if not func or func.split("::")[-2:-1] == [cls] or func.startswith(cls + "::"):
                    continue
                if line.lstrip().startswith(("class ", "#include")):
                    continue
                found[cls].add(f"{path.name}: {func}")
    return {k: sorted(v)[:6] for k, v in found.items()}


def build_checklist(source: Path) -> dict[str, Window]:
    src = source / "modorganizer" / "src"
    windows = window_classes(src)
    for ui in sorted(src.glob("*.ui")):
        cls, title, items = ui_items(ui, f"modorganizer/src/{ui.name}")
        w = windows.setdefault(cls, Window(cls, "dialog"))
        w.title = w.title or title
        w.files.append(ui.name)
        w.items.extend(items)
    for cpp in sorted(src.glob("*.cpp")):
        rel = f"modorganizer/src/{cpp.name}"
        for cls, item in code_items(cpp, rel):
            if cls in windows:
                w = windows[cls]
            elif item.kind in ("menu", "action") or cls.endswith(("Menu", "Actions", "View", "Widget")):
                w = windows.setdefault(cls, Window(cls, "panel"))
            else:
                continue
            if cpp.name not in w.files:
                w.files.append(cpp.name)
            w.items.append(item)
        # a .ui item handled by an on_<name>_<signal> slot
        code = strip_comments(read(cpp))
        for no, func in functions_of(code):
            cls, _, method = func.rpartition("::")
            cls = cls.split("::")[-1]
            m = SLOT_NAME.match(method)
            if cls in windows and m:
                for item in windows[cls].items:
                    if item.name == m.group(1) and not item.function:
                        item.function = func
                        item.file, item.line = rel, no
    for cls, places in opened_from(src, set(windows)).items():
        windows[cls].opened_from = places
    # a window with no items and no file of its own says nothing to a tester
    return {k: v for k, v in sorted(windows.items()) if v.items}


KIND_ORDER = ["menu", "action", "tab", "button", "check box", "option", "choice",
              "group", "field", "slider", "list"]
KIND_ES = {"menu": "Menús", "action": "Acciones", "tab": "Pestañas", "button": "Botones",
           "check box": "Casillas", "option": "Opciones", "choice": "Listas desplegables",
           "group": "Grupos", "field": "Campos", "slider": "Deslizadores", "list": "Listas"}
WKIND_ES = {"dialog": "ventana", "main window": "ventana principal",
            "settings tab": "pestaña de Ajustes", "mod info tab": "pestaña de Información del mod",
            "wizard page": "página del asistente", "menu": "menú", "panel": "panel / menú contextual"}


def checklist_md(windows: dict[str, Window]) -> str:
    out = ["# Lista de ventanas para el recorrido de cobertura", "",
           "Generada desde el código con `source/revamped/tests/cpp/gui_walk/gui_walk.py checklist`. "
           "Los textos salen en inglés, como en el código; en MO2 aparecen traducidos. "
           "No hace falta seguir el orden. Marca lo que pruebes; lo que no exista en tu juego, déjalo.", ""]
    total = sum(len(w.items) for w in windows.values())
    out.append(f"{len(windows)} ventanas y paneles, {total} elementos.\n")
    for w in windows.values():
        head = f"## {w.cls}"
        if w.title:
            head += f" — «{w.title}»"
        out.append(head)
        out.append(f"*{WKIND_ES.get(w.kind, w.kind)}*; código: {', '.join(w.files)}")
        if w.opened_from:
            out.append("Se abre desde: " + "; ".join(w.opened_from))
        out.append("")
        seen = set()
        for kind in KIND_ORDER:
            items = [i for i in w.items if i.kind == kind]
            lines = []
            for i in items:
                label = i.text or i.name
                key = (kind, label)
                if not label or key in seen:
                    continue
                seen.add(key)
                lines.append(f"- [ ] {label}")
            if lines:
                out.append(f"**{KIND_ES[kind]}**")
                out.extend(lines)
                out.append("")
    return "\n".join(out) + "\n"


# ---------------------------------------------------------------- report

def cobertura_lines(path: Path) -> dict[str, dict[int, bool]]:
    """file name (lower case, organizer src only) -> line -> covered."""
    lines: dict[str, dict[int, bool]] = defaultdict(dict)
    for _, el in ET.iterparse(path):
        if el.tag != "class":
            continue
        fname = (el.get("filename") or "").replace("\\", "/").lower()
        if "/modorganizer/src/" not in fname:
            el.clear()
            continue
        key = fname.rsplit("/", 1)[-1]
        for line in el.iter("line"):
            no = int(line.get("number", "0"))
            hit = int(line.get("hits", "0")) > 0
            lines[key][no] = lines[key].get(no, False) or hit
        el.clear()
    return lines


def function_spans(source: Path, file: str) -> list[tuple[int, int, str]]:
    path = source / "modorganizer" / "src" / file
    if not path.exists():
        return []
    code = strip_comments(read(path))
    funcs = functions_of(code)
    total = code.count("\n") + 1
    return [(no, (funcs[i + 1][0] - 1) if i + 1 < len(funcs) else total, name)
            for i, (no, name) in enumerate(funcs)]


def read_trace(paths: list[Path]) -> dict[str, dict[str, set[str]]]:
    """window class -> kind -> texts used."""
    used: dict[str, dict[str, set[str]]] = defaultdict(lambda: defaultdict(set))
    for p in paths:
        if not p.exists():
            continue
        for raw in p.read_text(encoding="utf-8", errors="replace").splitlines():
            try:
                e = json.loads(raw)
            except ValueError:
                continue
            cls = (e.get("window") or "").split("#", 1)[0]
            used[cls][e.get("kind", "")].add(e.get("text") or e.get("name") or "")
    return used


def pct(covered: int, total: int) -> str:
    return "—" if total == 0 else f"{100 * covered / total:.1f} %"


def report(args) -> int:
    source = Path(args.source)
    if args.json and Path(args.json).exists():
        data = json.loads(Path(args.json).read_text(encoding="utf-8"))
        windows = {k: Window(v["cls"], v["kind"], v["files"], v["title"], v["opened_from"],
                             [Item(**i) for i in v["items"]]) for k, v in data.items()}
    else:
        windows = build_checklist(source)
    manual = cobertura_lines(Path(args.cobertura))
    auto = cobertura_lines(Path(args.auto)) if args.auto else {}
    trace = read_trace([Path(t) for t in args.trace or []])

    rows, details = [], []
    for w in windows.values():
        cpps = [f for f in w.files if f.endswith(".cpp")]
        m_cov = m_tot = a_cov = 0
        never: list[str] = []
        for f in cpps:
            lines = manual.get(f.lower(), {})
            alines = auto.get(f.lower(), {})
            for start, end, name in function_spans(source, f):
                cls = name.rsplit("::", 1)[0].split("::")[-1]
                if cls != w.cls:
                    continue
                inside = [n for n in lines if start <= n <= end]
                m_tot += len(inside)
                m_cov += sum(1 for n in inside if lines[n])
                a_cov += sum(1 for n in inside if alines.get(n))
                if inside and not any(lines[n] for n in inside):
                    never.append(f"{name.rsplit('::', 1)[1]} ({f}:{start})")
        untried = []
        for i in w.items:
            if not i.function or not i.file.endswith(".cpp"):
                continue
            f = i.file.rsplit("/", 1)[-1]
            lines = manual.get(f.lower(), {})
            span = next(((s, e) for s, e, n in function_spans(source, f) if n == i.function), None)
            if span and any(span[0] <= n <= span[1] for n in lines) and \
                    not any(lines[n] for n in lines if span[0] <= n <= span[1]):
                untried.append(f"{KIND_ES.get(i.kind, i.kind)[:-1].lower()} «{i.text or i.name}»")
        opened = w.cls in trace or m_cov > 0
        rows.append((w.cls, w.title, opened, pct(m_cov, m_tot), pct(a_cov, m_tot),
                     pct(max(m_cov, a_cov), m_tot), m_tot, len(never)))
        if never or untried or not opened:
            d = [f"## {w.cls}" + (f" — «{w.title}»" if w.title else "")]
            if not opened:
                d.append("**No se abrió.** " + ("Se abre desde: " + "; ".join(w.opened_from)
                                                 if w.opened_from else ""))
            if untried:
                d.append("Sin probar: " + ", ".join(sorted(set(untried))))
            if never and opened:
                d.append("Funciones que no se ejecutaron: " + ", ".join(never[:40]) +
                         (" …" if len(never) > 40 else ""))
            details.append("\n".join(d) + "\n")

    out = ["# Recorrido de cobertura: lo que falta", "",
           "Columnas: **Manual** = líneas de la ventana que se ejecutaron en el recorrido; "
           "**Automático** = las que ejecutan los tests de `coverage.ps1`; **Juntos** = las dos.", "",
           "| Ventana | Título | Abierta | Manual | Automático | Juntos | Líneas | Funciones sin ejecutar |",
           "|---|---|---|---|---|---|---|---|"]
    for r in sorted(rows, key=lambda r: (r[2], r[0])):
        out.append(f"| {r[0]} | {r[1]} | {'sí' if r[2] else '**no**'} | {r[3]} | {r[4]} | {r[5]} | {r[6]} | {r[7]} |")
    out += ["", *details]
    # every organizer file, windows or not: the per-file columns of the coverage doc
    out += ["", "## Por fichero (organizer)", "",
            "| Fichero | Líneas | Manual | Automático | Juntos | Sin ejecutar |", "|---|---|---|---|---|---|"]
    files = []
    for f, lines in manual.items():
        alines = auto.get(f, {})
        tot = len(lines)
        m = sum(1 for v in lines.values() if v)
        a = sum(1 for n in lines if alines.get(n))
        both = sum(1 for n, v in lines.items() if v or alines.get(n))
        files.append((tot - both, f, tot, m, a, both))
    for miss, f, tot, m, a, both in sorted(files, reverse=True):
        out.append(f"| {f} | {tot} | {pct(m, tot)} | {pct(a, tot)} | {pct(both, tot)} | {miss} |")
    text = "\n".join(out) + "\n"
    if args.md:
        Path(args.md).write_text(text, encoding="utf-8")
    else:
        sys.stdout.write(text)
    if args.tsv:
        with open(args.tsv, "w", encoding="utf-8") as f:
            f.write("window\ttitle\topened\tmanual\tauto\tcombined\tlines\tfunctions_never_run\n")
            for r in rows:
                f.write("\t".join(str(x) for x in r) + "\n")
    return 0


def main(argv=None) -> int:
    here = Path(__file__).resolve()
    default_source = here.parents[4]
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = p.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("checklist")
    c.add_argument("--source", default=str(default_source))
    c.add_argument("--md")
    c.add_argument("--json")
    r = sub.add_parser("report")
    r.add_argument("--source", default=str(default_source))
    r.add_argument("--cobertura", required=True)
    r.add_argument("--trace", action="append")
    r.add_argument("--auto")
    r.add_argument("--json")
    r.add_argument("--md")
    r.add_argument("--tsv")
    args = p.parse_args(argv)
    if args.cmd == "checklist":
        windows = build_checklist(Path(args.source))
        md = checklist_md(windows)
        if args.md:
            Path(args.md).write_text(md, encoding="utf-8")
        else:
            sys.stdout.write(md)
        if args.json:
            Path(args.json).write_text(json.dumps({k: asdict(v) for k, v in windows.items()},
                                                  ensure_ascii=False, indent=1), encoding="utf-8")
        n = sum(len(w.items) for w in windows.values())
        print(f"{len(windows)} windows, {n} items", file=sys.stderr)
        return 0
    return report(args)


if __name__ == "__main__":
    sys.exit(main())
