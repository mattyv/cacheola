# Source review

Paths refer to the exact upstream revisions in [sources.lock](sources.lock).
Licences below come from root LICENSE files except where indicated. Review
all notices and transitive code before distribution. No upstream implementation
is vendored here. Builds used GCC 14.2 and CMake 3.31.6 on Linux x86-64.

## Discovery and relocation

**cgvwzq/evsets** (Apache-2.0). evsets_api.c:38–165 keeps a global config,
owns two 128 MiB mappings, rejects larger requested buffers and unmaps both
on close. This already caps a 4× pool at a 32 MiB LLC. The public API exposes
intrusive Elem lists. At lines 399–435 FINDALLCONGRUENT tests remaining
candidates and appends successes. Reuse that expansion as a reference before
considering any new classifier. It covers the selected candidate population,
with no per-line confidence or guarantee for other offsets. The x86 timing
code and Haswell/Skylake traversal options need validation on each CPU.
The Makefile defaults to clang and places libm before objects. GCC needed
libm retained. CMake links it after objects. Shared library linked. Investigate
GCC's possible uninitialised values in cache.c:175, algorithms.c:490 and
evsets_api.c:339. Negative IDs bypass the upper-bound check in get_evset.
Keep out of the allocator. A borrowed-pool fork must separate ownership,
validate sizes before multiplication, reset state and test repeated teardown.

**0xADE1A1DE/Slice-Slice-Baby** (Apache-2.0). First candidate for a matching
Intel machine. src/evsets/evsets.c:495–534 accepts a supplied buffer and length.
evset_find_for_address at 777 performs one outer trial per candidate, selects
the last tie with >= and can return a winner even when every score is zero.
The L2 branch propagates that index across a small page. Its internal test
is insufficient to validate that assumption. The public return value loses
the evidence needed for rejection. Expose scores with a small upstream patch,
reject empty, weak or tied results and test individual lines independently.
At 955 release writes across the buffer. Several failures call exit. Use
unconstructed scratch storage only. Require structured errors, alignment and
bounds validation, metadata export before cleanup and a repeatable teardown
test before in-process integration.

config/config_9850h.h assumes inclusive six-slice Intel hardware and fixed
thresholds. Other profiles need separate evidence. tests/l3_fs.c uses a 3×
LLC buffer and checks discovered sets. Its timing cannot stand in for mapping
every usable line. The CMake fixture linked with pinned AssemblyLine
(5acbb90f7c6c5bff660fbbb00dd58c0df05846f4, Apache-2.0). Auxiliary perfcounters
(b9df75caaa95d938a4bcb6b6bbd5d3ebf3fbb4e0, MIT) is unused. Avoid the upstream
installer's remote submodule updates. Review evsets.c:735 condition precedence
and evsp.c:124–126 allocation range warnings. Neither discovery implementation
has passed hardware validation or reproduced published timings.

**plasma-umass/Mesh** (Apache-2.0, source only). src/meshable_arena.h:1183–1201
updates page metadata and uses a fixed shared file mapping plus a writer
barrier. This preserves virtual offsets and cannot choose new subpage offsets.
Its CMake build pulls Heap-Layers and googletest. Defer page compaction.

## Supporting projects

| Project and licence | Source evidence and decision |
|---|---|
| microsoft/mimalloc, MIT | src/alloc/alloc-aligned.c:300 exposes mi_malloc_aligned. Built and measured the upstream static CMake target with MI_OVERRIDE off. |
| mattconte/tlsf, BSD-3-Clause in tlsf.h | tlsf.c:1162 aligns a free block and handles gaps. Static library built. No placement by selected cache footprint. Defer until dynamic free is required. |
| open-mpi/hwloc, BSD-3-Clause in COPYING | hwloc/topology-linux.c:4679–4765 reads sharing masks and line sizes. Reuse for topology when supporting multiple domains. Geometry cannot establish contention. |
| jmuehlig/perf-cpp, Apache-2.0 | src/counter/counter.cpp:359 calls perf_event_open. Evaluate grouped counters when access and CPU events are verified. |
| RRZE-HPC/likwid, GPL-3.0-or-later per src/perfmon.c and COPYING | src/perfmon.c:2217 initialises thread monitoring. Consider as an independent cross-check on supported machines. Keep outside the linked software. |
| google/benchmark, Apache-2.0 | src/statistics.cc aggregates repeated runs. Keep raw timed batches for tails. |
| catchorg/Catch2, BSL-1.0 in LICENSE.txt | src/catch2/catch_session.cpp:338 supplies a test runner. CTest suffices for smoke tests. |
| google/or-tools, Apache-2.0 | ortools/sat/cp_model_solver.cc:4230 solves a populated model. Defer until small exact cases show a material greedy gap. |

Rows without build evidence are source reviews only. Any later incorporation
must use a pinned CMake project and preserve applicable attribution, licence,
modification and NOTICE obligations.
