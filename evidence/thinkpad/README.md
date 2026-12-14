# ThinkPad measurements, 14 December 2026

The suite CSV files summarize the corresponding gzip-compressed JSON Lines files.
The build manifest records source, runner and executable hashes at run time.
Each record preserves the original perf rows, workload parameters, seed,
topology, environment readings, validation status and program output when
available. The command field was removed to omit local paths. No raw
results have been filtered out. See [the method](../../docs/PHASE2.md)
and [interpretation](../../docs/LEARNINGS.md).

| File stem | Cases | Purpose |
| --- | ---: | --- |
| pilot | 24 failed | Original batch partition failure, no valid counters |
| pilot2 | 40 | Corrected controls |
| capacity | 140 | Zen 5 page comparison |
| counts | 140 | Zen 5c, counters only |
| interference | 1,060 | Full cross-core matrix |
| extra | 80 | Fill sources and prefetches |
| delay | 300 | Empty control and single traversals |
| validation | 24 | Separate three-pass check of the revised measurement procedure |

The host was a Ryzen AI 9 HX PRO 370 with microcode 0xb204041, BIOS
R2XET44W 1.24, Ubuntu kernel 7.0.0-48-generic and GCC 15.2 in Release
mode. It ran on AC with the performance profile. Tuna isolated CPUs
1–3 and 13–15 for each suite. The runner ran on 8–11 and 20–23.
One movable user thread remained eligible on the isolated CPUs at the
initial checks. These results are from an ordinary laptop with boost and
SMT enabled. Only the validation suite uses the revised measurement procedure.
The tables in the guide describe the original runs. Validation version 1
retains noisy but complete cases. Version 2 flags migrations, faults and
more than one context switch and excludes flagged cases from summaries.
The original executables are not included.

Regenerate a summary from the repository root without perf or privileges.

```bash
gzip -dc evidence/thinkpad/interference.jsonl.gz | python3 phase2_summary.py /dev/stdin > /tmp/cacheola-interference.csv
```
