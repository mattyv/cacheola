# Why four kilobytes can strain a 48 KiB cache

On our Ryzen AI 9 HX PRO 370, reading the same data in the same order took
**3.5 times as long** when we changed the spacing between chunks. The data
occupied just 4 KiB, or 4,096 bytes. Why would spacing matter when the
processor has room for twelve times that much?

## Where a line can go

Each core has a small, fast memory called the **L1 data cache**. It keeps
copies of data in 64-byte units called **cache lines**. A line's address
determines which group of slots it can use. That group is a **set**.
Each slot in a set is called a **way**.

This cache has 64 sets with 12 ways each. That gives us 64 × 12 × 64 bytes,
or 48 KiB. If 13 lines need the same set, only 12 can stay. The next read
of a displaced line can miss even while other sets sit empty. That's a
**conflict miss**.

## Same data, different spacing

Take 16 chunks of 256 bytes each. Each chunk spans four lines. In the
simple model for this L1 cache, each successive line goes to the next set.
After 64 lines we wrap back to the starting set. That's 64 × 64 bytes,
exactly the size of an ordinary 4 KiB memory page on this laptop.

```mermaid
flowchart TD
    A[16 chunks / 64 lines]
    A -->|256 bytes between starts| B[Sets 0 to 63]
    A -->|4096 bytes between starts| C[Sets 0 to 3 only]
    B --> D[1 line per set / 12 slots]
    C --> E[16 lines per set / 12 slots]
```

## What the stopwatch showed

We followed pointers in a shuffled order. Each read told us where to go
next. We reused the same order across three arrangements of interest.

- **Packed** puts chunks side by side.
- **Same offset** starts each chunk at the beginning of a separate page.
- **Spread** keeps the separate pages but moves each start forward by
  256 bytes within its page, wrapping after 16 chunks. This checks whether
  touching more pages alone explains the slowdown.

Each cell gives the minimum / median / maximum across three passes in
nanoseconds per batch. Compare across a row. Larger rows do more work.

| Chunks | Packed | Spread | Same offset |
| ---: | ---: | ---: | ---: |
| 8 | 802 / 802 / 802 | 802 / 802 / 802 | 802 / 802 / 802 |
| 12 | 1202 / 1202 / 1202 | 1202 / 1202 / 1202 | 1262 / 1262 / 1272 |
| 16 | 1603 / 1603 / 1603 | 1603 / 1603 / 1603 | 5590 / 5590 / 5590 |
| 24 | 2404 / 2404 / 2404 | 2404 / 2404 / 2404 | 8376 / 8376 / 8376 |

At 16 chunks, 5590 divided by 1603 gives the 3.5× slowdown. Moving the
chunks within their pages removed it. That fits the set conflict explanation.
Packing worked as well as deliberate spreading here.

**How to read the numbers.** We pinned the test to CPU 2 with its sibling
CPU 14 set aside. Each batch visited every line 32 times after warm-up.
At 16 chunks that's 2,048 reads per batch. For each pass we took the median
of 500 batches for each of five shuffles, then the median of those five
values. Identical medians can hide variation in individual batches.

## Where the slower reads went

When a read misses in L1, the processor can look in its larger second-level
cache, **L2**. Finding the data there is an L2 **hit**. This costs extra
cycles even though the processor can avoid going all the way to RAM.

We repeated the 16-chunk comparison on CPU 2. After warm-up the program
asked Linux perf to start counting, waited for confirmation, followed
1,048,576 pointers and asked perf to stop. The empty control exchanged the
same messages without following any pointers. Each column shows minimum /
median / maximum over three passes with different shuffles and run orders.

| Arrangement | L2 data requests | L2 data misses |
| --- | ---: | ---: |
| Empty | 31 / 32 / 51 | 1 / 10 / 13 |
| Packed | 244 / 252 / 256 | 0 / 0 / 7 |
| Spread | 272 / 292 / 315 | 2 / 3 / 19 |
| Same offset | 1,047,085 / 1,048,770 / 1,048,834 | 1 / 7 / 102 |

