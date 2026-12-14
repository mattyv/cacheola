#include "experiment.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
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
  const bool controlled = argc == 8 && std::strcmp(argv[4], "--perf-control") == 0;
  if (argc != 4 && !controlled)
    return 2;
  const char *choice = controlled ? argv[5] : nullptr;
  if (controlled && std::strcmp(choice, "packed") && std::strcmp(choice, "same") &&
      std::strcmp(choice, "spread") && std::strcmp(choice, "empty"))
    return 2;
  const auto args = parse_args(argv[1], argv[2], argv[3]);
  if (!args)
    return 2;
  const auto [blocks, samples, seed] = *args;
  cpu_set_t mask;
  if (sysconf(_SC_PAGESIZE) != page ||
      sysconf(_SC_LEVEL1_DCACHE_LINESIZE) != line ||
      sched_getaffinity(0, sizeof(mask), &mask) || CPU_COUNT(&mask) != 1)
    return 2;
  if (!controlled) {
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
  if (controlled)
    layouts = {std::strcmp(choice, "same") == 0 ? same :
               std::strcmp(choice, "spread") == 0 ? spread : packed};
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
    if (controlled) {
      int ctl = open(argv[6], O_WRONLY | O_NONBLOCK);
      int ack = open(argv[7], O_RDONLY | O_NONBLOCK);
      if (ctl < 0 || ack < 0) {
        std::perror("perf control FIFO");
        return 6;
      }
      auto command = [&](const char *cmd) {
        const size_t len = std::strlen(cmd);
        if (write(ctl, cmd, len) != static_cast<ssize_t>(len)) return false;
        char response[5];
        pollfd poll_ack{ack, POLLIN, 0};
        if (poll(&poll_ack, 1, 10000) != 1 || !(poll_ack.revents & POLLIN))
          return false;
        const ssize_t n = read(ack, response, sizeof(response));
        return (n == 4 || (n == 5 && response[4] == '\0')) &&
               std::memcmp(response, "ack\n", 4) == 0;
      };
      constexpr size_t target = 1u << 20;
      const size_t loads = ((target + trace.size() - 1) / trace.size()) * trace.size();
      const size_t count = std::strcmp(choice, "empty") == 0 ? 0 : loads;
      for (size_t i = 0; i < loads; ++i) p = p->next;
      asm volatile("" : "+r"(p)::"memory");
      if (p != nodes[trace.front()]) return 5;
      if (!command("enable\n")) {
        std::fprintf(stderr, "perf enable or acknowledgement failed\n");
        return 6;
      }
      for (size_t i = 0; i < count; ++i) p = p->next;
      asm volatile("" : "+r"(p)::"memory");
      if (!command("disable\n")) {
        std::fprintf(stderr, "perf disable or acknowledgement failed\n");
        return 6;
      }
      if (p != nodes[trace.front()]) return 5;
      std::printf("%s,%zu\n", choice, count);
      close(ctl);
      close(ack);
      for (auto n : nodes) std::destroy_at(n);
      return munmap(pool, bytes) != 0 || std::fflush(stdout) != 0;
    }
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
