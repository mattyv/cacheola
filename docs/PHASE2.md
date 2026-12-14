# Reproducing the L2 experiments

These commands target the ThinkPad described in [the research notes](RESEARCH_CONTEXT.md).
The default build stays offline. The new executable runs separately from the
original baseline. The Python runner expects Matt's restricted perf wrapper,
Linux sysfs, named pipes and an x86 processor with the listed AMD events.
It never reserves huge pages or changes CAT, firmware or kernel security settings.

## Check the plan without running a benchmark

```bash
taskset -c 4-11,16-23 cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
taskset -c 4-11,16-23 cmake --build build --target phase2 -j4
taskset -c 4-11,16-23 ctest --test-dir build -R phase2_selftest --output-on-failure
taskset -c 4-11,16-23 python3 -m unittest discover -s tests -p test_phase2.py
python3 phase2_run.py unused --suite pilot --victim 2 --passes 5 --dry-run
```

Check the discovered topology against `lscpu -e=CPU,CORE,CACHE`. On this
machine CPU 2 shares its core with 14 and L3 with CPUs 1 and 3. CPU 4 is
in the smaller L3 domain. The runner selects these relationships from sysfs.
Use a fresh output directory per suite. Each pass changes the shuffle seed
and order of conditions. Each case starts a fresh process and mapping.
The kernel can reuse physical frames between processes.
The CPU 2 timing guard depends on an exact match for the ThinkPad product
name in firmware. Verify affinity manually on a different host or if that
name is unavailable.

## Run one suite at a time

The example assumes AC power, a balanced initial profile with automatic AC
switching, and the existing passwordless Tuna and perf rules. Confirm with
`powerswitch --status` first. The subshell restores the original setup on exit.
After isolation check for remaining user threads on the reserved cores using
the machine's standard isolation check. Discard disturbed runs.

```bash
(
  set -eu
  suite=pilot
  victim=2
  out=results/repeat-$suite
  test ! -e "$out"
  trap 'set +e; sudo -n /usr/bin/tuna include -c 1-3,13-15; powerswitch --performance off; powerswitch --status' EXIT
  powerswitch --performance on
  grep -x performance /sys/firmware/acpi/platform_profile
  grep -x 1 /sys/class/power_supply/AC*/online
  sudo -n /usr/bin/tuna isolate -c 1-3,13-15
  taskset -c 8-11,20-23 python3 phase2_run.py "$out" --suite "$suite" --victim "$victim" --passes 5 --timeout 10
  taskset -c 8-11 python3 phase2_summary.py "$out/results.jsonl" -o "$out/summary.csv"
)
```

| Suite | What changes |
| --- | --- |
| pilot | 512 KiB with an idle machine, arithmetic, random reads and the sibling control |
| capacity | 14 sizes from 16 KiB to 2 MiB on ordinary and transparent huge pages |
| counts | Same sweep with no traversal timing. Set victim to 4 for the compact core |
| interference | 512 and 768 KiB, two measurement methods, four placements and a quiet control |
| extra | Pilot cases with two separate groups for fill sources and prefetching |
| delay | Use 25 passes. Empty, immediate, 100 microsecond and 2 ms controls plus separate-core and sibling streaming |

## How to interpret the files

Each line of `results.jsonl` holds one case, the exact command, setup,
temperature and frequency snapshots, raw event records and program output.
The numeric prefix joins each line to its perf CSV, JSON and diagnostic log.
Inspect failed cases before using the summary. Unavailable events and groups
below 100% reported coverage fail the case. The summary excludes failures.
An empty metric means it was not measured. Counts include user-space work on
the target thread only for the hardware events. Software events include the
handshake with perf, so a context switch can be expected. The current
runner marks migrations, faults and more than one switch as contaminated.
The runner and summarizer return a nonzero status if any case fails or is
contaminated. In that case run the summary command separately to inspect
the remaining cases. The original records retain their original status.

The target follows a shuffled cycle through one pointer per 64-byte line.
Linux must report 2,048 KiB of anonymous huge pages for the aligned 2 MiB
mapping, or zero for ordinary pages with transparent huge pages disabled,
before and after. Warm-up covers at least a million reads. Continuous runs
measure at least another million, rounded to whole traversals. A probe waits
about 2 ms while other threads work, stops them and reads the cycle once.
Exposure includes the wait for workers to finish their current block.
Each worker has its own buffer of the stated size. Two workers using
16 MiB each therefore have a combined footprint of 32 MiB.