**The extra requests almost all hit in L2.** The same-offset case took
about 14 processor cycles per read compared with 4 for packed and spread.
That agrees with the 3.5× timing difference. These are batch averages.
The counters include incidental work, so one request cannot be equated
with one pointer read. The empty row shows why small miss counts deserve
caution.

## Why physical memory matters for L2

The program sees **virtual addresses**. Linux maps each page to a location
in physical memory, preserving the position within that page. For the L1
model above, that position tells us the set. The larger second-level cache,
called **L2**, has 1,024 sets. One ordinary page holds only 64 lines, so
its position alone cannot tell us which of all 1,024 sets a line uses.

```mermaid
flowchart LR
    A[Adjacent virtual pages] --> B[Physical pages may be far apart]
    C[One verified 2 MiB huge page] --> D[One continuous region in physical memory]
```

Linux gave us a 2 MiB **transparent huge page** on demand. Each run checked
the full mapping before and after the test, because Linux can fall back to
small pages. For the comparison we turned off huge pages for that mapping
only. Ordinary pages can happen to be adjacent in RAM. We did not inspect
their physical addresses or reserve an explicit huge-page pool.

### How much fits comfortably?

We followed pointers in random order through each size five times on a
Zen 5 core. Each pass used a fresh mapping and shuffle. These are L2 data
request misses per million pointer reads, rounded to whole requests. The
three numbers are the lowest, middle and highest results across passes.

| Data read repeatedly | One huge page | Ordinary pages |
| --- | ---: | ---: |
| 256 KiB | 7 / 10 / 39 | 4 / 14 / 66 |
| 512 KiB | 177 / 210 / 617 | 577 / 1,019 / 3,984 |
| 768 KiB | 3,250 / 3,486 / 5,252 | 76,008 / 99,552 / 136,060 |
| 896 KiB | 10,204 / 10,505 / 14,968 | 134,773 / 178,784 / 242,061 |
| 1,024 KiB | 48,430 / 49,114 / 59,885 | 237,332 / 274,557 / 367,494 |
| 1,280 KiB | 451,871 / 459,422 / 471,945 | 421,809 / 442,944 / 454,840 |

At **768 KiB**, the worst huge-page pass still had fewer misses than the
best ordinary-page pass. At **1,280 KiB**, both arrangements struggled.
The advertised 1 MiB capacity is a useful landmark. There is no sharp
boundary below which every read hits. We chose 512 KiB for a low-miss
test and 768 KiB for a more sensitive comparison.

The huge page changes both physical placement and the work needed to
translate addresses. At 768 KiB the median number of page-table walks was
zero in both cases. That still leaves translation costs that do not require
a walk. We cannot infer an exact address mapping from these measurements.

On a Zen 5c core the 768 KiB medians were 14,531 and 113,074 respectively.
We collected counts only. The compact core was outside the isolated group
and showed more scheduling noise. We cannot attribute the difference
between cores to their design alone.

## Can another core displace the data?

