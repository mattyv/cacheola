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

## Why physical memory matters for the next test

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

Linux provided a 2 MiB **transparent huge page** on demand in a separate
allocation check. We verified all 2,048 KiB in the kernel's memory report.
A future request can fall back to ordinary pages, so each run needs its own
check. We have yet to compare speeds or test explicitly reserved huge pages.

The open question is whether a simple continuous region keeps data in L2
as we approach its 1 MiB capacity. If it does, we may gain little from a
more complicated placement scheme.
