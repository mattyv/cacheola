import contextlib
import csv
import io
import json
import tempfile
import unittest
from unittest import mock

import phase2_run as runner
import phase2_summary as summary


class Phase2Tests(unittest.TestCase):
    def test_case_suites(self):
        topo = {'victim_l3_kib': 16384, 'other_l3_kib': 8192}
        self.assertEqual(len(runner.cases('delay', topo)), 12)
        self.assertEqual(len(runner.cases('counts', topo)), 28)
        self.assertTrue(all(c['mode'] == 'counts' for c in runner.cases('counts', topo)))

    def test_counter_coverage(self):
        good = [{'value': '42', 'event': 'x', 'raw': '42,,x,123,100.00,'}] * 8
        runner.check_counters(good)
        with self.assertRaises(ValueError):
            runner.check_counters([{'value': '42', 'event': 'x', 'raw': '42,,x,123,99.99,'}] * 8)

    def test_batches(self):
        r = {'program': {'loads': 11000, 'batch_loads': [4000, 7000], 'batches_ns': [8000, 21000]}}
        self.assertEqual(summary.batch_values(r), [3])
        self.assertEqual(summary.batch_values({'program': {'batches_ns': []}}), [])

    def test_summary_empty_and_failed(self):
        case = {'size_kib': 512, 'pages': 'thp', 'mode': 'empty', 'where': 'idle', 'aggressor': 'idle', 'aggressor_kib': 0}
        row = {'status': 'ok', 'suite': 'delay', 'case': case,
               'program': {'loads': 0, 'ns': None, 'batches_ns': [], 'exposure_ns': 0},
               'counters': [{'event': 'l2_cache_req_stat.ls_rd_blk_c:u', 'value': '17'}]}
        with tempfile.NamedTemporaryFile(mode='w') as f:
            f.write(json.dumps(row) + '\n' + json.dumps({'status': 'contaminated'}) + '\n')
            f.flush()
            out, err = io.StringIO(), io.StringIO()
            with mock.patch('sys.argv', ['phase2_summary.py', f.name]), contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
                self.assertEqual(summary.main(), 1)
            result = next(csv.DictReader(io.StringIO(out.getvalue())))
            self.assertEqual(result['l2_misses_total_median'], '17.0')
            self.assertEqual(result['l2_misses_per_million_median'], '')
            self.assertEqual(result['validation_version'], '1')
            self.assertIn('contaminated', err.getvalue())


if __name__ == '__main__':
    unittest.main()
