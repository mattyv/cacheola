#!/usr/bin/env python3
"""Run phase 2 cases; isolation and power setup are the caller's responsibility."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import random
import signal
import subprocess
import sys
import tempfile

SYS = Path('/sys/devices/system/cpu')
PERF = '/usr/local/lib/perf-users/perf'
BASE_EVENTS = ('{cycles:u,instructions:u,l2_cache_req_stat.dc_access_in_l2:u,'
               'l2_cache_req_stat.ls_rd_blk_c:u,'
               'ls_l1_d_tlb_miss.all_l2_miss:u}')
COUNT_EVENTS = ('{instructions:u,l2_cache_req_stat.dc_access_in_l2:u,'
                'l2_cache_req_stat.dc_hit_in_l2:u,l2_cache_req_stat.ls_rd_blk_c:u,'
                'ls_l1_d_tlb_miss.all_l2_miss:u}')
EXTRA_EVENTS = (
    ('{l2_fill_rsp_src.local_ccx:u,l2_fill_rsp_src.near_cache:u,'
     'l2_fill_rsp_src.dram_io_near:u,ls_dmnd_fills_from_sys.local_l2:u,'
     'l2_cache_req_stat.ls_rd_blk_c:u}'),
    ('{l2_pf_miss_l2_hit_l3.l2_hwpf:u,l2_pf_miss_l2_l3.l2_hwpf:u,'
     'l2_cache_req_stat.dc_hit_in_l2:u,l2_cache_req_stat.ls_rd_blk_c:u,'
     'l2_cache_req_stat.dc_access_in_l2:u}'))


def cpulist(s):
    result = set()
    for item in s.strip().split(','):
        a, sep, b = item.partition('-')
        result.update(range(int(a), int(b if sep else a) + 1))
    return result


def read(path):
    return Path(path).read_text().strip()


def cache(cpu):
    for index in (SYS / f'cpu{cpu}/cache').glob('index*'):
        if read(index / 'level') == '3':
            size = read(index / 'size')
            if not size.endswith('K'):
                raise ValueError(f'unexpected L3 size {size}')
            return cpulist(read(index / 'shared_cpu_list')), int(size[:-1])
    raise ValueError(f'CPU {cpu} has no L3')


def topology(victim):
    online = cpulist(read(SYS / 'online'))
    siblings = cpulist(read(SYS / f'cpu{victim}/topology/thread_siblings_list')) & online
    domain, l3 = cache(victim)
    domain &= online
    same = sorted(domain - siblings)
    other = sorted(online - domain)
    if not same or not other or len(siblings - {victim}) != 1:
        raise ValueError('required sibling, same L3 and other L3 CPUs unavailable')
    # Use one logical CPU per physical core for the multi-aggressor case.
    physical = []
    used = set(siblings)
    for cpu in same:
        if cpu not in used:
            physical.append(cpu)
            used |= cpulist(read(SYS / f'cpu{cpu}/topology/thread_siblings_list'))
    if len(physical) < 2:
        raise ValueError('two other physical cores in victim L3 are required')
    same_cpu = physical[-1]
    multi = physical[-2:]
    other_cpu = other[0]
    return {'victim': victim, 'sibling': next(iter(siblings - {victim})),
            'same': same_cpu, 'other': other_cpu, 'multi': multi,
            'victim_l3_kib': l3, 'other_l3_kib': cache(other_cpu)[1],
            'victim_domain': sorted(domain)}


def case(size, pages, mode, where='idle', kind='idle', agg=0):
    return dict(size_kib=size, pages=pages, mode=mode, where=where,
                aggressor=kind, aggressor_kib=agg)


def cases(suite, topo):
    if suite == 'delay':
        return ([case(size, 'thp', mode) for size in (512, 768)
                 for mode in ('immediate', 'short', 'probe', 'empty')] +
                [case(size, 'thp', 'probe', where, 'seq', 32768)
                 for size in (512, 768) for where in ('same', 'sibling')])
    if suite == 'pilot':
        return [case(512, 'thp', mode, where, kind, 1024 if kind != 'idle' else 0)
                for mode in ('continuous', 'probe') for where, kind in
                (('idle', 'idle'), ('same', 'compute'), ('same', 'random'),
                 ('sibling', 'random'))]
    if suite == 'extra':
        return [case(512, 'thp', mode, where, kind, 1024 if kind != 'idle' else 0)
                for mode in ('continuous', 'probe') for where, kind in
                (('idle', 'idle'), ('same', 'compute'), ('same', 'random'),
                 ('sibling', 'random'))]
    capacity = [case(s, pages, 'continuous') for s in
           (16, 32, 48, 64, 128, 256, 512, 768, 896, 960, 1024, 1280, 1536, 2048)
           for pages in ('thp', 'small')]
    if suite == 'capacity':
        return capacity
    if suite == 'counts':
        return [case(c['size_kib'], c['pages'], 'counts') for c in capacity]
    out = capacity if suite == 'full' else []
    for s in (512, 768):
        for mode in ('continuous', 'probe'):
            out.append(case(s, 'thp', mode))
            for where in ('same', 'other', 'multi', 'sibling'):
                domain_size = topo['other_l3_kib'] if where == 'other' else topo['victim_l3_kib']
                for kind in ('compute', 'random', 'seq', 'write'):
                    sizes = [1024] if kind == 'compute' else sorted({32, 1024, domain_size, 32768})
                    for size in sizes:
                        out.append(case(s, 'thp', mode, where, kind, size))
    return out


def environment(topo):
    result = {}
    for name, pattern in [('temperature_millicelsius', '/sys/class/thermal/thermal_zone*/temp'),
                          ('hwmon_temperature_millicelsius', '/sys/class/hwmon/hwmon*/temp1_input'),
                          ('frequency_khz', str(SYS / f"cpu{topo['victim']}/cpufreq/scaling_cur_freq")),
                          ('max_frequency_khz', str(SYS / f"cpu{topo['victim']}/cpufreq/scaling_max_freq"))]:
        from glob import glob
        result[name] = {}
        for path in glob(pattern):
            try:
                result[name][path] = int(read(path))
            except (OSError, ValueError):
                pass
    result['allowed_cpus'] = sorted(os.sched_getaffinity(0))
    try:
        result['platform_profile'] = read('/sys/firmware/acpi/platform_profile')
    except OSError:
        result['platform_profile'] = None
    return result


def counters(path):
    result = []
    if path.exists():
        for line in path.read_text().splitlines():
            if line.startswith('#') or not line.strip():
                continue
            fields = line.split(',')
            if len(fields) >= 3:
                result.append({'value': fields[0].strip(), 'unit': fields[1].strip(),
                               'event': fields[2].strip(), 'raw': line})
    return result


def check_counters(rows):
    if len(rows) < 8:
        raise ValueError(f'expected at least 8 counters, got {len(rows)}')
    for row in rows:
        fields = row['raw'].split(',')
        if row['value'].startswith('<'):
            raise ValueError(f"counter unavailable: {row['event']}")
        if len(fields) < 5 or not fields[4].strip():
            raise ValueError(f"missing counter coverage: {row['event']}")
        try:
            coverage = float(fields[4].strip())
        except ValueError:
            raise ValueError(f"invalid counter coverage: {row['event']}")
        if coverage < 100.0:
            raise ValueError(f"counter coverage below 100%: {row['event']} {coverage}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('out', type=Path)
    parser.add_argument('--suite', choices=('pilot', 'full', 'capacity', 'interference', 'extra', 'counts', 'delay'), required=True)
    parser.add_argument('--victim', type=int, default=2, help='benchmark CPU (on this ThinkPad, timed suites require CPU 2)')
    parser.add_argument('--passes', type=int, default=5)
    parser.add_argument('--timeout', type=float, default=120)
    parser.add_argument('--seed', type=int, default=42)
    parser.add_argument('--dry-run', action='store_true')
    args = parser.parse_args()
    if args.passes < 1 or args.timeout <= 0:
        parser.error('passes and timeout must be positive')
    topo = topology(args.victim)
    plan = []
    rng = random.Random(args.seed)
    for pass_no in range(1, args.passes + 1):
        group = cases(args.suite, topo)
        rng.shuffle(group)
        for item in group:
            event_groups = [0, 1] if args.suite == 'extra' else [None]
            rng.shuffle(event_groups)
            plan.extend((pass_no, item, event_group) for event_group in event_groups)
    if args.dry_run:
        print(json.dumps({'topology': topo, 'count': len(plan),
                          'cases': [{'pass': p, 'event_group': g, **c} for p, c, g in plan]}, indent=2))
        return 0
    binary = Path(__file__).resolve().parent / 'build/phase2'
    if not binary.is_file() or not os.access(binary, os.X_OK):
        raise ValueError(f'executable unavailable: {binary}')
    cachefile = binary.parent / 'CMakeCache.txt'
    build_lines = read(cachefile).splitlines()
    build_type = next((x.partition('=')[2] for x in build_lines if x.startswith('CMAKE_BUILD_TYPE:STRING=')), '')
    if build_type != 'Release':
        raise ValueError(f'Release build required, got {build_type!r}')
    binary_sha256 = hashlib.sha256(binary.read_bytes()).hexdigest()
    try:
        thinkpad = read('/sys/class/dmi/id/product_version') == 'ThinkPad P14s Gen 6 AMD'
    except OSError:
        thinkpad = False
    allowed = os.sched_getaffinity(0)
    if args.suite != 'counts' and thinkpad:
        if args.victim != 2:
            raise ValueError('timed runs on this ThinkPad require victim CPU 2')
        if allowed & {1, 2, 3, 13, 14, 15, topo['other']}:
            raise ValueError('runner affinity overlaps isolated or other-domain CPUs; pin it to CPUs 8-11')
    args.out.mkdir(parents=True, exist_ok=True)
    results = args.out / 'results.jsonl'
    if results.exists():
        raise FileExistsError(f'{results} already exists; use a fresh output directory')
    failures = 0
    with results.open('x') as log, tempfile.TemporaryDirectory(prefix='phase2-') as temp:
        for index, (pass_no, c, event_group) in enumerate(plan, 1):
            prefix = args.out / f'{index:05d}'
            perf_file = Path(str(prefix) + '.perf.csv').resolve()
            json_file = Path(str(prefix) + '.json').resolve()
            stderr_file = Path(str(prefix) + '.stderr').resolve()
            ctl, ack = Path(temp) / 'ctl', Path(temp) / 'ack'
            for path in (ctl, ack):
                if path.exists(): path.unlink()
                os.mkfifo(path)
            cpus = '-' if c['where'] == 'idle' else ','.join(map(str,
                    topo['multi'] if c['where'] == 'multi' else [topo[c['where']]]))
            command = ['sudo', '-n', '-u', 'matt', '-g', 'perf_users', PERF, 'stat',
                       '--no-inherit', '-D', '-1', '--control', f'fifo:{ctl},{ack}',
                       '-x,', '-o', str(perf_file), '-e', EXTRA_EVENTS[event_group] if event_group is not None else COUNT_EVENTS if args.suite == 'counts' else BASE_EVENTS,
                       '-e', 'context-switches,cpu-migrations,page-faults', '--',
                       str(binary), str(args.victim),
                       str(c['size_kib']), c['pages'], str(args.seed + pass_no), c['mode'], cpus,
                       c['aggressor'], str(c['aggressor_kib']), str(ctl), str(ack), str(json_file)]
            record = {'index': index, 'pass': pass_no, 'suite': args.suite,
                      'case': c, 'seed': args.seed + pass_no, 'event_group': event_group, 'topology': topo, 'environment': environment(topo),
                      'command': command, 'binary_sha256': binary_sha256, 'build_type': build_type, 'validation_version': 2, 'status': 'ok'}
            try:
                with stderr_file.open('wb') as err:
                    process = subprocess.Popen(command, stdout=subprocess.DEVNULL, stderr=err,
                                               start_new_session=True)
                    try:
                        code = process.wait(timeout=args.timeout)
                    except subprocess.TimeoutExpired:
                        os.killpg(process.pid, signal.SIGTERM)
                        try:
                            process.wait(timeout=3)
                        except subprocess.TimeoutExpired:
                            pass
                        try:
                            os.killpg(process.pid, signal.SIGKILL)
                        except ProcessLookupError:
                            pass
                        process.wait()
                        raise
                record['returncode'] = code
                if code != 0:
                    raise RuntimeError(f'process returned {code}')
                record['program'] = json.loads(json_file.read_text())
                program = record['program']
                if program['victim_cpu'] != args.victim or program['aggressor_cpus'] != ([] if cpus == '-' else [int(x) for x in cpus.split(',')]):
                    raise ValueError('program CPU assignment does not match case')
                if c['mode'] == 'empty':
                    if program['loads'] != 0 or program['batches_ns']:
                        raise ValueError('empty mode measured loads or batches')
                elif program['loads'] <= 0:
                    raise ValueError('non-empty mode reported no loads')
                if c['mode'] in ('immediate', 'short', 'probe') and program['loads'] != c['size_kib'] * 1024 // 64:
                    raise ValueError('single-lap mode reported unexpected loads')
                if c['mode'] != 'counts' and 'batch_loads' in program and (len(program['batch_loads']) != len(program['batches_ns']) or sum(program['batch_loads']) != program['loads']):
                    raise ValueError('batch loads do not match total')
                if c['aggressor'] != 'idle' and (len(program['agg_progress']) != len(program['aggressor_cpus']) or any(x <= 0 for x in program['agg_progress'])):
                    raise ValueError('aggressor reported no progress')
                record['counters'] = counters(perf_file)
                check_counters(record['counters'])
                counts = {r['event'].removesuffix(':u'): float(r['value']) for r in record['counters']}
                dirty = {name: counts.get(name) for name, limit in [('context-switches', 1), ('cpu-migrations', 0), ('page-faults', 0)] if counts.get(name, 0) > limit}
                if dirty:
                    record['status'] = 'contaminated'
                    record['contamination'] = dirty
                    failures += 1
            except (OSError, ValueError, KeyError, TypeError, subprocess.TimeoutExpired, RuntimeError) as exc:
                record['status'], record['error'] = 'failed', str(exc)
                record['counters'] = counters(perf_file)
                failures += 1
            log.write(json.dumps(record, sort_keys=True) + '\n')
            log.flush()
            print(f"{index}/{len(plan)} {record['status']}", flush=True)
            if record.get('error', '').startswith('Command ') and 'timed out' in record['error']:
                print('timeout: aborting suite', file=sys.stderr)
                break
    return 1 if failures else 0


if __name__ == '__main__':
    try:
        sys.exit(main())
    except (OSError, ValueError) as exc:
        print(f'phase2_run: {exc}', file=sys.stderr)
        sys.exit(2)
