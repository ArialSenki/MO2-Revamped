"""Line coverage report for the C++ test suites (reads coverage.ps1's Cobertura output).

    python coverage_report.py coverage.cobertura.xml [more.cobertura.xml ...] --source <repo>\\source
        [--compiled compiled.txt] [--usvfs-src <usvfs src folder>] [--json summary.json]
        [--files uncovered.tsv] [--top 25]

Several Cobertura files are the parts of one pass: a line is covered if any of them ran it.

Modules: usvfs (its src folder, the copy the coverage build compiled when --usvfs-src is given),
uibase/src, bsatk/src, modorganizer/src and MO2 Revamped's own native and .NET code under
revamped: games (the Bethesda plugins), borderless, installer (C# and the Qt window),
me3_compat (Rust, plugins/basic_games/games/me3_compat/src; lcov from cargo llvm-cov) and powershell
(the installer folder's .ps1 build scripts; lcov made by tests/installer/powershell/Invoke-PowerShellTests.ps1).
Cobertura and lcov (.lcov, .info) files can be mixed. Per module: covered and instrumented
lines from the Cobertura data. A line counted by several binaries or functions is counted once, covered if any ran it.

Only files under those source roots count, which leaves out by construction boost, fmt, spdlog,
Qt, the Windows SDK and the standard library (they are headers elsewhere on disk), the test programs
themselves (they live under tests/ and usvfs/test) and the generated sources. Generated files that
do sit under a root (moc_*, mocs_compilation*, ui_*, qrc_*, *.moc) are dropped explicitly.

Whole-module estimate: source files (.cpp, .cs, .rs) that no test binary compiled count as fully
uncovered, with their executable lines ESTIMATED as non-blank, non-comment lines scaled by the
ratio instrumented/NBNC measured on the .cpp files that were compiled (in a module with none, on
those of all the modules; headers that no test pulled in are left out: mostly declarations). The ranked file list (--files, TSV) holds every file with uncovered lines: measured
ones with their exact uncovered line ranges, untested .cpp files marked 'untested' with the estimate.

Lines that can't run (defensive branches for out-of-memory, a failing OS call, code after a throw) are
marked IN THE SOURCE, with their reason:

    // cov-exclude: why              (or # cov-exclude: why in a .ps1) this line (after code), or the next line with code (alone on its line)
    // cov-exclude-begin: why        every line down to
    // cov-exclude-end

An excluded line that no test ran leaves both the covered and the total count; one that did run stays
counted as covered. Marked lines of a .cpp no test compiles leave its estimate. The list of what was excluded, with the reasons, goes to --excluded (TSV).
"""
import argparse
import json
import os
import re
import sys
import xml.etree.ElementTree as ET

CPP_EXT = ('.cpp', '.cc', '.cxx', '.c')
SOURCE_EXT = CPP_EXT + ('.cs', '.rs')
# a module that counts other files than SOURCE_EXT (the .ps1 build scripts share the installer's folder)
MODULE_EXT = {'powershell': ('.ps1',)}
MARK = re.compile(r'(?://|#)\s*cov-exclude(-begin|-end)?\s*:?\s*(.*)$')
GENERATED = re.compile(r'^(moc_.*|mocs_compilation.*|ui_.*\.h|qrc_.*|.*\.moc)$', re.I)


def norm(path):
    return os.path.normcase(os.path.normpath(path))


def load_lcov(path, files):
    """Adds an lcov file (cargo llvm-cov for Rust, Pester's CoverageGutters for PowerShell): SF: file, DA: line,hits."""
    lines = None
    with open(path, encoding='utf-8', errors='replace') as f:
        for raw in f:
            raw = raw.strip()
            if raw.startswith('SF:'):
                lines = files.setdefault(norm(raw[3:]), {})
            elif raw.startswith('DA:') and lines is not None:
                n, h = raw[3:].split(',')[:2]
                n, h = int(n), int(h)
                if lines.get(n, -1) < h:
                    lines[n] = h


def load_lines(coberturas):
    """{file: {line: hits}} with the max hits per line, over all the files."""
    files = {}
    for cobertura in coberturas:
        if cobertura.lower().endswith(('.lcov', '.info')):
            load_lcov(cobertura, files)
            continue
        for cls in ET.parse(cobertura).iter('class'):
            name = cls.get('filename')
            if not name:
                continue
            lines = files.setdefault(norm(name), {})
            for line in cls.iter('line'):
                n = int(line.get('number'))
                h = int(line.get('hits', '0'))
                if lines.get(n, -1) < h:
                    lines[n] = h
    return files


