#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <linux/perf_event.h>
#include <memory>
#include <numeric>
#include <random>
#include <sched.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <vector>
#ifdef WITH_MI
#include <mimalloc.h>
#endif

using Clock = std::chrono::steady_clock;
struct Node {
  Node *next;
};
constexpr int page = 4096, line = 64, lines = 4;
int main(int argc, char **argv) {
  if (argc != 4)
    return 2;
  const int blocks = std::atoi(argv[1]), samples = std::atoi(argv[2]);
  const unsigned seed = std::strtoul(argv[3], nullptr, 10);
  cpu_set_t mask;
  if (blocks < 1 || blocks > 256 || samples < 1 || samples > 10000000 ||
      sysconf(_SC_PAGESIZE) != page ||
      sysconf(_SC_LEVEL1_DCACHE_LINESIZE) != line ||
      sched_getaffinity(0, sizeof(mask), &mask) || CPU_COUNT(&mask) != 1)
    return 2;
  perf_event_attr pe{};
  pe.size = sizeof(pe);
  pe.type = PERF_TYPE_HARDWARE;
  pe.config = PERF_COUNT_HW_CPU_CYCLES;
  pe.disabled = pe.exclude_kernel = pe.exclude_hv = 1;
  int fd = syscall(SYS_perf_event_open, &pe, 0, -1, -1, 0);
  if (fd < 0)
    std::perror("cycles unavailable");
  else {
    std::fprintf(stderr, "cycles open succeeded\n");
    close(fd);
  }
  std::mt19937 rng(seed);
  std::vector<int> trace(blocks * lines), offsets(blocks);
  std::iota(trace.begin(), trace.end(), 0);
  std::shuffle(trace.begin(), trace.end(), rng);
  for (auto &o : offsets)
    o = (rng() % 16) * lines * line;
  enum Layout {
    libc,
    packed,
    random_page,
    same,
    spread
#ifdef WITH_MI
    ,
    mi
#endif
  };
  std::vector<Layout> layouts{libc,
                              packed,
                              random_page,
                              same,
                              spread
#ifdef WITH_MI
                              ,
                              mi
#endif
  };
  const char *names[] = {"malloc", "packed", "random",
                         "same",   "spread", "mimalloc"};
  std::shuffle(layouts.begin(), layouts.end(), rng);
  std::vector<long long> raw(samples);
  const size_t bytes = blocks * page;
  auto *pool = static_cast<char *>(mmap(nullptr, bytes, PROT_READ | PROT_WRITE,
                                        MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
  if (pool == MAP_FAILED || madvise(pool, bytes, MADV_NOHUGEPAGE))
    return 3;
  for (size_t i = 0; i < bytes; i += page)
    pool[i] = 1;
  for (auto layout : layouts) {
    std::vector<char *> base(blocks);
    std::vector<Node *> nodes(trace.size());
    for (int b = 0; b < blocks; b++) {
      switch (layout) {
      case libc:
        base[b] = static_cast<char *>(std::malloc(lines * line));
        break;
#ifdef WITH_MI
      case mi:
        base[b] = static_cast<char *>(mi_malloc_aligned(lines * line, line));
        break;
#endif
      case packed:
        base[b] = pool + b * lines * line;
        break;
      case random_page:
        base[b] = pool + b * page + offsets[b];
        break;
      case same:
        base[b] = pool + b * page;
        break;
      case spread:
        base[b] = pool + b * page + (b % 16) * lines * line;
        break;
      }
      if (!base[b])
        return 4;
      for (int j = 0; j < lines; j++)
        nodes[b * lines + j] =
            std::construct_at(reinterpret_cast<Node *>(base[b] + j * line));
    }
    for (size_t i = 0; i < trace.size(); i++)
      nodes[trace[i]]->next = nodes[trace[(i + 1) % trace.size()]];
    Node *p = nodes[trace.front()];
    constexpr int laps = 32;
    for (int s = -100; s < samples; s++) {
      auto t = Clock::now();
      for (size_t i = 0; i < trace.size() * laps; i++)
        p = p->next;
      asm volatile("" : "+r"(p)::"memory");
      auto dt = Clock::now() - t;
      if (p != nodes[trace.front()])
        return 5;
      if (s >= 0)
        raw[s] =
            std::chrono::duration_cast<std::chrono::nanoseconds>(dt).count();
    }
    for (int s = 0; s < samples; s++)
      std::printf("%u,%d,%s,%d,%zu,%lld\n", seed, blocks, names[layout], s,
                  trace.size() * laps, raw[s]);
    for (auto n : nodes)
      std::destroy_at(n);
    if (layout == libc)
      for (auto b : base)
        std::free(b);
#ifdef WITH_MI
    if (layout == mi)
      for (auto b : base)
        mi_free(b);
#endif
  }
  return munmap(pool, bytes) != 0 || std::fflush(stdout) != 0;
}