The revised benchmark disables transparent huge pages for the worker
buffers. Workers touch every line and perform at least one operation per
line on average before the test. The continuous reader warms again with
the workers active. Stopped workers block while the reader probes.
For a single traversal, `handshake_ns` measures the delay from requesting
counter activation through receipt of the acknowledgement. The exposure
timer begins after each active worker has completed its first work block,
so it excludes that initial block. The revised pilot recorded 38.5 / 46.7 /
95.5 microseconds minimum / median / maximum for the handshake across
12 probes. While blocked, the reader could enter a deep idle state that
disturbs L2. We did not measure idle-state transitions. The delay alone
does not prove that the handshake caused misses.

The two control messages and timer calls contribute to counts. Probe results
are particularly sensitive to that overhead, scheduling and displacement
caused by the probe itself. The miss event counts requests, not unique lines.
Read the raw batch durations alongside their load counts. Percentiles describe
batch averages. Five continuous passes give 160 batches per condition, enough
for the reported p95 but below the 1,000-batch cutoff for p99.
Elapsed time uses a monotonic clock. Core cycles come from the hardware.
Frequency snapshots are not measurements of average frequency during a batch.

The primary events count cycles, instructions, L2 data requests, L2 data
request misses and translation walks. A translation can miss the first
translation cache and still avoid a walk. The separate source counters
include same-domain cache, other-domain cache and local memory fills.
The two prefetch events cover L2 hardware prefetches that missed L2 and
either hit or missed L3. Interpret these according to the local perf event
descriptions. They do not identify directory evictions. Do not subtract
counts from independent runs as though they described the same reads.

## Evidence from the ThinkPad

The [portable evidence](../evidence/thinkpad/README.md) includes raw
counter records and summaries. The local archive `results/phase2-evidence.zip`
also includes setup logs and the original command paths. The first pilot
failed before measurement due to a division by zero in batch sizing. Its
24 failed cases are retained separately in the archive under `phase2-pilot`.
The corrected pilot is `phase2-pilot2`. The other directories use suite names.

**Historical measurement limits.** The recorded continuous tests started
after just one active block of 4,096 operations per worker. Large random
buffers may have been barely sampled. They test short bursts of activity.
The worker buffers used the system page policy. In a probe the stopped
sibling spun on a pause instruction, so its elapsed time is confounded.
The delay between stopping the workers and receiving the counter start
acknowledgement was not recorded. Even the immediate probe had this delay.
Treat probe counts as totals for one traversal. Do not extrapolate them
to a million reads or equate them with the number of lines missing before
the probe. The two additional event groups always ran in the same order.

Five passes of each suite and 25 of the delay checks yielded 1,760 valid
cases. All groups reported 100% coverage. None recorded migrations or faults
in the measurement window. The typical run recorded one context switch.
Ten recorded two, including six on the compact core. All runs were retained.
The CPU temperature sensor ranged from 63.9 to 77.3 °C in the interference
sweep. The isolation check found one user thread still allowed on the
isolated CPUs. CPU 4 was outside the isolated set. Its results are counts only.

For the separate-core comparison, pair each condition with the quiet case
at the same size, mode and pass. Compare misses divided by actual loads.
There are two sizes, two modes, three placements and thirteen kinds of work
per placement. The thirteen comprise arithmetic plus three memory access
patterns at four sizes. Sequential reads and writes advance one cache line
per step. Random reads sample addresses with replacement. A nominal 32 MiB
buffer does not imply the worker touched every line during a short trial.

In the second extra event group, data hits plus data misses equalled data
requests in all 40 cases. With a 512 KiB continuous reader, the median
same-domain fills were 427 quiet, 322 with random reads on a separate core
and 12,446 with random reads on the sibling. In the other event group the
corresponding medians for L2 hardware prefetch misses served by L3 were
181, 94 and 4,576. This is a consistency check on the event descriptions,
not direct evidence about coherence. No instruction-based sampling was
needed to distinguish the shared-core control. A processor-specific audit of
the event definitions remains open before drawing finer conclusions.
