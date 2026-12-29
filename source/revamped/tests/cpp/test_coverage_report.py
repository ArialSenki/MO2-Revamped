"""Synthetic reports for the Windows line coverage reader. No compiler or collector needed."""
import contextlib
import importlib.util
import io
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch
from xml.etree import ElementTree as ET


HERE = Path(__file__).resolve().parent
READER = HERE / 'coverage_report.py'
if sys.argv[1:2] == ['--report']:
    READER = Path(sys.argv[2]).resolve(strict=True)
    del sys.argv[1:3]
spec = importlib.util.spec_from_file_location('coverage_report_under_test', READER)
report = importlib.util.module_from_spec(spec)
spec.loader.exec_module(report)


class CoverageReportTest(unittest.TestCase):
    def setUp(self):
        private = tempfile.TemporaryDirectory(prefix='cobertura MO2 ', dir=HERE)
        self.addCleanup(private.cleanup)
        self.root = Path(private.name)
        self.source = self.root / 'source'
        self.org = self.source / 'modorganizer' / 'src'
        self.nxm = self.source / 'nxmhandler' / 'src'
        for folder in (self.org, self.nxm):
            folder.mkdir(parents=True)

    def put(self, path, text):
        path.write_text(text, encoding='utf-8-sig')
        return path

    def measure(self, records, compiled=(), bases=(), lcov='', options=()):
        root = ET.Element('coverage')
        sources = ET.SubElement(root, 'sources')
        for base in bases:
            ET.SubElement(sources, 'source').text = str(base)
        classes = ET.SubElement(root, 'classes')
        for name, line, hits in records:
            item = ET.SubElement(classes, 'class', filename=str(name))
            ET.SubElement(item, 'line', number=str(line), hits=str(hits))
        xml = self.root / 'part.xml'
        ET.ElementTree(root).write(xml, encoding='utf-8')
        files = [str(xml)]
        if lcov:
            files.append(str(self.put(self.root / 'run.lcov', lcov)))
        built = self.put(self.root / 'compiled.txt', '\n'.join(map(str, compiled)))
        out = self.root / 'results.json'
        args = [str(READER), *files, '--source', str(self.source), '--compiled', str(built),
                '--json', str(out), *options]
        with patch.object(sys, 'argv', args), contextlib.redirect_stdout(io.StringIO()) as console:
            self.assertEqual(report.main(), 0)
        self.console = console.getvalue()
        return json.loads(out.read_text(encoding='utf-8'))

    def test_six_missing_lines_never_display_as_full_coverage(self):
        covered, total = 139243, 139249
        real = self.put(self.org / 'large.cpp', 'x\n' * total)
        lines = dict.fromkeys(range(1, covered + 1), 1)
        lines.update(dict.fromkeys(range(covered + 1, total + 1), 0))
        tsv = self.root / 'gaps.tsv'
        # Skip a huge XML fixture. Feed the reader its usual per-line hit table.
        with patch.object(report, 'load_lines', return_value={report.norm(str(real)): lines}):
            result = self.measure([], compiled=[real], options=['--files', str(tsv)])
        self.assertEqual(result['all_modules']['percent_estimate'], 99.995691)
        self.assertFalse(result['all_modules']['partial'])
        self.assertEqual(result['modules']['organizer']['percent'], 99.995691)
        self.assertEqual(result['modules']['organizer']['whole_percent_estimate'], 99.995691)
        self.assertEqual(result['ranked'][0]['uncovered'], 6)
        self.assertEqual(result['ranked'][0]['uncovered_lines'], '139244-139249')
        self.assertNotIn('100.0%', self.console)
        self.assertEqual(self.console.count('99.995691%'), 4)
        self.assertIn('\t139243\t139249\t6\t99.995691\t', tsv.read_text(encoding='utf-8'))

    def test_exact_or_ordinary_percentages_keep_their_numeric_format(self):
        self.assertEqual(report.report_pct(139249, 139249), 100.0)
        self.assertEqual(report.report_pct(2, 3), 66.7)
        self.assertEqual(report.report_pct(0, 0), 0.0)
        self.assertLess(report.report_pct(10**12 - 1, 10**12), 100.0)

    def test_nxm_handler_counts_uncovered_lines(self):
        good = self.put(self.org / 'good.cpp', 'int good() {return 1;}\n')
        missed = self.put(self.nxm / 'handler.cpp', 'int handler() {return 0;}\n')
        result = self.measure([(good, 1, 1), (missed, 1, 0)])
        self.assertEqual(result['all_modules']['percent_estimate'], 50)
        self.assertEqual(result['modules']['nxmhandler']['total'], 1)
        self.assertEqual(result['ranked'][0]['uncovered_lines'], '1')

    def test_compiled_file_without_measurements_is_unknown(self):
        good = self.put(self.org / 'good.cpp', 'int good() {return 1;}\n')
        missed = self.put(self.org / 'missed.cpp', 'int missed() {return 0;}\n')
        pch = self.put(self.org / 'pch.cpp', '// preamble\n#include "pch.h"\n')
        header = self.put(self.org / 'pch.h', 'int missed();\n')
        result = self.measure([(good, 1, 1)], compiled=[good, missed, missed, pch, header])
        self.assertEqual(result['modules']['organizer']['total'], 1)
        self.assertEqual(result['all_modules']['total_estimate'], 1)
        self.assertTrue(result['all_modules']['partial'])
        self.assertEqual([x['file'] for x in result['unmeasured']], ['missed.cpp'])

    def test_cobertura_relative_to_source_matches_compiled_file(self):
        real = self.put(self.org / 'a.cpp', 'int a() {return 1;}\nint b() {return 2;}\n')
        records = [('modorganizer/src/a.cpp', 1, 1), (real, 2, 0)]
        result = self.measure(records, compiled=[real], bases=[self.source])
        self.assertEqual(result['modules']['organizer']['files'], 1)
        self.assertEqual(result['modules']['organizer']['total'], 2)
        self.assertEqual(result['modules']['organizer']['covered'], 1)

    def test_same_basename_in_two_explicit_sources_is_ambiguous(self):
        files = [self.put(folder / 'one.cpp', 'int one() {return 1;}\n')
                 for folder in (self.org, self.nxm)]
        result = self.measure([('one.cpp', 1, 1)], compiled=files, bases=[self.org, self.nxm])
        self.assertEqual(result['all_modules']['covered'], 0)
        self.assertEqual(result['unresolved_relative_paths'], ['one.cpp'])
        self.assertTrue(result['all_modules']['partial'])

    def test_utf8_bom_on_lcov_and_duplicate_records(self):
        real = self.put(self.org / 'a.cpp', 'int a() {return 1;}\nint b() {return 2;}\n')
        records = [(real, 1, 0)]
        lcov = f'SF:{real}\nDA:1,3\nDA:2,0\nend_of_record\n'
        result = self.measure(records, compiled=[real], lcov=lcov)
        self.assertEqual(result['modules']['organizer']['total'], 2)
        self.assertEqual(result['modules']['organizer']['covered'], 1)
        self.assertEqual(result['ranked'][0]['uncovered_lines'], '2')

    @unittest.skipUnless(os.name == 'nt', 'This case uses extended Windows drive paths.')
    def test_extended_and_normal_paths_merge_without_double_counting(self):
        real = self.put(self.org / 'a.cpp', 'int a() {return 1;}\nint b() {return 2;}\n')
        extended = '\\\\?\\' + str(real).upper()
        result = self.measure([(real, 1, 0), (extended, 1, 2), (extended, 2, 0)], compiled=[real])
        self.assertEqual(result['modules']['organizer']['total'], 2)
        self.assertEqual(result['modules']['organizer']['covered'], 1)
        self.assertEqual(result['ranked'][0]['uncovered_lines'], '2')

    def test_missing_source_no_longer_contributes_old_hits(self):
        result = self.measure([(self.org / 'removed.cpp', 1, 1)])
        self.assertEqual(result['all_modules']['covered'], 0)
        self.assertTrue(result['all_modules']['partial'])
        self.assertEqual(result['unmeasured'][0]['file'], 'removed.cpp')

    def test_fully_excluded_file_is_not_readded_as_unmeasured(self):
        real = self.put(self.org / 'a.cpp', 'int a() {return 1;} // cov-exclude: unreachable\n')
        result = self.measure([(real, 1, 0)], compiled=[real])
        self.assertEqual(result['modules']['organizer']['total'], 0)
        self.assertEqual(result['excluded_lines'][0]['count'], 1)
        self.assertFalse(result['unmeasured'])

    def test_small_untested_file_is_visible_even_if_estimate_rounds_to_zero(self):
        good = self.put(self.org / 'good.cpp', 'int a(int n)\n{\n  return n;\n}\n')
        self.put(self.org / 'new.cpp', 'int b() {return 1;}\n')
        result = self.measure([(good, 3, 1)])
        self.assertEqual(result['modules']['organizer']['untested_cpp_files'], 1)
        self.assertTrue(result['all_modules']['partial'])
        self.assertEqual(result['unmeasured'][0]['file'], 'new.cpp')


if __name__ == '__main__':
    unittest.main()
