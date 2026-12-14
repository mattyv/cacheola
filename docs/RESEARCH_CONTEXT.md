# Research context — 2026-12-14

**Current status.** The [Phase 2 results](LEARNINGS.md#can-another-core-displace-the-data)
and [tuned-machine handoff](../HANDOFF.md#start-here-on-the-tuned-machine)
supersede the proposed sequence below. Check measurement disturbance first.
Keep CAT and snoop-filter mapping deferred.

This supplements README.md, AUDIT.md, PLAN.md and HANDOFF.md. Preserve existing baseline and tests. The project is Cacheola (NAS project alias cachealloc). The immediate objective is experimental qualification, not allocator implementation.

## Target: current physical laptop

From user-provided Linux diagnostics collected 2026-12-14:
- ThinkPad P14s Gen 6 AMD; Ryzen AI 9 HX PRO 370 (family 26 / 0x1a, model 36 / 0x24, stepping 0).
- Linux 7.0.0-48-generic x86-64, one socket and NUMA node, 12 cores / 24 threads, SMT and boost enabled.
- 48-bit physical and virtual addresses, 64-byte cache lines.
- L1D: 48 KiB/core, 12 ways, 64 sets; L1I: 32 KiB/core, 8 ways, 64 sets.
- Unified L2: 1 MiB/core, 16 ways, 1024 sets.
- L3: 24 MiB aggregate, two cache instances; lscpu -C displays 16 MiB for one instance, 16 ways, 16384 sets. Do not treat total as per-core capacity or assume identical domains; enumerate per-CPU sysfs geometry and sharing masks.
- Flags include cat_l3, cdp_l3, mba, rdt_a, cqm_llc, cqm_occup_llc, IBS, perfmon_v2, pdpe1gb, constant_tsc, nonstop_tsc, rdtscp.
- perf_event_paranoid=4. resctrl filesystem supported but directory empty (verify mount). Explicit HugeTLB pool zero; default huge page size 2048 KiB; 1 GiB CPU page support does not guarantee allocation availability.
- PMU devices include cpu, ibs_op, ibs_fetch; no explicit AMD L3/data-fabric PMU device visible in supplied listing. Do not infer usability from perf list metric names. No direct probe-filter eviction event identified.
- See the hardware results and revised research priority below. CPUs 0–3 and 12–15 share 16 MiB of L3. CPUs 4–11 and 16–23 share a separate 8 MiB L3.

Collect missing read-only information:
```sh
lscpu -e=CPU,CORE,SOCKET,NODE,CACHE
for d in /sys/devices/system/cpu/cpu[0-9]*/cache/index*; do
  printf '%s ' "$d"
  for f in level type size ways_of_associativity number_of_sets shared_cpu_list; do
    printf '%s=%s ' "$f" "$(cat "$d/$f")"
  done
  printf '\n'
done
cat /sys/kernel/mm/transparent_hugepage/enabled
findmnt -t resctrl
ls /sys/kernel/mm/hugepages
grep -E 'Huge|MemAvailable' /proc/meminfo
cat /proc/sys/kernel/perf_event_paranoid
```
Record microcode, BIOS version, compiler, affinity, governor, power source, temperature and SMT sibling load. Don't change BIOS, MSRs, kernel security settings, system-wide CAT or CPU isolation automatically. Use a narrowly scoped privileged perf invocation if necessary and approved; test counter access first. Explicit huge-page reservation may require administrator setup; document original settings and cleanup, never silently fall back while labeling memory physically contiguous.

## Revised hypothesis and prior art

First attempt to invalidate the need for elaborate calibration and placement. Under conventional indexing, a contiguous aligned cache-sized region distributes evenly across sets. That is a hypothesis for this CPU, not a universal fact; L2 is unified, so code and incidental traffic consume space too. Large pages guarantee physical contiguity within each successfully allocated explicit page, not across independent pages. AMD L3 victim behavior and sharing mean L1/L2/L3 simultaneous residency cannot be assumed.

Research leads to verify against primary sources and actual code:
- John McCalpin, HPL and DGEMM Performance Variability on the Xeon Platinum 8160 Processor (SC18): https://tonoi.co.jp/legacy/sc18/includes/files/pap421s4-file1.pdf . Physical placement and shared snoop-filter conflicts were implicated in rare slowdowns; 1 GiB pages mitigated the observed benchmark problem, but not a universal cure.
- https://github.com/jdmccalpin/SKX-SF-Conflicts : C experiments on Intel Xeon with huge pages, offsets and L2/coherence events. Read and audit before borrowing; not directly portable to this AMD CPU.
- https://github.com/jdmccalpin/Intel_Address_Hash : Intel-specific physical address mapping; investigate on a matching future server only.
- https://github.com/andreas-abel/nanoBench/tree/master/tools/CacheAnalyzer and https://uops.info/cache.html : prior art for cache geometry, replacement and controlled measurements. Check CPU support and privileged requirements before using; avoid kernel module initially.
- Existing pinned evsets/Slice-Slice-Baby audit remains authoritative for current integrations. Do not assume Intel slice models or thresholds work on AMD.
- https://docs.kernel.org/filesystems/resctrl.html#cache-pseudo-locking : CAT allocation masks and pseudo-locking are distinct from permanent hardware locking. Intel demonstrations of zero measured misses are workload/platform-specific. See the revised L3 research priority below.
- AMD EPYC server BIOS controls for periodic directory rinse and probe filter organization are research leads, not established capabilities of this mobile CPU. Do not infer directory geometry or availability from Xeon or EPYC literature.
- Coherence tracking resources can introduce private-cache invalidations even across unrelated physical addresses on some documented Intel systems. Whether a comparable mechanism causes measurable interference here is open. Cross-core latency or L2 misses alone do not prove probe-filter eviction.

## Proposed residency baseline for comparison

Extend current C++23/CMake harness rather than start another project. Read source and tests first. Add a separate benchmark and runner if needed; maintain default offline build. Reuse available code, no new heavy dependencies.

1. Compare explicit 2 MiB HugeTLB mappings with normal 4 KiB mappings (MADV_NOHUGEPAGE for the latter; optionally verified THP separately). Prefault, initialize, report actual backing and errors. A single explicit huge page suffices for the initial L2 sweep. Do not claim a multi-page pool is physically contiguous.
2. Pin to one allowed physical core, discover SMT sibling and L3 domain. Repeat on a core in the other domain. Do not guess CPU IDs. Keep environment unchanged across paired cases.
3. Sweep footprints 16, 32, 40, 48, 64, 128, 256, 512, 768, 896, 960, 1024, 1088, 1280, 1536, 2048 KiB. Each 64-byte line contains one node. Construct a reproducible single-cycle permutation (all nodes visited exactly once) outside timed section. Compare sequential and randomized dependent traversal of identical footprints. Warm up outside measurement; ensure loads not optimized away; check assembly, final pointer and iteration count. No allocation, RNG, logging or per-load syscall in hot loop.
4. Measure repeated warmed traversals, actual accesses and duration. Keep batch latency explicitly distinct from individual operation latency. Record median, tail quantiles only with sufficient samples, PMU counts and run-to-run uncertainty. Repeat over seeds, offsets (where footprint fits), independent page allocations, and sessions. Use balanced/randomized condition order. Preserve raw CSV and metadata.
5. Measure L2 demand-related request/miss events in the warmed region, preferably grouped and enabled only after setup (perf_event_open or existing wrapper). Candidate names from actual perf list: l2_cache_req_stat.dc_access_in_l2, l2_cache_req_stat.dc_hit_in_l2, l2_cache_req_stat.ls_rd_blk_c, l2_cache_req_stat.ic_dc_miss_in_l2, l2_fill_rsp_src.local_ccx, l2_fill_rsp_src.near_cache, l2_fill_rsp_src.dram_io_near, ls_dmnd_fills_from_sys.local_l2, ls_l1_d_tlb_miss.all_l2_miss, l2_pf_miss_l2_hit_l3.l2_hwpf, l2_pf_miss_l2_l3.l2_hwpf. Verify event semantics against correct AMD documentation; request categories may include non-demand traffic and should not be treated as retired loads. Record cycles, instructions, migrations, context switches and faults. Record time enabled/running and reject or flag multiplexed/unavailable counts. Use IBS separately if supported and necessary. Smoke test perf before adding instrumentation:
```sh
sudo perf stat -e cycles:u,instructions:u,l2_cache_req_stat.dc_access_in_l2:u,l2_cache_req_stat.ls_rd_blk_c:u -- taskset -c 0 true
```
CPU 0 is only an illustrative smoke-test choice; choose an allowed CPU. This command measures startup, not steady-state residency. Do not run unreviewed third-party code as root.
6. Include existing same/spread/packed controls and compare against contiguous arena; confirm deliberately conflicting versus spread cases separate. If near-capacity huge-page traversal has near-zero warmed L2 misses, treat simple arena as strongest baseline and avoid adding unnecessary mapping logic. If misses appear below capacity, first investigate instruction footprint, OS, prefetch, SMT, TLB and page placement before attributing to indexing.
7. Next run disjoint read-only working sets on separate physical cores: quiet baseline, same L3 domain, different L3 domain, SMT sibling as explicit positive control. Match footprints, workload and elapsed exposure; vary offsets and background working-set size. Only benchmark owned memory. Compare target L2 misses and latency with matched controls, not just bandwidth. Repeat and record thermal/frequency effects. An observed increase is interference evidence, not proof of snoop-filter conflicts. Do not infer AMD probe-filter mapping absent direct evidence.

## Decision gates

Deliver runnable experiment, unit/property tests for bounds and single-cycle trace, setup/cleanup instructions, raw schema and documented interpretation before any allocator work. Keep negative/inconclusive results. If simple contiguous arenas are sufficient for intended working sets, reduce scope. Otherwise characterize only unresolved contention resources and independently validate mappings. Existing PLAN.md qualification requirements still apply. Do not rewrite upstream discovery algorithms without a measured need.

Longer-term design remains: multi-line footprint, pre-commit relocation, stable C++ pointers, rank by likely jitter exposure rather than hotness (deferred). Consider cplusp as optional development/CI proof tool for integer-offset layout validator and mathematical placement core, not hardware model; do not extend cplusp during MVP or weaken contracts to force proofs. No runtime dependency. See https://github.com/mattyv/cplusp and its soundness register.

## Evidence from the ThinkPad and revised research priority

The immediate question is whether **L3 allocation controls can reduce
interference when other cores are active**. Investigate that before pursuing
zero misses through ordinary placement alone. The residency sweep above
remains a proposed control. No allocator or cache reservation has been tested.

### What the hardware experiment established

On CPU 2 with sibling 14 set aside, 16 chunks of 256 bytes each occupied
4 KiB of cache lines. Starting each chunk at the same offset on a separate
page made a shuffled chain of reads about 3.5× slower than packing the chunks
together. Shifting the offsets by 256 bytes per page removed the slowdown.
These are fixed test arrangements. None learns an address mapping.

A local experimental build used two named pipes to start and stop Linux
perf after warm-up and wait for replies. Across three interleaved passes
of 1,048,576 dependent reads per case, median L2 data requests were 252
packed, 292 shifted and 1,048,770 same-offset. The empty control recorded
32. Median L2 data misses were 0, 3, 7 and 10 respectively. All counter
groups ran at 100%. The extra requests mostly hit in L2. This supports an
L1 conflict explanation. It tells us nothing yet about cross-core invalidations.

A separate allocation check verified 2,048 KiB of transparent huge page
backing for one mapping. Explicit HugeTLB and the L2 capacity sweep remain
untested. See LEARNINGS.md for diagrams, methodology and ranges.

### What the Intel example controls

Linux cache pseudo-locking builds on Cache Allocation Technology, or CAT.
The documented example gives ordinary work six ways of an eight-way L2
with mask 0xfc and reserves two ways with mask 0x03. Linux clears the cache,
temporarily disables hardware prefetching and local interrupts, fills the
reserved ways from contiguous memory, then restores the previous allocation
and settings. It also limits deep idle states. Programs can still hit lines
outside the ways they are allowed to fill.

The published L2 measurement shows 4,097 hits and zero misses. The example
does not document a BIOS coherence profile or a competing workload stressing
the snoop filter. No setting in the fill procedure reserves directory entries
or prevents coherence invalidations. Zero observed misses do not establish
that the data will survive such pressure.

Ubuntu 7.0.0-48-generic has CONFIG_RESCTRL_FS_PSEUDO_LOCK enabled. Upstream
Linux 7.0 accepts only selected Intel models for x86 pseudo-locking. Expect
setup to reject this Ryzen. We checked configuration and source without
mounting resctrl or changing allocation masks. This CPU advertises CAT for
L3 only. Direct L3 CAT remains a candidate for a separate experiment.

- https://docs.kernel.org/filesystems/resctrl.html#cache-pseudo-locking
- https://github.com/torvalds/linux/blob/v7.0/arch/x86/kernel/cpu/resctrl/pseudo_lock.c#L55-L207
- https://github.com/torvalds/linux/blob/v7.0/fs/resctrl/pseudo_lock.c#L483-L491

### AMD directory tuning and open questions

AMD's 2025 EPYC low-latency guide, Table 3-2, recommends Adaptive Periodic
Directory Rinse, SMT off, Infinity Fabric P0, Data Fabric and core C-states
off, prefetchers on and four NUMA domains per socket subject to workload.
Adaptive varies the rinse rate with activity. Lenovo describes how rinsing
can invalidate useful data. Probe Filter Organization separately controls
sharing of tracking storage. Neither option appears among firmware settings
exposed by this ThinkPad to Ubuntu. The server guidance does not establish
the mobile processor's behavior. No firmware changes were made.

- https://www.amd.com/content/dam/amd/en/documents/epyc-technical-docs/white-papers/58649_amd-epyc-tg-low-latency.pdf#page=12
- https://lenovopress.lenovo.com/lp2210-tuning-uefi-settings-5th-gen-amd-epyc-processor-servers

**Questions for further research**

1. Is there model-specific evidence for periodic invalidation or finite
   probe-filter capacity on family 1Ah model 24h? How could we distinguish
   the two effects from ordinary replacement on this machine?
2. Can we demonstrate that a chosen region actually reaches L3 and remains
   readable after removing its ways from all allocation masks? Identify
   suitable counters and controls before attempting any system-wide change.
3. Compare quiet and competing read-only workloads on disjoint memory,
   with shared versus separate L3 ways. Hold the target core fixed.
   Vary the competing core and record its type because moving across L3
   domains also changes from Zen 5 to Zen 5c. Specify what would falsify
   each explanation and how to restore the original masks.
