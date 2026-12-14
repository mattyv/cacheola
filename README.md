# Cacheola

Can empirically measured cache conflicts guide C++ object placement well enough
to improve tail latency over a simple aligned arena? This repository starts
with a reproducible comparison and source audit. There is no allocator yet.

[Why four kilobytes can strain a 48 KiB cache](docs/LEARNINGS.md)
explains the experiment, its results and the questions still open.

For the L2 capacity and cross-core tests, see the
[Phase 2 reproduction guide](docs/PHASE2.md).

## Run the baseline

Use Linux x86-64 with 4 KiB pages, 64-byte lines, GCC 14 or compatible C++23
compiler, CMake 3.24+, Bash, util-linux and Python 3 for CSV summaries.
From the repository root, run

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
mkdir -p results
bash run.sh results/first
```

The default build is offline. For the sixth comparison and separate compile
checks, use Git and a fresh build directory. CMake FetchContent uses the
commits in [sources.lock](sources.lock). Only the enabled dependencies build.

```sh
cmake -S . -B build-full -DCMAKE_BUILD_TYPE=Release \
  -DCACHEOLA_MIMALLOC=ON -DCACHEOLA_AUDIT=ON
cmake --build build-full -j
ctest --test-dir build-full --output-on-failure
bash run.sh results/full build-full
```

For offline builds supply absolute pinned checkout paths with
`-DFETCHCONTENT_SOURCE_DIR_<NAME>=...` for MIMALLOC, EVSETS, SLICE and TLSF.
Initialise the pinned lib/AssemblyLine submodule in SLICE. CMake trusts local
overrides, so verify revisions first. The audit targets compile in isolation.
Their Intel fixture is for link checks only. No discovery code runs in tests.

## Interpret the measurements

Each process pins itself via taskset to the first allowed CPU (override with
CPU). Five seeds each exercise 8, 12, 16 and 24 contiguous 256-byte objects
in separate processes. Objects may be separated by gaps. Each contains four
linked nodes spaced 64 bytes apart. One shuffled dependent traversal visits
every node, using the same order across layouts. Each timed batch covers
32 laps after 100 warm-up batches. Layout order varies by seed.

* **same**, **spread** and **random** use the same prefaulted pages. Only the
  object offsets change. The first repeats offset zero, the second cycles
  through 16 disjoint offsets, and the third samples those offsets with replacement.
* **packed** uses consecutive aligned blocks. **malloc** uses native alignment.
  Optional **mimalloc** uses mi_malloc_aligned with 64-byte alignment and no
  global override. These comparisons change page density or alignment too.

The output folder must be new. Keep environment.txt and raw.csv together.
The PMU probe only checks access. No counts are collected. summary.csv uses
nearest-rank batch durations in ns and leaves quantiles blank when fewer than
100 observations are expected beyond them. SAMPLES defaults to 2000 per case.
Use at least 1000000 for p99.99 and budget disk space for 120 million rows
with all comparisons. Batches smooth individual outliers. Neither a batch
percentile nor a per-load average estimates application tail latency.

See [source audit](AUDIT.md) and [implementation plan](PLAN.md).

For the current stopping point, test commands and contract proposals, see the [desktop handoff](HANDOFF.md).
