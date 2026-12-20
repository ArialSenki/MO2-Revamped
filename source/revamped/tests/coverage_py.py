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
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
TOOLS = os.environ.get("PYCOV_TOOLS", r"D:\mo2build\pytools\coverage")
OUT = Path(os.environ.get("PYCOV_OUT", r"D:\mo2build\pycov"))
SUITES = ["basic_games", "bg3", "cyberpunk2077", "eldenring", "stardewvalley", "valheim", "witcher3", "revamped_ui", "dds"]
STABILITY = sorted((HERE / "stability").glob("test_*.py"))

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


def main() -> int:
    OUT.mkdir(parents=True, exist_ok=True)
    for old in OUT.glob(".coverage*"):
        old.unlink()
    rc = OUT / "rc"
    rc.write_text(RC.format(out=OUT.as_posix(), repo=REPO.as_posix()), encoding="utf-8")
    env = dict(os.environ, PYTHONPATH=TOOLS)
    base = [sys.executable, "-m", "coverage"]
    chosen = sys.argv[1:] or SUITES + ["stability"]
    for suite in chosen:
        scripts = STABILITY if suite == "stability" else [HERE / suite / "run_tests.py"]
        for script in scripts:
            done = subprocess.run(
                base + ["run", f"--rcfile={rc}", str(script)],
                env=env, capture_output=True, text=True,
            )
            print(f"{suite}/{script.name}: {'ok' if done.returncode == 0 else 'FAILED'}")
    subprocess.run(base + ["combine", f"--rcfile={rc}"], env=env, capture_output=True)
    report = subprocess.run(
        base + ["report", f"--rcfile={rc}", "--skip-covered", "-m"],
        env=env, capture_output=True, text=True,
    )
    (OUT / "report.txt").write_text(report.stdout, encoding="utf-8")
    print(report.stdout)
    never = never_imported(rc, env)
    print(never)
    print(true_total(report.stdout, never))
    return 0


NEVER = """
import pathlib, sys
from coverage import Coverage
rc, repo = sys.argv[1:3]
cov = Coverage(config_file=rc)
cov.load()
seen = {pathlib.Path(f).resolve() for f in cov.get_data().measured_files()}
total = missing = 0
for folder in (
    "source/revamped/plugins",
    "source/mo2-python-plugins",
    "source/revamped/installer",
    "source/revamped/branding",
):
    for path in sorted(pathlib.Path(repo, folder).rglob("*.py")):
        parts = set(path.parts)
        if parts & {"vendor", "lib", "__pycache__", "me3_compat", "tests"} or path.resolve() in seen:
            continue
        try:
            _, statements, _, miss, _ = cov.analysis2(str(path))
        except Exception:
            continue
        total += len(statements)
        missing += len(miss)
        print(f"{path.relative_to(repo)}: {len(statements)} statements, never imported")
print(f"NEVER IMPORTED: {total} statements")
"""


def never_imported(rc: Path, env: dict) -> str:
    """The files no suite imports, which the report does not list."""
    done = subprocess.run(
        [sys.executable, "-c", NEVER, str(rc), str(REPO)], env=env, capture_output=True, text=True
    )
    return done.stdout + done.stderr


def true_total(report: str, never: str) -> str:
    """The percentage over every file measured, imported or not."""
    import re

    row = re.search(r"^TOTAL\s+(\d+)\s+(\d+)", report, re.M)
    skipped = re.search(r"NEVER IMPORTED: (\d+) statements", never)
    if not row or not skipped:
        return "TRUE TOTAL: unavailable"
    stmts, miss, extra = int(row[1]), int(row[2]), int(skipped[1])
    done = stmts - miss
    return (
        f"IMPORTED: {done}/{stmts} = {100 * done / stmts:.1f}%\n"
        f"TRUE TOTAL (never-imported files count as uncovered): "
        f"{done}/{stmts + extra} = {100 * done / (stmts + extra):.1f}%"
    )


if __name__ == "__main__":
    sys.exit(main())
