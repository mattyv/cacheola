#!/usr/bin/env python3
"""Summarize successful phase2_run.py JSONL records as CSV."""
import argparse
import csv
import json
import statistics
import sys
from collections import defaultdict


def quantile(values, q):
    values = sorted(values)
    pos = (len(values) - 1) * q
    lo = int(pos)
    hi = min(lo + 1, len(values) - 1)
    return values[lo] + (values[hi] - values[lo]) * (pos - lo)


def number(row, event):
    matches = [x for x in row['counters'] if x['event'].removesuffix(':u') == event]
    return float(matches[0]['value']) if len(matches) == 1 else None


def batch_values(record):
    program = record['program']
    durations = program['batches_ns']
    if not durations:
        return []
    counts = program.get('batch_loads')
    if counts is None:  # Compatibility with the initial phase2 output format.
        cycle = record['case']['size_kib'] * 1024 // 64
        laps, remainder = divmod(program['loads'], cycle)
        if remainder or not durations:
            raise ValueError('invalid load count')
        counts = [(laps // len(durations) + (i < laps % len(durations))) * cycle
                  for i in range(len(durations))]
    if len(durations) != len(counts) or not counts or sum(counts) != program['loads'] or any(n <= 0 for n in counts):
        raise ValueError('invalid per-batch load counts')
    # Clock overhead dominates very short batches; omit those from batch quantiles.
    return [duration / count for duration, count in zip(durations, counts) if count >= 4096]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('jsonl')
    parser.add_argument('-o', '--output', default='-')
    args = parser.parse_args()
    groups = defaultdict(list)
    failed = 0
    with open(args.jsonl) as f:
        for line in f:
            row = json.loads(line)
            if row['status'] != 'ok':
                failed += 1
                continue
            c = row['case']
            key = (row['suite'], row.get('event_group'), row.get('validation_version', 1), c['size_kib'], c['pages'],
                   c['mode'], c['where'], c['aggressor'], c['aggressor_kib'])
            groups[key].append(row)
    names = ['suite', 'event_group', 'validation_version', 'size_kib', 'pages', 'mode', 'where',
             'aggressor', 'aggressor_kib', 'n']
    metrics = {'ns_per_load': None, 'cycles_per_load': 'cycles', 'instructions_per_load': 'instructions',
               'l2_requests_per_million': 'l2_cache_req_stat.dc_access_in_l2',
               'l2_hits_per_million': 'l2_cache_req_stat.dc_hit_in_l2',
               'l2_misses_per_million': 'l2_cache_req_stat.ls_rd_blk_c',
               'tlb_walks_per_million': 'ls_l1_d_tlb_miss.all_l2_miss'}
    names += [metric + '_' + stat for metric in metrics for stat in ('min', 'median', 'max')]
    names += [field + '_' + stat for field in ('exposure_ns', 'handshake_ns', 'context_switches') for stat in ('min', 'median', 'max')]
    names += ['l2_misses_total_min', 'l2_misses_total_median', 'l2_misses_total_max']
    names += ['context_switches_any', 'cpu_migrations_any', 'page_faults_any',
              'batch_n', 'batch_ns_per_load_p50', 'batch_ns_per_load_p95', 'batch_ns_per_load_p99']
    out = sys.stdout if args.output == '-' else open(args.output, 'w', newline='')
    try:
        writer = csv.DictWriter(out, fieldnames=names)
        writer.writeheader()
        for key, rows in sorted(groups.items(), key=lambda kv: tuple('' if x is None else x for x in kv[0][:1]) + ((-1 if kv[0][1] is None else kv[0][1]),) + kv[0][2:]):
            result = dict(zip(names[:9], key))
            result['n'] = len(rows)
            for metric, event in metrics.items():
                vals = []
                if metric.endswith('per_million') and rows[0]['case']['mode'] in ('probe', 'short', 'immediate', 'empty'):
                    continue
                for row in rows:
                    value = row['program']['ns'] if event is None else number(row, event)
                    if value is not None and row['program']['loads'] > 0:
                        scale = 1_000_000 if metric.endswith('per_million') else 1
                        vals.append(value * scale / row['program']['loads'])
                if vals:
                    for label, value in zip(('min', 'median', 'max'),
                                            (min(vals), statistics.median(vals), max(vals))):
                        result[metric + '_' + label] = value
            for field in ('exposure_ns', 'handshake_ns', 'context_switches'):
                vals = ([number(row, 'context-switches') for row in rows] if field == 'context_switches'
                        else [row['program'].get(field) for row in rows])
                vals = [v for v in vals if v is not None]
                if vals:
                    for label, value in zip(('min', 'median', 'max'), (min(vals), statistics.median(vals), max(vals))):
                        result[field + '_' + label] = value
            misses = [number(row, 'l2_cache_req_stat.ls_rd_blk_c') for row in rows]
            misses = [v for v in misses if v is not None]
            if misses:
                for label, value in zip(('min', 'median', 'max'),
                                        (min(misses), statistics.median(misses), max(misses))):
                    result['l2_misses_total_' + label] = value
            for event in ('context-switches', 'cpu-migrations', 'page-faults'):
                vals = [number(row, event) for row in rows]
                result[event.replace('-', '_') + '_any'] = any(x > 0 for x in vals if x is not None)
            batches = [v for row in rows for v in batch_values(row)]
            result['batch_n'] = len(batches)
            for label, q, minimum in [('p50', .5, 1), ('p95', .95, 100), ('p99', .99, 1000)]:
                if len(batches) >= minimum:
                    result['batch_ns_per_load_' + label] = quantile(batches, q)
            writer.writerow(result)
    finally:
        if out is not sys.stdout:
            out.close()
    if failed:
        print(f'{failed} failed or contaminated records excluded', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