def exclusions(path):
    """({line: reason}, number of lines): the lines a source file marks as unreachable."""
    out = {}
    try:
        with open(path, encoding='utf-8', errors='replace') as f:
            text = f.read().splitlines()
    except OSError:
        return out, 0
    reason = None
    pending = None  # a marker alone on its line: it is for the next line with code
    for n, raw in enumerate(text, 1):
        m = MARK.search(raw)
        code = raw[:m.start()].strip() if m else raw.strip()
        if m and m.group(1) == '-begin':
            reason = m.group(2).strip() or 'unreachable'
        elif m and m.group(1) == '-end':
            reason = None
        elif m and code:
            out[n] = m.group(2).strip() or 'unreachable'
        elif m:
            pending = m.group(2).strip() or 'unreachable'
        elif pending is not None and code:
            out[n] = pending
            pending = None
        elif reason is not None:
            out[n] = reason
    return out, len(text)


def nbnc_lines(path):
    """Non-blank lines that aren't only comments (block and line comments, string-naive)."""
    try:
        with open(path, encoding='utf-8', errors='replace') as f:
            text = f.read()
    except OSError:
        return 0
    count = 0
    in_block = False
    for raw in text.splitlines():
        out = ''
        i = 0
        while i < len(raw):
            if in_block:
                end = raw.find('*/', i)
                if end < 0:
                    i = len(raw)
                else:
                    in_block = False
                    i = end + 2
            else:
                slash = raw.find('/', i)
                if slash < 0 or slash + 1 >= len(raw):
                    out += raw[i:]
                    break
                out += raw[i:slash]
                nxt = raw[slash + 1]
                if nxt == '/':
                    break
                if nxt == '*':
                    in_block = True
                    i = slash + 2
                else:
                    out += '/'
                    i = slash + 1
        if out.strip():
            count += 1
    return count


def walk(root, exts):
    for d, _, names in os.walk(root):
        for n in names:
            if n.lower().endswith(exts) and not GENERATED.match(n):
                yield norm(os.path.join(d, n))


def under(path, root):
    return path.startswith(root + os.sep)


def stats(lines):
    return sum(1 for h in lines.values() if h > 0), len(lines)


def pct(c, t):
    return 100.0 * c / t if t else 0.0


