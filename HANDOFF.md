# Desktop handoff

## Start here on the tuned machine

Read the [findings](docs/LEARNINGS.md#can-another-core-displace-the-data),
[run instructions](docs/PHASE2.md) and [saved data](evidence/thinkpad/README.md).
These supersede the original virtual-machine status below. Cacheola is
an independent cache experiment. The allocator remains deferred.

The ThinkPad showed repeatable interference between hardware threads
sharing L2. Separate physical cores did not consistently increase misses.
Even the immediate single traversal had substantial misses. Resolve the
measurement disturbance before investigating coherence or changing CAT.

1. Recheck topology, cache geometry, access to counters and event definitions.
   Replace the laptop-specific CPU choices and perf launcher for the new host.
   Verify isolation, including the sibling. Keep housekeeping off both.
2. Compare the existing external perf handshake with in-process counter
   reads around the same quiet, warmed traversal. The latter is still to
   be implemented. Open counters before warm-up. Measure empty boundaries,
   then a small random sample and a full traversal. Keep latency secondary.
3. Record per-core interrupts, soft interrupts, switches, migrations and
   faults around each trial. A context-switch count alone misses interrupts.
   Compare immediate, 100 microsecond and 2 ms controls. Preserve noisy
   results separately. Repeat the sibling control before adding other cores.
4. Only pursue address-dependent interference if a separate core produces
   excess misses above the matched control across independent runs.

No BIOS, cache allocation or kernel security changes were made on the laptop.

Cacheola is still a research experiment. Start with the [source audit](AUDIT.md)
and [qualification plan](PLAN.md). The [baseline](README.md) runs independently
of the optional tests and research libraries. The allocator does not exist yet.

## Earlier virtual-machine findings

* The initial virtualised run separated deliberately conflicting offsets from
  spread offsets above reported L1 associativity. Simple packed and malloc
  controls were competitive. Hardware counters were unavailable. This is a
  sensitivity check only. Mapping accuracy and application jitter remain open.
* For each new target, record topology, isolation, page policy and counter
  access first. Reproduce the upstream experiments only on matching hardware.
  Reuse audited C/C++ and
  avoid adding a replacement mapping algorithm until a gap is demonstrated.
* The initial regression was reproducible with a pinned process running
  `baseline 1x 1 0`. It accepted a malformed count. The parser now requires
  complete unsigned decimal fields in range. The optional GoogleTest cases
  and FuzzTest round-trip property cover this first piece of work.
* The full unit suite is outstanding. Continue in small steps. Next specify
  the benchmark's layout bounds, trace permutation, single-cycle traversal
  and result schema. Add tests for missing/duplicate records, invalid
  durations and percentile cutoffs. Verify release checks survive Python
  optimisation. Keep timing thresholds out of correctness tests.

## Test workflow

Use C++23 and CMake for all compiled dependencies. The default build stays
offline. Test builds use Git and network access on first configure.
FuzzTest brings GoogleTest, Abseil, RE2 and an ANTLR runtime archive through
CMake. The Git revisions are in sources.lock. FuzzTest pins the ANTLR archive.
Use separate build trees for compilers and instrumentation.

```sh
cmake -S . -B build-test -DCACHEOLA_TESTS=ON
cmake --build build-test --target baseline cacheola_tests -j4
ctest --test-dir build-test --output-on-failure

CC=clang CXX=clang++ cmake -S . -B build-fuzz \
  -DCACHEOLA_TESTS=ON -DFUZZTEST_FUZZING_MODE=ON
cmake --build build-fuzz --target baseline cacheola_tests -j4
build-fuzz/tests/cacheola_tests --fuzz=Arguments.RoundTripsValidInputs --fuzz_for=10s
```

CTest runs bounded property checks. The Clang fuzzing configuration adds
coverage feedback and AddressSanitizer. Never compare instrumented timings
to the release benchmark. Preserve minimal failing inputs as regression tests.

## Contracts before implementation

Specify preconditions, success guarantees, failure behaviour and invariants.
Write a deterministic failing case and a property, observe the failure,
implement the smallest fix and refactor while green. Use GoogleTest and
Google FuzzTest. Keep essential input and safety checks in release builds.
Use assertions for internal assumptions and expensive independent validation
in test or fuzz builds. Avoid duplicating production logic in the oracle.

| Future operation | Required state | Check after the operation |
|---|---|---|
| Characterise | Owned, prefaulted, unconstructed storage in a known domain | Map each line per level or record unknown. A tie or no evidence cannot silently win. |
| Reserve | Mutable arena, valid size and alignment, checked arithmetic | Unique ID, no exposed pointer. A pending reservation may lack an offset. |
| Place | Valid reservation and current map | One aligned, contiguous virtual range within the pool. Check all touched lines including partial boundaries. |
| Relocate | Mutable layout and movable IDs | Preserve IDs, sizes, alignment and fixed offsets. Apply the entire move chain or restore the logical snapshot. |
| Commit | All reservations placed and revalidated | Freeze offsets. Reject further movement and new reservations. |
| Construct | Committed, matching, unconstructed ID | Return stable typed addresses. Unwind partially constructed arrays safely on failure. |

For future stateful fuzzing generate both legal and rejected sequences.
After each step independently enumerate byte intervals and distinct live
lines per working set, level and group. Verify no overlap or out-of-bounds
placement, count shared lines once, reject unknown required mappings and
check the ways-minus-headroom budget. Compare against the production
occupancy table. Snapshot logical state before transactions to verify rollback.
Check pointer identity across later constructions. The model cannot validate
hardware predictions. Measure false merges, false splits, abstention, repeatability,
startup cost and usable contiguous runs separately on held-out data.

Keep jitter rank as inert metadata until the basic placement experiments are
complete. Its future meaning is contribution to critical-path latency variation.
Do not infer it from access frequency alone.
