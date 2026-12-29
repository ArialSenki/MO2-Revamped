r"""Line coverage of the Python plugins and of the release and branding scripts
(source/revamped/installer, source/revamped/branding): runs every suite under
coverage.py and prints one report per file.

    py -3.12 -I source/revamped/tests/coverage_py.py [suite ...]

The suites stage copies of the plugins in the temp folder; the report maps
them back to the repository. coverage.py comes from PYCOV_TOOLS (default
D:\mo2build\pytools\coverage); the data and the report go to PYCOV_OUT
(default D:\mo2build\pycov).
"""

from __future__ import annotations

import os
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
TOOLS = os.environ.get("PYCOV_TOOLS", r"D:\mo2build\pytools\coverage")
OUT = Path(os.environ.get("PYCOV_OUT", r"D:\mo2build\pycov"))
SUITES = ["basic_games", "bg3", "cyberpunk2077", "eldenring", "stardewvalley", "valheim", "witcher3", "revamped_ui", "dds"]
STABILITY = sorted((HERE / "stability").glob("test_*.py"))
FOLDERS = (
    "source/revamped/plugins",
    "source/mo2-python-plugins",
    "source/revamped/installer",
    "source/revamped/branding",
)
OMIT = {"vendor", "lib", "__pycache__", "me3_compat", "tests"}

RC = """[run]
data_file = {out}/.coverage
parallel = True
include =
    */bg3-plugins-*/*
    */cp77-plugins-*/*
    */er-plugins-*/*
    {repo}/source/revamped/plugins/*
    {repo}/source/mo2-python-plugins/*
    {repo}/source/revamped/installer/*
    {repo}/source/revamped/branding/*
omit =
    */vendor/*
    */lib/*
    */__pycache__/*
    */me3_compat/*
    */tests/*
[paths]
rv =
    {repo}/source/revamped/plugins/basic_games
    */*-plugins-*/basic_games
er_tools =
    {repo}/source/revamped/plugins/eldenring_mo2_tools
    */*-plugins-*/eldenring_mo2_tools
er_installer =
    {repo}/source/revamped/plugins/eldenring_mo2_archive_installer
    */*-plugins-*/eldenring_mo2_archive_installer
mo =
    {repo}/source/mo2-python-plugins/basic_games
    */*-plugins-*/basic_games
"""


def inventory(repo: Path) -> set[Path]:
    """Include every in-scope source file, even when no suite imports it."""
    def failed(exc: OSError) -> None:
        raise exc

    files = set()
    for folder in FOLDERS:
        root = repo / folder
        for parent, dirs, names in os.walk(root, onerror=failed):
            dirs[:] = [d for d in dirs if d not in OMIT]
            files.update((Path(parent) / name).resolve() for name in names if name.endswith(".py"))
    return files


def percentage(hit: int, total: int) -> str:
    value = f"{100 * hit / total:.1f}%"
    return "<100%" if hit < total and value == "100.0%" else value


def report(cov, repo: Path) -> str:
    files = inventory(repo)
    seen = {Path(f).resolve() for f in cov.get_data().measured_files()}
    if not seen:
        raise ValueError("No measured files")
    if seen - files:
        raise ValueError(f"Unmapped coverage file: {min(seen - files)}")
    rows = ["Stmts    Miss    File    Missing lines"]
    total = hit = never = 0
    for path in sorted(files):
        try:
            _, statements, _, missing, detail = cov.analysis2(str(path))
        except Exception as exc:
            raise ValueError(f"Cannot measure {path}: {exc}") from exc
        count = len(statements)
        total += count
        if path in seen:
            missed = len(missing)
            hit += count - missed
        else:
            never += count
            missed = count
            detail = "never imported"
        rows.append(f"{count:5}   {missed:5}    {path.relative_to(repo)}    {detail}".rstrip())
    imported = total - never
    if not imported:
        raise ValueError("No measured statements")
    rows.extend([
        f"FILES: {len(seen)} imported, {len(files) - len(seen)} never imported, {len(files)} total",
        f"NEVER IMPORTED: {never} statements",
        f"IMPORTED: {hit}/{imported} = {percentage(hit, imported)}",
        f"TRUE TOTAL (never-imported files count as uncovered): "
        f"{hit}/{total} = {percentage(hit, total)}",
    ])
    return "\n".join(rows)


def measure(folder: Path, chosen: list[str]) -> str:
    rc = folder / "rc"
    rc.write_text(RC.format(out=folder.as_posix(), repo=REPO.as_posix()), encoding="utf-8")
    env = dict(os.environ, PYTHONPATH=TOOLS, PYTHONIOENCODING="utf-8")
    env.pop("COVERAGE_FILE", None)
    base = [sys.executable, "-P", "-m", "coverage"]
    for suite in chosen:
        scripts = STABILITY if suite == "stability" else [HERE / suite / "run_tests.py"]
        if not scripts:
            raise ValueError(f"Empty suite: {suite}")
        for script in scripts:
            done = subprocess.run(
                base + ["run", f"--rcfile={rc}", str(script)],
                env=env, capture_output=True, encoding="utf-8", errors="replace",
            )
            if done.returncode:
                raise RuntimeError(f"{suite}/{script.name} exited {done.returncode}\n"
                                   f"{done.stdout}{done.stderr}")
            print(f"{suite}/{script.name}: ok")
    subprocess.run(base + ["combine", f"--rcfile={rc}", str(folder)], env=env, check=True)
    sys.path.insert(0, TOOLS)
    try:
        from coverage import Coverage
    finally:
        sys.path.pop(0)
    cov = Coverage(config_file=str(rc), data_file=str(folder / ".coverage"))
    cov.load()
    return report(cov, REPO)


def main() -> int:
    OUT.mkdir(parents=True, exist_ok=True)
    dest = OUT / "report.txt"
    chosen = sys.argv[1:] or SUITES + ["stability"]
    dest.write_text("INCOMPLETE\n", encoding="utf-8")
    try:
        # Never combine stale shards, or delete unrelated files such as .coveragerc.
        with tempfile.TemporaryDirectory(dir=OUT) as tmp:
            folder = Path(tmp).resolve()
            body = measure(folder, chosen)
            (folder / ".coverage").replace(OUT / ".coverage")
        (OUT / "rc").write_text(RC.format(out=OUT.resolve().as_posix(), repo=REPO.as_posix()),
                                encoding="utf-8")
    except Exception as exc:
        msg = f"FAILED: {exc}"
        dest.write_text(msg + "\n", encoding="utf-8")
        print(msg, file=sys.stderr)
        return 1
    text = "SUITES: " + ", ".join(chosen) + "\n" + body
    dest.write_text(text + "\n", encoding="utf-8")
    print(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