def ranges(nums):
    out = []
    for n in sorted(nums):
        if out and n <= out[-1][1] + 1:
            out[-1][1] = n
        else:
            out.append([n, n])
    return ','.join(str(a) if a == b else f'{a}-{b}' for a, b in out)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('cobertura', nargs='+')
    ap.add_argument('--source', required=True, help='the repo\'s source folder')
    ap.add_argument('--compiled', help='list of the sources the coverage builds compiled, one per line')
    ap.add_argument('--usvfs-src', help='the usvfs src folder the coverage build compiled (default: <source>/usvfs/src)')
    ap.add_argument('--json')
    ap.add_argument('--files', help='write the ranked list of files with uncovered lines here (TSV)')
    ap.add_argument('--top', type=int, default=25)
    ap.add_argument('--excluded', help='write the lines excluded with cov-exclude markers (TSV)')
    a = ap.parse_args()

    src = norm(a.source)
    roots = {
        'usvfs': norm(a.usvfs_src or os.path.join(src, 'usvfs', 'src')),
        'uibase': norm(os.path.join(src, 'upstream', 'modorganizer_super', 'uibase', 'src')),
        'bsatk': norm(os.path.join(src, 'upstream', 'modorganizer_super', 'bsatk', 'src')),
        'organizer': norm(os.path.join(src, 'modorganizer', 'src')),
        'games': norm(os.path.join(src, 'revamped', 'games')),
        'borderless': norm(os.path.join(src, 'revamped', 'borderless')),
        'installer': norm(os.path.join(src, 'revamped', 'installer')),
        'me3_compat': norm(os.path.join(src, 'revamped', 'plugins', 'basic_games', 'games', 'me3_compat', 'src')),
        'powershell': norm(os.path.join(src, 'revamped', 'installer')),
    }

    def counts(path, mod):
        """Whether a file belongs to a module: the .ps1 scripts are the powershell module's, not the installer's."""
        if mod in MODULE_EXT:
            return path.lower().endswith(MODULE_EXT[mod])
        return not path.lower().endswith('.ps1')
    data = load_lines(a.cobertura)
    compiled = set()
    if a.compiled and os.path.exists(a.compiled):
        with open(a.compiled, encoding='utf-8-sig') as f:
            compiled = {norm(l.strip()) for l in f if l.strip()}
    summary = {'modules': {}, 'excluded': {}}

    excluded_rows = []  # (module, relpath, lines, reason)

    def measured(root, mod):
        files = {}
        for p, l in data.items():
            if not (under(p, root) and l and counts(p, mod) and not GENERATED.match(os.path.basename(p))):
                continue
            marks, count = exclusions(p)
            # code the compiler puts after the last line of a file: the destructors of its statics,
            # which run when the process exits
            tail = 'the destructors of the file\'s statics, which run at exit (after the last line)'
            marks = dict(marks)
            for n in l:
                if n > count > 0:
                    marks[n] = tail
            if marks:
                gone = {n: marks[n] for n, h in l.items() if h == 0 and n in marks}
                l = {n: h for n, h in l.items() if n not in gone}
                by_reason = {}
                for n, why in gone.items():
                    by_reason.setdefault(why, []).append(n)
                for why, nums in by_reason.items():
                    excluded_rows.append((mod, os.path.relpath(p, root), nums, why))
            if l:
                files[p] = l
        return files

    rows = []  # (module, relpath, covered, total, kind, uncovered lines)
    per_module = {mod: measured(root, mod) for mod, root in roots.items()}
    # instrumented lines per non-blank non-comment line, for a module no test compiles
    all_cpp = [(p, l) for files in per_module.values() for p, l in files.items() if p.endswith(CPP_EXT)]
    all_nb = sum(nbnc_lines(p) for p, _ in all_cpp)
    default_ratio = sum(len(l) for _, l in all_cpp) / all_nb if all_nb else 1.0
    for mod, root in roots.items():
        files = per_module[mod]
        cov = sum(stats(l)[0] for l in files.values())
        tot = sum(stats(l)[1] for l in files.values())
        nb = vt = 0
        for p, l in files.items():
            if p.endswith(CPP_EXT):
                nb += nbnc_lines(p)
                vt += len(l)
        ratio = vt / nb if nb else default_ratio
        est = 0.0
        never = []
        for p in walk(root, MODULE_EXT.get(mod, SOURCE_EXT)):
            if p not in files and p not in compiled:
                n = nbnc_lines(p)
                # marked lines of a file no test compiles leave the estimate too
                marks, _ = exclusions(p)
                if marks:
                    by_reason = {}
                    for line, why in marks.items():
                        by_reason.setdefault(why, []).append(line)
                    for why, nums in by_reason.items():
                        excluded_rows.append((mod, os.path.relpath(p, root), nums, why))
                    n = max(0, n - len(marks))
                    if not n:
                        continue
                never.append((p, n))
                est += n * ratio
        for p, l in files.items():
            c, t = stats(l)
            rows.append((mod, os.path.relpath(p, root), c, t, 'measured', [n for n, h in l.items() if h == 0]))
        for p, n in never:
            rows.append((mod, os.path.relpath(p, root), 0, round(n * ratio), 'untested', []))
        summary['modules'][mod] = {
            'covered': cov, 'total': tot, 'percent': round(pct(cov, tot), 1), 'files': len(files),
            'untested_cpp_files': len(never), 'untested_estimate': round(est),
            'whole_total_estimate': round(tot + est), 'whole_percent_estimate': round(pct(cov, tot + est), 1),
            'instrumented_per_nbnc': round(ratio, 3),
        }

    print('MEASURED (files that some test binary compiled; lines the instrumentation knows)')
    for mod, m in summary['modules'].items():
        print(f'  {mod:10} {m["covered"]:6}/{m["total"]:<6} {m["percent"]:5.1f}%  ({m["files"]} files)')
    print('\nWHOLE SOURCE (ESTIMATE: untested source files count as 0%, sized by non-blank non-comment lines x instrumented/NBNC)')
    for mod, m in summary['modules'].items():
        print(f'  {mod:10} {m["covered"]:6}/{m["whole_total_estimate"]:<6} {m["whole_percent_estimate"]:5.1f}%'
              f'  (+ ~{m["untested_estimate"]} lines in {m["untested_cpp_files"]} untested source files, ratio {m["instrumented_per_nbnc"]})')
    c = sum(m['covered'] for m in summary['modules'].values())
    t = sum(m['whole_total_estimate'] for m in summary['modules'].values())
    summary['all_modules'] = {'covered': c, 'total_estimate': t, 'percent_estimate': round(pct(c, t), 1)}
    print(f'  {"ALL":10} {c:6}/{t:<6} {pct(c, t):5.1f}%')

    # what the roots leave out
    leftovers = {}
    for p in data:
        if any(under(p, r) for r in roots.values()):
            if GENERATED.match(os.path.basename(p)):
                leftovers['generated (moc/ui/qrc) under a root'] = leftovers.get('generated (moc/ui/qrc) under a root', 0) + 1
            continue
        parts = p.replace('\\', '/').lower()
        if '/tests/' in parts or '/usvfs/test' in parts or '/test/' in parts:
            k = 'test programs'
        elif any(w in parts for w in ('boost', 'spdlog', '/fmt', 'qt', 'program files', 'windows kits', 'gtest', 'gmock',
                                      'asmjit', 'udis86', 'vcpkg', 'zlib', 'lz4', 'directxtex')):
            k = 'third-party / Qt / SDK / STL headers'
        else:
            k = 'other outside the four roots'
        leftovers[k] = leftovers.get(k, 0) + 1
    summary['excluded'] = leftovers
    summary['excluded_lines'] = [{'module': m, 'file': r.replace('\\', '/'), 'lines': ranges(n), 'count': len(n), 'reason': why}
                                 for m, r, n, why in excluded_rows]
    ex_total = sum(len(n) for _, _, n, _ in excluded_rows)
    print(f'\nEXCLUDED LINES (marked cov-exclude in the source, reason each): {ex_total} lines in {len(excluded_rows)} groups')
    for m, r, n, why in sorted(excluded_rows):
        print(f'  {m:9} {r:34} {len(n):3} lines  {why}')
    print('\nEXCLUDED (files in the coverage data outside the source roots, or generated):')
    for k, n in sorted(leftovers.items()):
        print(f'  {k}: {n} files')

    ranked = sorted(((m, r, c, t, k, u) for m, r, c, t, k, u in rows if t - c > 0),
                    key=lambda x: (-(x[3] - x[2]), x[0], x[1]))
    print(f'\nFILES WITH UNCOVERED LINES: {len(ranked)} (top {a.top}; "untested" = never compiled, estimated)')
    for m, r, c, t, k, u in ranked[:a.top]:
        print(f'  {m:9} {r:44} {c:5}/{t:<5} {pct(c, t):5.1f}%  -{t - c} {"(untested)" if k == "untested" else ""}')
    summary['files_with_gaps'] = len(ranked)
    summary['ranked'] = [{'module': m, 'file': r.replace('\\', '/'), 'covered': c, 'total': t, 'uncovered': t - c, 'kind': k,
                          'uncovered_lines': ranges(u)} for m, r, c, t, k, u in ranked]

    if a.files:
        with open(a.files, 'w', encoding='utf-8') as f:
            f.write('module\tfile\tcovered\ttotal\tuncovered\tpercent\tkind\tuncovered_lines\n')
            for m, r, c, t, k, u in ranked:
                f.write(f'{m}\t{r.replace(os.sep, "/")}\t{c}\t{t}\t{t - c}\t{pct(c, t):.1f}\t{k}\t{ranges(u)}\n')
        print(f'\nranked list: {a.files}')
    if a.excluded:
        with open(a.excluded, 'w', encoding='utf-8') as f:
            f.write('module\tfile\tlines\tcount\treason\n')
            for m, r, n, why in sorted(excluded_rows):
                f.write(f'{m}\t{r.replace(os.sep, "/")}\t{ranges(n)}\t{len(n)}\t{why}\n')
    if a.json:
        with open(a.json, 'w', encoding='utf-8') as f:
            json.dump(summary, f, indent=2)
    return 0


if __name__ == '__main__':
    sys.exit(main())
