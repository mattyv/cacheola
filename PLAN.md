# Implementation plan

## 1. Qualify the baseline before allocator work

The current harness is a sensitivity check. Select one bare-metal Linux
x86-64 CPU. Prefer a documented i7-9850H if available for the first Slice
comparison. Otherwise qualify L1 independently and leave unsupported levels
disabled. Record model, stepping, microcode, cache sharing and geometry,
kernel, compiler, build flags, page policy, NUMA placement, SMT sibling load,
governor, turbo, prefetch settings, temperature and interrupt activity.
Verify affinity and page residency. Repeat in randomised order over fresh
processes and independent sessions. Preserve failures and raw timing data.

Sweep object count around measured associativity. Compare identical access
traces at fixed and spread offsets on the same pages. Include random, packed,
malloc and mimalloc controls. Add timer overhead and page-fault controls.
In separate matched runs collect validated level-specific PMU misses, cycles,
stalls and dTLB events, recording multiplexing and unsupported events. If
controls fail to separate reproducibly or the counters contradict the
interpretation, resolve the discrepancy before attributing any effect to L1.
Reproduce upstream tests separately on compatible hardware. Record setup,
discovery and validation times independently.

## 2. Validate a usable map

1. In benchmarks/calibration.cpp pin one thread, prefault ordinary pages and
   compare 4× and 8× LLC pools. Track resident bytes, metadata, setup seconds
   and classified lines per second. Keep huge pages a separate experiment.
2. In src/calibration start with the page-offset L1 prediction only where
   geometry permits. Test it empirically. On supported hardware evaluate
   Slice's caller-buffer path and evsets expansion as described in AUDIT.md.
   Use minimal C adapters. Preserve upstream algorithms. Document a measured
   gap before considering replacements.
3. Split pages by seed into discovery, tuning and blind evaluation sets.
   Freeze thresholds before evaluation. Use independent conflict trials
   with disjoint reference lines and matched non-conflict controls. Cross-check
   with validated counters or known mappings when available. Without an
   independent reference report agreement, leaving absolute accuracy open.
   Measure each level separately, including page boundaries and multiple
   offsets per page. Compare group co-membership across reruns since numeric
   labels may permute. Never compare physical identities across new pools.
4. Export pool-relative line, domain, level, group or unknown, confidence and
   mapping epoch. Reject ties, missing evidence and conflicting predictions.
   Invalidate after migration, remap or domain change. Revalidate before commit.
   Hold out fresh pools to check generalisation of the procedure.
5. Report false merges, false splits, abstention, per-group coverage, joint
   coverage and fully known aligned runs for 1, 2, 4, 8 and 64 lines. A high
   line hit rate alone can hide a shortage of contiguous windows.

Provisional engineering gates per enabled level are a 95% upper confidence
bound below 1% for each conditional error rate and at least 95% usable
four-line windows in each of five fresh pools. Use page-clustered uncertainty,
stratify same and different pairs and require sufficient independent groups
to bound rare errors even with zero observed. Report inconclusive evidence
as such. Freeze resource limits and workload-specific window requirements
before qualification. If a level fails, keep it disabled and publish the
coverage and cost. Do not infer LLC success from L1.

## 3. Implement the smallest validated placement model

Start with deterministic tests over synthetic maps. Build one C++23 arena
with a sorted list of free byte ranges and a flat occupancy table per
working set, level and group. Enumerate aligned starts with checked size,
multiplication and end arithmetic. For a nonempty byte range [p,p+n), visit
line floor(p/L) through floor((p+n-1)/L) inclusive. Require virtual contiguity.
A 256-byte object at offset 1 spans five 64-byte lines. Track references per
distinct line so adjacent reservations sharing it consume one way. Reject
unknown mappings at required levels and any group exceeding ways minus
headroom. Choose the feasible start with greatest minimum remaining headroom,
then least fragmentation, then lowest offset. Return explicit failure if none
fits. Compare against exhaustive tiny cases and test overlapping phases,
overalignment, overflow, page crossings and exhaustion. Enable L2 then LLC
only after their independent gates. Track placement time and failure rate.

## 4. Freeze addresses before construction

reserve<T>(count, options) returns an arena-bound ID. Store alignment, extent,
working set, required levels, movable flag and an optional jitter rank.
optimise() first tries one metadata-only move, then chains bounded by depth
and candidate count. Recompute both ranges and occupancy in a trial copy.
Apply all changes together or discard them. Fixed IDs cannot move.
commit() validates and freezes the layout. construct(id) starts lifetimes at
the final address and returns T* or a contiguous array view. Reject early
construction, duplicate construction, stale IDs and all post-commit movement.
Destroy constructed elements in reverse order, including partial arrays on
exceptions. Test rollback by comparing complete snapshots and check pointer
identity through subsequent constructions and teardown boundaries. Keep
metadata off the access path. No live relocation or PMR facade in this phase.

## 5. Try to disprove the benefit

Replay identical mixed working sets and representative order-book updates
against the simple baselines, L1 only, validated joint placement and relocation
on/off. Time individual operations. Report p50, p99, p99.9, p99.99, p99.9
minus p50, memory overhead, setup time, placement failures and PMU data.
Use paired differences with confidence intervals over independent runs.
Predeclare the primary trace, minimum useful p99.9 improvement, allowable
median regression and memory/startup budgets before collecting decision data.
Stop if the best simple baseline matches the new layout within those margins
or costs exceed budget. Preserve negative results.

The jitter rank is inert through these experiments. Later examine critical-path
exposure, miss penalty and variability using counterfactual layouts. Access
frequency alone does not measure jitter. Defer solvers and remapping.