This laptop has **12 physical cores**. Each can run two hardware threads,
so Ubuntu lists 24 logical CPUs. The two threads on a core share its L1 and
L2 caches. The two groups sharing separate L3 caches are called **core
complexes**, or CCXs. Both are on [one physical die](https://www.amd.com/en/products/processors/laptop/ryzen-pro/ai-300-series/amd-ryzen-ai-9-hx-pro-370.html).
[AMD's Strix Point diagram](https://hc2024.hotchips.org/assets/program/conference/day2/24_HC2024.AMD.Cohen.Subramony.final.pdf#page=19)
shows the two complexes. The diagram below shows only the CPUs we used.

```mermaid
flowchart TD
    A[CPU 2 reader] --> B[One Zen 5 core and its L2]
    C[CPU 14 sibling] --> B
    B --> D[16 MiB L3 shared by four Zen 5 cores]
    E[CPU 3] --> F[Another Zen 5 core and its L2] --> D
    G[CPU 1] --> H[Another Zen 5 core and its L2] --> D
    I[CPU 4] --> J[Zen 5c core and its L2] --> K[8 MiB L3 shared by eight Zen 5c cores]
```

We kept the reader on CPU 2. Other threads worked on their own memory.
We varied where they ran, what they did and how much data they touched.

```mermaid
flowchart TD
    A[Warm the reader's data] --> B[Read continuously while other work runs]
    A --> C[Pause the reader for about 2 ms]
    C --> D[Stop the other memory traffic]
    D --> E[Read each line once]
    B --> F[Compare L2 misses with a quiet run]
    E --> F
```

**Sharing a physical core made a clear difference.** A second hardware
thread on the same core shares its L2. This gives us a way to check that
the experiment can detect competition. With the reader using 512 KiB and
the other thread streaming through 32 MiB, the continuous test gave these
results across five passes.

| Where the other work ran | L2 misses per million reads, min / median / max | Average ns per read, min / median / max |
| --- | ---: | ---: |
| Quiet | 167 / 267 / 393 | 2.730 / 2.736 / 2.737 |
| Separate core, shared L3 | 92 / 142 / 171 | 2.75 / 2.77 / 2.81 |
| Separate core, other L3 | 68 / 134 / 228 | 2.76 / 2.77 / 2.83 |
| Two separate cores, shared L3 | 94 / 100 / 133 | 2.77 / 2.79 / 2.81 |
| Same physical core | 90,260 / 99,951 / 124,022 | 3.48 / 3.50 / 3.77 |

The average cost of a read in the slowest 5% of batches is sensitive to
where the work runs. The 95th percentile of batch averages was 2.81 ns
when quiet and 6.86 ns with the sibling streaming. Each distribution
contains 160 batches. These values cannot tell us the slowest individual
read. With two separate cores busy, the reader still used about 14 cycles
per read. A small increase in elapsed time with similar cycle counts is
consistent with a lower clock speed.

Across **156 separate-core conditions**, none showed more misses than its
matched quiet run in all five passes. Each condition combined a reader size,
measurement method, placement and type of work. The comparison included
arithmetic, shuffled addresses, sequential reads and writes. The shared-core
control increased misses in every pass for 36 of its 52 conditions.
The quiet comparisons are reused. These are not 156 independent trials.

### What the pause revealed

We repeated the single traversal 25 times with different pauses. The table
shows **raw miss counts per traversal**, including incidental work.

| Before the traversal | 512 KiB, 8,192 reads | 768 KiB, 12,288 reads |
| --- | ---: | ---: |
| Empty measurement with zero reads | 0 / 2 / 9 | 4 / 7 / 10 |
| No deliberate pause | 191 / 321 / 746 | 2,221 / 3,073 / 5,069 |
| Quiet for 100 microseconds | 131 / 283 / 884 | 2,399 / 3,059 / 4,811 |
| Quiet for 2 ms | 185 / 287 / 3,310 | 2,370 / 3,453 / 4,818 |
| Separate core streaming for 2 ms | 75 / 161 / 282 | 2,168 / 2,621 / 5,475 |
| Sibling streaming for 2 ms | 4,064 / 4,115 / 4,215 | 6,470 / 8,350 / 8,642 |

The sibling raised misses in 25 of 25 matched comparisons at each size.
The separate core did so in 2 of 25 at each size. Lower counts in some
busy cases do not establish that extra work improves residency.

Even an immediate traversal recorded many misses. Starting the counters
involves a context switch, and reading a displaced line can displace another
line. The empty test counts work at the measurement boundary but cannot
tell us how much data that work displaced. At 512 KiB, even quiet 2 ms
trials ranged from 185 to 3,310 misses. Small effects and rare disruptions
could be hidden by this variation.

**Recommendation.** Keep the huge-page comparison. Before trying to map a
snoop filter, reduce the disturbance caused by starting the counters and
compare a small random sample against a full traversal. The evidence here
supports ordinary competition on a shared core. It leaves the cause of
occasional large spikes open. We did not change cache allocation or BIOS
settings. See the [reproduction guide](PHASE2.md) for the full test matrix.
