#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <memory>
#include <numeric>
#include <poll.h>
#include <random>
#include <sched.h>
#include <string>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <thread>
#include <unistd.h>
#include <vector>

using Clock = std::chrono::steady_clock;
struct Node {
  Node *next;
};
struct alignas(64) Flag {
  std::atomic<bool> value{false};
};
struct alignas(64) Progress {
  std::atomic<unsigned long long> value{0};
};
static bool pin(int cpu) {
  cpu_set_t s;
  CPU_ZERO(&s);
  if (cpu < 0 || cpu >= CPU_SETSIZE)
    return false;
  CPU_SET(cpu, &s);
  return sched_setaffinity(0, sizeof(s), &s) == 0;
}
static bool number(const char *s, unsigned long long &v) {
  char *e;
  if (!*s || *s == '-')
    return false;
  v = std::strtoull(s, &e, 10);
  return *e == 0;
}
static long huge_kb(void *p) {
  std::ifstream f("/proc/self/smaps");
  std::string l;
  bool found = false;
  auto addr = reinterpret_cast<uintptr_t>(p);
  while (std::getline(f, l)) {
    unsigned long a, b;
    if (std::sscanf(l.c_str(), "%lx-%lx", &a, &b) == 2) {
      if (found)
        break;
      found = addr >= a && addr < b;
    } else if (found) {
      long n;
      if (std::sscanf(l.c_str(), "AnonHugePages: %ld kB", &n) == 1)
        return n;
    }
  }
  return -1;
}
static bool command(int ctl, int ack, const char *cmd) {
  size_t len = std::strlen(cmd);
  if (write(ctl, cmd, len) != static_cast<ssize_t>(len))
    return false;
  pollfd p{ack, POLLIN, 0};
  if (poll(&p, 1, 10000) != 1 || !(p.revents & POLLIN))
    return false;
  char b[5];
  auto n = read(ack, b, sizeof(b));
  return (n == 4 || (n == 5 && b[4] == 0)) && std::memcmp(b, "ack\n", 4) == 0;
}
static Node *walk(Node *p, size_t n) {
  for (size_t i = 0; i < n; ++i)
    p = p->next;
  asm volatile("" : "+r"(p)::"memory");
  return p;
}
static Node *make_cycle(char *base, size_t count, uint64_t seed) {
  std::vector<size_t> order(count);
  std::iota(order.begin(), order.end(), 0);
  std::mt19937_64 rng(seed);
  std::shuffle(order.begin(), order.end(), rng);
  for (size_t i : order)
    std::construct_at(reinterpret_cast<Node *>(base + i * 64));
  for (size_t i = 0; i < count; ++i)
    reinterpret_cast<Node *>(base + order[i] * 64)->next =
        reinterpret_cast<Node *>(base + order[(i + 1) % count] * 64);
  return reinterpret_cast<Node *>(base + order[0] * 64);
}
static std::vector<size_t> partition_loads(size_t laps, size_t count) {
  size_t batches = std::min<size_t>(32, laps);
  std::vector<size_t> result(batches);
  for (size_t b = 0; b < batches; ++b)
    result[b] = (laps / batches + (b < laps % batches)) * count;
  return result;
}
int main(int argc, char **argv) {
  if (argc == 2 && std::strcmp(argv[1], "--selftest") == 0) {
    alignas(64) char arena[64 * 257]{};
    for (size_t count : {size_t(1), size_t(16), size_t(257)}) {
      Node *start = make_cycle(arena, count, 42), *p = start;
      std::vector<bool> seen(count);
      for (size_t i = 0; i < count; ++i) {
        auto offset = reinterpret_cast<char *>(p) - arena;
        if (offset < 0 || static_cast<size_t>(offset) >= count * 64 ||
            offset % 64 || seen[offset / 64])
          return 1;
        seen[offset / 64] = true;
        p = p->next;
      }
      if (p != start || walk(start, count) != start)
        return 1;
    }
    for (size_t laps : {size_t(1), size_t(32), size_t(33), size_t(129)}) {
      auto parts = partition_loads(laps, 16);
      if (parts.size() != std::min<size_t>(32, laps) ||
          std::accumulate(parts.begin(), parts.end(), size_t(0)) != laps * 16)
        return 1;
      for (size_t part : parts)
        if (part == 0 || part % 16 != 0)
          return 1;
    }
    std::atomic<bool> parked{false}, unpark{false}, finished{false};
    std::thread waiter([&] {
      parked.store(true, std::memory_order_release);
      while (!unpark.load(std::memory_order_acquire))
        unpark.wait(false, std::memory_order_acquire);
      finished.store(true, std::memory_order_release);
    });
    while (!parked.load(std::memory_order_acquire))
      std::this_thread::yield();
    unpark.store(true, std::memory_order_release);
    unpark.notify_all();
    waiter.join();
    if (!finished.load(std::memory_order_acquire))
      return 1;
    unsigned long long v;
    if (number("-1", v) || number("12x", v) || !number("12", v) || v != 12)
      return 1;
    return 0;
  }
  pid_t parent = getppid();
  if (prctl(PR_SET_PDEATHSIG, SIGTERM) || getppid() != parent)
    return 3;
  if (argc != 12) {
    std::fprintf(stderr, "usage: phase2 CPU KiB page seed mode aggressor_cpus "
                         "pattern agg_KiB ctl_fifo ack_fifo output_json\n");
    return 2;
  }
  unsigned long long cpu, kib, seed, akib;
  if (!number(argv[1], cpu) || !number(argv[2], kib) ||
      !number(argv[4], seed) || !number(argv[8], akib) || cpu >= CPU_SETSIZE ||
      kib < 1 || kib > 2048 || akib > 1048576)
    return 2;
  std::string page = argv[3], mode = argv[5], pattern = argv[7];
  if ((page != "thp" && page != "small") ||
      (mode != "continuous" && mode != "probe" && mode != "counts" &&
       mode != "immediate" && mode != "short" && mode != "empty") ||
      (pattern != "idle" && pattern != "compute" && pattern != "random" &&
       pattern != "seq" && pattern != "write"))
    return 2;
  std::vector<int> cpus;
  std::string list = argv[6];
  if (list != "-") {
    size_t pos = 0;
    while (pos < list.size()) {
      size_t end = list.find(',', pos);
      auto part = list.substr(pos, end - pos);
      unsigned long long n;
      if (!number(part.c_str(), n) || n >= CPU_SETSIZE || n == cpu ||
          std::find(cpus.begin(), cpus.end(), static_cast<int>(n)) !=
              cpus.end())
        return 2;
      cpus.push_back(static_cast<int>(n));
      if (end == std::string::npos)
        break;
      pos = end + 1;
      if (pos == list.size())
        return 2;
    }
  }
  if ((pattern == "idle") != cpus.empty() || (pattern != "idle" && akib == 0))
    return 2;
  if (!pin(static_cast<int>(cpu))) {
    std::perror("victim affinity");
    return 3;
  }
  constexpr size_t region = 2 * 1024 * 1024;
  void *raw = mmap(nullptr, region * 2, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (raw == MAP_FAILED)
    return 3;
  uintptr_t aligned =
      (reinterpret_cast<uintptr_t>(raw) + region - 1) & ~(region - 1);
  size_t prefix = aligned - reinterpret_cast<uintptr_t>(raw);
  if (prefix)
    munmap(raw, prefix);
  if (region - prefix)
    munmap(reinterpret_cast<void *>(aligned + region), region - prefix);
  auto *base = reinterpret_cast<char *>(aligned);
  if (madvise(base, region, page == "thp" ? MADV_HUGEPAGE : MADV_NOHUGEPAGE))
    return 3;
  for (size_t i = 0; i < region; i += 4096)
    base[i] = 1;
  long before = huge_kb(base);
  if (before != (page == "thp" ? 2048 : 0)) {
    std::fprintf(stderr, "unexpected AnonHugePages before: %ld kB\n", before);
    return 3;
  }
  size_t count = kib * 1024 / 64;
  Node *start = make_cycle(base, count, seed), *p = start;
  Flag stop, failed, go, release;
  std::vector<Flag> ready(cpus.size()), active(cpus.size()), done(cpus.size());
  std::vector<Progress> progress(cpus.size()), warmup(cpus.size());
  std::vector<std::thread> workers;
  for (size_t t = 0; t < cpus.size(); ++t)
    workers.emplace_back([&, t] {
      if (!pin(cpus[t])) {
        failed.value.store(true);
        ready[t].value.store(true);
        done[t].value.store(true);
        return;
      }
      size_t n = pattern == "compute" ? 1 : akib * 1024 / sizeof(uint64_t);
      size_t bytes = n * sizeof(uint64_t);
      uint64_t *mem = nullptr;
      if (pattern != "compute") {
        mem =
            static_cast<uint64_t *>(mmap(nullptr, bytes, PROT_READ | PROT_WRITE,
                                         MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        if (mem == MAP_FAILED || madvise(mem, bytes, MADV_NOHUGEPAGE)) {
          if (mem != MAP_FAILED)
            munmap(mem, bytes);
          failed.value.store(true);
          ready[t].value.store(true);
          done[t].value.store(true);
          return;
        }
      }
      const int kind = pattern == "compute"  ? 0
                       : pattern == "random" ? 1
                       : pattern == "seq"    ? 2
                                             : 3;
      for (size_t i = 0; i < n && mem; ++i)
        mem[i] = i * 0x9e3779b97f4a7c15ULL + 1;
      uint64_t x = t + 1;
      size_t j = 0;
      unsigned long long batches = 0;
      auto work = [&] {
        for (int i = 0; i < 4096; ++i) {
          if (kind == 0) {
            x ^= x << 13;
            x ^= x >> 7;
            x ^= x << 17;
          } else if (kind == 1) {
            x ^= x << 13;
            x ^= x >> 7;
            x ^= x << 17;
            x += mem[x % n];
          } else if (kind == 2) {
            x += mem[j];
            j = (j + 8) % n;
          } else {
            mem[j]++;
            j = (j + 8) % n;
          }
        }
        asm volatile("" : "+r"(x)::"memory");
      };
      if (mem) {
        for (size_t i = 0; i < n; i += 8)
          x += mem[i];
      }
      size_t warm_batches =
          mem ? std::max<size_t>(1, (n / 8 + 4095) / 4096) : 1;
      for (size_t i = 0; i < warm_batches; ++i)
        work();
      warmup[t].value.store(warm_batches * 4096, std::memory_order_relaxed);
      ready[t].value.store(true, std::memory_order_release);
      while (!go.value.load(std::memory_order_acquire) &&
             !stop.value.load(std::memory_order_relaxed))
        asm volatile("pause" ::: "memory");
      if (!stop.value.load(std::memory_order_relaxed))
        work();
      active[t].value.store(true, std::memory_order_release);
      while (!stop.value.load(std::memory_order_relaxed)) {
        work();
        ++batches;
      }
      progress[t].value.store(batches, std::memory_order_relaxed);
      done[t].value.store(true, std::memory_order_release);
      while (!release.value.load(std::memory_order_acquire))
        release.value.wait(false, std::memory_order_acquire);
      if (mem)
        munmap(mem, bytes);
    });
  for (auto &r : ready)
    while (!r.value.load(std::memory_order_acquire))
      std::this_thread::yield();
  if (failed.value.load()) {
    stop.value.store(true);
    release.value.store(true);
    release.value.notify_all();
    for (auto &w : workers)
      w.join();
    std::fprintf(stderr, "worker affinity or memory allocation failed\n");
    return 3;
  }
  bool probing = mode == "probe" || mode == "short" || mode == "immediate";
  size_t loads = mode == "empty" ? 0
                 : probing ? count
                           : ((size_t(1) << 20) + count - 1) / count * count;
  auto batch_loads = partition_loads(loads / count, count);
  size_t batches = batch_loads.size();
  std::vector<long long> times(batches, 0);
  if (mode != "counts")
    (void)Clock::now();
  int ctl = open(argv[9], O_WRONLY | O_NONBLOCK),
      ack = open(argv[10], O_RDONLY | O_NONBLOCK);
  if (ctl < 0 || ack < 0) {
    stop.value.store(true);
    release.value.store(true);
    release.value.notify_all();
    for (auto &w : workers)
      w.join();
    std::perror("perf control FIFO");
    return 4;
  }
  p = walk(p, ((size_t(1) << 20) + count - 1) / count * count);
  if (p != start)
    std::abort();
  go.value.store(true, std::memory_order_release);
  for (auto &a : active)
    while (!a.value.load(std::memory_order_acquire))
      asm volatile("pause" ::: "memory");
  if (!probing && mode != "empty") {
    p = walk(p, ((size_t(1) << 20) + count - 1) / count * count);
    if (p != start)
      std::abort();
  }
  long long exposure = 0;
  long long handshake = 0;
  if (probing) {
    auto t = Clock::now();
    auto delay = mode == "probe"   ? std::chrono::microseconds(2000)
                 : mode == "short" ? std::chrono::microseconds(100)
                                   : std::chrono::microseconds(0);
    while (Clock::now() - t < delay)
      asm volatile("pause" ::: "memory");
    stop.value.store(true, std::memory_order_relaxed);
    for (auto &d : done)
      while (!d.value.load(std::memory_order_acquire))
        asm volatile("pause" ::: "memory");
    exposure =
        std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - t)
            .count();
  }
  Clock::time_point handshake_start{};
  if (probing)
    handshake_start = Clock::now();
  if (!command(ctl, ack, "enable\n")) {
    std::fprintf(stderr, "perf enable handshake failed\n");
    stop.value.store(true);
    release.value.store(true);
    release.value.notify_all();
    for (auto &w : workers)
      w.join();
    return 4;
  }
  if (probing)
    handshake = std::chrono::duration_cast<std::chrono::nanoseconds>(
                    Clock::now() - handshake_start)
                    .count();
  if (mode == "counts") {
    p = walk(p, loads);
    times.clear();
    batch_loads.clear();
  } else
    for (size_t b = 0; b < batches; ++b) {
      auto t = Clock::now();
      p = walk(p, batch_loads[b]);
      auto dt = Clock::now() - t;
      times[b] =
          std::chrono::duration_cast<std::chrono::nanoseconds>(dt).count();
    }
  if (!command(ctl, ack, "disable\n")) {
    std::fprintf(stderr, "perf disable handshake failed\n");
    stop.value.store(true);
    release.value.store(true);
    release.value.notify_all();
    for (auto &w : workers)
      w.join();
    return 4;
  }
  stop.value.store(true, std::memory_order_relaxed);
  release.value.store(true, std::memory_order_release);
  release.value.notify_all();
  for (auto &w : workers)
    w.join();
  if (p != start)
    return 5;
  long after = huge_kb(base);
  if (after != (page == "thp" ? 2048 : 0)) {
    std::fprintf(stderr, "unexpected AnonHugePages after: %ld kB\n", after);
    return 3;
  }
  std::ofstream out(argv[11]);
  if (!out)
    return 6;
  long long total = std::accumulate(times.begin(), times.end(), 0LL);
  out << "{\"loads\":" << loads << ",\"ns\":";
  if (mode == "counts" || mode == "empty")
    out << "null";
  else
    out << total;
  out << ",\"batches_ns\":[";
  for (size_t i = 0; i < times.size(); ++i) {
    if (i)
      out << ',';
    out << times[i];
  }
  out << "],\"batch_loads\":[";
  for (size_t i = 0; i < batch_loads.size(); ++i) {
    if (i)
      out << ',';
    out << batch_loads[i];
  }
  out << "],\"handshake_ns\":" << handshake << ",\"exposure_ns\":" << exposure
      << ",\"page_before_kb\":" << before << ",\"page_after_kb\":" << after
      << ",\"agg_progress\":[";
  for (size_t i = 0; i < cpus.size(); ++i) {
    if (i)
      out << ',';
    out << progress[i].value.load();
  }
  out << "],\"agg_warmup_loads\":[";
  for (size_t i = 0; i < cpus.size(); ++i) {
    if (i)
      out << ',';
    out << warmup[i].value.load();
  }
  out << "],\"victim_cpu\":" << cpu << ",\"aggressor_cpus\":[";
  for (size_t i = 0; i < cpus.size(); ++i) {
    if (i)
      out << ',';
    out << cpus[i];
  }
  out << "]}\n";
  out.close();
  munmap(base, region);
  close(ctl);
  close(ack);
  return out.fail() ? 6 : 0;
}
